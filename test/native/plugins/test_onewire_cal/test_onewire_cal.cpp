// Purpose: host tests of the per-sensor 1-Wire thermometer correction (operator 2026-10-19) of
// lib/plugins/onewire_model sensor_calibration.h, run on the PC: pio test -e native.  Covers the parse of the
// provisioning file of the KC868-A8 (scripts/dev/provision/kc868-a8/ow_calibration.json, copied here), write and read
// back, the text size of a full table, the coefficient ranges at and beyond their bounds, every parse error with its
// API field, the lookup and the correction of a reading (pass-through equal to the plain conversions, rounding of
// positive and negative values).
#include <unity.h>

#include <ArduinoJson.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

#include "change_gate.h"
#include "sensor_calibration.h"
#include "ds18x20.h"
#include "onewire_proto.h"

using namespace onewire_model;

void setUp() {}
void tearDown() {}

namespace
{

// The provisioning file of the KC868-A8 (the operator's measured values), as the repository holds it.
constexpr const char *kProvisionFile =
    R"({"type":"onewire-cal","schema":1,"items":[)"
    R"({"id":"2865f502612206c6","a":0.984573,"b":1.093883,"enabled":true},)"
    R"({"id":"288ce9f6b1220903","a":1.005365,"b":0.454084,"enabled":true},)"
    R"({"id":"28968837b2220706","a":0.964442,"b":1.561758,"enabled":true},)"
    R"({"id":"289e07e7b12209f9","a":0.98958,"b":0.83713,"enabled":true},)"
    R"({"id":"28b2e1e4b12209fc","a":0.979101,"b":1.292988,"enabled":true},)"
    R"({"id":"28b4c73bb222074a","a":0.993452,"b":0.898702,"enabled":true},)"
    R"({"id":"28d12a33b2220748","a":1.094674,"b":-1.929372,"enabled":true},)"
    R"({"id":"28df45c4b1220929","a":0.982721,"b":0.996368,"enabled":true},)"
    R"({"id":"28f23938612206a2","a":0.989578,"b":0.853382,"enabled":true},)"
    R"({"id":"28f49fa6b1220913","a":0.988289,"b":0.966558,"enabled":true}]})";

// Table capacity of the KC868-A8 (board limit of sensors).
constexpr uint8_t kCap = 20;

// Parses `json` into `out` (kCap entries).
CalResult parse(const char *json, CalEntry *out, uint8_t &count, uint8_t cap = kCap)
{
  JsonDocument doc;
  TEST_ASSERT_FALSE(deserializeJson(doc, json));
  return parse_calibration(doc.as<JsonVariantConst>(), out, cap, count);
}

// Parses a one-entry file whose entry is `entry` and returns the error.
CalError parse_one(const char *entry)
{
  char json[256];
  std::snprintf(json, sizeof json, R"({"type":"onewire-cal","schema":1,"items":[%s]})", entry);
  CalEntry out[kCap];
  uint8_t count = 0;
  return parse(json, out, count).error;
}

// ROM of a text form (asserted valid).
Rom rom_of(const char *text)
{
  Rom r;
  TEST_ASSERT_TRUE(rom_from_text(text, r));
  return r;
}

// A thermometer ROM with serial `n` and its CRC.
Rom numbered_rom(uint8_t n)
{
  Rom r;
  r.b[0] = kFamilyDs18b20;
  r.b[1] = n;
  r.b[2] = 0xA5;
  r.b[7] = crc8(r.b, 7);
  return r;
}

} // namespace

