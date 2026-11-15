// Purpose: host tests of the board configuration `/plugins/board.json` (lib/plugins/plugins_model
// board_config) and of the file-write hand-off between an HTTP handler and the plugin host task
// (file_request).  Run on the PC: pio test -e native.
#include <unity.h>

#include <ArduinoJson.h>

#include <cstring>

#include "board_config.h"
#include "board_types.h"
#include "file_request.h"

using namespace board_model;
using namespace plugins;

namespace
{

// Test board: one function "sd" with modes gpio (default) and sd, one "can" with modes off/can/gpio.
const char *const kSdModes[] = {"gpio", "sd"};
const uint8_t kSdPins[] = {11, 12, 13};
const char *const kCanModes[] = {"off", "can", "gpio"};
const uint8_t kCanPins[] = {19, 20};
const BoardFunction kFns[] = {
    {"sd", "microSD", kSdModes, 2, kSdPins, 3, kCapDin | kCapDout, ""},
    {"can", "CAN", kCanModes, 3, kCanPins, 2, kCapDin, ""},
};
constexpr uint8_t kFnCount = 2;
constexpr const char *kBoard = "test-board";

// Parses `text` into `doc`; fails the test on a JSON syntax error.
void parse(JsonDocument &doc, const char *text)
{
  TEST_ASSERT_TRUE(deserializeJson(doc, text) == DeserializationError::Ok);
}

} // namespace

void setUp() {}
void tearDown() {}

// ---------------------------------------------------------------------------
// Board configuration
// ---------------------------------------------------------------------------

// Every function starts in its first mode.
void test_board_config_defaults_first_mode()
{
  const BoardConfig cfg = board_config_defaults();
  TEST_ASSERT_EQUAL_UINT8(0, cfg.mode[0]);
  TEST_ASSERT_EQUAL_UINT8(0, cfg.mode[1]);
}

// A PUT body changes only the listed function.
void test_board_config_apply_changes_listed_function()
{
  JsonDocument doc;
  parse(doc, R"({"functions":{"sd":"sd"}})");
  BoardConfig cfg;
  cfg.mode[1] = 1;
  const BoardConfigResult r = board_config_apply(doc.as<JsonVariantConst>(), kFns, kFnCount, cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(1, cfg.mode[0]);
  TEST_ASSERT_EQUAL_UINT8(1, cfg.mode[1]);
}

// An empty "functions" object is valid and changes nothing.
void test_board_config_apply_empty_functions()
{
  JsonDocument doc;
  parse(doc, R"({"functions":{}})");
  BoardConfig cfg;
  cfg.mode[0] = 1;
  const BoardConfigResult r = board_config_apply(doc.as<JsonVariantConst>(), kFns, kFnCount, cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(1, cfg.mode[0]);
}

// A body without "functions" (or with a non-object) is refused.
void test_board_config_apply_missing_functions()
{
  JsonDocument doc;
  parse(doc, R"({"sd":"sd"})");
  BoardConfig cfg;
  BoardConfigResult r = board_config_apply(doc.as<JsonVariantConst>(), kFns, kFnCount, cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardConfigError::MissingFunctions), static_cast<int>(r.error));
  parse(doc, R"({"functions":"sd"})");
  r = board_config_apply(doc.as<JsonVariantConst>(), kFns, kFnCount, cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardConfigError::MissingFunctions), static_cast<int>(r.error));
}

// A document that is not an object is refused.
void test_board_config_apply_not_object()
{
  JsonDocument doc;
  parse(doc, R"([1,2])");
  BoardConfig cfg;
  const BoardConfigResult r = board_config_apply(doc.as<JsonVariantConst>(), kFns, kFnCount, cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardConfigError::NotObject), static_cast<int>(r.error));
}

// An unknown function id is refused and nothing changes.
void test_board_config_apply_unknown_function()
{
  JsonDocument doc;
  parse(doc, R"({"functions":{"sd":"sd","usb":"on"}})");
  BoardConfig cfg;
  const BoardConfigResult r = board_config_apply(doc.as<JsonVariantConst>(), kFns, kFnCount, cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardConfigError::UnknownFunction), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(kNoFunction, r.function);
  TEST_ASSERT_EQUAL_UINT8(0, cfg.mode[0]);
}

// A mode that is not text names the function and changes nothing.
void test_board_config_apply_mode_not_text()
{
  JsonDocument doc;
  parse(doc, R"({"functions":{"can":1}})");
  BoardConfig cfg;
  const BoardConfigResult r = board_config_apply(doc.as<JsonVariantConst>(), kFns, kFnCount, cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardConfigError::ModeNotText), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(1, r.function);
}

