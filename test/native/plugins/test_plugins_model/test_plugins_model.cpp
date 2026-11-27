// Purpose: host tests of the plugin model (lib/plugins/plugins_model), run on the PC: pio test -e native.
// Covers the I2C address owner, the I2C scan list for the log, board types, pin allocation, the resource claims
// (rules 1-11, boot conflicts), the bus files and lists, target parsing, threshold, debounce, edge merging with the
// insert/retry decision, FieldSpec and the instance file.
#include <unity.h>

#include <ArduinoJson.h>

#include <cstdio>
#include <cstring>

#include "board_types.h"
#include "bsp/boards/esp32s3_devkit/board_spec.h"
#include "bsp/boards/waveshare_s3_lcd43/board_spec.h"
#include "bus_config.h"
#include "esp32_config.h"
#include "debounce.h"
#include "din_channel_filter.h"
#include "edge_merge.h"
#include "field_spec.h"
#include "i2c_addr_list.h"
#include "i2c_owner.h"
#include "instance_file.h"
#include "output_policy.h"
#include "channel_binding.h"
#include "pin_clock.h"
#include "plugin_text.h"
#include "plugin_path.h"
#include "resource_alloc.h"
#include "target_parse.h"
#include "threshold.h"

using namespace board_model;
using namespace plugins;

void setUp() {}
void tearDown() {}

// ---------------------------------------------------------------------------
// I2C address owner
// ---------------------------------------------------------------------------

// An address inside a board range belongs to that board chip.
void test_i2c_owner_board_device()
{
  const I2cRange ranges[] = { { 0x20, 0x27, "CH422G" }, { 0x5D, 0x5D, "GT911" } };
  const I2cOwner own = i2c_address_owner(0x23, ranges, 2);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(I2cOwnerKind::Board), static_cast<int>(own.kind));
  TEST_ASSERT_EQUAL_STRING("CH422G", own.name);
}

// The last address of a range still belongs to the board device.
void test_i2c_owner_exact_boundary_last()
{
  const I2cRange ranges[] = { { 0x20, 0x27, "CH422G" } };
  const I2cOwner own = i2c_address_owner(0x27, ranges, 1);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(I2cOwnerKind::Board), static_cast<int>(own.kind));
}

// The first address of a range belongs to the board device.
void test_i2c_owner_exact_boundary_first()
{
  const I2cRange ranges[] = { { 0x20, 0x27, "CH422G" } };
  const I2cOwner own = i2c_address_owner(0x20, ranges, 1);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(I2cOwnerKind::Board), static_cast<int>(own.kind));
}

// An address just past the range has no owner.
void test_i2c_owner_just_outside_range()
{
  const I2cRange ranges[] = { { 0x20, 0x27, "CH422G" } };
  const I2cOwner own = i2c_address_owner(0x28, ranges, 1);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(I2cOwnerKind::Unknown), static_cast<int>(own.kind));
}

// An address outside every range is Unknown and has no name.
void test_i2c_owner_unknown()
{
  const I2cRange ranges[] = { { 0x20, 0x27, "CH422G" } };
  const I2cOwner own = i2c_address_owner(0x48, ranges, 1);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(I2cOwnerKind::Unknown), static_cast<int>(own.kind));
  TEST_ASSERT_NULL(own.name);
}

// A plugin range takes precedence over a board range.
void test_i2c_owner_plugin_wins_over_board()
{
  const I2cRange board_ranges[] = { { 0x20, 0x27, "CH422G" } };
  const I2cRange plugin_ranges[] = { { 0x20, 0x20, "pcf1" } };
  const I2cOwner own = i2c_address_owner(0x20, board_ranges, 1, plugin_ranges, 1);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(I2cOwnerKind::Plugin), static_cast<int>(own.kind));
  TEST_ASSERT_EQUAL_STRING("pcf1", own.name);
}

// Without any ranges the owner is Unknown.
void test_i2c_owner_no_ranges()
{
  const I2cOwner own = i2c_address_owner(0x48, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(I2cOwnerKind::Unknown), static_cast<int>(own.kind));
}

// ---------------------------------------------------------------------------
// I2C scan list for the log
// ---------------------------------------------------------------------------

// Sets bit `addr` in an address map.
static void set_addr(uint8_t *found, unsigned addr)
{
  found[addr / 8] = static_cast<uint8_t>(found[addr / 8] | (1u << (addr % 8)));
}

// Two addresses give the exact text and the cursor ends past the range.
void test_i2c_addr_chunk_exact_text()
{
  uint8_t found[16] = {};
  set_addr(found, 0x20);
  set_addr(found, 0x5D);
  unsigned next = 0x08;
  char out[64];
  TEST_ASSERT_EQUAL_UINT(2, format_i2c_addr_chunk(found, next, 0x77, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING(" 0x20 0x5D", out);
  TEST_ASSERT_EQUAL_UINT(0x78, next);
  TEST_ASSERT_EQUAL_UINT(2, count_i2c_addrs(found, 0x08, 0x77));
}

// An empty map writes nothing.
void test_i2c_addr_chunk_empty()
{
  uint8_t found[16] = {};
  unsigned next = 0x08;
  char out[16];
  TEST_ASSERT_EQUAL_UINT(0, format_i2c_addr_chunk(found, next, 0x77, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_EQUAL_UINT(0, count_i2c_addrs(found, 0x08, 0x77));
}

// cap = 3 items + NUL holds exactly 3; one byte less holds 2 and leaves the cursor on the third.
void test_i2c_addr_chunk_capacity_boundary()
{
  uint8_t found[16] = {};
  set_addr(found, 0x10);
  set_addr(found, 0x11);
  set_addr(found, 0x12);
  unsigned next = 0x08;
  char out[32];
  TEST_ASSERT_EQUAL_UINT(3, format_i2c_addr_chunk(found, next, 0x77, out, 3 * kI2cAddrItemChars + 1));
  TEST_ASSERT_EQUAL_STRING(" 0x10 0x11 0x12", out);
  next = 0x08;
  TEST_ASSERT_EQUAL_UINT(2, format_i2c_addr_chunk(found, next, 0x77, out, 3 * kI2cAddrItemChars));
  TEST_ASSERT_EQUAL_STRING(" 0x10 0x11", out);
  TEST_ASSERT_EQUAL_UINT(0x12, next);
}

// All 112 addresses 0x08..0x77 come out in chunks that each fit, none lost or repeated.
void test_i2c_addr_chunk_full_bus_split()
{
  uint8_t found[16] = {};
  for (unsigned a = 0x08; a <= 0x77; ++a)
  {
    set_addr(found, a);
  }
  constexpr std::size_t kCap = 151;
  unsigned next = 0x08;
  char out[kCap];
  std::size_t total = 0;
  std::size_t chunks = 0;
  while (next <= 0x77)
  {
    const std::size_t n = format_i2c_addr_chunk(found, next, 0x77, out, kCap);
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_TRUE(std::strlen(out) < kCap);
    total += n;
    ++chunks;
  }
  TEST_ASSERT_EQUAL_UINT(112, total);
  TEST_ASSERT_EQUAL_UINT(4, chunks); // 30 items per chunk
  TEST_ASSERT_EQUAL_UINT(112, count_i2c_addrs(found, 0x08, 0x77));
}

// ---------------------------------------------------------------------------
// Board types
// ---------------------------------------------------------------------------

// Role::None is 0, so a zeroed pin table means no role.
void test_board_types_role_none_is_zero()
{
  TEST_ASSERT_EQUAL_INT(0, static_cast<int>(Role::None));
}

// The capability flags are distinct and do not overlap.
void test_board_types_cap_constants()
{
  TEST_ASSERT_NOT_EQUAL(kCapNone, kCapDin);
  TEST_ASSERT_NOT_EQUAL(kCapDin, kCapDout);
  TEST_ASSERT_NOT_EQUAL(kCapDout, kCapAin);
  TEST_ASSERT_NOT_EQUAL(kCapAin, kCapOneWire);
  TEST_ASSERT_EQUAL(0, kCapDin & kCapDout);
  TEST_ASSERT_EQUAL(0, kCapDout & kCapAin);
  TEST_ASSERT_EQUAL(0, kCapAin & kCapOneWire);
}

// BoardPin stays small enough for the constant pin tables.
void test_board_types_pin_struct_size()
{
  // BoardPin holds two pointers (connector, reason) plus the gpio/role/caps/strapping fields.
  // On 64-bit: 2 x 8 B (pointers) + 4 B (gpio, role, caps, strapping) + padding = 24 B.
  TEST_ASSERT_LESS_OR_EQUAL(32u, sizeof(BoardPin));
}

// ---------------------------------------------------------------------------
// Pin allocation
// ---------------------------------------------------------------------------

// Test table with a few pins.
static const BoardPin kTestPins[] = {
  { 0,  Role::LcdData,  kCapNone, true,  "",         "ekran" },  // has a role, strapping
  { 6,  Role::None,     kCapDin | kCapDout | kCapAin | kCapOneWire, false, "Sensor", "" }, // free, multi-function
  { 11, Role::SdSpi,    kCapNone, false, "microSD",  "microSD MOSI" }, // board function
  { 46, Role::LcdHsync, kCapNone, true,  "",         "HSYNC; strapping" }, // role + strapping
};
static constexpr uint8_t kTestPinCount = 4;

// Test board function owning GPIO 11: mode 0 = "gpio" (pin free, digital in/out), mode 1 = "sd".
static const char *const kTestSdModes[] = {"gpio", "sd"};
static const uint8_t kTestSdPins[] = {11};
static const BoardFunction kTestFns[] = {
  {"sd", "microSD", kTestSdModes, 2, kTestSdPins, 1, kCapDin | kCapDout, ""},
};
static constexpr uint8_t kTestFnCount = 1;
static const uint8_t kModeGpio[] = {0};
static const uint8_t kModeSd[] = {1};

// check_pin_alloc with the test table and the test function in mode "gpio".
static PinAllocError alloc(uint8_t gpio, ChannelMode mode, const uint8_t *fn_modes = kModeGpio)
{
  return check_pin_alloc(gpio, mode, kTestPins, kTestPinCount, kTestFns, kTestFnCount, fn_modes);
}

// A pin that already has a board role is rejected.
void test_pin_alloc_with_role_rejected()
{
  // GPIO 0 has the LcdData role - it must be rejected.
  const PinAllocError err = alloc(0, ChannelMode::DigitalIn);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::HasRole), static_cast<int>(err));
}

// A pin missing from the table is rejected.
void test_pin_alloc_not_in_table_rejected()
{
  // GPIO 99 is not in the table.
  const PinAllocError err = alloc(99, ChannelMode::DigitalIn);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::NotInTable), static_cast<int>(err));
}

// A free pin with the DIN capability is accepted as a digital input.
void test_pin_alloc_free_pin_din_ok()
{
  // GPIO 6 is free and has kCapDin.
  const PinAllocError err = alloc(6, ChannelMode::DigitalIn);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::Ok), static_cast<int>(err));
}

// A free pin with the AIN capability is accepted as an analog input.
void test_pin_alloc_free_pin_adc_ok()
{
  // GPIO 6 is free and has kCapAin.
  const PinAllocError err = alloc(6, ChannelMode::AnalogIn);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::Ok), static_cast<int>(err));
}

// A pin of a board function is free while that function is switched to gpio mode.
void test_pin_alloc_sd_pin_in_gpio_mode_ok()
{
  // GPIO 11 (SdSpi) in gpio mode is free for a digital input.
  const PinAllocError err = alloc(11, ChannelMode::DigitalIn, kModeGpio);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::Ok), static_cast<int>(err));
}

// A pin of a board function is busy while that function is active.
void test_pin_alloc_sd_pin_in_sd_mode_rejected()
{
  // GPIO 11 (SdSpi) while the sd function is active is unavailable.
  const PinAllocError err = alloc(11, ChannelMode::DigitalIn, kModeSd);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::FunctionBusy), static_cast<int>(err));
}

// A pin without the AIN capability is refused as an analog input.
void test_pin_alloc_sd_pin_adc_rejected()
{
  // GPIO 11 (SdSpi) has no ADC - refused in gpio mode.
  const PinAllocError err = alloc(11, ChannelMode::AnalogIn, kModeGpio);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::CapsMismatch), static_cast<int>(err));
}

// A strapping pin is refused as an output.
void test_pin_alloc_strapping_as_output_rejected()
{
  // A free pin with strapping=true used as DigitalOut gives Strapping.
  // The test table has no such pin, so a local table is used.
  const BoardPin pins[] = {
    { 5, Role::None, kCapDin | kCapDout, true, "", "strapping" },
  };
  const PinAllocError err = check_pin_alloc(5, ChannelMode::DigitalOut, pins, 1, nullptr, 0, nullptr);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::Strapping), static_cast<int>(err));
}

// A free pin with the 1-Wire capability is accepted as a 1-Wire bus.
void test_pin_alloc_onewire_on_capable_pin_ok()
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::Ok), static_cast<int>(alloc(6, ChannelMode::OneWire)));
}

// A board function pin in mode "gpio" has no 1-Wire capability: refused.
void test_pin_alloc_onewire_without_cap_rejected()
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::CapsMismatch),
                        static_cast<int>(alloc(11, ChannelMode::OneWire, kModeGpio)));
}

// A boot pin is never a 1-Wire bus (the bus pulls the line low).
void test_pin_alloc_onewire_on_strapping_rejected()
{
  const BoardPin pins[] = {
    { 5, Role::None, kCapDin | kCapOneWire, true, "", "strapping" },
  };
  const PinAllocError err = check_pin_alloc(5, ChannelMode::OneWire, pins, 1, nullptr, 0, nullptr);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::Strapping), static_cast<int>(err));
}

// A strapping pin is accepted as an input.
void test_pin_alloc_strapping_as_input_ok()
{
  // A boot pin as an input: allowed with a warning in the web UI, not rejected.
  const BoardPin pins[] = {
    { 5, Role::None, kCapDin | kCapDout, true, "", "strapping" },
  };
  const PinAllocError err = check_pin_alloc(5, ChannelMode::DigitalIn, pins, 1, nullptr, 0, nullptr);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::Ok), static_cast<int>(err));
}

