// IO_MODULE_DIN_8 model (tfbus_io8.h): the inputs: Inertion filters, the change flag and report latch, the DL edge
// check and SET_INERTIA.
#include "tfbus_io8.h"

namespace tfbus::io8
{

// `din_init` 0x2E34: each filter at its power-up state (output 1, cleared window, N 2), reported mask 0, change flag
// set, no latch before the first STATUS reply.
void Model::din_reset() noexcept
{
  for (din_module_filter::ModuleFilter &f : filters_)
  {
    f.reset_power_up(din_module_filter::FilterKind::Io8, sample_ms_);
  }
  levels_ = 0;
  reported_ = 0;
  din_changed_ = true;
  report_sent_ = false;
}

// `din_sample_all` 0x2C64 and the filter evaluation of `din_poll` 0x2DE0: a level that differs from the last one sets
// the change flag; then the latch step.
void Model::sample(uint8_t active, uint32_t now_ms) noexcept
{
  uint8_t levels = 0;
  for (uint8_t i = 0; i < kChannels; ++i)
  {
    (void)filters_[i].sample((active & (1U << i)) != 0);
    if (filters_[i].output())
    {
      levels = static_cast<uint8_t>(levels | (1U << i));
    }
  }
  if (levels != levels_)
  {
    levels_ = levels;
    din_changed_ = true;
  }
  din_step(now_ms);
}

// `din_poll` tail: while the change flag is set, `din_latch_mask` 0x2D18 copies the filtered mask into the reported
// one only when the last report was sent (and clears both flags), and `din_dl_notify` 0x2D9C passes the levels to the
// DL edge check on every pass.
void Model::din_step(uint32_t now_ms) noexcept
{
  if (!din_changed_)
  {
    return;
  }
  const uint8_t levels = inputs();
  if (report_sent_)
  {
    reported_ = levels;
    din_changed_ = false;
    report_sent_ = false;
  }
  dl_edges(levels, now_ms);
}

// `dl_din_edges` 0x2908, only in DL mode: a rise starts the hold time with event ON waiting for it; a fall with no
// event waiting gives TOGGLE when within the hold time (the hold is dropped), else OFF; a fall while an event still
// waits only takes the level.
void Model::dl_edges(uint8_t levels, uint32_t now_ms) noexcept
{
  if (!dl_active_)
  {
    return;
  }
  for (uint8_t i = 0; i < kChannels; ++i)
  {
    DinDl &d = din_dl_[i];
    const bool level = (levels & (1U << i)) != 0;
    if (level == d.level)
    {
      continue;
    }
    if (!d.level)
    {
      d.press_ms = now_ms;
      d.hold = true;
      d.event = kDlOn;
    }
    else if (!d.ready)
    {
      d.ready = true;
      if (now_ms - d.press_ms <= kDlHoldMs)
      {
        d.event = kDlToggle;
        d.hold = false;
      }
      else
      {
        d.event = kDlOff;
      }
    }
    d.level = level;
  }
}

// `proto_obj_set_inertia` 0x2312: data `type ch value`; type 0 (DI) sets the window and ACKs, another type NACKs.
// A record shorter than 3 bytes or a channel >= 8 is skipped without a reply (A-134).
link::RecordResult Model::set_inertia(const link::Record &r) noexcept
{
  if (r.byte_nr < 3)
  {
    return link::RecordResult::Unknown;
  }
  if (r.data[0] != 0)
  {
    return link::RecordResult::Nack;
  }
  if (r.data[1] >= kChannels)
  {
    return link::RecordResult::Unknown;
  }
  filters_[r.data[1]].set_inertia(r.data[2]);
  return link::RecordResult::Ack;
}

}  // namespace tfbus::io8