// An unknown mode names the function; an earlier valid entry in the same body is not applied.
void test_board_config_apply_unknown_mode_is_atomic()
{
  JsonDocument doc;
  parse(doc, R"({"functions":{"sd":"sd","can":"CAN"}})");
  BoardConfig cfg;
  const BoardConfigResult r = board_config_apply(doc.as<JsonVariantConst>(), kFns, kFnCount, cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardConfigError::UnknownMode), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(1, r.function);
  TEST_ASSERT_EQUAL_UINT8(0, cfg.mode[0]);
}

// A valid file gives its modes; functions missing from the file keep the default.
void test_board_config_parse_ok()
{
  JsonDocument doc;
  parse(doc, R"({"board":"test-board","functions":{"can":"gpio"}})");
  BoardConfig cfg;
  cfg.mode[0] = 1;
  const BoardConfigResult r = board_config_parse(doc.as<JsonVariantConst>(), kBoard, kFns, kFnCount, cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(0, cfg.mode[0]);
  TEST_ASSERT_EQUAL_UINT8(2, cfg.mode[1]);
}

// A file from another board is refused and gives the defaults.
void test_board_config_parse_other_board()
{
  JsonDocument doc;
  parse(doc, R"({"board":"other","functions":{"sd":"sd"}})");
  BoardConfig cfg;
  cfg.mode[0] = 1;
  const BoardConfigResult r = board_config_parse(doc.as<JsonVariantConst>(), kBoard, kFns, kFnCount, cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardConfigError::OtherBoard), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(0, cfg.mode[0]);
}

// A file without "board" is refused.
void test_board_config_parse_missing_board()
{
  JsonDocument doc;
  parse(doc, R"({"functions":{"sd":"sd"}})");
  BoardConfig cfg;
  const BoardConfigResult r = board_config_parse(doc.as<JsonVariantConst>(), kBoard, kFns, kFnCount, cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardConfigError::MissingBoard), static_cast<int>(r.error));
}

// A file with an unknown mode gives the defaults, not a half-applied configuration.
void test_board_config_parse_bad_mode_gives_defaults()
{
  JsonDocument doc;
  parse(doc, R"({"board":"test-board","functions":{"sd":"sd","can":"x"}})");
  BoardConfig cfg;
  const BoardConfigResult r = board_config_parse(doc.as<JsonVariantConst>(), kBoard, kFns, kFnCount, cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardConfigError::UnknownMode), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(0, cfg.mode[0]);
}

// The written text is exact and lists every function.
void test_board_config_write_exact_text()
{
  BoardConfig cfg;
  cfg.mode[0] = 1;
  cfg.mode[1] = 2;
  JsonDocument scratch;
  char out[128] = {};
  const std::size_t n = board_config_write(cfg, kBoard, kFns, kFnCount, scratch, out, sizeof out);
  const char *expected = R"({"board":"test-board","functions":{"sd":"sd","can":"gpio"}})";
  TEST_ASSERT_EQUAL_STRING(expected, out);
  TEST_ASSERT_EQUAL_UINT(std::strlen(expected), n);
}

// The text fits exactly (length + NUL == cap) but not one byte less.
void test_board_config_write_capacity_limit()
{
  BoardConfig cfg;
  JsonDocument scratch;
  const char *expected = R"({"board":"test-board","functions":{"sd":"gpio","can":"off"}})";
  const std::size_t len = std::strlen(expected);
  char out[128] = {};
  TEST_ASSERT_EQUAL_UINT(len, board_config_write(cfg, kBoard, kFns, kFnCount, scratch, out, len + 1));
  TEST_ASSERT_EQUAL_STRING(expected, out);
  TEST_ASSERT_EQUAL_UINT(0, board_config_write(cfg, kBoard, kFns, kFnCount, scratch, out, len));
}

// A mode index outside the function's modes is not written.
void test_board_config_write_bad_mode_index()
{
  BoardConfig cfg;
  cfg.mode[0] = 5;
  JsonDocument scratch;
  char out[128] = {};
  TEST_ASSERT_EQUAL_UINT(0, board_config_write(cfg, kBoard, kFns, kFnCount, scratch, out, sizeof out));
}

