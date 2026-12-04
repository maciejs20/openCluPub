// Purpose: host tests of the PCF857x expander plugin model (lib/plugins/plugins_model pcf_model): port word mapping
// with polarity, the written word (inputs high), the INT-gated sampler decision, the board device instance (also a
// TCA9554 with its register writes and configuration check) and the channels part of /plugins/pcf<n>.json.  Run on
// the PC: pio test -e native.
#include <unity.h>

#include <ArduinoJson.h>

#include <cstring>

#include "board_types.h"
#include "bus_config.h"
#include "pcf_model.h"

using namespace board_model;
using namespace plugins;

namespace
{

constexpr const char *kBoard = "test-board";
constexpr uint32_t kRetryMs = 1000;

// Parses `text` into `doc`; fails the test on a JSON syntax error.
void parse(JsonDocument &doc, const char *text)
{
  TEST_ASSERT_TRUE(deserializeJson(doc, text) == DeserializationError::Ok);
}

// Operator expander pcf1 on the board bus with `chip`.
Expander make_expander(I2cChip chip)
{
  Expander e;
  std::snprintf(e.id, sizeof e.id, "pcf1");
  std::snprintf(e.name, sizeof e.name, "Wejścia");
  std::snprintf(e.bus, sizeof e.bus, "board");
  e.chip = chip;
  e.addr = 0x20;
  return e;
}

} // namespace

// Resets nothing: every test builds its own data.
void setUp() {}
// Nothing to clean.
void tearDown() {}

// Channel counts of the chips.
void test_chip_channels()
{
  TEST_ASSERT_EQUAL_UINT8(8, pcf_chip_channels(I2cChip::Pcf8574));
  TEST_ASSERT_EQUAL_UINT8(8, pcf_chip_channels(I2cChip::Pcf8574A));
  TEST_ASSERT_EQUAL_UINT8(16, pcf_chip_channels(I2cChip::Pcf8575));
  TEST_ASSERT_EQUAL_UINT8(0, pcf_chip_channels(I2cChip::Any));
}

// PCF8574 without inversion: the pin level is the channel level.
void test_level_pcf8574_plain()
{
  TEST_ASSERT_TRUE(pcf_level(0x01, 0, false));
  TEST_ASSERT_FALSE(pcf_level(0x01, 1, false));
  TEST_ASSERT_TRUE(pcf_level(0x80, 7, false));
}

// Active low / invert: a low pin is an active channel.
void test_level_inverted()
{
  TEST_ASSERT_FALSE(pcf_level(0x01, 0, true));
  TEST_ASSERT_TRUE(pcf_level(0x01, 1, true));
}

// PCF8575: the second port is bits 8..15.
void test_level_pcf8575_high_port()
{
  TEST_ASSERT_TRUE(pcf_level(0x8000, 15, false));
  TEST_ASSERT_FALSE(pcf_level(0x8000, 15, true));
  TEST_ASSERT_FALSE(pcf_level(0x00FF, 8, false));
}

// The written word keeps every input and unused pin high (quasi-bidirectional port).
void test_write_word_inputs_high()
{
  // p0 output on, p1 output off, the rest inputs or unused.
  TEST_ASSERT_EQUAL_HEX16(0xFD, pcf_write_word(8, 0x03, 0x01, 0x00));
  // No outputs: every pin high.
  TEST_ASSERT_EQUAL_HEX16(0xFF, pcf_write_word(8, 0x00, 0x00, 0x00));
  TEST_ASSERT_EQUAL_HEX16(0xFFFF, pcf_write_word(16, 0x00, 0x00, 0x00));
}

// Inverted outputs: on = pin low; off = pin high.
void test_write_word_inverted_outputs()
{
  TEST_ASSERT_EQUAL_HEX16(0xFE, pcf_write_word(8, 0xFF, 0x01, 0xFF));
  TEST_ASSERT_EQUAL_HEX16(0xFF, pcf_write_word(8, 0xFF, 0x00, 0xFF));
}

// PCF8575 outputs on the second port; bits above a PCF8574 are never written.
void test_write_word_counts()
{
  TEST_ASSERT_EQUAL_HEX16(0x7FFF, pcf_write_word(16, 0x8000, 0x0000, 0x0000));
  TEST_ASSERT_EQUAL_HEX16(0x00FF, pcf_write_word(8, 0x0100, 0x0100, 0x0000));
}

