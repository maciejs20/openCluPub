#pragma once

// Ustawienia panelu w NVS – dostęp wielowątkowy i powiadomienia o zmianach.
//
// Model (pola, walidacja, JSON) jest w lib/core/settings_model. Ten moduł:
//  - wczytuje ustawienia przy starcie (brak/uszkodzone -> wartości domyślne),
//  - zwraca KOPIĘ (get()) – nigdy wskaźnik do danych współdzielonych,
//  - zapisuje zmiany atomowo (walidacja -> NVS -> pamięć -> powiadomienia).
// Słuchacze są wołani w zadaniu, które zmieniło ustawienia (np. httpd) – mają
// tylko odnotować zmianę (flaga/kolejka), a pracę wykonać we własnym zadaniu.
// Listeners get only the changed groups (CR-5); the owner task reads the newest settings itself.

#include <ArduinoJson.h>

#include <cstdint>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/build_switch.h"
#include "core/psram.h"
#include "settings_diff.h"
#include "settings_model.h"
#include "web_session.h"

namespace config_store
{

// The optional settings field groups of this image (settings_model FieldSet, G6 refined 2026-10-23): the Grenton
// fields with the CLU emulation (the identity field not in the gatealarm image, whose identity is fixed), the MQTT
// fields with the MQTT plugin, the TF-Bus module fields with the tfbus firmware class, the startupPortal fields only
// with the compile-time switch (net::kStartupPortal, Z-932).  Every read, check and JSON of the settings goes through
// it, so an absent group is neither stored nor shown.  The gatealarm image has the MQTT broker fields without the
// channel fields (no module channels, docs/gate-alarm/alarm.md 6.4) and, alone, the alarm gateway fields (7.2).  The
// tfbus image has the broker fields too (its session serves only the notifier, operator 2026-11-25) and no channel
// fields: the channel group = plugins::kMqttChannels (MQTT with the CLU emulation, not gatealarm).
// The Wi-Fi roaming field exists with Wi-Fi, the light sleep field with Wi-Fi and without Ethernet (Z-1023, Z-1018).
inline constexpr settings::FieldSet kFields{ board::kFeatures.clu,         board::kFeatures.mqtt,
                                             board::kFeatures.tfbus_slave, build_switch::kStartupPortal,
                                             !board::kFeatures.gate_alarm,
                                             board::kFeatures.clu && !board::kFeatures.gate_alarm,
                                             board::kFeatures.gate_alarm,
                                             board::kFeatures.wifi,
                                             board::kFeatures.wifi && !board::kFeatures.ethernet };

// Changed-group bits (argument to listeners): defined with their decision in lib settings_diff.h (Z-933, K-09).
using Changed = settings::Changed;
using enum settings::Changed;

// Settings listener: gets only the changed-group bits (CR-5).  It runs in the task that saved the settings, after the
// lock, so two overlapping saves may deliver their bits in either order: a listener only sets flags and its own task
// reads the newest settings when it acts on them (never config_store::get() in the listener: a whole Settings on the
// caller's stack, Z-541/Z-544).
using Listener = void (*)(uint32_t changed);

// Loads the settings: true = read from NVS; false = firmware defaults (first start, an error, or `skip_nvs`: the
// crash-loop escalation after repeated crashes during setup(), NVS is then not read and stays as it is).
bool init(bool skip_nvs = false);
// True when init() read the settings from NVS.
bool loaded_from_nvs();
// True when a stored record existed but could not be used (corrupt, or settings of a newer firmware): openClu runs
// on defaults in RAM and keeps that record until a user save (web form, screen, port 24 shell, settings reset);
// automatic changes (Lua/OM) stay in RAM meanwhile.  Any task.
bool stored_unreadable();
// True when init() got no memory for the settings block: firmware defaults run and saving is refused for this boot
// (fault sys.settingsNoMemory).  Any task.
bool no_memory();
// Names of the stored fields replaced by their default at start (Z-870, settings::apply_stored_json_lenient); empty
// when none or after a successful save.  Any task.
void replaced_fields(settings::ReplacedFields &out);
// True when the Secret Key is derived in memory only (unreadable record, or the stored key reset at start, Z-870).
// Any task.
bool key_derived_only();
// Stores a derived Secret Key in memory only, when key_derived_only() and the key is empty.  Grenton task.
bool set_derived_secret(const char *key);

// Copy of the current settings under the lock; after a lock timeout the last committed copy, never a torn one (K-16).
// Any task (a whole Settings on the caller's stack).
settings::Settings get();

// Copies the current settings into `dst` under the lock (any task); no Settings temporary on the caller's stack.
// Returns true when the copy was taken under the lock, false after a lock timeout (`dst` then holds the last
// committed copy, K-16; platform contract `bool get_into`).
bool get_into(settings::Settings &dst);

// Copy of the current settings in a heap block (PSRAM first, internal RAM without PSRAM), for a caller whose stack must
// not hold a whole Settings (frame limit of scripts/build/stack_frame_check.py); empty without memory.  Any task.
psram::Array<settings::Settings> copy();

// One bool field of the current settings (e.g. &settings::Settings::mqtt_enabled), read under the lock without a
// Settings copy on the caller's stack.  Any task; after a lock timeout the field of the last committed copy (K-16).
bool flag(bool settings::Settings::*member);

// Result of update() and update_web(): the status, the validation error and the changed groups.
struct UpdateResult
{
  enum class Status : uint8_t
  {
    Ok = 0,
    Invalid,      // walidacja: szczegóły w `validation`
    Busy,         // nie udało się przejąć blokady
    StorageError, // zapis w NVS nieudany – ustawienia bez zmian
  };
  Status status = Status::Ok;
  settings::ValidationResult validation;
  uint32_t changed = 0; // bity Changed