// The capabilities of a function pin in mode "gpio" come from BoardFunction::gpio_caps: another
// gpio_caps changes the result for the same pin.
void test_pin_alloc_function_pin_uses_gpio_caps()
{
  const BoardFunction din_only[] = {
    {"sd", "microSD", kTestSdModes, 2, kTestSdPins, 1, kCapDin, ""},
  };
  const BoardFunction with_adc[] = {
    {"sd", "microSD", kTestSdModes, 2, kTestSdPins, 1, kCapDin | kCapAin, ""},
  };
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::Ok),
                        static_cast<int>(alloc(11, ChannelMode::DigitalOut)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::CapsMismatch),
                        static_cast<int>(check_pin_alloc(11, ChannelMode::DigitalOut, kTestPins, kTestPinCount,
                                                         din_only, 1, kModeGpio)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::Ok),
                        static_cast<int>(check_pin_alloc(11, ChannelMode::AnalogIn, kTestPins, kTestPinCount,
                                                         with_adc, 1, kModeGpio)));
}

// "gpio" is found by name: a function whose "gpio" mode is the second one frees its pins only in
// that mode.
void test_pin_alloc_gpio_mode_found_by_name()
{
  const char *const modes[] = {"sd", "gpio"};
  const BoardFunction fns[] = {
    {"sd", "microSD", modes, 2, kTestSdPins, 1, kCapDin | kCapDout, ""},
  };
  const uint8_t first[] = {0};
  const uint8_t second[] = {1};
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::FunctionBusy),
                        static_cast<int>(check_pin_alloc(11, ChannelMode::DigitalIn, kTestPins, kTestPinCount, fns,
                                                         1, first)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::Ok),
                        static_cast<int>(check_pin_alloc(11, ChannelMode::DigitalIn, kTestPins, kTestPinCount, fns,
                                                         1, second)));
}

// A mode index outside the function's modes, or no mode list at all, keeps the pin busy.
void test_pin_alloc_function_mode_out_of_range_busy()
{
  const uint8_t bad[] = {2};
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::FunctionBusy),
                        static_cast<int>(alloc(11, ChannelMode::DigitalIn, bad)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::FunctionBusy),
                        static_cast<int>(alloc(11, ChannelMode::DigitalIn, nullptr)));
}

// A pin with the SdSpi role that no board function lists is a plain role pin: never free.
void test_pin_alloc_role_pin_without_function_rejected()
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::HasRole),
                        static_cast<int>(check_pin_alloc(11, ChannelMode::DigitalIn, kTestPins, kTestPinCount,
                                                         nullptr, 0, nullptr)));
}

// function_mode_is_gpio compares the mode name and checks the index range.
void test_pin_alloc_function_mode_is_gpio()
{
  TEST_ASSERT_TRUE(function_mode_is_gpio(kTestFns[0], 0));
  TEST_ASSERT_FALSE(function_mode_is_gpio(kTestFns[0], 1));
  TEST_ASSERT_FALSE(function_mode_is_gpio(kTestFns[0], 2));
}

// ---------------------------------------------------------------------------
// Target parsing
// ---------------------------------------------------------------------------

// A well-formed target splits into its plugin and channel parts.
void test_target_parse_ok()
{
  TargetParts p;
  const TargetParseError err = parse_target("esp32/gpio6", p);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TargetParseError::Ok), static_cast<int>(err));
  TEST_ASSERT_EQUAL_STRING("esp32", p.plugin);
  TEST_ASSERT_EQUAL_STRING("gpio6", p.channel);
}

// An empty target is reported as Empty (an unwired channel).
void test_target_parse_empty_is_ok()
{
  TargetParts p;
  const TargetParseError err = parse_target("", p);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TargetParseError::Empty), static_cast<int>(err));
}

// A target without a slash is refused.
void test_target_parse_no_slash()
{
  TargetParts p;
  const TargetParseError err = parse_target("esp32gpio6", p);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TargetParseError::NoSlash), static_cast<int>(err));
}

// A target with a character outside the allowed set is refused.
void test_target_parse_bad_char()
{
  TargetParts p;
  const TargetParseError err = parse_target("esp32/GPIO6", p); // upper-case letter
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TargetParseError::BadChar), static_cast<int>(err));
}

// A target longer than the total limit is refused.
void test_target_parse_too_long_total()
{
  // 34 characters in total = kTargetMax+1 -> TooLong.
  TargetParts p;
  const TargetParseError err = parse_target("aaaaaaaaaaaaaaaa/bbbbbbbbbbbbbbbbb", p); // 34 characters
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TargetParseError::TooLong), static_cast<int>(err));
}

// A plugin or channel part over its own limit is refused.
void test_target_parse_part_too_long()
{
  // Channel of 17 characters with a 1-character plugin: total 19 < 33, but channel > 16.
  TargetParts p;
  const TargetParseError err = parse_target("a/bbbbbbbbbbbbbbbbb", p); // 17-character channel
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TargetParseError::PartTooLong), static_cast<int>(err));
}

// An empty plugin part is refused.
void test_target_parse_part_empty()
{
  TargetParts p;
  const TargetParseError err = parse_target("/gpio6", p); // empty plugin
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TargetParseError::PartEmpty), static_cast<int>(err));
}

// A target of exactly the maximum length is accepted.
void test_target_parse_max_length_ok()
{
  // 16+1+16 = 33 characters = kTargetMax
  TargetParts p;
  const TargetParseError err = parse_target("aaaaaaaaaaaaaaaa/bbbbbbbbbbbbbbbb", p);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TargetParseError::Ok), static_cast<int>(err));
  TEST_ASSERT_EQUAL(16u, strlen(p.plugin));
  TEST_ASSERT_EQUAL(16u, strlen(p.channel));
}

// ---------------------------------------------------------------------------
// Threshold with hysteresis
// ---------------------------------------------------------------------------

// A value above high turns the output on and reports the change.
void test_threshold_value_above_high()
{
  ThresholdState s;
  const bool changed = threshold_update(s, 80, 30, 70); // high=70, above high -> 1
  TEST_ASSERT_TRUE(changed);
  TEST_ASSERT_TRUE(s.output);
}

// A value below the low limit switches the output off.
void test_threshold_value_below_low()
{
  ThresholdState s;
  s.output = true;
  const bool changed = threshold_update(s, 20, 30, 70); // low=30, below low -> 0
  TEST_ASSERT_TRUE(changed);
  TEST_ASSERT_FALSE(s.output);
}

// A value inside the hysteresis zone leaves the output as it was.
void test_threshold_hysteresis_zone_no_change()
{
  ThresholdState s;
  s.output = false;
  const bool changed = threshold_update(s, 50, 30, 70); // inside the hysteresis zone
  TEST_ASSERT_FALSE(changed);
  TEST_ASSERT_FALSE(s.output);
}

// The output keeps its state through the hysteresis zone.
void test_threshold_hysteresis_sticky()
{
  ThresholdState s;
  // Input = 1 (above high).
  threshold_update(s, 80, 30, 70);
  TEST_ASSERT_TRUE(s.output);
  // The value drops into the hysteresis zone - the output stays 1.
  threshold_update(s, 50, 30, 70);
  TEST_ASSERT_TRUE(s.output);
  // It falls below low - now the output = 0.
  threshold_update(s, 10, 30, 70);
  TEST_ASSERT_FALSE(s.output);
}

// ---------------------------------------------------------------------------
// Input event merging
// ---------------------------------------------------------------------------

// The first edge marks the merge state pending with one edge.
void test_edge_merge_first_event()
{
  EdgeMergeState s;
  const bool changed = edge_merge_update(s, true);
  TEST_ASSERT_TRUE(changed);
  TEST_ASSERT_TRUE(s.pending);
  TEST_ASSERT_EQUAL(1, s.edges);
}

// The same value again does not count as an edge.
void test_edge_merge_same_value_no_edge()
{
  EdgeMergeState s;
  edge_merge_update(s, true);
  const bool changed = edge_merge_update(s, true); // the same value
  TEST_ASSERT_FALSE(changed);
  TEST_ASSERT_EQUAL(1, s.edges); // no new edge
}

// Every change of value counts one edge and the last value wins.
void test_edge_merge_counts_edges()
{
  EdgeMergeState s;
  edge_merge_update(s, true);
  edge_merge_update(s, false);
  edge_merge_update(s, true);
  TEST_ASSERT_EQUAL(3, s.edges);
  TEST_ASSERT_TRUE(s.value);
}

// Taking the event returns value and edge count and clears the state.
void test_edge_merge_take_clears()
{
  EdgeMergeState s;
  edge_merge_update(s, true);
  bool v = false;
  uint8_t edges = 0;
  const bool ok = edge_merge_take(s, v, edges);
  TEST_ASSERT_TRUE(ok);
  TEST_ASSERT_TRUE(v);
  TEST_ASSERT_EQUAL(1, edges);
  TEST_ASSERT_FALSE(s.pending);
}

// Taking from an empty state returns false.
void test_edge_merge_take_when_empty()
{
  EdgeMergeState s;
  bool v = false;
  uint8_t edges = 0;
  const bool ok = edge_merge_take(s, v, edges);
  TEST_ASSERT_FALSE(ok);
}


// Test double for the queue: records every offer and accepts or refuses on demand.
struct FakeQueue
{
  bool accept = true;
  int offers = 0;
  int accepted = 0;
  bool last_value = false;
  uint8_t last_edges = 0;
};

// EdgePostFn implementation backed by FakeQueue.
static bool fake_post(void *context, bool value, uint8_t edges)
{
  FakeQueue *q = static_cast<FakeQueue *>(context);
  ++q->offers;
  if (!q->accept)
  {
    return false;
  }
  ++q->accepted;
  q->last_value = value;
  q->last_edges = edges;
  return true;
}

// A change with room in the queue is inserted at once and the state is cleared.
void test_edge_submit_posts_and_clears()
{
  EdgeMergeState s;
  FakeQueue q;
  const EdgeSubmit r = edge_submit(s, true, true, &fake_post, &q);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(EdgeSubmit::Posted), static_cast<int>(r));
  TEST_ASSERT_EQUAL(1, q.accepted);
  TEST_ASSERT_TRUE(q.last_value);
  TEST_ASSERT_EQUAL(1, q.last_edges);
  TEST_ASSERT_FALSE(s.pending);
}

// Without a change and without a pending event nothing is offered.
void test_edge_submit_idle_without_pending()
{
  EdgeMergeState s;
  FakeQueue q;
  const EdgeSubmit r = edge_submit(s, false, false, &fake_post, &q);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(EdgeSubmit::Idle), static_cast<int>(r));
  TEST_ASSERT_EQUAL(0, q.offers);
}

// A refused insert keeps the event pending instead of dropping it.
void test_edge_submit_failed_insert_is_retained()
{
  EdgeMergeState s;
  FakeQueue q;
  q.accept = false;
  const EdgeSubmit r = edge_submit(s, true, true, &fake_post, &q);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(EdgeSubmit::Retained), static_cast<int>(r));
  TEST_ASSERT_TRUE(s.pending);
  TEST_ASSERT_TRUE(s.value);
  TEST_ASSERT_EQUAL(1, s.edges);
}

// The retained event is offered again on the next loop, without a new change.
void test_edge_submit_retries_on_next_call()
{
  EdgeMergeState s;
  FakeQueue q;
  q.accept = false;
  edge_submit(s, true, true, &fake_post, &q);
  q.accept = true;
  const EdgeSubmit r = edge_submit(s, false, true, &fake_post, &q);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(EdgeSubmit::Posted), static_cast<int>(r));
  TEST_ASSERT_EQUAL(1, q.accepted);
  TEST_ASSERT_EQUAL(2, q.offers);
  TEST_ASSERT_FALSE(s.pending);
}

// Changes made while the queue is full merge into the retained event: last value, edge count.
void test_edge_submit_merges_while_retained()
{
  EdgeMergeState s;
  FakeQueue q;
  q.accept = false;
  edge_submit(s, true, true, &fake_post, &q);   // press
  edge_submit(s, true, false, &fake_post, &q);  // release
  edge_submit(s, true, true, &fake_post, &q);   // press again
  TEST_ASSERT_EQUAL(3, s.edges);
  TEST_ASSERT_TRUE(s.value);
  q.accept = true;
  edge_submit(s, false, true, &fake_post, &q);
  TEST_ASSERT_EQUAL(1, q.accepted);
  TEST_ASSERT_TRUE(q.last_value);
  TEST_ASSERT_EQUAL(3, q.last_edges);
}

// A full press (down and up) that arrives while the queue is full is not lost:
// the retained event carries two edges and the final value 0.
void test_edge_submit_short_press_survives_full_queue()
{
  EdgeMergeState s;
  FakeQueue q;
  q.accept = false;
  edge_submit(s, true, true, &fake_post, &q);
  edge_submit(s, true, false, &fake_post, &q);
  q.accept = true;
  const EdgeSubmit r = edge_submit(s, false, false, &fake_post, &q);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(EdgeSubmit::Posted), static_cast<int>(r));
  TEST_ASSERT_FALSE(q.last_value);
  TEST_ASSERT_EQUAL(2, q.last_edges);
}

// After a successful insert the next change starts a fresh event with one edge.
void test_edge_submit_new_event_after_post()
{
  EdgeMergeState s;
  FakeQueue q;
  edge_submit(s, true, true, &fake_post, &q);
  edge_submit(s, true, false, &fake_post, &q);
  TEST_ASSERT_EQUAL(2, q.accepted);
  TEST_ASSERT_FALSE(q.last_value);
  TEST_ASSERT_EQUAL(1, q.last_edges);
}

// ---------------------------------------------------------------------------
// Debounce
// ---------------------------------------------------------------------------

// A stable signal is confirmed exactly after stable_ms, not before.
void test_debounce_confirms_after_stable_ms()
{
  DebounceState s;
  // Signal = true from ms=0; confirmed after 50 ms.
  debounce_update(s, true, 0, 50);
  TEST_ASSERT_FALSE(s.confirmed); // not yet
  const bool changed = debounce_update(s, true, 50, 50); // exactly after 50 ms
  TEST_ASSERT_TRUE(changed);
  TEST_ASSERT_TRUE(s.confirmed);
}

// Module type → filter kind: IO8 and MINI; any other type and nullptr have no module filter.
void test_din_filter_kind_by_type()
{
  din_module_filter::FilterKind kind = din_module_filter::FilterKind::Io8;
  TEST_ASSERT_TRUE(plugins::din_filter_kind("DIGITAL_INPUT_MINI_FM", kind));
  TEST_ASSERT_TRUE(kind == din_module_filter::FilterKind::DigitalInFm);
  TEST_ASSERT_TRUE(plugins::din_filter_kind("IO_MODULE_DIN_8", kind));
  TEST_ASSERT_TRUE(kind == din_module_filter::FilterKind::Io8);
  TEST_ASSERT_FALSE(plugins::din_filter_kind("SMART_PANEL_FM_4", kind));
  TEST_ASSERT_FALSE(plugins::din_filter_kind(nullptr, kind));
}

