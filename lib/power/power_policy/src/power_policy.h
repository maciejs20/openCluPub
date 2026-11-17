#pragma once

// Polityka zasilania panelu – decyduje KIEDY zmienić tryb, nie dotyka sprzętu.
//
// Czysta logika (bez Arduino/FreeRTOS) – testowana na PC (test/native_power_policy).
// Wykonanie decyzji (podświetlenie, wstrzymanie UI, głęboki sen) należy do
// src/power/power_manager.cpp. Klasa nie jest bezpieczna wątkowo.
//
// Stany:
//   Active    – ekran włączony, UI renderuje.
//   ScreenOff – podświetlenie wyłączone, UI wstrzymane, sieć i WWW działają;
//               dotyk wybudza (do Active).
//   DeepSleep – stan końcowy: menedżer usypia układ (wybudzenie = restart).
//
// Przejścia automatyczne (czasy liczone od ostatniej aktywności użytkownika):
//   Active    -> ScreenOff  po screen_off_after_ms (0 = nigdy),
//   ScreenOff -> DeepSleep  po deep_sleep_after_ms od wygaszenia ekranu
//                           (0 = nigdy; wymaga deep_sleep_auto).
// Blokady (inhibit) – np. trwająca aktualizacja OTA – wstrzymują przejścia
// automatyczne i ręczne usypianie; po zdjęciu ostatniej blokady liczniki
// startują od nowa. Blokady z kInhibitDeepSleepOnly wstrzymują wyłącznie
// głęboki sen – ekran gaśnie i zapala się normalnie.
//
// Czas: milisekundy z licznika 32-bitowego (millis()); arytmetyka odporna
// na przepełnienie (różnice bez znaku).

#include <cstdint>

#include "cpu_clock_plan.h"

namespace power
{

enum class State : uint8_t
{
  Active = 0,
  ScreenOff,
  DeepSleep,
};

// API text of a state ("active", "screen_off", "deep_sleep").
const char *state_name(State s);

struct PolicyConfig
{
  uint32_t screen_off_after_ms = 60000;
  uint32_t deep_sleep_after_ms = 0;
  bool deep_sleep_auto = false;
};

// Bity blokad – można łączyć.
enum Inhibit : uint32_t
{
  kInhibitNone = 0,
  kInhibitOta = 1u << 0,      // aktualizacja firmware
  kInhibitUiHold = 1u << 1,   // ekran wymaga ciągłej pracy (np. test dotyku)
  kInhibitExternal = 1u << 2, // żądanie z API (np. tryb serwisowy)
  // Nowy firmware czeka na potwierdzenie: wybudzenie z głębokiego snu przechodzi
  // przez bootloader, który obraz w stanie PENDING_VERIFY odrzuca (rollback).
  kInhibitOtaVerify = 1u << 3,
  // Integracja Grenton aktywna (D-07): wygaszanie ekranu działa, głęboki sen nie.
  kInhibitGrenton = 1u << 4,
};

// Blokady, które wstrzymują tylko głęboki sen (nie wygaszanie ekranu).
constexpr uint32_t kInhibitDeepSleepOnly = kInhibitOtaVerify | kInhibitGrenton;

enum class RequestResult : uint8_t
{
  Accepted = 0,
  AlreadyInState,
  Inhibited,
  InvalidInState, // np. żądanie po wejściu w DeepSleep
};

// API text of a request result ("accepted", "already", "inhibited", "invalid").
const char *request_result_name(RequestResult r);

class Policy
{
public:
  // `initial` pozwala zacząć od ScreenOff (np. wybudzenie z głębokiego snu
  // timerem – panel nie zapala ekranu, jeśli nikt go nie dotknął).
  Policy(const PolicyConfig &config, uint32_t now_ms, State initial = State::Active);

  // New timings; timers restart from `now_ms`.
  void set_config(const PolicyConfig &config, uint32_t now_ms);
  // Current timings.
  const PolicyConfig &config() const { return config_; }

  // Aktywność użytkownika (dotyk, przycisk): wybudza ekran i zeruje liczniki.
  void note_activity(uint32_t now_ms);

  // Requests from the web page, the power API or the panel screen; the result says whether the
  // state changed and why not.  While the backlight is external both answer Inhibited.
  RequestResult request_screen_off(uint32_t now_ms);
  RequestResult request_wake(uint32_t now_ms);

  // Backlight channel of the ESP32 plugin: on = Active, off = ScreenOff.  Without an external
  // backlight it works like request_wake / request_screen_off ("last event wins"); with it, it is the
  // only thing that changes the screen.  Turning the screen off still respects the screen inhibits.
  RequestResult request_backlight(bool on, uint32_t now_ms);

