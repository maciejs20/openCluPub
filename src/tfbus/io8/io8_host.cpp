// Host of the IO_MODULE_DIN_8 model (io8_host.h): the model object in PSRAM, the input pins, the output device writes
// and the groups hand-over.
#include "tfbus/io8/io8_host.h"

#include <driver/gpio.h>

#include <cstring>
#include <new>

#include "app/app_config.h"
#include "bsp/board.h"
#include "bsp/i2c_bus.h"
#include "board_expander.h"
#include "core/log.h"
#include "core/psram.h"
#include "tfbus_io8.h"
#include "tfbus_io8_drive.h"
#include "tfbus_io8_status.h"

namespace tfbus::io8_host
{

namespace
{

constexpr const char *kTag = "tfbus";
static_assert(kGroupsBytes == io8::kGroupsBytes, "io8_host: groups block size differs from the model's");

// The board's IO8 lines (spec rule 26 checks them at compile time).
constexpr board_model::TfbusIo8 kLines = board::kSpec.tfbus_io8;
static_assert(kLines.dout_device < board::kSpec.device_count, "io8_host: no output device");
constexpr const board_model::BoardDevice &kDout = board::kSpec.devices[kLines.dout_device];

// Everything the host owns (PSRAM, created once, never freed; the tfbus task only).
struct State
{
  io8::Model model;
  io8::SampleClock clock{ cfg::kPinSampleMs };
  io8::OutputDrive drive{ cfg::kTfbusIo8OutputRetryMs };
  uint8_t active_low = 0;  // bit n: DIN n+1 is active when low (kCapActiveLow)
  uint32_t writes = 0;
  uint32_t failures = 0;

  State(const io8::Groups *stored, uint32_t now_ms) : model(stored, cfg::kPinSampleMs, now_ms) {}
};
State *s_state = nullptr;

// Input with pull-up for every DIN pin (the optocoupler inputs read with the pull-up, board spec); the active-low mask
// from the pin caps.  A refused call is logged; the pin then reads what it reads.
void setup_inputs(State &st)
{
  for (uint8_t i = 0; i < io8::kChannels; ++i)
  {
    const auto pin = static_cast<gpio_num_t>(kLines.din[i]);
    esp_err_t err = gpio_set_direction(pin, GPIO_MODE_INPUT);
    if (err == ESP_OK)
    {
      err = gpio_set_pull_mode(pin, GPIO_PULLUP_ONLY);
    }
    if (err != ESP_OK)
    {
      LOGE(kTag, "IO8 DIN%u GPIO%u not set up: %s", static_cast<unsigned>(i + 1), static_cast<unsigned>(pin),
           esp_err_to_name(err));
    }
    const board_model::BoardPin *p = board_model::detail::find_spec_pin(board::kSpec, kLines.din[i]);
    if (p != nullptr && (p->caps & board_model::kCapActiveLow) != 0)
    {
      st.active_low = static_cast<uint8_t>(st.active_low | (1U << i));
    }
  }
}

// One port write of the output word; false at the first refused write, its bus result in `err`.
bool write_outputs(uint8_t outputs, i2c_bus::Result &err)
{
  board_model::PortWrite writes[board_model::kMaxPortWrites] = {};
  const uint8_t n = board_model::port_writes(board_model::register_port(kDout.kind), kDout.channels,
                                             io8::port_word(outputs, kDout.active_low), 0xFFU, writes);
  for (uint8_t w = 0; w < n; ++w)
  {
    const i2c_bus::Result r = i2c_bus::write(kDout.i2c_addr, writes[w].bytes, writes[w].len);
    if (r != i2c_bus::Result::Ok)
    {
      err = r;
      return false;
    }
  }
  return true;
}

} // namespace

// One PSRAM block with the model built in place, then the input pins.
link::TypeModel *create(const uint8_t *stored, uint32_t now_ms)
{
  if (s_state != nullptr)
  {
    return &s_state->model;
  }
  void *mem = psram::allocate(sizeof(State), "tfbus io8", kTag);
  if (mem == nullptr)
  {
    LOGE(kTag, "IO8 model alloc failed (%u B)", static_cast<unsigned>(sizeof(State)));
    return nullptr;
  }
  io8::Groups groups;
  const bool have = stored != nullptr && io8::unpack_groups(stored, kGroupsBytes, groups);
  s_state = new (mem) State(have ? &groups : nullptr, now_ms);
  setup_inputs(*s_state);
  return &s_state->model;
}

// The pin levels when the sample is due (a late sample is taken at once).
void sample(uint32_t now_ms)
{
  if (s_state == nullptr || !s_state->clock.due(now_ms))
  {
    return;
  }
  uint8_t levels = 0;
  for (uint8_t i = 0; i < io8::kChannels; ++i)
  {
    if (gpio_get_level(static_cast<gpio_num_t>(kLines.din[i])) != 0)
    {
      levels = static_cast<uint8_t>(levels | (1U << i));
    }
  }
  s_state->model.sample(io8::active_inputs(levels, s_state->active_low), now_ms);
}

// The next sample time of the clock.
uint32_t ms_to_next(uint32_t now_ms)
{
  if (s_state == nullptr)
  {
    return UINT32_MAX;
  }
  return s_state->clock.ms_to_next(now_ms);
}

// Write on start, change or retry; the failure line once per episode, the recovery line once.
void drive_outputs(uint32_t now_ms)
{
  if (s_state == nullptr)
  {
    return;
  }
  State &st = *s_state;
  const uint8_t wanted = st.model.outputs();
  if (!st.drive.due(wanted, now_ms))
  {
    return;
  }
  const bool was_failed = st.drive.failed();
  i2c_bus::Result err = i2c_bus::Result::Ok;
  const bool ok = write_outputs(wanted, err);
  st.drive.done(wanted, ok, now_ms);
  ++st.writes;
  if (!ok)
  {
    ++st.failures;
    if (!was_failed)
    {
      LOGW(kTag, "IO8 outputs at 0x%02X not written (%s)", kDout.i2c_addr, i2c_bus::result_name(err));
    }
  }
  else if (was_failed)
  {
    LOGI(kTag, "IO8 outputs written again");
  }
}

// The model's due save through a packed block.
bool take_groups(uint8_t *out)
{
  io8::Groups g;
  if (s_state == nullptr || !s_state->model.take_groups(g))
  {
    return false;
  }
  uint8_t block[io8::kGroupsBytes];
  io8::pack_groups(g, block);
  std::memcpy(out, block, kGroupsBytes);
  return true;
}

// The model's and the drive's state.
void fill_status(status::Io8Status &out)
{
  if (s_state == nullptr)
  {
    return;
  }
  const State &st = *s_state;
  out.present = true;
  out.inputs = st.model.inputs();
  out.reported = st.model.reported();
  out.outputs = st.model.outputs();
  out.dl_active = st.model.dl_active();
  out.direct = st.model.direct_mask();
  out.mains_hz = st.model.mains_hz();
  out.outputs_failed = st.drive.failed();
  out.output_writes = st.writes;
  out.output_failures = st.failures;
}

}  // namespace tfbus::io8_host
