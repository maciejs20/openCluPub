// Purpose: host tests of the 1-Wire plugin logic of lib/plugins/onewire_model (docs/clu-plugins.md 13), run on the
// PC: pio test -e native.  Covers CRC8 with published vectors, ROM codes and their text, the serial numbers
// of the CLU, the ROM search over simulated buses (empty, one device, branch conflicts, 20 devices, a device
// leaving, a corrupted code), the RMT slot symbols and their decoding, the DS18B20 and DS18S20 scratchpads
// at the data sheet values and resolutions,
// rounding to 1/10 °C, conversion times, lost-sensor tracking, the bus cycle, the sensor table, bindings,
// the dashboard level and the plugin file (parse, write and read back, pin conflict); since 0.1.257 the hub
// table (candidates from the bus and MQTT, the ROM of a topic, the typed id, the device name) and the
// connection reports of a sensor object (loss once, return, never heard, Lua load).
#include <unity.h>

#include <ArduinoJson.h>

#include <cstdio>
#include <cstring>

#include "bus_runtime.h"
#include "bus_set.h"
#include "ds18x20.h"
#include "hub_sensors.h"
#include "onewire_config.h"
#include "onewire_proto.h"
#include "reading_average.h"
#include "rom_search.h"
#include "sensor_link.h"
#include "slot_timing.h"

using namespace onewire_model;

void setUp() {}
void tearDown() {}

namespace
{

// Makes a ROM of `family` with serial bytes s0..s5 and its CRC.
Rom make_rom(uint8_t family, uint8_t s0, uint8_t s1, uint8_t s2, uint8_t s3, uint8_t s4, uint8_t s5)
{
  Rom r;
  const uint8_t b[7] = {family, s0, s1, s2, s3, s4, s5};
  std::memcpy(r.b, b, 7);
  r.b[7] = crc8(r.b, 7);
  return r;
}

// Family of a ROM with family code `f`, as an int for the assertions.
int family_code(uint8_t f)
{
  return static_cast<int>(family_of(make_rom(f, 1, 0, 0, 0, 0, 0)));
}

// Simulated bus: every device answers the search like a real one (wired AND on the read slots, devices
// whose bit differs from the written direction drop out).  `leave_at` removes the last device after that
// many triplets of a pass; `flip_at` inverts the direction a device reads at that bit (a corrupted code).
class SimBus : public TripletBus
{
public:
  Rom roms[kSensorCap + 2];
  int count = 0;
  int leave_at = -1;
  int flip_at = -1;
  int resets = 0;
  uint8_t last_cmd = 0;

  // Presence when any device is attached; all devices take part in the next pass.
  bool reset(bool &presence) override
  {
    ++resets;
    presence = count > 0;
    for (int i = 0; i < count; ++i)
    {
      active_[i] = true;
    }
    bit_ = 0;
    return true;
  }

  // Records the command.
  bool write_byte(uint8_t value) override
  {
    last_cmd = value;
    return true;
  }

  // Two read slots and the direction write, like the RMT driver with triplet_direction().
  bool triplet(bool want, Triplet &out) override
  {
    if (bit_ == leave_at && count > 0)
    {
      --count;
      active_[count] = false;
    }
    bool id = true;
    bool cmp = true;
    for (int i = 0; i < count; ++i)
    {
      if (!active_[i])
      {
        continue;
      }
      const bool b = bit_of(i);
      id = id && b;
      cmp = cmp && !b;
    }
    out.id_bit = id;
    out.cmp_bit = cmp;
    out.dir = triplet_direction(id, cmp, want);
    for (int i = 0; i < count; ++i)
    {
      if (active_[i] && bit_of(i) != out.dir)
      {
        active_[i] = false;
      }
    }
    if (bit_ == flip_at)
    {
      out.dir = !out.dir;
    }
    ++bit_;
    return true;
  }

private:
  bool active_[kSensorCap + 2] = {};
  int bit_ = 0;

  // Bit `bit_` of device `i`, bus order.
  bool bit_of(int i) const
  {
    return (roms[i].b[bit_ / 8] >> (bit_ % 8) & 1u) != 0;
  }
};

// Runs a whole pass; returns the number found and the final result.
int search_all(SimBus &bus, Rom *found, int cap, SearchResult &last)
{
  RomSearch s;
  s.begin();
  int n = 0;
  while (true)
  {
    Rom r;
    last = s.next(bus, r);
    if (last != SearchResult::Found || n >= cap)
    {
      return n;
    }
    found[n++] = r;
  }
}

// Scratchpad with temperature register `t` (LSB, MSB), configuration `config` and the CRC.
void b20_pad(uint16_t t, uint8_t config, uint8_t (&sp)[kScratchpadLen])
{
  const uint8_t b[8] = {static_cast<uint8_t>(t & 0xFF), static_cast<uint8_t>(t >> 8), 0x4B, 0x46, config, 0xFF, 0x0C,
                        0x10};
  std::memcpy(sp, b, 8);
  sp[8] = crc8(sp, 8);
}

// DS18S20 scratchpad with register `t`, COUNT_REMAIN `remain`, COUNT_PER_C `per_c` and the CRC.
void s20_pad(uint16_t t, uint8_t remain, uint8_t per_c, uint8_t (&sp)[kScratchpadLen])
{
  const uint8_t b[8] = {static_cast<uint8_t>(t & 0xFF), static_cast<uint8_t>(t >> 8), 0x4B, 0x46, 0xFF, 0xFF, remain,
                        per_c};
  std::memcpy(sp, b, 8);
  sp[8] = crc8(sp, 8);
}

// DS18B20 12-bit reading in 1/16 °C and 1/10 °C.
void check_b20(uint16_t reg, int32_t sixteenths, int16_t tenths)
{
  uint8_t sp[kScratchpadLen];
  b20_pad(reg, 0x7F, sp);
  Reading r;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ReadError::Ok), static_cast<int>(parse_scratchpad(Family::Ds18b20, sp, r)));
  TEST_ASSERT_EQUAL_INT32(sixteenths, r.sixteenths);
  TEST_ASSERT_EQUAL_UINT8(12, r.bits);
  TEST_ASSERT_EQUAL_INT16(tenths, to_tenths(r.sixteenths));
}

// DS18S20 extended-resolution reading in 1/16 °C and 1/10 °C.
void check_s20(uint16_t reg, uint8_t remain, int32_t sixteenths, int16_t tenths)
{
  uint8_t sp[kScratchpadLen];
  s20_pad(reg, remain, 16, sp);
  Reading r;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ReadError::Ok), static_cast<int>(parse_scratchpad(Family::Ds18s20, sp, r)));
  TEST_ASSERT_EQUAL_INT32(sixteenths, r.sixteenths);
  TEST_ASSERT_EQUAL_INT16(tenths, to_tenths(r.sixteenths));
}

// Test board: GPIO6 with the 1-Wire capability, GPIO4 without it, GPIO0 a boot pin with a role.
const board_model::BoardPin kPins[] = {
    {0, board_model::Role::LcdData, board_model::kCapNone, true, "", "ekran"},
    {4, board_model::Role::None, board_model::kCapDin | board_model::kCapDout, false, "", ""},
    {6, board_model::Role::None, board_model::kCapDin | board_model::kCapOneWire, false, "Sensor", ""},
};
constexpr BoardView kBoard{"test-board", kPins, 3, nullptr, 0, nullptr};

// Parses a JSON text with the test board.
ConfigResult parse_text(const char *text, Config &out)
{
  JsonDocument doc;
  deserializeJson(doc, text);
  return parse_config(doc.as<JsonVariantConst>(), kBoard, out);
}

} // namespace

// ------------------------------------------------------------------ CRC8 and ROM codes

// Published Maxim CRC8 vectors: "123456789" -> 0xA1, the AN27 ROM example -> 0xA2, the DS18B20
// power-on scratchpad -> 0x1C; no bytes -> 0.
void test_crc8_known_vectors()
{
  const uint8_t check[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  TEST_ASSERT_EQUAL_HEX8(0xA1, crc8(check, sizeof check));
  const uint8_t an27[] = {0x02, 0x1C, 0xB8, 0x01, 0x00, 0x00, 0x00};
  TEST_ASSERT_EQUAL_HEX8(0xA2, crc8(an27, sizeof an27));
  const uint8_t pad[] = {0x50, 0x05, 0x4B, 0x46, 0x7F, 0xFF, 0x0C, 0x10};
  TEST_ASSERT_EQUAL_HEX8(0x1C, crc8(pad, sizeof pad));
  TEST_ASSERT_EQUAL_HEX8(0x00, crc8(check, 0));
}

// A code is valid with a matching CRC and not all zero.
void test_rom_valid()
{
  Rom good = make_rom(0x28, 1, 2, 3, 4, 5, 6);
  TEST_ASSERT_TRUE(rom_valid(good));
  Rom bad = good;
  bad.b[7] ^= 0x01;
  TEST_ASSERT_FALSE(rom_valid(bad));
  TEST_ASSERT_FALSE(rom_valid(Rom{}));
}

// Text form: 16 lower-case digits in bus order; parsing takes either case, nothing else.
void test_rom_text()
{
  const Rom r = make_rom(0x28, 0xAB, 0x01, 0x02, 0x03, 0x04, 0x05);
  char text[kRomTextLen + 1];
  rom_to_text(r, text);
  char expect[kRomTextLen + 1];
  std::snprintf(expect, sizeof expect, "28ab010203040500");
  std::snprintf(expect + 14, 3, "%02x", r.b[7]);
  TEST_ASSERT_EQUAL_STRING(expect, text);
  Rom back;
  TEST_ASSERT_TRUE(rom_from_text(text, back));
  TEST_ASSERT_TRUE(rom_equal(r, back));
  TEST_ASSERT_TRUE(rom_from_text("28AB0102030405FF", back));
  TEST_ASSERT_EQUAL_HEX8(0xFF, back.b[7]);
  TEST_ASSERT_FALSE(rom_from_text("28ab01020304050", back));   // 15 digits
  TEST_ASSERT_FALSE(rom_from_text("28ab0102030405000", back)); // 17 digits
  TEST_ASSERT_FALSE(rom_from_text("28ab01020304050g", back));
  TEST_ASSERT_FALSE(rom_from_text("", back));
  TEST_ASSERT_FALSE(rom_from_text(nullptr, back));
}

// Families: DS18B20 and DS1822 one format, DS18S20 the other, anything else unsupported.
void test_family_of()
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Family::Ds18b20), family_code(0x28));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Family::Ds18b20), family_code(0x22));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Family::Ds18s20), family_code(0x10));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Family::Unsupported), family_code(0x01));
  TEST_ASSERT_EQUAL_STRING("ds18b20", family_name(Family::Ds18b20));
  TEST_ASSERT_EQUAL_STRING("ds18s20", family_name(Family::Ds18s20));
  TEST_ASSERT_EQUAL_STRING("other", family_name(Family::Unsupported));
}

// Object SN = low 32 bits of the serial (rom[1] least significant); serial[4] and serial[5] do not count.
void test_clu_serial_numbers()
{
  const Rom low = make_rom(0x28, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66);
  TEST_ASSERT_EQUAL_HEX32(0x44332211u, clu_sensor_sn(low));
  const Rom high = make_rom(0x28, 0x01, 0x00, 0x00, 0x80, 0x55, 0x66);
  TEST_ASSERT_EQUAL_HEX32(0x80000001u, clu_sensor_sn(high));
  const Rom other_top = make_rom(0x28, 0x01, 0x00, 0x00, 0x80, 0x00, 0x00);
  TEST_ASSERT_EQUAL_HEX32(clu_sensor_sn(high), clu_sensor_sn(other_top));
}

// ------------------------------------------------------------------ ROM search

// AN187 direction table.
void test_triplet_direction()
{
  TEST_ASSERT_FALSE(triplet_direction(false, true, true));
  TEST_ASSERT_TRUE(triplet_direction(true, false, false));
  TEST_ASSERT_FALSE(triplet_direction(false, false, false));
  TEST_ASSERT_TRUE(triplet_direction(false, false, true));
  TEST_ASSERT_TRUE(triplet_direction(true, true, false));
}

// No presence: NoDevices and no search command.
void test_search_empty_bus()
{
  SimBus bus;
  Rom found[1];
  SearchResult last;
  TEST_ASSERT_EQUAL_INT(0, search_all(bus, found, 1, last));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(SearchResult::NoDevices), static_cast<int>(last));
  TEST_ASSERT_EQUAL_HEX8(0, bus.last_cmd);
}

// One device: found with the search command, then Done without another reset.
void test_search_one_device()
{
  SimBus bus;
  bus.roms[0] = make_rom(0x28, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60);
  bus.count = 1;
  Rom found[2];
  SearchResult last;
  TEST_ASSERT_EQUAL_INT(1, search_all(bus, found, 2, last));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(SearchResult::Done), static_cast<int>(last));
  TEST_ASSERT_TRUE(rom_equal(bus.roms[0], found[0]));
  TEST_ASSERT_EQUAL_HEX8(kCmdSearchRom, bus.last_cmd);
  TEST_ASSERT_EQUAL_INT(1, bus.resets);
}