// Pin sample period and late-pass tolerance of every board (operator 2026-10-20, Z-770).
constexpr uint8_t kPinMs = 10;
constexpr uint8_t kPinTolerance = 3;

// Channel filter on the 10 ms pin sample grid (operator 2026-10-19, Z-752; 10 ms 2026-10-20, Z-770): after a bind the
// first sample offers the output (IO8 power-up: the first sample gives 0), then only changes are posted; Inertion 500
// (byte 50, 50 ms) delays the rise to the 5th sample.
void test_din_channel_filter_offer_and_changes()
{
  plugins::DinChannelFilter f;
  plugins::din_filter_bind(f, din_module_filter::FilterKind::Io8, kPinMs);
  bool level = true;
  TEST_ASSERT_TRUE(plugins::din_filter_sample(f, false, level));
  TEST_ASSERT_FALSE(level);
  TEST_ASSERT_FALSE(plugins::din_filter_sample(f, false, level));
  TEST_ASSERT_TRUE(plugins::din_filter_inertia(f, 50, 1));
  for (int i = 0; i < 4; ++i)
  {
    TEST_ASSERT_FALSE(plugins::din_filter_sample(f, true, level));
  }
  TEST_ASSERT_TRUE(plugins::din_filter_sample(f, true, level));
  TEST_ASSERT_TRUE(level);
}

// Inertion counter: the same counter is not applied twice, a new one with an equal byte is, 0 (cleared after a
// load) is not; a Lua load offers the current output again; an unload resets to the power-up state on the same grid
// (IO8 window 1 at 10 ms).
void test_din_channel_filter_inertia_and_lua()
{
  plugins::DinChannelFilter f;
  plugins::din_filter_bind(f, din_module_filter::FilterKind::Io8, kPinMs);
  TEST_ASSERT_TRUE(plugins::din_filter_inertia(f, 50, 1));
  TEST_ASSERT_FALSE(plugins::din_filter_inertia(f, 50, 1));
  TEST_ASSERT_TRUE(plugins::din_filter_inertia(f, 50, 2));
  TEST_ASSERT_FALSE(plugins::din_filter_inertia(f, 0, 0));
  TEST_ASSERT_EQUAL_UINT8(5, f.filter.window());
  bool level = false;
  plugins::din_filter_sample(f, true, level);
  plugins::din_filter_lua_loaded(f);
  TEST_ASSERT_TRUE(plugins::din_filter_sample(f, true, level));
  plugins::din_filter_lua_unloaded(f);
  TEST_ASSERT_EQUAL_UINT8(1, f.filter.window());
  TEST_ASSERT_EQUAL_UINT8(kPinMs, f.filter.sample_ms());
  TEST_ASSERT_TRUE(f.filter.output());
}

// Pin sample cadence inside cluplug (Z-752, Z-770): passes every 10 ms on the tick grid sample on every pass, so the
// samples are exactly 10 ms apart; the first call always samples.
void test_pin_clock_cadence_on_pass_grid()
{
  plugins::PinReadClock c;
  uint32_t samples = 0;
  uint32_t last = 0;
  for (uint32_t now = 1000; now < 2000; now += 10)
  {
    if (plugins::pin_read_due(c, now, kPinMs, kPinTolerance))
    {
      if (samples > 0)
      {
        TEST_ASSERT_EQUAL_UINT32(10u, now - last);
      }
      last = now;
      ++samples;
    }
  }
  TEST_ASSERT_EQUAL_UINT32(100u, samples);
  TEST_ASSERT_EQUAL_UINT32(0u, c.missed);
}

// A pass late by less than one period samples and keeps the grid (next sample 10 ms after the due time, not after the
// late pass); a pass late by a period or more samples at once and restarts the grid from now.  Up to 3 periods past
// the due sample (30 ms, so 40 ms between two reads) nothing is counted.
void test_pin_clock_late_within_tolerance()
{
  plugins::PinReadClock c;
  TEST_ASSERT_TRUE(plugins::pin_read_due(c, 100, kPinMs, kPinTolerance));
  TEST_ASSERT_FALSE(plugins::pin_read_due(c, 109, kPinMs, kPinTolerance));
  TEST_ASSERT_TRUE(plugins::pin_read_due(c, 119, kPinMs, kPinTolerance)); // due 110, 9 ms late: grid kept
  TEST_ASSERT_EQUAL_UINT32(120u, c.next_ms);
  TEST_ASSERT_TRUE(plugins::pin_read_due(c, 130, kPinMs, kPinTolerance)); // due 120, one period late: grid restarts
  TEST_ASSERT_EQUAL_UINT32(140u, c.next_ms);
  TEST_ASSERT_TRUE(plugins::pin_read_due(c, 170, kPinMs, kPinTolerance)); // due 140, 30 ms late: 40 ms since the read
  TEST_ASSERT_EQUAL_UINT32(180u, c.next_ms);
  TEST_ASSERT_EQUAL_UINT32(0u, c.missed);
  TEST_ASSERT_EQUAL_UINT32(0u, c.last_late_ms);
}

// Before the CLU emulation starts a failed gap does not count: it adds to the start summary (count and worst
// lateness); once started every gap counts and the summary stays as it was.
void test_pin_gap_start_grace()
{
  plugins::StartLate s;
  TEST_ASSERT_FALSE(plugins::pin_gap_counts(s, false, 99));
  TEST_ASSERT_FALSE(plugins::pin_gap_counts(s, false, 204));
  TEST_ASSERT_FALSE(plugins::pin_gap_counts(s, false, 31));
  TEST_ASSERT_EQUAL_UINT32(3u, s.gaps);
  TEST_ASSERT_EQUAL_UINT32(204u, s.worst_ms);
  TEST_ASSERT_TRUE(plugins::pin_gap_counts(s, true, 500));
  TEST_ASSERT_EQUAL_UINT32(3u, s.gaps);
  TEST_ASSERT_EQUAL_UINT32(204u, s.worst_ms);
  plugins::StartLate none;
  TEST_ASSERT_TRUE(plugins::pin_gap_counts(none, true, 31));
  TEST_ASSERT_EQUAL_UINT32(0u, none.gaps);
}

// Beyond the tolerance each gap counts once, whatever its length (31 ms late, then a 150 ms reply), and keeps its
// lateness; a later pass within the tolerance counts nothing.
void test_pin_clock_late_beyond_tolerance()
{
  plugins::PinReadClock c;
  TEST_ASSERT_TRUE(plugins::pin_read_due(c, 100, kPinMs, kPinTolerance));
  TEST_ASSERT_TRUE(plugins::pin_read_due(c, 141, kPinMs, kPinTolerance)); // due 110, 31 ms late (41 ms gap)
  TEST_ASSERT_EQUAL_UINT32(1u, c.missed);
  TEST_ASSERT_EQUAL_UINT32(31u, c.last_late_ms);
  TEST_ASSERT_EQUAL_UINT32(151u, c.next_ms);
  TEST_ASSERT_TRUE(plugins::pin_read_due(c, 301, kPinMs, kPinTolerance)); // due 151, 150 ms late
  TEST_ASSERT_EQUAL_UINT32(2u, c.missed);
  TEST_ASSERT_EQUAL_UINT32(150u, c.last_late_ms);
  TEST_ASSERT_TRUE(plugins::pin_read_due(c, 321, kPinMs, kPinTolerance)); // due 311, 10 ms late
  TEST_ASSERT_EQUAL_UINT32(2u, c.missed);
  TEST_ASSERT_EQUAL_UINT32(150u, c.last_late_ms);
}

// Tolerance 0 counts every pass late by more than 0 ms; a pass exactly on time counts nothing.
void test_pin_clock_zero_tolerance()
{
  plugins::PinReadClock c;
  TEST_ASSERT_TRUE(plugins::pin_read_due(c, 0, kPinMs, 0));
  TEST_ASSERT_TRUE(plugins::pin_read_due(c, 10, kPinMs, 0));
  TEST_ASSERT_EQUAL_UINT32(0u, c.missed);
  TEST_ASSERT_TRUE(plugins::pin_read_due(c, 21, kPinMs, 0));
  TEST_ASSERT_EQUAL_UINT32(1u, c.missed);
}

// The pass maximum grows with a longer short pass, keeps a shorter or equal one and ignores a long-work pass.
void test_pin_pass_max()
{
  TEST_ASSERT_EQUAL_UINT32(120u, plugins::pass_max_us(0, 120, false));
  TEST_ASSERT_EQUAL_UINT32(120u, plugins::pass_max_us(120, 120, false));
  TEST_ASSERT_EQUAL_UINT32(120u, plugins::pass_max_us(120, 80, false));
  TEST_ASSERT_EQUAL_UINT32(121u, plugins::pass_max_us(120, 121, false));
  TEST_ASSERT_EQUAL_UINT32(120u, plugins::pass_max_us(120, 90000, true));
}

// Pass CPU time (Z-771): nothing on the first call, then the counter growth between two pass starts, also across the
// wrap of the 32-bit counter; an unchanged counter is a pass of 0 us.
void test_pin_pass_cpu()
{
  plugins::PassCpuClock c;
  uint32_t cpu = 7;
  TEST_ASSERT_FALSE(plugins::pass_cpu_us(c, 1000, false, true, cpu));
  TEST_ASSERT_EQUAL_UINT32(0u, cpu);
  TEST_ASSERT_TRUE(plugins::pass_cpu_us(c, 1450, false, true, cpu));
  TEST_ASSERT_EQUAL_UINT32(450u, cpu);
  TEST_ASSERT_TRUE(plugins::pass_cpu_us(c, 1450, false, true, cpu));
  TEST_ASSERT_EQUAL_UINT32(0u, cpu);
  plugins::PassCpuClock w;
  TEST_ASSERT_FALSE(plugins::pass_cpu_us(w, 0xFFFFFF00u, false, true, cpu));
  TEST_ASSERT_TRUE(plugins::pass_cpu_us(w, 0x00000064u, false, true, cpu));
  TEST_ASSERT_EQUAL_UINT32(0x164u, cpu);
}

// Long work and late passes (Z-771): a long-work pass is not counted; a pass that did not block makes its own growth
// and the next one span two passes, so neither is counted; the next growth after two blocked ends counts again.
void test_pin_pass_cpu_long_and_late()
{
  plugins::PassCpuClock c;
  uint32_t cpu = 0;
  TEST_ASSERT_FALSE(plugins::pass_cpu_us(c, 0, true, true, cpu));
  TEST_ASSERT_FALSE(plugins::pass_cpu_us(c, 5000, true, true, cpu));
  TEST_ASSERT_TRUE(plugins::pass_cpu_us(c, 5300, false, true, cpu));
  TEST_ASSERT_EQUAL_UINT32(300u, cpu);
  TEST_ASSERT_FALSE(plugins::pass_cpu_us(c, 5900, false, false, cpu));
  TEST_ASSERT_EQUAL_UINT32(600u, cpu);
  TEST_ASSERT_FALSE(plugins::pass_cpu_us(c, 7500, false, true, cpu));
  TEST_ASSERT_TRUE(plugins::pass_cpu_us(c, 7800, false, true, cpu));
  TEST_ASSERT_EQUAL_UINT32(300u, cpu);
  TEST_ASSERT_FALSE(plugins::pass_cpu_us(c, 8100, true, false, cpu));
  TEST_ASSERT_FALSE(plugins::pass_cpu_us(c, 8400, false, false, cpu));
  TEST_ASSERT_FALSE(plugins::pass_cpu_us(c, 8700, false, true, cpu));
  TEST_ASSERT_TRUE(plugins::pass_cpu_us(c, 9000, false, true, cpu));
}

// Own pass work (Z-771): the smaller of wall time and CPU time, either way round.
void test_pin_pass_own()
{
  TEST_ASSERT_EQUAL_UINT32(740u, plugins::pass_own_us(740, 1617));
  TEST_ASSERT_EQUAL_UINT32(951u, plugins::pass_own_us(2600, 951));
  TEST_ASSERT_EQUAL_UINT32(300u, plugins::pass_own_us(300, 300));
  TEST_ASSERT_EQUAL_UINT32(0u, plugins::pass_own_us(0, 300));
}

// Binding check (Z-771): only for a binding sequence other than the checked one; a forced value makes the next check.
void test_pin_bindings_stale()
{
  uint32_t checked = 0xFFFFFFFFu;
  TEST_ASSERT_TRUE(plugins::bindings_stale(checked, 0));
  TEST_ASSERT_FALSE(plugins::bindings_stale(checked, 0));
  TEST_ASSERT_TRUE(plugins::bindings_stale(checked, 1));
  TEST_ASSERT_FALSE(plugins::bindings_stale(checked, 1));
  checked = 0xFFFFFFFFu;
  TEST_ASSERT_TRUE(plugins::bindings_stale(checked, 1));
  TEST_ASSERT_EQUAL_UINT32(1u, checked);
}

// Copy raced by a rebuild (Z-863 A4-04): unknown layout, checked now and again on the next copy.
void test_copy_targets_seq()
{
  TEST_ASSERT_EQUAL_UINT32(5u, plugins::copy_targets_seq(5, 5));
  TEST_ASSERT_EQUAL_UINT32(plugins::kTargetsUnknown, plugins::copy_targets_seq(5, 6));
  uint32_t checked = 5;
  TEST_ASSERT_TRUE(plugins::bindings_stale(checked, plugins::copy_targets_seq(5, 6)));
  TEST_ASSERT_TRUE(plugins::bindings_stale(checked, plugins::kTargetsUnknown));
  TEST_ASSERT_TRUE(plugins::bindings_stale(checked, plugins::copy_targets_seq(6, 6)));
  TEST_ASSERT_FALSE(plugins::bindings_stale(checked, plugins::copy_targets_seq(6, 6)));
}

