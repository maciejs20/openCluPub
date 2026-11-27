// Purpose: host tests of the Modbus channel plugin logic of lib/plugins/modbus_model (docs/clu-plugins.md 16), run on
// the PC: pio test -e native.  Covers the channel file (round trip, every validation error, the board limit text,
// generated ids, the bus check), the binding rules per register type, the requests and the value conversions (float
// with the low word first, signed 16, a bit field, divisors "0.1" and "10"), the "no data" time and the pause, the
// output policy and rewrite, the scheduling of a bus (writes first, file order, one in flight) and two channels on a
// mock bus (a request queue and hand-made responses).
#include <unity.h>

#include <ArduinoJson.h>

#include <cstdio>
#include <limits>
#include <cstring>

#include "channel_binding.h"
#include "modbus_bus.h"
#include "modbus_config.h"
#include "modbus_runtime.h"

using namespace modbus_model;
using grenton::devices::ValueKind;
using modbus_rtu::Function;
using modbus_rtu::RegisterType;
using plugins::BindingIssue;

void setUp() {}
void tearDown() {}

namespace
{

constexpr char kBoard[] = "test-board";
constexpr Limits kLimits{4};
constexpr mqtt_model::Range kAnalogIn{0, 10};

// Work copies (4 KB each: static, not on the test stack).
Config g_cfg;
Config g_back;

// One valid channel with every field; `extra` replaces the tail of the object (",\"x\":1}" style).
constexpr char kChannel[] = "{\"id\":\"temp\",\"name\":\"Temperatura\",\"bus\":\"rs485-1\",\"dev\":2,"
                            "\"reg_type\":\"holding\",\"reg\":32,\"data\":\"float\",\"width\":32,\"endian\":\"le_be\","
                            "\"bit_width\":0,\"bit_pos\":0,\"divisor\":\"10\",\"period_ms\":1000,\"paused\":false}";

// Parses `json` into g_cfg.
ConfigResult parse(const char *json)
{
  JsonDocument doc;
  deserializeJson(doc, json);
  return parse_config(doc.as<JsonVariantConst>(), kBoard, kLimits, g_cfg);
}

// Parses a file with the one channel object `channel`.
ConfigResult parse_one(const char *channel)
{
  char json[768];
  std::snprintf(json, sizeof json,
                "{\"type\":\"modbus\",\"name\":\"Modbus\",\"schema\":1,\"board\":\"test-board\",\"channels\":[%s]}",
                channel);
  return parse(json);
}

// Error of a file whose one channel is kChannel with field `key` set to the raw JSON `value`.
ConfigError field_error(const char *key, const char *value)
{
  JsonDocument ch;
  deserializeJson(ch, kChannel);
  JsonDocument v;
  deserializeJson(v, value);
  ch[key] = v.as<JsonVariantConst>();
  char text[512];
  serializeJson(ch, text, sizeof text);
  return parse_one(text).error;
}

// A channel with the given register type and format for the conversions.
Channel channel(RegisterType t, modbus_rtu::DataType d, uint8_t width, modbus_rtu::Endianness e, const char *divisor)
{
  Channel ch;
  ch.dev = 2;
  ch.reg = 32;
  ch.reg_type = t;
  ch.format.type = d;
  ch.format.width_bits = width;
  ch.format.endian = e;
  modbus_rtu::parse_divisor(divisor, ch.format.divisor);
  std::snprintf(ch.divisor, sizeof ch.divisor, "%s", divisor);
  return ch;
}

// Read response of `n` registers `regs` (big endian on the wire).
modbus_rtu::Response regs_response(const uint16_t *regs, uint8_t n)
{
  modbus_rtu::Response r;
  r.bytes = static_cast<uint8_t>(n * 2);
  for (uint8_t k = 0; k < n; ++k)
  {
    r.data[2 * k] = static_cast<uint8_t>(regs[k] >> 8);
    r.data[2 * k + 1] = static_cast<uint8_t>(regs[k] & 0xFF);
  }
  return r;
}

} // namespace

// --- File ---

// Checks: every field is read, written and read back equal.
void test_file_round_trip()
{
  TEST_ASSERT_TRUE(parse_one(kChannel).error == ConfigError::Ok);
  TEST_ASSERT_EQUAL_UINT8(1, g_cfg.count);
  const Channel &c = g_cfg.ch[0];
  TEST_ASSERT_EQUAL_STRING("temp", c.id);
  TEST_ASSERT_EQUAL_STRING("Temperatura", c.name);
  TEST_ASSERT_EQUAL_STRING("rs485-1", c.bus);
  TEST_ASSERT_EQUAL_UINT8(2, c.dev);
  TEST_ASSERT_TRUE(c.reg_type == RegisterType::HoldingRegisters);
  TEST_ASSERT_EQUAL_UINT16(32, c.reg);
  TEST_ASSERT_TRUE(c.format.type == modbus_rtu::DataType::Float);
  TEST_ASSERT_EQUAL_UINT8(32, c.format.width_bits);
  TEST_ASSERT_TRUE(c.format.endian == modbus_rtu::Endianness::WordsLeBytesBe);
  TEST_ASSERT_EQUAL_STRING("10", c.divisor);
  TEST_ASSERT_EQUAL_UINT32(1000, c.period_ms);
  JsonDocument scratch;
  char text[2048];
  const std::size_t n = write_config(g_cfg, kBoard, scratch, text, sizeof text);
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_TRUE(n <= config_text_max(kLimits, std::strlen(kBoard)));
  g_back = g_cfg;
  TEST_ASSERT_TRUE(parse(text).error == ConfigError::Ok);
  TEST_ASSERT_TRUE(config_equal(g_back, g_cfg));
}