// Codes that differ in the first bit, a middle bit and the last serial bit (branch conflicts at several
// depths): every one found once, in ascending bus-order bit sequence.
void test_search_branch_conflicts()
{
  SimBus bus;
  bus.roms[0] = make_rom(0x28, 0x01, 0, 0, 0, 0, 0x80);
  bus.roms[1] = make_rom(0x28, 0x01, 0, 0, 0, 0, 0x00);
  bus.roms[2] = make_rom(0x10, 0x01, 0, 0, 0, 0, 0x00);
  bus.roms[3] = make_rom(0x28, 0x01, 0x10, 0, 0, 0, 0x00);
  bus.count = 4;
  Rom found[4];
  SearchResult last;
  TEST_ASSERT_EQUAL_INT(4, search_all(bus, found, 4, last));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(SearchResult::Done), static_cast<int>(last));
  for (int i = 0; i < 4; ++i)
  {
    int hits = 0;
    for (int k = 0; k < 4; ++k)
    {
      hits += rom_equal(bus.roms[i], found[k]) ? 1 : 0;
    }
    TEST_ASSERT_EQUAL_INT(1, hits);
  }
  // Family 0x10 has bit 0 = 0 and 0x28 too; 0x10 has bit 3 = 0 where 0x28 has 1: the 0 branch first.
  TEST_ASSERT_EQUAL_HEX8(0x10, found[0].b[0]);
}

// Twenty devices that share all but one serial byte: all found, Done after the last.
void test_search_twenty_devices()
{
  SimBus bus;
  for (int i = 0; i < 20; ++i)
  {
    bus.roms[i] = make_rom(0x28, static_cast<uint8_t>(i * 13), 0xAA, 0, 0, 0, 0);
  }
  bus.count = 20;
  Rom found[21];
  SearchResult last;
  TEST_ASSERT_EQUAL_INT(20, search_all(bus, found, 21, last));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(SearchResult::Done), static_cast<int>(last));
}

// A device leaving in the middle of a pass makes both read slots 1: BusError, and the next pass starts over.
void test_search_device_leaves()
{
  SimBus bus;
  bus.roms[0] = make_rom(0x28, 0x01, 0, 0, 0, 0, 0);
  bus.count = 1;
  bus.leave_at = 20;
  Rom found[1];
  SearchResult last;
  TEST_ASSERT_EQUAL_INT(0, search_all(bus, found, 1, last));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(SearchResult::BusError), static_cast<int>(last));
}

// A code read with a wrong bit fails its CRC: CrcError, nothing reported.
void test_search_crc_error()
{
  SimBus bus;
  bus.roms[0] = make_rom(0x28, 0x01, 0x02, 0, 0, 0, 0);
  bus.count = 1;
  bus.flip_at = 30;
  Rom found[1];
  SearchResult last;
  TEST_ASSERT_EQUAL_INT(0, search_all(bus, found, 1, last));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(SearchResult::CrcError), static_cast<int>(last));
}

// Result names of docs/api.md.
void test_search_result_names()
{
  TEST_ASSERT_EQUAL_STRING("found", search_result_name(SearchResult::Found));
  TEST_ASSERT_EQUAL_STRING("done", search_result_name(SearchResult::Done));
  TEST_ASSERT_EQUAL_STRING("no_devices", search_result_name(SearchResult::NoDevices));
  TEST_ASSERT_EQUAL_STRING("bus_error", search_result_name(SearchResult::BusError));
  TEST_ASSERT_EQUAL_STRING("crc_error", search_result_name(SearchResult::CrcError));
}

// ------------------------------------------------------------------ slot timing

// Transmitted symbols: reset 480 us low then released; 1 = 6 us low, 0 = 60 us low, 70 us slots; a byte
// least significant bit first.
void test_slot_symbols()
{
  const Symbol r = reset_symbol();
  TEST_ASSERT_EQUAL_UINT16(480, r.dur0);
  TEST_ASSERT_EQUAL_UINT8(0, r.level0);
  TEST_ASSERT_EQUAL_UINT8(1, r.level1);
  const Symbol one = bit_symbol(true);
  const Symbol zero = bit_symbol(false);
  TEST_ASSERT_EQUAL_UINT16(6, one.dur0);
  TEST_ASSERT_EQUAL_UINT16(60, zero.dur0);
  TEST_ASSERT_EQUAL_UINT16(70, one.dur0 + one.dur1);
  TEST_ASSERT_EQUAL_UINT16(70, zero.dur0 + zero.dur1);
  Symbol b[8];
  byte_symbols(0x55, b);
  TEST_ASSERT_EQUAL_UINT16(6, b[0].dur0);
  TEST_ASSERT_EQUAL_UINT16(60, b[1].dur0);
  TEST_ASSERT_EQUAL_UINT16(6, b[6].dur0);
  TEST_ASSERT_EQUAL_UINT16(60, b[7].dur0);
}

// Presence: own reset low, a release of at least 15 us, a low of at least 60 us; anything shorter or
// missing is no presence.
void test_decode_presence()
{
  const Symbol ok[] = {{480, 0, 30, 1}, {120, 0, 0, 1}};
  TEST_ASSERT_TRUE(decode_presence(ok, 2));
  const Symbol short_pulse[] = {{480, 0, 30, 1}, {59, 0, 0, 1}};
  TEST_ASSERT_FALSE(decode_presence(short_pulse, 2));
  const Symbol edge[] = {{480, 0, 15, 1}, {60, 0, 0, 1}};
  TEST_ASSERT_TRUE(decode_presence(edge, 2));
  const Symbol early[] = {{480, 0, 14, 1}, {120, 0, 0, 1}};
  TEST_ASSERT_FALSE(decode_presence(early, 2));
  const Symbol none[] = {{480, 0, 0, 1}};
  TEST_ASSERT_FALSE(decode_presence(none, 1));
  TEST_ASSERT_FALSE(decode_presence(nullptr, 0));
}

// Read slots: a low under 15 us is 1, 15 us and more is 0; fewer symbols than slots fails.
void test_decode_bits()
{
  const Symbol rx[] = {{6, 0, 64, 1}, {30, 0, 40, 1}, {14, 0, 56, 1}, {15, 0, 55, 1}};
  uint8_t v = 0xFF;
  TEST_ASSERT_TRUE(decode_bits(rx, 4, 4, v));
  TEST_ASSERT_EQUAL_HEX8(0x05, v);
  TEST_ASSERT_TRUE(decode_bits(rx, 4, 2, v));
  TEST_ASSERT_EQUAL_HEX8(0x01, v);
  TEST_ASSERT_FALSE(decode_bits(rx, 3, 4, v));
  TEST_ASSERT_FALSE(decode_bits(rx, 4, 9, v));
  const Symbol high[] = {{6, 1, 64, 0}};
  TEST_ASSERT_FALSE(decode_bits(high, 1, 1, v));
}

// ------------------------------------------------------------------ DS18B20 / DS18S20

// DS18B20 data sheet table at 12 bits: +85 (0550h), +25.0625 (0191h), -0.5 (FFF8h), -10.125 (FF5Eh),
// -25.0625 (FE6Fh), -55 (FC90h).
void test_ds18b20_datasheet_values()
{
  check_b20(0x0550, 1360, 850);
  check_b20(0x0191, 401, 251);
  check_b20(0xFFF8, -8, -5);
  check_b20(0xFF5E, -162, -101);
  check_b20(0xFE6F, -401, -251);
  check_b20(0xFC90, -880, -550);
}

// 9 bits (configuration 1Fh): the three undefined low bits are cleared, 1/2 °C steps (also below zero).
void test_ds18b20_nine_bits()
{
  uint8_t sp[kScratchpadLen];
  Reading r;
  b20_pad(0x0191, 0x1F, sp);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ReadError::Ok), static_cast<int>(parse_scratchpad(Family::Ds18b20, sp, r)));
  TEST_ASSERT_EQUAL_UINT8(9, r.bits);
  TEST_ASSERT_EQUAL_INT32(400, r.sixteenths);
  b20_pad(0xFF5E, 0x1F, sp);
  parse_scratchpad(Family::Ds18b20, sp, r);
  TEST_ASSERT_EQUAL_INT32(-168, r.sixteenths);
  b20_pad(0x0550, 0x1F, sp);
  parse_scratchpad(Family::Ds18b20, sp, r);
  TEST_ASSERT_EQUAL_INT32(1360, r.sixteenths);
}

// 10 and 11 bits read their resolution from the configuration register.
void test_ds18b20_ten_eleven_bits()
{
  uint8_t sp[kScratchpadLen];
  Reading r;
  b20_pad(0x0191, 0x3F, sp);
  parse_scratchpad(Family::Ds18b20, sp, r);
  TEST_ASSERT_EQUAL_UINT8(10, r.bits);
  TEST_ASSERT_EQUAL_INT32(400, r.sixteenths);
  b20_pad(0x0193, 0x5F, sp);
  parse_scratchpad(Family::Ds18b20, sp, r);
  TEST_ASSERT_EQUAL_UINT8(11, r.bits);
  TEST_ASSERT_EQUAL_INT32(402, r.sixteenths);
}

// DS18S20 with the extended resolution: +85 (00AAh, the power-on value), +25.0625, -0.5, -10.125,
// -25.0625, -55, with COUNT_REMAIN chosen by the data sheet formula.
void test_ds18s20_datasheet_values()
{
  check_s20(0x00AA, 12, 1360, 850);
  check_s20(0x0032, 11, 401, 251);
  check_s20(0xFFFF, 4, -8, -5);
  check_s20(0xFFEC, 14, -162, -101);
  check_s20(0xFFCE, 13, -401, -251);
  check_s20(0xFF92, 12, -880, -550);
}

// DS18S20 without a valid COUNT_PER_C: the plain half-degree register (9 bits).
void test_ds18s20_nine_bits()
{
  uint8_t sp[kScratchpadLen];
  s20_pad(0xFFCE, 0, 0, sp);
  Reading r;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ReadError::Ok), static_cast<int>(parse_scratchpad(Family::Ds18s20, sp, r)));
  TEST_ASSERT_EQUAL_UINT8(9, r.bits);
  TEST_ASSERT_EQUAL_INT32(-400, r.sixteenths);
  s20_pad(0x0033, 0, 0, sp);
  parse_scratchpad(Family::Ds18s20, sp, r);
  TEST_ASSERT_EQUAL_INT32(408, r.sixteenths);
}

// Rejected scratchpads: nobody answered (all FF), shorted bus (all 0), a wrong CRC, an unsupported family.
void test_scratchpad_rejected()
{
  uint8_t sp[kScratchpadLen];
  Reading r;
  std::memset(sp, 0xFF, sizeof sp);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ReadError::NoResponse),
                        static_cast<int>(parse_scratchpad(Family::Ds18b20, sp, r)));
  std::memset(sp, 0x00, sizeof sp);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ReadError::AllZero),
                        static_cast<int>(parse_scratchpad(Family::Ds18b20, sp, r)));
  b20_pad(0x0191, 0x7F, sp);
  sp[0] ^= 0x01;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ReadError::Crc), static_cast<int>(parse_scratchpad(Family::Ds18b20, sp, r)));
  b20_pad(0x0191, 0x7F, sp);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ReadError::Unsupported),
                        static_cast<int>(parse_scratchpad(Family::Unsupported, sp, r)));
  TEST_ASSERT_EQUAL_STRING("no_response", read_error_name(ReadError::NoResponse));
  TEST_ASSERT_EQUAL_STRING("all_zero", read_error_name(ReadError::AllZero));
  TEST_ASSERT_EQUAL_STRING("crc", read_error_name(ReadError::Crc));
  TEST_ASSERT_EQUAL_STRING("unsupported", read_error_name(ReadError::Unsupported));
  TEST_ASSERT_EQUAL_STRING("ok", read_error_name(ReadError::Ok));
}

// Rounding half away from zero at the exact halves.
void test_to_tenths_rounding()
{
  TEST_ASSERT_EQUAL_INT16(0, to_tenths(0));
  TEST_ASSERT_EQUAL_INT16(1, to_tenths(1));    // 0.0625 -> 0.1
  TEST_ASSERT_EQUAL_INT16(-1, to_tenths(-1));  // -0.0625 -> -0.1
  TEST_ASSERT_EQUAL_INT16(3, to_tenths(4));    // 0.25 -> 0.3
  TEST_ASSERT_EQUAL_INT16(-3, to_tenths(-4));  // -0.25 -> -0.3
  TEST_ASSERT_EQUAL_INT16(2000, to_tenths(3200));
}

// Conversion times of the data sheet per resolution; anything else the 12-bit maximum.
void test_conversion_ms()
{
  TEST_ASSERT_EQUAL_UINT32(94, conversion_ms(9));
  TEST_ASSERT_EQUAL_UINT32(188, conversion_ms(10));
  TEST_ASSERT_EQUAL_UINT32(375, conversion_ms(11));
  TEST_ASSERT_EQUAL_UINT32(750, conversion_ms(12));
  TEST_ASSERT_EQUAL_UINT32(750, conversion_ms(0));
  TEST_ASSERT_EQUAL_UINT32(750, kConversionMaxMs);
}