// Port hint (Z-771): usable only in its own generation; a found place must lie inside the copy, a "not found" hint
// needs no place; a fresh hint is never usable.
void test_port_hint_usable()
{
  plugins::PortHint fresh;
  TEST_ASSERT_FALSE(plugins::port_hint_usable(fresh, 0, 3, 16));
  const plugins::PortHint found{4, 2, 15, true};
  TEST_ASSERT_TRUE(plugins::port_hint_usable(found, 4, 3, 16));
  TEST_ASSERT_FALSE(plugins::port_hint_usable(found, 5, 3, 16));
  TEST_ASSERT_FALSE(plugins::port_hint_usable(found, 4, 2, 16));
  TEST_ASSERT_FALSE(plugins::port_hint_usable(found, 4, 3, 15));
  const plugins::PortHint none{4, 0, 0, false};
  TEST_ASSERT_TRUE(plugins::port_hint_usable(none, 4, 0, 0));
  TEST_ASSERT_FALSE(plugins::port_hint_usable(none, 3, 0, 0));
}

// Period 0 samples on every call and misses nothing; the grid survives the wrap of the 32-bit ms clock.
void test_pin_clock_zero_period_and_wrap()
{
  plugins::PinReadClock c;
  TEST_ASSERT_TRUE(plugins::pin_read_due(c, 5, 0, kPinTolerance));
  TEST_ASSERT_TRUE(plugins::pin_read_due(c, 5, 0, kPinTolerance));
  TEST_ASSERT_TRUE(plugins::pin_read_due(c, 900, 0, kPinTolerance));
  TEST_ASSERT_EQUAL_UINT32(0u, c.missed);
  plugins::PinReadClock w;
  TEST_ASSERT_TRUE(plugins::pin_read_due(w, 0xFFFFFFF8u, kPinMs, kPinTolerance));
  TEST_ASSERT_FALSE(plugins::pin_read_due(w, 0x00000000u, kPinMs, kPinTolerance));
  TEST_ASSERT_TRUE(plugins::pin_read_due(w, 0x00000004u, kPinMs, kPinTolerance));
  TEST_ASSERT_TRUE(plugins::pin_read_due(w, 0x00000030u, kPinMs, kPinTolerance)); // due 0x0C, 36 ms late
  TEST_ASSERT_EQUAL_UINT32(1u, w.missed);
  TEST_ASSERT_EQUAL_UINT32(36u, w.last_late_ms);
}

// stable_ms 0 is a pass-through: every sample is confirmed at once, also a single-sample glitch.
void test_debounce_zero_passes_through()
{
  DebounceState s;
  TEST_ASSERT_TRUE(debounce_update(s, true, 0, 0));
  TEST_ASSERT_TRUE(s.confirmed);
  TEST_ASSERT_FALSE(debounce_update(s, true, 0, 0));
  TEST_ASSERT_TRUE(debounce_update(s, false, 1, 0));
  TEST_ASSERT_TRUE(debounce_update(s, true, 2, 0, true) == false);
  TEST_ASSERT_FALSE(s.confirmed);
}

// A glitch restarts the debounce timer and does not change the confirmed value.
void test_debounce_resets_on_glitch()
{
  DebounceState s;
  // First confirm true.
  debounce_update(s, true, 0, 50);
  debounce_update(s, true, 50, 50); // confirm true
  TEST_ASSERT_TRUE(s.confirmed);
  // Now a change to false, immediately followed by a glitch back to true.
  debounce_update(s, false, 100, 50); // candidate = false, timer reset
  debounce_update(s, true, 120, 50); // glitch back - candidate = true, timer reset
  // 50 ms after ms=120 -> ms=170: candidate=true, confirmed=true -> no change.
  const bool changed = debounce_update(s, true, 170, 50);
  TEST_ASSERT_FALSE(changed); // true was already confirmed
  TEST_ASSERT_TRUE(s.confirmed);
}

// A stable change false -> true is confirmed after the debounce time.
void test_debounce_false_to_true_change()
{
  DebounceState s;
  // Confirm a change false -> true.
  debounce_update(s, true, 0, 10);
  const bool changed = debounce_update(s, true, 10, 10);
  TEST_ASSERT_TRUE(changed);
  TEST_ASSERT_TRUE(s.confirmed);
}

// An inverted input confirms the opposite logic level.
void test_debounce_invert()
{
  DebounceState s;
  // Active-low input: raw=0 -> logic=1.
  debounce_update(s, false, 0, 10, true);
  const bool changed = debounce_update(s, false, 10, 10, true);
  TEST_ASSERT_TRUE(changed);
  TEST_ASSERT_TRUE(s.confirmed); // inverted: raw=false -> confirmed=true
}

// ---------------------------------------------------------------------------
// FieldSpec
// ---------------------------------------------------------------------------

// A Bool field takes 0 and 1 and refuses 2.
void test_field_spec_bool_ok()
{
  const FieldSpec spec = { "enabled", "Enabled", FieldType::Bool, 0, 1, 0, nullptr, {} };
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FieldValidError::Ok), static_cast<int>(validate_field(spec, 0)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FieldValidError::Ok), static_cast<int>(validate_field(spec, 1)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FieldValidError::OutOfRange), static_cast<int>(validate_field(spec, 2)));
}

// An Int field accepts only values inside its range.
void test_field_spec_int_range()
{
  const FieldSpec spec = { "debounce_ms", "Debounce time [ms]", FieldType::Int, 0, 1000, 50, nullptr, {} };
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FieldValidError::Ok), static_cast<int>(validate_field(spec, 0)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FieldValidError::Ok), static_cast<int>(validate_field(spec, 1000)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FieldValidError::OutOfRange), static_cast<int>(validate_field(spec, -1)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FieldValidError::OutOfRange), static_cast<int>(validate_field(spec, 1001)));
}

// An Enum field accepts only valid indexes.
void test_field_spec_enum_ok()
{
  static const char *modes[] = { "din", "dout", "ain", nullptr };
  const FieldSpec spec = { "mode", "Tryb", FieldType::Enum, 0, 2, 0, modes, {} };
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FieldValidError::Ok), static_cast<int>(validate_field(spec, 0)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FieldValidError::Ok), static_cast<int>(validate_field(spec, 2)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FieldValidError::BadEnum), static_cast<int>(validate_field(spec, 3)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FieldValidError::BadEnum), static_cast<int>(validate_field(spec, -1)));
}

// A Gpio field refuses a negative number.
void test_field_spec_gpio_negative_rejected()
{
  const FieldSpec spec = { "gpio", "GPIO", FieldType::Gpio, 0, 48, 6, nullptr, {} };
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FieldValidError::Ok), static_cast<int>(validate_field(spec, 6)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FieldValidError::NotGpio), static_cast<int>(validate_field(spec, -1)));
}

// ---------------------------------------------------------------------------
// Plugin instance file
// ---------------------------------------------------------------------------

// A matching plugin id, schema and board give a valid instance file.
void test_instance_file_ok()
{
  const InstanceFileError err = validate_instance_file(
      "esp32", "ESP32", 1, "waveshare-s3-lcd43", "waveshare-s3-lcd43");
  TEST_ASSERT_EQUAL_INT(static_cast<int>(InstanceFileError::Ok), static_cast<int>(err));
}

// An instance file made for another board is refused.
void test_instance_file_wrong_board()
{
  const InstanceFileError err = validate_instance_file(
      "esp32", "ESP32", 1, "other-board", "waveshare-s3-lcd43");
  TEST_ASSERT_EQUAL_INT(static_cast<int>(InstanceFileError::WrongBoard), static_cast<int>(err));
}

// An instance file without a type is refused.
void test_instance_file_missing_type()
{
  const InstanceFileError err = validate_instance_file(
      nullptr, "ESP32", 1, "waveshare-s3-lcd43", "waveshare-s3-lcd43");
  TEST_ASSERT_EQUAL_INT(static_cast<int>(InstanceFileError::MissingType), static_cast<int>(err));
}

// An instance file without a board is refused.
void test_instance_file_missing_board()
{
  const InstanceFileError err = validate_instance_file(
      "esp32", "ESP32", 1, nullptr, "waveshare-s3-lcd43");
  TEST_ASSERT_EQUAL_INT(static_cast<int>(InstanceFileError::MissingBoard), static_cast<int>(err));
}

// An unknown plugin type is not a format error.
void test_instance_file_unknown_type_is_not_error()
{
  // A file with an unknown type: validate_instance_file returns Ok (the type may be unknown
  // to this firmware, but that is not a format error). The caller decides what to do.
  const InstanceFileError err = validate_instance_file(
      "future-plugin", "Future", 1, "waveshare-s3-lcd43", "waveshare-s3-lcd43");
  // Unknown type: schema=1 matches and the board matches - Ok.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(InstanceFileError::Ok), static_cast<int>(err));
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Resource claims (check_resources, rules 1-11) and the bus files
// ---------------------------------------------------------------------------

namespace ws = board_spec::waveshare_s3_lcd43;
namespace dk = board_spec::esp32s3_devkit;

// Limits that let every kind through, so a test meets only the rule it is about.
static constexpr ResourceLimits kWide{4, 4, 4, 8};

// Pins of the hand-made spec: a free boot pin with every capability, a pin without a pull-up, an ADC2 pin
// (digital only) and one ADC1 pin.
static constexpr PinCap kAll = kCapDin | kCapDout | kCapOneWire | kCapUartTx | kCapUartRx | kCapI2c;
static const BoardPin kHandPins[] = {
  { 2,  Role::None, kAll | kCapAin, true, "", "" },
  { 34, Role::None, kCapDin | kCapOneWire | kCapI2c | kCapNoPull, false, "", "" },
  { 15, Role::None, kAll, false, "", "" },
  { 33, Role::None, kAll | kCapAin, false, "", "" },
};

// Spec with the hand-made pins only.
static BoardSpec hand_spec()
{
  BoardSpec s{};
  s.id = "hand";
  s.pins = kHandPins;
  s.pin_count = 4;
  s.bus_max = BusMax{2, 4, 2};
  return s;
}

// One group of claims with a plugin name.
static ResourceClaims group(const char *plugin, const Claim *claims, uint8_t n, bool esp32 = false)
{
  ResourceClaims g;
  g.plugin = plugin;
  g.claims = claims;
  g.count = n;
  g.esp32 = esp32;
  return g;
}

// A pin claim.
static Claim pin(uint8_t gpio, PinUse use, const char *label = nullptr, uint8_t bus = 0, bool active = true)
{
  Claim c;
  c.kind = ClaimKind::Pin;
  c.a = gpio;
  c.use = use;
  c.label = label;
  c.bus = bus;
  c.active = active;
  return c;
}

// A resource claim that is not a pin.
static Claim res(ClaimKind kind, uint8_t a, uint8_t b = 0, I2cChip chip = I2cChip::Any)
{
  Claim c;
  c.kind = kind;
  c.a = a;
  c.b = b;
  c.chip = chip;
  return c;
}

// Runs check_resources and returns the error text in `text`.
static AllocResult run(const BoardSpec &spec, const ResourceClaims *g, size_t n, char *text, size_t cap,
                       const BoardConfig &cfg = BoardConfig{}, const ResourceLimits &limits = kWide)
{
  const AllocResult r = check_resources(spec, cfg, g, n, limits);
  alloc_error_text(r, spec, g, n, text, cap);
  return r;
}

// Rule 1: a GPIO the board table does not have (Waveshare GPIO30, inside the flash range).
void test_res_rule1_not_in_table()
{
  const Claim c[] = {pin(30, PinUse::OneWire)};
  const ResourceClaims g[] = {group("onewire", c, 1)};
  char t[128];
  const AllocResult r = run(ws::kSpec, g, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::NotInTable), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("GPIO30 nie jest wyprowadzony na tej płytce", t);
}

// Rule 2: a pin with a role (Waveshare GPIO8 = I2C SDA) and a board function pin outside mode "gpio".
void test_res_rule2_role_and_function()
{
  const Claim c[] = {pin(8, PinUse::Din)};
  const ResourceClaims g[] = {group("pcf1", c, 1)};
  char t[160];
  AllocResult r = run(ws::kSpec, g, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::HasRole), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("GPIO8 jest zajęty przez płytkę: magistrala I2C – SDA", t);
  const Claim c2[] = {pin(11, PinUse::Din)};
  const ResourceClaims g2[] = {group("pcf1", c2, 1)};
  BoardConfig sd;
  sd.mode[0] = 1;
  r = run(ws::kSpec, g2, 1, t, sizeof t, sd);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::FunctionBusy), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("GPIO11 należy do funkcji płytki „microSD” – przełącz ją na „GPIO”", t);
  r = run(ws::kSpec, g2, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Ok), static_cast<int>(r.error));
}

// Z-511: the pin answer reports the function's gpio_caps for Waveshare GPIO11 while microSD is in mode "gpio"
// (mode 0), the table value (none) in mode "sd"; a pin without a function keeps its table caps; outside the table none.
void test_effective_pin_caps_function_gpio_mode()
{
  const BoardConfig gpio_mode;
  BoardConfig sd;
  sd.mode[0] = 1;
  const PinCap fn_caps = ws::kSpec.functions[0].gpio_caps;
  TEST_ASSERT_NOT_EQUAL(0, fn_caps);
  TEST_ASSERT_EQUAL_UINT16(fn_caps, effective_pin_caps(ws::kSpec, gpio_mode, 11));
  TEST_ASSERT_EQUAL_UINT16(fn_caps, effective_pin_caps(ws::kSpec, gpio_mode, 12));
  TEST_ASSERT_EQUAL_UINT16(kCapNone, effective_pin_caps(ws::kSpec, sd, 11));
  TEST_ASSERT_EQUAL_UINT16(kCapDin | kCapDout | kCapAin | kCapOneWire, effective_pin_caps(ws::kSpec, sd, 6));
  TEST_ASSERT_EQUAL_UINT16(kCapNone, effective_pin_caps(ws::kSpec, gpio_mode, 8));
  TEST_ASSERT_EQUAL_UINT16(kCapNone, effective_pin_caps(ws::kSpec, gpio_mode, 30));
}

