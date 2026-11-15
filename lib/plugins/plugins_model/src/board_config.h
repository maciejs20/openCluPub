#pragma once

// Board configuration `/plugins/board.json`: the mode of every board function (e.g. microSD
// "gpio" / "sd", docs/clu-plugins.md 3.3 and 4.7).  Pure logic: parsing the file, applying the
// body of PUT /api/board/pins and writing the file text.  The file is read and written by the
// plugin host task; the HTTP handler only validates with these functions.
//
// File format: {"board":"<board id>","functions":{"<function id>":"<mode>", ...}}.
// A function missing from the file or from the request keeps its mode (default: the first mode).
//
// Callable from any task (no I/O, no shared state).

#include "board_types.h"

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

namespace board_model
{

// Largest number of board functions a board file may declare.
constexpr uint8_t kMaxBoardFunctions = 4;

// Mode of every board function: index into BoardFunction::modes, in the order of the board's
// function table.
struct BoardConfig
{
  uint8_t mode[kMaxBoardFunctions] = {};
};

enum class BoardConfigError : uint8_t
{
  Ok = 0,
  NotObject,       // the document is not a JSON object
  MissingBoard,    // file without "board"
  OtherBoard,      // file made for another board
  MissingFunctions, // no "functions" object
  UnknownFunction, // a function id the board does not have
  ModeNotText,     // a mode that is not a string
  UnknownMode,     // a mode the function does not have
};

// Function index of a result that is not about one known function.
constexpr uint8_t kNoFunction = 0xFF;

struct BoardConfigResult
{
  BoardConfigError error = BoardConfigError::Ok;
  // Index of the function a ModeNotText / UnknownMode error is about; kNoFunction otherwise.
  uint8_t function = kNoFunction;
};

// Returns the configuration with every function in its default mode (index 0).
BoardConfig board_config_defaults();


// Applies the "functions" object of `root` onto `cfg` (PUT body or file).  Every listed function
// must exist and every mode must be one of its modes; on any error `cfg` is left unchanged.
BoardConfigResult board_config_apply(JsonVariantConst root, const BoardFunction *fns, uint8_t count,
                                     BoardConfig &cfg);

// Parses the file `/plugins/board.json`: checks "board" against `board_id`, then applies the
// functions onto the defaults.  On error `out` holds the defaults.
BoardConfigResult board_config_parse(JsonVariantConst root, const char *board_id, const BoardFunction *fns,
                                     uint8_t count, BoardConfig &out);

// Fills `scratch` with the file document of `cfg` (what board_config_write() serialises; the settings backup writes it
// straight into its reply, Z-743).  false when there are more than kMaxBoardFunctions functions or a mode index is out
// of range.
bool board_config_fill(const BoardConfig &cfg, const char *board_id, const BoardFunction *fns, uint8_t count,
                       JsonDocument &scratch);

// Writes the file text for `cfg` into `out` (NUL-terminated) using `scratch` as the document.
// Returns the text length, 0 when it does not fit in `cap` or a mode index is out of range.
std::size_t board_config_write(const BoardConfig &cfg, const char *board_id, const BoardFunction *fns,
                               uint8_t count, JsonDocument &scratch, char *out, std::size_t cap);

// Optimistic lock of PUT /api/board/buses: true when the body has no "rev" or its "rev" equals `rev` (the
// revision of the board configuration in RAM; it is never stored in a file).
bool board_rev_matches(JsonVariantConst body, uint16_t rev);

// True when both configurations have the same mode for the first `count` functions.
bool board_config_equal(const BoardConfig &a, const BoardConfig &b, uint8_t count);

} // namespace board_model