// Checks: absent optional fields take their defaults (unsigned 16, le_be, divisor "1", period 1000, not paused).
void test_file_defaults()
{
  TEST_ASSERT_TRUE(parse_one("{\"bus\":\"rs485-2\",\"dev\":247,\"reg_type\":\"input\",\"reg\":0}").error ==
                   ConfigError::Ok);
  const Channel &c = g_cfg.ch[0];
  TEST_ASSERT_EQUAL_STRING("kanal", c.id);
  TEST_ASSERT_TRUE(c.format.type == modbus_rtu::DataType::Unsigned);
  TEST_ASSERT_EQUAL_UINT8(16, c.format.width_bits);
  TEST_ASSERT_TRUE(c.format.endian == modbus_rtu::Endianness::WordsLeBytesBe);
  TEST_ASSERT_EQUAL_STRING("1", c.divisor);
  TEST_ASSERT_EQUAL_UINT32(kPeriodDefaultMs, c.period_ms);
  TEST_ASSERT_FALSE(c.paused);
}

// Checks: the endian names map to the OM indices be_be 0, le_be 1, be_le 2, le_le 3.
void test_endian_indices()
{
  const char *json[] = {"\"be_be\"", "\"le_be\"", "\"be_le\"", "\"le_le\""};
  const char *names[] = {"be_be", "le_be", "be_le", "le_le"};
  for (uint8_t i = 0; i < 4; ++i)
  {
    TEST_ASSERT_TRUE(field_error("endian", json[i]) == ConfigError::Ok);
    TEST_ASSERT_EQUAL_UINT8(i, static_cast<uint8_t>(g_cfg.ch[0].format.endian));
    TEST_ASSERT_EQUAL_STRING(names[i], endian_name(g_cfg.ch[0].format.endian));
  }
}

// Checks: an id is made from the name like MQTT, a taken one gets "-2".
void test_generated_ids()
{
  const char *json = "{\"type\":\"modbus\",\"name\":\"M\",\"schema\":1,\"board\":\"test-board\",\"channels\":["
                     "{\"name\":\"Ciepło wejście\",\"bus\":\"rs485-1\",\"dev\":1,\"reg_type\":\"coil\",\"reg\":1},"
                     "{\"name\":\"Ciepło wejście\",\"bus\":\"rs485-1\",\"dev\":1,\"reg_type\":\"coil\",\"reg\":2}]}";
  TEST_ASSERT_TRUE(parse(json).error == ConfigError::Ok);
  TEST_ASSERT_EQUAL_STRING("cieplo-wejscie", g_cfg.ch[0].id);
  TEST_ASSERT_EQUAL_STRING("cieplo-wejscie-2", g_cfg.ch[1].id);
}

// Checks: the board limit: 4 channels pass, 5 give TooMany with the text naming the limit.
void test_channel_limit()
{
  char json[2048] = "{\"type\":\"modbus\",\"name\":\"M\",\"schema\":1,\"board\":\"test-board\",\"channels\":[";
  for (int i = 0; i < 5; ++i)
  {
    char ch[128];
    std::snprintf(ch, sizeof ch, "%s{\"bus\":\"rs485-1\",\"dev\":1,\"reg_type\":\"coil\",\"reg\":%d}", i ? "," : "", i);
    std::strcat(json, ch);
    char probe[2100];
    std::snprintf(probe, sizeof probe, "%s]}", json);
    const ConfigResult r = parse(probe);
    if (i < 4)
    {
      TEST_ASSERT_TRUE(r.error == ConfigError::Ok);
    }
    else
    {
      TEST_ASSERT_TRUE(r.error == ConfigError::TooMany);
      char buf[96];
      TEST_ASSERT_EQUAL_STRING("za dużo kanałów Modbus: najwyżej 4 na tej płytce",
                               config_result_text(r, 4, buf, sizeof buf));
    }
  }
}

// Checks: every field error, with the boundary values around each range.
void test_field_errors()
{
  TEST_ASSERT_TRUE(field_error("id", "\"Zly\"") == ConfigError::IdInvalid);
  TEST_ASSERT_TRUE(field_error("id", "\"abcdefghijklmnopq\"") == ConfigError::IdInvalid);
  TEST_ASSERT_TRUE(field_error("name", "\"a\\u0001\"") == ConfigError::NameInvalid);
  TEST_ASSERT_TRUE(field_error("name", "\"123456789012345678901234567890123\"") == ConfigError::NameInvalid);
  TEST_ASSERT_TRUE(field_error("name", "\"12345678901234567890123456789012\"") == ConfigError::Ok);
  TEST_ASSERT_TRUE(field_error("name", "\"\xC3(\"") == ConfigError::NameInvalid);   // invalid UTF-8
  TEST_ASSERT_TRUE(field_error("name", "\"\xC2\x85\"") == ConfigError::NameInvalid); // C1 control
  TEST_ASSERT_TRUE(field_error("name", "\"Kocioł\"") == ConfigError::Ok);
  TEST_ASSERT_EQUAL_STRING("nazwa kanału: najwyżej 32 bajty UTF-8, bez znaków sterujących",
                           config_error_text(ConfigError::NameInvalid));
  TEST_ASSERT_EQUAL_STRING("magistrala musi być rs485-1 albo rs485-2", config_error_text(ConfigError::BusInvalid));
  TEST_ASSERT_TRUE(field_error("bus", "\"rs485-3\"") == ConfigError::BusInvalid);
  TEST_ASSERT_TRUE(field_error("bus", "null") == ConfigError::BusInvalid);
  TEST_ASSERT_TRUE(field_error("dev", "0") == ConfigError::DevInvalid);
  TEST_ASSERT_TRUE(field_error("dev", "248") == ConfigError::DevInvalid);
  TEST_ASSERT_TRUE(field_error("dev", "247") == ConfigError::Ok);
  TEST_ASSERT_TRUE(field_error("reg_type", "\"holdings\"") == ConfigError::RegTypeInvalid);
  TEST_ASSERT_TRUE(field_error("reg", "65536") == ConfigError::RegInvalid);
  TEST_ASSERT_TRUE(field_error("reg", "65535") == ConfigError::RegInvalid); // float 32 needs 65535 and 65536
  TEST_ASSERT_TRUE(field_error("reg", "65534") == ConfigError::Ok);
  TEST_ASSERT_TRUE(field_error("data", "\"double\"") == ConfigError::DataInvalid);
  TEST_ASSERT_TRUE(field_error("width", "24") == ConfigError::WidthInvalid);
  TEST_ASSERT_TRUE(field_error("width", "80") == ConfigError::WidthInvalid);
  TEST_ASSERT_TRUE(field_error("width", "16") == ConfigError::FormatInvalid); // float 16
  TEST_ASSERT_TRUE(field_error("endian", "\"be\"") == ConfigError::EndianInvalid);
  TEST_ASSERT_TRUE(field_error("bit_width", "65") == ConfigError::BitWidthInvalid);
  TEST_ASSERT_TRUE(field_error("bit_width", "4") == ConfigError::FormatInvalid); // float with a bit field
  TEST_ASSERT_TRUE(field_error("bit_pos", "64") == ConfigError::BitPosInvalid);
  TEST_ASSERT_TRUE(field_error("divisor", "\"0\"") == ConfigError::DivisorInvalid);
  TEST_ASSERT_TRUE(field_error("divisor", "10") == ConfigError::DivisorInvalid);
  TEST_ASSERT_TRUE(field_error("period_ms", "99") == ConfigError::PeriodInvalid);
  TEST_ASSERT_TRUE(field_error("period_ms", "100") == ConfigError::Ok);
  TEST_ASSERT_TRUE(field_error("period_ms", "0") == ConfigError::Ok);
  TEST_ASSERT_TRUE(field_error("period_ms", "3600000") == ConfigError::Ok);
  TEST_ASSERT_TRUE(field_error("period_ms", "3600001") == ConfigError::PeriodInvalid);
  TEST_ASSERT_TRUE(field_error("paused", "1") == ConfigError::PausedInvalid);
}

