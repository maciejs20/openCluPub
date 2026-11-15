// Files of the MQTT plugin (docs/clu-plugins.md 12.3): reads /plugins/mqtt.json with lib/plugins/mqtt_model at
// the start of the cluio task (load state), keeps a copy of the saved configuration only while MQTT is on (Z-187 b:
// about 8.4 KB of PSRAM, allocated by open_work, freed by close_work; while it is off the web page and the settings
// backup read the file), hands a configuration saved from the web page to the cluio task, and reads the CA
// certificate /plugins/mqtt-ca.pem.  The writes themselves go through write_file() (the cluplug task).
//
// Thread safety: s_saved (the pointer and the copy) is set and freed by the cluio task, written by the HTTP handler
// after a save and read by any task, always under s_mu (bounded wait); a file read for a reader without the copy
// runs under s_mu too.  s_pending, s_ca_changed and s_state are std::atomic; s_loaded is set once s_mu exists.
// A file read can meet the cluplug task replacing the file (.tmp, remove, rename): the HTTP readers never do, because
// the httpd task handles one request at a time and its own save waits for write_file(); open_work on cluio may read
// the old file or none, and the hand-off of the save (note_mqtt_config_saved, after write_file) then applies the new
// configuration.

#include "plugins/mqtt/mqtt_plugin.h"

#include <ArduinoJson.h>
#include <LittleFS.h>

#include <atomic>
#include <new>
#include <string>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"

namespace plugins
{
namespace
{

constexpr const char *kTag = "mqtt";

mqtt_model::Config *s_saved = nullptr; // PSRAM, only while MQTT is on (open_saved_copy .. close_saved_copy)
StaticSemaphore_t s_mu_buf;
SemaphoreHandle_t s_mu = nullptr;
std::atomic<bool> s_loaded{false};
std::atomic<bool> s_pending{false};
std::atomic<bool> s_ca_changed{false};
std::atomic<uint8_t> s_state{static_cast<uint8_t>(BoardConfigState::Missing)};

// Operating limits of the channel file (cfg::kMqtt* in app_config.h).
constexpr mqtt_model::Limits kLimits{cfg::kMqttMaxChannels, cfg::kMqttTopicMax, cfg::kMqttFieldMax,
                                     cfg::kMqttNameMax};

// The structure bounds of lib/plugins/mqtt_model must hold the limits, and the largest file they allow must fit
// the file and request-body limit.
static_assert(cfg::kMqttMaxChannels <= mqtt_model::kChannelCap, "kMqttMaxChannels above the structure bound");
// A board build that lowers the structure bound (MQTT_MODEL_CHANNEL_CAP in its board.ini) lowers it to its limit.
static_assert(mqtt_model::kChannelCap == 32 || mqtt_model::kChannelCap == cfg::kMqttMaxChannels,
              "MQTT_MODEL_CHANNEL_CAP differs from the board limit mqtt_channels");
static_assert(cfg::kMqttTopicMax <= mqtt_model::kTopicCap, "kMqttTopicMax above the structure bound");
static_assert(cfg::kMqttFieldMax <= mqtt_model::kFieldCap, "kMqttFieldMax above the structure bound");
static_assert(cfg::kMqttNameMax <= mqtt_model::kChannelNameCap, "kMqttNameMax above the structure bound");
static_assert(mqtt_model::config_text_max(kLimits, std::char_traits<char>::length(board::kSpec.id)) + 1 <=
                  cfg::kMqttFileMaxBytes,
              "the largest MQTT channel file does not fit kMqttFileMaxBytes");

// Reads and parses the file into `out` (defaults unless Loaded).
BoardConfigState read_file(mqtt_model::Config &out)
{
  mqtt_model::config_defaults(out);
  if (!core_fs::is_mounted())
  {
    return BoardConfigState::NoFiles;
  }
  if (!core_fs::present(kMqttConfigPath))
  {
    return BoardConfigState::Missing;
  }
  File file = LittleFS.open(kMqttConfigPath, "r");
  if (!file)
  {
    LOGE(kTag, "%s: open failed", kMqttConfigPath);
    return BoardConfigState::ReadError;
  }
  JsonDocument doc(psram::json());
  const DeserializationError err = deserializeJson(doc, file);
  file.close();
  if (err == DeserializationError::NoMemory)
  {
    LOGE(kTag, "%s: no memory to parse", kMqttConfigPath);
    return BoardConfigState::ReadError;
  }
  if (err)
  {
    LOGW(kTag, "%s: not JSON (%s), no channels", kMqttConfigPath, err.c_str());
    return BoardConfigState::Invalid;
  }
  const mqtt_model::ConfigResult r =
      mqtt_model::parse_config(doc.as<JsonVariantConst>(), board::kSpec.id, kLimits, out);
  if (r.error == mqtt_model::ConfigError::Ok)
  {
    return BoardConfigState::Loaded;
  }
  mqtt_model::config_defaults(out);
  if (r.error == mqtt_model::ConfigError::File && r.file == InstanceFileError::WrongBoard)
  {
    LOGW(kTag, "%s: made for another board, no channels", kMqttConfigPath);
    return BoardConfigState::OtherBoard;
  }
  LOGW(kTag, "%s: invalid (error %u, channel %u), no channels", kMqttConfigPath, static_cast<unsigned>(r.error),
       static_cast<unsigned>(r.channel));
  return BoardConfigState::Invalid;
}

} // namespace

namespace mqtt
{

// Mutex, then the file read into a block of this call (PSRAM, freed at the end) for the load state.  Logs the state
// once.  The copy for the web page exists only while MQTT is on (open_saved_copy).
BoardConfigState load_config()
{
  s_mu = xSemaphoreCreateMutexStatic(&s_mu_buf);
  s_loaded.store(true, std::memory_order_release);
  const psram::Array<mqtt_model::Config> read = psram::make_array<mqtt_model::Config>(1);
  if (!read)
  {
    LOGE(kTag, "config read alloc failed: load state unknown");
    s_state.store(static_cast<uint8_t>(BoardConfigState::ReadError), std::memory_order_release);
    return BoardConfigState::ReadError;
  }
  mqtt_model::Config &out = *new (read.get()) mqtt_model::Config();
  const BoardConfigState state = read_file(out);
  s_state.store(static_cast<uint8_t>(state), std::memory_order_release);
  if (state == BoardConfigState::Missing)
  {
    LOGI(kTag, "mqtt config: none saved, no channels");
  }
  else
  {
    LOGI(kTag, "mqtt config: %s, %u channels", board_config_state_name(state), static_cast<unsigned>(out.count));
  }
  return state;
}

// Allocates the copy and reads the file into it under s_mu (cluio, open_work).  true when the copy exists.
bool open_saved_copy()
{
  if (s_mu == nullptr)
  {
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kCluPlugFileWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  if (s_saved != nullptr)
  {
    return true; // kept by a close that found the mutex busy
  }
  void *mem = psram::allocate(sizeof(mqtt_model::Config), "mqtt config copy", kTag);
  if (mem == nullptr)
  {
    return false;
  }
  s_saved = new (mem) mqtt_model::Config();
  read_file(*s_saved);
  return true;
}

// Frees the copy under s_mu (cluio, close_work); with the mutex busy it stays for the next open_saved_copy.
void close_saved_copy()
{
  if (s_mu == nullptr)
  {
    return;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kCluPlugFileWaitMs));
  if (!lock.locked())
  {
    LOGW(kTag, "config copy kept: mutex busy");
    return;
  }
  if (s_saved != nullptr)
  {
    s_saved->~Config();
    psram::release(s_saved);
    s_saved = nullptr;
  }
}

// The hand-off flag.
bool config_pending()
{
  return s_pending.load(std::memory_order_acquire);
}

// Copies the saved configuration when the flag is up and the mutex free; otherwise the next loop.
bool take_pending_config(mqtt_model::Config &out)
{
  if (!s_pending.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kMqttViewLockWaitMs));
  if (!lock.locked() || s_saved == nullptr)
  {
    return false;
  }
  out = *s_saved;
  s_pending.store(false, std::memory_order_release);
  return true;
}

// One-shot flag.
bool take_ca_change()
{
  return s_ca_changed.exchange(false, std::memory_order_acq_rel);
}

// Whole file or nothing.
std::size_t read_ca(char *buf, std::size_t cap)
{
  if (buf == nullptr || cap == 0 || !core_fs::is_mounted() || !core_fs::present(kMqttCaPath))
  {
    return 0;
  }
  File file = LittleFS.open(kMqttCaPath, "r");
  if (!file)
  {
    LOGE(kTag, "%s: open failed", kMqttCaPath);
    return 0;
  }
  const std::size_t size = file.size();
  if (size == 0 || size > cap - 1)
  {
    file.close();
    if (size != 0)
    {
      LOGW(kTag, "%s: %u B, too large", kMqttCaPath, static_cast<unsigned>(size));
    }
    return 0;
  }
  const std::size_t n = file.read(reinterpret_cast<uint8_t *>(buf), size);
  file.close();
  if (n != size)
  {
    LOGE(kTag, "%s: read %u of %u B", kMqttCaPath, static_cast<unsigned>(n), static_cast<unsigned>(size));
    return 0;
  }
  buf[n] = '\0';
  return n + 1;
}

} // namespace mqtt