// ------------------------------------------------------------------ tracking

// Lost after exactly 3 failures in a row while present, reported once; a reading reconnects.
void test_track_lost_after_limit()
{
  Track t;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TrackEvent::Connected), static_cast<int>(track_read(t, true, 3)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TrackEvent::None), static_cast<int>(track_read(t, true, 3)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TrackEvent::None), static_cast<int>(track_read(t, false, 3)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TrackEvent::None), static_cast<int>(track_read(t, false, 3)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TrackEvent::Lost), static_cast<int>(track_read(t, false, 3)));
  TEST_ASSERT_FALSE(t.present);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TrackEvent::None), static_cast<int>(track_read(t, false, 3)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TrackEvent::Connected), static_cast<int>(track_read(t, true, 3)));
  TEST_ASSERT_EQUAL_UINT8(0, t.fails);
}

// Failures below the limit are cleared by a reading; a sensor never read is never reported lost.
void test_track_failures_reset_and_never_present()
{
  Track t;
  track_read(t, true, 3);
  track_read(t, false, 3);
  track_read(t, false, 3);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TrackEvent::None), static_cast<int>(track_read(t, true, 3)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TrackEvent::None), static_cast<int>(track_read(t, false, 3)));
  Track never;
  for (int i = 0; i < 300; ++i)
  {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(TrackEvent::None), static_cast<int>(track_read(never, false, 3)));
  }
  TEST_ASSERT_EQUAL_UINT8(255, never.fails);
}

// A limit of 0 counts as 1: the first failure loses the sensor.
void test_track_limit_zero()
{
  Track t;
  track_read(t, true, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TrackEvent::Lost), static_cast<int>(track_read(t, false, 0)));
}

// ------------------------------------------------------------------ cycle

// Start: scan, convert after the pass, wait the conversion time exactly, read each sensor, idle for the
// period, convert again.
void test_cycle_normal_sequence()
{
  Cycle c;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Off), static_cast<int>(c.next(0, false, 2, 750, 5000).phase));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Scan), static_cast<int>(c.next(0, true, 0, 750, 5000).phase));
  c.scan_step_done(false, 10);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Scan), static_cast<int>(c.next(10, true, 1, 750, 5000).phase));
  c.scan_step_done(true, 100);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Convert), static_cast<int>(c.next(100, true, 2, 750, 5000).phase));
  c.converted(true, 110);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Wait), static_cast<int>(c.next(859, true, 2, 750, 5000).phase));
  Step s = c.next(860, true, 2, 750, 5000);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Read), static_cast<int>(s.phase));
  TEST_ASSERT_EQUAL_UINT8(0, s.index);
  c.read_done();
  s = c.next(870, true, 2, 750, 5000);
  TEST_ASSERT_EQUAL_UINT8(1, s.index);
  c.read_done();
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Idle), static_cast<int>(c.next(880, true, 2, 750, 5000).phase));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Idle), static_cast<int>(c.next(5099, true, 2, 750, 5000).phase));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Convert), static_cast<int>(c.next(5100, true, 2, 750, 5000).phase));
}

// A scan request waits for the read cycle in progress and runs before the next conversion.
void test_cycle_scan_request_between_cycles()
{
  Cycle c;
  c.next(0, true, 1, 750, 5000);
  c.scan_step_done(true, 0);
  c.next(0, true, 1, 750, 5000);
  c.converted(true, 0);
  c.next(750, true, 1, 750, 5000);
  c.request_scan();
  TEST_ASSERT_TRUE(c.scan_pending());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Read), static_cast<int>(c.next(760, true, 1, 750, 5000).phase));
  c.read_done();
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Scan), static_cast<int>(c.next(770, true, 1, 750, 5000).phase));
  c.scan_step_done(true, 780);
  TEST_ASSERT_FALSE(c.scan_pending());
}

// A conversion the bus did not take still reads the sensors (they count failures).
void test_cycle_convert_failed_reads()
{
  Cycle c;
  c.next(0, true, 1, 750, 5000);
  c.scan_step_done(true, 0);
  c.next(0, true, 1, 750, 5000);
  c.converted(false, 5);
  const Step s = c.next(6, true, 1, 750, 5000);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Read), static_cast<int>(s.phase));
}

// Without sensors the cycle idles (a scan request still runs); stopping and starting scans again.
void test_cycle_no_sensors_and_restart()
{
  Cycle c;
  c.next(0, true, 0, 750, 5000);
  c.scan_step_done(true, 0);
  c.next(0, true, 0, 750, 5000);
  c.converted(true, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Idle), static_cast<int>(c.next(800, true, 0, 750, 5000).phase));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Idle), static_cast<int>(c.next(60000, true, 0, 750, 5000).phase));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Off), static_cast<int>(c.next(60001, false, 0, 750, 5000).phase));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Scan), static_cast<int>(c.next(60002, true, 0, 750, 5000).phase));
}

namespace
{

// Runs a cycle `c` (one sensor, 750 ms conversion) through a finished scan pass at `t` (empty = no presence) and
// the conversion right after it (`answered` = the bus took it).
void scan_then_convert(Cycle &c, uint32_t t, bool empty, bool answered)
{
  c.next(t, true, 1, 750, 5000);
  c.scan_step_done(true, t, empty);
  c.next(t, true, 1, 750, 5000);
  c.converted(answered, t);
}

// Finishes the read cycle of `c` that started with a conversion at `t` (one sensor).
void finish_reads(Cycle &c, uint32_t t)
{
  c.next(t + 750, true, 1, 750, 5000);
  c.read_done();
}

} // namespace

// Z-885: a pass without presence followed by a conversion the bus answers asks for a scan after the read cycle.
void test_cycle_rescan_after_empty_scan()
{
  Cycle c;
  scan_then_convert(c, 0, true, true);
  TEST_ASSERT_TRUE(c.scan_pending());
  finish_reads(c, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Scan), static_cast<int>(c.next(760, true, 1, 750, 5000).phase));
}

// A pass that saw devices asks for nothing after its conversion.
void test_cycle_no_rescan_after_found()
{
  Cycle c;
  scan_then_convert(c, 0, false, true);
  TEST_ASSERT_FALSE(c.scan_pending());
}

// The rescan is asked once: its own empty pass followed by an answered conversion asks for no further scan.
void test_cycle_rescan_once()
{
  Cycle c;
  scan_then_convert(c, 0, true, true);
  finish_reads(c, 0);
  scan_then_convert(c, 760, true, true);
  TEST_ASSERT_FALSE(c.scan_pending());
}

// A conversion the bus does not answer keeps the rescan waiting; the first answered one asks for it.
void test_cycle_rescan_waits_for_presence()
{
  Cycle c;
  scan_then_convert(c, 0, true, false);
  TEST_ASSERT_FALSE(c.scan_pending());
  c.next(1, true, 1, 750, 5000);
  c.read_done();
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Convert), static_cast<int>(c.next(5000, true, 1, 750, 5000).phase));
  c.converted(true, 5000);
  TEST_ASSERT_TRUE(c.scan_pending());
}

// A pass that saw devices makes the rescan available again for a later empty pass.
void test_cycle_rescan_again_after_found()
{
  Cycle c;
  scan_then_convert(c, 0, true, true);
  finish_reads(c, 0);
  scan_then_convert(c, 760, false, true);
  finish_reads(c, 760);
  c.request_scan();
  scan_then_convert(c, 1520, true, true);
  TEST_ASSERT_TRUE(c.scan_pending());
}

// Stopping the bus resets the rescan: after a used rescan and a restart an empty pass asks again.
void test_cycle_rescan_reset_by_stop()
{
  Cycle c;
  scan_then_convert(c, 0, true, true);
  finish_reads(c, 0);
  scan_then_convert(c, 760, true, true);
  TEST_ASSERT_FALSE(c.scan_pending());
  c.next(800, false, 1, 750, 5000);
  scan_then_convert(c, 900, true, true);
  TEST_ASSERT_TRUE(c.scan_pending());
}

// ------------------------------------------------------------------ automatic scan (A-131)

namespace
{

constexpr uint32_t kAuto = 60000;   // automatic scan period of the tests (cfg::kOneWireAutoScanMs)
constexpr uint32_t kPeriod = 60000; // read cycle period of the tests (cfg::kOneWirePeriodMs)

// Phase of `c` at `t` with `n` sensors (750 ms conversion, kPeriod).
Phase phase_at(Cycle &c, uint32_t t, uint8_t n = 1)
{
  return c.next(t, true, n, 750, kPeriod).phase;
}

// A cycle with the automatic scan on, through its start pass at 0 (one sensor found) and the read cycle after it:
// Idle at 760 with the cycle start at 0.
Cycle started_auto()
{
  Cycle c;
  c.set_auto_scan(kAuto);
  phase_at(c, 0);
  c.scan_step_done(true, 0, false, true);
  phase_at(c, 0);
  c.converted(true, 0);
  phase_at(c, 750);
  c.read_done();
  phase_at(c, 760);
  return c;
}

} // namespace

// Off: no automatic scan without set_auto_scan(); Idle stays Idle past the period of an automatic scan.
void test_cycle_auto_scan_off_by_default()
{
  Cycle c;
  phase_at(c, 0, 0);
  c.scan_step_done(true, 0);
  phase_at(c, 0, 0);
  c.converted(true, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Idle), static_cast<int>(phase_at(c, 120000, 0)));
}

// Idle -> Scan exactly `every_ms` after the start of the previous pass (one ms before: still Idle); the pass is an
// automatic one.
void test_cycle_auto_scan_due_in_idle()
{
  Cycle c;
  c.set_auto_scan(kAuto);
  phase_at(c, 0, 0);
  TEST_ASSERT_FALSE(c.auto_pass());
  c.scan_step_done(true, 5);
  phase_at(c, 5, 0);
  c.converted(true, 5);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Idle), static_cast<int>(phase_at(c, kAuto - 1, 0)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Scan), static_cast<int>(phase_at(c, kAuto, 0)));
  TEST_ASSERT_TRUE(c.auto_pass());
}

// Scan -> Idle: an automatic pass without a new ROM keeps the cycle start, so the next conversion comes at the old
// period (cycle start 0 + kPeriod), not one period after the pass.
void test_cycle_auto_scan_no_new_rom_keeps_rhythm()
{
  Cycle c = started_auto();
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Scan), static_cast<int>(phase_at(c, kAuto)));
  c.scan_step_done(false, kAuto);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Scan), static_cast<int>(phase_at(c, kAuto + 10)));
  c.scan_step_done(true, kAuto + 20, false, false);
  // The period is over at kPeriod already: the conversion follows the pass in the same Idle step.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Convert), static_cast<int>(phase_at(c, kAuto + 20)));
  c.converted(true, kAuto + 20);
  phase_at(c, kAuto + 770);
  c.read_done();
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Idle), static_cast<int>(phase_at(c, kAuto + 780)));
}

// Scan -> Idle with the period not yet over: the automatic pass leaves the cycle start alone (no conversion until
// cycle start + kPeriod).
void test_cycle_auto_scan_no_new_rom_goes_idle()
{
  Cycle c;
  c.set_auto_scan(kAuto);
  phase_at(c, 0);
  c.scan_step_done(true, 0, false, true);
  phase_at(c, 0);
  c.converted(true, 0);
  phase_at(c, 750);
  c.read_done();
  // A requested pass at 1000 starts a cycle at 1000 (period over at 61 000); the automatic pass every 50 s is due
  // at 51 000.
  c.request_scan();
  phase_at(c, 1000);
  c.scan_step_done(true, 1000);
  phase_at(c, 1000);
  c.converted(true, 1000);
  phase_at(c, 1750);
  c.read_done();
  c.set_auto_scan(50000);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Idle), static_cast<int>(phase_at(c, 50999)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Scan), static_cast<int>(phase_at(c, 51000)));
  c.scan_step_done(true, 51010, false, false);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Idle), static_cast<int>(phase_at(c, 51010)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Idle), static_cast<int>(phase_at(c, 60999)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Convert), static_cast<int>(phase_at(c, 61000)));
}

// Scan -> Convert: an automatic pass that found a new ROM starts a read cycle at once (cycle start = pass end).
void test_cycle_auto_scan_new_rom_converts()
{
  Cycle c = started_auto();
  phase_at(c, kAuto);
  c.scan_step_done(true, kAuto + 30, false, true);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Convert), static_cast<int>(phase_at(c, kAuto + 30, 2)));
  c.converted(true, kAuto + 30);
  phase_at(c, kAuto + 780, 2);
  c.read_done();
  phase_at(c, kAuto + 790, 2);
  c.read_done();
  // The new cycle started at kAuto + 30: with the old cycle start (0) the period would be over already.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Idle), static_cast<int>(phase_at(c, kAuto + 800, 2)));
}

