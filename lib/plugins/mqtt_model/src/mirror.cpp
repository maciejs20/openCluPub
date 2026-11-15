// Port mirror and kc868-compatible temperatures of the MQTT plugin (mirror.h): port selection, values, names,
// topics, payloads, publish decisions and the temperature topic, payload and period.  Pure logic of
// lib/plugins/mqtt_model.

#include "mirror.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "port_reading.h"

namespace mqtt_model
{
namespace
{

namespace devices = grenton::devices;

constexpr char kTempsLevel[] = "/temp/";
constexpr char kInLevel[] = "/in/";
constexpr char kOutLevel[] = "/out/";
constexpr std::size_t kRomDigits = 16;
// Largest magnitude a payload is written for: far above every catalogue range, keeps the scaled value in int32.
constexpr double kScaledMax = 2.0e9;

// Kind of a numeric port of value kind `vkind`; `output` = the outputs switch decides, else the inputs switch.  The
// temperatures (1-Wire and SmartPanel sensors) and the light are never mirrored as ports: the 1-Wire sensors have the
// temperature family (operator 2026-10-19: nothing published twice).
MirrorKind value_kind(devices::ValueKind vkind, bool &output)
{
  output = vkind == devices::ValueKind::AnalogOut;
  switch (vkind)
  {
  case devices::ValueKind::AnalogOut:
  case devices::ValueKind::AnalogIn:
  case devices::ValueKind::Voltage: return MirrorKind::Volts;
  case devices::ValueKind::Temperature:
  case devices::ValueKind::None:
  case devices::ValueKind::Light: break;
  }
  return MirrorKind::None;
}

// Writes the channel part of binding `target` ("<plugin>/<channel>") upper-case into `out` (kMirrorNameMax + 1
// bytes).  false (and `out` empty) without a binding, without a channel part or when it is longer than the name.
bool channel_name(const char *target, char *out)
{
  out[0] = '\0';
  const char *slash = target != nullptr ? std::strchr(target, '/') : nullptr;
  if (slash == nullptr || slash[1] == '\0' || std::strlen(slash + 1) > kMirrorNameMax)
  {
    return false;
  }
  std::size_t i = 0;
  for (const char *p = slash + 1; *p != '\0'; ++p)
  {
    out[i++] = static_cast<char>(std::toupper(static_cast<unsigned char>(*p)));
  }
  out[i] = '\0';
  return true;
}

// True when a port of `modules` other than (m, position), mirrored by some switch and of the family `output`, has
// the channel name `name`.
bool name_shared(const devices::OutputModule *modules, uint8_t count, uint8_t m, uint8_t position, bool output,
                 const char *name)
{
  constexpr MirrorSwitches kAll{true, true};
  char other[kMirrorNameMax + 1];
  for (uint8_t mm = 0; mm < count; ++mm)
  {
    for (uint8_t p = 0; p < modules[mm].port_count; ++p)
    {
      const bool self = mm == m && p == position;
      if (self || mirror_kind(modules[mm], p, kAll) == MirrorKind::None || mirror_output(modules[mm], p) != output)
      {
        continue;
      }
      if (modules[mm].target != nullptr && channel_name(modules[mm].target[p], other) && std::strcmp(other, name) == 0)
      {
        return true;
      }
    }
  }
  return false;
}

// Writes "<SN>_<PORT ID>" upper-case for port `id` of module `sn`.
bool serial_name(uint32_t sn, const char *id, char *out, std::size_t cap)
{
  const int n = std::snprintf(out, cap, "%lu_%s", static_cast<unsigned long>(sn), id);
  if (n < 0 || static_cast<std::size_t>(n) >= cap)
  {
    out[0] = '\0';
    return false;
  }
  for (char *p = out; *p != '\0'; ++p)
  {
    *p = static_cast<char>(std::toupper(static_cast<unsigned char>(*p)));
  }
  return true;
}

// FNV-1a step over `n` bytes of `data`.
uint32_t fnv(uint32_t h, const void *data, std::size_t n)
{
  const auto *p = static_cast<const unsigned char *>(data);
  for (std::size_t i = 0; i < n; ++i)
  {
    h = (h ^ p[i]) * 16777619u;
  }
  return h;
}

// Writes `scaled` / `div` with `digits` decimals (div = 10^digits) and the sign into `out`.
bool fixed_point(int32_t scaled, int32_t div, int digits, char *out, std::size_t cap)
{
  const int64_t v = scaled;
  const int64_t mag = v < 0 ? -v : v;
  const int n = std::snprintf(out, cap, "%s%lld.%0*lld", v < 0 ? "-" : "", static_cast<long long>(mag / div), digits,
                              static_cast<long long>(mag % div));
  if (n < 0 || static_cast<std::size_t>(n) >= cap)
  {
    out[0] = '\0';
    return false;
  }
  return true;
}

// True for 16 lower-case hex digits and nothing after them.
bool rom_text_ok(const char *rom)
{
  if (rom == nullptr || std::strlen(rom) != kRomDigits)
  {
    return false;
  }
  for (std::size_t i = 0; i < kRomDigits; ++i)
  {
    const char c = rom[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
    {
      return false;
    }
  }
  return true;
}

} // namespace

// Binary ports by direction; numeric ports by value kind (value_kind); then the switch of that direction.
MirrorKind mirror_kind(const devices::OutputModule &mod, uint8_t position, MirrorSwitches sw)
{
  devices::PortView port;
  if (position >= mod.port_count || !devices::port_at(mod.type, position, port))
  {
    return MirrorKind::None;
  }
  bool output = port.kind == devices::PortKind::Out;
  MirrorKind kind = MirrorKind::Binary;
  if (port.kind == devices::PortKind::Value || port.kind == devices::PortKind::ValueOut)
  {
    devices::ValueInfo info;
    if (!devices::value_info(mod.type, position, info))
    {
      return MirrorKind::None;
    }
    kind = value_kind(info.kind, output);
  }
  return (output ? sw.outputs : sw.inputs) ? kind : MirrorKind::None;
}

// Rounded half away from zero (llround) at the precision of the payload.
int32_t mirror_scale(MirrorKind kind, double value)
{
  switch (kind)
  {
  case MirrorKind::Binary: return value != 0.0 ? 1 : 0;
  case MirrorKind::Volts: return static_cast<int32_t>(std::llround(value * 100.0));
  case MirrorKind::None: break;
  }
  return 0;
}

// Source of the value by kind and port (see the header); an out-of-range or non-finite value is not published.
bool mirror_value(const devices::OutputModule &mod, uint8_t position, MirrorKind kind, double supply_volts,
                  int32_t &scaled)
{
  if (kind == MirrorKind::None)
  {
    return false;
  }
  // The value itself comes from the one rule of the port values (devices::port_reading, also the web page's).
  const devices::PortReading reading = devices::port_reading(mod, position, supply_volts);
  if (reading.kind == devices::ReadingKind::None || std::fabs(reading.value) * 100.0 > kScaledMax)
  {
    return false;
  }
  scaled = mirror_scale(kind, reading.value);
  return true;
}

// "0"/"1", or the fixed-point text of the kind.
bool mirror_payload(MirrorKind kind, int32_t scaled, char *out, std::size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return false;
  }
  switch (kind)
  {
  case MirrorKind::Binary:
    if (cap < 2)
    {
      out[0] = '\0';
      return false;
    }
    out[0] = scaled != 0 ? '1' : '0';
    out[1] = '\0';
    return true;
  case MirrorKind::Volts: return fixed_point(scaled, 100, 2, out, cap);
  case MirrorKind::None: break;
  }
  out[0] = '\0';
  return false;
}

// Owned by a channel: never; otherwise unsent or changed.
bool mirror_due(const MirrorSlot &slot, int32_t scaled, bool owned)
{
  return !owned && (!slot.sent || slot.scaled != scaled);
}

// Stores the value handed over.
void mirror_sent(MirrorSlot &slot, int32_t scaled)
{
  slot.scaled = scaled;
  slot.sent = true;
}

// Clears every sent flag; the values stay (only the flag decides "once more").
void mirror_reset(MirrorSlot *slots, std::size_t count)
{
  for (std::size_t i = 0; slots != nullptr && i < count; ++i)
  {
    slots[i].sent = false;
  }
}

// Counts the ports mirror_kind() mirrors.
std::size_t mirror_count(const devices::OutputModule *modules, uint8_t count, MirrorSwitches sw)
{
  std::size_t n = 0;
  for (uint8_t m = 0; modules != nullptr && m < count; ++m)
  {
    for (uint8_t p = 0; p < modules[m].port_count; ++p)
    {
      n += mirror_kind(modules[m], p, sw) != MirrorKind::None ? 1 : 0;
    }
  }
  return n;
}

// FNV-1a over the switches and, per module, the SN, the type name, the port count and the binding of every port
// (the port names follow the bindings).
uint32_t mirror_layout(const devices::OutputModule *modules, uint8_t count, MirrorSwitches sw)
{
  uint32_t h = 2166136261u;
  const uint8_t flags = static_cast<uint8_t>((sw.outputs ? 1 : 0) | (sw.inputs ? 2 : 0));
  h = fnv(h, &flags, 1);
  h = fnv(h, &count, 1);
  for (uint8_t m = 0; modules != nullptr && m < count; ++m)
  {
    h = fnv(h, &modules[m].sn, sizeof modules[m].sn);
    h = fnv(h, modules[m].type, std::strlen(modules[m].type) + 1);
    h = fnv(h, &modules[m].port_count, 1);
    for (uint8_t p = 0; modules[m].target != nullptr && p < modules[m].port_count; ++p)
    {
      h = fnv(h, modules[m].target[p], std::strlen(modules[m].target[p]) + 1);
    }
  }
  return h;
}

// DOUT, or a numeric port of value kind AnalogOut.
bool mirror_output(const devices::OutputModule &mod, uint8_t position)
{
  devices::PortView port;
  if (position >= mod.port_count || !devices::port_at(mod.type, position, port))
  {
    return false;
  }
  devices::ValueInfo info;
  return port.kind == devices::PortKind::Out ||
         (devices::value_info(mod.type, position, info) && info.kind == devices::ValueKind::AnalogOut);
}

// The channel name when no other port of the family shares it, else the SN form.
bool mirror_port_name(const devices::OutputModule *modules, uint8_t count, uint8_t m, uint8_t position, char *out,
                      std::size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return false;
  }
  out[0] = '\0';
  devices::PortView port;
  if (modules == nullptr || m >= count || position >= modules[m].port_count ||
      !devices::port_at(modules[m].type, position, port))
  {
    return false;
  }
  const devices::OutputModule &mod = modules[m];
  char name[kMirrorNameMax + 1];
  const bool output = mirror_output(mod, position);
  if (mod.target != nullptr && channel_name(mod.target[position], name) &&
      !name_shared(modules, count, m, position, output, name))
  {
    const int n = std::snprintf(out, cap, "%s", name);
    if (n < 0 || static_cast<std::size_t>(n) >= cap)
    {
      out[0] = '\0';
      return false;
    }
    return true;
  }
  return serial_name(mod.sn, port.id, out, cap);
}