// The limits of app_config.h (kLimits above).
mqtt_model::Limits mqtt_limits()
{
  return kLimits;
}

// Copy under the mutex; while MQTT is off (no copy) the file read into `out` under the mutex; defaults before the
// start or while the mutex is busy.
bool mqtt_config_saved(mqtt_model::Config &out)
{
  if (!s_loaded.load(std::memory_order_acquire))
  {
    mqtt_model::config_defaults(out);
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kMqttViewLockWaitMs));
  if (!lock.locked())
  {
    mqtt_model::config_defaults(out);
    return false;
  }
  if (s_saved != nullptr)
  {
    out = *s_saved;
  }
  else
  {
    read_file(out);
  }
  return true;
}

// Load state at start.
BoardConfigState mqtt_config_state()
{
  return static_cast<BoardConfigState>(s_state.load(std::memory_order_acquire));
}

// Stores the saved configuration in the copy (while MQTT is on) and raises the hand-off flag; while it is off only
// the flag (the next open_work reads the file).  The handler waits for the mutex at most cfg::kCluPlugFileWaitMs.
bool note_mqtt_config_saved(const mqtt_model::Config &config)
{
  if (!s_loaded.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kCluPlugFileWaitMs));
  if (!lock.locked())
  {
    LOGE(kTag, "mqtt config saved but not handed over (mutex busy); applies after a restart");
    return false;
  }
  if (s_saved != nullptr)
  {
    *s_saved = config;
  }
  s_pending.store(true, std::memory_order_release);
  return true;
}

// Raises the CA flag; the cluio task reads the file again.
void note_mqtt_ca_saved(bool present)
{
  LOGI(kTag, "CA certificate %s", present ? "saved" : "removed");
  s_ca_changed.store(true, std::memory_order_release);
}

} // namespace plugins
