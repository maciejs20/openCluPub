// SmartPanel UI thread (tfbus_smartpanel.h; SMART_PANEL_FM_4 7.0.6 `ui_task` 0x7464 with its Ghidra-split parts
// `disp_task_frag_*` 0x7d4c..0x7e12): the SD check of the first pass (sp_state.h kBootSdMs), boot screens (logo
// 1000 ms, version 2000 ms), the status-screen waits of
// 0x31 sub 0x1D, the configuration wait (11 x 1000 ms, then the flash copy, or the flash copy written), and the main
// loop: FreeDraw window, crossed-"CLU" blink, hint and gesture time-out, display time-out, the display-off loop,
// one free-draw op per pass and the redraw.  The SD check finds no update image (I-33).
#include "tfbus_smartpanel.h"

namespace tfbus::smartpanel
{

// One pass of the UI thread.
void Model::ui_thread(uint32_t now_ms) noexcept
{
  switch (ui_stage_)
  {
  case UiStage::Booting:
    // The SD check ended (pass() runs no thread before): the logo and its 1000 ms.
    ui_timer_.start_ms(now_ms, detail::kLogoMs);
    ui_stage_ = UiStage::Logo;
    return;
  case UiStage::Logo:
    if (ui_timer_.expired(now_ms))
    {
      ui_timer_.start_ms(now_ms, detail::kVersionMs);
      ui_stage_ = UiStage::Version;
    }
    return;
  case UiStage::Version:
    if (ui_timer_.expired(now_ms))
    {
      ui_net_chain(0, now_ms);
    }
    return;
  case UiStage::NetAp:
  case UiStage::NetConnecting:
  case UiStage::NetConnected:
  case UiStage::NetEmergency:
    ui_net_wait(now_ms);
    return;
  case UiStage::ConfigWait:
    if (ui_timer_.expired(now_ms))
    {
      ui_config_wait(now_ms);
    }
    return;
  case UiStage::Main:
    ui_main(now_ms);
    return;
  }
}

// The status-screen steps after the version screen, from step `from` on: 0 "Active AP" (modes 2, 3) shown until the
// mode changes; 1 "WiFi connecting" (1) until it changes; 2 "WiFi connected" (4 or 8) for 2000 ms; 3 "Emergency
// mode" (8) until it changes; then the configuration wait starts at once.
void Model::ui_net_chain(uint8_t from, uint32_t now_ms) noexcept
{
  if (from <= 0 && (net_state_ == detail::kNetApA || net_state_ == detail::kNetApB))
  {
    ui_stage_ = UiStage::NetAp;
    return;
  }
  if (from <= 1 && net_state_ == detail::kNetConnecting)
  {
    ui_stage_ = UiStage::NetConnecting;
    return;
  }
  if (from <= 2 && (net_state_ == detail::kNetConnected || net_state_ == detail::kNetEmergency))
  {
    ui_timer_.start_ms(now_ms, detail::kStatusShownMs);
    ui_stage_ = UiStage::NetConnected;
    return;
  }
  if (from <= 3 && net_state_ == detail::kNetEmergency)
  {
    ui_stage_ = UiStage::NetEmergency;
    return;
  }
  cfg_wait_cnt_ = 0;
  ui_config_wait(now_ms);
}

// The status-screen waits: each ends when its mode changed (or its 2000 ms passed) and continues the chain.
void Model::ui_net_wait(uint32_t now_ms) noexcept
{
  switch (ui_stage_)
  {
  case UiStage::NetAp:
    if (net_state_ != detail::kNetApA && net_state_ != detail::kNetApB)
    {
      ui_net_chain(1, now_ms);
    }
    return;
  case UiStage::NetConnecting:
    if (net_state_ != detail::kNetConnecting)
    {
      ui_net_chain(2, now_ms);
    }
    return;
  case UiStage::NetConnected:
    if (ui_timer_.expired(now_ms))
    {
      ui_net_chain(3, now_ms);
    }
    return;
  default:
    if (net_state_ != detail::kNetEmergency)
    {
      cfg_wait_cnt_ = 0;
      ui_config_wait(now_ms);
    }
    return;
  }
}

// One check of the configuration wait: while nothing was received, fewer than 11 steps passed and the status mode
// is not 9, the next 1000 ms step (the beep after the 10th step is not played: no buzzer, A-116); else the end.
void Model::ui_config_wait(uint32_t now_ms) noexcept
{
  if (!cfg_received_ && cfg_wait_cnt_ < detail::kConfigWaitSteps && net_state_ != detail::kNetFreeDrawAny)
  {
    ++cfg_wait_cnt_;
    ui_timer_.start_ms(now_ms, detail::kConfigWaitStepMs);
    ui_stage_ = UiStage::ConfigWait;
    return;
  }
  ui_config_done(now_ms);
}

// End of the wait: without a configuration the flash copy is loaded and the first page with a type != 0 chosen;
// with one the flash copy is packed and written when it changed.  Then the page lock opens, the page is entered and
// shown, and the main loop starts with its tail (one free-draw op, the redraw).
void Model::ui_config_done(uint32_t now_ms) noexcept
{
  uint8_t nr = page_nr_;
  if (!cfg_received_)
  {
    cfg_load_flash();
    for (uint8_t i = 0; i < detail::kPages; ++i)
    {
      if (pages_[i].type != 0)
      {
        nr = static_cast<uint8_t>(i + 1);
        break;
      }
    }
  }
  else
  {
    cfg_save_flash();
  }
  page_nr_ = nr;
  page_lock_ = false;
  page_set_state(1, now_ms);
  page_set_state(6, now_ms);
  ui_stage_ = UiStage::Main;
  ui_tail(now_ms);
}

// A pass of the main loop: the display-off loop (free-draw ops only, until a wake turns the OLED on again), or the
// timers and the tail.
void Model::ui_main(uint32_t now_ms) noexcept
{
  if (ui_off_loop_)
  {
    if (display_off_)
    {
      fdraw_exec_next(now_ms);
      return;
    }
    oled_on_ = true;
    ui_off_loop_ = false;
    ui_tail(now_ms);
    return;
  }
  if (ui_main_timers(now_ms))
  {
    fdraw_exec_next(now_ms);
    ui_off_loop_ = true;
    return;
  }
  ui_tail(now_ms);
}

// The timers of the main loop in their order; returns true when the display went off.  The FreeDraw window end
// shows what was drawn (op 5 queued, the 200 Hz beep not played) with a CLU, or the time-out screen without one.
bool Model::ui_main_timers(uint32_t now_ms) noexcept
{
  if (fdraw_timer_.expired(now_ms))
  {
    fdraw_timer_.stop();
    if (!clu_lost_)
    {
      std::array<uint8_t, detail::kFdrawOpLen> op{};
      op[0] = 5;
      fdraw_push(op);
    }
    else
    {
      page_set_state(5, now_ms);
    }
  }
  if (blink_timer_.expired(now_ms))
  {
    redraw_ = true;
  }
  if (ui_timer_.expired(now_ms))
  {
    ui_timer_.stop();
    if (page_state_ == detail::kStateHint)
    {
      page_set_state(6, now_ms);
    }
    else
    {
      redraw_ = true;
    }
    gesture_flags_ = 0;
  }
  return display_timer_.expired(now_ms) && display_timeout(now_ms);
}

// The end of a pass: one free-draw op, then the redraw.
void Model::ui_tail(uint32_t now_ms) noexcept
{
  fdraw_exec_next(now_ms);
  redraw(now_ms);
}

}  // namespace tfbus::smartpanel
