// IO_MODULE_DIN_8 model (tfbus_io8.h): construction, reset, the STATUS reply, the record dispatch, CLU contact, the
// main loop step and its next deadline, the stored groups.
#include "tfbus_io8.h"

#include "tfbus_reply.h"

namespace tfbus::io8
{

namespace
{

// Milliseconds from now_ms until the moment `due_ms` (0 when it has come).
uint32_t ms_until(uint32_t due_ms, uint32_t now_ms) noexcept
{
  const auto left = static_cast<int32_t>(due_ms - now_ms);
  return left > 0 ? static_cast<uint32_t>(left) : 0;
}

}  // namespace

// Groups as u16 little endian, DIN first.
void pack_groups(const Groups &g, uint8_t (&out)[kGroupsBytes]) noexcept
{
  for (uint8_t i = 0; i < kChannels; ++i)
  {
    out[2 * i] = static_cast<uint8_t>(g.din[i] & 0xFFU);
    out[2 * i + 1] = static_cast<uint8_t>(g.din[i] >> 8U);
    out[2 * (kChannels + i)] = static_cast<uint8_t>(g.dout[i] & 0xFFU);
    out[2 * (kChannels + i) + 1] = static_cast<uint8_t>(g.dout[i] >> 8U);
  }
}

// The reverse of pack_groups for a block of exactly kGroupsBytes.
bool unpack_groups(const uint8_t *bytes, std::size_t len, Groups &g) noexcept
{
  if (bytes == nullptr || len != kGroupsBytes)
  {
    return false;
  }
  for (uint8_t i = 0; i < kChannels; ++i)
  {
    g.din[i] = static_cast<uint16_t>(bytes[2 * i] | (bytes[2 * i + 1] << 8U));
    g.dout[i] = static_cast<uint16_t>(bytes[2 * (kChannels + i)] | (bytes[2 * (kChannels + i) + 1] << 8U));
  }
  return true;
}

// The stored groups become the groups "in flash"; everything else as after power-on.
Model::Model(const Groups *stored, uint8_t sample_ms, uint32_t now_ms) noexcept : sample_ms_(sample_ms)
{
  if (stored != nullptr)
  {
    stored_ = *stored;
  }
  reset(now_ms);
}

// `app_init`: din_init, dout_init, volt_init, dl_init (groups read from flash), all timers from tick 0.
void Model::reset(uint32_t now_ms) noexcept
{
  tick0_ms_ = now_ms;
  now_ms_ = now_ms;
  din_reset();
  dout_reset();
  volt_converted_ = false;
  volt_changed_ = false;
  dl_reset();
}

// `proto_send_status` 0x2256 (FORCE_GET_STATUS sets the voltage flag first, `volt_force_report` 0x32C0); the latch
// is allowed again after the reply (`din_report_sent`).
bool Model::on_status(bool force, link::Frame &reply) noexcept
{
  if (force)
  {
    volt_changed_ = true;
  }
  link::RecordReply r;
  r.add(kRecDin, 1, 1, &reported_);
  r.add(kRecDout, 1, 1, &dout_);
  if (volt_changed_)
  {
    const uint8_t v[2] = { static_cast<uint8_t>(kSupplyCentivolts & 0xFFU),
                           static_cast<uint8_t>(kSupplyCentivolts >> 8U) };
    r.add(kRecVoltage, 2, 0x10, v);
    volt_changed_ = false;
  }
  reply = r.finish();
  report_sent_ = true;
  return true;
}

// `HwObjTable__dispatch` 0x4648 with `g_hwobj_table`: one handler per type, ACK or NACK per record.
link::RecordResult Model::on_record(const link::Record &record) noexcept
{
  switch (record.type)
  {
  case kRecSetInertia:
    return set_inertia(record);
  case kRecSetSmGroup:
    return set_group(record);
  case kRecSetVoltageValue:
    // `proto_obj_set_voltage_value` 0x23AC: ignored, ACK.
    return link::RecordResult::Ack;
  default:
    return output_record(record);
  }
}

// `dl_clu_alive` 0x2890.
bool Model::on_contact(uint32_t now_ms) noexcept
{
  clu_seen_ms_ = now_ms;
  dl_active_ = false;
  return false;
}

// `main` loop order of the module: inputs, outputs, voltage, DL.
void Model::poll(uint32_t now_ms, link::ReplySink &dl_sink) noexcept
{
  now_ms_ = now_ms;
  din_step(now_ms);
  dout_poll(now_ms);
  if (!volt_converted_ && now_ms - tick0_ms_ > kVoltFirstMs)
  {
    // `volt_check_change` 0x329C: the first conversion differs from the cleared last value; 24.0 V never changes.
    volt_converted_ = true;
    volt_changed_ = true;
  }
  dl_poll(now_ms, dl_sink);
}

// The nearest of the waiting latch, the BLINK deadlines, the first voltage conversion and the next DL tick.
uint32_t Model::ms_to_next_poll(uint32_t now_ms) const noexcept
{
  if (din_changed_ && report_sent_)
  {
    return 0;
  }
  uint32_t next = ms_until(dl_tick_ms_ + kDlTickMs + 1, now_ms);
  if (!volt_converted_)
  {
    const uint32_t v = ms_until(tick0_ms_ + kVoltFirstMs + 1, now_ms);
    next = v < next ? v : next;
  }
  for (uint8_t i = 0; i < kChannels; ++i)
  {
    if (blink_armed_[i])
    {
      const uint32_t b = ms_until(blink_due_ms_[i], now_ms);
      next = b < next ? b : next;
    }
  }
  return next;
}

// One hand-over per due save.
bool Model::take_groups(Groups &out) noexcept
{
  if (!save_due_)
  {
    return false;
  }
  save_due_ = false;
  out = stored_;
  return true;
}

}  // namespace tfbus::io8