// Prefix, "/out/" or "/in/", name.
bool mirror_topic(char *out, std::size_t cap, const char *prefix, bool output, const char *name)
{
  if (out == nullptr || cap == 0)
  {
    return false;
  }
  out[0] = '\0';
  if (prefix == nullptr || name == nullptr)
  {
    return false;
  }
  const int n = std::snprintf(out, cap, "%s%s%s", prefix, output ? kOutLevel : kInLevel, name);
  if (n < 0 || static_cast<std::size_t>(n) >= cap)
  {
    out[0] = '\0';
    return false;
  }
  return true;
}

// Prefix, "/temp/", ROM.
bool temps_topic(char *out, std::size_t cap, const char *prefix, const char *rom)
{
  if (out == nullptr || cap == 0)
  {
    return false;
  }
  out[0] = '\0';
  if (prefix == nullptr || !rom_text_ok(rom))
  {
    return false;
  }
  const int n = std::snprintf(out, cap, "%s%s%s", prefix, kTempsLevel, rom);
  if (n < 0 || static_cast<std::size_t>(n) >= cap)
  {
    out[0] = '\0';
    return false;
  }
  return true;
}

// {"temp": + one decimal + }.
bool temps_payload(int16_t tenths, char *out, std::size_t cap)
{
  char number[16];
  if (out == nullptr || cap == 0 || !fixed_point(tenths, 10, 1, number, sizeof number))
  {
    return false;
  }
  const int n = std::snprintf(out, cap, "{\"temp\":%s}", number);
  if (n < 0 || static_cast<std::size_t>(n) >= cap)
  {
    out[0] = '\0';
    return false;
  }
  return true;
}

// Reading, answering, not lost.
bool temps_sensor_valid(bool has_value, bool present, bool lost)
{
  return has_value && present && !lost;
}

// The next check starts a round.
void temps_connected(TempsTimer &t)
{
  t.started = false;
}

// None since the connect, or the period passed (unsigned difference survives the wrap of the ms counter).
bool temps_round_due(const TempsTimer &t, uint32_t now_ms, uint32_t period_s)
{
  return !t.started || now_ms - t.last_ms >= period_s * 1000u;
}

// Remembers the start.
void temps_round_started(TempsTimer &t, uint32_t now_ms)
{
  t.started = true;
  t.last_ms = now_ms;
}

} // namespace mqtt_model