// An automatic scan is never taken between a conversion and the last read: due during Wait or Read, it starts in
// the Idle that follows.
void test_cycle_auto_scan_waits_for_read_cycle()
{
  Cycle c;
  c.set_auto_scan(kAuto);
  phase_at(c, 0);
  c.scan_step_done(true, 0, false, true);
  phase_at(c, 0);
  c.converted(true, 0);
  // A conversion at kPeriod - 100 (after a requested pass) runs over the automatic due time kAuto.
  c.request_scan();
  phase_at(c, 750);
  c.read_done();
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Scan), static_cast<int>(phase_at(c, kAuto - 100)));
  c.scan_step_done(true, kAuto - 100, false, false);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Convert), static_cast<int>(phase_at(c, kAuto - 100)));
  c.converted(true, kAuto - 100);
  c.set_auto_scan(50);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Wait), static_cast<int>(phase_at(c, kAuto)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Read), static_cast<int>(phase_at(c, kAuto + 650)));
  c.read_done();
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Scan), static_cast<int>(phase_at(c, kAuto + 660)));
  TEST_ASSERT_TRUE(c.auto_pass());
}

// A requested scan wins over a due automatic one in Idle (requested pass: a cycle follows), and restarts the
// automatic period.
void test_cycle_auto_scan_request_first()
{
  Cycle c = started_auto();
  c.request_scan();
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Scan), static_cast<int>(phase_at(c, kAuto)));
  TEST_ASSERT_FALSE(c.auto_pass());
  c.scan_step_done(true, kAuto, false, false);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Convert), static_cast<int>(phase_at(c, kAuto)));
  c.converted(true, kAuto);
  phase_at(c, kAuto + 750);
  c.read_done();
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Idle), static_cast<int>(phase_at(c, 2 * kAuto - 1)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Scan), static_cast<int>(phase_at(c, 2 * kAuto)));
  TEST_ASSERT_TRUE(c.auto_pass());
}

// stop() ends the automatic pass state: the start pass after a restart is not automatic and converts.
void test_cycle_auto_scan_reset_by_stop()
{
  Cycle c = started_auto();
  phase_at(c, kAuto);
  TEST_ASSERT_TRUE(c.auto_pass());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Off),
                        static_cast<int>(c.next(kAuto + 1, false, 1, 750, kPeriod).phase));
  TEST_ASSERT_FALSE(c.auto_pass());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Scan), static_cast<int>(phase_at(c, kAuto + 2)));
  c.scan_step_done(true, kAuto + 3, false, false);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Phase::Convert), static_cast<int>(phase_at(c, kAuto + 3)));
}

namespace
{

// Per-sensor state of the keep_entries() tests (the fields the template reads, and a tag to follow an entry).
struct FakeEntry
{
  bool bound = false;
  bool found = false;
  int tag = 0;
};

} // namespace

// A bound ROM absent from a pass stays in the table, bound, with its state; unbound entries the pass did not find
// go; with keep_found an unbound entry the pass found stays; the kept entries keep their order.
void test_scan_keeps_absent_bound()
{
  Rom roms[4] = {make_rom(0x28, 1, 0, 0, 0, 0, 0), make_rom(0x28, 2, 0, 0, 0, 0, 0), make_rom(0x28, 3, 0, 0, 0, 0, 0),
                 make_rom(0x28, 4, 0, 0, 0, 0, 0)};
  FakeEntry s[4];
  s[0] = FakeEntry{false, false, 10}; // unbound, not found: dropped
  s[1] = FakeEntry{true, false, 11};  // bound, missed by the pass: kept
  s[2] = FakeEntry{false, true, 12};  // unbound, found: kept only with keep_found
  s[3] = FakeEntry{true, true, 13};   // bound and found: kept
  Rom r2[4];
  FakeEntry s2[4];
  for (int i = 0; i < 4; ++i)
  {
    r2[i] = roms[i];
    s2[i] = s[i];
  }
  TEST_ASSERT_EQUAL_UINT8(3, keep_entries(roms, s, 4, true));
  TEST_ASSERT_EQUAL_INT(11, s[0].tag);
  TEST_ASSERT_TRUE(s[0].bound);
  TEST_ASSERT_TRUE(rom_equal(roms[0], make_rom(0x28, 2, 0, 0, 0, 0, 0)));
  TEST_ASSERT_EQUAL_INT(12, s[1].tag);
  TEST_ASSERT_EQUAL_INT(13, s[2].tag);
  TEST_ASSERT_EQUAL_UINT8(2, keep_entries(r2, s2, 4, false));
  TEST_ASSERT_EQUAL_INT(11, s2[0].tag);
  TEST_ASSERT_EQUAL_INT(13, s2[1].tag);
  TEST_ASSERT_TRUE(rom_equal(r2[1], make_rom(0x28, 4, 0, 0, 0, 0, 0)));
}

// Empty table: nothing kept, nothing touched.
void test_scan_keeps_empty_table()
{
  Rom roms[1];
  FakeEntry s[1];
  TEST_ASSERT_EQUAL_UINT8(0, keep_entries(roms, s, 0, true));
}

// ------------------------------------------------------------------ table, bindings, level

// kSensorCap (25, A-30) entries fit, the next one is refused; a known code returns its index.
void test_table_add_limit()
{
  TEST_ASSERT_EQUAL_UINT(25, kSensorCap);
  Rom roms[kSensorCap];
  uint8_t count = 0;
  uint8_t index = 0;
  for (int i = 0; i < static_cast<int>(kSensorCap); ++i)
  {
    const Rom rom = make_rom(0x28, static_cast<uint8_t>(i), 0, 0, 0, 0, 0);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(AddResult::Added), static_cast<int>(table_add(roms, count, rom, index)));
    TEST_ASSERT_EQUAL_UINT8(i, index);
  }
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AddResult::Known),
                        static_cast<int>(table_add(roms, count, make_rom(0x28, 5, 0, 0, 0, 0, 0), index)));
  TEST_ASSERT_EQUAL_UINT8(5, index);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AddResult::Full),
                        static_cast<int>(table_add(roms, count, make_rom(0x28, 99, 0, 0, 0, 0, 0), index)));
  TEST_ASSERT_EQUAL_UINT8(kSensorCap, count);
}

// Bindings: another plugin none; a bad ROM text BadTarget; a port that is not a sensor KindMismatch;
// plugin off ChannelDisabled; else none.
void test_binding_issue()
{
  char target[40];
  char text[kRomTextLen + 1];
  const Rom r = make_rom(0x28, 1, 2, 3, 4, 5, 6);
  rom_to_text(r, text);
  std::snprintf(target, sizeof target, "onewire/%s", text);
  using plugins::BindingIssue;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BindingIssue::None), static_cast<int>(binding_issue("mqtt/x", false, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BindingIssue::None), static_cast<int>(binding_issue(target, true, true)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BindingIssue::KindMismatch),
                        static_cast<int>(binding_issue(target, false, true)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BindingIssue::ChannelDisabled),
                        static_cast<int>(binding_issue(target, true, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BindingIssue::BadTarget),
                        static_cast<int>(binding_issue("onewire/0102", true, true)));
  target[std::strlen(target) - 1] = target[std::strlen(target) - 1] == '0' ? '1' : '0';
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BindingIssue::BadTarget), static_cast<int>(binding_issue(target, true, true)));
  Rom back;
  std::snprintf(target, sizeof target, "onewire/%s", text);
  TEST_ASSERT_TRUE(target_rom(target, back));
  TEST_ASSERT_TRUE(rom_equal(r, back));
  TEST_ASSERT_FALSE(target_rom("esp32/gpio6", back));
}

// No configuration file and no sensor ever in a table: an empty bus is no error; any sensor or a configuration
// makes it one again; other bus faults stay errors.
void test_awaiting_sensors_empty_bus_not_error()
{
  TEST_ASSERT_TRUE(awaiting_sensors(true, 0));
  TEST_ASSERT_FALSE(awaiting_sensors(true, 1));
  TEST_ASSERT_FALSE(awaiting_sensors(false, 0));
  HealthInput in;
  in.bus = BusState::NoDevices;
  in.awaiting_sensors = true;
  TEST_ASSERT_EQUAL_STRING("ok", level_name(health_level(in)));
  in.bus = BusState::BusError;
  TEST_ASSERT_EQUAL_STRING("err", level_name(health_level(in)));
}

// A bus that had sensors (or a configuration listing them) and now finds none stays an error.
void test_empty_bus_with_sensors_is_error()
{
  HealthInput in;
  in.bus = BusState::NoDevices;
  in.awaiting_sensors = awaiting_sensors(true, 2);
  TEST_ASSERT_EQUAL_STRING("err", level_name(health_level(in)));
  in.awaiting_sensors = awaiting_sensors(false, 0);
  TEST_ASSERT_EQUAL_STRING("err", level_name(health_level(in)));
}

// Level: off, bus errors, warnings, ok; names of docs/api.md.
void test_health_level()
{
  HealthInput in;
  TEST_ASSERT_EQUAL_STRING("off", level_name(health_level(in)));
  in.bus = BusState::NoDevices;
  TEST_ASSERT_EQUAL_STRING("err", level_name(health_level(in)));
  in.bus = BusState::Ok;
  TEST_ASSERT_EQUAL_STRING("ok", level_name(health_level(in)));
  in.lost = 1;
  TEST_ASSERT_EQUAL_STRING("warn", level_name(health_level(in)));
  in.lost = 0;
  in.crc_errors = 1;
  TEST_ASSERT_EQUAL_STRING("warn", level_name(health_level(in)));
  in.crc_errors = 0;
  in.too_many = true;
  TEST_ASSERT_EQUAL_STRING("warn", level_name(health_level(in)));
  in.too_many = false;
  in.binding_issues = 2;
  TEST_ASSERT_EQUAL_STRING("warn", level_name(health_level(in)));
  TEST_ASSERT_EQUAL_STRING("no_pin", bus_state_name(BusState::NoPin));
  TEST_ASSERT_EQUAL_STRING("pin_conflict", bus_state_name(BusState::PinConflict));
  TEST_ASSERT_EQUAL_STRING("driver_error", bus_state_name(BusState::DriverError));
  TEST_ASSERT_EQUAL_STRING("no_devices", bus_state_name(BusState::NoDevices));
  TEST_ASSERT_EQUAL_STRING("bus_error", bus_state_name(BusState::BusError));
  TEST_ASSERT_EQUAL_STRING("ok", bus_state_name(BusState::Ok));
  TEST_ASSERT_EQUAL_STRING("off", bus_state_name(BusState::Off));
}

// ------------------------------------------------------------------ file

// A valid file: on, GPIO6; off without a pin is valid too.
void test_config_parse_valid()
{
  Config c;
  ConfigResult r = parse_text(
      R"({"type":"onewire","name":"1-Wire","schema":1,"board":"test-board","enabled":true,"gpio":6})", c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(1, c.bus_count);
  TEST_ASSERT_TRUE(c.buses[0].enabled);
  TEST_ASSERT_EQUAL_UINT8(6, c.buses[0].gpio);
  TEST_ASSERT_EQUAL_UINT8(6, active_pin(c.buses[0]));
  r = parse_text(R"({"type":"onewire","name":"x","schema":1,"board":"test-board","enabled":false})", c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(0, c.bus_count);
}

// Errors: not an object, other board, wrong type, enabled missing, on without a pin, a pin out of range,
// a pin without the capability, a pin with a role.
void test_config_parse_errors()
{
  Config c;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::NotObject), static_cast<int>(parse_text("[1]", c).error));
  ConfigResult r = parse_text(R"({"type":"onewire","name":"x","schema":1,"board":"other","enabled":false})", c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::File), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(plugins::InstanceFileError::WrongBoard), static_cast<int>(r.file));
  r = parse_text(R"({"type":"onewire","name":"x","schema":3,"board":"test-board","enabled":false})", c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(plugins::InstanceFileError::UnknownSchema), static_cast<int>(r.file));
  r = parse_text(R"({"type":"mqtt","name":"x","schema":1,"board":"test-board","enabled":false})", c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::WrongType), static_cast<int>(r.error));
  r = parse_text(R"({"type":"onewire","name":"x","schema":1,"board":"test-board"})", c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::EnabledInvalid), static_cast<int>(r.error));
  r = parse_text(R"({"type":"onewire","name":"x","schema":1,"board":"test-board","enabled":true})", c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::GpioInvalid), static_cast<int>(r.error));
  r = parse_text(R"({"type":"onewire","name":"x","schema":1,"board":"test-board","enabled":true,"gpio":255})", c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::GpioInvalid), static_cast<int>(r.error));
  r = parse_text(R"({"type":"onewire","name":"x","schema":1,"board":"test-board","enabled":true,"gpio":"6"})", c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::GpioInvalid), static_cast<int>(r.error));
  r = parse_text(R"({"type":"onewire","name":"x","schema":1,"board":"test-board","enabled":true,"gpio":4})", c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::PinNotAllowed), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(board_model::PinAllocError::CapsMismatch), static_cast<int>(r.pin));
  r = parse_text(R"({"type":"onewire","name":"x","schema":1,"board":"test-board","enabled":false,"gpio":0})", c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(board_model::PinAllocError::HasRole), static_cast<int>(r.pin));
  TEST_ASSERT_EQUAL_STRING("wybierz pin magistrali 1-Wire", config_error_text(ConfigError::GpioInvalid));
  TEST_ASSERT_EQUAL_STRING("ten pin nie może być magistralą 1-Wire", config_error_text(ConfigError::PinNotAllowed));
}