// Rule 3: the use needs its capability; the analog input only on an ADC1 pin (devkit GPIO11 is ADC2).
void test_res_rule3_caps()
{
  char t[128];
  const Claim c[] = {pin(6, PinUse::UartTx)};
  const ResourceClaims g[] = {group("rs485-1", c, 1)};
  AllocResult r = run(ws::kSpec, g, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::CapsMismatch), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("GPIO6 nie może być linią TX", t);
  const Claim c2[] = {pin(11, PinUse::Ain)};
  const ResourceClaims g2[] = {group("adc", c2, 1)};
  r = run(dk::kSpec, g2, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_STRING("GPIO11 nie może być wejściem analogowym", t);
  const Claim c3[] = {pin(15, PinUse::Ain)};
  const ResourceClaims g3[] = {group("adc", c3, 1)};
  r = run(hand_spec(), g3, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_STRING("GPIO15 nie może być wejściem analogowym", t);
  const Claim c4[] = {pin(6, PinUse::I2cSda), pin(6, PinUse::UartRx), pin(6, PinUse::Dout)};
  const char *const expected[] = {"GPIO6 nie może być linią I2C", "GPIO6 nie może być linią RX"};
  for (uint8_t i = 0; i < 2; ++i)
  {
    const ResourceClaims gi[] = {group("x", &c4[i], 1)};
    run(ws::kSpec, gi, 1, t, sizeof t);
    TEST_ASSERT_EQUAL_STRING(expected[i], t);
  }
  const Claim c5[] = {pin(34, PinUse::Dout)};
  const ResourceClaims g5[] = {group("x", c5, 1)};
  run(hand_spec(), g5, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_STRING("GPIO34 nie może być wyjściem", t);
}

// Rule 4: a boot pin refuses the uses that drive the line; an input is allowed with the warning.
void test_res_rule4_strapping()
{
  char t[128];
  const PinUse refused[] = {PinUse::Dout, PinUse::UartDe, PinUse::UartTx, PinUse::I2cSda, PinUse::I2cScl,
                            PinUse::OneWire};
  for (const PinUse u : refused)
  {
    const Claim c[] = {pin(2, u)};
    const ResourceClaims g[] = {group("x", c, 1)};
    const AllocResult r = run(hand_spec(), g, 1, t, sizeof t);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Strapping), static_cast<int>(r.error));
  }
  const Claim c[] = {pin(2, PinUse::Dout)};
  const ResourceClaims g[] = {group("x", c, 1)};
  run(hand_spec(), g, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_STRING("GPIO2 to pin rozruchowy – nie może być wyjściem", t);
  const Claim in[] = {pin(2, PinUse::Din), pin(3, PinUse::UartRx)};
  const ResourceClaims gi[] = {group("x", &in[0], 1)};
  AllocResult r = run(hand_spec(), gi, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(1, r.warning_count);
  TEST_ASSERT_EQUAL_STRING("strapping_input", alloc_warning_code(r.warnings[0].code));
  // Devkit GPIO3 (JTAG strapping pin) as an RS485 RX line: allowed with the warning.
  const ResourceClaims gd[] = {group("rs485-1", &in[1], 1)};
  r = run(dk::kSpec, gd, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(1, r.warning_count);
  TEST_ASSERT_EQUAL_UINT8(3, r.warnings[0].gpio);
}

// Rule 5: a pin without a pull-up refuses 1-Wire and I2C; a digital input there gets the warning.
void test_res_rule5_no_pull()
{
  char t[128];
  const Claim c[] = {pin(34, PinUse::OneWire), pin(34, PinUse::I2cScl), pin(34, PinUse::Din)};
  ResourceClaims g[] = {group("x", &c[0], 1)};
  AllocResult r = run(hand_spec(), g, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::NoPull), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("GPIO34 nie ma podciągania – nie nadaje się na 1-Wire", t);
  g[0] = group("x", &c[1], 1);
  run(hand_spec(), g, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_STRING("GPIO34 nie ma podciągania – nie nadaje się na I2C", t);
  g[0] = group("x", &c[2], 1);
  r = run(hand_spec(), g, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(1, r.warning_count);
  TEST_ASSERT_EQUAL_STRING("no_pull", alloc_warning_code(r.warnings[0].code));
}

// Rule 6: a pin once across plugins (the earlier owner keeps it); TX = RX and SDA = SCL have their own text.
void test_res_rule6_pin_taken()
{
  char t[128];
  const Claim ow[] = {pin(4, PinUse::OneWire, "ow1")};
  const Claim rs[] = {pin(4, PinUse::UartTx)};
  const ResourceClaims g[] = {group("onewire", ow, 1), group("rs485-1", rs, 1)};
  AllocResult r = run(dk::kSpec, g, 2, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::PinTaken), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(1, r.plugin);
  TEST_ASSERT_EQUAL_STRING("GPIO4 jest już używany: onewire:ow1", t);
  const Claim same[] = {pin(17, PinUse::UartTx), pin(17, PinUse::UartRx)};
  const ResourceClaims g2[] = {group("rs485-1", same, 2)};
  r = run(dk::kSpec, g2, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::SamePinInBus), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("TX i RX muszą być różnymi pinami", t);
  const Claim i2c[] = {pin(8, PinUse::I2cSda), pin(8, PinUse::I2cScl)};
  const ResourceClaims g3[] = {group("i2c", i2c, 2)};
  run(dk::kSpec, g3, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_STRING("SDA i SCL muszą być różnymi pinami", t);
  // An inactive claim (a disabled bus) owns nothing.
  const Claim off[] = {pin(4, PinUse::UartTx, nullptr, 0, false)};
  const ResourceClaims g4[] = {group("onewire", ow, 1), group("rs485-1", off, 1)};
  r = run(dk::kSpec, g4, 2, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Ok), static_cast<int>(r.error));
}

// Rule 7: counts per kind; the board UART of the Waveshare holds its unit, so one own bus more fits under 2.
void test_res_rule7_counts()
{
  char t[128];
  const Claim a[] = {res(ClaimKind::Uart, 2)};
  const Claim b[] = {res(ClaimKind::Uart, 2)};
  const ResourceClaims one[] = {group("rs485-1", a, 1)};
  const ResourceLimits two{2, 1, 1, 0};
  AllocResult r = run(ws::kSpec, one, 1, t, sizeof t, BoardConfig{}, two);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Ok), static_cast<int>(r.error));
  const ResourceClaims both[] = {group("rs485-1", a, 1), group("rs485-2", b, 1)};
  r = run(ws::kSpec, both, 2, t, sizeof t, BoardConfig{}, two);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::TooManyBuses), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("najwyżej 2 magistral RS485 na tej płytce", t);
  // No UART claimed: the board UART alone breaks no limit (also with limit 0).
  r = run(ws::kSpec, nullptr, 0, t, sizeof t, BoardConfig{}, ResourceLimits{});
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Ok), static_cast<int>(r.error));
  const Claim ow1[] = {res(ClaimKind::RmtPair, 0)};
  const Claim ow2[] = {res(ClaimKind::RmtPair, 1)};
  const ResourceClaims ow[] = {group("onewire", ow1, 1), group("onewire", ow2, 1)};
  r = run(dk::kSpec, ow, 2, t, sizeof t, BoardConfig{}, ResourceLimits{0, 1, 0, 0});
  TEST_ASSERT_EQUAL_STRING("najwyżej 1 magistral 1-Wire na tej płytce", t);
  r = run(dk::kSpec, ow, 1, t, sizeof t, BoardConfig{}, ResourceLimits{0, 1, 0, 0});
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Ok), static_cast<int>(r.error));
  const Claim i2c[] = {res(ClaimKind::I2cController, 0)};
  const ResourceClaims gi[] = {group("i2c", i2c, 1)};
  run(dk::kSpec, gi, 1, t, sizeof t, BoardConfig{}, ResourceLimits{});
  TEST_ASSERT_EQUAL_STRING("najwyżej 0 magistral I2C na tej płytce", t);
}

// Rule 8: UART0 never, a unit once, the board UART's unit taken, a unit the board does not have.
void test_res_rule8_uart_units()
{
  char t[128];
  const Claim u0[] = {res(ClaimKind::Uart, 0)};
  const ResourceClaims g0[] = {group("rs485-1", u0, 1)};
  AllocResult r = run(dk::kSpec, g0, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::UartTaken), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("UART0 jest już używany: konsola", t);
  const Claim u1[] = {res(ClaimKind::Uart, 1)};
  const ResourceClaims g1[] = {group("rs485-1", u1, 1)};
  run(ws::kSpec, g1, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_STRING("UART1 jest już używany: RS485 płytki", t);
  const ResourceClaims g2[] = {group("rs485-1", u1, 1), group("rs485-2", u1, 1)};
  r = run(dk::kSpec, g2, 2, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::UartTaken), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("UART1 jest już używany: rs485-1:uart", t);
  const Claim u3[] = {res(ClaimKind::Uart, 3)};
  const ResourceClaims g3[] = {group("rs485-1", u3, 1)};
  run(dk::kSpec, g3, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_STRING("nie ma UART3 na tej płytce", t);
  const Claim ub[] = {res(ClaimKind::Uart, kUartBoard)};
  const ResourceClaims gb[] = {group("rs485-1", ub, 1)};
  r = run(dk::kSpec, gb, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::UartUnknown), static_cast<int>(r.error));
  r = run(ws::kSpec, gb, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Ok), static_cast<int>(r.error));
}

// Rule 9: a board chip's address, an address twice on one bus, the chip ranges (boundaries).
void test_res_rule9_i2c_addresses()
{
  char t[128];
  const Claim board[] = {res(ClaimKind::I2cAddr, kI2cBusBoard, 0x20, I2cChip::Pcf8574)};
  const ResourceClaims g[] = {group("pcf1", board, 1)};
  AllocResult r = run(ws::kSpec, g, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::I2cAddrBoard), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("adres 0x20 należy do układu płytki: CH422G (ekspander płytki)", t);
  const Claim own[] = {res(ClaimKind::I2cAddr, 0, 0x21, I2cChip::Pcf8574)};
  const ResourceClaims g2[] = {group("pcf1", own, 1), group("pcf2", own, 1)};
  r = run(dk::kSpec, g2, 2, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::I2cAddrTaken), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("adres 0x21 jest zajęty na tej magistrali: pcf1", t);
  const Claim ranges[] = {res(ClaimKind::I2cAddr, 0, 0x37, I2cChip::Pcf8574A),
                          res(ClaimKind::I2cAddr, 0, 0x38, I2cChip::Pcf8574A),
                          res(ClaimKind::I2cAddr, 0, 0x3F, I2cChip::Pcf8574A),
                          res(ClaimKind::I2cAddr, 0, 0x40, I2cChip::Pcf8574A),
                          res(ClaimKind::I2cAddr, 0, 0x27, I2cChip::Pcf8575),
                          res(ClaimKind::I2cAddr, 0, 0x28, I2cChip::Pcf8575),
                          res(ClaimKind::I2cAddr, 0, 0x1F, I2cChip::Pcf8574)};
  const bool ok[] = {false, true, true, false, true, false, false};
  const char *const text[] = {"PCF8574A ma adresy 0x38–0x3F", "", "", "PCF8574A ma adresy 0x38–0x3F", "",
                              "PCF8575 ma adresy 0x20–0x27", "PCF8574 ma adresy 0x20–0x27"};
  for (uint8_t i = 0; i < 7; ++i)
  {
    const ResourceClaims gi[] = {group("pcf1", &ranges[i], 1)};
    r = run(dk::kSpec, gi, 1, t, sizeof t);
    TEST_ASSERT_EQUAL_INT(ok[i] ? 0 : static_cast<int>(AllocError::I2cAddrRange), static_cast<int>(r.error));
    TEST_ASSERT_EQUAL_STRING(text[i], t);
  }
}

// Rule 11: the active analog inputs against the ADC1 pins of the variant (Waveshare: GPIO6 only).
void test_res_rule11_analog_limit()
{
  char t[128];
  TEST_ASSERT_EQUAL_UINT8(1, analog_pin_limit(ws::kSpec));
  TEST_ASSERT_EQUAL_UINT8(10, analog_pin_limit(dk::kSpec)); // GPIO1-10 (ADC1)
  const Claim c[] = {pin(6, PinUse::Ain, "gpio6"), pin(11, PinUse::Ain, "gpio11")};
  const ResourceClaims g[] = {group("esp32", c, 2, true)};
  AllocResult r = run(ws::kSpec, g, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::TooManyAnalog), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("za dużo wejść analogowych: najwyżej 1 na tej płytce", t);
  const ResourceClaims g1[] = {group("esp32", c, 1, true)};
  r = run(ws::kSpec, g1, 1, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Ok), static_cast<int>(r.error));
}

// Rule 11 with the ESP32 file: a value channel ("ain" with "value") claims an analog input like a threshold one, so on
// the Waveshare board (one ADC1 pin, GPIO6) it passes alone and a second analog claim is refused with the limit text.
void test_res_rule11_value_channel()
{
  Esp32Config esp;
  esp32_config_defaults(ws::kSpec.pins, ws::kSpec.pin_count, ws::kSpec.functions, ws::kSpec.function_count, esp);
  const int i = esp32_find_channel(esp, "gpio6");
  TEST_ASSERT_TRUE(i >= 0);
  esp.ch[i].v[kEspFieldMode] = static_cast<int32_t>(Esp32Mode::Ain);
  esp.ch[i].v[kEspFieldValue] = 1;
  esp.ch[i].v[kEspFieldScale] = 5000;
  ClaimSet *set = new ClaimSet();
  TEST_ASSERT_TRUE(claims_add_esp32(esp, *set));
  const ResourceLimits limits = build_limits(ws::kSpec, 0, 1, 0, 0);
  AllocResult r = check_resources(ws::kSpec, BoardConfig{}, set->groups, set->group_count, limits);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Ok), static_cast<int>(r.error));
  // A second analog claim (another pin, checked like the ESP32 group) is one above the limit.
  const Claim extra[] = {pin(11, PinUse::Ain, "gpio11")};
  ResourceClaims all[] = {set->groups[0], group("esp32b", extra, 1, true)};
  char t[128];
  r = check_resources(ws::kSpec, BoardConfig{}, all, 2, limits);
  alloc_error_text(r, ws::kSpec, all, 2, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::TooManyAnalog), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("za dużo wejść analogowych: najwyżej 1 na tej płytce", t);
  delete set;
}

// A bus pin an ESP32 channel owns: the existing owner keeps it (409 text of today).
void test_res_esp32_channel_owner()
{
  char t[160];
  const Claim esp[] = {pin(6, PinUse::Din, "gpio6")};
  const Claim ow[] = {pin(6, PinUse::OneWire, "ow1")};
  const ResourceClaims g[] = {group("esp32", esp, 1, true), group("onewire", ow, 1)};
  const AllocResult r = run(ws::kSpec, g, 2, t, sizeof t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Esp32Channel), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(1, r.plugin);
  TEST_ASSERT_EQUAL_STRING("GPIO6 jest kanałem wtyczki ESP32 – najpierw ustaw ten kanał na „wyłączony”", t);
}