// The provisioning file: ten entries, every one on, the ROM and the coefficients of the first and of the one with a
// negative offset.
void test_parse_provision_file()
{
  CalEntry out[kCap];
  uint8_t count = 0;
  const CalResult r = parse(kProvisionFile, out, count);
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(10, count);
  char text[kRomTextLen + 1];
  rom_to_text(out[0].rom, text);
  TEST_ASSERT_EQUAL_STRING("2865f502612206c6", text);
  TEST_ASSERT_EQUAL_FLOAT(0.984573f, out[0].a);
  TEST_ASSERT_EQUAL_FLOAT(1.093883f, out[0].b);
  rom_to_text(out[6].rom, text);
  TEST_ASSERT_EQUAL_STRING("28d12a33b2220748", text);
  TEST_ASSERT_EQUAL_FLOAT(1.094674f, out[6].a);
  TEST_ASSERT_EQUAL_FLOAT(-1.929372f, out[6].b);
  for (uint8_t i = 0; i < count; ++i)
  {
    TEST_ASSERT_TRUE(out[i].enabled);
  }
}

// Write, parse into a fresh table: the same entries; the text of the provisioning values is the file itself
// (six decimals, the shorter ones padded).
void test_write_read_back()
{
  CalEntry in[kCap];
  uint8_t n = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Ok), static_cast<int>(parse(kProvisionFile, in, n).error));
  in[3].enabled = false;
  char buf[cal_text_max(kCap)];
  const std::size_t len = write_calibration(in, n, buf, sizeof buf);
  TEST_ASSERT_EQUAL_size_t(std::strlen(buf), len);
  TEST_ASSERT_NOT_NULL(std::strstr(buf, R"({"id":"289e07e7b12209f9","a":0.989580,"b":0.837130,"enabled":false})"));
  const char *head = R"({"type":"onewire-cal","schema":1,"items":[{"id":"2865f502612206c6","a":0.984573,)"
                     R"("b":1.093883,"enabled":true},)";
  TEST_ASSERT_EQUAL_STRING_LEN(head, buf, std::strlen(head));
  CalEntry back[kCap];
  uint8_t m = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Ok), static_cast<int>(parse(buf, back, m).error));
  TEST_ASSERT_EQUAL_UINT8(n, m);
  for (uint8_t i = 0; i < n; ++i)
  {
    TEST_ASSERT_TRUE(rom_equal(in[i].rom, back[i].rom));
    TEST_ASSERT_EQUAL_FLOAT(in[i].a, back[i].a);
    TEST_ASSERT_EQUAL_FLOAT(in[i].b, back[i].b);
    TEST_ASSERT_EQUAL(in[i].enabled, back[i].enabled);
  }
}

// An empty table writes the frame only, which parses to no entries.
void test_write_empty()
{
  char buf[cal_text_max(0)];
  const std::size_t len = write_calibration(nullptr, 0, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING(R"({"type":"onewire-cal","schema":1,"items":[]})", buf);
  TEST_ASSERT_EQUAL_size_t(sizeof buf - 1, len);
  CalEntry out[kCap];
  uint8_t count = 7;
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Ok), static_cast<int>(parse(buf, out, count).error));
  TEST_ASSERT_EQUAL_UINT8(0, count);
}

// A full table of the longest entries (a 1.5, b -10, enabled false) fits cal_text_max(cap) with one byte to spare
// (the last entry has no separator); a buffer of the text length alone (no room for the NUL) gives 0.
void test_write_full_table_size()
{
  CalEntry in[kCap];
  for (uint8_t i = 0; i < kCap; ++i)
  {
    in[i].rom = numbered_rom(i);
    in[i].a = kCalAMax;
    in[i].b = kCalBMin;
    in[i].enabled = false;
  }
  char buf[cal_text_max(kCap)];
  const std::size_t len = write_calibration(in, kCap, buf, sizeof buf);
  TEST_ASSERT_EQUAL_size_t(cal_text_max(kCap) - 2, len);
  TEST_ASSERT_EQUAL_size_t(0, write_calibration(in, kCap, buf, len));
  TEST_ASSERT_EQUAL_STRING("", buf);
  TEST_ASSERT_EQUAL_size_t(len, write_calibration(in, kCap, buf, len + 1));
  CalEntry back[kCap];
  uint8_t m = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Ok), static_cast<int>(parse(buf, back, m).error));
  TEST_ASSERT_EQUAL_UINT8(kCap, m);
}