// Checks: the file-level errors and a duplicate id.
void test_file_errors()
{
  TEST_ASSERT_TRUE(parse("[]").error == ConfigError::NotObject);
  TEST_ASSERT_TRUE(
      parse("{\"type\":\"modbus\",\"name\":\"M\",\"schema\":1,\"board\":\"other\",\"channels\":[]}").error ==
      ConfigError::File);
  TEST_ASSERT_TRUE(parse("{\"type\":\"modbus\",\"name\":\"M\",\"schema\":2,\"board\":\"test-board\",\"channels\":[]}")
                       .error == ConfigError::File);
  TEST_ASSERT_TRUE(parse("{\"type\":\"mqtt\",\"name\":\"M\",\"schema\":1,\"board\":\"test-board\",\"channels\":[]}")
                       .error == ConfigError::WrongType);
  TEST_ASSERT_TRUE(parse("{\"type\":\"modbus\",\"name\":\"M\",\"schema\":1,\"board\":\"test-board\"}").error ==
                   ConfigError::ChannelsNotArray);
  TEST_ASSERT_TRUE(parse_one("1").error == ConfigError::ChannelNotObject);
  char two[1024];
  std::snprintf(two, sizeof two, "%s,%s", kChannel, kChannel);
  const ConfigResult r = parse_one(two);
  TEST_ASSERT_TRUE(r.error == ConfigError::IdDuplicate);
  TEST_ASSERT_EQUAL_UINT8(1, r.channel);
}

// Checks: the bus must be in the list and switched on.
void test_check_buses()
{
  TEST_ASSERT_TRUE(parse_one(kChannel).error == ConfigError::Ok);
  board_model::Rs485Bus buses[2];
  std::snprintf(buses[0].id, sizeof buses[0].id, "rs485-2");
  buses[0].enabled = true;
  TEST_ASSERT_TRUE(check_buses(g_cfg, buses, 1).error == ConfigError::BusUnknown);
  std::snprintf(buses[1].id, sizeof buses[1].id, "rs485-1");
  buses[1].enabled = false;
  const ConfigResult r = check_buses(g_cfg, buses, 2);
  TEST_ASSERT_TRUE(r.error == ConfigError::BusOff);
  TEST_ASSERT_EQUAL_UINT8(0, r.channel);
  TEST_ASSERT_EQUAL_STRING("magistrala RS485 jest wyłączona – włącz ją na stronie „Płytka”",
                           config_error_text(r.error));
  buses[1].enabled = true;
  TEST_ASSERT_TRUE(check_buses(g_cfg, buses, 2).error == ConfigError::Ok);
}

// Checks the restore decision (Z-520): a valid file on an enabled bus passes, a switched-off or missing bus and a
// file of another board are refused, more channels than the limit are refused.
void test_restore_check()
{
  board_model::Rs485Bus bus;
  std::snprintf(bus.id, sizeof bus.id, "rs485-1");
  bus.enabled = true;
  char json[768];
  std::snprintf(json, sizeof json,
                "{\"type\":\"modbus\",\"name\":\"Modbus\",\"schema\":1,\"board\":\"test-board\","
                "\"channels\":[%s]}",
                kChannel);
  JsonDocument doc;
  deserializeJson(doc, json);
  TEST_ASSERT_TRUE(restore_check(doc.as<JsonVariantConst>(), kBoard, kLimits, &bus, 1, g_back).error ==
                   ConfigError::Ok);
  TEST_ASSERT_EQUAL_UINT8(1, g_back.count);
  TEST_ASSERT_EQUAL_STRING("temp", g_back.ch[0].id);
  TEST_ASSERT_TRUE(restore_check(doc.as<JsonVariantConst>(), kBoard, kLimits, nullptr, 0, g_back).error ==
                   ConfigError::BusUnknown);
  bus.enabled = false;
  const ConfigResult off = restore_check(doc.as<JsonVariantConst>(), kBoard, kLimits, &bus, 1, g_back);
  TEST_ASSERT_TRUE(off.error == ConfigError::BusOff);
  TEST_ASSERT_EQUAL_UINT8(0, off.channel);
  bus.enabled = true;
  TEST_ASSERT_TRUE(restore_check(doc.as<JsonVariantConst>(), "other-board", kLimits, &bus, 1, g_back).error ==
                   ConfigError::File);
  constexpr Limits kNone{0};
  TEST_ASSERT_TRUE(restore_check(doc.as<JsonVariantConst>(), kBoard, kNone, &bus, 1, g_back).error ==
                   ConfigError::TooMany);
}

// Checks: work_equal ignores the name and the pause, sees the register.
void test_work_equal()
{
  Channel a;
  Channel b;
  std::snprintf(b.name, sizeof b.name, "inna");
  b.paused = true;
  TEST_ASSERT_TRUE(work_equal(a, b));
  b.reg = 5;
  TEST_ASSERT_FALSE(work_equal(a, b));
}