// Boot: a pin claimed twice is listed with both claimants (both lose it); a single owner is found.
void test_res_boot_conflict_both_listed()
{
  const Claim esp[] = {pin(6, PinUse::Din, "gpio6")};
  const Claim ow[] = {pin(6, PinUse::OneWire, "ow1")};
  const ResourceClaims g[] = {group("esp32", esp, 1, true), group("onewire", ow, 1)};
  PinConflict out[4];
  TEST_ASSERT_EQUAL_UINT(1, find_pin_conflicts(g, 2, out, 4));
  TEST_ASSERT_EQUAL_UINT8(6, out[0].gpio);
  TEST_ASSERT_EQUAL_UINT8(2, out[0].count);
  char owner[32];
  claim_owner_text(g, 2, out[0].owners[0].plugin, out[0].owners[0].claim, owner, sizeof owner);
  TEST_ASSERT_EQUAL_STRING("esp32:gpio6", owner);
  claim_owner_text(g, 2, out[0].owners[1].plugin, out[0].owners[1].claim, owner, sizeof owner);
  TEST_ASSERT_EQUAL_STRING("onewire:ow1", owner);
  ClaimRef first;
  TEST_ASSERT_TRUE(find_pin_owner(g, 2, 6, first));
  TEST_ASSERT_EQUAL_UINT8(0, first.plugin);
  TEST_ASSERT_FALSE(find_pin_owner(g, 2, 7, first));
  TEST_ASSERT_EQUAL_UINT(0, find_pin_conflicts(g, 1, out, 4));
}

// Factory buses of the devkit: 1-Wire GPIO4, RS485 UART1 17/18/16, I2C 8/9, all off; the Waveshare has ow1 on 6.
void test_bus_defaults_from_spec()
{
  BusesConfig b;
  buses_defaults(dk::kSpec, b);
  TEST_ASSERT_EQUAL_UINT8(1, b.onewire_count);
  TEST_ASSERT_EQUAL_STRING("ow1", b.onewire[0].id);
  TEST_ASSERT_EQUAL_UINT8(4, b.onewire[0].gpio);
  TEST_ASSERT_EQUAL_UINT8(1, b.rs485_count);
  TEST_ASSERT_EQUAL_STRING("rs485-1", b.rs485[0].id);
  TEST_ASSERT_EQUAL_UINT8(1, b.rs485[0].uart);
  TEST_ASSERT_EQUAL_UINT8(16, b.rs485[0].de);
  TEST_ASSERT_EQUAL_UINT32(9600, b.rs485[0].baud);
  TEST_ASSERT_EQUAL_UINT8(1, b.i2c_count);
  TEST_ASSERT_EQUAL_UINT8(9, b.i2c[0].scl);
  TEST_ASSERT_FALSE(b.i2c[0].enabled);
  buses_defaults(ws::kSpec, b);
  TEST_ASSERT_EQUAL_UINT8(1, b.onewire_count);
  TEST_ASSERT_EQUAL_UINT8(6, b.onewire[0].gpio);
  TEST_ASSERT_EQUAL_UINT8(0, b.rs485_count);
  TEST_ASSERT_EQUAL_UINT8(0, b.i2c_count);
}

// GATE (Z-551): a disabled first RS485 bus becomes the board default, enabled; a missing one is added.
void test_bus_force_first_rs485_defaults()
{
  BusesConfig def;
  buses_defaults(dk::kSpec, def);
  BusesConfig cfg = def;
  cfg.rs485[0].enabled = false;
  cfg.rs485[0].tx = 40;
  cfg.rs485[0].baud = 19200;
  TEST_ASSERT_FALSE(rs485_first_enabled(cfg));
  TEST_ASSERT_TRUE(force_first_rs485(def, cfg));
  TEST_ASSERT_TRUE(rs485_first_enabled(cfg));
  TEST_ASSERT_EQUAL_UINT8(def.rs485[0].tx, cfg.rs485[0].tx);
  TEST_ASSERT_EQUAL_UINT32(9600, cfg.rs485[0].baud);
  TEST_ASSERT_EQUAL_STRING("rs485-1", cfg.rs485[0].id);
  cfg.rs485_count = 0;
  TEST_ASSERT_TRUE(force_first_rs485(def, cfg));
  TEST_ASSERT_EQUAL_UINT8(1, cfg.rs485_count);
  TEST_ASSERT_TRUE(cfg.rs485[0].enabled);
}

// GATE (Z-551): an enabled first bus is kept unchanged (no second change).
void test_bus_force_first_rs485_enabled_kept()
{
  BusesConfig def;
  buses_defaults(dk::kSpec, def);
  BusesConfig cfg = def;
  cfg.rs485[0].enabled = true;
  cfg.rs485[0].baud = 19200;
  TEST_ASSERT_FALSE(force_first_rs485(def, cfg));
  TEST_ASSERT_EQUAL_UINT32(19200, cfg.rs485[0].baud);
}

// GATE (Z-551), board without a default RS485 bus (Waveshare): a disabled entry is enabled with its own pins, a
// missing one cannot be made.
void test_bus_force_first_rs485_no_default()
{
  BusesConfig def;
  buses_defaults(ws::kSpec, def);
  BusesConfig cfg = def;
  TEST_ASSERT_FALSE(force_first_rs485(def, cfg));
  TEST_ASSERT_FALSE(rs485_first_enabled(cfg));
  cfg.rs485_count = 1;
  std::snprintf(cfg.rs485[0].id, sizeof cfg.rs485[0].id, "rs485-1");
  cfg.rs485[0].tx = 15;
  cfg.rs485[0].enabled = false;
  TEST_ASSERT_TRUE(force_first_rs485(def, cfg));
  TEST_ASSERT_TRUE(cfg.rs485[0].enabled);
  TEST_ASSERT_EQUAL_UINT8(15, cfg.rs485[0].tx);
}

// Parses `json` into `doc`.
static JsonVariantConst parse(JsonDocument &doc, const char *json)
{
  TEST_ASSERT_FALSE(deserializeJson(doc, json));
  return doc.as<JsonVariantConst>();
}

// RS485 file: write -> read from scratch -> equal, the exact text, the board UART form and the other board.
void test_bus_rs485_file_round_trip()
{
  BusesConfig a;
  buses_defaults(dk::kSpec, a);
  a.rs485[0].parity = Parity::Even;
  a.rs485[0].stop = StopBits::OneHalf;
  JsonDocument scratch;
  char text[512];
  TEST_ASSERT_GREATER_THAN(0, write_rs485_file(a.rs485[0], "devkit", scratch, text, sizeof text));
  TEST_ASSERT_EQUAL_STRING(R"({"type":"rs485","schema":1,"board":"devkit","name":"RS485","enabled":false,)"
                           R"("uart":1,"tx":17,"rx":18,"de":16,"baud":9600,"parity":"even","stop":1.5})",
                           text);
  JsonDocument doc;
  BusesConfig b = a;
  BusResult r = parse_rs485_file(parse(doc, text), "devkit", "rs485-1", b.rs485[0]);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_TRUE(buses_equal(a, b));
  r = parse_rs485_file(parse(doc, text), "other", "rs485-1", b.rs485[0]);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusError::OtherBoard), static_cast<int>(r.error));
  a.rs485[0].uart = kUartBoard;
  a.rs485[0].tx = a.rs485[0].rx = a.rs485[0].de = kNoGpio;
  TEST_ASSERT_GREATER_THAN(0, write_rs485_file(a.rs485[0], "devkit", scratch, text, sizeof text));
  TEST_ASSERT_NOT_NULL(std::strstr(text, R"("uart":"board","tx":null,"rx":null,"de":null)"));
  r = parse_rs485_file(parse(doc, text), "devkit", "rs485-1", b.rs485[0]);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_TRUE(buses_equal(a, b));
  TEST_ASSERT_EQUAL_UINT(0, write_rs485_file(a.rs485[0], "devkit", scratch, text, 20));
}

// Board-UART default bus (unit kDefaultBusBoardUart): buses_defaults() gives rs485-1 on kUartBoard without GPIOs,
// off; force_first_rs485() enables it; its file keeps "uart":"board" through a write/parse round trip.
void test_bus_board_uart_default()
{
  const DefaultBus bus{ BusKind::Uart, "rs485", false, 0xFF, 0xFF, 0xFF, kDefaultBusBoardUart };
  BoardSpec spec = ws::kSpec;
  spec.default_buses = &bus;
  spec.default_bus_count = 1;
  BusesConfig def;
  buses_defaults(spec, def);
  TEST_ASSERT_EQUAL_UINT8(1, def.rs485_count);
  TEST_ASSERT_EQUAL_STRING("rs485-1", def.rs485[0].id);
  TEST_ASSERT_EQUAL_UINT8(kUartBoard, def.rs485[0].uart);
  TEST_ASSERT_EQUAL_UINT8(kNoGpio, def.rs485[0].tx);
  TEST_ASSERT_EQUAL_UINT8(kNoGpio, def.rs485[0].rx);
  TEST_ASSERT_EQUAL_UINT8(kNoGpio, def.rs485[0].de);
  TEST_ASSERT_FALSE(def.rs485[0].enabled);
  BusesConfig cfg = def;
  TEST_ASSERT_TRUE(force_first_rs485(def, cfg));
  TEST_ASSERT_TRUE(cfg.rs485[0].enabled);
  TEST_ASSERT_EQUAL_UINT8(kUartBoard, cfg.rs485[0].uart);
  JsonDocument scratch;
  char text[512];
  TEST_ASSERT_GREATER_THAN(0, write_rs485_file(cfg.rs485[0], "waveshare-s3-rs485can", scratch, text, sizeof text));
  TEST_ASSERT_NOT_NULL(std::strstr(text, R"("uart":"board","tx":null,"rx":null,"de":null)"));
  JsonDocument doc;
  BusesConfig back = cfg;
  back.rs485[0] = Rs485Bus{};
  const BusResult r = parse_rs485_file(parse(doc, text), "waveshare-s3-rs485can", "rs485-1", back.rs485[0]);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_TRUE(buses_equal(cfg, back));
}

// RS485 file -> claims: the devkit bus takes UART1, TX, RX and DE (active when enabled); the Waveshare board UART
// takes only the board unit (no GPIO); a TX/RX pair on one pin is refused at save with the field of the second pin.
void test_bus_rs485_file_claims()
{
  JsonDocument doc;
  BusesConfig b;
  buses_defaults(dk::kSpec, b);
  BusResult r = parse_rs485_file(parse(doc, R"({"type":"rs485","schema":1,"board":"devkit","enabled":true,)"
                                              R"("uart":1,"tx":17,"rx":18,"de":16,"baud":9600,"parity":"none",)"
                                              R"("stop":1,"name":"Licznik"})"),
                                 "devkit", "rs485-1", b.rs485[0]);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusError::Ok), static_cast<int>(r.error));
  ClaimSet *set = new ClaimSet();
  TEST_ASSERT_TRUE(claims_add_buses(b, *set));
  const ResourceClaims *g = nullptr;
  for (uint8_t i = 0; i < set->group_count; ++i)
  {
    g = std::strcmp(set->groups[i].plugin, "rs485-1") == 0 ? &set->groups[i] : g;
  }
  TEST_ASSERT_NOT_NULL(g);
  TEST_ASSERT_EQUAL_UINT8(4, g->count);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ClaimKind::Uart), static_cast<int>(g->claims[0].kind));
  TEST_ASSERT_EQUAL_UINT8(1, g->claims[0].a);
  TEST_ASSERT_EQUAL_UINT8(17, g->claims[1].a);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinUse::UartTx), static_cast<int>(g->claims[1].use));
  TEST_ASSERT_EQUAL_UINT8(18, g->claims[2].a);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinUse::UartRx), static_cast<int>(g->claims[2].use));
  TEST_ASSERT_EQUAL_UINT8(16, g->claims[3].a);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinUse::UartDe), static_cast<int>(g->claims[3].use));
  TEST_ASSERT_TRUE(g->claims[3].active);
  const ResourceLimits limits = build_limits(dk::kSpec, kMaxRs485Buses, 4, kMaxI2cBuses, kMaxExpanders);
  TEST_ASSERT_EQUAL_UINT8(2, limits.uart);
  AllocResult res = check_resources(dk::kSpec, BoardConfig{}, set->groups, set->group_count, limits);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Ok), static_cast<int>(res.error));

  // Wrong pin pair: RX on the TX pin.
  b.rs485[0].rx = 17;
  *set = ClaimSet{};
  TEST_ASSERT_TRUE(claims_add_buses(b, *set));
  res = check_resources(dk::kSpec, BoardConfig{}, set->groups, set->group_count, limits);
  TEST_ASSERT_NOT_EQUAL(static_cast<int>(AllocError::Ok), static_cast<int>(res.error));
  char field[32];
  claim_field(*set, res, field, sizeof field);
  TEST_ASSERT_EQUAL_STRING("rs485[0].rx", field);

  // Waveshare board UART: only the board unit, no pin claims.
  BusesConfig w;
  buses_defaults(ws::kSpec, w);
  r = parse_rs485_file(parse(doc, R"({"type":"rs485","schema":1,"board":"waveshare-s3-lcd43","enabled":true,)"
                                  R"("uart":"board","tx":null,"rx":null,"de":null,"baud":19200,"parity":"even",)"
                                  R"("stop":1,"name":"RS485"})"),
                       "waveshare-s3-lcd43", "rs485-1", w.rs485[0]);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusError::Ok), static_cast<int>(r.error));
  w.rs485_count = 1;
  *set = ClaimSet{};
  TEST_ASSERT_TRUE(claims_add_buses(w, *set));
  g = nullptr;
  for (uint8_t i = 0; i < set->group_count; ++i)
  {
    g = std::strcmp(set->groups[i].plugin, "rs485-1") == 0 ? &set->groups[i] : g;
  }
  TEST_ASSERT_NOT_NULL(g);
  TEST_ASSERT_EQUAL_UINT8(1, g->count);
  TEST_ASSERT_EQUAL_UINT8(kUartBoard, g->claims[0].a);
  delete set;
}