// Save → state from scratch → load gives the saved modes.
void test_board_config_write_then_parse_round_trip()
{
  BoardConfig saved;
  saved.mode[0] = 1;
  saved.mode[1] = 1;
  JsonDocument scratch;
  char out[128] = {};
  TEST_ASSERT_TRUE(board_config_write(saved, kBoard, kFns, kFnCount, scratch, out, sizeof out) > 0);
  JsonDocument doc;
  parse(doc, out);
  BoardConfig loaded;
  const BoardConfigResult r = board_config_parse(doc.as<JsonVariantConst>(), kBoard, kFns, kFnCount, loaded);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_TRUE(board_config_equal(saved, loaded, kFnCount));
}

// Equality compares only the functions of the board.
void test_board_config_equal()
{
  BoardConfig a;
  BoardConfig b;
  TEST_ASSERT_TRUE(board_config_equal(a, b, kFnCount));
  b.mode[1] = 1;
  TEST_ASSERT_FALSE(board_config_equal(a, b, kFnCount));
  TEST_ASSERT_TRUE(board_config_equal(a, b, 1));
}

// ---------------------------------------------------------------------------
// File-write hand-off
// ---------------------------------------------------------------------------

// Claim → publish → owner sees the request → complete → requester reads the result.
void test_file_request_full_cycle()
{
  FileRequestSlot slot;
  uint32_t id = 0;
  TEST_ASSERT_FALSE(slot.pending(id));
  TEST_ASSERT_TRUE(slot.try_claim());
  const uint32_t req = slot.publish();
  TEST_ASSERT_NOT_EQUAL(0, req);
  uint8_t out = 0;
  TEST_ASSERT_FALSE(slot.result(req, out));
  TEST_ASSERT_TRUE(slot.pending(id));
  TEST_ASSERT_EQUAL_UINT32(req, id);
  slot.complete(id, 7);
  TEST_ASSERT_FALSE(slot.pending(id));
  TEST_ASSERT_TRUE(slot.result(req, out));
  TEST_ASSERT_EQUAL_UINT8(7, out);
}

// A second claim fails while the first one is held.
void test_file_request_claim_is_exclusive()
{
  FileRequestSlot slot;
  TEST_ASSERT_TRUE(slot.try_claim());
  TEST_ASSERT_FALSE(slot.try_claim());
  slot.cancel_claim();
  TEST_ASSERT_TRUE(slot.try_claim());
}

// A cancelled claim publishes nothing.
void test_file_request_cancel_publishes_nothing()
{
  FileRequestSlot slot;
  TEST_ASSERT_TRUE(slot.try_claim());
  slot.cancel_claim();
  uint32_t id = 0;
  TEST_ASSERT_FALSE(slot.pending(id));
}

// A request the requester stopped waiting for blocks new claims until the owner completes it.
void test_file_request_busy_until_completed()
{
  FileRequestSlot slot;
  TEST_ASSERT_TRUE(slot.try_claim());
  const uint32_t first = slot.publish();
  TEST_ASSERT_FALSE(slot.try_claim());
  slot.complete(first, 1);
  TEST_ASSERT_TRUE(slot.try_claim());
  const uint32_t second = slot.publish();
  TEST_ASSERT_NOT_EQUAL(first, second);
}

// After a newer request completed, the result of the older one is no longer reported.
void test_file_request_old_result_gone()
{
  FileRequestSlot slot;
  TEST_ASSERT_TRUE(slot.try_claim());
  const uint32_t first = slot.publish();
  slot.complete(first, 1);
  TEST_ASSERT_TRUE(slot.try_claim());
  const uint32_t second = slot.publish();
  slot.complete(second, 2);
  uint8_t out = 0;
  TEST_ASSERT_FALSE(slot.result(first, out));
  TEST_ASSERT_TRUE(slot.result(second, out));
  TEST_ASSERT_EQUAL_UINT8(2, out);
}

// Cancel before the owner starts (Z-863 A4-05): the owner must not do it; a second request is a fresh decision.
void test_file_request_cancel_before_start()
{
  FileRequestSlot slot;
  TEST_ASSERT_TRUE(slot.try_claim());
  const uint32_t req = slot.publish();
  TEST_ASSERT_TRUE(slot.cancel(req));
  uint32_t id = 0;
  TEST_ASSERT_TRUE(slot.pending(id));
  TEST_ASSERT_FALSE(slot.start(id));
  TEST_ASSERT_FALSE(slot.cancel(req));
  slot.complete(id, 9);
  TEST_ASSERT_FALSE(slot.pending(id));
  TEST_ASSERT_TRUE(slot.try_claim());
  const uint32_t next = slot.publish();
  TEST_ASSERT_TRUE(slot.start(next));
}