// INT pin: high with a word = reuse (no I2C), low = read; without a word always read.
void test_sample_int_gated()
{
  TEST_ASSERT_EQUAL(PcfSampleAction::Reuse, pcf_sample_action(true, false, true, false, 100, 0, kRetryMs));
  TEST_ASSERT_EQUAL(PcfSampleAction::Read, pcf_sample_action(true, true, true, false, 100, 0, kRetryMs));
  TEST_ASSERT_EQUAL(PcfSampleAction::Read, pcf_sample_action(true, false, false, false, 100, 0, kRetryMs));
}

// Without an INT pin every step reads.
void test_sample_no_int()
{
  TEST_ASSERT_EQUAL(PcfSampleAction::Read, pcf_sample_action(false, false, true, false, 100, 0, kRetryMs));
}

// A failed chip is read again only after the retry time (boundary: 999 / 1000 ms); before it the last word stays.
void test_sample_retry_after_failure()
{
  TEST_ASSERT_EQUAL(PcfSampleAction::Reuse, pcf_sample_action(false, false, true, true, 1999, 1000, kRetryMs));
  TEST_ASSERT_EQUAL(PcfSampleAction::Read, pcf_sample_action(false, false, true, true, 2000, 1000, kRetryMs));
  TEST_ASSERT_EQUAL(PcfSampleAction::Skip, pcf_sample_action(true, true, false, true, 1500, 1000, kRetryMs));
  TEST_ASSERT_TRUE(pcf_retry_due(5, 0xFFFFFC17u, kRetryMs)); // wraps: 1006 ms later
}

// Board device: inputs, active low, numbered from 1 with its prefix, on the board bus.
void test_builtin_inputs()
{
  const BoardDevice dev{"din", "Wejścia", DeviceKind::Pcf8574, 0x22, true, true, 16, "di", 8};
  PcfInstance inst;
  TEST_ASSERT_TRUE(pcf_builtin_instance(dev, inst));
  TEST_ASSERT_EQUAL_STRING("din", inst.id);
  TEST_ASSERT_TRUE(inst.builtin);
  TEST_ASSERT_EQUAL_UINT8(8, inst.count);
  TEST_ASSERT_EQUAL_HEX16(0xFF, inst.in_mask);
  TEST_ASSERT_EQUAL_HEX16(0x00, inst.out_mask);
  TEST_ASSERT_EQUAL_HEX16(0xFF, inst.invert_mask);
  TEST_ASSERT_EQUAL_UINT8(16, inst.int_gpio);
  TEST_ASSERT_EQUAL_STRING("board", inst.bus);
  char id[kPcfChannelIdMax + 1] = {};
  pcf_channel_id(inst, 0, id, sizeof id);
  TEST_ASSERT_EQUAL_STRING("di1", id);
  pcf_channel_id(inst, 7, id, sizeof id);
  TEST_ASSERT_EQUAL_STRING("di8", id);
  TEST_ASSERT_EQUAL_INT(0, pcf_channel_of(inst, "di1"));
  TEST_ASSERT_EQUAL_INT(7, pcf_channel_of(inst, "di8"));
  TEST_ASSERT_EQUAL_INT(-1, pcf_channel_of(inst, "di0"));
  TEST_ASSERT_EQUAL_INT(-1, pcf_channel_of(inst, "di9"));
}

// Board device: outputs, not inverted; MCP23017 is not a PCF857x instance.
void test_builtin_outputs_and_mcp()
{
  const BoardDevice rel{"rel", "Przekaźniki", DeviceKind::Pcf8574, 0x24, false, false, 0xFF, "k", 8};
  PcfInstance inst;
  TEST_ASSERT_TRUE(pcf_builtin_instance(rel, inst));
  TEST_ASSERT_EQUAL_HEX16(0x00, inst.in_mask);
  TEST_ASSERT_EQUAL_HEX16(0xFF, inst.out_mask);
  TEST_ASSERT_EQUAL_HEX16(0x00, inst.invert_mask);
  TEST_ASSERT_EQUAL_INT(0, pcf_channel_of(inst, "k1"));
  const BoardDevice mcp{"mcp", "MCP", DeviceKind::Mcp23017, 0x20, true, false, 0xFF, "m", 16};
  TEST_ASSERT_FALSE(pcf_builtin_instance(mcp, inst));
}