// I2C file and expander file: write -> read from scratch -> equal; the expander names an own bus.
void test_bus_i2c_and_expander_files_round_trip()
{
  BusesConfig a;
  buses_defaults(dk::kSpec, a);
  a.i2c[0].hz = 400000;
  a.expander_count = 1;
  Expander &e = a.expanders[0];
  std::snprintf(e.id, sizeof e.id, "pcf1");
  std::snprintf(e.name, sizeof e.name, "Wejścia");
  e.chip = I2cChip::Pcf8574A;
  std::snprintf(e.bus, sizeof e.bus, "i2c1");
  e.addr = 0x38;
  e.int_gpio = 5;
  JsonDocument scratch;
  JsonDocument doc;
  char text[512];
  TEST_ASSERT_GREATER_THAN(0, write_i2c_file(a, "devkit", scratch, text, sizeof text));
  TEST_ASSERT_EQUAL_STRING(R"({"type":"i2c","schema":1,"board":"devkit","buses":[{"id":"i2c1","enabled":false,)"
                           R"("sda":8,"scl":9,"hz":400000}]})",
                           text);
  BusesConfig b;
  BusResult r = parse_i2c_file(parse(doc, text), "devkit", b);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_GREATER_THAN(0, write_expander_file(e, "devkit", scratch, text, sizeof text));
  TEST_ASSERT_EQUAL_STRING(R"({"type":"pcf","schema":1,"board":"devkit","name":"Wejścia","chip":"pcf8574a",)"
                           R"("bus":"i2c1","addr":56,"int":5})",
                           text);
  b.expander_count = 1;
  r = parse_expander_file(parse(doc, text), "devkit", "pcf1", b, b.expanders[0]);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusError::Ok), static_cast<int>(r.error));
  b.onewire_count = a.onewire_count;
  b.onewire[0] = a.onewire[0];
  b.rs485_count = a.rs485_count;
  b.rs485[0] = a.rs485[0];
  TEST_ASSERT_TRUE(buses_equal(a, b));
  BusesConfig none;
  r = parse_expander_file(parse(doc, text), "devkit", "pcf1", none, b.expanders[0]);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusError::Bus), static_cast<int>(r.error));
}

// Rule 10 in the body: the baud list (boundaries), the parity and stop names; the field paths.
void test_bus_body_serial_rule10()
{
  JsonDocument doc;
  BusesConfig b;
  const char *const bodies[] = {
    R"({"rs485":[{"enabled":true,"uart":2,"tx":17,"rx":18,"baud":1200,"parity":"odd","stop":2}]})",
    R"({"rs485":[{"enabled":true,"uart":2,"tx":17,"rx":18,"baud":115200,"parity":"none","stop":1}]})",
    R"({"rs485":[{"enabled":true,"uart":2,"tx":17,"rx":18,"baud":1000,"parity":"none","stop":1}]})",
    R"({"rs485":[{"enabled":true,"uart":2,"tx":17,"rx":18,"baud":230400,"parity":"none","stop":1}]})",
    R"({"rs485":[{"enabled":true,"uart":2,"tx":17,"rx":18,"baud":9600,"parity":"mark","stop":1}]})",
    R"({"rs485":[{"enabled":true,"uart":2,"tx":17,"rx":18,"baud":9600,"parity":"none","stop":3}]})",
  };
  const BusError expected[] = {BusError::Ok, BusError::Ok, BusError::Baud, BusError::Baud, BusError::Parity,
                               BusError::Stop};
  const char *const fields[] = {"", "", "rs485[0].baud", "rs485[0].baud", "rs485[0].parity", "rs485[0].stop"};
  for (uint8_t i = 0; i < 6; ++i)
  {
    b = BusesConfig{};
    const BusResult r = parse_buses_body(parse(doc, bodies[i]), b);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(expected[i]), static_cast<int>(r.error));
    TEST_ASSERT_EQUAL_STRING(fields[i], r.field);
  }
  TEST_ASSERT_EQUAL_STRING("prędkość: 1200–115200 b/s", bus_error_text(BusError::Baud));
  TEST_ASSERT_EQUAL_STRING("nieznana parzystość", bus_error_text(BusError::Parity));
  TEST_ASSERT_EQUAL_STRING("nieznana liczba bitów stopu", bus_error_text(BusError::Stop));
  b = BusesConfig{};
  parse_buses_body(parse(doc, bodies[0]), b);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Parity::Odd), static_cast<int>(b.rs485[0].parity));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StopBits::Two), static_cast<int>(b.rs485[0].stop));
  TEST_ASSERT_EQUAL_STRING("rs485-1", b.rs485[0].id);
}

// The lists of GET written back as a PUT body give the same configuration; a list left out keeps the saved one.
void test_bus_body_round_trip_and_keep()
{
  BusesConfig a;
  buses_defaults(dk::kSpec, a);
  JsonDocument out;
  buses_to_json(out.to<JsonObject>(), a);
  BusesConfig b;
  BusResult r = parse_buses_body(out.as<JsonVariantConst>(), b);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_TRUE(buses_equal(a, b));
  JsonDocument doc;
  b = a;
  r = parse_buses_body(parse(doc, R"({"onewire":[]})"), b);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(0, b.onewire_count);
  TEST_ASSERT_EQUAL_UINT8(1, b.rs485_count);
  b = a;
  r = parse_buses_body(parse(doc, R"({"onewire":[{"id":"ow1","enabled":true}]})"), b);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusError::Gpio), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("onewire[0].gpio", r.field);
  r = parse_buses_body(parse(doc, R"({"onewire":{}})"), b);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BusError::NotArray), static_cast<int>(r.error));
}

// Claims of the buses and their field paths: onewire[0].gpio, rs485[0].tx, expanders[0].addr.
void test_bus_claims_field_paths()
{
  BusesConfig b;
  buses_defaults(dk::kSpec, b);
  b.onewire[0].enabled = true;
  b.onewire[0].gpio = 0; // the BOOT button
  ClaimSet *set = new ClaimSet();
  TEST_ASSERT_TRUE(claims_add_buses(b, *set));
  char field[32];
  char text[128];
  AllocResult r = check_resources(dk::kSpec, BoardConfig{}, set->groups, set->group_count, kWide);
  claim_field(*set, r, field, sizeof field);
  TEST_ASSERT_EQUAL_STRING("onewire[0].gpio", field);
  b.onewire[0].gpio = 4;
  b.rs485[0].enabled = true;
  b.rs485[0].tx = 4;
  *set = ClaimSet{};
  claims_add_buses(b, *set);
  r = check_resources(dk::kSpec, BoardConfig{}, set->groups, set->group_count, kWide);
  claim_field(*set, r, field, sizeof field);
  alloc_error_text(r, dk::kSpec, set->groups, set->group_count, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("rs485[0].tx", field);
  TEST_ASSERT_EQUAL_STRING("GPIO4 jest już używany: onewire:ow1", text);
  b.rs485[0].tx = 17;
  b.expander_count = 1;
  std::snprintf(b.expanders[0].id, sizeof b.expanders[0].id, "pcf1");
  std::snprintf(b.expanders[0].bus, sizeof b.expanders[0].bus, "i2c1");
  b.expanders[0].chip = I2cChip::Pcf8575;
  b.expanders[0].addr = 0x30;
  *set = ClaimSet{};
  claims_add_buses(b, *set);
  r = check_resources(dk::kSpec, BoardConfig{}, set->groups, set->group_count, kWide);
  claim_field(*set, r, field, sizeof field);
  TEST_ASSERT_EQUAL_STRING("expanders[0].addr", field);
  delete set;
}

// The Waveshare factory configuration with every ESP32 channel off passes; GPIO6 as an ESP32 input and the
// enabled default 1-Wire bus on it answer Esp32Channel with no field (the 409 case).
void test_bus_waveshare_defaults_pass()
{
  BusesConfig b;
  buses_defaults(ws::kSpec, b);
  Esp32Config esp;
  esp32_config_defaults(ws::kSpec.pins, ws::kSpec.pin_count, ws::kSpec.functions, ws::kSpec.function_count, esp);
  ClaimSet *set = new ClaimSet();
  TEST_ASSERT_TRUE(claims_add_esp32(esp, *set));
  TEST_ASSERT_TRUE(claims_add_buses(b, *set));
  const ResourceLimits limits = build_limits(ws::kSpec, 0, 1, 0, 0);
  TEST_ASSERT_EQUAL_UINT8(1, limits.onewire);
  AllocResult r = check_resources(ws::kSpec, BoardConfig{}, set->groups, set->group_count, limits);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Ok), static_cast<int>(r.error));
  esp.ch[0].v[kEspFieldMode] = static_cast<int32_t>(Esp32Mode::Din);
  b.onewire[0].enabled = true;
  *set = ClaimSet{};
  claims_add_esp32(esp, *set);
  claims_add_buses(b, *set);
  r = check_resources(ws::kSpec, BoardConfig{}, set->groups, set->group_count, limits);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Esp32Channel), static_cast<int>(r.error));
  char field[32];
  claim_field(*set, r, field, sizeof field);
  TEST_ASSERT_EQUAL_STRING("onewire[0].gpio", field);
  delete set;
}

// Free UART units: the Waveshare board UART holds UART1, an RS485 claim holds its unit; usage counts the board UART.
void test_res_uart_units_and_usage()
{
  uint8_t units[4];
  TEST_ASSERT_EQUAL_UINT(1, free_uart_units(ws::kSpec, nullptr, 0, units, 4));
  TEST_ASSERT_EQUAL_UINT8(2, units[0]);
  TEST_ASSERT_EQUAL_UINT(2, free_uart_units(dk::kSpec, nullptr, 0, units, 4));
  const Claim u2[] = {res(ClaimKind::Uart, 2), res(ClaimKind::RmtPair, 0), res(ClaimKind::I2cController, 0)};
  const ResourceClaims g[] = {group("rs485-1", u2, 3)};
  TEST_ASSERT_EQUAL_UINT(1, free_uart_units(dk::kSpec, g, 1, units, 4));
  TEST_ASSERT_EQUAL_UINT8(1, units[0]);
  const BusUsageCount ws_use = count_bus_usage(ws::kSpec, g, 1);
  TEST_ASSERT_EQUAL_UINT8(2, ws_use.uart);
  TEST_ASSERT_EQUAL_UINT8(1, ws_use.onewire);
  TEST_ASSERT_EQUAL_UINT8(1, ws_use.i2c);
  TEST_ASSERT_EQUAL_UINT8(1, count_bus_usage(dk::kSpec, g, 1).uart);
  TEST_ASSERT_EQUAL_UINT8(1, count_bus_usage(ws::kSpec, nullptr, 0).uart);
}

// Invalid bus file keeps its place (Z-863 A4-06): placeholder disabled, defaults, positional id.
void test_rs485_placeholder()
{
  board_model::Rs485Bus b;
  b.enabled = true;
  b.baud = 1200;
  std::snprintf(b.name, sizeof b.name, "%s", "x");
  board_model::rs485_placeholder(0, b);
  TEST_ASSERT_EQUAL_STRING("rs485-1", b.id);
  TEST_ASSERT_FALSE(b.enabled);
  TEST_ASSERT_EQUAL_UINT32(9600u, b.baud);
  TEST_ASSERT_EQUAL_STRING("", b.name);
  board_model::rs485_placeholder(1, b);
  TEST_ASSERT_EQUAL_STRING("rs485-2", b.id);
}

// Board function change (Z-874 A4-03): an enabled own I2C bus on the microSD pins blocks mode "sd" (FunctionBusy,
// its group named), mode "gpio" keeps it, a disabled bus does not block, and an earlier unrelated error does not
// hide the conflict.
void test_function_change_conflict()
{
  namespace ws = board_spec::waveshare_s3_lcd43;
  BusesConfig b;
  buses_defaults(ws::kSpec, b);
  b.i2c_count = 1;
  std::snprintf(b.i2c[0].id, sizeof b.i2c[0].id, "i2c1");
  b.i2c[0].enabled = true;
  b.i2c[0].sda = 11;
  b.i2c[0].scl = 12;
  BoardConfig gpio{};
  BoardConfig sd{};
  sd.mode[0] = 1;
  ClaimSet *set = new ClaimSet();
  TEST_ASSERT_TRUE(claims_add_buses(b, *set));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Ok),
                        static_cast<int>(function_change_conflict(ws::kSpec, gpio, *set, kWide).error));
  *set = ClaimSet{};
  TEST_ASSERT_TRUE(claims_add_buses(b, *set));
  const AllocResult r = function_change_conflict(ws::kSpec, sd, *set, kWide);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::FunctionBusy), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ClaimList::I2c), static_cast<int>(set->list[r.plugin]));
  b.i2c[0].enabled = false;
  *set = ClaimSet{};
  TEST_ASSERT_TRUE(claims_add_buses(b, *set));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Ok),
                        static_cast<int>(function_change_conflict(ws::kSpec, sd, *set, kWide).error));
  // An earlier group with its own error (1-Wire on the BOOT pin, a board role) leaves the check; the I2C conflict
  // still shows.
  b.i2c[0].enabled = true;
  b.onewire[0].enabled = true;
  b.onewire[0].gpio = 0;
  *set = ClaimSet{};
  TEST_ASSERT_TRUE(claims_add_buses(b, *set));
  TEST_ASSERT_NOT_EQUAL(static_cast<int>(AllocError::Ok),
                        static_cast<int>(check_resources(ws::kSpec, gpio, set->groups, set->group_count, kWide).error));
  const AllocResult r2 = function_change_conflict(ws::kSpec, sd, *set, kWide);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::FunctionBusy), static_cast<int>(r2.error));
  char text[160] = {};
  function_change_text(r2, *set, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("GPIO11 używa „i2c” – wyłącz albo przenieś tę magistralę, "
                           "zanim zmienisz funkcję płytki",
                           text);
  function_change_text(AllocResult{}, *set, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("GPIO0 używa „?” – wyłącz albo przenieś tę magistralę, "
                           "zanim zmienisz funkcję płytki",
                           text);
  function_change_text(r2, *set, nullptr, 0);
  delete set;
}

// Own I2C bus claims at run time (Z-863 A4-03): SDA on a role pin (BOOT) fails its group, a valid bus does not, and
// the next group's error still shows after the first failing group left the check.
void test_claim_conflicts_i2c()
{
  BusesConfig b;
  buses_defaults(dk::kSpec, b);
  b.i2c_count = 1;
  std::snprintf(b.i2c[0].id, sizeof b.i2c[0].id, "i2c1");
  b.i2c[0].enabled = true;
  b.i2c[0].sda = 8;
  b.i2c[0].scl = 9;
  ClaimSet *set = new ClaimSet();
  TEST_ASSERT_TRUE(claims_add_buses(b, *set));
  AllocError err[kMaxClaimGroups];
  claim_conflicts(dk::kSpec, BoardConfig{}, *set, kWide, err);
  for (uint8_t g = 0; g < set->group_count; ++g)
  {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(AllocError::Ok), static_cast<int>(err[g]));
  }
  b.i2c[0].sda = 0; // the BOOT button
  b.onewire[0].enabled = true;
  b.onewire[0].gpio = 0;
  *set = ClaimSet{};
  TEST_ASSERT_TRUE(claims_add_buses(b, *set));
  claim_conflicts(dk::kSpec, BoardConfig{}, *set, kWide, err);
  uint8_t failed = 0;
  bool i2c_failed = false;
  for (uint8_t g = 0; g < set->group_count; ++g)
  {
    failed = static_cast<uint8_t>(failed + (err[g] != AllocError::Ok ? 1 : 0));
    i2c_failed = i2c_failed || (set->list[g] == ClaimList::I2c && err[g] != AllocError::Ok);
  }
  TEST_ASSERT_TRUE(i2c_failed);
  TEST_ASSERT_EQUAL_UINT8(2, failed);
  delete set;
}