// a: 0.5 and 1.5 accepted, just outside refused; an integer is a number; a text is not.
void test_range_a()
{
  TEST_ASSERT_EQUAL(0, static_cast<int>(parse_one(R"({"id":"2865f502612206c6","a":0.5,"b":0,"enabled":true})")));
  TEST_ASSERT_EQUAL(0, static_cast<int>(parse_one(R"({"id":"2865f502612206c6","a":1.5,"b":0,"enabled":true})")));
  TEST_ASSERT_EQUAL(0, static_cast<int>(parse_one(R"({"id":"2865f502612206c6","a":1,"b":0,"enabled":true})")));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::A),
                    static_cast<int>(parse_one(R"({"id":"2865f502612206c6","a":0.4999,"b":0,"enabled":true})")));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::A),
                    static_cast<int>(parse_one(R"({"id":"2865f502612206c6","a":1.5001,"b":0,"enabled":true})")));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::A),
                    static_cast<int>(parse_one(R"({"id":"2865f502612206c6","a":"1","b":0,"enabled":true})")));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::A),
                    static_cast<int>(parse_one(R"({"id":"2865f502612206c6","b":0,"enabled":true})")));
}

// b: -10 and 10 accepted, just outside refused, missing refused.
void test_range_b()
{
  TEST_ASSERT_EQUAL(0, static_cast<int>(parse_one(R"({"id":"2865f502612206c6","a":1,"b":-10,"enabled":true})")));
  TEST_ASSERT_EQUAL(0, static_cast<int>(parse_one(R"({"id":"2865f502612206c6","a":1,"b":10,"enabled":true})")));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::B),
                    static_cast<int>(parse_one(R"({"id":"2865f502612206c6","a":1,"b":-10.001,"enabled":true})")));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::B),
                    static_cast<int>(parse_one(R"({"id":"2865f502612206c6","a":1,"b":10.001,"enabled":true})")));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::B),
                    static_cast<int>(parse_one(R"({"id":"2865f502612206c6","a":1,"enabled":true})")));
}

// NaN and the infinities are outside every range; the bounds themselves are inside.
void test_in_range_non_finite()
{
  TEST_ASSERT_FALSE(cal_in_range(std::numeric_limits<float>::quiet_NaN(), kCalAMin, kCalAMax));
  TEST_ASSERT_FALSE(cal_in_range(std::numeric_limits<float>::infinity(), kCalBMin, kCalBMax));
  TEST_ASSERT_FALSE(cal_in_range(-std::numeric_limits<float>::infinity(), kCalBMin, kCalBMax));
  TEST_ASSERT_TRUE(cal_in_range(kCalBMin, kCalBMin, kCalBMax));
  TEST_ASSERT_TRUE(cal_in_range(kCalBMax, kCalBMin, kCalBMax));
}

// Header errors: not an object, wrong or missing type, schema 2, items missing or not an array.
void test_parse_header_errors()
{
  CalEntry out[kCap];
  uint8_t count = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::NotObject), static_cast<int>(parse("[]", out, count).error));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::WrongType),
                    static_cast<int>(parse(R"({"type":"onewire","schema":1,"items":[]})", out, count).error));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::WrongType),
                    static_cast<int>(parse(R"({"schema":1,"items":[]})", out, count).error));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Schema),
                    static_cast<int>(parse(R"({"type":"onewire-cal","schema":2,"items":[]})", out, count).error));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Schema),
                    static_cast<int>(parse(R"({"type":"onewire-cal","items":[]})", out, count).error));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Items),
                    static_cast<int>(parse(R"({"type":"onewire-cal","schema":1})", out, count).error));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Items),
                    static_cast<int>(parse(R"({"type":"onewire-cal","schema":1,"items":{}})", out, count).error));
}

