// Board configuration of the plugin host (docs/clu-plugins.md 3.3): reads /plugins/board.json once
// at start with the lib/plugins/plugins_model parser and keeps the active modes (pins assigned with
// them) and the saved modes (shown in the web UI; differ from the active ones after a save until
// the restart).
//
// Thread safety: s_active and s_state are written once by the cluplug task before the plugins
// start; s_saved is written by the cluplug task at start and by the HTTP handler after a save.
// All are std::atomic with plain loads and stores; readers may be any task.

#include "plugins/plugins.h"
#include "plugins/host/host_internal.h"

#include <ArduinoJson.h>
#include <LittleFS.h>

#include <atomic>

#include "bsp/board.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "core/psram.h"

namespace plugins
{
namespace
{

constexpr const char *kTag = "cluplug";

static_assert(board::kSpec.function_count <= board_model::kMaxBoardFunctions,
              "board: more board functions than BoardConfig holds");

std::atomic<uint8_t> s_active[board_model::kMaxBoardFunctions] = {};
std::atomic<uint8_t> s_saved[board_model::kMaxBoardFunctions] = {};
std::atomic<uint8_t> s_state{static_cast<uint8_t>(BoardConfigState::Missing)};

// Copies `cfg` into one of the atomic mode arrays.
void store(std::atomic<uint8_t> *dst, const board_model::BoardConfig &cfg)
{
  for (uint8_t i = 0; i < board_model::kMaxBoardFunctions; ++i)
  {
    dst[i].store(cfg.mode[i], std::memory_order_relaxed);
  }
}

// Returns a copy of one of the atomic mode arrays.
board_model::BoardConfig load(const std::atomic<uint8_t> *src)
{
  board_model::BoardConfig cfg;
  for (uint8_t i = 0; i < board_model::kMaxBoardFunctions; ++i)
  {
    cfg.mode[i] = src[i].load(std::memory_order_relaxed);
  }
  return cfg;
}

// Reads and parses the file.  Returns the load state; `out` holds the defaults unless Loaded.
BoardConfigState read_file(board_model::BoardConfig &out)
{
  out = board_model::board_config_defaults();
  if (!core_fs::is_mounted())
  {
    return BoardConfigState::NoFiles;
  }
  if (!core_fs::present(kBoardConfigPath))
  {
    return BoardConfigState::Missing;
  }
  File file = LittleFS.open(kBoardConfigPath, "r");
  if (!file)
  {
    LOGE(kTag, "%s: open failed", kBoardConfigPath);
    return BoardConfigState::ReadError;
  }
  JsonDocument doc(psram::json());
  const DeserializationError err = deserializeJson(doc, file);
  file.close();
  if (err == DeserializationError::NoMemory)
  {
    LOGE(kTag, "%s: no memory to parse", kBoardConfigPath);
    return BoardConfigState::ReadError;
  }
  if (err)
  {
    LOGW(kTag, "%s: not JSON (%s), default modes", kBoardConfigPath, err.c_str());
    return BoardConfigState::Invalid;
  }
  const board_model::BoardConfigResult r =
      board_model::board_config_parse(doc.as<JsonVariantConst>(), board::kSpec.id,
                                      board::kSpec.functions, board::kSpec.function_count, out);
  if (r.error == board_model::BoardConfigError::Ok)
  {
    return BoardConfigState::Loaded;
  }
  if (r.error == board_model::BoardConfigError::OtherBoard || r.error == board_model::BoardConfigError::MissingBoard)
  {
    LOGW(kTag, "%s: made for another board, default modes", kBoardConfigPath);
    return BoardConfigState::OtherBoard;
  }
  LOGW(kTag, "%s: invalid (error %u), default modes", kBoardConfigPath, static_cast<unsigned>(r.error));
  return BoardConfigState::Invalid;
}

} // namespace

namespace host
{

// Loads the file once and publishes active = saved = the loaded (or default) modes.
void load_board_config()
{
  board_model::BoardConfig cfg;
  const BoardConfigState state = read_file(cfg);
  store(s_active, cfg);
  store(s_saved, cfg);
  s_state.store(static_cast<uint8_t>(state), std::memory_order_release);
  for (uint8_t i = 0; i < board::kSpec.function_count; ++i)
  {
    const board_model::BoardFunction &fn = board::kSpec.functions[i];
    LOGI(kTag, "board function %s: %s", fn.id, cfg.mode[i] < fn.mode_count ? fn.modes[cfg.mode[i]] : "?");
  }
}

} // namespace host

// Modes in effect since start.
board_model::BoardConfig board_config_active()
{
  return load(s_active);
}

// Modes last saved.
board_model::BoardConfig board_config_saved()
{
  return load(s_saved);
}

// Load state of the file at start.
BoardConfigState board_config_state()
{
  return static_cast<BoardConfigState>(s_state.load(std::memory_order_acquire));
}

// Records the modes just written (HTTP handler, after write_file() returned Ok).
void note_board_config_saved(const board_model::BoardConfig &cfg)
{
  store(s_saved, cfg);
  host::bump_board_rev();
}

} // namespace plugins
