// IO_MODULE_DIN_8 model (tfbus_io8.h): the outputs: SET_OUT_ON / OFF, BLINK with its one-shot deadline, the stored
// SET_VOLTAGE_TYPE and SET_FREQUENCY values.
#include "tfbus_io8.h"

namespace tfbus::io8
{

namespace
{

// Record data lengths the handlers read (`g_hwobj_table` handlers).
constexpr uint8_t kMaskLen = 1;       // SET_OUT_ON / OFF: mask
constexpr uint8_t kBlinkLen = 5;      // BLINK: mask, time LE24, mode
constexpr uint8_t kVoltTypeLen = 2;   // SET_VOLTAGE_TYPE: channel, type
constexpr uint8_t kFrequencyLen = 1;  // SET_FREQUENCY: Hz
// BLINK time unit (`proto_obj_blink` 0x2352: time × 10 ms).
constexpr uint32_t kBlinkUnitMs = 10;
// BLINK modes (`dout_blink` 0x3032): 0 off, 1 on, 2 and above toggle.
constexpr uint8_t kBlinkOff = 0;
constexpr uint8_t kBlinkOn = 1;

}  // namespace

// `dout_init` 0x2ED8 and the mains default: every output off, no deadline, no direct output, 50 Hz.
void Model::dout_reset() noexcept
{
  dout_ = 0;
  direct_ = 0;
  mains_hz_ = kDefaultMainsHz;
  for (uint8_t i = 0; i < kChannels; ++i)
  {
    blink_armed_[i] = false;
  }
}

// `dout_on` 0x2F94: set the bits and cancel their deadlines.
void Model::dout_on(uint8_t mask) noexcept
{
  dout_ = static_cast<uint8_t>(dout_ | mask);
  for (uint8_t i = 0; i < kChannels; ++i)
  {
    if ((mask & (1U << i)) != 0)
    {
      blink_armed_[i] = false;
    }
  }
}

// `dout_off` 0x2FDE: clear the bits and cancel their deadlines.
void Model::dout_off(uint8_t mask) noexcept
{
  dout_ = static_cast<uint8_t>(dout_ & ~mask);
  for (uint8_t i = 0; i < kChannels; ++i)
  {
    if ((mask & (1U << i)) != 0)
    {
      blink_armed_[i] = false;
    }
  }
}

// `dout_blink` 0x3032: only the lowest set bit; mode 0 off, 1 on, 2+ toggle at once; then a deadline `ms` from the
// request (none for 0) replaces the one of that output.  A zero mask does nothing.
void Model::dout_blink(uint8_t mask, uint32_t ms, uint8_t mode) noexcept
{
  if (mask == 0)
  {
    return;
  }
  uint8_t ch = 0;
  while ((mask & (1U << ch)) == 0)
  {
    ++ch;
  }
  const auto bit = static_cast<uint8_t>(1U << ch);
  const bool on = mode == kBlinkOn || (mode != kBlinkOff && (dout_ & bit) == 0);
  dout_ = static_cast<uint8_t>(on ? (dout_ | bit) : (dout_ & ~bit));
  blink_armed_[ch] = ms != 0;
  blink_due_ms_[ch] = now_ms_ + ms;
}

// `dout_poll` 0x3148: a reached deadline toggles its output once (dout_on / dout_off, which cancel it).
void Model::dout_poll(uint32_t now_ms) noexcept
{
  for (uint8_t i = 0; i < kChannels; ++i)
  {
    if (!blink_armed_[i] || static_cast<int32_t>(now_ms - blink_due_ms_[i]) < 0)
    {
      continue;
    }
    const auto bit = static_cast<uint8_t>(1U << i);
    if ((dout_ & bit) == 0)
    {
      dout_on(bit);
    }
    else
    {
      dout_off(bit);
    }
  }
}

// SET_OUT_ON 0x08, SET_OUT_OFF 0x09, BLINK 0x0A, SET_VOLTAGE_TYPE 0x0B and SET_FREQUENCY 0x10 (ACK each); another
// type is unknown.  A record shorter than its handler reads is skipped without a reply (A-134).  SET_VOLTAGE_TYPE
// and SET_FREQUENCY are stored without effect (A-133).
link::RecordResult Model::output_record(const link::Record &r) noexcept
{
  switch (r.type)
  {
  case kRecSetOutOn:
  case kRecSetOutOff:
    return switch_record(r);
  case kRecBlink:
    if (r.byte_nr < kBlinkLen)
    {
      return link::RecordResult::Unknown;
    }
    dout_blink(r.data[0], (r.data[1] | (r.data[2] << 8U) | (static_cast<uint32_t>(r.data[3]) << 16U)) * kBlinkUnitMs,
               r.data[4]);
    return link::RecordResult::Ack;
  case kRecSetVoltageType:
    return voltage_type_record(r);
  case kRecSetFrequency:
    if (r.byte_nr < kFrequencyLen)
    {
      return link::RecordResult::Unknown;
    }
    mains_hz_ = r.data[0];
    return link::RecordResult::Ack;
  default:
    return link::RecordResult::Unknown;
  }
}

// SET_OUT_ON / SET_OUT_OFF `mask` (`proto_obj_set_out_on` 0x2332, `proto_obj_set_out_off` 0x2346): ACK.
link::RecordResult Model::switch_record(const link::Record &r) noexcept
{
  if (r.byte_nr < kMaskLen)
  {
    return link::RecordResult::Unknown;
  }
  if (r.type == kRecSetOutOn)
  {
    dout_on(r.data[0]);
  }
  else
  {
    dout_off(r.data[0]);
  }
  return link::RecordResult::Ack;
}

// SET_VOLTAGE_TYPE `ch type` (`proto_obj_set_voltage_type` 0x2376): type != 0 marks the output direct; ACK.  A channel
// >= 8 stores nothing (the module writes past its output table) and is ACKed the same.
link::RecordResult Model::voltage_type_record(const link::Record &r) noexcept
{
  if (r.byte_nr < kVoltTypeLen)
  {
    return link::RecordResult::Unknown;
  }
  if (r.data[0] < kChannels)
  {
    const auto bit = static_cast<uint8_t>(1U << r.data[0]);
    direct_ = static_cast<uint8_t>(r.data[1] != 0 ? (direct_ | bit) : (direct_ & ~bit));
  }
  return link::RecordResult::Ack;
}

}  // namespace tfbus::io8