// --- Bindings ---

// Checks: the direction and kind rules of each register type.
void test_reg_fits()
{
  using R = RegisterType;
  TEST_ASSERT_TRUE(reg_fits(R::Coils, PortRole::BinaryIn, ValueKind::None));
  TEST_ASSERT_TRUE(reg_fits(R::Coils, PortRole::BinaryOut, ValueKind::None));
  TEST_ASSERT_FALSE(reg_fits(R::Coils, PortRole::NumberOut, ValueKind::AnalogOut));
  TEST_ASSERT_TRUE(reg_fits(R::DiscreteInputs, PortRole::BinaryIn, ValueKind::None));
  TEST_ASSERT_FALSE(reg_fits(R::DiscreteInputs, PortRole::BinaryOut, ValueKind::None));
  TEST_ASSERT_TRUE(reg_fits(R::HoldingRegisters, PortRole::NumberIn, ValueKind::AnalogIn));
  TEST_ASSERT_TRUE(reg_fits(R::HoldingRegisters, PortRole::NumberOut, ValueKind::AnalogOut));
  TEST_ASSERT_TRUE(reg_fits(R::HoldingRegisters, PortRole::BinaryOut, ValueKind::None));
  TEST_ASSERT_FALSE(reg_fits(R::HoldingRegisters, PortRole::NumberIn, ValueKind::Temperature));
  TEST_ASSERT_TRUE(reg_fits(R::InputRegisters, PortRole::NumberIn, ValueKind::AnalogIn));
  TEST_ASSERT_FALSE(reg_fits(R::InputRegisters, PortRole::NumberOut, ValueKind::AnalogOut));
  TEST_ASSERT_FALSE(reg_fits(R::InputRegisters, PortRole::BinaryOut, ValueKind::None));
  TEST_ASSERT_TRUE(port_is_output(PortRole::BinaryOut));
  TEST_ASSERT_FALSE(port_is_output(PortRole::NumberIn));
}

// Checks: binding issues of "modbus/..." targets; other targets are not this plugin's.
void test_binding_issue()
{
  TEST_ASSERT_TRUE(parse_one(kChannel).error == ConfigError::Ok);
  TEST_ASSERT_TRUE(binding_issue("modbus/temp", PortRole::NumberIn, ValueKind::AnalogIn, g_cfg) ==
                   BindingIssue::None);
  TEST_ASSERT_TRUE(binding_issue("modbus/inny", PortRole::NumberIn, ValueKind::AnalogIn, g_cfg) ==
                   BindingIssue::UnknownChannel);
  TEST_ASSERT_TRUE(binding_issue("modbus/temp", PortRole::NumberIn, ValueKind::Temperature, g_cfg) ==
                   BindingIssue::KindMismatch);
  TEST_ASSERT_TRUE(binding_issue("modbus/Zly", PortRole::BinaryIn, ValueKind::None, g_cfg) ==
                   BindingIssue::BadTarget);
  TEST_ASSERT_TRUE(binding_issue("mqtt/temp", PortRole::BinaryIn, ValueKind::None, g_cfg) == BindingIssue::None);
  TEST_ASSERT_TRUE(binding_issue("", PortRole::BinaryIn, ValueKind::None, g_cfg) == BindingIssue::None);
}

// Checks: the reverse lookup of the MQTT plugin finds a "modbus/<id>" port by its plugin id.
void test_find_plugin_port()
{
  static grenton::devices::OutputModule mod;
  static grenton::devices::Target rows[4];
  mod.target = rows;
  mod.port_count = 4;
  mod.sn = 77;
  std::snprintf(rows[1], sizeof rows[1], "mqtt/temp");
  std::snprintf(rows[3], sizeof rows[3], "modbus/temp");
  const mqtt_model::PortLink l = mqtt_model::find_plugin_port(&mod, 1, kPluginId, "temp");
  TEST_ASSERT_TRUE(l.found);
  TEST_ASSERT_EQUAL_UINT8(3, l.position);
  TEST_ASSERT_EQUAL_UINT32(77, l.sn);
}

// --- Requests and values ---

// Checks: read requests per register type and width.
void test_build_read()
{
  modbus_rtu::Request r;
  Channel ch = channel(RegisterType::HoldingRegisters, modbus_rtu::DataType::Float, 32,
                       modbus_rtu::Endianness::WordsLeBytesBe, "10");
  build_read(ch, r);
  TEST_ASSERT_TRUE(r.fc == Function::ReadHoldingRegisters);
  TEST_ASSERT_EQUAL_UINT8(2, r.unit);
  TEST_ASSERT_EQUAL_UINT16(32, r.address);
  TEST_ASSERT_EQUAL_UINT16(2, r.count);
  ch.reg_type = RegisterType::InputRegisters;
  ch.format.width_bits = 64;
  build_read(ch, r);
  TEST_ASSERT_TRUE(r.fc == Function::ReadInputRegisters);
  TEST_ASSERT_EQUAL_UINT16(4, r.count);
  ch.reg_type = RegisterType::Coils;
  build_read(ch, r);
  TEST_ASSERT_TRUE(r.fc == Function::ReadCoils);
  TEST_ASSERT_EQUAL_UINT16(1, r.count);
  ch.reg_type = RegisterType::DiscreteInputs;
  build_read(ch, r);
  TEST_ASSERT_TRUE(r.fc == Function::ReadDiscreteInputs);
}

// Checks: the meter's inlet temperature: float, low word first (le_be), 45 degrees / 10 = 4.5 V.
void test_float_le_be_low_word_first()
{
  const Channel ch = channel(RegisterType::HoldingRegisters, modbus_rtu::DataType::Float, 32,
                             modbus_rtu::Endianness::WordsLeBytesBe, "10");
  const uint16_t words[2] = {0x0000, 0x4234}; // 45.0f = 0x42340000: low word first
  double v = 0;
  TEST_ASSERT_TRUE(decode_read(ch, regs_response(words, 2), v));
  TEST_ASSERT_TRUE(v == 4.5);
  double port = 0;
  TEST_ASSERT_TRUE(input_value(PortRole::NumberIn, v, kAnalogIn, port));
  TEST_ASSERT_TRUE(port == 4.5);
}