// Board device TCA9554 (the Waveshare ESP32-S3-POE-ETH-8DI-8DO outputs DO1-DO8): an output instance with register
// addressing, active low, channels do1..do8; a PCF8574 device has no register addressing; a TCA9554 above 8 channels
// is refused.
void test_builtin_tca9554()
{
  BoardDevice dev{"dout", "Wyjścia DO1–DO8 (TCA9554 0x20)", DeviceKind::Tca9554, 0x20, false, true, 0xFF, "do", 8};
  PcfInstance inst;
  TEST_ASSERT_TRUE(pcf_builtin_instance(dev, inst));
  TEST_ASSERT_TRUE(inst.reg_port);
  TEST_ASSERT_EQUAL_HEX16(0xFF, inst.out_mask);
  TEST_ASSERT_EQUAL_HEX16(0xFF, inst.invert_mask);
  TEST_ASSERT_EQUAL_INT(0, pcf_channel_of(inst, "do1"));
  TEST_ASSERT_EQUAL_INT(7, pcf_channel_of(inst, "do8"));
  dev.channels = 9;
  TEST_ASSERT_FALSE(pcf_builtin_instance(dev, inst));
  const BoardDevice rel{"rel", "K", DeviceKind::Pcf8574, 0x24, false, true, 0xFF, "k", 8};
  TEST_ASSERT_TRUE(pcf_builtin_instance(rel, inst));
  TEST_ASSERT_FALSE(inst.reg_port);
}

// Register writes of one output cycle of the TCA9554 instance: the word of pcf_write_word() (DO1 on, active low:
// bit 0 low) into the output register first, then the configuration 0x00 (every line an output).
void test_tca9554_write_cycle()
{
  const BoardDevice dev{"dout", "DO", DeviceKind::Tca9554, 0x20, false, true, 0xFF, "do", 8};
  PcfInstance inst;
  TEST_ASSERT_TRUE(pcf_builtin_instance(dev, inst));
  const uint16_t word = pcf_write_word(inst.count, inst.out_mask, 0x0001, inst.invert_mask);
  board_model::PortWrite w[board_model::kMaxPortWrites] = {};
  TEST_ASSERT_EQUAL_UINT8(2, board_model::port_writes(inst.reg_port, inst.count, word, inst.out_mask, w));
  TEST_ASSERT_EQUAL_HEX8(0x01, w[0].bytes[0]);
  TEST_ASSERT_EQUAL_HEX8(0xFE, w[0].bytes[1]);
  TEST_ASSERT_EQUAL_HEX8(0x03, w[1].bytes[0]);
  TEST_ASSERT_EQUAL_HEX8(0x00, w[1].bytes[1]);
}

// Configuration check due: a register port with outputs at the period (below: not due, at and above: due); never for
// a plain port or a register port without outputs; across the 32-bit wrap of the clock.
void test_config_check_due()
{
  PcfInstance inst;
  inst.reg_port = true;
  inst.out_mask = 0xFF;
  TEST_ASSERT_FALSE(pcf_config_check_due(inst, 1999, 1000, 1000));
  TEST_ASSERT_TRUE(pcf_config_check_due(inst, 2000, 1000, 1000));
  TEST_ASSERT_TRUE(pcf_config_check_due(inst, 2001, 1000, 1000));
  TEST_ASSERT_TRUE(pcf_config_check_due(inst, 500, 0xFFFFFE00u, 1000));
  inst.out_mask = 0;
  TEST_ASSERT_FALSE(pcf_config_check_due(inst, 5000, 1000, 1000));
  inst.out_mask = 0xFF;
  inst.reg_port = false;
  TEST_ASSERT_FALSE(pcf_config_check_due(inst, 5000, 1000, 1000));
}

