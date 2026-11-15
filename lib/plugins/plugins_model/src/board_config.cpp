// Board configuration `/plugins/board.json` (docs/clu-plugins.md 3.3, 4.7): parsing, applying a
// PUT body and writing the file text.  Pure logic, no I/O; see board_config.h.

#include "board_config.h"

#include <cstring>

#include "resource_alloc.h"

namespace board_model
{
namespace
{

// Returns the index of the function with id `id`, or kNoFunction when the board has none.
uint8_t find_function(const char *id, const BoardFunction *fns, uint8_t count)
{
  for (uint8_t i = 0; i < count; ++i)
  {
    if (std::strcmp(fns[i].id, id) == 0)
    {
      return i;
    }
  }
  return kNoFunction;
}

// Returns the index of mode `mode` in function `fn`, or kNoFunction when the function has no such
// mode.
uint8_t find_mode(const BoardFunction &fn, const char *mode)
{
  for (uint8_t m = 0; m < fn.mode_count; ++m)
  {
    if (std::strcmp(fn.modes[m], mode) == 0)
    {
      return m;
    }
  }
  return kNoFunction;
}

} // namespace

// Returns the configuration with every function in its default (first) mode.
BoardConfig board_config_defaults()
{
  return BoardConfig{};
}

// Validates every entry of root["functions"] first and only then writes the modes, so a
// rejected request leaves `cfg` untouched.
BoardConfigResult board_config_apply(JsonVariantConst root, const BoardFunction *fns, uint8_t count,
                                     BoardConfig &cfg)
{
  BoardConfigResult result;
  if (!root.is<JsonObjectConst>())
  {
    result.error = BoardConfigError::NotObject;
    return result;
  }
  JsonVariantConst functions = root["functions"];
  if (!functions.is<JsonObjectConst>())
  {
    result.error = BoardConfigError::MissingFunctions;
    return result;
  }
  BoardConfig next = cfg;
  for (JsonPairConst kv : functions.as<JsonObjectConst>())
  {
    const uint8_t fn = find_function(kv.key().c_str(), fns, count);
    if (fn == kNoFunction || fn >= kMaxBoardFunctions)
    {
      result.error = BoardConfigError::UnknownFunction;
      return result;
    }
    if (!kv.value().is<const char *>())
    {
      result.error = BoardConfigError::ModeNotText;
      result.function = fn;
      return result;
    }
    const uint8_t mode = find_mode(fns[fn], kv.value().as<const char *>());
    if (mode == kNoFunction)
    {
      result.error = BoardConfigError::UnknownMode;
      result.function = fn;
      return result;
    }
    next.mode[fn] = mode;
  }
  cfg = next;
  return result;
}

// Checks the board id, then applies the functions onto the defaults.  A file for another board
// is refused as a whole: on another board the same pin numbers are different pins.
BoardConfigResult board_config_parse(JsonVariantConst root, const char *board_id, const BoardFunction *fns,
                                     uint8_t count, BoardConfig &out)
{
  out = board_config_defaults();
  BoardConfigResult result;
  if (!root.is<JsonObjectConst>())
  {
    result.error = BoardConfigError::NotObject;
    return result;
  }
  JsonVariantConst board = root["board"];
  if (!board.is<const char *>())
  {
    result.error = BoardConfigError::MissingBoard;
    return result;
  }
  if (std::strcmp(board.as<const char *>(), board_id) != 0)
  {
    result.error = BoardConfigError::OtherBoard;
    return result;
  }
  BoardConfig parsed = board_config_defaults();
  result = board_config_apply(root, fns, count, parsed);
  if (result.error == BoardConfigError::Ok)
  {
    out = parsed;
  }
  return result;
}

// Builds {"board":..., "functions":{...}} with every function of the table, then serialises it.
// The board id and the mode name of every function, in table order.
bool board_config_fill(const BoardConfig &cfg, const char *board_id, const BoardFunction *fns, uint8_t count,
                       JsonDocument &scratch)
{
  scratch.clear();
  if (count > kMaxBoardFunctions)
  {
    return false;
  }
  scratch["board"] = board_id;
  JsonObject functions = scratch["functions"].to<JsonObject>();
  for (uint8_t i = 0; i < count; ++i)
  {
    if (cfg.mode[i] >= fns[i].mode_count)
    {
      return false;
    }
    functions[fns[i].id] = fns[i].modes[cfg.mode[i]];
  }
  return true;
}

// The filled document serialised when it fits.
std::size_t board_config_write(const BoardConfig &cfg, const char *board_id, const BoardFunction *fns,
                               uint8_t count, JsonDocument &scratch, char *out, std::size_t cap)
{
  if (out == nullptr || cap == 0 || !board_config_fill(cfg, board_id, fns, count, scratch))
  {
    return 0;
  }
  // measureJson tells whether the text and its NUL fit before anything is written.
  const std::size_t need = measureJson(scratch);
  if (need + 1 > cap)
  {
    return 0;
  }
  return serializeJson(scratch, out, cap);
}

// Compares the modes of the first `count` functions.
bool board_config_equal(const BoardConfig &a, const BoardConfig &b, uint8_t count)
{
  for (uint8_t i = 0; i < count && i < kMaxBoardFunctions; ++i)
  {
    if (a.mode[i] != b.mode[i])
    {
      return false;
    }
  }
  return true;
}

// A "rev" that is not a number never matches.
bool board_rev_matches(JsonVariantConst body, uint16_t rev)
{
  const JsonVariantConst v = body["rev"];
  if (v.isNull())
  {
    return true;
  }
  return v.is<uint16_t>() && v.as<uint16_t>() == rev;
}

} // namespace board_model