// Checks: signed 16 bit, and a response shorter than the value is refused.
void test_signed_16()
{
  const Channel ch = channel(RegisterType::InputRegisters, modbus_rtu::DataType::Signed, 16,
                             modbus_rtu::Endianness::WordsBeBytesBe, "1");
  const uint16_t w[1] = {0xFFF6};
  double v = 0;
  TEST_ASSERT_TRUE(decode_read(ch, regs_response(w, 1), v));
  TEST_ASSERT_TRUE(v == -10.0);
  modbus_rtu::Response empty;
  TEST_ASSERT_FALSE(decode_read(ch, empty, v));
}

// Checks: a bit field gives a DIN; a coil bit gives 0 / 1.
void test_bit_field_and_bits()
{
  Channel ch = channel(RegisterType::HoldingRegisters, modbus_rtu::DataType::Unsigned, 16,
                       modbus_rtu::Endianness::WordsBeBytesBe, "1");
  ch.format.field_width = 1;
  ch.format.field_pos = 3;
  uint16_t w[1] = {0x0008};
  double v = 0;
  TEST_ASSERT_TRUE(decode_read(ch, regs_response(w, 1), v));
  TEST_ASSERT_TRUE(v == 1.0);
  w[0] = 0xFFF7;
  TEST_ASSERT_TRUE(decode_read(ch, regs_response(w, 1), v));
  TEST_ASSERT_TRUE(v == 0.0);
  double din = 5;
  TEST_ASSERT_TRUE(input_value(PortRole::BinaryIn, 7.0, kAnalogIn, din));
  TEST_ASSERT_TRUE(din == 1.0);
  ch.reg_type = RegisterType::Coils;
  modbus_rtu::Response r;
  r.bytes = 1;
  r.data[0] = 0x01;
  TEST_ASSERT_TRUE(decode_read(ch, r, v));
  TEST_ASSERT_TRUE(v == 1.0);
}

// Checks: divisors "0.1" (x 10) and "10" (/ 10); a value outside the AnalogIN range is refused, the ends pass.
void test_divisors_and_range()
{
  Channel ch = channel(RegisterType::HoldingRegisters, modbus_rtu::DataType::Unsigned, 16,
                       modbus_rtu::Endianness::WordsBeBytesBe, "0.1");
  const uint16_t w[1] = {1};
  double v = 0;
  TEST_ASSERT_TRUE(decode_read(ch, regs_response(w, 1), v));
  TEST_ASSERT_TRUE(v == 10.0);
  ch = channel(RegisterType::HoldingRegisters, modbus_rtu::DataType::Unsigned, 16,
               modbus_rtu::Endianness::WordsBeBytesBe, "10");
  const uint16_t w2[1] = {45};
  TEST_ASSERT_TRUE(decode_read(ch, regs_response(w2, 1), v));
  TEST_ASSERT_TRUE(v == 4.5);
  double out = 0;
  TEST_ASSERT_TRUE(input_value(PortRole::NumberIn, 10.0, kAnalogIn, out));
  TEST_ASSERT_TRUE(input_value(PortRole::NumberIn, 0.0, kAnalogIn, out));
  TEST_ASSERT_FALSE(input_value(PortRole::NumberIn, 10.1, kAnalogIn, out));
  TEST_ASSERT_FALSE(input_value(PortRole::NumberIn, -0.1, kAnalogIn, out));
}

// Checks: write requests: coil FC 5, one register FC 6 (value x divisor), two registers FC 16, read-only refused.
void test_build_write()
{
  modbus_rtu::Request r;
  Channel ch = channel(RegisterType::Coils, modbus_rtu::DataType::Unsigned, 16,
                       modbus_rtu::Endianness::WordsBeBytesBe, "1");
  TEST_ASSERT_TRUE(build_write(ch, 1.0, 0, r));
  TEST_ASSERT_TRUE(r.fc == Function::WriteSingleCoil);
  TEST_ASSERT_EQUAL_HEX8(0x01, r.data[0]);
  ch = channel(RegisterType::HoldingRegisters, modbus_rtu::DataType::Unsigned, 16,
               modbus_rtu::Endianness::WordsBeBytesBe, "10");
  TEST_ASSERT_TRUE(build_write(ch, 4.5, 0, r));
  TEST_ASSERT_TRUE(r.fc == Function::WriteSingleRegister);
  TEST_ASSERT_EQUAL_HEX8(0x00, r.data[0]);
  TEST_ASSERT_EQUAL_HEX8(45, r.data[1]);
  ch.format.width_bits = 32;
  ch.format.endian = modbus_rtu::Endianness::WordsLeBytesBe;
  TEST_ASSERT_TRUE(build_write(ch, 6553.7, 0, r)); // 65537 = 0x00010001
  TEST_ASSERT_TRUE(r.fc == Function::WriteMultipleRegisters);
  TEST_ASSERT_EQUAL_UINT16(2, r.count);
  TEST_ASSERT_EQUAL_HEX8(0x01, r.data[1]);
  TEST_ASSERT_EQUAL_HEX8(0x01, r.data[3]);
  ch.reg_type = RegisterType::InputRegisters;
  TEST_ASSERT_FALSE(build_write(ch, 1.0, 0, r));
}

// Checks: a non-finite value is refused as a DIN and as a value input, and is never written (coil, float holding).
void test_non_finite_refused()
{
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();
  double out = 5.0;
  TEST_ASSERT_FALSE(input_value(PortRole::BinaryIn, nan, kAnalogIn, out));
  TEST_ASSERT_FALSE(input_value(PortRole::BinaryIn, inf, kAnalogIn, out));
  TEST_ASSERT_FALSE(input_value(PortRole::NumberIn, nan, kAnalogIn, out));
  modbus_rtu::Request r;
  Channel ch = channel(RegisterType::Coils, modbus_rtu::DataType::Unsigned, 16,
                       modbus_rtu::Endianness::WordsBeBytesBe, "1");
  TEST_ASSERT_FALSE(build_write(ch, nan, 0, r));
  ch = channel(RegisterType::HoldingRegisters, modbus_rtu::DataType::Float, 32,
               modbus_rtu::Endianness::WordsBeBytesBe, "1");
  TEST_ASSERT_TRUE(build_write(ch, 1.5, 0, r));
  TEST_ASSERT_FALSE(build_write(ch, nan, 0, r));
  TEST_ASSERT_FALSE(build_write(ch, inf, 0, r));
  TEST_ASSERT_FALSE(build_write(ch, -inf, 0, r));
}

