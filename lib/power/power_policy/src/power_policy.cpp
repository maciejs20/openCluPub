// Power policy of the panel (lib/power/power_policy): state machine Active / ScreenOff / DeepSleep with
// timers and inhibits, plus the backlight channel of the ESP32 plugin and the clock profile of each state.
// Decides only; the power manager in src/power executes the decisions.  Pure logic, tested natively.

#include "power_policy.h"

#include <cstring>

namespace power
{

// API text of a state.
const char *state_name(State s)
{
  switch (s)
  {
  case State::Active:
    return "active";
  case State::ScreenOff:
    return "screen_off";
  case State::DeepSleep:
    return "deep_sleep";
  }
  return "?";
}

// API text of a request result.
const char *request_result_name(RequestResult r)
{
  switch (r)
  {
  case RequestResult::Accepted:
    return "accepted";
  case RequestResult::AlreadyInState:
    return "already";
  case RequestResult::Inhibited:
    return "inhibited";
  case RequestResult::InvalidInState:
    return "invalid";
  }
  return "?";
}

// Starts in `initial` (DeepSleep is not a valid start: Active instead); timers count from `now_ms`.
Policy::Policy(const PolicyConfig &config, uint32_t now_ms, State initial)
    : config_(config), state_(initial), state_since_ms_(now_ms), last_activity_ms_(now_ms)
{
  if (state_ == State::DeepSleep)
  {
    state_ = State::Active; // stan końcowy nie może być początkowym
  }
}

// New timings; the timers restart from now so a settings change never puts the panel to sleep at once.
void Policy::set_config(const PolicyConfig &config, uint32_t now_ms)
{
  config_ = config;
  // nowe czasy liczone od teraz – zmiana ustawień nie może natychmiast uśpić
  last_activity_ms_ = now_ms;
  if (state_ == State::ScreenOff)
  {
    state_since_ms_ = now_ms;
  }
}

// User activity: restarts the timers and wakes the screen from ScreenOff (not while a module output
// owns the backlight).  Ignored in DeepSleep.
void Policy::note_activity(uint32_t now_ms)
{
  if (state_ == State::DeepSleep)
  {
    return;
  }
  last_activity_ms_ = now_ms;
  if (state_ == State::ScreenOff && !external_backlight_)
  {
    enter(State::Active, now_ms);
  }
}

// Turns the screen off on request (Active only, not while the screen is inhibited or owned by a
// module output).
RequestResult Policy::request_screen_off(uint32_t now_ms)
{
  if (external_backlight_ && state_ != State::DeepSleep)
  {
    return RequestResult::Inhibited;
  }
  switch (state_)
  {
  case State::DeepSleep:
    return RequestResult::InvalidInState;
  case State::ScreenOff:
    return RequestResult::AlreadyInState;
  case State::Active:
    break;
  }
  if (screen_inhibited())
  {
    return RequestResult::Inhibited;
  }
  enter(State::ScreenOff, now_ms);
  return RequestResult::Accepted;
}

// Wakes the screen on request; in Active it only restarts the screen-off timer.  Refused while a module
// output owns the backlight.
RequestResult Policy::request_wake(uint32_t now_ms)
{
  if (external_backlight_ && state_ != State::DeepSleep)
  {
    return RequestResult::Inhibited;
  }
  switch (state_)
  {
  case State::DeepSleep:
    return RequestResult::InvalidInState;
  case State::Active:
    last_activity_ms_ = now_ms;
    return RequestResult::AlreadyInState;
  case State::ScreenOff:
    break;
  }
  last_activity_ms_ = now_ms;
  enter(State::Active, now_ms);
  return RequestResult::Accepted;
}

// Backlight channel request: the manual rules without an owner, a direct state change with one.
RequestResult Policy::request_backlight(bool on, uint32_t now_ms)
{
  if (!external_backlight_)
  {
    return on ? request_wake(now_ms) : request_screen_off(now_ms);
  }
  if (state_ == State::DeepSleep)
  {
    return RequestResult::InvalidInState;
  }
  const State want = on ? State::Active : State::ScreenOff;
  if (state_ == want)
  {
    return RequestResult::AlreadyInState;
  }
  // An OTA or a screen test keeps the screen on even against the module output.
  if (!on && screen_inhibited())
  {
    return RequestResult::Inhibited;
  }
  last_activity_ms_ = now_ms;
  enter(want, now_ms);
  return RequestResult::Accepted;
}

// Gives the screen to a module output or takes it back; taking it back wakes the screen and restarts
// the screen-off timer, so the panel never stays dark without a way to wake it.
void Policy::set_external_backlight(bool on, uint32_t now_ms)
{
  if (on == external_backlight_)
  {
    return;
  }
  external_backlight_ = on;
  if (on || state_ == State::DeepSleep)
  {
    return;
  }
  last_activity_ms_ = now_ms;
  if (state_ == State::ScreenOff)
  {
    enter(State::Active, now_ms);
  }
}

// Enters deep sleep on request unless any inhibit is set.
RequestResult Policy::request_deep_sleep(uint32_t now_ms)
{
  if (state_ == State::DeepSleep)
  {
    return RequestResult::AlreadyInState;
  }
  if (deep_sleep_inhibited())
  {
    return RequestResult::Inhibited;
  }
  enter(State::DeepSleep, now_ms);
  return RequestResult::Accepted;
}

// Sets or clears inhibit bits; the end of an inhibit restarts the timer it held.
void Policy::set_inhibit(uint32_t bits, bool on, uint32_t now_ms)
{
  const bool screen_before = screen_inhibited();
  const bool deep_sleep_before = deep_sleep_inhibited();
  inhibit_ = on ? (inhibit_ | bits) : (inhibit_ & ~bits);
  // Koniec blokady: liczniki od nowa, żeby panel nie zgasł ani nie zasnął
  // natychmiast po np. zakończonej (nieudanej) aktualizacji. Każdy licznik
  // osobno – blokada tylko głębokiego snu nie wstrzymuje wygaszania ekranu.
  if (screen_before && !screen_inhibited())
  {
    last_activity_ms_ = now_ms;
  }
  if (deep_sleep_before && !deep_sleep_inhibited() && state_ == State::ScreenOff)
  {
    state_since_ms_ = now_ms;
  }
}

// Sets the bits wanted but missing and clears the managed bits not wanted; the others stay.
void Policy::apply_inhibit(uint32_t managed, uint32_t wanted, uint32_t now_ms)
{
  const uint32_t target = (inhibit_ & ~managed) | (wanted & managed);
  const uint32_t add = target & ~inhibit_;
  const uint32_t clear = inhibit_ & ~target;
  if (add != kInhibitNone)
  {
    set_inhibit(add, true, now_ms);
  }
  if (clear != kInhibitNone)
  {
    set_inhibit(clear, false, now_ms);
  }
}

// Applies the automatic transitions due at `now_ms` and returns the current state.
State Policy::update(uint32_t now_ms)
{
  if (state_ == State::Active && !external_backlight_ && !screen_inhibited() && screen_off_timer_enabled() &&
      (now_ms - last_activity_ms_) >= config_.screen_off_after_ms)
  {
    enter(State::ScreenOff, now_ms);
  }
  if (state_ == State::ScreenOff && !deep_sleep_inhibited() && deep_sleep_timer_enabled() &&
      (now_ms - state_since_ms_) >= config_.deep_sleep_after_ms)
  {
    enter(State::DeepSleep, now_ms);
  }
  return state_;
}

// Time until the next automatic transition; UINT32_MAX when none is due.
uint32_t Policy::ms_until_next_transition(uint32_t now_ms) const
{
  switch (state_)
  {
  case State::Active:
  {
    if (external_backlight_ || screen_inhibited() || !screen_off_timer_enabled())
    {
      return UINT32_MAX;
    }
    const uint32_t elapsed = now_ms - last_activity_ms_;
    return elapsed >= config_.screen_off_after_ms ? 0 : config_.screen_off_after_ms - elapsed;
  }
  case State::ScreenOff:
  {
    if (deep_sleep_inhibited() || !deep_sleep_timer_enabled())
    {
      return UINT32_MAX;
    }
    const uint32_t elapsed = now_ms - state_since_ms_;
    return elapsed >= config_.deep_sleep_after_ms ? 0 : config_.deep_sleep_after_ms - elapsed;
  }
  case State::DeepSleep:
    break;
  }
  return UINT32_MAX;
}

// Enters state `s` and records when.
void Policy::enter(State s, uint32_t now_ms)
{
  state_ = s;
  state_since_ms_ = now_ms;
}

// A request only on a change of the level: the level itself is not re-applied, so the screen-off
// timer and a touch can change the screen in between ("last event wins", decision 2026-10-09).
BacklightRequest backlight_channel_update(BacklightChannel &ch, bool level)
{
  if (level == ch.level)
  {
    return BacklightRequest::None;
  }
  ch.level = level;
  return level ? BacklightRequest::On : BacklightRequest::Off;
}

// Exclusive mode requests the level once after taking control, then only changes; the shared mode
// keeps the edge rule and marks the channel for a new sync.
BacklightRequest backlight_channel_update(BacklightChannel &ch, bool level, bool exclusive)
{
  if (!exclusive)
  {
    ch.synced = false;
    return backlight_channel_update(ch, level);
  }
  if (!ch.synced)
  {
    ch.synced = true;
    ch.level = level;
    return level ? BacklightRequest::On : BacklightRequest::Off;
  }
  return backlight_channel_update(ch, level);
}

// Profile of a state from the two clock sets.
ScreenProfile screen_profile(State s, const ScreenProfileConfig &c)
{
  if (s == State::Active)
  {
    return ScreenProfile{c.active_cpu, c.active_pclk_hz, false, false};
  }
  return ScreenProfile{c.screen_off_cpu, c.screen_off_pclk_hz, true, true};
}

// Field-by-field difference; without a panel only the CPU clock is a step.
ScreenProfileSteps screen_profile_steps(const ScreenProfile &last, const ScreenProfile &next, bool has_panel)
{
  ScreenProfileSteps st{};
  st.cpu = last.cpu != next.cpu;
  st.pclk = has_panel && last.pclk_hz != next.pclk_hz;
  st.lcd_reset = has_panel && last.lcd_reset != next.lcd_reset;
  st.wifi_power_save = last.wifi_power_save != next.wifi_power_save;
  return st;
}

// Active clock while the screen is on or a script load boosts it; a change only when it differs.
bool cpu_step(State state, bool boost, cpu_clock::Mode current, const ScreenProfileConfig &c, cpu_clock::Mode &out)
{
  const cpu_clock::Mode want = state == State::Active || boost ? c.active_cpu : c.screen_off_cpu;
  if (want == current)
  {
    return false;
  }
  out = want;
  return true;
}

// Text of the setting to its mode; the four texts of the settings model only.
bool cpu_mode_from_setting(const char *text, cpu_clock::Mode &out)
{
  struct Entry
  {
    const char *text;
    cpu_clock::Mode mode;
  };
  static constexpr Entry kEntries[] = {{"80", cpu_clock::Mode::Mhz80},
                                       {"160", cpu_clock::Mode::Mhz160},
                                       {"240", cpu_clock::Mode::Mhz240},
                                       {"auto", cpu_clock::Mode::Auto}};
  if (text == nullptr)
  {
    return false;
  }
  for (const Entry &e : kEntries)
  {
    if (std::strcmp(text, e.text) == 0)
    {
      out = e.mode;
      return true;
    }
  }
  return false;
}

namespace
{

// Power rank of a clock mode: 80 < auto < 160 < 240; a value outside the enum ranks highest.
uint8_t cpu_power_rank(cpu_clock::Mode m)
{
  switch (m)
  {
    case cpu_clock::Mode::Mhz80:
      return 0;
    case cpu_clock::Mode::Auto:
      return 1;
    case cpu_clock::Mode::Mhz160:
      return 2;
    case cpu_clock::Mode::Mhz240:
      return 3;
  }
  return 4;
}

} // namespace

// The mode with the lower power rank (`a` on a tie).
cpu_clock::Mode lower_power_cpu(cpu_clock::Mode a, cpu_clock::Mode b)
{
  return cpu_power_rank(b) < cpu_power_rank(a) ? b : a;
}

// Base clock sets with the active CPU clock replaced by the setting and the screen-off one capped by it.
ScreenProfileConfig with_cpu_setting(const ScreenProfileConfig &base, cpu_clock::Mode setting)
{
  ScreenProfileConfig c = base;
  c.active_cpu = setting;
  c.screen_off_cpu = lower_power_cpu(setting, base.screen_off_cpu);
  return c;
}

// Backlight delay after a wake (start-up time only after a released reset).
uint32_t wake_backlight_delay_ms(bool reset_released, uint32_t settle_ms, uint32_t on_delay_ms)
{
  return (reset_released ? settle_ms : 0u) + on_delay_ms;
}

// A differing level with no wake delay pending, once the retry period passed.
bool backlight_retry_due(bool want, bool applied, bool wake_pending, uint32_t now, uint32_t last_try_ms,
                         uint32_t retry_ms)
{
  return want != applied && !wake_pending && (now - last_try_ms) >= retry_ms;
}

// The stored form of a request.
PendingBacklight pending_backlight(bool on)
{
  return on ? PendingBacklight::On : PendingBacklight::Off;
}

// Decodes a stored request.
bool pending_backlight_level(PendingBacklight p, bool &on)
{
  if (p == PendingBacklight::None)
  {
    return false;
  }
  on = p == PendingBacklight::On;
  return true;
}

// The setting in ms with a display, never (0) without one.
uint32_t screen_off_delay_ms(bool has_display, uint32_t screen_off_s)
{
  return has_display ? screen_off_s * 1000u : 0u;
}

// ScreenOff only for a timer wake-up with a display.
State start_state(bool timer_wake, bool has_display)
{
  return timer_wake && has_display ? State::ScreenOff : State::Active;
}

} // namespace power