// Brown-out of the TCA9554: the chip back with every line an input (0xFF) asks for a rewrite and is logged once; the
// next check that still finds it rewrites without a second log line; a check that finds 0x00 clears the state, so the
// next loss is logged again.  A register that keeps its inputs (out_mask 0x0F, 0xF0 expected) matches.
void test_config_verdict_brown_out()
{
  PcfConfigVerdict v = pcf_config_verdict(0xFF, 0x00FF, false);
  TEST_ASSERT_TRUE(v.rewrite);
  TEST_ASSERT_TRUE(v.log);
  TEST_ASSERT_TRUE(v.reported);
  v = pcf_config_verdict(0xFF, 0x00FF, v.reported);
  TEST_ASSERT_TRUE(v.rewrite);
  TEST_ASSERT_FALSE(v.log);
  TEST_ASSERT_TRUE(v.reported);
  v = pcf_config_verdict(0x00, 0x00FF, v.reported);
  TEST_ASSERT_FALSE(v.rewrite);
  TEST_ASSERT_FALSE(v.log);
  TEST_ASSERT_FALSE(v.reported);
  v = pcf_config_verdict(0x7F, 0x00FF, v.reported);
  TEST_ASSERT_TRUE(v.rewrite);
  TEST_ASSERT_TRUE(v.log);
  v = pcf_config_verdict(0xF0, 0x000F, false);
  TEST_ASSERT_FALSE(v.rewrite);
}

// The real KC868-A8 board titles (33 and 36 B UTF-8) fit kPcfNameMax.
void test_titles_fit_kc868_titles()
{
  static constexpr BoardDevice devs[] = {
      {"din", "Wejścia DI1–DI8 (PCF8574 0x22)", DeviceKind::Pcf8574, 0x22, true, true, 16, "di", 8},
      {"rel", "Przekaźniki K1–K8 (PCF8574 0x24)", DeviceKind::Pcf8574, 0x24, false, true, 0xFF, "k", 8},
  };
  static_assert(pcf_titles_fit(devs, 2, kPcfNameMax));
  TEST_ASSERT_TRUE(pcf_titles_fit(devs, 2, kPcfNameMax));
}

// A title of 49 B does not fit 48, one of 48 B does.
void test_titles_fit_rejects_long_title()
{
  const BoardDevice at[] = {{"a", "123456789012345678901234567890123456789012345678", DeviceKind::Pcf8574, 0x20, true,
                             false, 0xFF, "a", 8}};
  const BoardDevice above[] = {{"a", "1234567890123456789012345678901234567890123456789", DeviceKind::Pcf8574, 0x20,
                                true, false, 0xFF, "a", 8}};
  TEST_ASSERT_TRUE(pcf_titles_fit(at, 1, 48));
  TEST_ASSERT_FALSE(pcf_titles_fit(above, 1, 48));
}

// An MCP23017 device is not a PCF857x instance: its title is not checked.
void test_titles_fit_ignores_mcp23017()
{
  const BoardDevice devs[] = {{"mcp", "1234567890123456789012345678901234567890123456789", DeviceKind::Mcp23017, 0x20,
                               true, false, 0xFF, "m", 16}};
  TEST_ASSERT_TRUE(pcf_titles_fit(devs, 1, 48));
}

// A PCF857x device without a title does not fit.
void test_titles_fit_null_title()
{
  const BoardDevice devs[] = {{"a", nullptr, DeviceKind::Pcf8574, 0x20, true, false, 0xFF, "a", 8}};
  TEST_ASSERT_FALSE(pcf_titles_fit(devs, 1, 48));
}

// Operator expander: masks from the channels, ids p0..p7 (p0..p15 for PCF8575).
void test_operator_instance()
{
  Expander e = make_expander(I2cChip::Pcf8575);
  e.channels.ch[0].mode = PcfMode::Din;
  e.channels.ch[1].mode = PcfMode::Dout;
  e.channels.ch[1].invert = true;
  e.channels.ch[15].mode = PcfMode::Din;
  PcfInstance inst;
  pcf_operator_instance(e, inst);
  TEST_ASSERT_EQUAL_STRING("pcf1", inst.id);
  TEST_ASSERT_FALSE(inst.builtin);
  TEST_ASSERT_EQUAL_UINT8(16, inst.count);
  TEST_ASSERT_EQUAL_HEX16(0x8001, inst.in_mask);
  TEST_ASSERT_EQUAL_HEX16(0x0002, inst.out_mask);
  TEST_ASSERT_EQUAL_HEX16(0x0002, inst.invert_mask);
  TEST_ASSERT_EQUAL_INT(15, pcf_channel_of(inst, "p15"));
  TEST_ASSERT_EQUAL_INT(-1, pcf_channel_of(inst, "p16"));
  TEST_ASSERT_EQUAL_INT(-1, pcf_channel_of(inst, "p01"));
}

