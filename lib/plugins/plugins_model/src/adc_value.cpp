// ADC value channel -> ANALOG_DIN AnalogIN (adc_value.h): module grid, calibration table, bindable ports and the
// range rule.  Part of lib/plugins/plugins_model; pure logic.

#include "adc_value.h"

#include <cstring>

namespace plugins
{
namespace
{

// Module type and port prefix of the bindable inputs (catalogue names, lib/modules/grenton_devices).
constexpr char kAnalogDinType[] = "ANALOG_DIN";
constexpr char kAinPrefix[] = "ain";

// Rounds the fraction num / den (den > 0) to the nearest integer, a half away from zero.
int64_t round_half_away(int64_t num, int64_t den)
{
  if (num < 0)
  {
    return -((-2 * num + den) / (2 * den));
  }
  return (2 * num + den) / (2 * den);
}

} // namespace

// ain0..3 are AIN1–4, ain4..5 are AIN5–6.
AinGroup ain_group(uint8_t ain)
{
  return ain < 4 ? AinGroup::Ten : AinGroup::Five;
}

// Scale of analog-din.md 3.1.
uint16_t ain_scale(AinGroup g)
{
  return g == AinGroup::Ten ? 1001 : 501;
}

// Full scale 10.05 V / 5.05 V.
uint32_t ain_full_scale_mv(AinGroup g)
{
  return g == AinGroup::Ten ? 10050u : 5050u;
}

// 0–10 V / 0–5 V inputs.
uint8_t ain_nominal_v(AinGroup g)
{
  return g == AinGroup::Ten ? 10 : 5;
}

// Bins on the exact fraction: 0, up to 50, up to 100, above 100; each correction kept as a fraction until the one
// final rounding.
int32_t ain_calibrate(int64_t num, int64_t den, AinGroup g)
{
  if (num <= 0 || den <= 0)
  {
    return 0;
  }
  const bool ten = g == AinGroup::Ten;
  if (num <= 50 * den)
  {
    // v + 3 / v + 2
    return static_cast<int32_t>(round_half_away(num + (ten ? 3 : 2) * den, den));
  }
  if (num <= 100 * den)
  {
    // v + 4·v/100 = v·104/100 / v + 3·v/100 = v·103/100
    return static_cast<int32_t>(round_half_away(num * (ten ? 104 : 103), den * 100));
  }
  // v + 5·v/1001 = v·1006/1001 / v + 5·v/501 = v·506/501
  const int64_t s = ten ? 1001 : 501;
  return static_cast<int32_t>(round_half_away(num * (s + 5), den * s));
}

// v = raw × scale / 1024 truncated (the module's integer arithmetic, see the header).
int32_t ain_module_value(uint16_t raw10, AinGroup g)
{
  const int64_t raw = raw10 > kAinRawMax ? kAinRawMax : raw10;
  return ain_calibrate(raw * ain_scale(g) / 1024, 1, g);
}

// Direct pin, or the divider ratio scale_mv / 3300.
uint32_t adc_terminal_mv(uint32_t adc_mv, uint32_t scale_mv)
{
  if (scale_mv == 0)
  {
    return adc_mv;
  }
  const uint64_t num = static_cast<uint64_t>(adc_mv) * scale_mv;
  return static_cast<uint32_t>((2 * num + kAdcDirectFullScaleMv) / (2 * kAdcDirectFullScaleMv));
}

// floor(mV / 10 × 1024 / scale) = floor(mV × 1024 / (10 × scale)), at most 1023.
uint16_t ain_quantise(uint32_t terminal_mv, AinGroup g)
{
  const uint64_t code = static_cast<uint64_t>(terminal_mv) * 1024u / (10u * ain_scale(g));
  return code > kAinRawMax ? kAinRawMax : static_cast<uint16_t>(code);
}

// Terminal voltage, the module's converter, the module's calibration.
int32_t adc_value_hundredths(uint32_t adc_mv, uint32_t scale_mv, AinGroup g)
{
  return ain_module_value(ain_quantise(adc_terminal_mv(adc_mv, scale_mv), g), g);
}

// 0 = direct pin with the 3.3 V ADC range.
uint32_t adc_channel_range_mv(uint32_t scale_mv)
{
  return scale_mv == 0 ? kAdcDirectFullScaleMv : scale_mv;
}

// R > F or 2·R < F.
bool ain_range_mismatch(uint32_t channel_mv, AinGroup g)
{
  const uint32_t full = ain_full_scale_mv(g);
  return channel_mv > full || 2u * channel_mv < full;
}

// The range rule on every bindable input.
uint8_t ain_fit_mask(uint32_t channel_mv)
{
  uint8_t mask = 0;
  for (uint8_t a = 0; a < kAinBindableCount; ++a)
  {
    if (!ain_range_mismatch(channel_mv, ain_group(a)))
    {
      mask = static_cast<uint8_t>(mask | (1u << a));
    }
  }
  return mask;
}

// "ANALOG_DIN" with "ain" + one digit 0..5.
AinPort ain_port(const char *type_name, const char *port_id)
{
  AinPort p;
  if (type_name == nullptr || port_id == nullptr || std::strcmp(type_name, kAnalogDinType) != 0)
  {
    return p;
  }
  const std::size_t prefix = sizeof kAinPrefix - 1;
  if (std::strncmp(port_id, kAinPrefix, prefix) != 0 || port_id[prefix] < '0' ||
      port_id[prefix] >= static_cast<char>('0' + kAinBindableCount) || port_id[prefix + 1] != '\0')
  {
    return p;
  }
  p.bindable = true;
  p.ain = static_cast<uint8_t>(port_id[prefix] - '0');
  return p;
}

// Port first, then the ranges.
BindingIssue adc_value_binding_issue(const char *type_name, const char *port_id, uint32_t scale_mv,
                                     AinBindingRange &out)
{
  const AinPort p = ain_port(type_name, port_id);
  if (!p.bindable)
  {
    return BindingIssue::KindMismatch;
  }
  const AinGroup g = ain_group(p.ain);
  const uint32_t channel = adc_channel_range_mv(scale_mv);
  if (!ain_range_mismatch(channel, g))
  {
    return BindingIssue::None;
  }
  out.port_v = ain_nominal_v(g);
  out.channel_mv = channel;
  return BindingIssue::RangeMismatch;
}

} // namespace plugins