// Checks: a bit field write keeps the other bits of the current word.
void test_bit_field_write_keeps_bits()
{
  Channel ch = channel(RegisterType::HoldingRegisters, modbus_rtu::DataType::Unsigned, 16,
                       modbus_rtu::Endianness::WordsBeBytesBe, "1");
  ch.format.field_width = 1;
  ch.format.field_pos = 0;
  TEST_ASSERT_TRUE(needs_current(ch));
  const uint16_t cur[1] = {0x1230};
  const uint64_t raw = response_raw(ch, regs_response(cur, 1));
  TEST_ASSERT_EQUAL_HEX64(0x1230, raw);
  modbus_rtu::Request r;
  TEST_ASSERT_TRUE(build_write(ch, 1.0, raw, r));
  TEST_ASSERT_EQUAL_HEX8(0x12, r.data[0]);
  TEST_ASSERT_EQUAL_HEX8(0x31, r.data[1]);
  ch.format.field_width = 0;
  TEST_ASSERT_FALSE(needs_current(ch));
}

// Checks: the remaining transport errors (none, CRC, frame, length, function) and submit results (ok, invalid)
// map one to one; frame, length and function all become a frame error.
void test_errors_remaining_values()
{
  TEST_ASSERT_TRUE(channel_error(modbus_rtu::TxError::None) == ChannelError::None);
  TEST_ASSERT_TRUE(channel_error(modbus_rtu::TxError::Crc) == ChannelError::Crc);
  TEST_ASSERT_TRUE(channel_error(modbus_rtu::TxError::Frame) == ChannelError::Frame);
  TEST_ASSERT_TRUE(channel_error(modbus_rtu::TxError::Length) == ChannelError::Frame);
  TEST_ASSERT_TRUE(channel_error(modbus_rtu::TxError::Function) == ChannelError::Frame);
  TEST_ASSERT_TRUE(submit_error(modbus_rtu::SubmitResult::Ok) == ChannelError::None);
  TEST_ASSERT_TRUE(submit_error(modbus_rtu::SubmitResult::Invalid) == ChannelError::BusOff);
}

// Checks: transport and submit errors map to the channel errors and their API names.
void test_errors()
{
  TEST_ASSERT_TRUE(channel_error(modbus_rtu::TxError::Timeout) == ChannelError::Timeout);
  TEST_ASSERT_TRUE(channel_error(modbus_rtu::TxError::Exception) == ChannelError::Exception);
  TEST_ASSERT_TRUE(channel_error(modbus_rtu::TxError::Aborted) == ChannelError::Aborted);
  TEST_ASSERT_TRUE(submit_error(modbus_rtu::SubmitResult::Full) == ChannelError::QueueFull);
  TEST_ASSERT_TRUE(submit_error(modbus_rtu::SubmitResult::NoBus) == ChannelError::BusOff);
  TEST_ASSERT_EQUAL_STRING("queue_full", channel_error_name(ChannelError::QueueFull));
  TEST_ASSERT_EQUAL_STRING("out_of_range", channel_error_name(ChannelError::OutOfRange));
  TEST_ASSERT_EQUAL_STRING("bus_off", channel_error_name(ChannelError::BusOff));
}

// --- No data ---

// Checks: max(3 x period, 10 s).
void test_no_data_time()
{
  TEST_ASSERT_EQUAL_UINT32(10000, no_data_ms(0));
  TEST_ASSERT_EQUAL_UINT32(10000, no_data_ms(1000));
  TEST_ASSERT_EQUAL_UINT32(10000, no_data_ms(3333));
  TEST_ASSERT_EQUAL_UINT32(10002, no_data_ms(3334));
  TEST_ASSERT_EQUAL_UINT32(10800000, no_data_ms(3600000));
}

// Checks: exactly the time is still data, one more ms is "no data" once; the next value ends it.
void test_no_data_boundary_once()
{
  InputState s;
  TEST_ASSERT_TRUE(input_tick(s, 50000, 1000, false) == InputEvent::None); // never had a value
  input_received(s, 1000);
  TEST_ASSERT_TRUE(input_tick(s, 11000, 1000, false) == InputEvent::None);
  TEST_ASSERT_TRUE(input_tick(s, 11001, 1000, false) == InputEvent::NoData);
  TEST_ASSERT_FALSE(s.has_value);
  TEST_ASSERT_TRUE(input_tick(s, 20000, 1000, false) == InputEvent::None);
  TEST_ASSERT_TRUE(counts_no_data(true, false, s));
  input_received(s, 20000);
  TEST_ASSERT_FALSE(counts_no_data(true, false, s));
}

// Checks: a paused channel never times out and is not "no data"; the resume starts a whole window.
void test_pause()
{
  InputState s;
  input_received(s, 0);
  TEST_ASSERT_TRUE(input_tick(s, 100000, 1000, true) == InputEvent::None);
  TEST_ASSERT_TRUE(s.has_value);
  input_resume(s, 100000);
  TEST_ASSERT_TRUE(input_tick(s, 110000, 1000, false) == InputEvent::None);
  TEST_ASSERT_TRUE(input_tick(s, 110001, 1000, false) == InputEvent::NoData);
  TEST_ASSERT_FALSE(counts_no_data(true, true, s));
  TEST_ASSERT_FALSE(counts_no_data(false, false, s));
}

// --- Outputs ---

// Checks: the output policy: 0 at the first decision without Lua, then keep; with Lua the port value.
void test_output_policy()
{
  OutputState s;
  double want = -1;
  TEST_ASSERT_TRUE(output_want(s, false, 7.0, want));
  TEST_ASSERT_TRUE(want == 0.0);
  TEST_ASSERT_FALSE(output_want(s, false, 7.0, want));
  TEST_ASSERT_TRUE(output_want(s, true, 7.5, want));
  TEST_ASSERT_TRUE(want == 7.5);
  TEST_ASSERT_FALSE(output_want(s, false, 7.5, want)); // Lua unloaded: keep
}

