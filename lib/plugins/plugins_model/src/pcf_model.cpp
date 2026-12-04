// PCF857x expander plugin model: instances, port word mapping, pin sample decision and the channels part of the
// expander file.  See pcf_model.h.

#include "pcf_model.h"

#include <cstdio>
#include <cstring>

#include "bus_config.h"

namespace plugins
{
namespace
{

// Channel id prefix of an operator expander.
constexpr char kOperatorPrefix[] = "p";
// API names of the modes (PcfMode order).
constexpr const char *kModeNames[] = {"off", "din", "dout"};
constexpr uint8_t kModeCount = 3;
// Board bus id of an instance on the board I2C bus.
constexpr char kBoardBus[] = "board";

// Mask of the chip's `count` channels.
uint16_t chip_mask(uint8_t count)
{
  return count >= 16 ? 0xFFFFu : static_cast<uint16_t>((1u << count) - 1u);
}

// Parses a channel number "<prefix><n>" of `id` into `n` (no sign, no leading zero except "0"); false otherwise.
bool parse_number(const char *id, const char *prefix, int &n)
{
  const std::size_t plen = std::strlen(prefix);
  if (std::strncmp(id, prefix, plen) != 0)
  {
    return false;
  }
  const char *digits = id + plen;
  const std::size_t dlen = std::strlen(digits);
  if (dlen == 0 || dlen > 2 || (dlen == 2 && digits[0] == '0'))
  {
    return false;
  }
  n = 0;
  for (std::size_t i = 0; i < dlen; ++i)
  {
    if (digits[i] < '0' || digits[i] > '9')
    {
      return false;
    }
    n = n * 10 + (digits[i] - '0');
  }
  return true;
}

// Sets `r` to an error at "channels.<key>.<name>" (or "channels.<key>" without name).
PcfChannelsResult channel_error(const char *key, const char *name, const char *text)
{
  PcfChannelsResult r;
  r.ok = false;
  r.text = text;
  if (name == nullptr)
  {
    std::snprintf(r.field, sizeof r.field, "channels.%s", key);
  }
  else
  {
    std::snprintf(r.field, sizeof r.field, "channels.%s.%s", key, name);
  }
  return r;
}

// Mode of a name; false for an unknown one.
bool mode_of(const char *name, PcfMode &out)
{
  for (uint8_t m = 0; m < kModeCount && name != nullptr; ++m)
  {
    if (std::strcmp(name, kModeNames[m]) == 0)
    {
      out = static_cast<PcfMode>(m);
      return true;
    }
  }
  return false;
}

} // namespace

// Texts of docs/api.md.
const char *pcf_state_name(PcfState state)
{
  switch (state)
  {
  case PcfState::Ok: return "ok";
  case PcfState::NoAck: return "no_ack";
  case PcfState::PinConflict: return "pin_conflict";
  case PcfState::AddrConflict: return "addr_conflict";
  case PcfState::Off: return "off";
  }
  return "?";
}

// PCF8574 / PCF8574A: one port of 8 bits; PCF8575: two ports.
uint8_t pcf_chip_channels(board_model::I2cChip chip)
{
  const board_model::PcfChipInfo *c = board_model::pcf_chip_info(chip);
  return c != nullptr ? c->channels : 0;
}

// The PCF857x kinds and the TCA9554 (8 lines); the whole device is one direction.
bool pcf_builtin_instance(const board_model::BoardDevice &dev, PcfInstance &out)
{
  out = PcfInstance{};
  const bool reg_port = board_model::register_port(dev.kind);
  if (dev.kind == board_model::DeviceKind::Mcp23017 || dev.channels == 0 || dev.channels > kPcfMaxChannels ||
      (reg_port && dev.channels > 8) ||
      dev.id == nullptr || std::strlen(dev.id) > kPcfInstanceIdMax || dev.channel_prefix == nullptr ||
      std::strlen(dev.channel_prefix) + 2 > kPcfChannelIdMax)
  {
    return false;
  }
  std::snprintf(out.id, sizeof out.id, "%s", dev.id);
  std::snprintf(out.prefix, sizeof out.prefix, "%s", dev.channel_prefix);
  std::snprintf(out.bus, sizeof out.bus, "%s", kBoardBus);
  out.builtin = true;
  out.number_from_one = true;
  out.count = dev.channels;
  out.addr = dev.i2c_addr;
  out.int_gpio = dev.int_gpio;
  const uint16_t all = chip_mask(dev.channels);
  out.in_mask = dev.input ? all : 0;
  out.out_mask = dev.input ? 0 : all;
  out.invert_mask = dev.active_low ? all : 0;
  out.reg_port = reg_port;
  return true;
}

// Masks from the channels part; channels past the chip's count stay off.
void pcf_operator_instance(const board_model::Expander &e, PcfInstance &out)
{
  out = PcfInstance{};
  std::snprintf(out.id, sizeof out.id, "%s", e.id);
  std::snprintf(out.prefix, sizeof out.prefix, "%s", kOperatorPrefix);
  std::snprintf(out.bus, sizeof out.bus, "%s", e.bus);
  out.count = pcf_chip_channels(e.chip);
  out.addr = e.addr;
  out.int_gpio = e.int_gpio;
  for (uint8_t i = 0; i < out.count; ++i)
  {
    const uint16_t bit = static_cast<uint16_t>(1u << i);
    const PcfChannelCfg &c = e.channels.ch[i];
    out.in_mask = static_cast<uint16_t>(out.in_mask | (c.mode == PcfMode::Din ? bit : 0u));
    out.out_mask = static_cast<uint16_t>(out.out_mask | (c.mode == PcfMode::Dout ? bit : 0u));
    out.invert_mask = static_cast<uint16_t>(out.invert_mask | (c.invert ? bit : 0u));
  }
}

// Prefix and the number (from 1 for a board device).
void pcf_channel_id(const PcfInstance &inst, uint8_t bit, char *out, std::size_t cap)
{
  std::snprintf(out, cap, "%s%u", inst.prefix, static_cast<unsigned>(bit + (inst.number_from_one ? 1u : 0u)));
}

// Number after the prefix, shifted for numbering from 1, within the channel count.
int pcf_channel_of(const PcfInstance &inst, const char *id)
{
  int n = 0;
  if (id == nullptr || !parse_number(id, inst.prefix, n))
  {
    return -1;
  }
  n -= inst.number_from_one ? 1 : 0;
  return n >= 0 && n < inst.count ? n : -1;
}

// Pin level XOR inversion.
bool pcf_level(uint16_t word, uint8_t bit, bool inverted)
{
  const bool pin = (word & (1u << bit)) != 0;
  return pin != inverted;
}

// Outputs: level XOR invert; the rest of the chip high (quasi-bidirectional inputs).
uint16_t pcf_write_word(uint8_t count, uint16_t out_mask, uint16_t levels, uint16_t invert_mask)
{
  const uint16_t mask = chip_mask(count);
  const uint16_t outs = static_cast<uint16_t>(out_mask & mask);
  const uint16_t pins = static_cast<uint16_t>((levels ^ invert_mask) & outs);
  return static_cast<uint16_t>((mask & ~outs) | pins);
}

// The latch only after a deep-sleep wake that read it; pin level XOR invert for the outputs.
PcfOutputStart pcf_output_start(bool from_sleep, bool latch_ok, uint16_t latch, uint16_t out_mask,
                                uint16_t invert_mask)
{
  PcfOutputStart out;
  if (from_sleep && latch_ok)
  {
    out.write = false;
    out.levels = static_cast<uint16_t>((latch ^ invert_mask) & out_mask);
  }
  return out;
}

// Retry time first, then the INT gate.
PcfSampleAction pcf_sample_action(bool has_int, bool int_low, bool has_word, bool failed, uint32_t now_ms,
                                  uint32_t last_try_ms, uint32_t retry_ms)
{
  if (failed && !pcf_retry_due(now_ms, last_try_ms, retry_ms))
  {
    return has_word ? PcfSampleAction::Reuse : PcfSampleAction::Skip;
  }
  if (failed || !has_word)
  {
    return PcfSampleAction::Read;
  }
  return has_int && !int_low ? PcfSampleAction::Reuse : PcfSampleAction::Read;
}

// Wrap-safe difference.
bool pcf_retry_due(uint32_t now_ms, uint32_t last_try_ms, uint32_t retry_ms)
{
  return now_ms - last_try_ms >= retry_ms;
}

// Only a register port with outputs, on the period grid of pcf_retry_due().
bool pcf_config_check_due(const PcfInstance &inst, uint32_t now_ms, uint32_t last_ms, uint32_t period_ms)
{
  return inst.reg_port && inst.out_mask != 0 && pcf_retry_due(now_ms, last_ms, period_ms);
}

// A differing register asks for a rewrite every time and is logged once until a check finds it right again.
PcfConfigVerdict pcf_config_verdict(uint8_t config_read, uint16_t out_mask, bool reported)
{
  PcfConfigVerdict v;
  v.rewrite = config_read != board_model::tca9554_config(out_mask);
  v.log = v.rewrite && !reported;
  v.reported = v.rewrite;
  return v;
}

// Every key must name a channel of the chip; a channel left out is off.
PcfChannelsResult pcf_parse_channels(JsonVariantConst v, uint8_t count, PcfChannels &out)
{
  out = PcfChannels{};
  if (v.isNull())
  {
    return PcfChannelsResult{};
  }
  if (!v.is<JsonObjectConst>())
  {
    PcfChannelsResult r;
    r.ok = false;
    r.text = "kanały muszą być obiektem";
    std::snprintf(r.field, sizeof r.field, "channels");
    return r;
  }
  PcfInstance probe;
  std::snprintf(probe.prefix, sizeof probe.prefix, "%s", kOperatorPrefix);
  probe.count = count;
  for (JsonPairConst kv : v.as<JsonObjectConst>())
  {
    const char *key = kv.key().c_str();
    const int n = pcf_channel_of(probe, key);
    if (n < 0)
    {
      return channel_error(key, nullptr, "ekspander nie ma takiego kanału");
    }
    if (!kv.value().is<JsonObjectConst>())
    {
      return channel_error(key, nullptr, "kanał musi być obiektem");
    }
    const JsonObjectConst o = kv.value().as<JsonObjectConst>();
    PcfChannelCfg &c = out.ch[n];
    if (!mode_of(o["mode"].is<const char *>() ? o["mode"].as<const char *>() : nullptr, c.mode))
    {
      return channel_error(key, "mode", "tryb musi być off, din albo dout");
    }
    if (!o["invert"].isNull() && !o["invert"].is<bool>())
    {
      return channel_error(key, "invert", "invert musi być true albo false");
    }
    c.invert = o["invert"].is<bool>() && o["invert"].as<bool>();
  }
  return PcfChannelsResult{};
}

// The channels of the chip that are not off or are inverted, in order (the parser reads a missing one as off).
void pcf_write_channels(JsonObject out, uint8_t count, const PcfChannels &ch)
{
  char key[kPcfChannelIdMax + 1] = {};
  for (uint8_t i = 0; i < count && i < kPcfMaxChannels; ++i)
  {
    if (ch.ch[i].mode == PcfMode::Off && !ch.ch[i].invert)
    {
      continue;
    }
    std::snprintf(key, sizeof key, "%s%u", kOperatorPrefix, static_cast<unsigned>(i));
    JsonObject o = out[static_cast<const char *>(key)].to<JsonObject>();
    o["mode"] = pcf_mode_name(ch.ch[i].mode);
    o["invert"] = ch.ch[i].invert;
  }
}

// Channels past the count to the default.
void pcf_clamp_channels(uint8_t count, PcfChannels &ch)
{
  for (uint8_t i = count; i < kPcfMaxChannels; ++i)
  {
    ch.ch[i] = PcfChannelCfg{};
  }
}

// Every entry.
bool pcf_channels_equal(const PcfChannels &a, const PcfChannels &b)
{
  for (uint8_t i = 0; i < kPcfMaxChannels; ++i)
  {
    if (a.ch[i].mode != b.ch[i].mode || a.ch[i].invert != b.ch[i].invert)
    {
      return false;
    }
  }
  return true;
}

// "?" outside the enum.
const char *pcf_mode_name(PcfMode mode)
{
  const auto m = static_cast<uint8_t>(mode);
  return m < kModeCount ? kModeNames[m] : "?";
}

} // namespace plugins