  // Decision 2026-10-10: a module output bound to the backlight channel takes the screen from this
  // policy.  While `on`: no screen-off timer, a touch does not wake the screen, manual screen
  // requests are refused; only request_backlight() changes it (deep sleep and its timer stay as
  // they are).  Back to `off` (the output unbound): our control returns – the screen wakes and the
  // screen-off timer starts from `now_ms`.
  void set_external_backlight(bool on, uint32_t now_ms);
  // True while a module output controls the backlight.
  bool external_backlight() const { return external_backlight_; }
  RequestResult request_deep_sleep(uint32_t now_ms);

  // Sets (on) or clears inhibit bits.
  void set_inhibit(uint32_t bits, bool on, uint32_t now_ms);
  // Brings the bits of `managed` to their state in `wanted`; bits outside `managed` stay as they are
  // (Z-157: the power manager keeps the requested bits in an atomic and applies them here on every
  // tick, so a request made while the lock was busy is never lost).  Set and cleared bits go through
  // set_inhibit(), so the timers restart when the last inhibit goes.  No change -> nothing happens.
  void apply_inhibit(uint32_t managed, uint32_t wanted, uint32_t now_ms);
  // Current inhibit bits.
  uint32_t inhibit_mask() const { return inhibit_; }

  // Przelicza przejścia automatyczne; zwraca stan bieżący.
  State update(uint32_t now_ms);
  // Current state.
  State state() const { return state_; }

  // Czas od wejścia w bieżący stan.
  uint32_t ms_in_state(uint32_t now_ms) const { return now_ms - state_since_ms_; }
  // Czas do najbliższego przejścia automatycznego; UINT32_MAX = brak.
  uint32_t ms_until_next_transition(uint32_t now_ms) const;

private:
  void enter(State s, uint32_t now_ms);
  bool screen_off_timer_enabled() const { return config_.screen_off_after_ms != 0; }
  bool deep_sleep_timer_enabled() const { return config_.deep_sleep_auto && config_.deep_sleep_after_ms != 0; }
  bool screen_inhibited() const { return (inhibit_ & ~kInhibitDeepSleepOnly) != kInhibitNone; }
  bool deep_sleep_inhibited() const { return inhibit_ != kInhibitNone; }

