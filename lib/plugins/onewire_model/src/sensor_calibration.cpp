// Per-sensor 1-Wire thermometer correction (sensor_calibration.h): the file parse and write, the table lookup and the
// correction of one reading.  Pure logic, no shared state.

#include "sensor_calibration.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "ds18x20.h"
#include "hub_sensors.h"

namespace onewire_model
{
namespace
{

// Reads coefficient `key` of `item` into `out`: a number within [lo, hi].
bool read_coeff(JsonObjectConst item, const char *key, float lo, float hi, float &out)
{
  const JsonVariantConst v = item[key];
  if (!v.is<float>())
  {
    return false;
  }
  out = v.as<float>();
  return cal_in_range(out, lo, hi);
}

// Parses entry `item` into `e`; `prev` = the `n` entries read before it (duplicate check).
CalError parse_entry(JsonVariantConst item, const CalEntry *prev, uint8_t n, CalEntry &e)
{
  if (!item.is<JsonObjectConst>())
  {
    return CalError::Item;
  }
  const JsonObjectConst o = item.as<JsonObjectConst>();
  const char *id = o["id"].as<const char *>();
  if (id == nullptr || !rom_from_text(id, e.rom) || !thermometer_rom(e.rom))
  {
    return CalError::Id;
  }
  for (uint8_t k = 0; k < n; ++k)
  {
    if (rom_equal(prev[k].rom, e.rom))
    {
      return CalError::Duplicate;
    }
  }
  if (!read_coeff(o, "a", kCalAMin, kCalAMax, e.a))
  {
    return CalError::A;
  }
  if (!read_coeff(o, "b", kCalBMin, kCalBMax, e.b))
  {
    return CalError::B;
  }
  if (!o["enabled"].is<bool>())
  {
    return CalError::Enabled;
  }
  e.enabled = o["enabled"].as<bool>();
  return CalError::Ok;
}

// Rounds `v` half away from zero (std::lround) and narrows it.
int32_t round_to(double v)
{
  return static_cast<int32_t>(std::lround(v));
}

} // namespace

// Header checks, then the entries in order; the first error stops the parse.
CalResult parse_calibration(JsonVariantConst in, CalEntry *out, uint8_t cap, uint8_t &count)
{
  count = 0;
  if (!in.is<JsonObjectConst>())
  {
    return {CalError::NotObject, 0};
  }
  const char *type = in["type"].as<const char *>();
  if (type == nullptr || std::strcmp(type, kCalType) != 0)
  {
    return {CalError::WrongType, 0};
  }
  if (!in["schema"].is<uint16_t>() || in["schema"].as<uint16_t>() != kCalSchema)
  {
    return {CalError::Schema, 0};
  }
  if (!in["items"].is<JsonArrayConst>())
  {
    return {CalError::Items, 0};
  }
  const JsonArrayConst items = in["items"].as<JsonArrayConst>();
  if (items.size() > cap)
  {
    return {CalError::TooMany, cap};
  }
  for (JsonVariantConst item : items)
  {
    CalEntry e;
    const CalError err = parse_entry(item, out, count, e);
    if (err != CalError::Ok)
    {
      return {err, count};
    }
    out[count++] = e;
  }
  return {};
}

// snprintf of the frame and of every entry; any truncation gives 0.  The formats have no wide characters, so
// snprintf never fails: its result is the length the text needs, and a sum at or above `cap` means truncation.
std::size_t write_calibration(const CalEntry *entries, uint8_t count, char *buf, std::size_t cap)
{
  if (buf == nullptr || cap == 0)
  {
    return 0;
  }
  std::size_t len = static_cast<std::size_t>(std::snprintf(buf, cap, "{\"type\":\"%s\",\"schema\":%u,\"items\":[",
                                                           kCalType, static_cast<unsigned>(kCalSchema)));
  for (uint8_t i = 0; i < count && len < cap; ++i)
  {
    char rom[kRomTextLen + 1];
    rom_to_text(entries[i].rom, rom);
    const int n = std::snprintf(buf + len, cap - len, "%s{\"id\":\"%s\",\"a\":%.*f,\"b\":%.*f,\"enabled\":%s}",
                                i > 0 ? "," : "", rom, kCalDecimals, static_cast<double>(entries[i].a), kCalDecimals,
                                static_cast<double>(entries[i].b), entries[i].enabled ? "true" : "false");
    len += static_cast<std::size_t>(n);
  }
  if (len < cap)
  {
    len += static_cast<std::size_t>(std::snprintf(buf + len, cap - len, "]}"));
  }
  if (len >= cap)
  {
    buf[0] = '\0';
    return 0;
  }
  return len;
}

// NaN fails both comparisons; infinities fail one.
bool cal_in_range(float v, float lo, float hi)
{
  return std::isfinite(v) && v >= lo && v <= hi;
}

// Linear search: the table holds at most the board's sensor limit.
Coeff cal_lookup(const CalEntry *entries, uint8_t count, const Rom &rom)
{
  for (uint8_t i = 0; entries != nullptr && i < count; ++i)
  {
    if (rom_equal(entries[i].rom, rom))
    {
      Coeff c;
      c.on = entries[i].enabled;
      c.a = entries[i].a;
      c.b = entries[i].b;
      return c;
    }
  }
  return {};
}

// The reading in °C as a double (exact for 1/16 steps), then a * t + b.  |result| stays below 200 °C for any
// register value and coefficient in range, so both units fit their types.
Corrected cal_apply(const Coeff &c, int32_t sixteenths)
{
  Corrected out;
  if (!c.on)
  {
    out.hundredths = hub_hundredths(sixteenths);
    out.tenths = to_tenths(sixteenths);
    return out;
  }
  const double t = static_cast<double>(c.a) * (static_cast<double>(sixteenths) / 16.0) + static_cast<double>(c.b);
  out.hundredths = round_to(t * 100.0);
  out.tenths = static_cast<int16_t>(round_to(t * 10.0));
  return out;
}

// Off on both sides is equal whatever the stored coefficients.
bool cal_differs(const Coeff &prev, const Coeff &next)
{
  if (prev.on != next.on)
  {
    return true;
  }
  return next.on && (prev.a != next.a || prev.b != next.b);
}

namespace
{
static_assert(kCalDecimals == 6, "cal_file_units() counts millionths");

// A coefficient as the file writes it: a whole number of millionths (kCalDecimals), so two values that write the same
// text compare equal.
long long cal_file_units(float v)
{
  return std::llround(static_cast<double>(v) * 1e6);
}
} // namespace

// Entry by entry in order: a reordered table writes another file, so it counts as different.
bool cal_tables_equal(const CalEntry *a, uint8_t na, const CalEntry *b, uint8_t nb)
{
  if (na != nb)
  {
    return false;
  }
  for (uint8_t i = 0; i < na; ++i)
  {
    if (!rom_equal(a[i].rom, b[i].rom) || a[i].enabled != b[i].enabled ||
        cal_file_units(a[i].a) != cal_file_units(b[i].a) || cal_file_units(a[i].b) != cal_file_units(b[i].b))
    {
      return false;
    }
  }
  return true;
}

// Texts of docs/api.md.
const char *cal_error_text(CalError error)
{
  switch (error)
  {
  case CalError::Ok: return "ok";
  case CalError::NotObject: return "korekta musi być obiektem JSON";
  case CalError::WrongType: return "to nie jest plik korekty termometrów 1-Wire";
  case CalError::Schema: return "nieobsługiwana wersja pliku korekty";
  case CalError::Items: return "brak listy „items”";
  case CalError::TooMany: return "za dużo czujników – płytka obsługuje mniej";
  case CalError::Item: return "wpis korekty musi być obiektem";
  case CalError::Id: return "błędny ROM termometru (16 cyfr szesnastkowych z poprawną sumą CRC)";
  case CalError::Duplicate: return "ten czujnik jest już na liście";
  case CalError::A: return "współczynnik a musi być liczbą od 0,5 do 1,5";
  case CalError::B: return "przesunięcie b musi być liczbą od -10 do 10 °C";
  case CalError::Enabled: return "pole „enabled” musi być true albo false";
  }
  return "błędna korekta";
}

// Entry errors name the entry and its key.
void cal_error_field(const CalResult &r, char *out, std::size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return;
  }
  const char *key = nullptr;
  switch (r.error)
  {
  case CalError::Id:
  case CalError::Duplicate: key = "id"; break;
  case CalError::A: key = "a"; break;
  case CalError::B: key = "b"; break;
  case CalError::Enabled: key = "enabled"; break;
  default: break;
  }
  if (key != nullptr)
  {
    std::snprintf(out, cap, "items[%u].%s", static_cast<unsigned>(r.index), key);
  }
  else if (r.error == CalError::Item)
  {
    std::snprintf(out, cap, "items[%u]", static_cast<unsigned>(r.index));
  }
  else if (r.error == CalError::NotObject || r.error == CalError::Ok)
  {
    out[0] = '\0';
  }
  else
  {
    const char *top = r.error == CalError::WrongType ? "type" : (r.error == CalError::Schema ? "schema" : "items");
    std::snprintf(out, cap, "%s", top);
  }
}

} // namespace onewire_model