// Capacity: exactly cap entries accepted, cap + 1 refused with the index cap and nothing read.
void test_parse_capacity()
{
  CalEntry in[kCap + 1];
  for (uint8_t i = 0; i <= kCap; ++i)
  {
    in[i].rom = numbered_rom(i);
    in[i].enabled = true;
  }
  char buf[cal_text_max(kCap + 1)];
  TEST_ASSERT_TRUE(write_calibration(in, kCap + 1, buf, sizeof buf) > 0);
  CalEntry out[kCap + 1];
  uint8_t count = 0;
  const CalResult over = parse(buf, out, count, kCap);
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::TooMany), static_cast<int>(over.error));
  TEST_ASSERT_EQUAL_UINT8(kCap, over.index);
  TEST_ASSERT_EQUAL_UINT8(0, count);
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Ok), static_cast<int>(parse(buf, out, count, kCap + 1).error));
  TEST_ASSERT_EQUAL_UINT8(kCap + 1, count);
}

// Entry errors: not an object, an id of 15 digits, a bad CRC, a family that is no thermometer (iButton 0x01 with its
// CRC), the same id twice (case ignored), enabled missing or not a bool; the index is the failing entry.
void test_parse_entry_errors()
{
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Item), static_cast<int>(parse_one("1")));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Id),
                    static_cast<int>(parse_one(R"({"id":"2865f502612206c","a":1,"b":0,"enabled":true})")));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Id),
                    static_cast<int>(parse_one(R"({"id":"2865f502612206c7","a":1,"b":0,"enabled":true})")));
  Rom ibutton;
  ibutton.b[0] = 0x01;
  ibutton.b[1] = 0x42;
  ibutton.b[7] = crc8(ibutton.b, 7);
  char id[kRomTextLen + 1];
  rom_to_text(ibutton, id);
  char entry[128];
  std::snprintf(entry, sizeof entry, R"({"id":"%s","a":1,"b":0,"enabled":true})", id);
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Id), static_cast<int>(parse_one(entry)));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Id), static_cast<int>(parse_one(R"({"a":1,"b":0,"enabled":true})")));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Enabled),
                    static_cast<int>(parse_one(R"({"id":"2865f502612206c6","a":1,"b":0})")));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Enabled),
                    static_cast<int>(parse_one(R"({"id":"2865f502612206c6","a":1,"b":0,"enabled":1})")));
  CalEntry out[kCap];
  uint8_t count = 0;
  const CalResult dup = parse(R"({"type":"onewire-cal","schema":1,"items":[)"
                              R"({"id":"2865f502612206c6","a":1,"b":0,"enabled":true},)"
                              R"({"id":"288ce9f6b1220903","a":1,"b":0,"enabled":true},)"
                              R"({"id":"2865F502612206C6","a":1,"b":0,"enabled":false}]})",
                              out, count);
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Duplicate), static_cast<int>(dup.error));
  TEST_ASSERT_EQUAL_UINT8(2, dup.index);
  TEST_ASSERT_EQUAL_UINT8(2, count);
}

// API field of each error.
void test_error_field()
{
  char f[24];
  const struct
  {
    CalError e;
    uint8_t i;
    const char *field;
  } cases[] = {
      {CalError::Ok, 0, ""},           {CalError::NotObject, 0, ""},         {CalError::WrongType, 0, "type"},
      {CalError::Schema, 0, "schema"}, {CalError::Items, 0, "items"},        {CalError::TooMany, 20, "items"},
      {CalError::Item, 3, "items[3]"}, {CalError::Id, 4, "items[4].id"},     {CalError::Duplicate, 5, "items[5].id"},
      {CalError::A, 6, "items[6].a"},  {CalError::B, 19, "items[19].b"},     {CalError::Enabled, 0, "items[0].enabled"},
  };
  for (const auto &c : cases)
  {
    std::memset(f, 'x', sizeof f);
    cal_error_field({c.e, c.i}, f, sizeof f);
    TEST_ASSERT_EQUAL_STRING(c.field, f);
  }
}