// Channels of a PCF8574: p8 does not exist; bad mode and invert are refused with the field.
void test_parse_channels_errors()
{
  JsonDocument doc;
  PcfChannels ch;
  parse(doc, R"({"p8":{"mode":"din"}})");
  PcfChannelsResult r = pcf_parse_channels(doc.as<JsonVariantConst>(), 8, ch);
  TEST_ASSERT_FALSE(r.ok);
  TEST_ASSERT_EQUAL_STRING("channels.p8", r.field);
  parse(doc, R"({"p0":{"mode":"ain"}})");
  r = pcf_parse_channels(doc.as<JsonVariantConst>(), 8, ch);
  TEST_ASSERT_EQUAL_STRING("channels.p0.mode", r.field);
  parse(doc, R"({"p0":{"mode":"din","invert":1}})");
  r = pcf_parse_channels(doc.as<JsonVariantConst>(), 8, ch);
  TEST_ASSERT_EQUAL_STRING("channels.p0.invert", r.field);
}

// Missing "channels" = every channel off; a channel left out is off.
void test_parse_channels_defaults()
{
  JsonDocument doc;
  PcfChannels ch;
  ch.ch[3].mode = PcfMode::Dout;
  TEST_ASSERT_TRUE(pcf_parse_channels(JsonVariantConst(), 8, ch).ok);
  TEST_ASSERT_EQUAL(PcfMode::Off, ch.ch[3].mode);
  parse(doc, R"({"p2":{"mode":"dout","invert":true}})");
  TEST_ASSERT_TRUE(pcf_parse_channels(doc.as<JsonVariantConst>(), 8, ch).ok);
  TEST_ASSERT_EQUAL(PcfMode::Off, ch.ch[0].mode);
  TEST_ASSERT_EQUAL(PcfMode::Dout, ch.ch[2].mode);
  TEST_ASSERT_TRUE(ch.ch[2].invert);
}

// Expander file: written with bus fields and channels, parsed from scratch into the same entry.
void test_file_round_trip()
{
  BusesConfig cfg;
  Expander e = make_expander(I2cChip::Pcf8574);
  e.channels.ch[0].mode = PcfMode::Din;
  e.channels.ch[7].mode = PcfMode::Dout;
  e.channels.ch[7].invert = true;
  JsonDocument scratch;
  char text[1024] = {};
  TEST_ASSERT_TRUE(write_expander_file(e, kBoard, scratch, text, sizeof text) > 0);
  JsonDocument doc;
  parse(doc, text);
  Expander back;
  TEST_ASSERT_EQUAL(BusError::Ok, parse_expander_file(doc.as<JsonVariantConst>(), kBoard, "pcf1", cfg, back).error);
  TEST_ASSERT_TRUE(pcf_channels_equal(e.channels, back.channels));
  TEST_ASSERT_EQUAL_UINT8(0x20, back.addr);
  TEST_ASSERT_EQUAL_STRING("Wejścia", back.name);
}

// The "expanders" list of PUT /api/board/buses carries no channels: each position keeps its saved channels (cut to
// the new chip), a new position starts off.
void test_buses_body_keeps_channels()
{
  BusesConfig cfg;
  cfg.expander_count = 1;
  cfg.expanders[0] = make_expander(I2cChip::Pcf8575);
  cfg.expanders[0].channels.ch[1].mode = PcfMode::Dout;
  cfg.expanders[0].channels.ch[12].mode = PcfMode::Din;
  JsonDocument doc;
  parse(doc, R"({"expanders":[{"name":"A","chip":"pcf8574","bus":"board","addr":33,"int":null},
                              {"name":"B","chip":"pcf8574","bus":"board","addr":34,"int":null}]})");
  TEST_ASSERT_EQUAL(BusError::Ok, parse_buses_body(doc.as<JsonVariantConst>(), cfg).error);
  TEST_ASSERT_EQUAL(PcfMode::Dout, cfg.expanders[0].channels.ch[1].mode);
  TEST_ASSERT_EQUAL(PcfMode::Off, cfg.expanders[0].channels.ch[12].mode);
  TEST_ASSERT_EQUAL(PcfMode::Off, cfg.expanders[1].channels.ch[1].mode);
}

