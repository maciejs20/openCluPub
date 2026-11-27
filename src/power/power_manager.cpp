// Power manager (src/power): executes the decisions of lib/power/power_policy on the hardware (backlight,
// UI pause, screen-off clock profile, deep sleep through src/power/deep_sleep/ on boards with that feature).
// On a board without a display (or touch) every screen (touch) call is compiled out and the screen never turns off
// (rule G3) and takes requests from the web page, the UI
// (touch activity) and the backlight channel of the ESP32 plugin.
// Lock order: the settings lock is never taken while s_mutex (power) is held; settings are copied before it (Z-866).

#include "power/power_manager.h"

#include <Arduino.h>
#include <sdkconfig.h>

#include <atomic>

#include "app/app_config.h"
#include "bsp/board.h"
#include "bsp/display/display.h"
#include "bsp/gt911/gt911.h"
#include "core/config_store.h"
#include "core/cpu_clock.h"
#include "core/log.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"
#include "net/net.h"
#include "power/deep_sleep/deep_sleep.h"
#include "ui/ui.h"
#include "ms_clock.h"

namespace power_manager
{

namespace
{

constexpr const char *kTag = "power";
constexpr TickType_t kLockWait = pdMS_TO_TICKS(cfg::kPowerLockWaitMs);

SemaphoreHandle_t s_mutex = nullptr;
StaticSemaphore_t s_mutex_buf;
power::Policy s_policy{power::PolicyConfig{}, 0};
WakeCause s_wake_cause = WakeCause::PowerOn;

std::atomic<bool> s_activity{false};
std::atomic<bool> s_config_dirty{false};
// A backlight owner change refused because the lock was busy has been logged (module static: SRAM, so
// exchange works on Xtensa).  Cleared by the next applied change.
std::atomic<bool> s_owner_busy_logged{false};
// Inhibit bits requested through set_inhibit() (Z-157).  The request lives here, not only in the policy:
// tick() brings the policy to it under the lock on every pass, so a change made while the lock was busy
// is applied a pass later instead of being lost.  Module static in SRAM (fetch_or/fetch_and on Xtensa).
// Written by any task (OTA in httpd, grenton), read by set_inhibit() and the app loop.
std::atomic<uint32_t> s_inhibit_requested{power::kInhibitNone};
// A set_inhibit() that found the lock busy has been logged; cleared when tick() applies the request.
std::atomic<bool> s_inhibit_busy_logged{false};
// Backlight request of a module output (Z-866, A1-05): kept here until applied under the lock, so a request that found
// the lock busy is applied by tick() a pass later instead of being lost.  power::PendingBacklight as a byte; module
// static in SRAM (exchange on Xtensa).  Written by the cluplug task, taken by it or by the app loop.
std::atomic<uint8_t> s_backlight_request{static_cast<uint8_t>(power::PendingBacklight::None)};
// A request_backlight() that found the lock busy has been logged; cleared when a request is applied.
std::atomic<bool> s_backlight_busy_logged{false};
// Inhibit bits owned by set_inhibit(); kInhibitOtaVerify is kept by sync_ota_verify_inhibit().
constexpr uint32_t kRequestedInhibitBits = ~static_cast<uint32_t>(power::kInhibitOtaVerify);

// Mode of the SDK start-up CPU clock; a value without a mode stops the build.
constexpr cpu_clock::Mode active_cpu_mode()
{
  static_assert(CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ == 80 || CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ == 160 ||
                    CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ == 240,
                "start-up CPU clock without a cpu_clock mode");
  switch (CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ)
  {
    case 80:
      return cpu_clock::Mode::Mhz80;
    case 160:
      return cpu_clock::Mode::Mhz160;
    default:
      return cpu_clock::Mode::Mhz240;
  }
}

// Value outside the mode enum: "no mode known", printed as "?".
constexpr cpu_clock::Mode kCpuModeUnknown = static_cast<cpu_clock::Mode>(0xFF);

// Base clock sets of the two screen states: active = the SDK start-up CPU clock and the board pixel clock,
// screen off = app_config.h (operator decision 2026-10-12).  The CPU clocks in effect come from the cpu_clock setting
// (s_clock_config, 1.11.0); the pixel clocks and the LCD reset only from here.
constexpr power::ScreenProfileConfig kClockConfig{active_cpu_mode(), board::kLcdPclkHz, cfg::kScreenOffCpu,
                                                  display::kScreenOffPclkHz};
// Clock sets with the CPU clock setting applied (power::with_cpu_setting, op. 2026-11-15).  Starts as the base sets
// (the SDK clock, the clock before the first settings read); written by init() and tick() (app loop), read by
// apply_cpu() and set_cpu_boost() (grenton task), all under s_mutex.
power::ScreenProfileConfig s_clock_config = kClockConfig;

// Profile in effect on the hardware: a field changes only after its call succeeded, so the next
// transition repeats a failed step.  Starts as the start-up state (screen on).  cpu is written by the
// app loop and by set_cpu_boost() (grenton task), so it is read and written only under s_mutex; the
// other fields belong to the app loop alone.
power::ScreenProfile s_hw_profile = power::screen_profile(power::State::Active, kClockConfig);
// Screen state whose CPU clock is in effect (set by the app loop when it changes the clocks) and the
// script-load boost (operator decision 2026-10-12).  Both under s_mutex.
power::State s_clock_state = power::State::Active;
bool s_cpu_boost = false;

bool s_applied_valid = false;
power::State s_applied = power::State::Active;
uint32_t s_backlight_due_ms = 0;
bool s_backlight_pending = false;
// Backlight level the policy wants and the time of the last write attempt (Z-866, A1-01): tick() writes it again
// every cfg::kBacklightRetryMs while the level in effect differs.  App loop only.
bool s_backlight_want = false;
uint32_t s_backlight_try_ms = 0;

// Wołane pod s_mutex. Supervisor (core) nie zna zasilania, więc blokadę snu
// na czas oceny nowego firmware ustawia tutaj odczyt jego stanu.
void sync_ota_verify_inhibit(uint32_t now)
{
  s_policy.set_inhibit(power::kInhibitOtaVerify, supervisor::ota_pending_verify(), now);
}

// Brings the policy to the inhibit bits requested through set_inhibit() (Z-157).  Called under s_mutex.
void sync_requested_inhibit(uint32_t now)
{
  s_policy.apply_inhibit(kRequestedInhibitBits, s_inhibit_requested.load(), now);
}

// True when the GT911 answered at start; always false on a board without touch (rule G3: no GT911 code there).
bool touch_ready()
{
  if constexpr (board::kFeatures.touch)
  {
    return gt911::ready();
  }
  else
  {
    return false;
  }
}

// True when the LCD driver runs; always false on a board without a display.
bool display_ready()
{
  if constexpr (board::kFeatures.display)
  {
    return display::ready();
  }
  else
  {
    return false;
  }
}

// Turns the backlight on or off and records the wanted level and the attempt time (a failed write is retried by
// tick(), Z-866); nothing on a board without a display.  App loop only.
void set_backlight(bool on, uint32_t now)
{
  s_backlight_want = on;
  s_backlight_try_ms = now;
  if constexpr (board::kFeatures.display)
  {
    display::set_backlight(on);
  }
}

// Writes the wanted backlight level again when the last write failed and the retry period passed (Z-866, A1-01);
// only while the panel runs (after display::shutdown() the backlight stays off).  App loop only.
void retry_backlight(uint32_t now)
{
  if constexpr (board::kFeatures.display)
  {
    if (display_ready() && power::backlight_retry_due(s_backlight_want, display::backlight_on(), s_backlight_pending,
                                                      now, s_backlight_try_ms, cfg::kBacklightRetryMs))
    {
      set_backlight(s_backlight_want, now);
    }
  }
  else
  {
    (void)now;
  }
}

// Resumes (true) or pauses (false) the ui rendering; nothing on a board without a display (no ui task).
void set_ui_active(bool on)
{
  if constexpr (board::kFeatures.display)
  {
    ui::set_active(on);
  }
  else
  {
    (void)on;
  }
}

// Wake timer of deep sleep [s] from the settings, cached by every policy_config() read (init, tick) so
// enter_deep_sleep(), which runs under s_mutex, needs no settings copy (audit A1-06, Z-874).  App loop writes, app
// loop reads; atomic for request() readers on other tasks.
std::atomic<uint32_t> s_wake_interval_s{0};

// Deep sleep needs the board feature (rule G3) and a wake source: the touch controller or the wake timer.
bool deep_sleep_possible(const settings::Settings &s)
{
  return board::kFeatures.deep_sleep && (touch_ready() || s.wake_interval_s != 0);
}

// Policy timings from the settings (also caches the wake timer, s_wake_interval_s).
power::PolicyConfig policy_config(const settings::Settings &s)
{
  s_wake_interval_s.store(s.wake_interval_s, std::memory_order_relaxed);
  power::PolicyConfig c;
  c.screen_off_after_ms = power::screen_off_delay_ms(board::kFeatures.display, s.screen_off_s);
  c.deep_sleep_after_ms = s.deep_sleep_s * 1000u;
  // bez źródła wybudzenia panel nie może zasnąć sam – obudziłby go tylko reset
  c.deep_sleep_auto = s.deep_sleep_auto && deep_sleep_possible(s);
  return c;
}

// Settings listener: only raises a flag; tick() applies the change (CLAUDE.md §2).
void on_config_changed(uint32_t changed)
{
  if ((changed & config_store::kChangedPower) != 0)
  {
    s_config_dirty.store(true);
  }
}

// Pauses the UI and hands over to the deep-sleep module, which never returns; nothing on a board without the
// deep_sleep feature (the policy never gets there: deep_sleep_possible() is false).  App loop only.
void enter_deep_sleep()
{
  if constexpr (board::kFeatures.deep_sleep)
  {
    supervisor::mark(supervisor::Task::App, supervisor::Stage::Power);
    set_ui_active(false);
    deep_sleep::enter(touch_ready(), s_wake_interval_s.load(std::memory_order_relaxed));
  }
}

// Sets the CPU clock and records it; a failure is logged (once per transition: one call each).
// Caller holds s_mutex.
void step_cpu(cpu_clock::Mode mode)
{
  if (cpu_clock::set(mode))
  {
    s_hw_profile.cpu = mode;
  }
  else
  {
    LOGW(kTag, "CPU clock %s refused", cpu_clock::mode_name(mode));
  }
}

// Clock mode of the cpu_clock setting; the base active clock for a text the settings model would refuse (never
// stored: validation rejects it).
cpu_clock::Mode cpu_setting(const settings::Settings &s)
{
  cpu_clock::Mode mode = kClockConfig.active_cpu;
  (void)power::cpu_mode_from_setting(s.cpu_clock, mode);
  return mode;
}

// Applies the CPU clock setting `setting`: new clock sets and, when the screen state and boost now want another
// clock, that clock at once (no restart).  One log line when the setting changes.  Caller holds s_mutex (app loop).
void apply_cpu_setting(cpu_clock::Mode setting)
{
  if (setting == s_clock_config.active_cpu)
  {
    return;
  }
  s_clock_config = power::with_cpu_setting(kClockConfig, setting);
  cpu_clock::Mode mode;
  if (power::cpu_step(s_clock_state, s_cpu_boost, s_hw_profile.cpu, s_clock_config, mode))
  {
    step_cpu(mode);
  }
  LOGI(kTag, "CPU clock setting %s, CPU %s", cpu_clock::mode_name(setting), cpu_clock::mode_name(s_hw_profile.cpu));
}

// Sets the LCD pixel clock and records it (display logs the failure).  Never asked without a display (the steps
// need a running panel), and compiled out there.
void step_pclk(uint32_t hz)
{
  if constexpr (board::kFeatures.display)
  {
    if (display::set_pclk(hz))
    {
      s_hw_profile.pclk_hz = hz;
    }
  }
  else
  {
    (void)hz;
  }
}

// Holds or releases the ST7262 reset and records it (display logs the failure); true when it changed.
bool step_lcd_reset(bool held)
{
  if constexpr (board::kFeatures.display)
  {
    if (!display::set_panel_reset(held))
    {
      return false;
    }
    s_hw_profile.lcd_reset = held;
    return true;
  }
  else
  {
    (void)held;
    return false;
  }
}

// Passes the Wi-Fi power save request to the net task and records it (the call only stores a flag and
// cannot fail; the net task applies and logs the mode).
void step_wifi_power_save(bool on)
{
  net::set_power_save(on);
  s_hw_profile.wifi_power_save = on;
}

// Profile in effect with `cpu` in place of the shared cpu field, so the app loop compares the fields
// it owns without reading cpu outside the lock.  App loop only.
power::ScreenProfile app_profile(cpu_clock::Mode cpu)
{
  return power::ScreenProfile{cpu, s_hw_profile.pclk_hz, s_hw_profile.lcd_reset, s_hw_profile.wifi_power_save};
}

// Enters the CPU clock of screen state `state` under s_mutex (bounded wait): records the state for
// set_cpu_boost() and sets the clock the state and the boost call for (lib/power/power_policy cpu_step).
// `cpu` gets the clock in effect afterwards.  Returns true when the clock changed.  A busy lock is logged
// and leaves the clock as it is until the next transition.  App loop only.
bool apply_cpu(power::State state, cpu_clock::Mode &cpu)
{
  rtos::MutexLock lock(s_mutex, kLockWait);
  if (!lock.locked())
  {
    LOGW(kTag, "CPU clock for %s skipped (lock busy)", power::state_name(state));
    cpu = kCpuModeUnknown;
    return false;
  }
  s_clock_state = state;
  cpu_clock::Mode mode;
  const bool step = power::cpu_step(state, s_cpu_boost, s_hw_profile.cpu, s_clock_config, mode);
  if (step)
  {
    step_cpu(mode);
  }
  cpu = s_hw_profile.cpu;
  return step;
}

// Logs the clock profile now in effect, CPU clock `cpu` (called once per transition that changed
// something).  Only with a display: without one the pixel clock and LCD reset do not exist and the clocks change once
// at start, so the line is not built (Z-797).  App loop only.
void log_profile(cpu_clock::Mode cpu)
{
  if constexpr (!board::kFeatures.display)
  {
    return;
  }
  LOGI(kTag, "clocks: CPU %s, pixel clock %lu kHz, LCD reset %s", cpu_clock::mode_name(cpu),
       static_cast<unsigned long>(s_hw_profile.pclk_hz / 1000u), s_hw_profile.lcd_reset ? "held" : "released");
}

// Screen off: LCD reset held, then the slow pixel clock, then the low CPU clock (kept at the active one
// while a script load boosts it), then the Wi-Fi power save request (only fields that differ from the
// hardware; without a panel only the CPU and Wi-Fi).  Called after the backlight is off and the UI
// paused.  Every step runs even when an earlier one failed.  App loop only.
void lower_clocks()
{
  const power::ScreenProfile next = power::screen_profile(power::State::ScreenOff, kClockConfig);
  // The CPU step is apply_cpu's: the comparison here covers only the fields the app loop owns.
  const power::ScreenProfileSteps st =
      power::screen_profile_steps(app_profile(next.cpu), next, display_ready());
  if (st.lcd_reset)
  {
    step_lcd_reset(true);
  }
  if (st.pclk)
  {
    step_pclk(next.pclk_hz);
  }
  cpu_clock::Mode cpu = kCpuModeUnknown;
  const bool cpu_changed = apply_cpu(power::State::ScreenOff, cpu);
  if (st.wifi_power_save)
  {
    step_wifi_power_save(next.wifi_power_save);
  }
  if (st.lcd_reset || st.pclk || cpu_changed)
  {
    log_profile(cpu);
  }
}

// Wake: Wi-Fi power save off first (the net task wakes the radio in its next pass), then the CPU clock
// up (the rest runs faster), then the pixel clock (switches at the next VSYNC),
// then the LCD reset released.  Returns true when the reset was released now, so the caller waits for
// the ST7262 start-up before the backlight.  Every step runs even when an earlier one failed.  App loop.
bool raise_clocks()
{
  const power::ScreenProfile next = power::screen_profile(power::State::Active, kClockConfig);
  // The CPU step is apply_cpu's: the comparison here covers only the fields the app loop owns.
  const power::ScreenProfileSteps st =
      power::screen_profile_steps(app_profile(next.cpu), next, display_ready());
  if (st.wifi_power_save)
  {
    step_wifi_power_save(next.wifi_power_save);
  }
  cpu_clock::Mode cpu = kCpuModeUnknown;
  const bool cpu_changed = apply_cpu(power::State::Active, cpu);
  if (st.pclk)
  {
    step_pclk(next.pclk_hz);
  }
  const bool released = st.lcd_reset && step_lcd_reset(false);
  if (st.lcd_reset || st.pclk || cpu_changed)
  {
    log_profile(cpu);
  }
  return released;
}

// Applies the stored module-output backlight request, if any, to the policy (Z-866, A1-05); a refused one is logged.
// Called under s_mutex (cluplug task or app loop).  Without a display nothing stores a request (the backlight channel
// needs one, Z-803), so the body is not built (Z-797).
void apply_backlight_request(uint32_t now)
{
  if constexpr (!board::kFeatures.display)
  {
    return;
  }
  bool on = false;
  const auto p = static_cast<power::PendingBacklight>(
      s_backlight_request.exchange(static_cast<uint8_t>(power::PendingBacklight::None)));
  if (!power::pending_backlight_level(p, on))
  {
    return;
  }
  s_backlight_busy_logged.store(false);
  const power::RequestResult r = s_policy.request_backlight(on, now);
  if (r == power::RequestResult::Inhibited || r == power::RequestResult::InvalidInState)
  {
    LOGI(kTag, "backlight %s from the CLU project: %s", on ? "on" : "off", power::request_result_name(r));
  }
}

// Executes a state change of the policy (backlight, UI); deep sleep never returns (where the board
// has it).  App loop only.
void apply(power::State state, uint32_t now)
{
  if (s_applied_valid && state == s_applied)
  {
    return;
  }
  const power::State before = s_applied;
  const bool first = !s_applied_valid;
  s_applied = state;
  s_applied_valid = true;
  switch (state)
  {
  case power::State::Active:
  {
    const bool reset_released = raise_clocks();
    set_ui_active(true);
    // Backlight only after the ST7262 started and a frame was drawn: no flash of old content.
    s_backlight_pending = true;
    s_backlight_due_ms =
        now + power::wake_backlight_delay_ms(reset_released, cfg::kScreenWakeSettleMs, cfg::kBacklightOnDelayMs);
    break;
  }
  case power::State::ScreenOff:
    // Without a display the policy never leaves Active (no screen-off delay, ScreenOff requests refused, no backlight
    // channel): the screen-off step is not built there (Z-797).
    if constexpr (board::kFeatures.display)
    {
      s_backlight_pending = false;
      set_backlight(false, now);
      set_ui_active(false);
      // The RGB transfer keeps running: IDF 5.4 cannot stop the panel without a DISP line
      // (esp_lcd_panel_disp_on_off -> ESP_ERR_NOT_SUPPORTED, log of 0.1.69).
      lower_clocks();
    }
    break;
  case power::State::DeepSleep:
    // Reached only from ScreenOff or a request that needs deep_sleep_possible() (Z-797).
    if constexpr (board::kFeatures.deep_sleep)
    {
      enter_deep_sleep();
    }
    break;
  }
  if (first)
  {
    LOGI(kTag, "state %s", power::state_name(state));
  }
  else
  {
    LOGI(kTag, "%s -> %s", power::state_name(before), power::state_name(state));
  }
}

} // namespace

// API text of a wake cause.
const char *wake_cause_name(WakeCause c)
{
  switch (c)
  {
  case WakeCause::PowerOn:
    return "power-on/reset";
  case WakeCause::Touch:
    return "touch";
  case WakeCause::Timer:
    return "timer";
  case WakeCause::Other:
    return "other";
  }
  return "?";
}

// Reads the wake cause and creates the policy (timer wake-up starts with the screen off).
void init()
{
  if (s_mutex == nullptr)
  {
    s_mutex = xSemaphoreCreateMutexStatic(&s_mutex_buf);
  }
  // Without the deep_sleep feature there is no sleep to wake from: every start is a power-on or reset.
  if constexpr (board::kFeatures.deep_sleep)
  {
    s_wake_cause = deep_sleep::read_wake_cause();
    if (s_wake_cause == WakeCause::Touch)
    {
      // After sleep the touch INT pin is still in the RTC domain: hand it back to the GT911 driver.
      deep_sleep::release_touch_wake_pin();
    }
  }
  // Settings read before the power lock into a heap block (audit A1-06, Z-874: no 1 KB Settings in this frame, no
  // power -> config lock nesting); without memory the default policy starts and tick() applies the settings.
  power::PolicyConfig config;
  cpu_clock::Mode cpu = kClockConfig.active_cpu;
  {
    const psram::Array<settings::Settings> s = config_store::copy();
    if (s)
    {
      config = policy_config(s[0]);
      cpu = cpu_setting(s[0]);
    }
    else
    {
      s_config_dirty.store(true);
    }
  }
  // wybudzenie timerem: ekran zostaje zgaszony, panel zaśnie ponownie po
  // czasie snu, chyba że ktoś go dotknie
  const power::State initial = power::start_state(s_wake_cause == WakeCause::Timer, board::kFeatures.display);
  {
    rtos::MutexLock lock(s_mutex, kLockWait);
    // At start nobody else holds the mutex; a failed take is reported and the default policy stays (the listener
    // still applies the settings on their next change).
    if (!lock.locked())
    {
      LOGE(kTag, "init: power mutex not taken, default policy kept");
      config_store::add_listener(on_config_changed);
      return;
    }
    const uint32_t now = millis();
    s_policy = power::Policy(config, now, initial);
    apply_cpu_setting(cpu);
    sync_ota_verify_inhibit(now);
    sync_requested_inhibit(now);
  }
  config_store::add_listener(on_config_changed);
  LOGI(kTag, "wake cause: %s, initial state %s", wake_cause_name(s_wake_cause), power::state_name(initial));
}

// App loop step: settings and activity flags, automatic transitions, delayed backlight on.
void tick()
{
  const uint32_t now = millis();
  // Settings are read before the power lock (Z-866, A1-06: no power -> config lock nesting) into a heap block (no
  // 1 KB Settings on the loopTask stack); without memory the flag stays set and the next pass tries again.
  bool config_ready = false;
  power::PolicyConfig config;
  cpu_clock::Mode cpu = kClockConfig.active_cpu;
  if (s_config_dirty.exchange(false))
  {
    const psram::Array<settings::Settings> s = config_store::copy();
    config_ready = static_cast<bool>(s);
    if (config_ready)
    {
      config = policy_config(s[0]);
      cpu = cpu_setting(s[0]);
    }
    else
    {
      s_config_dirty.store(true);
    }
  }
  power::State state;
  {
    rtos::MutexLock lock(s_mutex, kLockWait);
    if (!lock.locked())
    {
      if (config_ready)
      {
        s_config_dirty.store(true);
      }
      return;
    }
    if (config_ready)
    {
      s_policy.set_config(config, now);
      apply_cpu_setting(cpu);
    }
    apply_backlight_request(now);
    if (s_activity.exchange(false))
    {
      s_policy.note_activity(now);
    }
    sync_ota_verify_inhibit(now);
    sync_requested_inhibit(now);
    s_inhibit_busy_logged.store(false);
    state = s_policy.update(now);
  }
  apply(state, now);
  if (s_backlight_pending && ms_clock::reached(now, s_backlight_due_ms))
  {
    s_backlight_pending = false;
    set_backlight(true, now);
  }
  retry_backlight(now);
}

// Asks tick() to recompute the policy configuration.
void refresh_config()
{
  s_config_dirty.store(true);
}

// Touch activity from the UI task: a flag, no lock.
void note_activity()
{
  s_activity.store(true);
}

// Request from the web page or another task, under the mutex (bounded wait; busy = Inhibited).  The deep-sleep check
// reads the settings before the lock (Z-866, A1-06: no power -> config lock nesting, no Settings on the stack).
power::RequestResult request(Action action)
{
  const uint32_t now = millis();
  bool sleep_possible = false;
  if (action == Action::DeepSleep)
  {
    const psram::Array<settings::Settings> s = config_store::copy();
    if (!s)
    {
      return power::RequestResult::Inhibited;
    }
    sleep_possible = deep_sleep_possible(s[0]);
  }
  rtos::MutexLock lock(s_mutex, kLockWait);
  if (!lock.locked())
  {
    return power::RequestResult::Inhibited;
  }
  switch (action)
  {
  case Action::ScreenOff:
    // No screen to turn off on a board without a display.
    if constexpr (!board::kFeatures.display)
    {
      return power::RequestResult::InvalidInState;
    }
    return s_policy.request_screen_off(now);
  case Action::Wake:
    return s_policy.request_wake(now);
  case Action::DeepSleep:
    if (!sleep_possible)
    {
      LOGW(kTag, "deep sleep refused: no wake source (touch not ready, timer off)");
      return power::RequestResult::InvalidInState;
    }
    return s_policy.request_deep_sleep(now);
  }
  return power::RequestResult::InvalidInState;
}

// Backlight channel of the ESP32 plugin: on = wake the screen, off = turn it off (the policy decides
// whether the timer and touch also act, decision 2026-10-10).  The request is stored first (Z-866, A1-05) and applied
// now when the lock is free, else by tick() on its next pass (logged once per episode).  A refused request (e.g.
// screen inhibited during OTA) is logged and dropped.  Called from the cluplug task, only on a board with a display
// (backlight channel); elsewhere the body is not built (Z-797).
void request_backlight(bool on)
{
  if constexpr (!board::kFeatures.display)
  {
    return;
  }
  s_backlight_request.store(static_cast<uint8_t>(power::pending_backlight(on)));
  rtos::MutexLock lock(s_mutex, kLockWait);
  if (!lock.locked())
  {
    if (!s_backlight_busy_logged.exchange(true))
    {
      LOGW(kTag, "backlight %s from the CLU project delayed (lock busy)", on ? "on" : "off");
    }
    return;
  }
  apply_backlight_request(millis());
}

// Hands the screen to the bound module output or takes it back; logged on every change.  false = lock
// busy, nothing changed.  Called only on a board with a display (backlight channel); elsewhere true without effect
// and the body is not built (Z-797).
bool set_backlight_external(bool on)
{
  if constexpr (!board::kFeatures.display)
  {
    return true;
  }
  {
    rtos::MutexLock lock(s_mutex, kLockWait);
    if (!lock.locked())
    {
      // The caller retries every cycle: log only the first failure of a run.
      if (!s_owner_busy_logged.exchange(true))
      {
        LOGW(kTag, "backlight owner change delayed (lock busy)");
      }
      return false;
    }
    s_owner_busy_logged.store(false);
    if (s_policy.external_backlight() == on)
    {
      return true;
    }
    s_policy.set_external_backlight(on, millis());
  }
  LOGI(kTag, "backlight %s", on ? "owned by a module output" : "back under screen-off control");
  return true;
}

// Records the inhibit bits in the request (never lost, Z-157) and applies the request to the policy now
// when the lock is free; with a busy lock tick() applies it on its next pass (logged once per episode).
void set_inhibit(uint32_t bits, bool on)
{
  if (on)
  {
    s_inhibit_requested.fetch_or(bits & kRequestedInhibitBits);
  }
  else
  {
    s_inhibit_requested.fetch_and(~(bits & kRequestedInhibitBits));
  }
  rtos::MutexLock lock(s_mutex, kLockWait);
  if (!lock.locked())
  {
    if (!s_inhibit_busy_logged.exchange(true))
    {
      LOGW(kTag, "inhibit change delayed to the next tick (lock busy)");
    }
    return;
  }
  sync_requested_inhibit(millis());
}

// Script-load boost (operator decision 2026-10-12): records it under s_mutex and, while the screen-off
// clocks are in effect, sets the CPU at once (on -> active clock, off -> screen-off clock).  A busy lock
// is logged and the boost stays as it was.  Any task.
void set_cpu_boost(bool on)
{
  rtos::MutexLock lock(s_mutex, kLockWait);
  if (!lock.locked())
  {
    LOGW(kTag, "CPU boost %s skipped (lock busy)", on ? "on" : "off");
    return;
  }
  s_cpu_boost = on;
  cpu_clock::Mode mode;
  if (power::cpu_step(s_clock_state, on, s_hw_profile.cpu, s_clock_config, mode))
  {
    step_cpu(mode);
    LOGI(kTag, "CPU %s (script load %s)", cpu_clock::mode_name(s_hw_profile.cpu), on ? "starts" : "ended");
  }
}

// Grenton integration active: blocks deep sleep only (D-07).
void set_grenton_inhibit(bool on)
{
  set_inhibit(power::kInhibitGrenton, on);
}

// Copy of the state for the web page.
Status status()
{
  Status st{};
  st.wake_cause = s_wake_cause;
  rtos::MutexLock lock(s_mutex, kLockWait);
  if (lock.locked())
  {
    const uint32_t now = millis();
    st.state = s_policy.state();
    st.next_transition_ms = s_policy.ms_until_next_transition(now);
    st.inhibit_mask = s_policy.inhibit_mask();
    st.backlight_external = s_policy.external_backlight();
    st.cpu_mode = s_hw_profile.cpu;
    st.read_ok = true;
  }
  else
  {
    st.state = power::State::Active;
    st.next_transition_ms = UINT32_MAX;
    st.cpu_mode = kCpuModeUnknown;
  }
  return st;
}

} // namespace power_manager