// Save -> a new state from scratch -> load: the same configuration (with and without a pin).
void test_config_write_read_back()
{
  JsonDocument scratch;
  char text[256];
  Config a;
  config_defaults(a);
  TEST_ASSERT_EQUAL_STRING("1-Wire", a.name);
  a.bus_count = 1;
  std::snprintf(a.buses[0].id, sizeof a.buses[0].id, "ow1");
  a.buses[0].enabled = true;
  a.buses[0].gpio = 6;
  std::size_t n = write_config(a, "test-board", scratch, text, sizeof text);
  TEST_ASSERT_GREATER_THAN(0, n);
  TEST_ASSERT_EQUAL_STRING(
      R"({"type":"onewire","name":"1-Wire","schema":2,"board":"test-board",)"
      R"("buses":[{"id":"ow1","enabled":true,"gpio":6}]})", text);
  Config b;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::Ok), static_cast<int>(parse_text(text, b).error));
  TEST_ASSERT_TRUE(config_equal(a, b));
  config_defaults(a);
  n = write_config(a, "test-board", scratch, text, sizeof text);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::Ok), static_cast<int>(parse_text(text, b).error));
  TEST_ASSERT_TRUE(config_equal(a, b));
  TEST_ASSERT_EQUAL_UINT(0, write_config(a, "test-board", scratch, text, 10));
  b.bus_count = 1;
  b.buses[0].gpio = 6;
  TEST_ASSERT_FALSE(config_equal(a, b));
}

// Every bus with the longest id and the longest name: the text is above the old 256-byte buffer of the PUT handler
// (it gets the plugin file size, 4096 B) and reads back unchanged on a board that allows every bus.
void test_config_write_all_buses_long_ids()
{
  static_assert(kBusMax == 4, "the test board below lists one 1-Wire pin per bus");
  const board_model::BoardPin pins[] = {
      {10, board_model::Role::None, board_model::kCapOneWire, false, "", ""},
      {11, board_model::Role::None, board_model::kCapOneWire, false, "", ""},
      {12, board_model::Role::None, board_model::kCapOneWire, false, "", ""},
      {13, board_model::Role::None, board_model::kCapOneWire, false, "", ""},
  };
  const BoardView board{"test-board", pins, 4, nullptr, 0, nullptr, kBusMax};
  JsonDocument scratch;
  char text[4096];
  Config a;
  config_defaults(a);
  std::memset(a.name, 'n', plugins::kInstanceNameMax);
  a.name[plugins::kInstanceNameMax] = '\0';
  a.bus_count = kBusMax;
  for (uint8_t i = 0; i < kBusMax; ++i)
  {
    std::snprintf(a.buses[i].id, sizeof a.buses[i].id, "busnumber0%u", static_cast<unsigned>(i));
    TEST_ASSERT_EQUAL_UINT(kBusIdMax, std::strlen(a.buses[i].id));
    a.buses[i].enabled = false;
    a.buses[i].gpio = static_cast<uint8_t>(10 + i);
  }
  const std::size_t n = write_config(a, "test-board", scratch, text, sizeof text);
  TEST_ASSERT_GREATER_THAN(256, n);
  Config b;
  JsonDocument doc;
  TEST_ASSERT_EQUAL_INT(0, static_cast<int>(deserializeJson(doc, text).code()));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::Ok),
                        static_cast<int>(parse_config(doc.as<JsonVariantConst>(), board, b).error));
  TEST_ASSERT_TRUE(config_equal(a, b));
}

// Schema 1 is read as bus "ow1"; schema 2 keeps the bus id; written back it becomes schema 2.
void test_config_schema1_to_2()
{
  Config c;
  ConfigResult r = parse_text(
      R"({"type":"onewire","name":"1-Wire","schema":1,"board":"test-board","enabled":true,"gpio":6})", c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(1, c.bus_count);
  TEST_ASSERT_EQUAL_STRING("ow1", c.buses[0].id);
  JsonDocument scratch;
  char text[256];
  TEST_ASSERT_GREATER_THAN(0, write_config(c, "test-board", scratch, text, sizeof text));
  TEST_ASSERT_EQUAL_STRING(R"({"type":"onewire","name":"1-Wire","schema":2,"board":"test-board",)"
                           R"("buses":[{"id":"ow1","enabled":true,"gpio":6}]})",
                           text);
  r = parse_text(R"({"type":"onewire","name":"x","schema":2,"board":"test-board",)"
                 R"("buses":[{"id":"ow3","enabled":true,"gpio":6}]})",
                 c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("ow3", c.buses[0].id);
  TEST_ASSERT_EQUAL_UINT8(6, active_pin(c.buses[0]));
}

// Schema 2: an empty list is off without a pin (and is written as an empty list); two buses or a bus without an
// id are refused.
void test_config_schema2_bus_list()
{
  Config c;
  ConfigResult r = parse_text(R"({"type":"onewire","name":"x","schema":2,"board":"test-board","buses":[]})", c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(0, c.bus_count);
  JsonDocument scratch;
  char text[256];
  TEST_ASSERT_GREATER_THAN(0, write_config(c, "test-board", scratch, text, sizeof text));
  TEST_ASSERT_EQUAL_STRING(R"({"type":"onewire","name":"x","schema":2,"board":"test-board","buses":[]})", text);
  r = parse_text(R"({"type":"onewire","name":"x","schema":2,"board":"test-board","buses":[)"
                 R"({"id":"ow1","enabled":false,"gpio":6},{"id":"ow2","enabled":false,"gpio":6}]})",
                 c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::TooManyBuses), static_cast<int>(r.error));
  r = parse_text(R"({"type":"onewire","name":"x","schema":2,"board":"test-board","buses":[{"enabled":true}]})", c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::BusId), static_cast<int>(r.error));
  r = parse_text(R"({"type":"onewire","name":"x","schema":2,"board":"test-board","buses":[{"id":"ow1","gpio":6}]})",
                 c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::EnabledInvalid), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("za dużo magistral 1-Wire na tej płytce albo błędna lista magistral",
                           config_error_text(ConfigError::TooManyBuses));
}

// The factory configuration takes the first 1-Wire default bus of the spec; without one it is the defaults.
void test_config_from_spec()
{
  static constexpr board_model::DefaultBus kBuses[] = {
      {board_model::BusKind::Uart, "rs485", false, 17, 18, 16, 1},
      {board_model::BusKind::OneWire, "ow2", true, 6, 0xFF, 0xFF, 0},
  };
  board_model::BoardSpec spec{};
  spec.default_buses = kBuses;
  spec.default_bus_count = 2;
  Config c;
  config_from_spec(spec, c);
  TEST_ASSERT_EQUAL_UINT8(1, c.bus_count);
  TEST_ASSERT_EQUAL_STRING("ow2", c.buses[0].id);
  TEST_ASSERT_TRUE(c.buses[0].enabled);
  TEST_ASSERT_EQUAL_UINT8(6, c.buses[0].gpio);
  spec.default_bus_count = 1;
  config_from_spec(spec, c);
  TEST_ASSERT_EQUAL_UINT8(0, c.bus_count);
}

// The bus as the 1-Wire list and back: off without a pin is an empty list; the name stays.
void test_config_buses_round_trip()
{
  Config c;
  config_defaults(c);
  board_model::BusesConfig b;
  config_to_buses(c, b);
  TEST_ASSERT_EQUAL_UINT8(0, b.onewire_count);
  c.bus_count = 1;
  c.buses[0].gpio = 6;
  std::snprintf(c.buses[0].id, sizeof c.buses[0].id, "ow3");
  config_to_buses(c, b);
  TEST_ASSERT_EQUAL_UINT8(1, b.onewire_count);
  TEST_ASSERT_EQUAL_STRING("ow3", b.onewire[0].id);
  TEST_ASSERT_FALSE(b.onewire[0].enabled);
  b.onewire[0].enabled = true;
  Config d;
  config_defaults(d);
  std::snprintf(d.name, sizeof d.name, "Piwnica");
  config_from_buses(b, d);
  TEST_ASSERT_EQUAL_UINT8(1, d.bus_count);
  TEST_ASSERT_TRUE(d.buses[0].enabled);
  TEST_ASSERT_EQUAL_UINT8(6, d.buses[0].gpio);
  TEST_ASSERT_EQUAL_STRING("ow3", d.buses[0].id);
  TEST_ASSERT_EQUAL_STRING("Piwnica", d.name);
  b.onewire_count = 0;
  config_from_buses(b, d);
  TEST_ASSERT_EQUAL_UINT8(0, d.bus_count);
}

// ------------------------------------------------------------------ several buses

// Two buses on a board with bus_max 2: GPIO6 and GPIO7 both have the 1-Wire capability.
const board_model::BoardPin kPins2[] = {
    {6, board_model::Role::None, board_model::kCapOneWire, false, "", ""},
    {7, board_model::Role::None, board_model::kCapOneWire, false, "", ""},
};
constexpr BoardView kBoard2{"test-board", kPins2, 2, nullptr, 0, nullptr, 2};

// Parses a JSON text with the two-bus test board.
ConfigResult parse_text2(const char *text, Config &out)
{
  JsonDocument doc;
  deserializeJson(doc, text);
  return parse_config(doc.as<JsonVariantConst>(), kBoard2, out);
}

// Schema 2 with two buses: both read, written back the same; three buses on bus_max 2 are refused, a repeated id
// or pin names the second entry.
void test_config_two_buses()
{
  const char *text = R"({"type":"onewire","name":"1-Wire","schema":2,"board":"test-board","buses":[)"
                     R"({"id":"ow1","enabled":true,"gpio":6},{"id":"ow2","enabled":false,"gpio":7}]})";
  Config c;
  ConfigResult r = parse_text2(text, c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(2, c.bus_count);
  TEST_ASSERT_EQUAL_STRING("ow2", c.buses[1].id);
  TEST_ASSERT_EQUAL_UINT8(7, c.buses[1].gpio);
  TEST_ASSERT_EQUAL_UINT8(6, active_pin(c.buses[0]));
  TEST_ASSERT_EQUAL_UINT8(kNoPin, active_pin(c.buses[1]));
  TEST_ASSERT_EQUAL_INT(1, find_bus(c, "ow2"));
  TEST_ASSERT_EQUAL_INT(-1, find_bus(c, "ow3"));
  JsonDocument scratch;
  char out[256];
  TEST_ASSERT_GREATER_THAN(0, write_config(c, "test-board", scratch, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING(text, out);
  r = parse_text2(R"({"type":"onewire","name":"x","schema":2,"board":"test-board","buses":[)"
                  R"({"id":"ow1","enabled":false},{"id":"ow2","enabled":false},{"id":"ow3","enabled":false}]})",
                  c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::TooManyBuses), static_cast<int>(r.error));
  r = parse_text2(R"({"type":"onewire","name":"x","schema":2,"board":"test-board","buses":[)"
                  R"({"id":"ow1","enabled":true,"gpio":6},{"id":"ow1","enabled":true,"gpio":7}]})",
                  c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::BusId), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(1, r.bus);
  r = parse_text2(R"({"type":"onewire","name":"x","schema":2,"board":"test-board","buses":[)"
                  R"({"id":"ow1","enabled":true,"gpio":6},{"id":"ow2","enabled":false,"gpio":6}]})",
                  c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::PinRepeated), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(1, r.bus);
  TEST_ASSERT_EQUAL_STRING("ten pin ma już inna magistrala 1-Wire", config_error_text(ConfigError::PinRepeated));
}

// The flat edit replaces the first bus (keeping its saved id) and keeps the second; a body without a bus removes the
// first; a pin of the second bus is a repeated pin.
void test_merge_first_bus()
{
  Config saved;
  config_defaults(saved);
  saved.bus_count = 2;
  saved.buses[0] = BusConfig{"ow3", true, 6};
  saved.buses[1] = BusConfig{"ow2", true, 7};
  Config next;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::Ok),
                        static_cast<int>(parse_text2(R"({"type":"onewire","name":"n","schema":1,"board":"test-board",)"
                                                     R"("enabled":false,"gpio":6})",
                                                     next)
                                             .error));
  merge_first_bus(saved, next);
  TEST_ASSERT_EQUAL_UINT8(2, next.bus_count);
  TEST_ASSERT_EQUAL_STRING("ow3", next.buses[0].id);
  TEST_ASSERT_FALSE(next.buses[0].enabled);
  TEST_ASSERT_EQUAL_STRING("ow2", next.buses[1].id);
  TEST_ASSERT_EQUAL_STRING("n", next.name);
  TEST_ASSERT_EQUAL_INT(-1, repeated_pin(next));
  next.buses[0].gpio = 7;
  TEST_ASSERT_EQUAL_INT(1, repeated_pin(next));
  next.bus_count = 0;
  merge_first_bus(saved, next);
  TEST_ASSERT_EQUAL_UINT8(1, next.bus_count);
  TEST_ASSERT_EQUAL_STRING("ow2", next.buses[0].id);
}

// A schema 1 file is exactly one bus "ow1", also on a board that allows two.
void test_config_schema1_one_bus()
{
  Config c;
  ConfigResult r = parse_text2(
      R"({"type":"onewire","name":"1-Wire","schema":1,"board":"test-board","enabled":true,"gpio":7})", c);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(1, c.bus_count);
  TEST_ASSERT_EQUAL_STRING("ow1", c.buses[0].id);
  TEST_ASSERT_EQUAL_UINT8(7, c.buses[0].gpio);
}

// Round robin over the active buses; none active is kNoBus; kNoBus as the last starts at entry 0.
void test_next_bus_round_robin()
{
  bool active[4] = {true, false, true, true};
  TEST_ASSERT_EQUAL_UINT8(0, next_bus(kNoBus, active, 4));
  TEST_ASSERT_EQUAL_UINT8(2, next_bus(0, active, 4));
  TEST_ASSERT_EQUAL_UINT8(3, next_bus(2, active, 4));
  TEST_ASSERT_EQUAL_UINT8(0, next_bus(3, active, 4));
  active[0] = false;
  active[3] = false;
  TEST_ASSERT_EQUAL_UINT8(2, next_bus(2, active, 4));
  active[2] = false;
  TEST_ASSERT_EQUAL_UINT8(kNoBus, next_bus(2, active, 4));
  TEST_ASSERT_EQUAL_UINT8(kNoBus, next_bus(kNoBus, active, 0));
}

// A change of one bus restarts only that bus: the other keeps running (and its sensors stay connected); a bus
// gone from the list is removed.
void test_bus_change_per_bus()
{
  Config next;
  config_defaults(next);
  next.bus_count = 2;
  next.buses[0] = BusConfig{"ow1", true, 6};
  next.buses[1] = BusConfig{"ow2", true, 13};
  const BusConfig ow1{"ow1", true, 6};
  const BusConfig ow2{"ow2", true, 14};
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusChange::Keep), static_cast<int>(bus_change(ow1, next)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusChange::Restart), static_cast<int>(bus_change(ow2, next)));
  next.buses[1].gpio = 14;
  next.buses[1].enabled = false;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusChange::Restart), static_cast<int>(bus_change(ow2, next)));
  next.bus_count = 1;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusChange::Remove), static_cast<int>(bus_change(ow2, next)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusChange::Keep), static_cast<int>(bus_change(ow1, next)));
}