// Every error has its own Polish text; the fallback is not used for a defined value.
void test_error_text()
{
  TEST_ASSERT_EQUAL_STRING("współczynnik a musi być liczbą od 0,5 do 1,5", cal_error_text(CalError::A));
  TEST_ASSERT_EQUAL_STRING("przesunięcie b musi być liczbą od -10 do 10 °C", cal_error_text(CalError::B));
  TEST_ASSERT_EQUAL_STRING("ten czujnik jest już na liście", cal_error_text(CalError::Duplicate));
  for (uint8_t e = 0; e <= static_cast<uint8_t>(CalError::Enabled); ++e)
  {
    TEST_ASSERT_NOT_EQUAL(0, std::strcmp("błędna korekta", cal_error_text(static_cast<CalError>(e))));
  }
  TEST_ASSERT_EQUAL_STRING("błędna korekta", cal_error_text(static_cast<CalError>(200)));
}

// Lookup: an entry that is on, one that is off (coefficients kept, not applied), a ROM not in the table, no table.
void test_lookup()
{
  CalEntry t[2];
  t[0].rom = rom_of("2865f502612206c6");
  t[0].a = 0.984573f;
  t[0].b = 1.093883f;
  t[0].enabled = true;
  t[1].rom = rom_of("288ce9f6b1220903");
  t[1].a = 1.005365f;
  t[1].b = 0.454084f;
  t[1].enabled = false;
  const Coeff on = cal_lookup(t, 2, rom_of("2865f502612206c6"));
  TEST_ASSERT_TRUE(on.on);
  TEST_ASSERT_EQUAL_FLOAT(0.984573f, on.a);
  TEST_ASSERT_EQUAL_FLOAT(1.093883f, on.b);
  const Coeff off = cal_lookup(t, 2, rom_of("288ce9f6b1220903"));
  TEST_ASSERT_FALSE(off.on);
  TEST_ASSERT_EQUAL_FLOAT(1.005365f, off.a);
  TEST_ASSERT_FALSE(cal_lookup(t, 2, rom_of("28968837b2220706")).on);
  TEST_ASSERT_FALSE(cal_lookup(t, 1, rom_of("288ce9f6b1220903")).on);
  TEST_ASSERT_FALSE(cal_lookup(nullptr, 0, rom_of("2865f502612206c6")).on);
}

// Off: exactly the plain conversions for positive, negative and truncating values.
void test_apply_pass_through()
{
  for (const int32_t raw : {0, 1, -1, -3, 401, -401, 2000, -880})
  {
    const Corrected c = cal_apply(Coeff{}, raw);
    TEST_ASSERT_EQUAL_INT32(hub_hundredths(raw), c.hundredths);
    TEST_ASSERT_EQUAL_INT16(to_tenths(raw), c.tenths);
  }
  Coeff disabled;
  disabled.a = 1.5f;
  disabled.b = 10.0f;
  TEST_ASSERT_EQUAL_INT32(hub_hundredths(401), cal_apply(disabled, 401).hundredths);
}

// On: 25.0625 °C with the first provisioning sensor gives 25.769466 °C (2577 hundredths, 25.8 °C); -9.625 °C with
// a 1, b 0.5 gives -9.125 °C (-913 hundredths half away from zero, -9.1 °C); a 1, b 0 gives the exact value.
void test_apply_corrects()
{
  Coeff c;
  c.on = true;
  c.a = 0.984573f;
  c.b = 1.093883f;
  Corrected r = cal_apply(c, 401);
  TEST_ASSERT_EQUAL_INT32(2577, r.hundredths);
  TEST_ASSERT_EQUAL_INT16(258, r.tenths);
  c.a = 1.0f;
  c.b = 0.5f;
  r = cal_apply(c, -154);
  TEST_ASSERT_EQUAL_INT32(-913, r.hundredths);
  TEST_ASSERT_EQUAL_INT16(-91, r.tenths);
  c.b = 0.0f;
  r = cal_apply(c, 401);
  TEST_ASSERT_EQUAL_INT32(2506, r.hundredths);
  TEST_ASSERT_EQUAL_INT16(251, r.tenths);
  c.a = kCalAMax;
  c.b = kCalBMax;
  r = cal_apply(c, 2000);
  TEST_ASSERT_EQUAL_INT32(19750, r.hundredths);
  TEST_ASSERT_EQUAL_INT16(1975, r.tenths);
}

