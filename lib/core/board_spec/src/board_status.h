#pragma once

// JSON of the "board" object of /api/status (docs/api.md): identity of the board and its variant, build env,
// flash and PSRAM (build vs found), features, identities, module set (fixed, locked), kind of the fixed outputs,
// network uplinks, plugin devices, boot check results and every limit with its use; plus the core labels of
// "cpu.cores".  Pure logic:
// src/web/api_status.cpp gathers the runtime numbers (BoardRuntime) and calls fill_board(); tested natively
// (test/native/core/test_board_check).
//
// Call from any task; the functions only read their arguments.

#include "board_check.h"
#include "board_types.h"

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

namespace board_model
{

// Number of Features fields (the length of feature_names() for a board with every feature).
constexpr size_t kFeatureCount = 26;

// Writes the snake-case names of the true fields of `features`, in declaration order, into `out` (at most `cap`);
// returns how many.
size_t feature_names(const Features &features, const char **out, size_t cap);

// Current use of the limits.  Peaks only where the API has them (object slots, Lua heap, coroutines).
struct BoardUsage
{
  uint16_t modules = 0;
  uint16_t sensors = 0;
  uint16_t object_slots = 0;
  uint16_t object_slots_peak = 0;
  uint32_t lua_heap = 0;
  uint32_t lua_heap_peak = 0;
  uint16_t coroutines = 0;
  uint16_t coroutines_peak = 0;
  uint16_t mqtt_channels = 0;
  uint16_t modbus_channels = 0;
  uint8_t uart = 0;
  uint8_t onewire = 0;
  uint8_t i2c = 0;
  uint32_t devices_json = 0;
};

// Runtime facts of the "board" object.  `env` is the build env name, `checks` the boot check report.
// Most plugin devices of a board whose states fill_board() takes.
constexpr uint8_t kMaxBoardDevices = 8;

struct BoardRuntime
{
  const char *env = "";
  // State text of each plugin device of the spec ("ok", "no_ack", ...; the PCF857x plugin); nullptr = the board has
  // no expander driver in this firmware ("no_driver"), a nullptr entry likewise.
  const char *const *device_states = nullptr;
  uint32_t flash_chip = 0;
  uint32_t psram_found = 0;
  const CheckReport *checks = nullptr;
  BoardUsage usage{};
};

// Fills "limits": every limit {"max","used"}, plus "peak" for object_slots, lua_heap and coroutines.
void fill_limits(JsonObject out, const BoardSpec &spec, const BoardUsage &usage);

// Fills the whole "board" object (docs/api.md).
void fill_board(JsonObject out, const BoardSpec &spec, const Variant &variant, const BoardRuntime &runtime);

// Polish label of CPU core `core`: "Rdzeń 0 – sieć"; core 1 "Rdzeń 1 – ekran" with a display,
// "Rdzeń 1 – CLU" without one; "" for another core.
const char *core_label(uint8_t core, bool display);

} // namespace board_model