// A ROM claimed by another bus stays there (duplicate_rom); one that bus no longer claims moves; the own table is
// Known.
void test_place_rom_duplicate_and_move()
{
  RomOwner owner;
  owner.bus = 0;
  owner.claimed = true;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(RomPlace::Known), static_cast<int>(place_rom(owner, 0, 5, 5, 160)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(RomPlace::Duplicate), static_cast<int>(place_rom(owner, 1, 0, 5, 160)));
  TEST_ASSERT_EQUAL_STRING("duplicate_rom", rom_place_name(RomPlace::Duplicate));
  owner.claimed = false;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(RomPlace::Move), static_cast<int>(place_rom(owner, 1, 0, 160, 160)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(RomPlace::Full),
                        static_cast<int>(place_rom(owner, 1, kSensorCap, 5, 160)));
  TEST_ASSERT_EQUAL_STRING("", rom_place_name(RomPlace::Move));
}

// The worst enabled state wins; disabled (Off) buses do not count; none enabled is Off.
void test_worst_state()
{
  const BusState a[] = {BusState::Ok, BusState::Off, BusState::NoDevices};
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusState::NoDevices), static_cast<int>(worst_state(a, 3)));
  const BusState b[] = {BusState::BusError, BusState::DriverError, BusState::Ok};
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusState::DriverError), static_cast<int>(worst_state(b, 3)));
  const BusState c[] = {BusState::Off, BusState::Off};
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusState::Off), static_cast<int>(worst_state(c, 2)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusState::Off), static_cast<int>(worst_state(nullptr, 0)));
}

// Rank order of the pin states: pin conflict is worse than no pin, driver error worse than both.
void test_worst_state_pin_states()
{
  const BusState a[] = {BusState::NoPin, BusState::BusError, BusState::Ok};
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusState::NoPin), static_cast<int>(worst_state(a, 3)));
  const BusState b[] = {BusState::NoPin, BusState::PinConflict};
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusState::PinConflict), static_cast<int>(worst_state(b, 2)));
  const BusState c[] = {BusState::PinConflict, BusState::DriverError};
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusState::DriverError), static_cast<int>(worst_state(c, 2)));
}

// A ROM on two buses alone makes the level Warn.
void test_health_duplicate_rom_warns()
{
  HealthInput h;
  h.bus = BusState::Ok;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Level::Ok), static_cast<int>(health_level(h)));
  h.duplicate_roms = 1;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Level::Warn), static_cast<int>(health_level(h)));
}