// Cancel after the owner started (Z-863 A4-05): the cancel fails and the real result arrives.
void test_file_request_cancel_after_start()
{
  FileRequestSlot slot;
  TEST_ASSERT_TRUE(slot.try_claim());
  const uint32_t req = slot.publish();
  uint32_t id = 0;
  TEST_ASSERT_TRUE(slot.pending(id));
  TEST_ASSERT_TRUE(slot.start(id));
  TEST_ASSERT_FALSE(slot.cancel(req));
  TEST_ASSERT_FALSE(slot.start(id));
  slot.complete(id, 3);
  uint8_t out = 0;
  TEST_ASSERT_TRUE(slot.result(req, out));
  TEST_ASSERT_EQUAL_UINT8(3, out);
}

// Runs every test of this suite.
// Optimistic lock of PUT /api/board/buses: no "rev" passes, the same rev passes, another or a text does not.
void test_board_rev_matches()
{
  JsonDocument doc;
  deserializeJson(doc, "{}");
  TEST_ASSERT_TRUE(board_model::board_rev_matches(doc.as<JsonVariantConst>(), 7));
  deserializeJson(doc, R"({"rev":7})");
  TEST_ASSERT_TRUE(board_model::board_rev_matches(doc.as<JsonVariantConst>(), 7));
  deserializeJson(doc, R"({"rev":8})");
  TEST_ASSERT_FALSE(board_model::board_rev_matches(doc.as<JsonVariantConst>(), 7));
  deserializeJson(doc, R"({"rev":"7"})");
  TEST_ASSERT_FALSE(board_model::board_rev_matches(doc.as<JsonVariantConst>(), 7));
}

// board_config_fill gives the document board_config_write serialises (Z-743: the backup writes it into its reply);
// a mode index out of range fails both.
void test_board_config_fill_matches_write()
{
  BoardConfig cfg;
  cfg.mode[1] = 2;
  JsonDocument scratch;
  char out[128] = {};
  const std::size_t n = board_config_write(cfg, kBoard, kFns, kFnCount, scratch, out, sizeof out);
  JsonDocument filled;
  TEST_ASSERT_TRUE(board_config_fill(cfg, kBoard, kFns, kFnCount, filled));
  char again[128] = {};
  TEST_ASSERT_EQUAL_UINT(n, serializeJson(filled, again, sizeof again));
  TEST_ASSERT_EQUAL_STRING(out, again);
  TEST_ASSERT_EQUAL_UINT(0, board_config_write(cfg, kBoard, kFns, kFnCount, scratch, nullptr, sizeof out));
  TEST_ASSERT_EQUAL_UINT(0, board_config_write(cfg, kBoard, kFns, kFnCount, scratch, out, 0));
  cfg.mode[0] = 5;
  TEST_ASSERT_FALSE(board_config_fill(cfg, kBoard, kFns, kFnCount, filled));
  TEST_ASSERT_FALSE(board_config_fill(cfg, kBoard, kFns, kMaxBoardFunctions + 1, filled));
}

// Runs every test of this file.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_board_config_defaults_first_mode);
  RUN_TEST(test_board_config_apply_changes_listed_function);
  RUN_TEST(test_board_config_apply_empty_functions);
  RUN_TEST(test_board_config_apply_missing_functions);
  RUN_TEST(test_board_config_apply_not_object);
  RUN_TEST(test_board_config_apply_unknown_function);
  RUN_TEST(test_board_config_apply_mode_not_text);
  RUN_TEST(test_board_config_apply_unknown_mode_is_atomic);
  RUN_TEST(test_board_config_parse_ok);
  RUN_TEST(test_board_config_parse_other_board);
  RUN_TEST(test_board_config_parse_missing_board);
  RUN_TEST(test_board_config_parse_bad_mode_gives_defaults);
  RUN_TEST(test_board_config_write_exact_text);
  RUN_TEST(test_board_config_write_capacity_limit);
  RUN_TEST(test_board_config_write_bad_mode_index);
  RUN_TEST(test_board_config_write_then_parse_round_trip);
  RUN_TEST(test_board_config_fill_matches_write);
  RUN_TEST(test_board_config_equal);
  RUN_TEST(test_file_request_full_cycle);
  RUN_TEST(test_file_request_claim_is_exclusive);
  RUN_TEST(test_file_request_cancel_publishes_nothing);
  RUN_TEST(test_file_request_busy_until_completed);
  RUN_TEST(test_file_request_old_result_gone);
  RUN_TEST(test_file_request_cancel_before_start);
  RUN_TEST(test_file_request_cancel_after_start);
  RUN_TEST(test_board_rev_matches);
  return UNITY_END();
}
