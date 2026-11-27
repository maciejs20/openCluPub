// SSD1306 service screen glue (oled_service.h, Z-793): copies the snapshots into oled_service_view::Input, asks its
// Controller what to do and sends the frame or the off sequence through bsp/ssd1306.  The work block (Controller,
// framebuffer, page buffer, the last snapshots) is taken once in PSRAM at the first step.  The board key
// (Role::Button, S2 on the KC868-A2v3, operator 2026-10-28) is sampled at every step and wakes the screen for another
// lit window.  App loop only.

#include "diag/oled_service/oled_service.h"

#include <atomic>
#include <new>

#include <driver/gpio.h>
#include <type_traits>

#include "app/app_config.h"
#include "bsp/board.h"
#include "bsp/bsp.h"
#include "bsp/ssd1306/ssd1306.h"
#include "core/board_status.h"
#include "core/build_info.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "grenton/grenton.h"
#include "diag/faults.h"
#include "net/net.h"
#include "oled_service_view.h"
#include "status_view.h"

namespace oled_service
{

namespace
{
namespace view = oled_service_view;

constexpr const char *kTag = "oled";

// Wake key of the screen from the board spec (0xFF: the board has none).  Pressed reads low: the board pulls it up
// (R37 10k on the KC868-A2v3), so the pin is a plain input.
constexpr std::uint8_t kKeyPin = board_model::pin_of(board::kSpec, board_model::Role::Button);
constexpr bool kHasKey = kKeyPin != 0xFF;

// Working data of the screen, allocated once in PSRAM: the snapshot copies are placed here directly (no copy of them
// on the loopTask stack).
struct State
{
  view::Controller ctl{ cfg::kOledLitMs, cfg::kOledRefreshMs, cfg::kOledOffAttempts };
  view::KeyPress key;
  view::Framebuffer fb;
  std::uint8_t pages[view::kFrameBytes] = {};
  view::Lines lines;
  // Last net snapshot that was read (status() returns read = false on a busy lock: the previous one stays).
  net::Status net;
  net::Status net_next;
  // Last accepted Grenton snapshot (grenton_screen::accept_snapshot) and the fresh copy.
  grenton::Snapshot grenton;
  grenton::Snapshot grenton_next;
};
static_assert(std::is_trivially_destructible_v<State>, "State lives for good without a destructor call");

// Screen state of this boot, app loop only: the first step decides whether the panel answered at boot; a missing
// panel or a failed allocation stops the screen for good (each logged once).  Dark: the panel is off and only the key
// is sampled.
enum class Run : std::uint8_t
{
  Unchecked,
  Running,
  Dark,
  Stopped,
};
Run s_run = Run::Unchecked;
State *s_state = nullptr;
// The work block got no memory (failed()): written once by the app loop, read by httpd for /health/ready.  SRAM.
std::atomic<bool> s_failed{false};

// First step: runs only when bsp brought the panel up; takes the work block.  Returns true when the screen runs.
bool start()
{
  if (!ssd1306::ok())
  {
    // bsp::init() logged the cause (bus down or no answer); /health/ready reports it.
    s_run = Run::Stopped;
    return false;
  }
  void *mem = psram::allocate(sizeof(State), "oled service screen", kTag);
  if (mem == nullptr)
  {
    // Switched off rather than left lit and blank (burn-in, charge pump on); /health/ready reports it (A6-05).
    const i2c_bus::Result off = ssd1306::off();
    LOGE(kTag, "service screen: no memory (%u B), screen off (%s)", static_cast<unsigned>(sizeof(State)),
         i2c_bus::result_name(off));
    s_failed.store(true, std::memory_order_relaxed);
    s_run = Run::Stopped;
    return false;
  }
  s_state = new (mem) State{};
  s_run = Run::Running;
  if constexpr (kHasKey)
  {
    gpio_config_t io = {};
    io.pin_bit_mask = 1ULL << kKeyPin;
    io.mode = GPIO_MODE_INPUT;
    const esp_err_t err = gpio_config(&io);
    if (err != ESP_OK)
    {
      LOGW(kTag, "wake key GPIO%u: %s, key not read", static_cast<unsigned>(kKeyPin), esp_err_to_name(err));
    }
  }
  return true;
}

// Samples the wake key; on a press starts a new lit window, starting the panel again when it was switched off.  A
// failed start is logged; the window still runs, so the failed draws retry once a refresh and the off follows at its
// end as after boot (traffic bounded by the window).
void sample_key(State &s, std::uint32_t now_ms)
{
  if constexpr (kHasKey)
  {
    if (!s.key.sample(gpio_get_level(static_cast<gpio_num_t>(kKeyPin)) == 0))
    {
      return;
    }
    if (s.ctl.wake(now_ms))
    {
      const i2c_bus::Result r = ssd1306::init();
      if (r == i2c_bus::Result::Ok)
      {
        LOGI(kTag, "service screen woken by the key");
      }
      else
      {
        LOGW(kTag, "service screen: start on wake failed (%s)", i2c_bus::result_name(r));
      }
    }
    s_run = Run::Running;
  }
}

// Board faults other than network and Grenton (oled_service_view derives those two): the /health/ready conditions
// the app loop can read without the web module.
std::uint16_t board_faults(const bsp::Status &b)
{
  const struct
  {
    bool on;
    view::Fault bit;
  } faults[] = {
    { b.has_rtc && !b.rtc, view::kFaultRtc },
    { b.has_i2c && !b.i2c, view::kFaultI2c },
    { board_status::report().has_error(), view::kFaultBoard },
    { supervisor::safe_mode(), view::kFaultSafeMode },
    { supervisor::heap_low(), view::kFaultMemory },
  };
  std::uint16_t f = 0;
  for (const auto &x : faults)
  {
    if (x.on)
    {
      f = static_cast<std::uint16_t>(f | x.bit);
    }
  }
  return f;
}

// Reads the snapshots into `s` (keeping the previous copies on a busy lock) and fills the screen input.
view::Input read_input(State &s, std::uint32_t now_ms)
{
  new (&s.net_next) net::Status(net::status());
  if (s.net_next.read)
  {
    s.net = s.net_next;
  }
  view::Input in;
  in.uplink = s.net.uplink;
  in.uplink_up = s.net.uplink_up;
  in.ip = s.net.ip;
  in.version = build_info::version();
  in.faults = board_faults(bsp::status());
  in.elapsed_ms = s.ctl.lit_elapsed(now_ms);
  if constexpr (board::kFeatures.clu)
  {
    new (&s.grenton_next) grenton::Snapshot(grenton::status());
    // A busy lock returns an empty copy (read_ok false, Z-152): keep the previous one.
    if (s.grenton_next.read_ok && grenton_screen::accept_snapshot(s.grenton.running, s.grenton_next.running))
    {
      s.grenton = s.grenton_next;
    }
    in.grenton_present = true;
    in.grenton_running = s.grenton.running;
    in.grenton_phase = s.grenton.phase;
    // The CLU and GATE faults of the firmware fault list (the dashboard's CLU items).
    in.grenton_issues = faults::count_areas(faults::kGrentonAreas);
  }
  return in;
}

// Formats the lines and draws them when they changed; a change of the draw result is logged once.
void refresh(State &s, std::uint32_t now_ms)
{
  view::format_lines(read_input(s, now_ms), cfg::kOledLitMs, s.lines);
  if (!s.ctl.compose(s.lines))
  {
    return;
  }
  view::render(s.lines, s.fb);
  view::to_pages(s.fb, s.pages);
  const i2c_bus::Result r = ssd1306::draw(s.pages);
  if (s.ctl.drawn(r == i2c_bus::Result::Ok))
  {
    if (r == i2c_bus::Result::Ok)
    {
      LOGI(kTag, "service screen: frame written again");
    }
    else
    {
      LOGW(kTag, "service screen: frame write failed (%s), retried at the next refresh", i2c_bus::result_name(r));
    }
  }
}

// Sends the off sequence; logs the end of the screen (or the failed attempt).
void turn_off(State &s)
{
  const i2c_bus::Result r = ssd1306::off();
  s.ctl.turned_off(r == i2c_bus::Result::Ok);
  if (r == i2c_bus::Result::Ok)
  {
    LOGI(kTag, "service screen off (burn-in); the key wakes it");
  }
  else
  {
    LOGW(kTag, "service screen: off command failed (%s)", i2c_bus::result_name(r));
  }
}

} // namespace

// See oled_service.h.
void step(std::uint32_t now_ms)
{
  if (s_run == Run::Stopped || (s_run == Run::Unchecked && !start()))
  {
    return;
  }
  State &s = *s_state;
  sample_key(s, now_ms);
  if (s_run == Run::Dark)
  {
    return;
  }
  switch (s.ctl.next(now_ms))
  {
  case view::Step::Refresh:
    refresh(s, now_ms);
    break;
  case view::Step::TurnOff:
    turn_off(s);
    break;
  case view::Step::Done:
    // Off: no more I2C traffic to the panel until the key wakes it.
    s_run = Run::Dark;
    break;
  case view::Step::Idle:
    break;
  }
}

// See oled_service.h.
bool failed()
{
  return s_failed.load(std::memory_order_relaxed);
}

} // namespace oled_service