// Runs every test of this file.
// channel_config_changed: equal = false; availability, pin, mode or one option (pull-up) = true.
void test_channel_config_changed()
{
  plugins::Esp32Channel a;
  a.gpio = 5;
  a.v[plugins::kEspFieldMode] = 1;
  plugins::Esp32Channel b = a;
  TEST_ASSERT_FALSE(plugins::channel_config_changed(a, true, b, true));
  TEST_ASSERT_TRUE(plugins::channel_config_changed(a, true, b, false));
  b.gpio = 6;
  TEST_ASSERT_TRUE(plugins::channel_config_changed(a, true, b, true));
  b = a;
  b.v[plugins::kEspFieldMode] = 2;
  TEST_ASSERT_TRUE(plugins::channel_config_changed(a, true, b, true));
  b = a;
  b.v[plugins::kEspFieldPullup] = 1;
  TEST_ASSERT_TRUE(plugins::channel_config_changed(a, true, b, true));
}

// Plugin file paths: only "/plugins/<name>" below the length limit; no subdirectory, no "." or "..".
void test_plugin_path_ok()
{
  TEST_ASSERT_TRUE(plugins::plugin_path_ok("/plugins/mqtt.json", 32));
  TEST_ASSERT_FALSE(plugins::plugin_path_ok("/plugins/../config.json", 32));
  TEST_ASSERT_FALSE(plugins::plugin_path_ok("/plugins/..", 32));
  TEST_ASSERT_FALSE(plugins::plugin_path_ok("/plugins/.", 32));
  TEST_ASSERT_FALSE(plugins::plugin_path_ok("/plugins/a/b.json", 32));
  TEST_ASSERT_FALSE(plugins::plugin_path_ok("/plugins/", 32));
  TEST_ASSERT_FALSE(plugins::plugin_path_ok("/other/mqtt.json", 32));
  TEST_ASSERT_FALSE(plugins::plugin_path_ok(nullptr, 32));
  TEST_ASSERT_TRUE(plugins::plugin_path_ok("/plugins/abc", 13));
  TEST_ASSERT_FALSE(plugins::plugin_path_ok("/plugins/abcd", 13));
}

// PCF8574 / PCF8575 address range 0x20-0x27 at and around both ends.
void test_pcf8574_range_bounds()
{
  using board_model::I2cChip;
  TEST_ASSERT_FALSE(board_model::chip_addr_ok(I2cChip::Pcf8574, 0x1F));
  TEST_ASSERT_TRUE(board_model::chip_addr_ok(I2cChip::Pcf8574, 0x20));
  TEST_ASSERT_TRUE(board_model::chip_addr_ok(I2cChip::Pcf8574, 0x27));
  TEST_ASSERT_FALSE(board_model::chip_addr_ok(I2cChip::Pcf8574, 0x28));
  TEST_ASSERT_TRUE(board_model::chip_addr_ok(I2cChip::Pcf8575, 0x20));
  TEST_ASSERT_FALSE(board_model::chip_addr_ok(I2cChip::Pcf8575, 0x28));
}

// PCF8574A address range 0x38-0x3F at and around both ends.
void test_pcf8574a_range_bounds()
{
  using board_model::I2cChip;
  TEST_ASSERT_FALSE(board_model::chip_addr_ok(I2cChip::Pcf8574A, 0x37));
  TEST_ASSERT_TRUE(board_model::chip_addr_ok(I2cChip::Pcf8574A, 0x38));
  TEST_ASSERT_TRUE(board_model::chip_addr_ok(I2cChip::Pcf8574A, 0x3F));
  TEST_ASSERT_FALSE(board_model::chip_addr_ok(I2cChip::Pcf8574A, 0x40));
}

// serialize_fit: a text of cap - 1 characters fits with its NUL; cap equal to the length does not.
void test_serialize_fit_exact_cap_minus_one()
{
  JsonDocument doc;
  doc["a"] = 1; // {"a":1} = 7 characters
  char out[8] = {};
  TEST_ASSERT_EQUAL_size_t(7, plugins::serialize_fit(doc, out, 8));
  TEST_ASSERT_EQUAL_STRING("{\"a\":1}", out);
  char small[7] = {'x', '\0'};
  TEST_ASSERT_EQUAL_size_t(0, plugins::serialize_fit(doc, small, 7));
  TEST_ASSERT_EQUAL_STRING("x", small);
}

// serialize_fit: cap 0 never fits and writes nothing.
void test_serialize_fit_zero_cap()
{
  JsonDocument doc;
  doc["a"] = 1;
  char out[1] = {'x'};
  TEST_ASSERT_EQUAL_size_t(0, plugins::serialize_fit(doc, out, 0));
  TEST_ASSERT_EQUAL_CHAR('x', out[0]);
  TEST_ASSERT_FALSE(plugins::json_fits(doc, 0));
}

// serialize_fit: a text far longer than cap leaves the buffer untouched.
void test_serialize_fit_too_long_writes_nothing()
{
  JsonDocument doc;
  doc["long"] = "0123456789abcdef";
  char out[10] = "untouched";
  TEST_ASSERT_EQUAL_size_t(0, plugins::serialize_fit(doc, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("untouched", out);
}

// write_file_header: clears the document and writes type, name, schema, board in that order.
void test_file_header_fields()
{
  JsonDocument doc;
  doc["old"] = true;
  plugins::write_file_header(doc, "mqtt", "Kanały", 2, "board-x");
  char out[96] = {};
  serializeJson(doc, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("{\"type\":\"mqtt\",\"name\":\"Kanały\",\"schema\":2,\"board\":\"board-x\"}", out);
}

// Test runner.
int main(int, char **)
{
  UNITY_BEGIN();
  // I2C owner
  RUN_TEST(test_i2c_owner_board_device);
  RUN_TEST(test_i2c_owner_exact_boundary_last);
  RUN_TEST(test_i2c_owner_exact_boundary_first);
  RUN_TEST(test_i2c_owner_just_outside_range);
  RUN_TEST(test_i2c_owner_unknown);
  RUN_TEST(test_i2c_owner_plugin_wins_over_board);
  RUN_TEST(test_i2c_owner_no_ranges);
  // I2C scan list
  RUN_TEST(test_i2c_addr_chunk_exact_text);
  RUN_TEST(test_i2c_addr_chunk_empty);
  RUN_TEST(test_i2c_addr_chunk_capacity_boundary);
  RUN_TEST(test_i2c_addr_chunk_full_bus_split);
  // Board types
  RUN_TEST(test_board_types_role_none_is_zero);
  RUN_TEST(test_board_types_cap_constants);
  RUN_TEST(test_board_types_pin_struct_size);
  // Pin allocation
  RUN_TEST(test_pin_alloc_with_role_rejected);
  RUN_TEST(test_pin_alloc_not_in_table_rejected);
  RUN_TEST(test_pin_alloc_free_pin_din_ok);
  RUN_TEST(test_pin_alloc_free_pin_adc_ok);
  RUN_TEST(test_pin_alloc_sd_pin_in_gpio_mode_ok);
  RUN_TEST(test_pin_alloc_sd_pin_in_sd_mode_rejected);
  RUN_TEST(test_pin_alloc_sd_pin_adc_rejected);
  RUN_TEST(test_pin_alloc_strapping_as_output_rejected);
  RUN_TEST(test_pin_alloc_strapping_as_input_ok);
  RUN_TEST(test_pin_alloc_function_pin_uses_gpio_caps);
  RUN_TEST(test_pin_alloc_gpio_mode_found_by_name);
  RUN_TEST(test_pin_alloc_function_mode_out_of_range_busy);
  RUN_TEST(test_pin_alloc_role_pin_without_function_rejected);
  RUN_TEST(test_pin_alloc_function_mode_is_gpio);
  RUN_TEST(test_pin_alloc_onewire_on_capable_pin_ok);
  RUN_TEST(test_pin_alloc_onewire_without_cap_rejected);
  RUN_TEST(test_pin_alloc_onewire_on_strapping_rejected);
  // Target parsing
  RUN_TEST(test_target_parse_ok);
  RUN_TEST(test_target_parse_empty_is_ok);
  RUN_TEST(test_target_parse_no_slash);
  RUN_TEST(test_target_parse_bad_char);
  RUN_TEST(test_target_parse_too_long_total);
  RUN_TEST(test_target_parse_part_too_long);
  RUN_TEST(test_target_parse_part_empty);
  RUN_TEST(test_target_parse_max_length_ok);
  // Threshold with hysteresis
  RUN_TEST(test_threshold_value_above_high);
  RUN_TEST(test_threshold_value_below_low);
  RUN_TEST(test_threshold_hysteresis_zone_no_change);
  RUN_TEST(test_threshold_hysteresis_sticky);
  // Event merging
  RUN_TEST(test_edge_merge_first_event);
  RUN_TEST(test_edge_merge_same_value_no_edge);
  RUN_TEST(test_edge_merge_counts_edges);
  RUN_TEST(test_edge_merge_take_clears);
  RUN_TEST(test_edge_merge_take_when_empty);
  RUN_TEST(test_edge_submit_posts_and_clears);
  RUN_TEST(test_edge_submit_idle_without_pending);
  RUN_TEST(test_edge_submit_failed_insert_is_retained);
  RUN_TEST(test_edge_submit_retries_on_next_call);
  RUN_TEST(test_edge_submit_merges_while_retained);
  RUN_TEST(test_edge_submit_short_press_survives_full_queue);
  RUN_TEST(test_edge_submit_new_event_after_post);
  // Debounce
  RUN_TEST(test_debounce_confirms_after_stable_ms);
  RUN_TEST(test_debounce_zero_passes_through);
  RUN_TEST(test_din_filter_kind_by_type);
  RUN_TEST(test_din_channel_filter_offer_and_changes);
  RUN_TEST(test_din_channel_filter_inertia_and_lua);
  RUN_TEST(test_pin_clock_cadence_on_pass_grid);
  RUN_TEST(test_pin_clock_late_within_tolerance);
  RUN_TEST(test_pin_clock_late_beyond_tolerance);
  RUN_TEST(test_pin_gap_start_grace);
  RUN_TEST(test_pin_clock_zero_tolerance);
  RUN_TEST(test_pin_pass_max);
  RUN_TEST(test_pin_pass_cpu);
  RUN_TEST(test_pin_pass_cpu_long_and_late);
  RUN_TEST(test_pin_pass_own);
  RUN_TEST(test_pin_bindings_stale);
  RUN_TEST(test_copy_targets_seq);
  RUN_TEST(test_port_hint_usable);
  RUN_TEST(test_pin_clock_zero_period_and_wrap);
  RUN_TEST(test_debounce_resets_on_glitch);
  RUN_TEST(test_debounce_false_to_true_change);
  RUN_TEST(test_debounce_invert);
  // FieldSpec
  RUN_TEST(test_field_spec_bool_ok);
  RUN_TEST(test_field_spec_int_range);
  RUN_TEST(test_field_spec_enum_ok);
  RUN_TEST(test_field_spec_gpio_negative_rejected);
  // Instance file
  RUN_TEST(test_instance_file_ok);
  RUN_TEST(test_instance_file_wrong_board);
  RUN_TEST(test_instance_file_missing_type);
  RUN_TEST(test_instance_file_missing_board);
  RUN_TEST(test_instance_file_unknown_type_is_not_error);
  RUN_TEST(test_res_rule1_not_in_table);
  RUN_TEST(test_res_rule2_role_and_function);
  RUN_TEST(test_res_rule3_caps);
  RUN_TEST(test_effective_pin_caps_function_gpio_mode);
  RUN_TEST(test_res_rule4_strapping);
  RUN_TEST(test_res_rule5_no_pull);
  RUN_TEST(test_res_rule6_pin_taken);
  RUN_TEST(test_res_rule7_counts);
  RUN_TEST(test_res_rule8_uart_units);
  RUN_TEST(test_res_rule9_i2c_addresses);
  RUN_TEST(test_res_rule11_analog_limit);
  RUN_TEST(test_res_rule11_value_channel);
  RUN_TEST(test_res_esp32_channel_owner);
  RUN_TEST(test_res_boot_conflict_both_listed);
  RUN_TEST(test_bus_defaults_from_spec);
  RUN_TEST(test_bus_force_first_rs485_defaults);
  RUN_TEST(test_bus_board_uart_default);
  RUN_TEST(test_bus_force_first_rs485_enabled_kept);
  RUN_TEST(test_bus_force_first_rs485_no_default);
  RUN_TEST(test_bus_rs485_file_round_trip);
  RUN_TEST(test_bus_rs485_file_claims);
  RUN_TEST(test_bus_i2c_and_expander_files_round_trip);
  RUN_TEST(test_bus_body_serial_rule10);
  RUN_TEST(test_bus_body_round_trip_and_keep);
  RUN_TEST(test_bus_claims_field_paths);
  RUN_TEST(test_bus_waveshare_defaults_pass);
  RUN_TEST(test_res_uart_units_and_usage);
  RUN_TEST(test_channel_config_changed);
  RUN_TEST(test_plugin_path_ok);
  RUN_TEST(test_rs485_placeholder);
  RUN_TEST(test_claim_conflicts_i2c);
  RUN_TEST(test_function_change_conflict);
  RUN_TEST(test_pcf8574_range_bounds);
  RUN_TEST(test_pcf8574a_range_bounds);
  RUN_TEST(test_serialize_fit_exact_cap_minus_one);
  RUN_TEST(test_serialize_fit_zero_cap);
  RUN_TEST(test_serialize_fit_too_long_writes_nothing);
  RUN_TEST(test_file_header_fields);
  return UNITY_END();
}