// A new ROM: added below both limits, Full at the bus table limit (kSensorCap) and at the total limit.
void test_place_rom_limits()
{
  const RomOwner none;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(RomPlace::Add), static_cast<int>(place_rom(none, 1, kSensorCap - 1, 39, 40)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(RomPlace::Full), static_cast<int>(place_rom(none, 1, kSensorCap, 20, 40)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(RomPlace::Full), static_cast<int>(place_rom(none, 1, 0, 40, 40)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(RomPlace::Full), static_cast<int>(place_rom(none, 1, 0, 41, 40)));
  TEST_ASSERT_EQUAL_STRING("full", rom_place_name(RomPlace::Full));
}

// Conflict only with an ESP32 channel on the same pin that is not off.
void test_pin_conflict()
{
  plugins::Esp32Config esp;
  esp.count = 2;
  esp.ch[0].gpio = 6;
  esp.ch[1].gpio = 11;
  esp.ch[1].v[plugins::kEspFieldMode] = static_cast<int32_t>(plugins::Esp32Mode::Din);
  TEST_ASSERT_FALSE(pin_conflict(esp, 6));
  TEST_ASSERT_TRUE(pin_conflict(esp, 11));
  TEST_ASSERT_FALSE(pin_conflict(esp, kNoPin));
  esp.ch[0].v[plugins::kEspFieldMode] = static_cast<int32_t>(plugins::Esp32Mode::Ain);
  TEST_ASSERT_TRUE(pin_conflict(esp, 6));
}

// Bus-pin test of the refusal tests: pins 6 and 11 belong to a 1-Wire bus.
bool bus_pin_6_or_11(uint8_t gpio)
{
  return gpio == 6 || gpio == 11;
}

// No channel on a bus pin in a mode other than off: no conflict.
void test_bus_pin_conflict_none()
{
  plugins::Esp32Config esp;
  esp.count = 2;
  esp.ch[0].gpio = 5;
  esp.ch[0].v[plugins::kEspFieldMode] = static_cast<int32_t>(plugins::Esp32Mode::Din);
  esp.ch[1].gpio = 7;
  esp.ch[1].v[plugins::kEspFieldMode] = static_cast<int32_t>(plugins::Esp32Mode::Dout);
  TEST_ASSERT_EQUAL_INT(-1, last_bus_pin_conflict(esp, bus_pin_6_or_11));
}

// A channel on a bus pin that is off is no conflict.
void test_bus_pin_conflict_off_channel_ignored()
{
  plugins::Esp32Config esp;
  esp.count = 1;
  esp.ch[0].gpio = 6;
  TEST_ASSERT_EQUAL_INT(-1, last_bus_pin_conflict(esp, bus_pin_6_or_11));
}

// Two conflicting channels: the last one is reported (the web answer names it).
void test_bus_pin_conflict_reports_last_of_two()
{
  plugins::Esp32Config esp;
  esp.count = 3;
  esp.ch[0].gpio = 6;
  esp.ch[0].v[plugins::kEspFieldMode] = static_cast<int32_t>(plugins::Esp32Mode::Din);
  esp.ch[1].gpio = 5;
  esp.ch[1].v[plugins::kEspFieldMode] = static_cast<int32_t>(plugins::Esp32Mode::Din);
  esp.ch[2].gpio = 11;
  esp.ch[2].v[plugins::kEspFieldMode] = static_cast<int32_t>(plugins::Esp32Mode::Ain);
  TEST_ASSERT_EQUAL_INT(2, last_bus_pin_conflict(esp, bus_pin_6_or_11));
}

// The first enabled bus on a used ESP32 pin; a disabled bus on it is no conflict.
void test_conflict_bus()
{
  plugins::Esp32Config esp;
  esp.count = 1;
  esp.ch[0].gpio = 11;
  esp.ch[0].v[plugins::kEspFieldMode] = static_cast<int32_t>(plugins::Esp32Mode::Din);
  Config c;
  config_defaults(c);
  c.bus_count = 2;
  c.buses[0] = BusConfig{"ow1", true, 6};
  c.buses[1] = BusConfig{"ow2", false, 11};
  TEST_ASSERT_EQUAL_INT(-1, conflict_bus(esp, c));
  c.buses[1].enabled = true;
  TEST_ASSERT_EQUAL_INT(1, conflict_bus(esp, c));
}

// Runs every test of this file.
// --- Hub table (hub_sensors.h) ---

// The example of the operator's installation: the ROM is the last topic level; the field path is the second
// place; a level of another length, a wrong CRC or another family is not a ROM.
void test_rom_in_channel_topic_and_field()
{
  Rom r;
  TEST_ASSERT_TRUE(rom_in_channel("/kc868/temps/28b4c73bb222074a", "", r));
  char text[kRomTextLen + 1];
  rom_to_text(r, text);
  TEST_ASSERT_EQUAL_STRING("28b4c73bb222074a", text);
  TEST_ASSERT_EQUAL_UINT32(2990262196u, clu_sensor_sn(r));
  TEST_ASSERT_TRUE(rom_in_channel("/kc868/temps/28B4C73BB222074A", nullptr, r)); // either case
  TEST_ASSERT_TRUE(rom_in_channel("dom/czujniki", "temps.28b4c73bb222074a", r));
  TEST_ASSERT_TRUE(rom_in_channel("", "28b4c73bb222074a", r));
  TEST_ASSERT_FALSE(rom_in_channel("/kc868/temps/28b4c73bb222074b", "", r));  // CRC
  TEST_ASSERT_FALSE(rom_in_channel("/kc868/temps/28b4c73bb222074a/x", "", r)); // not the last level
  TEST_ASSERT_FALSE(rom_in_channel("/kc868/temps/28b4c73bb222074", "", r));    // 15 digits
  char other[kRomTextLen + 1];
  rom_to_text(make_rom(0x01, 1, 2, 3, 4, 5, 6), other); // DS2401 serial number: not a thermometer
  char topic[40];
  std::snprintf(topic, sizeof topic, "a/%s", other);
  TEST_ASSERT_FALSE(rom_in_channel(topic, "", r));
  TEST_ASSERT_FALSE(rom_in_channel(nullptr, nullptr, r));
}

// The three thermometer families are accepted, another family and an all-zero code are not.
void test_thermometer_rom_families()
{
  TEST_ASSERT_TRUE(thermometer_rom(make_rom(0x28, 1, 2, 3, 4, 5, 6)));
  TEST_ASSERT_TRUE(thermometer_rom(make_rom(0x10, 1, 2, 3, 4, 5, 6)));
  TEST_ASSERT_TRUE(thermometer_rom(make_rom(0x22, 1, 2, 3, 4, 5, 6)));
  TEST_ASSERT_FALSE(thermometer_rom(make_rom(0x3B, 1, 2, 3, 4, 5, 6)));
  TEST_ASSERT_FALSE(thermometer_rom(Rom{}));
}

// A typed ROM: CRC and family checked, the SN is its low 32 bits; spaces at the ends are ignored.
void test_parse_sensor_id_rom()
{
  SensorId id;
  TEST_ASSERT_TRUE(parse_sensor_id(" 28b4c73bb222074a ", 100000002u, id) == IdResult::Rom);
  TEST_ASSERT_TRUE(id.has_rom);
  TEST_ASSERT_EQUAL_UINT32(2990262196u, id.sn);
  TEST_ASSERT_TRUE(parse_sensor_id("28b4c73bb222074b", 100000002u, id) == IdResult::Crc);
  TEST_ASSERT_FALSE(id.has_rom);
  TEST_ASSERT_TRUE(parse_sensor_id("00000000000000ff", 100000002u, id) == IdResult::Crc);
  TEST_ASSERT_TRUE(parse_sensor_id("0000000000000000", 100000002u, id) == IdResult::SnZero); // all-zero code
  char other[kRomTextLen + 1];
  rom_to_text(make_rom(0x01, 1, 2, 3, 4, 5, 6), other);
  TEST_ASSERT_TRUE(parse_sensor_id(other, 100000002u, id) == IdResult::Family);
  TEST_ASSERT_TRUE(parse_sensor_id("28b4c73bb222074g", 100000002u, id) == IdResult::Format);
  TEST_ASSERT_TRUE(id_ok(IdResult::Rom));
  TEST_ASSERT_FALSE(id_ok(IdResult::Crc));
}

// A typed SN: 1..4294967295, not openClu's SN; 0, too big, empty and other text are refused.
void test_parse_sensor_id_sn()
{
  SensorId id;
  TEST_ASSERT_TRUE(parse_sensor_id("56591441", 100000002u, id) == IdResult::Sn);
  TEST_ASSERT_EQUAL_UINT32(56591441u, id.sn);
  TEST_ASSERT_FALSE(id.has_rom);
  TEST_ASSERT_TRUE(parse_sensor_id("1", 100000002u, id) == IdResult::Sn);
  TEST_ASSERT_TRUE(parse_sensor_id("4294967295", 100000002u, id) == IdResult::Sn);
  TEST_ASSERT_EQUAL_UINT32(4294967295u, id.sn);
  TEST_ASSERT_TRUE(parse_sensor_id("4294967296", 100000002u, id) == IdResult::SnRange);
  TEST_ASSERT_TRUE(parse_sensor_id("0", 100000002u, id) == IdResult::SnZero);
  TEST_ASSERT_TRUE(parse_sensor_id("000", 100000002u, id) == IdResult::SnZero);
  TEST_ASSERT_TRUE(parse_sensor_id("100000002", 100000002u, id) == IdResult::SnPanel);
  TEST_ASSERT_TRUE(parse_sensor_id("", 100000002u, id) == IdResult::Empty);
  TEST_ASSERT_TRUE(parse_sensor_id("   ", 100000002u, id) == IdResult::Empty);
  TEST_ASSERT_TRUE(parse_sensor_id(nullptr, 100000002u, id) == IdResult::Empty);
  TEST_ASSERT_TRUE(parse_sensor_id("12a4", 100000002u, id) == IdResult::Format);
  TEST_ASSERT_TRUE(parse_sensor_id("-5", 100000002u, id) == IdResult::Format);
  // Sixteen decimal digits read as a ROM text; with a wrong CRC they are an SN out of range.
  TEST_ASSERT_TRUE(parse_sensor_id("1234567890123456", 100000002u, id) == IdResult::SnRange);
  TEST_ASSERT_EQUAL_STRING("sn_panel", id_result_name(IdResult::SnPanel));
  TEST_ASSERT_EQUAL_STRING("numer seryjny nie może być 0", id_result_text(IdResult::SnZero));
  TEST_ASSERT_NULL(id_result_text(IdResult::Sn));
}

// Generated names: "1W <rom>" (19 characters, within the 32 of devices.json) or "1W <sn>".
void test_sensor_name()
{
  Rom r;
  TEST_ASSERT_TRUE(rom_from_text("28b4c73bb222074a", r));
  char name[kSensorNameLen + 1];
  sensor_name(&r, clu_sensor_sn(r), name, sizeof name);
  TEST_ASSERT_EQUAL_STRING("1W 28b4c73bb222074a", name);
  TEST_ASSERT_EQUAL_size_t(19, std::strlen(name));
  sensor_name(nullptr, 4294967295u, name, sizeof name);
  TEST_ASSERT_EQUAL_STRING("1W 4294967295", name);
}

// Bus thermometers in order (another family left out), an MQTT channel with the same ROM joins as the second
// source, a channel without a ROM is its own candidate without an SN, a second channel with the same ROM is
// a duplicate candidate.
void test_build_candidates_bus_and_mqtt()
{
  Rom kc;
  TEST_ASSERT_TRUE(rom_from_text("28b4c73bb222074a", kc));
  const Rom bus[] = {make_rom(0x28, 1, 0, 0, 0, 0, 0), make_rom(0x01, 9, 9, 9, 9, 9, 9), kc};
  MqttSource mq[3];
  mq[0].has_rom = false;
  mq[1].has_rom = true;
  mq[1].rom = kc;
  mq[2].has_rom = true;
  mq[2].rom = kc;
  Candidate out[8];
  const std::size_t n = build_candidates(bus, 3, mq, 3, out, 8);
  TEST_ASSERT_EQUAL_size_t(4, n);
  TEST_ASSERT_EQUAL_UINT8(0, out[0].bus);
  TEST_ASSERT_EQUAL_UINT8(kNoSource, out[0].mqtt);
  TEST_ASSERT_EQUAL_UINT32(1u, out[0].sn);
  TEST_ASSERT_EQUAL_UINT8(2, out[1].bus);  // the DS2401 at index 1 is left out
  TEST_ASSERT_EQUAL_UINT8(1, out[1].mqtt); // same ROM: one candidate, two sources
  TEST_ASSERT_EQUAL_UINT32(2990262196u, out[1].sn);
  TEST_ASSERT_FALSE(out[1].duplicate);
  TEST_ASSERT_FALSE(out[2].has_rom); // the channel without a ROM
  TEST_ASSERT_EQUAL_UINT32(0u, out[2].sn);
  TEST_ASSERT_EQUAL_UINT8(0, out[2].mqtt);
  TEST_ASSERT_EQUAL_UINT8(kNoSource, out[2].bus);
  TEST_ASSERT_TRUE(out[3].duplicate); // the second channel naming the same thermometer
  TEST_ASSERT_EQUAL_UINT8(2, out[3].mqtt);
  TEST_ASSERT_EQUAL_UINT32(2990262196u, out[3].sn);
}

// MQTT only (bus off), the same bus ROM twice, an empty input and the capacity.
void test_build_candidates_edges()
{
  Rom kc;
  TEST_ASSERT_TRUE(rom_from_text("28b4c73bb222074a", kc));
  MqttSource mq[1];
  mq[0].has_rom = true;
  mq[0].rom = kc;
  Candidate out[4];
  std::size_t n = build_candidates(nullptr, 0, mq, 1, out, 4);
  TEST_ASSERT_EQUAL_size_t(1, n);
  TEST_ASSERT_TRUE(out[0].has_rom);
  TEST_ASSERT_EQUAL_UINT8(kNoSource, out[0].bus);
  TEST_ASSERT_EQUAL_UINT8(0, out[0].mqtt);
  const Rom twice[] = {kc, kc};
  n = build_candidates(twice, 2, nullptr, 0, out, 4);
  TEST_ASSERT_EQUAL_size_t(1, n);
  TEST_ASSERT_EQUAL_size_t(0, build_candidates(nullptr, 0, nullptr, 0, out, 4));
  const Rom three[] = {make_rom(0x28, 1, 0, 0, 0, 0, 0), make_rom(0x28, 2, 0, 0, 0, 0, 0),
                       make_rom(0x28, 3, 0, 0, 0, 0, 0)};
  n = build_candidates(three, 3, mq, 1, out, 2);
  TEST_ASSERT_EQUAL_size_t(2, n); // the third bus sensor and the channel do not fit
}

// --- Connection reports (sensor_link.h) ---

// Posts a value the way the plugins do: the reports, then the record of the post.
SensorReport post_value(SensorLink &l)
{
  const SensorReport r = sensor_value_report(l);
  sensor_value_sent(l);
  return r;
}

// Bus loss: the disconnect report once; a second end reports nothing; the return connects once.
void test_sensor_link_loss_once_return_once()
{
  SensorLink l;
  SensorReport r = post_value(l);
  TEST_ASSERT_TRUE(r.ident && r.connect);
  r = sensor_end(l, true);
  TEST_ASSERT_TRUE(r.disconnect);
  TEST_ASSERT_TRUE(l.lost);
  TEST_ASSERT_FALSE(sensor_end(l, true).disconnect);
  r = post_value(l);
  TEST_ASSERT_TRUE(r.connect);
  TEST_ASSERT_FALSE(r.ident);
  TEST_ASSERT_FALSE(l.lost);
  TEST_ASSERT_FALSE(post_value(l).connect);
}

// Never heard from: no disconnect; the end of a pause is not "lost".
void test_sensor_link_never_heard_and_pause()
{
  SensorLink l;
  TEST_ASSERT_FALSE(sensor_end(l, true).disconnect);
  TEST_ASSERT_FALSE(l.lost);
  post_value(l);
  TEST_ASSERT_TRUE(sensor_end(l, false).disconnect);
  TEST_ASSERT_FALSE(l.lost);
}

// A new object (Lua load, new binding): identity and connect again, the value replayed only while alive.
void test_sensor_link_reset()
{
  SensorLink l;
  post_value(l);
  sensor_reset(l);
  TEST_ASSERT_TRUE(sensor_replay(l));
  const SensorReport r = post_value(l);
  TEST_ASSERT_TRUE(r.ident && r.connect);
  sensor_end(l, true);
  sensor_reset(l);
  TEST_ASSERT_FALSE(sensor_replay(l));
  // A reset object of a lost sensor gets no disconnect either (it was never connected).
  TEST_ASSERT_FALSE(sensor_end(l, true).disconnect);
}

// --- Reported value: average of the last valid readings (D-42) ---

// Checks: the first reading is reported alone, then the average of 2, then of the last 3 (the oldest drops out).
void test_average_first_alone_then_up_to_three()
{
  Average a;
  TEST_ASSERT_EQUAL_INT32(320, average_add(a, 320, 3));
  TEST_ASSERT_EQUAL_INT32(330, average_add(a, 340, 3));
  TEST_ASSERT_EQUAL_INT32(340, average_add(a, 360, 3));
  TEST_ASSERT_EQUAL_INT32(360, average_add(a, 380, 3));
  TEST_ASSERT_EQUAL_INT32(380, average_add(a, 400, 3));
}

// Checks: rounding to the nearest 1/16, a half away from zero, also below 0 °C.
void test_average_rounding()
{
  Average a;
  average_add(a, 16, 3);
  average_add(a, 16, 3);
  TEST_ASSERT_EQUAL_INT32(16, average_add(a, 17, 3)); // 49 / 3 = 16.33
  average_reset(a);
  average_add(a, 16, 3);
  TEST_ASSERT_EQUAL_INT32(17, average_add(a, 17, 3)); // 16.5 -> 17
  average_reset(a);
  average_add(a, -16, 3);
  TEST_ASSERT_EQUAL_INT32(-17, average_add(a, -17, 3)); // -16.5 -> -17
  average_reset(a);
  average_add(a, -16, 3);
  average_add(a, -16, 3);
  TEST_ASSERT_EQUAL_INT32(-16, average_add(a, -17, 3)); // -16.33
}

// Checks: window 0 is one reading, a window above the capacity is the capacity; reset forgets the readings.
void test_average_window_bounds_and_reset()
{
  Average a;
  average_add(a, 100, 0);
  TEST_ASSERT_EQUAL_INT32(200, average_add(a, 200, 0));
  average_reset(a);
  TEST_ASSERT_EQUAL_UINT8(0, a.count);
  for (uint8_t i = 0; i < kAverageCap; ++i)
  {
    average_add(a, 0, 255);
  }
  // kAverageCap zeros, then 8 * kAverageCap: the oldest zero drops, the average of the capacity is 8.
  TEST_ASSERT_EQUAL_INT32(8, average_add(a, 8 * kAverageCap, 255));
}

// Checks: a read cycle with the operating values (lost after 3, window 3): Connected with the first reading
// reported alone, failed reads keep the readings and leave the reported value, the third failure in a row is
// Lost once and clears the average, the next reading connects again and is reported alone (0.1.257 lost /
// connect logic unchanged).
void test_sensor_read_average_and_loss()
{
  Track t;
  Average a;
  int32_t reported = -1;
  TEST_ASSERT_TRUE(TrackEvent::Connected == sensor_read(t, a, true, 320, 3, 3, reported));
  TEST_ASSERT_EQUAL_INT32(320, reported);
  TEST_ASSERT_TRUE(TrackEvent::None == sensor_read(t, a, true, 340, 3, 3, reported));
  TEST_ASSERT_EQUAL_INT32(330, reported);
  TEST_ASSERT_TRUE(TrackEvent::None == sensor_read(t, a, false, 0, 3, 3, reported));
  TEST_ASSERT_TRUE(TrackEvent::None == sensor_read(t, a, false, 0, 3, 3, reported));
  TEST_ASSERT_EQUAL_INT32(330, reported);
  // Two failures, then a reading: not lost, the readings kept (average of 3).
  TEST_ASSERT_TRUE(TrackEvent::None == sensor_read(t, a, true, 360, 3, 3, reported));
  TEST_ASSERT_EQUAL_INT32(340, reported);
  TEST_ASSERT_TRUE(TrackEvent::None == sensor_read(t, a, false, 0, 3, 3, reported));
  TEST_ASSERT_TRUE(TrackEvent::None == sensor_read(t, a, false, 0, 3, 3, reported));
  TEST_ASSERT_TRUE(TrackEvent::Lost == sensor_read(t, a, false, 0, 3, 3, reported));
  TEST_ASSERT_EQUAL_UINT8(0, a.count);
  TEST_ASSERT_TRUE(TrackEvent::None == sensor_read(t, a, false, 0, 3, 3, reported));
  TEST_ASSERT_TRUE(TrackEvent::Connected == sensor_read(t, a, true, 500, 3, 3, reported));
  TEST_ASSERT_EQUAL_INT32(500, reported);
}

// The power-on value 85.0 (1360/16) is reported alone and not averaged: the next reading averages only with the
// readings before it (N-3: the hub reports 85.0 as state 2).
void test_sensor_read_power_on_value_not_averaged()
{
  Track t;
  Average a;
  int32_t reported = -1;
  sensor_read(t, a, true, 320, 3, 3, reported);
  sensor_read(t, a, true, kPowerOnSixteenths, 3, 3, reported);
  TEST_ASSERT_EQUAL_INT32(1360, reported);
  TEST_ASSERT_EQUAL_UINT8(1, a.count);
  sensor_read(t, a, true, 340, 3, 3, reported);
  TEST_ASSERT_EQUAL_INT32(330, reported);
}

// Hub hundredths raw * 6 + raw / 4 with C truncation: -1 -> -6, -3 -> -18, 1 -> 6, 2 -> 12, 1360 -> 8500,
// 342 -> 2137.
void test_hub_hundredths_formula()
{
  TEST_ASSERT_EQUAL_INT32(-6, hub_hundredths(-1));
  TEST_ASSERT_EQUAL_INT32(-18, hub_hundredths(-3));
  TEST_ASSERT_EQUAL_INT32(6, hub_hundredths(1));
  TEST_ASSERT_EQUAL_INT32(12, hub_hundredths(2));
  TEST_ASSERT_EQUAL_INT32(8500, hub_hundredths(1360));
  TEST_ASSERT_EQUAL_INT32(2137, hub_hundredths(342));
}

// Runs every test of the 1-Wire plugin logic.
// post_lost: pending+bound and pending on a removed bus post; pending unbound on a live bus and nothing
// pending do not.
void test_post_lost()
{
  TEST_ASSERT_TRUE(onewire_model::post_lost(true, true, false));
  TEST_ASSERT_TRUE(onewire_model::post_lost(true, false, true));
  TEST_ASSERT_FALSE(onewire_model::post_lost(true, false, false));
  TEST_ASSERT_FALSE(onewire_model::post_lost(false, true, true));
}

// binding_moved: the same binding keeps the link; a first binding, another SN or another port is new.
void test_binding_moved()
{
  TEST_ASSERT_FALSE(onewire_model::binding_moved(true, 100, 2, 100, 2));
  TEST_ASSERT_TRUE(onewire_model::binding_moved(false, 100, 2, 100, 2));
  TEST_ASSERT_TRUE(onewire_model::binding_moved(true, 100, 2, 101, 2));
  TEST_ASSERT_TRUE(onewire_model::binding_moved(true, 100, 2, 100, 3));
}

// ArduinoJson allocator that never has memory: a document filled with it overflows.
struct NoMemory : ArduinoJson::Allocator
{
  // Always out of memory.
  void *allocate(size_t) override
  {
    return nullptr;
  }
  // Nothing was ever allocated.
  void deallocate(void *) override
  {
  }
  // Always out of memory.
  void *reallocate(void *, size_t) override
  {
    return nullptr;
  }
};

// fill_config gives the document write_config serialises (Z-743: the backup writes it into its reply).
void test_config_fill_matches_write()
{
  Config a;
  config_defaults(a);
  a.bus_count = 1;
  std::snprintf(a.buses[0].id, sizeof a.buses[0].id, "ow1");
  a.buses[0].enabled = true;
  a.buses[0].gpio = 6;
  JsonDocument scratch;
  char text[256] = {};
  const std::size_t n = write_config(a, "test-board", scratch, text, sizeof text);
  JsonDocument filled;
  TEST_ASSERT_TRUE(fill_config(a, "test-board", filled));
  char again[256] = {};
  TEST_ASSERT_EQUAL_UINT(n, serializeJson(filled, again, sizeof again));
  TEST_ASSERT_EQUAL_STRING(text, again);
  // Out of memory: the fill fails and nothing is written; no room or one byte too little: nothing written.
  NoMemory none;
  JsonDocument empty(&none);
  TEST_ASSERT_FALSE(fill_config(a, "test-board", empty));
  TEST_ASSERT_EQUAL_UINT(0, write_config(a, "test-board", empty, text, sizeof text));
  TEST_ASSERT_EQUAL_UINT(0, write_config(a, "test-board", scratch, text, 0));
  TEST_ASSERT_EQUAL_UINT(0, write_config(a, "test-board", scratch, text, n));
}

// Test runner.
// Z-1006: a first clean pass and a repeated clean pass with the same count log nothing.
void test_scan_log_clean_pass_silent()
{
  const ScanPass clean{ SearchResult::Done, false, 1 };
  TEST_ASSERT_EQUAL(static_cast<int>(ScanLog::None), static_cast<int>(scan_log(true, clean, clean)));
  TEST_ASSERT_EQUAL(static_cast<int>(ScanLog::None), static_cast<int>(scan_log(false, clean, clean)));
}

// Z-1006: a clean pass with a different device count is noted once.
void test_scan_log_count_change_info()
{
  const ScanPass one{ SearchResult::Done, false, 1 };
  const ScanPass two{ SearchResult::Done, false, 2 };
  TEST_ASSERT_EQUAL(static_cast<int>(ScanLog::Info), static_cast<int>(scan_log(false, one, two)));
  TEST_ASSERT_EQUAL(static_cast<int>(ScanLog::None), static_cast<int>(scan_log(false, two, two)));
}

// Z-1006: a problem warns on its first pass and after a change, not again while it repeats.
void test_scan_log_problem_once()
{
  const ScanPass clean{ SearchResult::Done, false, 1 };
  const ScanPass empty{ SearchResult::NoDevices, false, 0 };
  const ScanPass error{ SearchResult::BusError, false, 0 };
  const ScanPass full{ SearchResult::Done, true, 25 };
  TEST_ASSERT_EQUAL(static_cast<int>(ScanLog::Warn), static_cast<int>(scan_log(true, empty, empty)));
  TEST_ASSERT_EQUAL(static_cast<int>(ScanLog::None), static_cast<int>(scan_log(false, empty, empty)));
  TEST_ASSERT_EQUAL(static_cast<int>(ScanLog::Warn), static_cast<int>(scan_log(false, empty, error)));
  TEST_ASSERT_EQUAL(static_cast<int>(ScanLog::Warn), static_cast<int>(scan_log(false, clean, empty)));
  TEST_ASSERT_EQUAL(static_cast<int>(ScanLog::Warn), static_cast<int>(scan_log(false, clean, full)));
  TEST_ASSERT_EQUAL(static_cast<int>(ScanLog::None), static_cast<int>(scan_log(false, full, full)));
}

// Z-1004: SensorSerialNumber is the whole 48-bit serial (rom[1] least significant), unsigned, as the three values a
// real CLU shows in OM (2026-12-03); the object address stays the low 32 bits.
void test_sensor_serial48_real_values()
{
  Rom a{{0x28, 0x2a, 0x7c, 0x31, 0xb2, 0x22, 0x07, 0x00}};
  TEST_ASSERT_EQUAL_UINT64(7845599869994ULL, sensor_serial48(a));
  TEST_ASSERT_EQUAL_UINT32(0xb2317c2au, clu_sensor_sn(a));
  Rom b{{0x28, 0x19, 0x4e, 0x5f, 0x03, 0x00, 0x00, 0x00}};
  TEST_ASSERT_EQUAL_UINT64(56577561ULL, sensor_serial48(b));
  Rom c{{0x28, 0x51, 0x84, 0x5f, 0x03, 0x00, 0x00, 0x00}};
  TEST_ASSERT_EQUAL_UINT64(56591441ULL, sensor_serial48(c));
}

// Runs every test of the onewire_model library.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_crc8_known_vectors);
  RUN_TEST(test_rom_in_channel_topic_and_field);
  RUN_TEST(test_thermometer_rom_families);
  RUN_TEST(test_parse_sensor_id_rom);
  RUN_TEST(test_parse_sensor_id_sn);
  RUN_TEST(test_sensor_name);
  RUN_TEST(test_build_candidates_bus_and_mqtt);
  RUN_TEST(test_build_candidates_edges);
  RUN_TEST(test_sensor_link_loss_once_return_once);
  RUN_TEST(test_sensor_link_never_heard_and_pause);
  RUN_TEST(test_sensor_link_reset);
  RUN_TEST(test_rom_valid);
  RUN_TEST(test_rom_text);
  RUN_TEST(test_family_of);
  RUN_TEST(test_clu_serial_numbers);
  RUN_TEST(test_triplet_direction);
  RUN_TEST(test_search_empty_bus);
  RUN_TEST(test_search_one_device);
  RUN_TEST(test_search_branch_conflicts);
  RUN_TEST(test_search_twenty_devices);
  RUN_TEST(test_search_device_leaves);
  RUN_TEST(test_search_crc_error);
  RUN_TEST(test_search_result_names);
  RUN_TEST(test_slot_symbols);
  RUN_TEST(test_decode_presence);
  RUN_TEST(test_decode_bits);
  RUN_TEST(test_ds18b20_datasheet_values);
  RUN_TEST(test_ds18b20_nine_bits);
  RUN_TEST(test_ds18b20_ten_eleven_bits);
  RUN_TEST(test_ds18s20_datasheet_values);
  RUN_TEST(test_ds18s20_nine_bits);
  RUN_TEST(test_scratchpad_rejected);
  RUN_TEST(test_to_tenths_rounding);
  RUN_TEST(test_conversion_ms);
  RUN_TEST(test_track_lost_after_limit);
  RUN_TEST(test_track_failures_reset_and_never_present);
  RUN_TEST(test_track_limit_zero);
  RUN_TEST(test_average_first_alone_then_up_to_three);
  RUN_TEST(test_average_rounding);
  RUN_TEST(test_average_window_bounds_and_reset);
  RUN_TEST(test_sensor_read_average_and_loss);
  RUN_TEST(test_sensor_read_power_on_value_not_averaged);
  RUN_TEST(test_hub_hundredths_formula);
  RUN_TEST(test_cycle_normal_sequence);
  RUN_TEST(test_cycle_scan_request_between_cycles);
  RUN_TEST(test_cycle_convert_failed_reads);
  RUN_TEST(test_cycle_no_sensors_and_restart);
  RUN_TEST(test_cycle_rescan_after_empty_scan);
  RUN_TEST(test_cycle_no_rescan_after_found);
  RUN_TEST(test_cycle_rescan_once);
  RUN_TEST(test_cycle_rescan_waits_for_presence);
  RUN_TEST(test_cycle_rescan_again_after_found);
  RUN_TEST(test_cycle_rescan_reset_by_stop);
  RUN_TEST(test_cycle_auto_scan_off_by_default);
  RUN_TEST(test_cycle_auto_scan_due_in_idle);
  RUN_TEST(test_cycle_auto_scan_no_new_rom_keeps_rhythm);
  RUN_TEST(test_cycle_auto_scan_no_new_rom_goes_idle);
  RUN_TEST(test_cycle_auto_scan_new_rom_converts);
  RUN_TEST(test_cycle_auto_scan_waits_for_read_cycle);
  RUN_TEST(test_cycle_auto_scan_request_first);
  RUN_TEST(test_cycle_auto_scan_reset_by_stop);
  RUN_TEST(test_scan_keeps_absent_bound);
  RUN_TEST(test_scan_keeps_empty_table);
  RUN_TEST(test_table_add_limit);
  RUN_TEST(test_binding_issue);
  RUN_TEST(test_post_lost);
  RUN_TEST(test_binding_moved);
  RUN_TEST(test_health_level);
  RUN_TEST(test_awaiting_sensors_empty_bus_not_error);
  RUN_TEST(test_empty_bus_with_sensors_is_error);
  RUN_TEST(test_config_parse_valid);
  RUN_TEST(test_config_parse_errors);
  RUN_TEST(test_config_write_read_back);
  RUN_TEST(test_config_fill_matches_write);
  RUN_TEST(test_config_write_all_buses_long_ids);
  RUN_TEST(test_config_schema1_to_2);
  RUN_TEST(test_config_schema2_bus_list);
  RUN_TEST(test_config_from_spec);
  RUN_TEST(test_config_buses_round_trip);
  RUN_TEST(test_pin_conflict);
  RUN_TEST(test_bus_pin_conflict_none);
  RUN_TEST(test_bus_pin_conflict_off_channel_ignored);
  RUN_TEST(test_bus_pin_conflict_reports_last_of_two);
  RUN_TEST(test_conflict_bus);
  RUN_TEST(test_config_two_buses);
  RUN_TEST(test_config_schema1_one_bus);
  RUN_TEST(test_merge_first_bus);
  RUN_TEST(test_next_bus_round_robin);
  RUN_TEST(test_bus_change_per_bus);
  RUN_TEST(test_place_rom_duplicate_and_move);
  RUN_TEST(test_place_rom_limits);
  RUN_TEST(test_worst_state);
  RUN_TEST(test_health_duplicate_rom_warns);
  RUN_TEST(test_worst_state_pin_states);
  RUN_TEST(test_scan_log_clean_pass_silent);
  RUN_TEST(test_scan_log_count_change_info);
  RUN_TEST(test_scan_log_problem_once);
  RUN_TEST(test_sensor_serial48_real_values);
  return UNITY_END();
}