// A changed channel makes the entry different (the file is written again).
void test_entry_equal_sees_channels()
{
  BusesConfig a;
  a.expander_count = 1;
  a.expanders[0] = make_expander(I2cChip::Pcf8574);
  BusesConfig b = a;
  TEST_ASSERT_TRUE(expander_entry_equal(a, b, 0));
  b.expanders[0].channels.ch[0].invert = true;
  TEST_ASSERT_FALSE(expander_entry_equal(a, b, 0));
}

// Deep-sleep wake with the latch read: outputs keep the latch (inverted to logical levels), nothing written.
void test_output_start_after_sleep_keeps_latch()
{
  const PcfOutputStart st = pcf_output_start(true, true, 0xFE, 0x03, 0x03);
  TEST_ASSERT_FALSE(st.write);
  TEST_ASSERT_EQUAL_HEX16(0x01, st.levels);
}

// Power-on / reset, or a wake whose latch read failed: every output off and written.
void test_output_start_power_on_off()
{
  PcfOutputStart st = pcf_output_start(false, true, 0x00, 0x03, 0x00);
  TEST_ASSERT_TRUE(st.write);
  TEST_ASSERT_EQUAL_HEX16(0x00, st.levels);
  st = pcf_output_start(true, false, 0x00, 0x03, 0x00);
  TEST_ASSERT_TRUE(st.write);
  TEST_ASSERT_EQUAL_HEX16(0x00, st.levels);
}

// API texts of the states.
void test_state_names()
{
  TEST_ASSERT_EQUAL_STRING("ok", pcf_state_name(PcfState::Ok));
  TEST_ASSERT_EQUAL_STRING("no_ack", pcf_state_name(PcfState::NoAck));
  TEST_ASSERT_EQUAL_STRING("pin_conflict", pcf_state_name(PcfState::PinConflict));
  TEST_ASSERT_EQUAL_STRING("addr_conflict", pcf_state_name(PcfState::AddrConflict));
  TEST_ASSERT_EQUAL_STRING("off", pcf_state_name(PcfState::Off));
}

// Runs every test.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_chip_channels);
  RUN_TEST(test_level_pcf8574_plain);
  RUN_TEST(test_level_inverted);
  RUN_TEST(test_level_pcf8575_high_port);
  RUN_TEST(test_write_word_inputs_high);
  RUN_TEST(test_write_word_inverted_outputs);
  RUN_TEST(test_write_word_counts);
  RUN_TEST(test_sample_int_gated);
  RUN_TEST(test_sample_no_int);
  RUN_TEST(test_sample_retry_after_failure);
  RUN_TEST(test_builtin_inputs);
  RUN_TEST(test_builtin_outputs_and_mcp);
  RUN_TEST(test_builtin_tca9554);
  RUN_TEST(test_tca9554_write_cycle);
  RUN_TEST(test_config_check_due);
  RUN_TEST(test_config_verdict_brown_out);
  RUN_TEST(test_titles_fit_kc868_titles);
  RUN_TEST(test_titles_fit_rejects_long_title);
  RUN_TEST(test_titles_fit_ignores_mcp23017);
  RUN_TEST(test_titles_fit_null_title);
  RUN_TEST(test_operator_instance);
  RUN_TEST(test_parse_channels_errors);
  RUN_TEST(test_parse_channels_defaults);
  RUN_TEST(test_file_round_trip);
  RUN_TEST(test_buses_body_keeps_channels);
  RUN_TEST(test_entry_equal_sees_channels);
  RUN_TEST(test_state_names);
  RUN_TEST(test_output_start_after_sleep_keeps_latch);
  RUN_TEST(test_output_start_power_on_off);
  return UNITY_END();
}