  PolicyConfig config_;
  State state_;
  uint32_t state_since_ms_;
  uint32_t last_activity_ms_;
  uint32_t inhibit_ = kInhibitNone;
  bool external_backlight_ = false;
};

// Backlight channel of the ESP32 plugin (docs/clu-plugins.md 3.3): the DOUT value from Grenton as
// a screen request.  Edge rule (decision 2026-10-09, now used only without an owner): a change to 1
// wakes the screen, a change to 0 turns it off; the level starts at 0 (the safe value).  With an
// owner (a bound module output, decision 2026-10-10) see the `exclusive` overload below.
struct BacklightChannel
{
  bool level = false;  // last level seen
  bool synced = false; // exclusive mode: the current level was requested at least once
};

enum class BacklightRequest : uint8_t
{
  None = 0, // level unchanged: nothing to do
  On,       // request_wake()
  Off,      // request_screen_off()
};

// Returns the request for a new channel level and remembers the level.
BacklightRequest backlight_channel_update(BacklightChannel &ch, bool level);

// The same with the ownership of decision 2026-10-10: when `exclusive` (a module output is bound to
// the backlight) the first call after taking control (or after a reset of `ch`) requests the level
// itself, also 0, so the screen follows the output at once; later calls request only changes.
// Without `exclusive` it is the edge rule above and the next exclusive call syncs again.
BacklightRequest backlight_channel_update(BacklightChannel &ch, bool level, bool exclusive);

// Clock profile of one power state: CPU clock, LCD pixel clock, whether the ST7262 is held in reset and
// whether the Wi-Fi modem may sleep.  Pure data; src/power/power_manager.cpp applies it.
struct ScreenProfile
{
  cpu_clock::Mode cpu;
  uint32_t pclk_hz;
  bool lcd_reset;       // true = LCD_RST held low (controller off, the RGB stream keeps running)
  bool wifi_power_save; // true = modem sleep allowed (consumed by the network module)
};

// The two clock sets: screen on and screen off (the values come from app_config.h).
struct ScreenProfileConfig
{
  cpu_clock::Mode active_cpu;
  uint32_t active_pclk_hz;
  cpu_clock::Mode screen_off_cpu;
  uint32_t screen_off_pclk_hz;
};

// Profile of state `s`: Active -> active clocks, reset released, no power save; ScreenOff and DeepSleep
// -> screen-off clocks, reset held, power save on.
ScreenProfile screen_profile(State s, const ScreenProfileConfig &c);

// Which hardware calls a transition needs: the fields of `next` that differ from `last`.  `has_panel`
// false (image without a screen or a panel that failed to start) keeps the CPU clock and the Wi-Fi
// power save request, which do not depend on the screen.
struct ScreenProfileSteps
{
  bool cpu;
  bool pclk;
  bool lcd_reset;
  bool wifi_power_save; // the power save request to the network module changes
};

// Steps from `last` (profile in effect on the hardware) to `next`.
ScreenProfileSteps screen_profile_steps(const ScreenProfile &last, const ScreenProfile &next, bool has_panel);

// CPU clock mode to set now: true and `out` when the mode in effect differs, false otherwise.  The wanted mode is the
// active one while `state` is Active or while scripts load (`boost`, operator decision 2026-10-12: the load
// budget was measured at the active clock), otherwise the screen-off one.  `state` is the screen state
// whose clocks are in effect (or being entered), `current` the CPU clock mode in effect.
bool cpu_step(State state, bool boost, cpu_clock::Mode current, const ScreenProfileConfig &c, cpu_clock::Mode &out);

// Clock mode of the cpu_clock setting text (1.11.0): "80", "160", "240", "auto"; false, `out` untouched, for any
// other text (also nullptr).
bool cpu_mode_from_setting(const char *text, cpu_clock::Mode &out);

// Lower-power of two clock modes, order 80 < auto < 160 < 240 (auto may run between 80 and 240 MHz, so it draws
// less than a fixed 160 or 240 and more than a fixed 80).  A value outside the enum counts as the highest.
cpu_clock::Mode lower_power_cpu(cpu_clock::Mode a, cpu_clock::Mode b);

// Clock sets with the CPU clock setting `setting` (op. 2026-11-15): the active CPU clock is the setting; the
// screen-off one is the lower-power of the setting and `base.screen_off_cpu` (80 stays 80, 160/240 go to auto).
// The pixel clocks come from `base` unchanged.
ScreenProfileConfig with_cpu_setting(const ScreenProfileConfig &base, cpu_clock::Mode setting);

// Delay of the backlight after a wake: the ST7262 start-up `settle_ms` is added only when the reset was
// released in this transition; `on_delay_ms` (one frame drawn) is always waited.
uint32_t wake_backlight_delay_ms(bool reset_released, uint32_t settle_ms, uint32_t on_delay_ms);

// Backlight retry (Z-866, A1-01): true when the wanted level `want` differs from the last level set successfully
// (`applied`), no wake delay is pending (`wake_pending`: the delayed switch-on decides then) and at least `retry_ms`
// passed since the last attempt at `last_try_ms` (wrap-safe).
bool backlight_retry_due(bool want, bool applied, bool wake_pending, uint32_t now, uint32_t last_try_ms,
                         uint32_t retry_ms);

// Backlight request of a module output kept until the app loop applies it (Z-866, A1-05), stored as one byte in an
// atomic: None = nothing waiting.
enum class PendingBacklight : uint8_t
{
  None,
  Off,
  On,
};

// Pending request for level `on`.
PendingBacklight pending_backlight(bool on);

// True when `p` holds a request; its level goes to `on` (unchanged for None).
bool pending_backlight_level(PendingBacklight p, bool &on);

// Screen-off delay of the policy (PolicyConfig::screen_off_after_ms): the setting `screen_off_s` in ms on a board
// with a display, 0 (never) on a board without one - there is no screen to turn off.
uint32_t screen_off_delay_ms(bool has_display, uint32_t screen_off_s);

// State the policy starts in: a timer wake-up on a board with a display starts with the screen off (the panel
// sleeps again unless touched); every other start, and every start without a display, is Active.
State start_state(bool timer_wake, bool has_display);

// Length of one LCD frame in microseconds, rounded up, for a pixel clock and the total line length and
// line count (visible + porches + sync).  pclk 0 -> UINT32_MAX (no frame ever ends), also on overflow.
constexpr uint32_t lcd_frame_us(uint32_t pclk_hz, uint32_t h_total, uint32_t v_total)
{
  if (pclk_hz == 0)
  {
    return UINT32_MAX;
  }
  const uint64_t clocks_us = static_cast<uint64_t>(h_total) * v_total * 1000000u;
  const uint64_t us = (clocks_us + pclk_hz - 1) / pclk_hz;
  return us > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(us);
}

} // namespace power
