// openClu settings storage: load from NVS on startup, thread-safe get/update,
// and listener notification for changed settings groups.
// The settings model (validation, JSON) is in lib/core/settings_model.
// Listeners are called in the task that triggered the update (e.g. httpd);
// they must only set flags – the actual work happens in the listener's own task.
// Layer exception: core reads the settings lock wait cfg:: from app/app_config.h (single tuning source, like bsp).

#include "core/config_store.h"

#include <esp_mac.h>
#include <esp_random.h>
#include <nvs.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <type_traits>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/flash_writes.h"
#include "core/log.h"
#include "core/nvs_handle.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "seq_copy.h"
#include "settings_admin.h"

namespace config_store
{

namespace
{

constexpr const char *kTag = "config";
constexpr const char *kNvsNamespace = "config";
constexpr const char *kNvsKey = "json";
// Longest stored record.  Every field at its maximum length without escapes takes 1 776 B in the full image with the
// portal fields of 0.5.23 (1 616 B before them); 2560 B keeps room for escaped characters in passwords and tokens.
// NVS takes strings up to 4000 B.  The buffer is allocated per save and load (PSRAM first).
constexpr size_t kMaxStoredJson = 2560;
constexpr TickType_t kLockWait = pdMS_TO_TICKS(cfg::kConfigStoreLockWaitMs);
// Attempts of the lock-free copy after a lock timeout (K-16), one tick apart: a writer changes the settings copy in a
// single ~1 KB memcpy (microseconds), so 10 ticks only fail when a writer is stuck inside it.
constexpr uint8_t kSeqCopyTries = 10;

// The module types the board offers for the tfbus image (board TfbusSpec::module_types, G5).
settings::TfbusChoices tfbus_choices()
{
  settings::TfbusChoices c;
  c.io_din8 = board::kSpec.tfbus.module_types.io_din8;
  c.din_mini = board::kSpec.tfbus.module_types.din_mini;
  c.smartpanel = board::kSpec.tfbus.module_types.smartpanel;
  return c;
}

// Default tfbus_sn: the low 32 bits of the station MAC (bytes 2-5, big endian), spec §5.5 / Q7.  Only the tfbus image
// reads the MAC; 0 (refused by the validation, logged by init()) when it cannot be read.
uint32_t mac_serial()
{
  if constexpr (!kFields.tfbus)
  {
    return settings::kTfbusSnNone;
  }
  uint8_t mac[6] = {};
  const esp_err_t err = esp_read_mac(mac, ESP_MAC_WIFI_STA);
  if (err != ESP_OK)
  {
    LOGE(kTag, "MAC not read for tfbus_sn: %s", esp_err_to_name(err));
    return settings::kTfbusSnNone;
  }
  return (static_cast<uint32_t>(mac[2]) << 24) | (static_cast<uint32_t>(mac[3]) << 16) |
         (static_cast<uint32_t>(mac[4]) << 8) | mac[5];
}

// Own default hostname of this board, "openclu-<last MAC byte>" (Z-1009); the plain "openclu" when the MAC is not read
// (settings::board_hostname()): neither the seed nor the hostname move then stores a wrong name, and the next start
// retries.  Built once into a static buffer (the seed keeps the pointer), so the read error is logged once per start.
// Start path only.
const char *own_hostname()
{
  static char name[settings::kHostnameMax + 1] = {};
  if (name[0] == '\0')
  {
    uint8_t mac[6] = {};
    const esp_err_t err = esp_read_mac(mac, ESP_MAC_WIFI_STA);
    if (err != ESP_OK)
    {
      LOGE(kTag, "MAC not read for the hostname: %s", esp_err_to_name(err));
    }
    settings::board_hostname(err == ESP_OK, mac[5], name, sizeof(name));
  }
  return name;
}

// The seed of the firmware defaults: no network and no password (Z-931, op. 2026-11-02: no operator data in any
// image, every image starts in the setup state), factory texts and the board values (Ethernet, tfbus SN and types).
settings::Seed seed()
{
  settings::Seed s = settings::factory_seed(own_hostname(), time_zones::kDefault /* Europe/Warsaw */, "pool.ntp.org");
  s.eth_board = board::kNetOffer.eth;
  s.tfbus_sn = mac_serial();
  s.tfbus = tfbus_choices();
  s.cpu_auto = board::kSpec.cpu_auto_clock;
  return s;
}

// The board choices in the form of the settings model.
settings::NetChoices net_choices()
{
  settings::NetChoices c;
  c.eth = board::kNetOffer.eth;
  c.wifi = board::kNetOffer.wifi;
  c.ap_fallback = board::kNetOffer.ap_fallback;
  c.ap_service = board::kNetOffer.ap_service;
  c.ap_off = board::kNetOffer.ap_off;
  c.mqtt_tls = board::kFeatures.mqtt_tls;
  return c;
}

// Validates a merged update: the model first, then net_uplink / ap_mode and grenton_identity against this board.
settings::ValidationResult validate_update(const settings::ValidationResult &model, const settings::Settings &next)
{
  if (!model.ok())
  {
    return model;
  }
  const settings::ValidationResult net = settings::validate_net(next, net_choices());
  if (!net.ok())
  {
    return net;
  }
  // "auto" only where the board lowers the CPU clock (Z-1014).
  const settings::ValidationResult cpu = settings::validate_cpu_clock(next, board::kSpec.cpu_auto_clock);
  if (!cpu.ok())
  {
    return cpu;
  }
  // The TF-Bus module type must be one the board offers (only the tfbus image has the field).
  if constexpr (kFields.tfbus)
  {
    const settings::ValidationResult tfbus = settings::validate_tfbus(next, tfbus_choices());
    if (!tfbus.ok())
    {
      return tfbus;
    }
  }
  // The GATE identity needs the RS485 Modbus build (scripts/build/features.py "rs485_modbus"); without the CLU
  // emulation or in the gatealarm image there is no identity field.
  if constexpr (kFields.clu && kFields.identity)
  {
    return settings::validate_identity(next, board::kFeatures.rs485 && board::kFeatures.modbus);
  }
  else
  {
    return {};
  }
}

SemaphoreHandle_t s_mutex = nullptr;
StaticSemaphore_t s_mutex_buf;
// The current settings (K-01): one heap block allocated by init() (PSRAM first, internal RAM only when PSRAM has no
// block), so the 1 KB record is not a static SRAM object.  Written only under s_mutex through seq_copy::write();
// read under s_mutex, or after a lock timeout through seq_copy::read() (K-16).  nullptr only when init() found no
// memory at all: then readers get the firmware defaults and updates are refused.
psram::Array<settings::Settings> s_current_block;
settings::Settings *s_cur = nullptr;
// Sequence counter of *s_cur (seq_copy): even while stable, odd during a write.  Internal RAM (static).
std::atomic<uint32_t> s_seq{0};
// True once the settings came from NVS or were saved there; init() and saves write it, any task reads it.
std::atomic<bool> s_loaded{false};
// State of the stored record: init() sets it at start, a successful save makes it Loaded; any task reads it.
std::atomic<settings::StoredState> s_stored{settings::StoredState::Missing};
// Listener table (Z-866, A1-07): add_listener() runs in the app task, also after httpd started, while notify() runs in
// the saving task.  A slot is written before the count is published (release) and notify() reads the count with
// acquire, so it never sees a counted slot that is not written yet.  Registrations take s_mutex against each other.
// Module static in SRAM.
Listener s_listeners[kMaxListeners] = {};
// Stored fields replaced by their default at start (Z-870): written once by init() before any reader runs, then
// constant; s_fields_reset (any task) says whether they still apply - a successful save clears it.
settings::ReplacedFields s_replaced;
std::atomic<bool> s_fields_reset{false};
// init() got no memory for the settings block (written once by the start code, read by the app loop).  SRAM.
std::atomic<bool> s_no_memory{false};
// Modules whose settings listener is missing (note_listener_missing(), any task; read by the app loop): each slot
// is claimed once by compare-exchange from nullptr.  SRAM.
std::atomic<const char *> s_listener_missing[kMaxListeners] = {};
// True when load() renamed settings names of firmware up to 0.9.x (rename_legacy_names()) or the product hostname
// (migrate_stored_hostname(), Z-934); init() then saves the record at once.  Written and read only by init() in
// setup().
bool s_legacy_renamed = false;
std::atomic<int> s_listener_count{0};

// True while the stored Secret Key fell back to its default at start and no save happened since (Z-870).
bool key_reset()
{
  return s_fields_reset.load(std::memory_order_acquire) && settings::key_field_reset(s_replaced);
}

// Logs each stored field load() replaced by its default (once: load() runs once) and publishes the list (Z-870).
void note_replaced()
{
  for (uint8_t i = 0; i < s_replaced.count; ++i)
  {
    LOGW(kTag, "stored %s invalid - default used", s_replaced.names[i]);
  }
  s_fields_reset.store(s_replaced.count != 0, std::memory_order_release);
}

// Serialises `s` to JSON and writes it to NVS; the caller must hold s_mutex.
// Returns false when the buffer is too small or the NVS write fails.
bool save_locked(const settings::Settings &s)
{
  JsonDocument doc(psram::json());
  settings::to_json<kFields>(s, doc.to<JsonObject>(), settings::Secrets::Include);
  psram::Array<char> buf = psram::make_array<char>(kMaxStoredJson);
  if (!buf)
  {
    LOGE(kTag, "save: out of memory");
    return false;
  }
  const size_t n = serializeJson(doc, buf.get(), kMaxStoredJson);
  if (n == 0 || n >= kMaxStoredJson - 1)
  {
    LOGE(kTag, "save: serialized settings too large");
    return false;
  }
  core_nvs::Handle h;
  esp_err_t err = h.open(kNvsNamespace, core_nvs::Mode::ReadWrite);
  if (err == ESP_OK)
  {
    err = nvs_set_str(h.get(), kNvsKey, buf.get());
    if (err == ESP_OK)
    {
      err = nvs_commit(h.get());
    }
    h.close();
  }
  if (err != ESP_OK)
  {
    LOGE(kTag, "save to NVS failed: %s", esp_err_to_name(err));
    return false;
  }
  flash_writes::note("settings", n);
  return true;
}

// The Settings helpers below place objects with placement new and free them without a destructor call
// (psram::Array, heap_caps_free); valid only while Settings stays trivially destructible.
static_assert(std::is_trivially_destructible_v<settings::Settings>, "Settings must be trivially destructible");

// Firmware default settings in a heap block (PSRAM; internal RAM only when PSRAM has no block) instead of a stack
// temporary: a Settings object is a few hundred bytes, too large for the task stacks (Z-541).
// Returns an empty Array when no heap has the block.
psram::Array<settings::Settings> heap_defaults()
{
  psram::Array<settings::Settings> p = psram::make_array<settings::Settings>(1);
  if (p)
  {
    // Guaranteed copy elision: make_defaults() builds its result straight in the heap block.
    new (p.get()) settings::Settings(settings::make_defaults(seed()));
  }
  return p;
}

// One default-constructed Settings object in a heap block (PSRAM; internal RAM only when PSRAM has no block): the
// merged result of an update, kept off the httpd/grenton stack (frame check of scripts/build/check_stack_frames.py,
// Z-541). Returns an empty Array when no heap has the block.
psram::Array<settings::Settings> heap_settings()
{
  psram::Array<settings::Settings> p = psram::make_array<settings::Settings>(1);
  if (p)
  {
    new (p.get()) settings::Settings();
  }
  return p;
}

// Logs what apply_stored_json() migrated in the stored settings `doc` (result `out`): the removed address mode
// "dhcp" and the temperature base topic of 0.2.52-0.5.4.  Called once per boot by load(); the NVS copy changes with
// the next save.
void log_migrations(JsonObjectConst doc, const settings::Settings &out)
{
  // The address mode "dhcp" (removed in 0.3.24) became "clu" without an OM address (settings_model
  // migrate_dhcp_mode()).  Logged once per boot; the NVS copy changes with the next save.
  if (std::strcmp(doc["ip_mode"] | "", "dhcp") == 0)
  {
    LOGI(kTag, "stored ip_mode 'dhcp' removed - now 'clu' (DHCP until OM sets an address)");
  }
  // The temperature base topic of 0.2.52-0.5.4 joined the one prefix (settings_model migrate_temps_base(): taken as
  // the prefix while the temperatures are on).  Logged once per boot; the NVS copy changes with the next save.
  if (kFields.mqtt && doc[settings::kOldMqttTempsBaseKey].is<const char *>())
  {
    LOGI(kTag, "stored mqtt_temps_base '%s' (temperatures %s) merged into one prefix - mqtt_prefix '%s'",
         doc[settings::kOldMqttTempsBaseKey].as<const char *>(), out.mqtt_temps_enabled ? "on" : "off",
         out.mqtt_prefix);
  }
}

// Reads the stored JSON record from NVS into `buf` (PSRAM, sized to the record) and its length into `len`.  Returns
// Loaded with the record read, Missing when there is no namespace or record, Unreadable for any other failure.
settings::StoredState read_record(psram::Array<char> &buf, size_t &len)
{
  using settings::StoredState;
  core_nvs::Handle h;
  esp_err_t err = h.open(kNvsNamespace, core_nvs::Mode::ReadOnly);
  if (err != ESP_OK)
  {
    // No namespace yet = first start or erased NVS; any other error leaves a possible record untouched.
    return err == ESP_ERR_NVS_NOT_FOUND ? StoredState::Missing : StoredState::Unreadable;
  }
  len = 0;
  err = nvs_get_str(h.get(), kNvsKey, nullptr, &len);
  if (err != ESP_OK || len == 0 || len > kMaxStoredJson)
  {
    return err == ESP_ERR_NVS_NOT_FOUND ? StoredState::Missing : StoredState::Unreadable;
  }
  buf = psram::make_array<char>(len);
  if (!buf)
  {
    return StoredState::Unreadable;
  }
  err = nvs_get_str(h.get(), kNvsKey, buf.get(), &len);
  return err == ESP_OK ? StoredState::Loaded : StoredState::Unreadable;
}

// Brings the loaded `out` to what this board offers: an uplink, AP mode or TF-Bus module type the board lacks
// (settings of another board) falls back to the board default field by field, a cpu_clock "auto" the board cannot
// lower becomes "240" (Z-1014), each logged; the settings still count as
// loaded from NVS (no service mode, settings_model fallback_net()).
void apply_board_fallbacks(settings::Settings &out, const settings::Settings &defaults)
{
  const uint8_t replaced = settings::fallback_net(out, defaults, net_choices());
  if (replaced != 0)
  {
    LOGW(kTag, "stored net_uplink/ap_mode not offered by this board - now '%s' / '%s'", out.net_uplink,
         out.ap_mode);
  }
  // A stored "auto" on a board that does not lower the CPU clock runs and is saved as "240" (Z-1014).
  if (settings::fallback_cpu_clock(out, board::kSpec.cpu_auto_clock))
  {
    LOGW(kTag, "stored cpu_clock auto not offered by this board - now 240");
  }
  if constexpr (kFields.tfbus)
  {
    if (settings::fallback_tfbus(out, defaults, tfbus_choices()))
    {
      LOGW(kTag, "stored tfbus_module not offered by this board - default type used");
    }
  }
  // A GATE MODBUS identity of an experimental build runs as CLU_ZWAVE_2 in a build without Modbus (op. 2026-11-27,
  // Z-991); "clu_identity" is listed with the fields reset at start, so the overview shows it until the next save.
  if constexpr (kFields.clu && kFields.identity)
  {
    if (settings::fallback_identity(out, board::kFeatures.rs485 && board::kFeatures.modbus, s_replaced))
    {
      LOGW(kTag, "stored clu_identity gate-modbus not in this build - running as clu");
      s_fields_reset.store(true, std::memory_order_release);
    }
  }
}

// Applies the parsed record `doc` on top of the default settings into `out`: legacy names renamed, fields added by a
// newer firmware get their default, unknown ones are ignored, a stored field that fails validation falls back to its
// default (Z-870).  Returns Loaded, or Unreadable without memory or with a record that cannot be applied.
settings::StoredState apply_record(JsonDocument &doc, settings::Settings &out)
{
  using settings::StoredState;
  // Names of firmware up to 0.9.x (0.10.0, op. 2026-11-05): renamed here, stored under the new names by init().
  s_legacy_renamed = settings::rename_legacy_names(doc.as<JsonObject>());
  // Product hostname of firmware up to 0.11.x (Z-934, op. 2026-11-06, D3 B): "panel…" becomes "openclu…", saved by
  // init() at once, so the message appears at one boot only; a name kept as it is is logged at every boot.
  char old_host[settings::kHostnameMax + 1] = {};
  const settings::HostnameMigration host = settings::migrate_stored_hostname(doc.as<JsonObject>(), old_host,
                                                                             sizeof(old_host));
  if (host == settings::HostnameMigration::Renamed)
  {
    LOGW(kTag, "hostname renamed %s -> %s", old_host, doc["hostname"].as<const char *>());
    s_legacy_renamed = true;
  }
  else if (host == settings::HostnameMigration::Kept)
  {
    LOGW(kTag, "hostname %s kept - new name too long or invalid", old_host);
  }
  // The shared default "openclu" becomes the board's own "openclu-xx" once (Z-1009, op. 2026-12-02), saved by init().
  if (settings::move_default_hostname(doc.as<JsonObject>(), own_hostname()))
  {
    LOGW(kTag, "hostname openclu -> %s", own_hostname());
    s_legacy_renamed = true;
  }
  const psram::Array<settings::Settings> defaults = heap_defaults();
  if (!defaults)
  {
    LOGE(kTag, "load: out of memory - using defaults");
    return StoredState::Unreadable;
  }
  // Migrations (e.g. the address move of 0.1.81) are not written back here: repeated at every start they give the
  // same result, and the first save of any setting stores the migrated record; a write from load() would add a flash
  // write to the start path for nothing.  The NVS record stays as it is until the user saves.
  bool skin_replaced = false;
  const settings::ValidationResult r = settings::apply_stored_json_lenient<kFields>(
      defaults[0], doc.as<JsonObject>(), out, s_replaced, &skin_replaced);
  if (!r.ok())
  {
    LOGE(kTag, "stored settings invalid (%s: %s) - using defaults", r.field ? r.field : "?",
         settings::error_message(r.error));
    return StoredState::Unreadable;
  }
  note_replaced();
  // A skin removed from the firmware (e.g. "light-wood" before 0.3.3) became the default skin; the rest of the
  // stored settings stays. Logged once per boot (load() runs once); the NVS copy changes with the next save.
  if (skin_replaced)
  {
    LOGW(kTag, "stored smartpanel_skin '%s' no longer exists - now '%s'",
         doc["smartpanel_skin"] | "?", out.smartpanel_skin);
  }
  log_migrations(doc.as<JsonObjectConst>(), out);
  apply_board_fallbacks(out, defaults[0]);
  return StoredState::Loaded;
}

// Reads the JSON blob from NVS and applies it on top of the default settings, writing straight into `out`.
// Returns Loaded when the NVS record exists and parsed cleanly, Missing when there is no record, Unreadable for any
// other failure; unless Loaded `out` may be partly written and the caller replaces it with the defaults. Not inlined
// so its locals never add to the frame of init() (Z-541).
[[gnu::noinline]] settings::StoredState load(settings::Settings &out)
{
  using settings::StoredState;
  psram::Array<char> buf;
  size_t len = 0;
  const StoredState read = read_record(buf, len);
  if (read != StoredState::Loaded)
  {
    return read;
  }
  JsonDocument doc(psram::json());
  if (deserializeJson(doc, buf.get(), len) != DeserializationError::Ok || !doc.is<JsonObject>())
  {
    LOGE(kTag, "stored settings are corrupted - using defaults");
    return StoredState::Unreadable;
  }
  return apply_record(doc, out);
}

// One word of the hardware RNG for the Secret Key generator (settings::make_grenton_pass).
uint32_t hw_random()
{
  return esp_random();
}

// Generates a Secret Key into `s` when its grenton_pass is empty (factory state, settings erase): a real CLU always
// has its key, so the integration never stays off for want of one.  The key itself is never logged.  Returns true
// when `s` changed (the caller saves it).
bool fill_secret_key(settings::Settings &s)
{
  if (s.grenton_pass[0] != '\0')
  {
    return false;
  }
  if (!settings::make_grenton_pass(hw_random, s.grenton_pass))
  {
    LOGE(kTag, "Secret Key generation failed");
    return false;
  }
  return true;
}

// Calls all registered listeners with the changed-group bitmask (outside the lock; the listeners only set flags and
// their tasks read the newest settings, so the order of two overlapping saves does not matter, CR-5).
// No-op when changed == 0 (no group changed).
void notify(uint32_t changed)
{
  if (changed == 0)
  {
    return;
  }
  const int count = s_listener_count.load(std::memory_order_acquire);
  for (int i = 0; i < count; ++i)
  {
    s_listeners[i](changed);
  }
}

// Allocates the settings block once (K-01: heap, PSRAM first, not a static SRAM object).  false without memory
// (logged): readers then get the firmware defaults and saving is refused.  setup() only.
bool allocate_current()
{
  if (s_cur == nullptr)
  {
    s_current_block = heap_settings();
    s_cur = s_current_block.get();
  }
  if (s_cur == nullptr)
  {
    LOGE(kTag, "init: no memory for the settings - firmware defaults, saving refused");
    s_no_memory.store(true, std::memory_order_relaxed);
    return false;
  }
  return true;
}

} // namespace

// Initialises the mutex and loads settings from NVS (not read with `skip_nvs`); falls back to defaults on error.
// Must be called once in setup() before any other config_store function.
bool init(bool skip_nvs)
{
  if (s_mutex == nullptr)
  {
    s_mutex = xSemaphoreCreateMutexStatic(&s_mutex_buf);
  }
  if (!allocate_current())
  {
    return false;
  }
  settings::Settings &current = *s_cur;
  // Loaded and default settings go straight into the block: no Settings temporary on the small loopTask stack
  // (Z-541). Single-threaded here (setup), so no lock and no sequence counter.
  s_stored = skip_nvs ? settings::StoredState::Skipped : load(current);
  s_loaded = s_stored == settings::StoredState::Loaded;
  if (skip_nvs)
  {
    LOGW(kTag, "crash escalation: stored settings not read");
  }
  if (s_loaded)
  {
    LOGI(kTag, "settings loaded from NVS");
    // Old settings names are written under the new ones at the first start after the update (updates keep user
    // data); a record with fields reset to defaults (Z-870) is left for the user's save, as every automatic change.
    if (s_legacy_renamed && settings::may_save(s_stored, settings::SaveSource::Automatic, s_fields_reset.load()))
    {
      const bool saved = save_locked(current);
      LOGI(kTag, "settings of firmware up to 0.9.x stored under the new names (%s)", saved ? "saved" : "NOT saved");
    }
  }
  else
  {
    // Rebuilt in place: guaranteed copy elision of make_defaults() into the block (trivially destructible).
    new (s_cur) settings::Settings(settings::make_defaults(seed()));
    const settings::ValidationResult r = settings::validate<kFields>(current);
    if (!r.ok())
    {
      // invalid firmware default: a data error of the build, not of the user
      LOGE(kTag, "default settings invalid (%s: %s)", r.field ? r.field : "?", settings::error_message(r.error));
    }
    LOGW(kTag, "no stored settings - using firmware defaults");
  }
  // Only a readable or missing record gets a saved random key: an unreadable one (corrupt, newer firmware after a
  // downgrade) is never overwritten – the grenton task derives a key in memory then (set_derived_secret()) – and
  // the crash escalation does not touch NVS.
  // The Secret Key exists only with the CLU emulation.
  if constexpr (kFields.clu)
  {
    if (settings::secret_key_action(s_stored, current.grenton_pass[0] == '\0', key_reset()) ==
            settings::SecretKeyAction::GenerateAndSave &&
        fill_secret_key(current))
    {
      const bool saved = save_locked(current);
      LOGI(kTag, "CLU Secret Key generated (%s)", saved ? "saved" : "NOT saved");
    }
  }
  return s_loaded;
}

// Returns true when init() successfully loaded settings from NVS.
bool loaded_from_nvs()
{
  return s_loaded;
}

// True when init() found a stored record it could not use (defaults in RAM, record untouched).  Any task.
bool stored_unreadable()
{
  return s_stored == settings::StoredState::Unreadable;
}

// See config_store.h.
bool no_memory()
{
  return s_no_memory.load(std::memory_order_relaxed);
}

// See config_store.h.
void note_listener_missing(const char *module)
{
  for (std::atomic<const char *> &slot : s_listener_missing)
  {
    const char *expected = nullptr;
    if (slot.load(std::memory_order_acquire) == module ||
        slot.compare_exchange_strong(expected, module, std::memory_order_acq_rel))
    {
      return;
    }
  }
}

// See config_store.h.
uint8_t listener_missing(const char **out, uint8_t cap)
{
  uint8_t n = 0;
  for (const std::atomic<const char *> &slot : s_listener_missing)
  {
    const char *name = slot.load(std::memory_order_acquire);
    if (name != nullptr && n < cap)
    {
      out[n++] = name;
    }
  }
  return n;
}

// Copies the names of the stored fields replaced by their default at start into `out` (Z-870); count 0 when none or
// after a successful save.  Any task.
void replaced_fields(settings::ReplacedFields &out)
{
  out = s_fields_reset.load(std::memory_order_acquire) ? s_replaced : settings::ReplacedFields{};
}

// True when the Secret Key is derived in memory only: the stored record is unreadable, or its key fell back to the
// default at start (Z-870).  Any task.
bool key_derived_only()
{
  return stored_unreadable() || key_reset();
}

// Puts a derived Secret Key into the current settings in memory only (no NVS write, no listeners), when
// key_derived_only() and the key is still empty.  A later user save stores it.  Grenton task; returns
// false on a lock timeout or when the condition does not hold.
bool set_derived_secret(const char *key)
{
  if (!key_derived_only() || key == nullptr || s_cur == nullptr)
  {
    return false;
  }
  rtos::MutexLock lock(s_mutex, kLockWait);
  if (!lock.locked() || s_cur->grenton_pass[0] != '\0')
  {
    return false;
  }
  seq_copy::write(s_seq, [&] { std::snprintf(s_cur->grenton_pass, sizeof s_cur->grenton_pass, "%s", key); });
  return true;
}

namespace
{

// One tick between the lock-free copy attempts after a lock timeout, so a writer inside its copy can finish.
void seq_wait()
{
  vTaskDelay(1);
}

// Copies the current settings into `dst` (any task): under the mutex, or after a lock timeout the last committed
// copy through the sequence counter, never a torn one (K-16).  The firmware defaults when there is no settings block
// or a writer stays inside its copy for every attempt.  `who` names the caller in the log.  Returns true only for a
// copy taken under the lock.
bool read_current(settings::Settings &dst, const char *who)
{
  if (s_cur == nullptr)
  {
    new (&dst) settings::Settings(settings::make_defaults(seed()));
    return false;
  }
  rtos::MutexLock lock(s_mutex, kLockWait);
  if (lock.locked())
  {
    dst = *s_cur;
    return true;
  }
  if (seq_copy::read(s_seq, *s_cur, dst, kSeqCopyTries, seq_wait))
  {
    LOGE(kTag, "%s: lock timeout - last committed copy", who);
    return false;
  }
  LOGE(kTag, "%s: lock timeout, writer stuck - firmware defaults", who);
  new (&dst) settings::Settings(settings::make_defaults(seed()));
  return false;
}

} // namespace

// Returns a copy of the current settings (no shared pointer – safe from any task); after a lock timeout the last
// committed copy (read_current()).
settings::Settings get()
{
  settings::Settings out;
  read_current(out, "get()");
  return out;
}

// Copies the current settings into `dst` (any task). Unlike `x = get()` no Settings temporary lands on the caller's
// stack (Z-544). After a lock timeout `dst` gets the last committed copy (read_current()).
// Returns true when the copy was taken under the lock (platform contract), false after a lock timeout.
bool get_into(settings::Settings &dst)
{
  return read_current(dst, "get_into()");
}

// Heap copy of the current settings: a default-constructed block filled by get_into(); empty without memory.
psram::Array<settings::Settings> copy()
{
  psram::Array<settings::Settings> p = heap_settings();
  if (p)
  {
    get_into(p[0]);
  }
  return p;
}

namespace
{

// The firmware default of one bool field, from a heap block (no Settings object on the caller's stack); false
// without memory.
bool default_flag(bool settings::Settings::*member)
{
  const psram::Array<settings::Settings> d = heap_defaults();
  return d ? d[0].*member : false;
}

} // namespace

// One bool field under the mutex (any task); after a lock timeout the field of the last committed copy (K-16), the
// firmware default when there is no settings block or a writer stays inside its copy.
bool flag(bool settings::Settings::*member)
{
  if (s_cur == nullptr)
  {
    return default_flag(member);
  }
  rtos::MutexLock lock(s_mutex, kLockWait);
  if (lock.locked())
  {
    return s_cur->*member;
  }
  bool value = false;
  if (seq_copy::read(s_seq, s_cur->*member, value, kSeqCopyTries, seq_wait))
  {
    LOGE(kTag, "flag(): lock timeout - last committed copy");
    return value;
  }
  LOGE(kTag, "flag(): lock timeout, writer stuck - firmware default");
  return default_flag(member);
}

namespace
{

// Shared body of update() and update_web(): merges `patch` (`web_fields` skips om_ip_*), validates, and under the
// lock stores the result in NVS when settings::may_save() allows it for `source`, otherwise only in RAM.  Listeners are
// notified of every applied change when `notify_listeners`.  `what` names the caller in the log.  The merged result
// lives in a heap block; without memory the result is StorageError and nothing changes.  Any task.
UpdateResult apply_update(JsonObjectConst patch, bool web_fields, settings::SaveSource source,
                          const char *what, bool notify_listeners = true)
{
  UpdateResult result;
  const psram::Array<settings::Settings> next_block = heap_settings();
  if (!next_block)
  {
    LOGE(kTag, "update: out of memory");
    result.status = UpdateResult::Status::StorageError;
    return result;
  }
  settings::Settings &next = next_block[0];
  if (s_cur == nullptr)
  {
    result.status = UpdateResult::Status::StorageError;
    return result;
  }
  {
    rtos::MutexLock lock(s_mutex, kLockWait);
    if (!lock.locked())
    {
      result.status = UpdateResult::Status::Busy;
      return result;
    }
    const settings::ValidationResult merged =
        web_fields ? settings::apply_web_json<kFields>(*s_cur, patch, next)
                   : settings::apply_json<kFields>(*s_cur, patch, next);
    result.validation = validate_update(merged, next);
    if (!result.validation.ok())
    {
      result.status = UpdateResult::Status::Invalid;
      return result;
    }
    result.changed = settings::diff(*s_cur, next);
    if (result.changed == 0)
    {
      return result; // nothing to save
    }
    // An unreadable or skipped record is kept until a user save; an automatic change then lives in RAM only.
    const bool persist = settings::may_save(s_stored.load(), source, s_fields_reset.load(std::memory_order_acquire));
    if (persist && !save_locked(next))
    {
      result.status = UpdateResult::Status::StorageError;
      result.changed = 0;
      return result;
    }
    seq_copy::write(s_seq, [&] { *s_cur = next; });
    if (persist)
    {
      s_stored.store(settings::StoredState::Loaded);
      s_fields_reset.store(false, std::memory_order_release);
      s_loaded.store(true);
    }
    else
    {
      LOGW(kTag, "settings changed in RAM only (stored record not overwritten)");
    }
  }
  LOGI(kTag, "settings updated%s (groups 0x%02lx)", what, static_cast<unsigned long>(result.changed));
  if (notify_listeners)
  {
    notify(result.changed);
  }
  return result;
}

} // namespace

// Partially updates settings from `patch` (all fields; passes through om_ip_*); see apply_update().
UpdateResult update(JsonObjectConst patch, settings::SaveSource source)
{
  return apply_update(patch, false, source, "");
}

// Like update(), but skips om_ip_* fields (read-only from the web form); always a user save.
UpdateResult update_web(JsonObjectConst patch)
{
  return apply_update(patch, true, settings::SaveSource::User, " from web");
}

// Stores the network of the Wi-Fi setup wizard without listeners (see config_store.h); the patch with the password
// copy goes with the document.
bool store_wifi_setup(const char *ssid, const char *pass)
{
  JsonDocument patch;
  settings::wifi_setup_patch(ssid, pass, patch.to<JsonObject>());
  const UpdateResult r =
      apply_update(patch.as<JsonObjectConst>(), true, settings::SaveSource::User, " by the Wi-Fi setup", false);
  patch.clear();
  if (!r.ok())
  {
    LOGE(kTag, "Wi-Fi setup network not stored (status %u)", static_cast<unsigned>(r.status));
  }
  return r.ok();
}

// Resets settings to firmware defaults (no network, no password) and saves to NVS.
// Notifies listeners with the bits of the groups that changed. The defaults live in a heap block and the changed
// bits are taken under the lock, so no Settings object sits on the caller's stack (Z-541).
// Returns false on a lock timeout, no memory or a failed NVS write (settings unchanged).
bool reset_to_defaults()
{
  const psram::Array<settings::Settings> next = heap_defaults();
  if (!next || s_cur == nullptr)
  {
    LOGE(kTag, "reset: out of memory");
    return false;
  }
  // The defaults carry no Secret Key: a new one is generated so the integration stays on.  Only in an image with the
  // CLU emulation (Z-866, A1-10: rule G6, no Grenton field group and no key generator elsewhere).
  if constexpr (kFields.clu)
  {
    if (fill_secret_key(next[0]))
    {
      LOGI(kTag, "CLU Secret Key generated");
    }
  }
  uint32_t changed = 0;
  {
    rtos::MutexLock lock(s_mutex, kLockWait);
    if (!lock.locked() || !save_locked(next[0]))
    {
      return false;
    }
    changed = settings::diff(*s_cur, next[0]);
    seq_copy::write(s_seq, [&] { *s_cur = next[0]; });
    s_stored.store(settings::StoredState::Loaded);
    s_fields_reset.store(false, std::memory_order_release);
    s_loaded.store(true);
  }
  LOGW(kTag, "settings reset to firmware defaults");
  notify(changed);
  return true;
}

// Stores the admin hash under the lock and persists the whole record (see config_store.h).
bool set_admin_hash(const web_session::StoredHash &hash)
{
  const psram::Array<settings::Settings> next_block = heap_settings();
  if (!next_block || s_cur == nullptr)
  {
    LOGE(kTag, "admin hash: out of memory");
    return false;
  }
  settings::Settings &next = next_block[0];
  uint32_t changed = 0;
  {
    rtos::MutexLock lock(s_mutex, kLockWait);
    if (!lock.locked())
    {
      return false;
    }
    next = *s_cur;
    settings::set_admin_hash(next, hash);
    changed = settings::diff(*s_cur, next);
    if (!save_locked(next))
    {
      return false;
    }
    seq_copy::write(s_seq, [&] { *s_cur = next; });
    s_stored.store(settings::StoredState::Loaded);
    s_fields_reset.store(false, std::memory_order_release);
    s_loaded.store(true);
  }
  notify(changed);
  return true;
}

// Loaded or missing record without a reset admin_hash (see config_store.h).
bool admin_store_trusted()
{
  const settings::StoredState state = s_stored.load();
  if (state != settings::StoredState::Loaded && state != settings::StoredState::Missing)
  {
    return false;
  }
  return !(s_fields_reset.load(std::memory_order_acquire) && settings::admin_hash_reset(s_replaced));
}

// Copies the network fields of the firmware defaults over `dst` (defaults in a heap block, none on the caller's
// stack).  Any task; false without memory.
bool factory_network_into(settings::Settings &dst)
{
  const psram::Array<settings::Settings> defaults = heap_defaults();
  if (!defaults)
  {
    LOGE(kTag, "factory network: out of memory");
    return false;
  }
  settings::copy_network_fields(dst, defaults[0]);
  return true;
}

// Registers a listener (up to kMaxListeners).  Any task, also while another task saves (the slot is published after
// it is written, Z-866).  Returns false for nullptr, when the limit is reached or the settings lock stays busy.
bool add_listener(Listener listener)
{
  if (listener == nullptr)
  {
    return false;
  }
  // Before init() there is no mutex yet: only the start code runs then, no saving task.
  rtos::MutexLock lock(s_mutex, kLockWait);
  const bool guarded = s_mutex == nullptr || lock.locked();
  const int count = s_listener_count.load(std::memory_order_relaxed);
  if (!guarded || count >= kMaxListeners)
  {
    LOGE(kTag, "listener not registered (%s)", guarded ? "table full" : "lock busy");
    return false;
  }
  s_listeners[count] = listener;
  s_listener_count.store(count + 1, std::memory_order_release);
  return true;
}

} // namespace config_store
