// SmartPanel model (tfbus_smartpanel.h): construction, the power-on state (`main` 0x6200: bss cleared, then
// `cfg_set_defaults` 0x6a58, `disp_init` 0x7f9c with `page_init` 0xb2dc and `therm_init` 0xc5a0, `io_init` 0x87ac
// with `touch_init` 0xb8f0, `tfb_init` 0x6602, `link_init` 0x8a40), the main loop (`sched_run` over the threads in
// their registration order: thermostat, UI, the four LED threads, I/O; then `link_poll`) and its next deadline.
//
// Cleaning mode: while its counter runs, `io_task` 0x8454 loops inside its own pass (ADC, outputs, the countdown)
// without returning to the scheduler, so the other threads and `link_poll` stop, except while a beep plays (the beep
// wait returns to the scheduler).  The model reproduces that; the link's own main-loop part (`tfb_poll`: SEEK reply,
// receive reset) is run by the owner.
#include "tfbus_smartpanel.h"
#include "ms_clock.h"

namespace tfbus::smartpanel
{

namespace
{

// Passes of one poll() at most: one per waiting free-draw op plus the redraw.
constexpr int kMaxPasses = detail::kFdrawSlots + 2;
// The display-off time `disp_init` starts (a 5000 ms literal, not ProximityTimeout).
constexpr uint32_t kBootDisplayMs = 5000;

// Smaller of two times.
uint32_t min_ms(uint32_t a, uint32_t b) noexcept
{
  return a < b ? a : b;
}

}  // namespace

// Power-on state at now_ms; the stored copy plays the module's flash.
Model::Model(const FlashCopy *stored, uint32_t now_ms) noexcept
{
  if (stored != nullptr)
  {
    flash_ = *stored;
  }
  power_on(now_ms);
}

// The module's restart: everything but the flash copy, the operator values and the beep count back to power-on.
void Model::reset(uint32_t now_ms) noexcept
{
  power_on(now_ms);
}

// RAM after the module's boot (reset at reset_ms, tick 0 kBootMs later); every field of the state is set here.
void Model::power_on(uint32_t reset_ms) noexcept
{
  const uint32_t now_ms = reset_ms + detail::kBootMs;
  boot_ms_ = now_ms;
  cfg_ = detail::PanelConfig{};
  buttons_.fill(detail::Button{});
  for (auto &g : gest_icons_)
  {
    g.fill(0);
  }
  pages_.fill(detail::Page{});
  for (detail::Page &p : pages_)
  {
    p.type = detail::kPageUnset;
  }
  keys_.fill(detail::TouchKey{});
  phys_.fill(false);
  leds_.fill(detail::QuarterLed{});
  for (detail::QuarterLed &l : leds_)
  {
    l.blink_ms = now_ms;
  }
  dl_.fill(detail::DlQuarter{});
  blk_a_.fill(0);
  blk_b_.fill(0);
  blk_c_.fill(0);
  pend_a_ = true;
  pend_b_ = false;
  pend_c_ = false;
  out_mask_ = 0;
  out_chg_ = 0;
  power_on_ui(now_ms);
  clu_lost_ = false;
  contact_ms_ = now_ms;
  link_ms_ = now_ms;
  dl_armed_ = 0;
  temp_ = detail::Sensor{};
  light_ = detail::Sensor{};
  adc_timer_.start_ms(now_ms, detail::kAdcStepMs);
  clean_cnt_ = 0;
  suppress_ = false;
  beep_running_ = false;
  beep_end_ms_ = 0;
  prox_timer_.start_ms(now_ms, detail::kProxNextMs);
  prox_measuring_ = false;
  prox_invalid_ = false;
  prox_last_ = 0;
  therm_ = ::smartpanel::ThermPage{};
  therm_req_count_ = 0;
  therm_inflight_set_ = false;
  therm_lost_timer_.stop();
  therm_timing_.wait_from_send = true;
  flash_new_ = false;
  touch_thresholds();
}

// The UI part of the power-on state (`disp_init`, `page_init`; the first `ui_task` pass blocks in the SD check,
// then starts the logo timer).
void Model::power_on_ui(uint32_t now_ms) noexcept
{
  ui_stage_ = UiStage::Booting;
  boot_ui_ms_ = now_ms + detail::kBootSdMs;
  ui_timer_.stop();
  fdraw_timer_.stop();
  blink_timer_.stop();
  display_timer_.start_ms(now_ms, kBootDisplayMs);
  page_state_ = detail::kStateLeft;
  display_off_ = true;
  oled_on_ = true;
  ui_off_loop_ = false;
  draw_pending_ = false;
  redraw_ = true;
  page_lock_ = true;
  cfg_received_ = false;
  page_nr_ = 0;
  prev_page_ = 0;
  pending_page_ = 0;
  gesture_flags_ = 0;
  net_state_ = detail::kNetNone;
  net_text_.fill(0);
  cfg_wait_cnt_ = 0;
  noclu_blink_ = false;
  prox_reported_ = false;
  fdraw_ = detail::FdrawQueue{};
  draw_clear();
  shown_.count = 0;
  ++shown_gen_;
  shown_free_draw_ = false;
}

// Main loop passes at now_ms until no op or redraw waits.
void Model::poll(uint32_t now_ms, link::ReplySink &dl_sink) noexcept
{
  for (int i = 0; i < kMaxPasses; ++i)
  {
    pass(now_ms, dl_sink);
    if (!work_waiting(now_ms))
    {
      return;
    }
  }
}

// One pass of the main loop.
void Model::pass(uint32_t now_ms, link::ReplySink &dl_sink) noexcept
{
  if (!running(now_ms) || (ui_stage_ == UiStage::Booting && !ms_clock::reached(now_ms, boot_ui_ms_)))
  {
    return;
  }
  if (beep_running_ && ms_clock::reached(now_ms, beep_end_ms_))
  {
    beep_running_ = false;
  }
  if (main_blocked())
  {
    io_thread(now_ms);
    return;
  }
  therm_thread(now_ms);
  ui_thread(now_ms);
  for (uint8_t q = 0; q < detail::kQuarters; ++q)
  {
    led_thread(q, now_ms);
  }
  io_thread(now_ms);
  link_poll(now_ms, dl_sink);
}

// True while the cleaning loop of `io_task` keeps the other threads from running (no beep playing).
bool Model::main_blocked() const noexcept
{
  return clean_cnt_ != 0 && !beep_running_;
}

// Work for the next pass at once: a free-draw op the UI runs, a redraw, a key the scan changes (only while no
// cleaning runs: io_thread scans keys only then), a LED blink to start, a thermostat request or change.
bool Model::work_waiting(uint32_t now_ms) const noexcept
{
  if (main_blocked())
  {
    return false;
  }
  const bool ui = ui_stage_ == UiStage::Main;
  if ((ui && fdraw_.count != 0) || (ui && !ui_off_loop_ && redraw_) || (ui_off_loop_ && !display_off_))
  {
    return true;
  }
  for (uint8_t q = 0; q < detail::kQuarters; ++q)
  {
    if ((clean_cnt_ == 0 && scan_changes(q)) || (!leds_[q].blinking && (leds_[q].mode & 0x09) != 0))
    {
      return true;
    }
  }
  return therm_ms_left(now_ms) == 0;
}

// True when the key scan of quarter q would change its value or its bistable edge.
bool Model::scan_changes(uint8_t q) const noexcept
{
  const detail::TouchKey &k = keys_[q];
  const bool active = phys_[q];
  if (k.mode == 0)
  {
    return (k.value != 3 || active) && k.value != (active ? 1 : 0);
  }
  return k.mode == 1 && active != k.edge;
}

// The earliest module deadline: link step, ADC step, LED phase, UI timers (boot and main), thermostat glue, the beep
// end of a blocked cleaning loop; 0 when work waits.
uint32_t Model::ms_to_next_poll(uint32_t now_ms) const noexcept
{
  if (!running(now_ms))
  {
    return boot_ms_ - now_ms;
  }
  if (ui_stage_ == UiStage::Booting)
  {
    const auto d = static_cast<int32_t>(boot_ui_ms_ - now_ms);
    return d <= 0 ? 0 : static_cast<uint32_t>(d);
  }
  if (work_waiting(now_ms))
  {
    return 0;
  }
  uint32_t m = adc_timer_.ms_left(now_ms);
  if (main_blocked())
  {
    return m;
  }
  if (beep_running_)
  {
    const auto d = static_cast<int32_t>(beep_end_ms_ - now_ms);
    m = min_ms(m, d <= 0 ? 0 : static_cast<uint32_t>(d));
  }
  const uint32_t link_elapsed = now_ms - link_ms_;
  m = min_ms(m, link_elapsed > detail::kLinkPollMs ? 0 : detail::kLinkPollMs + 1 - link_elapsed);
  for (const detail::QuarterLed &l : leds_)
  {
    if (l.blinking)
    {
      const uint32_t e = now_ms - l.blink_ms;
      m = min_ms(m, e > detail::kBlinkPhaseMs ? 0 : detail::kBlinkPhaseMs + 1 - e);
    }
  }
  m = min_ms(m, therm_ms_left(now_ms));
  return min_ms(m, ui_ms_left(now_ms));
}

// The UI thread's next deadline: the boot timers (the status-screen waits other than "WiFi connected" wait for a
// mode change), nothing in the display-off loop, else hint/gesture, FreeDraw window, display time-out and the
// crossed-"CLU" blink (an expired blink timer only repeats an unchanged redraw).
uint32_t Model::ui_ms_left(uint32_t now_ms) const noexcept
{
  if (ui_stage_ != UiStage::Main)
  {
    const bool timed = ui_stage_ == UiStage::Logo || ui_stage_ == UiStage::Version ||
                       ui_stage_ == UiStage::NetConnected || ui_stage_ == UiStage::ConfigWait;
    return timed ? ui_timer_.ms_left(now_ms) : UINT32_MAX;
  }
  if (ui_off_loop_)
  {
    return UINT32_MAX;
  }
  uint32_t m = min_ms(ui_timer_.ms_left(now_ms), fdraw_timer_.ms_left(now_ms));
  m = min_ms(m, display_timer_.ms_left(now_ms));
  return blink_timer_.expired(now_ms) ? m : min_ms(m, blink_timer_.ms_left(now_ms));
}

}  // namespace tfbus::smartpanel