// Checks: write on change, the period rewrite, the retry wait after a failure, the pause and the resume.
void test_write_due()
{
  OutputState s;
  TEST_ASSERT_TRUE(write_due(s, 1.0, 0, 1000, 0, false));
  TEST_ASSERT_FALSE(write_due(s, 1.0, 0, 1000, 0, true));
  write_done(s, 1.0, 100);
  TEST_ASSERT_FALSE(write_due(s, 1.0, 0, 1000, 100000, false));
  TEST_ASSERT_TRUE(write_due(s, 0.0, 0, 1000, 200, false));
  TEST_ASSERT_FALSE(write_due(s, 1.0, 5000, 1000, 5099, false));
  TEST_ASSERT_TRUE(write_due(s, 1.0, 5000, 1000, 5100, false));
  write_failed(s, 6000);
  TEST_ASSERT_FALSE(write_due(s, 0.0, 0, 1000, 6999, false));
  TEST_ASSERT_TRUE(write_due(s, 0.0, 0, 1000, 7000, false));
  write_done(s, 0.0, 7100);
  output_resume(s);
  TEST_ASSERT_TRUE(write_due(s, 0.0, 0, 1000, 7200, false));
}

// --- Scheduling ---

// Checks: reads are due when never read or after the period; period 0 at once; a failure waits the retry time.
void test_read_due()
{
  TEST_ASSERT_TRUE(read_due(false, 0, 1000, 0, false, 1000));
  TEST_ASSERT_FALSE(read_due(true, 1000, 1000, 1999, false, 1000));
  TEST_ASSERT_TRUE(read_due(true, 1000, 1000, 2000, false, 1000));
  TEST_ASSERT_TRUE(read_due(true, 1000, 0, 1000, false, 1000));
  TEST_ASSERT_TRUE(read_due(true, 0xFFFFFF00u, 1000, 0x000002E8u, false, 1000)); // across the clock wrap
  TEST_ASSERT_FALSE(read_due(true, 1000, 0, 1999, true, 1000));
  TEST_ASSERT_TRUE(read_due(true, 1000, 0, 2000, true, 1000));
  TEST_ASSERT_FALSE(read_due(true, 1000, 5000, 5999, true, 1000)); // a longer period wins
  TEST_ASSERT_TRUE(read_due(true, 1000, 5000, 6000, true, 1000));
}

// Checks: writes first in file order, reads in turn after the last one, one in flight per bus, buses apart.
void test_pick_next()
{
  Candidate c[4];
  c[0] = {0, false, false, true};
  c[1] = {0, false, true, false};
  c[2] = {0, false, false, true};
  c[3] = {1, false, false, true};
  TEST_ASSERT_EQUAL_INT(1, pick_next(c, 4, 0, 3)); // the write goes before both reads
  c[1].write = false;
  TEST_ASSERT_EQUAL_INT(0, pick_next(c, 4, 0, 3));
  TEST_ASSERT_EQUAL_INT(2, pick_next(c, 4, 0, 0)); // in turn after channel 0
  TEST_ASSERT_EQUAL_INT(0, pick_next(c, 4, 0, 2));
  TEST_ASSERT_EQUAL_INT(3, pick_next(c, 4, 1, 0)); // the other bus
  c[2].busy = true;
  TEST_ASSERT_EQUAL_INT(-1, pick_next(c, 4, 0, 3)); // one transaction at a time
  TEST_ASSERT_EQUAL_INT(3, pick_next(c, 4, 1, 3));
  c[2].busy = false;
  c[0].read = false;
  c[2].read = false;
  TEST_ASSERT_EQUAL_INT(-1, pick_next(c, 4, 0, 0));
}

