// IO_MODULE_DIN_8 model (tfbus_io8.h): DistributedLogic: the DL tick (save of changed groups, DL entry after the CLU
// silence, input events), the own-output and group rules, received 0xF1 events and SET_SM_GROUP.
#include "tfbus_io8.h"

#include "tfbus_reply.h"

namespace tfbus::io8
{

namespace
{

// SET_SM_GROUP data: channel, kind (0 input, 1 output), group LE16 (`proto_obj_set_sm_group` 0x2386).
constexpr uint8_t kGroupLen = 4;
constexpr uint8_t kKindDin = 0;
constexpr uint8_t kKindDout = 1;

// True for a broadcast group the own outputs follow (`dl_apply_group`: 2..0xFEFF).
bool group_applies(uint16_t group) noexcept
{
  return group >= kDlFirstGroup && group < kDlGroupEnd;
}

}  // namespace

// `dl_init` 0x2B1A: groups from the stored block, DL state cleared, mode off, nothing dirty, CLU seen now.
void Model::dl_reset() noexcept
{
  groups_ = stored_;
  for (uint8_t i = 0; i < kChannels; ++i)
  {
    din_dl_[i] = DinDl{};
    dout_dl_[i] = false;
  }
  dl_active_ = false;
  dl_dirty_ = false;
  dl_dirty_ms_ = tick0_ms_;
  dl_tick_ms_ = tick0_ms_;
  clu_seen_ms_ = tick0_ms_;
}

// `dl_poll` 0x2B70, a tick when more than 10 ms passed: a save of the groups 500 ms after the last change (only when
// they differ from the stored ones, `cfg_save_dl_block` 0x2696); outside DL mode the entry after more than 5000 ms
// without contact (that tick ends there); in DL mode every input's events, then the latch re-armed.
void Model::dl_poll(uint32_t now_ms, link::ReplySink &sink) noexcept
{
  if (now_ms - dl_tick_ms_ <= kDlTickMs)
  {
    return;
  }
  dl_tick_ms_ = now_ms;
  if (dl_dirty_ && now_ms - dl_dirty_ms_ > kDlSaveDelayMs)
  {
    dl_dirty_ = false;
    uint8_t now_block[kGroupsBytes];
    uint8_t old_block[kGroupsBytes];
    pack_groups(groups_, now_block);
    pack_groups(stored_, old_block);
    bool differs = false;
    for (std::size_t i = 0; i < kGroupsBytes; ++i)
    {
      differs = differs || now_block[i] != old_block[i];
    }
    if (differs)
    {
      stored_ = groups_;
      save_due_ = true;
    }
  }
  if (!dl_active_)
  {
    dl_active_ = now_ms - clu_seen_ms_ > kDlCluSilenceMs;
    return;
  }
  for (uint8_t ch = 0; ch < kChannels; ++ch)
  {
    DinDl &d = din_dl_[ch];
    if (d.hold && now_ms - d.press_ms > kDlHoldMs)
    {
      d.ready = false;
      d.hold = false;
      dl_dispatch(ch, sink);
    }
    if (d.ready)
    {
      dl_dispatch(ch, sink);
      d.ready = false;
    }
  }
  report_sent_ = true;
}

// One input event by the input's group: 0 nothing, 1 the own output of the same number, else a 0xF1 broadcast and
// the own outputs of that group.
void Model::dl_dispatch(uint8_t ch, link::ReplySink &sink) noexcept
{
  const uint16_t group = groups_.din[ch];
  const uint8_t event = din_dl_[ch].event;
  if (group == 0)
  {
    return;
  }
  if (group == kDlLocalGroup)
  {
    dl_apply_local(ch, event);
    return;
  }
  link::Frame f;
  link::build_dl_broadcast(group, event, f);
  sink.send(f);
  on_dl_event(group, event);
}

// `dl_apply_local` 0x2A3A: only when output `ch` has group 1 too.
void Model::dl_apply_local(uint8_t ch, uint8_t event) noexcept
{
  if (dl_active_ && groups_.dout[ch] == kDlLocalGroup)
  {
    dl_apply(ch, event);
  }
}

// `dl_apply_group` 0x29B8 (also for 0xF1 of other modules, `proto_req_dl_event` 0x22FA): in DL mode, every own output
// of the group.
void Model::on_dl_event(uint16_t group, uint8_t event) noexcept
{
  if (!dl_active_ || !group_applies(group))
  {
    return;
  }
  for (uint8_t ch = 0; ch < kChannels; ++ch)
  {
    if (groups_.dout[ch] == group)
    {
      dl_apply(ch, event);
    }
  }
}

// One event on output `ch`: OFF and ON set the output and its DL state; TOGGLE flips the DL state (not the output's
// real state, which the CLU may have changed) and drives the output to it; another event does nothing.
void Model::dl_apply(uint8_t ch, uint8_t event) noexcept
{
  const auto bit = static_cast<uint8_t>(1U << ch);
  bool on = false;
  switch (event)
  {
  case kDlOff:
    break;
  case kDlOn:
    on = true;
    break;
  case kDlToggle:
    on = !dout_dl_[ch];
    break;
  default:
    return;
  }
  dout_dl_[ch] = on;
  if (on)
  {
    dout_on(bit);
  }
  else
  {
    dout_off(bit);
  }
}

// `dl_set_group` 0x28A8 via `proto_obj_set_sm_group`: channel < 8 and kind 0 or 1 store the group and restart the
// save delay; anything else is not stored; ACK always.  A record shorter than 4 bytes is skipped without a reply
// (A-134).
link::RecordResult Model::set_group(const link::Record &r) noexcept
{
  if (r.byte_nr < kGroupLen)
  {
    return link::RecordResult::Unknown;
  }
  const uint8_t ch = r.data[0];
  const uint8_t kind = r.data[1];
  const auto group = static_cast<uint16_t>(r.data[2] | (r.data[3] << 8U));
  if (ch < kChannels && (kind == kKindDin || kind == kKindDout))
  {
    (kind == kKindDin ? groups_.din : groups_.dout)[ch] = group;
    dl_dirty_ = true;
    dl_dirty_ms_ = now_ms_;
  }
  return link::RecordResult::Ack;
}

}  // namespace tfbus::io8