// No buffer, no room, a buffer shorter than the frame, one cut inside the entries and one without room for the
// closing "]}" all give 0 and an empty text (when there is a buffer).
void test_write_truncated()
{
  CalEntry in[2];
  in[0].rom = numbered_rom(1);
  in[1].rom = numbered_rom(2);
  char buf[cal_text_max(2)];
  TEST_ASSERT_EQUAL_size_t(0, write_calibration(in, 2, nullptr, sizeof buf));
  TEST_ASSERT_EQUAL_size_t(0, write_calibration(in, 2, buf, 0));
  const std::size_t full = write_calibration(in, 2, buf, sizeof buf);
  TEST_ASSERT_TRUE(full > 0);
  for (const std::size_t cap : {std::size_t{10}, std::size_t{60}, full - 1, full})
  {
    std::memset(buf, 'x', sizeof buf);
    TEST_ASSERT_EQUAL_size_t(0, write_calibration(in, 2, buf, cap));
    TEST_ASSERT_EQUAL_STRING("", buf);
  }
}

// No output buffer or no room: nothing written, no crash.
void test_error_field_no_buffer()
{
  cal_error_field({CalError::A, 1}, nullptr, 8);
  char f[4] = {'x', 'y', 'z', '\0'};
  cal_error_field({CalError::A, 1}, f, 0);
  TEST_ASSERT_EQUAL_STRING("xyz", f);
}

// A change of the switch or of a coefficient while on differs; off on both sides never does.
void test_differs()
{
  Coeff off;
  Coeff off_other;
  off_other.a = 1.2f;
  off_other.b = -3.0f;
  TEST_ASSERT_FALSE(cal_differs(off, off_other));
  Coeff on;
  on.on = true;
  TEST_ASSERT_TRUE(cal_differs(off, on));
  TEST_ASSERT_TRUE(cal_differs(on, off));
  TEST_ASSERT_FALSE(cal_differs(on, on));
  Coeff on_a = on;
  on_a.a = 1.01f;
  TEST_ASSERT_TRUE(cal_differs(on, on_a));
  Coeff on_b = on;
  on_b.b = 0.01f;
  TEST_ASSERT_TRUE(cal_differs(on, on_b));
}

// Restore decision: the same table equals itself; another count, ROM, switch or a coefficient that writes another
// text (one millionth) differs; a difference below what the file keeps does not; two empty tables are equal.
void test_tables_equal()
{
  CalEntry a[kCap];
  CalEntry b[kCap];
  uint8_t na = 0;
  uint8_t nb = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Ok), static_cast<int>(parse(kProvisionFile, a, na).error));
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Ok), static_cast<int>(parse(kProvisionFile, b, nb).error));
  TEST_ASSERT_TRUE(cal_tables_equal(a, na, b, nb));
  TEST_ASSERT_FALSE(cal_tables_equal(a, na, b, static_cast<uint8_t>(nb - 1)));
  b[3].enabled = false;
  TEST_ASSERT_FALSE(cal_tables_equal(a, na, b, nb));
  b[3].enabled = true;
  b[4].rom = numbered_rom(7);
  TEST_ASSERT_FALSE(cal_tables_equal(a, na, b, nb));
  b[4].rom = a[4].rom;
  b[5].a = a[5].a + 1e-6f;
  TEST_ASSERT_FALSE(cal_tables_equal(a, na, b, nb));
  b[5].a = a[5].a;
  b[6].b = a[6].b - 1e-6f;
  TEST_ASSERT_FALSE(cal_tables_equal(a, na, b, nb));
  b[6].b = a[6].b + 1e-8f;
  TEST_ASSERT_TRUE(cal_tables_equal(a, na, b, nb));
  TEST_ASSERT_TRUE(cal_tables_equal(nullptr, 0, nullptr, 0));
  TEST_ASSERT_FALSE(cal_tables_equal(nullptr, 0, b, nb));
}