// Checks: two channels on a mock bus: an output coil and an input holding register on one bus.  The write goes first,
// the read waits until the write's result is taken, then the read's response gives 4.5 V.
void test_two_channels_mock_bus()
{
  const char *json = "{\"type\":\"modbus\",\"name\":\"M\",\"schema\":1,\"board\":\"test-board\",\"channels\":["
                     "{\"id\":\"temp\",\"bus\":\"rs485-1\",\"dev\":2,\"reg_type\":\"holding\",\"reg\":32,"
                     "\"data\":\"float\",\"width\":32,\"endian\":\"le_be\",\"divisor\":\"10\",\"period_ms\":1000},"
                     "{\"id\":\"pompa\",\"bus\":\"rs485-1\",\"dev\":3,\"reg_type\":\"coil\",\"reg\":0,"
                     "\"period_ms\":0}]}";
  TEST_ASSERT_TRUE(parse(json).error == ConfigError::Ok);
  static modbus_rtu::Slot slots[4];
  modbus_rtu::BusQueue q;
  q.init(slots, 4);
  OutputState out;
  bool read_ever = false;
  uint32_t tickets[2] = {0, 0};
  double want = 0;
  TEST_ASSERT_TRUE(output_want(out, true, 1.0, want));
  Candidate c[2];
  c[0] = {0, false, false, read_due(read_ever, 0, g_cfg.ch[0].period_ms, 0, false, 1000)};
  c[1] = {0, false, write_due(out, want, g_cfg.ch[1].period_ms, 1000, 0, false), false};
  int next = pick_next(c, 2, 0, 1);
  TEST_ASSERT_EQUAL_INT(1, next);
  modbus_rtu::Job job;
  TEST_ASSERT_TRUE(build_write(g_cfg.ch[1], want, 0, job.request));
  TEST_ASSERT_TRUE(q.submit(job, tickets[1]) == modbus_rtu::SubmitResult::Ok);
  c[1].busy = true;
  TEST_ASSERT_EQUAL_INT(-1, pick_next(c, 2, 0, 1)); // the read waits for the write
  modbus_rtu::Slot *active = q.next();
  TEST_ASSERT_NOT_NULL(active);
  TEST_ASSERT_TRUE(active->job.request.fc == Function::WriteSingleCoil);
  modbus_rtu::Result res;
  q.complete(active->ticket, res, 10);
  TEST_ASSERT_TRUE(q.take(tickets[1], res) == modbus_rtu::TakeResult::Done);
  write_done(out, want, 10);
  c[1] = {0, false, write_due(out, want, 0, 1000, 10, false), false};
  next = pick_next(c, 2, 0, 1);
  TEST_ASSERT_EQUAL_INT(0, next);
  build_read(g_cfg.ch[0], job.request);
  TEST_ASSERT_TRUE(q.submit(job, tickets[0]) == modbus_rtu::SubmitResult::Ok);
  active = q.next();
  TEST_ASSERT_TRUE(active->job.request.fc == Function::ReadHoldingRegisters);
  const uint16_t words[2] = {0x0000, 0x4234};
  res.response = regs_response(words, 2);
  q.complete(active->ticket, res, 30);
  TEST_ASSERT_TRUE(q.take(tickets[0], res) == modbus_rtu::TakeResult::Done);
  double v = 0;
  TEST_ASSERT_TRUE(decode_read(g_cfg.ch[0], res.response, v));
  TEST_ASSERT_TRUE(v == 4.5);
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
void test_fill_matches_write()
{
  TEST_ASSERT_TRUE(parse_one(kChannel).error == ConfigError::Ok);
  JsonDocument scratch;
  char text[2048];
  const std::size_t n = write_config(g_cfg, kBoard, scratch, text, sizeof text);
  TEST_ASSERT_TRUE(n > 0);
  JsonDocument filled;
  TEST_ASSERT_TRUE(fill_config(g_cfg, kBoard, filled));
  char again[2048];
  TEST_ASSERT_EQUAL_UINT(n, serializeJson(filled, again, sizeof again));
  TEST_ASSERT_EQUAL_STRING(text, again);
  // Out of memory: the fill fails and nothing is written; no room or one byte too little: nothing written.
  NoMemory none;
  JsonDocument empty(&none);
  TEST_ASSERT_FALSE(fill_config(g_cfg, kBoard, empty));
  TEST_ASSERT_EQUAL_UINT(0, write_config(g_cfg, kBoard, empty, text, sizeof text));
  TEST_ASSERT_EQUAL_UINT(0, write_config(g_cfg, kBoard, scratch, text, 0));
  TEST_ASSERT_EQUAL_UINT(0, write_config(g_cfg, kBoard, scratch, text, n));
}

// Transmitter deadline (Z-863 A4-01): wire time from the frame length and baud rate, plus the slack.
void test_tx_wire_time()
{
  modbus_rtu::SerialParams s;
  s.baud = 1200;
  TEST_ASSERT_EQUAL_UINT32(67, modbus_model::tx_wire_ms(s, 8)); // 8 x 10 bits / 1200 = 66.7 ms
  s.parity = modbus_rtu::Parity::Even;
  s.stop = modbus_rtu::StopBits::Two;
  TEST_ASSERT_EQUAL_UINT32(1370, modbus_model::tx_wire_ms(s, 137)); // FC16 of 64 registers, 12 bits per char
  TEST_ASSERT_EQUAL_UINT32(1420, modbus_model::tx_budget_ms(s, 137, 50)); // slack of the firmware (kRs485TxSlackMs)
  TEST_ASSERT_EQUAL_UINT32(1370, modbus_model::tx_budget_ms(s, 137, 0));
  modbus_rtu::SerialParams f;
  f.baud = 9600;
  TEST_ASSERT_EQUAL_UINT32(143, modbus_model::tx_wire_ms(f, 137));
  TEST_ASSERT_EQUAL_UINT32(0, modbus_model::tx_wire_ms(f, 0));
  f.baud = 0;
  TEST_ASSERT_EQUAL_UINT32(0, modbus_model::tx_wire_ms(f, 8));
}

// A frame still within its wire time is never overdue; only strictly after the budget.
void test_tx_overdue_boundary()
{
  modbus_rtu::SerialParams s;
  s.baud = 1200;
  const uint32_t budget = modbus_model::tx_budget_ms(s, 8, 50); // 67 + slack, far above a 50 ms response timeout
  TEST_ASSERT_FALSE(modbus_model::tx_overdue(67, budget));
  TEST_ASSERT_FALSE(modbus_model::tx_overdue(budget - 1, budget));
  TEST_ASSERT_FALSE(modbus_model::tx_overdue(budget, budget));
  TEST_ASSERT_TRUE(modbus_model::tx_overdue(budget + 1, budget));
}

// Runs every test of this file.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_file_round_trip);
  RUN_TEST(test_fill_matches_write);
  RUN_TEST(test_file_defaults);
  RUN_TEST(test_endian_indices);
  RUN_TEST(test_generated_ids);
  RUN_TEST(test_channel_limit);
  RUN_TEST(test_field_errors);
  RUN_TEST(test_file_errors);
  RUN_TEST(test_check_buses);
  RUN_TEST(test_restore_check);
  RUN_TEST(test_work_equal);
  RUN_TEST(test_reg_fits);
  RUN_TEST(test_binding_issue);
  RUN_TEST(test_find_plugin_port);
  RUN_TEST(test_build_read);
  RUN_TEST(test_float_le_be_low_word_first);
  RUN_TEST(test_signed_16);
  RUN_TEST(test_bit_field_and_bits);
  RUN_TEST(test_divisors_and_range);
  RUN_TEST(test_build_write);
  RUN_TEST(test_non_finite_refused);
  RUN_TEST(test_bit_field_write_keeps_bits);
  RUN_TEST(test_errors);
  RUN_TEST(test_no_data_time);
  RUN_TEST(test_no_data_boundary_once);
  RUN_TEST(test_pause);
  RUN_TEST(test_output_policy);
  RUN_TEST(test_write_due);
  RUN_TEST(test_read_due);
  RUN_TEST(test_pick_next);
  RUN_TEST(test_two_channels_mock_bus);
  RUN_TEST(test_tx_wire_time);
  RUN_TEST(test_tx_overdue_boundary);
  RUN_TEST(test_errors_remaining_values);
  return UNITY_END();
}