  bool ok() const { return status == Status::Ok; }
};

// Partial update from JSON (all fields).  On an error nothing changes.  `source` decides whether the change may
// overwrite an unreadable or skipped stored record (settings::may_save); when not, it applies in RAM only.  Any task.
UpdateResult update(JsonObjectConst patch, settings::SaveSource source);

// Partial update from the web form / port 24 shell (skips the read-only om_ip_* fields); always a user save.
UpdateResult update_web(JsonObjectConst patch);

// Stores `ssid` and `pass` as the station network with the DHCP mode (settings::wifi_setup_patch) and writes it to
// NVS, without notifying listeners: the net task already runs these credentials of the Wi-Fi setup wizard and the
// device restarts next (espPlatform contract section 26).  True = stored.  Any task (the httpd task).
bool store_wifi_setup(const char *ssid, const char *pass);

// Stores `hash` as the admin password (settings::set_admin_hash: the legacy clear password is cleared) and writes the
// record to NVS whatever the stored state (the store of web::auth_backend() and the start migration, Z-915); listeners
// get kChangedAuth.  Any task; false on a lock timeout, no memory or a failed NVS write (settings unchanged).
bool set_admin_hash(const web_session::StoredHash &hash);
// True when the stored admin password can be trusted (Z-915): the record was loaded or is missing, and its admin_hash
// was not replaced by "none" at start (settings::admin_hash_reset).  An unreadable or skipped record fails closed.
// Any task.
bool admin_store_trusted();

// Restores the firmware defaults (empty Wi-Fi and passwords, Z-931) and saves them.
bool reset_to_defaults();

// Replaces the network fields of `dst` (settings::copy_network_fields) with the firmware defaults: the factory access
// point of the crash-loop escalation (net mode FactoryAp).  Any task; false without memory for the defaults (`dst`
// unchanged).
bool factory_network_into(settings::Settings &dst);

// At most kMaxListeners listeners, registered from any task, also after httpd started (Z-866); the slot count and the
// modules that register are in cfg::kConfigListenerSlots.  False when the table is full or the lock wait ran out;
// the caller then reports note_listener_missing().
constexpr int kMaxListeners = cfg::kConfigListenerSlots;
bool add_listener(Listener listener);
// Records that the settings listener of `module` (a static name, e.g. "mqtt") could not be registered: its settings
// changes apply only after a restart (fault sys.listenerMissing).  At most kMaxListeners names; a repeat is kept
// once.  Any task.
void note_listener_missing(const char *module);
// Copies at most `cap` recorded module names into `out`; returns their number.  Any task.
uint8_t listener_missing(const char **out, uint8_t cap);

} // namespace config_store