// Backup round trip (settings backup member "onewire_cal"): the file text written from a table, parsed again, gives an
// equal table.
void test_backup_round_trip()
{
  CalEntry a[kCap];
  uint8_t na = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Ok), static_cast<int>(parse(kProvisionFile, a, na).error));
  char text[cal_text_max(kCap)];
  TEST_ASSERT_TRUE(write_calibration(a, na, text, sizeof text) > 0);
  CalEntry b[kCap];
  uint8_t nb = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(CalError::Ok), static_cast<int>(parse(text, b, nb).error));
  TEST_ASSERT_TRUE(cal_tables_equal(a, na, b, nb));
}

// A noted change stays pending after begin and clears only with finish.
void test_change_gate_pending_until_finish()
{
  ChangeGate g;
  uint32_t t = 0;
  TEST_ASSERT_TRUE(g.begin(t));
  g.finish(t);
  TEST_ASSERT_FALSE(g.pending());
  g.note();
  TEST_ASSERT_TRUE(g.begin(t));
  TEST_ASSERT_TRUE(g.pending());
  g.finish(t);
  TEST_ASSERT_FALSE(g.pending());
}

// A note during the work gives a newer ticket: pending after finish(old), next begin works again.
void test_change_gate_note_during_work_stays_pending()
{
  ChangeGate g;
  uint32_t t = 0;
  TEST_ASSERT_TRUE(g.begin(t));
  g.note();
  g.finish(t);
  TEST_ASSERT_TRUE(g.pending());
  uint32_t t2 = 0;
  TEST_ASSERT_TRUE(g.begin(t2));
  TEST_ASSERT_EQUAL_UINT32(t + 1, t2);
  g.finish(t2);
  TEST_ASSERT_FALSE(g.pending());
}

// Work not finished (busy lock) leaves the change pending; the next begin returns the same ticket.
void test_change_gate_unfinished_retries_same_ticket()
{
  ChangeGate g;
  uint32_t t = 0;
  TEST_ASSERT_TRUE(g.begin(t));
  TEST_ASSERT_TRUE(g.pending());
  uint32_t t2 = 0;
  TEST_ASSERT_TRUE(g.begin(t2));
  TEST_ASSERT_EQUAL_UINT32(t, t2);
  TEST_ASSERT_TRUE(g.pending());
}

// A fresh gate is pending and its first begin has work (the first step reads the switch).
void test_change_gate_starts_pending()
{
  ChangeGate g;
  TEST_ASSERT_TRUE(g.pending());
  uint32_t t = 0;
  TEST_ASSERT_TRUE(g.begin(t));
}

// After finish without a new note, begin has nothing to do.
void test_change_gate_second_begin_without_note()
{
  ChangeGate g;
  uint32_t t = 0;
  TEST_ASSERT_TRUE(g.begin(t));
  g.finish(t);
  TEST_ASSERT_FALSE(g.begin(t));
  TEST_ASSERT_FALSE(g.pending());
}

// Runs the suite.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_parse_provision_file);
  RUN_TEST(test_write_read_back);
  RUN_TEST(test_write_empty);
  RUN_TEST(test_write_full_table_size);
  RUN_TEST(test_range_a);
  RUN_TEST(test_range_b);
  RUN_TEST(test_in_range_non_finite);
  RUN_TEST(test_parse_header_errors);
  RUN_TEST(test_parse_capacity);
  RUN_TEST(test_parse_entry_errors);
  RUN_TEST(test_error_field);
  RUN_TEST(test_error_text);
  RUN_TEST(test_lookup);
  RUN_TEST(test_apply_pass_through);
  RUN_TEST(test_apply_corrects);
  RUN_TEST(test_differs);
  RUN_TEST(test_write_truncated);
  RUN_TEST(test_error_field_no_buffer);
  RUN_TEST(test_tables_equal);
  RUN_TEST(test_backup_round_trip);
  RUN_TEST(test_change_gate_pending_until_finish);
  RUN_TEST(test_change_gate_note_during_work_stays_pending);
  RUN_TEST(test_change_gate_unfinished_retries_same_ticket);
  RUN_TEST(test_change_gate_starts_pending);
  RUN_TEST(test_change_gate_second_begin_without_note);
  return UNITY_END();
}
