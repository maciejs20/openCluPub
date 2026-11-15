// SmartPanel CLU supervision and DistributedLogic (tfbus_smartpanel.h; SMART_PANEL_FM_4 7.0.6 `sys.c` `link_poll`
// 0x8a8a, `link_set_state` 0x8990, `link_on_state_change` 0x7ed0, `link_on_clu_frame` 0x89e4, `cfg_set_defaults`
// 0x6a58; `dl.c` `dl_track_key` 0x89f6, `dl_send` 0x8a68).  NO CLU starts more than 5000 ms after the last contact
// (or the power-on) at a 100 ms link step; the CLU's return restarts the module (A-113: the owner's reset).
#include "tfbus_smartpanel.h"

#include "tfbus_reply.h"

namespace tfbus::smartpanel
{

namespace
{

// DL ids: group 1 sends 0xFF00 + quarter, group 0 nothing (`dl_send`).
constexpr uint16_t kDlQuarterBase = 0xFF00;
// DL values: 1 hold, 2 short release (toggle), 0 release after a hold.
constexpr uint8_t kDlHold = 1;
constexpr uint8_t kDlToggle = 2;
constexpr uint8_t kDlRelease = 0;

// Sends one DistributedLogic broadcast `AA FF F1 id_lo id_hi value XOR` (`tfb_send_f1_broadcast` 0xda90).
void dl_send(uint8_t q, uint16_t group, uint8_t value, link::ReplySink &sink) noexcept
{
  if (group == 0)
  {
    return;
  }
  link::Frame f;
  link::build_dl_broadcast(group == 1 ? static_cast<uint16_t>(kDlQuarterBase + q) : group, value, f);
  sink.send(f);
}

}  // namespace

// `link_on_clu_frame`: the contact time; the change back to "present" after NO CLU is the module's restart.
bool Model::on_contact(uint32_t now_ms) noexcept
{
  contact_ms_ = now_ms;
  return clu_lost_;
}

// `link_poll`: a step when more than 100 ms passed since the last; NO CLU when more than 5000 ms passed since the
// contact; in NO CLU with DL armed the DistributedLogic sends.
void Model::link_poll(uint32_t now_ms, link::ReplySink &dl_sink) noexcept
{
  if (now_ms - link_ms_ <= detail::kLinkPollMs)
  {
    return;
  }
  link_ms_ = now_ms;
  if (!clu_lost_)
  {
    if (now_ms - contact_ms_ > detail::kNoCluMs)
    {
      link_lost(now_ms);
    }
    return;
  }
  if (dl_armed_ == 1)
  {
    dl_poll(now_ms, dl_sink);
  }
}

// `link_set_state(1)` + `link_on_state_change(1)`: the PANEL settings back to their defaults (Calibration kept),
// the flash copy loaded; a thermostat page drops State and polls at once; else every button momentary (with the
// key modes of the shown page), a redraw, and a FreeDraw page shown again.
void Model::link_lost(uint32_t now_ms) noexcept
{
  clu_lost_ = true;
  const int8_t calibration = cfg_.calibration;
  cfg_ = detail::PanelConfig{};
  cfg_.calibration = calibration;
  cfg_load_flash();
  if (cur_type() == detail::kPageThermostat)
  {
    therm_on_display_lost(now_ms);
    return;
  }
  set_mode_mask(0xFFFF, 0, now_ms);
  redraw_ = true;
  page_fdraw_reshow(true, now_ms);
}

// `dl_track_key` for quarter q, event 1 press / 0 release, only in NO CLU with DL armed: a press notes its time and
// value 1 (hold); a release not yet sent within 200 ms gives 2 (toggle), later 0.
void Model::dl_track_key(uint8_t q, uint8_t ev, uint32_t now_ms) noexcept
{
  if (!clu_lost_ || dl_armed_ != 1)
  {
    return;
  }
  detail::DlQuarter &d = dl_[q % detail::kQuarters];
  if (ev == 1)
  {
    d.press_ms = now_ms;
    d.held = true;
    d.value = kDlHold;
    return;
  }
  if (d.pending)
  {
    return;
  }
  d.pending = true;
  if (now_ms - d.press_ms <= detail::kDlHoldMs)
  {
    d.value = kDlToggle;
    d.held = false;
    return;
  }
  d.value = kDlRelease;
}

// The DL part of `link_poll`: a key held more than 200 ms sends its value (1, or 0 when it was released meanwhile)
// once; a pending release sends its value.  No ACK and no repeat.
void Model::dl_poll(uint32_t now_ms, link::ReplySink &dl_sink) noexcept
{
  for (uint8_t q = 0; q < detail::kQuarters; ++q)
  {
    detail::DlQuarter &d = dl_[q];
    if (now_ms - d.press_ms > detail::kDlHoldMs && d.held)
    {
      d.pending = false;
      d.held = false;
      dl_send(q, d.group, d.value, dl_sink);
    }
    if (d.pending)
    {
      dl_send(q, d.group, d.value, dl_sink);
      d.pending = false;
    }
  }
}

}  // namespace tfbus::smartpanel
