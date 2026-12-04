#pragma once

// Plugins host (docs/clu-plugins.md). Single public header for the plugins module.
// Two tasks: cluplug (Lane::Fast: the ESP32 plugin, files of /plugins/) and cluio (Lane::Slow: the MQTT
// plugin, docs/clu-plugins.md 12, the 1-Wire plugin, 13, the RS485 / Modbus RTU transport, 15, and the Modbus
// channel plugin, 16).
//
// Exception dependency: power_manager calls plugins::shutdown() before deep sleep
// (documented in power_manager.h alongside net::shutdown() and ui::set_active()).
//
// Call plugins::start() once, after grenton::start() and core_fs::init().
//
// Files: the cluplug task owns /plugins/ on LittleFS.  Other tasks never write there; an HTTP
// handler validates the content with lib/plugins/plugins_model and hands it over with write_file(),
// which waits for the result (docs/clu-plugins.md 4.7).
// Board configuration: /plugins/board.json holds the board function modes (3.3).  The cluplug task
// reads it once at start, before the plugins take their pins; a change works after a restart.
// Plugin buses (4.3): /plugins/rs485-<n>.json, /plugins/i2c.json, /plugins/pcf<n>.json (bus_files.cpp) and the
// 1-Wire list of /plugins/onewire.json; every claim of every plugin is checked by check_resources().  A board
// revision counter in RAM changes with every save of the board, 1-Wire or bus files (optimistic lock of the page).

#include <cstddef>
#include <cstdint>

#include "board_config.h"
#include "bus_config.h"
#include "channel_binding.h"
#include "esp32_config.h"
#include "grenton_devices.h"
#include "instance_file.h"
#include "issue_list.h"
#include "mqtt_config.h"
#include "mqtt_payload.h"
#include "modbus_bus.h"
#include "modbus_config.h"
#include "modbus_runtime.h"
#include "mqtt_runtime.h"
#include "bus_runtime.h"
#include "ds18x20.h"
#include "sensor_calibration.h"
#include "onewire_config.h"
#include "pcf_model.h"
#include "rom_search.h"
#include "plugin_health.h"
#include "target_parse.h"
#include "app/app_config.h"
#include "bsp/board.h"
#include "core/supervisor.h"

namespace plugins
{

// View of one channel (for the web UI and for the port bridge)
struct ChannelView
{
  const char *id = nullptr;        // "gpio6", "backlight"
  const char *label = nullptr;     // label shown in the web UI ("GPIO<n>", Polish for the backlight)
  ChannelKind kind = ChannelKind::DigitalIn;
  uint8_t gpio = 0xFF;             // pin number; 0xFF for the backlight
  uint8_t mode = 0;                // Esp32Mode of a pin channel (0 = off); 2 (dout) for the backlight
  bool enabled = false;            // mode not "off" and the pin may be used (available)
  bool available = false;          // the pin may be used with the active board function modes
  bool strapping = false;          // boot pin - warning in the web UI
  const char *connector = nullptr; // connector, e.g. "Sensor (HY2.0 3P)"
  int32_t value = 0;               // input: 0/1 or raw ADC; output: level on the pin
  bool has_lua = false;            // output: a module port drives it and Lua is loaded
  int32_t lua_value = 0;           // output: value set by Lua (valid with has_lua)
  bool taken_by_onewire = false;   // the 1-Wire plugin owns the pin (the channel is unavailable)
  // Value channel (mode ain with "value"): `value` is the raw ADC; `hundredths` the voltage in 0.01 V (the value
  // of the bound AnalogIN, or the terminal voltage while unbound), valid with `has_volts`.
  bool value_channel = false;
  bool has_volts = false;
  int32_t hundredths = 0;
  uint16_t scale_mv = 0;           // value channel: option scale_mv (0 = direct pin)
  bool adc_error = false;          // value channel: the last reading had no calibration (nothing is sent)
};

// Irregularity of one port binding (docs/clu-plugins.md 4.4, 5.3).
struct BindingIssueView
{
  uint32_t sn = 0;                                  // module serial number
  const char *port = nullptr;                       // port id from the type catalogue ("din0")
  char target[grenton::devices::kTargetMax + 1] = {}; // the binding as written in the module list
  BindingIssue issue = BindingIssue::None;
  // RangeMismatch: nominal range of the port in V (10 / 5) and the channel's terminal full scale in mV.
  uint8_t port_v = 0;
  uint16_t channel_mv = 0;
};

// Binding issues of one plugin check: the first cfg::kCluPlugIssueMax kept, all counted (saturating at 255).
using BindingIssues = IssueList<BindingIssueView, cfg::kCluPlugIssueMax>;

// A file of the plugin directory that is not a working plugin (docs/clu-plugins.md 4.7).
struct PluginFileIssue
{
  char id[kTargetPartMax + 1] = {}; // file name without ".json"
  InstanceIssue issue = InstanceIssue::Ok;
};

// --- Life cycle ---

// Initialises and starts the cluplug and cluio tasks.  Called once from the app loop, before grenton::start() (the
// plugins' fixed state comes before the Lua heap, Z-515).
void start();

// True once both tasks finished their start: the cluplug plugins are initialised and the cluio plugins (MQTT, 1-Wire,
// RS485, Modbus) initialised and ran their first step.  Any task (atomics).
bool started();

// Ends the start grace of the pin samples (operator 2026-11-17): called once by the app loop when the CLU emulation
// started (or was left out).  Failed sample gaps before it are only summed and logged once as info; later ones count
// for the dashboard and log a warning.  Any task (atomic).
void note_clu_started();

// The hardware test (diag/hwtest) started (`running` true) or ended: while it runs and for
// cfg::kHwtestAfterEffectMs after its end, a failed pin-sample gap is the test's own load (its flash reads stop the
// cache on both cores of a plain ESP32), neither counted nor logged as a warning (Z-1031).  Any task (atomics).
void note_hwtest(bool running);

// Keeps the current output levels and holds the GPIO before deep sleep (4.6: the outputs keep
// their state, not the safe value).  Called by power_manager before esp_deep_sleep_start(); waits
// at most cfg::kCluPlugShutdownWaitMs.  Returns at once if the cluplug task is not running.
void shutdown();

// --- State and channels (callable from any task) ---

// Number of channels of the ESP32 plugin (pin channels + backlight).
size_t channel_count();

// Number of channels in use (mode not "off" and pin available, backlight not counted).
size_t channel_enabled_count();

// View of a channel (index 0..channel_count()-1).  false = out of range.
bool channel_at(size_t index, ChannelView &out);

// true = Lua loaded; the outputs hold the values from Lua (not the safe state)
bool lua_ready();

// Pin sampling of the cluplug pass (Z-752, Z-770) as the dashboard shows it: the pin sample period in ms, the
// tolerance in ms past the due sample, the sample gaps beyond it since start (an irregularity), how late the last
// such gap was read [ms] and the longest high-priority pass since start [us].
struct SamplerView
{
  uint8_t period_ms = 0;
  uint16_t tolerance_ms = 0;
  uint32_t missed = 0;
  uint32_t last_late_ms = 0;
  uint32_t pass_max_us = 0;
};
// Copy of the pin sampling state.  Any task.
SamplerView sampler_view();

// Binding irregularities of the last output snapshot (see EspPlugin).  Any task.
size_t binding_issue_count();
bool binding_issue_at(size_t index, BindingIssueView &out);

// Number of configured pin channels that cannot use their pin with the active board function modes
// (e.g. GPIO11 as an input while microSD is in mode "sd").  Any task.
size_t unavailable_channel_count();

// Number of voltage channels in use whose last reading could not be calibrated (adc_error).  Any task.
size_t adc_error_channel_count();

// Files of the plugin directory that are not a working plugin (unknown type, broken file), found at
// start.  Any task.
size_t plugin_file_issue_count();
bool plugin_file_issue_at(size_t index, PluginFileIssue &out);

// Start failures of the plugins that are faults of the fault model (O0 §1 plugin, D9): working state or saved
// configuration copy without memory, plugin task not created.  Each stays set for the run.
enum class StartFault : uint8_t
{
  Esp32NoMemory,      // ESP32 plugin state or outputs snapshot (plugin.esp32NoMemory)
  BoardCopyNoMemory,  // saved bus configuration copy (plugin.configCopyNoMemory "board")
  Esp32CopyNoMemory,  // saved ESP32 configuration copy ("esp32")
  ModbusCopyNoMemory, // saved Modbus configuration copy ("modbus")
  CluPlugTask,        // cluplug task not created (plugin.taskFailed "cluplug")
  CluIoTask,          // cluio task not created ("cluio")
  Count,
};

// True when start failure `f` happened in this run.  Any task (atomic).
bool start_fault(StartFault f);

// Health of the plugins for the dashboard and /health/ready (plugin_health.h).  Any task; reads a
// copy of the grenton status for the input queue overflow.
PluginHealth health();

// --- Files and board configuration ---

// Path of the board configuration file on LittleFS.
inline constexpr char kBoardConfigPath[] = "/plugins/board.json";

// Result of write_file().
enum class FileWriteResult : uint8_t
{
  Ok = 0,
  Busy,        // a previous write is still being done
  TooLarge,    // data longer than cfg::kCluPlugWriteMaxBytes
  BadPath,     // path outside /plugins/ or longer than cfg::kCluPlugFilePathMax - 1
  NotRunning,  // the cluplug task does not serve file writes (not started)
  NoFiles,     // LittleFS is not mounted
  WriteFailed, // LittleFS refused the write; the old file is kept
  Timeout,     // no result within cfg::kCluPlugFileWaitMs: cancelled, not done (Z-863); only a write already under
               // way gets a second wait and may finish after it
  NoMemory,    // no block for the copy of the data (taken only for the duration of one write)
  NotFound,    // read_file(): the file does not exist
  ReadFailed,  // read_file(): LittleFS refused the read
};

// True for a write result worth retrying at once: a previous write still running (Busy) or the wait ran out
// (Timeout).  Any task.
inline constexpr bool write_retryable(FileWriteResult r)
{
  return r == FileWriteResult::Busy || r == FileWriteResult::Timeout;
}

// Hands `len` bytes for `path` to the cluplug task, which writes them atomically (.tmp, then
// rename), and waits for the result, feeding `wdt`.  Called from an HTTP handler only, after the
// content was validated.  Never writes itself.
FileWriteResult write_file(const char *path, const char *data, size_t len, supervisor::WdtRequestGuard &wdt);

// Hands the removal of `path` (a file of /plugins/; a missing file counts as removed) to the cluplug task and waits
// like write_file().  Called from an HTTP handler only.
FileWriteResult remove_file(const char *path, supervisor::WdtRequestGuard &wdt);

// Hands the read of `path` (a file of /plugins/ of at most cfg::kCluPlugWriteMaxBytes) to the cluplug task and waits
// like write_file().  On Ok `out` is a block of `len` + 1 bytes (the file and a NUL, PSRAM first) that the caller owns
// and frees with psram::release(); otherwise `out` is nullptr.  Called from an HTTP handler only (one requester: the
// httpd task).
FileWriteResult read_file(const char *path, char *&out, size_t &len, supervisor::WdtRequestGuard &wdt);


// Modes in effect since start (the pins are assigned with them).  Any task.
board_model::BoardConfig board_config_active();

// Modes last saved in /plugins/board.json; equal to the active ones until a save.  Any task.
board_model::BoardConfig board_config_saved();

// How the file was read at start (states and their API texts: plugin_health.h).  Any task.
BoardConfigState board_config_state();

// Records the modes just written to /plugins/board.json (after write_file() returned Ok).
// Called from the HTTP handler.
void note_board_config_saved(const board_model::BoardConfig &cfg);

// Configuration of the ESP32 plugin last saved (equal to the one in effect except for a moment after
// a save).  Any task; the copy is about 350 B.
Esp32Config esp32_config_saved();

// Parses a client ESP32 configuration (`PUT /api/plugins/config?id=esp32` body, the `plugins.esp32` part of a backup)
// into `out` with the board spec and the board function modes `fn_modes` (esp32_config_parse()), then the rule of the
// board's locked bindings (Z-794): Locked on the first channel whose mode or invert differs from the locked binding
// of the spec that names it (esp32_check_locked() with the spec's module set and the module catalogue).  Any task
// (pure).
Esp32ConfigResult esp32_parse_client(JsonVariantConst root, const uint8_t *fn_modes, Esp32Config &out);

// How /plugins/esp32.json was read at start (same states as the board file).  Any task.
BoardConfigState esp32_config_state();

// Records the configuration just written to /plugins/esp32.json (after write_file() returned Ok); the
// cluplug task applies it in its next loop.  Returns false when it could not be handed over (the
// file is written; it applies after a restart).  Called from the HTTP handler.
bool note_esp32_config_saved(const Esp32Config &cfg);

// --- Port bridge ---

// Called from the cluplug task after poll(): forwards a port-input event to grenton through
// grenton::post_port_input().  Returns false when the queue is full; the caller keeps the
// event in its edge-merge state and offers it again in the next loop.
// sn         – module serial number
// port_index – number of the DIN object within its class (DIN 0-7), not the port position
// value      – new stable value after debounce
// edge_count – number of edges merged into this event (1 = no intermediate edges)
bool deliver_input(uint32_t sn, uint8_t port_index, bool value, uint8_t edge_count);

// --- MQTT plugin (docs/clu-plugins.md 12; the cluio task owns it) ---

// Channel file and the CA certificate of "mqtts://" in mode "ca" (both written through write_file()).
inline constexpr char kMqttConfigPath[] = "/plugins/mqtt.json";
inline constexpr char kMqttCaPath[] = "/plugins/mqtt-ca.pem";

// State of the plugin for the dashboard and /api/status.  Any task (a copy).
struct MqttStatus
{
  bool enabled = false;           // settings: MQTT on
  bool settings_valid = false;    // URL parsed and, in CA mode, a CA file present
  bool running = false;           // the client is started
  bool connected = false;         // connected to the broker
  bool tls = false;               // "mqtts://"
  bool tls_insecure = false;      // "mqtts://" with "do not verify the certificate"
  bool ca_present = false;        // /plugins/mqtt-ca.pem exists and is not empty
  mqtt_model::Level level = mqtt_model::Level::Off;
  mqtt_model::LastError last_error = mqtt_model::LastError::None;
  uint32_t last_error_age_s = 0;  // seconds since the last error (valid when last_error != None)
  uint32_t rx_per_s = 0;          // messages received per second (last whole second)
  uint32_t tx_per_s = 0;          // messages published per second
  uint32_t rx_per_min = 0;        // messages received in the last whole minute
  uint32_t tx_per_min = 0;        // messages published in the last whole minute
  uint32_t rx_total = 0;
  uint32_t tx_total = 0;
  uint32_t connects = 0;          // successful connections since the start
  bool flapping = false;          // at least cfg::kMqttFlapConnects connections within cfg::kMqttFlapWindowMs
  uint32_t decode_errors = 0;     // payloads rejected (no change of the port)
  mqtt_model::DecodeError last_decode_error = mqtt_model::DecodeError::Ok;
  uint32_t last_decode_error_age_s = 0; // seconds since the last rejected payload (valid when decode_errors > 0)
  bool decode_errors_recent = false; // the last rejection is younger than cfg::kMqttRecentS
  uint32_t publish_failed = 0;    // messages the client refused (not connected, socket error)
  bool publish_failed_recent = false; // the last refusal is younger than cfg::kMqttRecentS
  uint32_t events_dropped = 0;    // received events lost because the event queue was full
  uint16_t channels = 0;
  uint16_t no_data = 0;           // input channels without data (never received or timed out)
  uint16_t binding_issues = 0;    // port bindings to a missing or incompatible MQTT channel
  uint16_t mirror_ports = 0;      // ports of the port mirror (0 while both mirror switches are off)
  bool mirror_no_memory = false;  // a mirror switch is on, but its memory could not be allocated (nothing mirrored)
  uint16_t temps_sensors = 0;     // valid 1-Wire sensors of the last kc868 temperature round (0 while off)
  uint16_t temps_period_s = 0;    // period of the temperature rounds (0 while off)
  BoardConfigState config = BoardConfigState::Missing; // load state of /plugins/mqtt.json
  bool no_memory = false;         // switched on, but the working state got no memory: MQTT off (idle status)
  char prefix[cfg::kMqttTopicMax + 1] = {}; // topic prefix in effect
};

// One channel for the web page.  Any task (a copy).
struct MqttChannelView
{
  char id[mqtt_model::kIdMax + 1] = {};
  mqtt_model::Dir dir = mqtt_model::Dir::In;
  char topic[cfg::kMqttTopicMax + 1] = {};  // topic in effect (own or default of the bound port); "" unbound
  bool bound = false;                   // linked to a port that fits the direction and the type (works)
  bool linked = false;                  // a module port names the channel ("mqtt/<id>"), fitting or not
  uint32_t sn = 0;                      // linked module (0 when not linked)
  const char *port = "";                // linked port id (catalogue literal)
  BindingIssue issue = BindingIssue::None; // linked: KindMismatch when the port does not fit
  const char *unit = "";                // unit of the linked port's value ("°C", "%", "V", "")
  bool paused = false;                  // the channel is paused (input: messages ignored; output: no publish)
  mqtt_model::ChanType type = mqtt_model::ChanType::Auto;
  uint32_t timeout_s = 0;               // input: "no data" time of the settings, every channel (0 = never)
  char source_topic[cfg::kMqttTopicMax + 1] = {}; // topic in effect when bound, else the own topic ("" = none)
  bool has_rom = false;                 // the topic or field path names a thermometer ROM (hub table)
  char rom[onewire_model::kRomTextLen + 1] = {};
  bool sensor = false;                  // bound to the temperature port of a ONE_WIRE sensor module
  bool gestures = false;                // bound to a binary input: takes the press gestures (mqtt_gesture.h)
  bool sensor_lost = false;             // sensor: the data ended by the timeout ("zgubiony")
  bool sensor_connected = false;        // sensor: the object got the connect report
  bool has_value = false;               // input: a valid value arrived and did not time out
  char value[mqtt_model::kOutTextMax + 1] = {}; // input: last valid value; output: last published payload
  uint32_t age_s = 0;                   // seconds since that value
  uint32_t errors = 0;                  // input: rejected payloads
  mqtt_model::DecodeError last_error = mqtt_model::DecodeError::Ok;
  bool rejected = false;                // input: the last message was rejected (last_error is its cause)
  char field[cfg::kMqttFieldMax + 1] = {}; // the channel's JSON field path ("" = whole payload)
  char name[mqtt_model::kChannelNameCap + 1] = {}; // display name ("" = the page shows the id)
  bool has_msg = false;                 // input: a message was received (mqtt_channel_message gives it)
  bool msg_truncated = false;           // that message was longer than cfg::kMqttLastPayloadBytes
  uint32_t msg_age_s = 0;               // seconds since that message
};

// Request of the web page for the listen session of the field picker (docs/clu-plugins.md 12.9).
struct MqttListenRequest
{
  bool start = false;                       // false = stop the running session
  char filter[cfg::kMqttTopicMax + 1] = {}; // checked by lib/plugins/mqtt_model listen_filter_check
  uint16_t duration_s = 0;                  // cfg::kMqttListenMinS..cfg::kMqttListenMaxS
};

// What happened to a listen request.
enum class MqttListenResult : uint8_t
{
  Ok = 0,    // handed to the cluio task (a start replaces a running session: one session at a time)
  Off,       // MQTT is off: no session
  Busy,      // the view was busy longer than cfg::kMqttViewLockWaitMs
};

// State of the listen session (a copy).
struct MqttListenHead
{
  bool active = false;
  bool subscribed = false;  // the filter is subscribed with the current connection
  bool shared = false;      // an input channel has the same subscription (the session did not subscribe)
  bool no_memory = false;   // the last start found no memory for the session
  char filter[cfg::kMqttTopicMax + 1] = {};
  uint32_t remaining_s = 0;
  uint8_t count = 0;        // topics seen
  uint8_t cap = 0;          // topics the session keeps (cfg::kMqttListenTopics)
  uint32_t dropped = 0;     // messages on new topics after the store was full
};

// One topic of the listen session (a copy).
struct MqttListenTopicView
{
  char topic[mqtt_model::kTopicCap + 1] = {};
  char payload[cfg::kMqttLastPayloadBytes + 1] = {};
  bool truncated = false;
  uint32_t age_s = 0;
  uint32_t count = 0;
};

// Status of the plugin.  Any task; before the cluio task runs: disabled defaults.  In the gatealarm image the status
// of the alarm gateway's broker session (no channels, mirrors or temperatures).
MqttStatus mqtt_status();

// The MQTT image parts (compile-time, G3): the module channels with their mirrors, temperatures, channel file and web
// API in the full image; the alarm gateway of the gatealarm image instead (docs/gate-alarm/alarm.md 6.4);
// neither in the tfbus image, whose broker session serves only the notifier (operator 2026-11-25, no CLU emulation).
// Callers of the channel functions above check kMqttChannels, callers of the gateway functions below kMqttGate.
inline constexpr bool kMqttChannels = board::kFeatures.mqtt && board::kFeatures.clu && !board::kFeatures.gate_alarm;
inline constexpr bool kMqttGate = board::kFeatures.mqtt && board::kFeatures.gate_alarm;

// --- MQTT alarm gateway (gatealarm image, plugins/mqtt/mqtt_gate.cpp, docs/gate-alarm/alarm.md 6.2) ---

// One message taken from the latest-state slot store: the topic, the payload (not NUL-terminated, may be empty: a
// removed retained message) and its retain flag.  About 1.2 KB: the caller keeps it off the stack (PSRAM).
struct GateSlot
{
  char topic[cfg::kGateAlarmTopicMax + 1] = {};
  char payload[cfg::kGateAlarmPayloadMax] = {};
  uint16_t len = 0;
  bool retained = false;
};

// Session snapshot of the gateway for the Grenton side and the dashboard.
struct GateSession
{
  bool enabled = false;      // MQTT switched on in the settings
  bool configured = false;   // gate_alarm_pub_prefix set (subscriptions possible)
  bool connected = false;    // broker connected
  bool subscribed = false;   // every filter of the current prefix subscribed with this connection
  mqtt_model::LastError error = mqtt_model::LastError::None; // last broker session error
  uint32_t oversize = 0;     // messages over cfg::kGateAlarmPayloadMax / kGateAlarmTopicMax or split by the client
  uint32_t full = 0;         // messages of a new topic with every slot taken
  uint32_t coalesced = 0;    // unread slot overwritten by a newer message of its topic (not lost)
  uint32_t lock_drops = 0;   // messages dropped because the slot store lock was busy
  uint32_t snapshot_restarts = 0; // subscriptions made anew (connection, prefix or scenes change)
  uint32_t outbox_drops = 0; // commands refused (outbox full, too long, not connected) or not sent
  uint16_t slots = 0;        // slots in use
};

// Takes the oldest unread slot into `out`; false when none waits or the gateway is off.  Grenton task (stage 7).
bool gate_take(GateSlot &out);

// True once after the gateway subscribed anew (connection, prefix or scenes change): the hub sends its retained
// snapshot again and the mapper starts a new snapshot.  Grenton task (stage 7).
bool gate_take_snapshot_restart();

// Queues a command for the hub: `topic` (at most cfg::kGateAlarmTopicMax) and `payload` (at most
// cfg::kGateAlarmCommandMax), published by the cluio task with QoS 1 without retain.  false when the outbox
// (board::kGateAlarm.command_queue entries) is full, a text is too long or the broker is not connected (counted in
// outbox_drops).  Grenton task (stage 7).
// Answer of gate_publish_post (I2): Retry for a full outbox or a broker not connected, Refused for a text too long for
// the gateway (it never fits, so it must not block the queue).
enum class GatePost : std::uint8_t
{
  Ok,
  Retry,
  Refused,
};
GatePost gate_publish_post(const char *topic, const char *payload);

// Copy of the gateway's session snapshot; the disabled defaults while MQTT is off or the lock is busy.  Any task.
GateSession gate_session();

// Channels of the configuration in effect.  Any task.  mqtt_channel_at() is false out of range or when
// the view is busy for longer than cfg::kMqttViewLockWaitMs.
size_t mqtt_channel_count();
bool mqtt_channel_at(size_t index, MqttChannelView &out);

// Last message of channel `index` (cut, valid UTF-8) into `out` (`cap` bytes with the NUL).  false = out of range,
// no message or the view busy.  Any task.
bool mqtt_channel_message(size_t index, char *out, size_t cap);

// Hands a listen request to the cluio task (applied in its next loop).  Any task (HTTP handler).
MqttListenResult mqtt_listen_request(const MqttListenRequest &req);

// Copies the listen session: the head and at most `cap` topics into `topics` (head.count says how many are
// valid, at most `cap`).  false = MQTT off or the view busy (head: inactive).  Any task.
bool mqtt_listen_copy(MqttListenHead &head, MqttListenTopicView *topics, size_t cap);

// Binding irregularities of the MQTT plugin (same shape as the ESP32 ones).  Any task.
size_t mqtt_binding_issue_count();
bool mqtt_binding_issue_at(size_t index, BindingIssueView &out);

// Operating limits of the MQTT channel file (cfg::kMqtt* in app_config.h).  Any task.
mqtt_model::Limits mqtt_limits();

// Configuration last saved (equal to the one in effect except for a moment after a save).  Any task;
// `out` should be in PSRAM (about 8 KB).  While MQTT is off the file is read into `out` (Z-187 b).  false = not
// loaded yet or the mutex is busy (out: defaults).
bool mqtt_config_saved(mqtt_model::Config &out);

// How /plugins/mqtt.json was read at start.  Any task.
BoardConfigState mqtt_config_state();

// Records the configuration just written to /plugins/mqtt.json (after write_file() returned Ok); the
// cluio task applies it in its next loop.  false = not handed over (it applies after a restart).
// Called from the HTTP handler.
bool note_mqtt_config_saved(const mqtt_model::Config &cfg);

// Records that /plugins/mqtt-ca.pem was written (`present`: not empty).  The cluio task reloads it and
// restarts the client.  Called from the HTTP handler after write_file() returned Ok.
void note_mqtt_ca_saved(bool present);

// --- 1-Wire plugin (docs/clu-plugins.md 13; the cluio task owns it) ---

// File of the plugin (bus list: ids, switches, pins), written through write_file().
inline constexpr char kOneWireConfigPath[] = "/plugins/onewire.json";

// State of one bus for the dashboard and /api/status.  Any task (a copy).
struct OneWireBusStatus
{
  char id[onewire_model::kBusIdMax + 1] = {};
  uint8_t gpio = onewire_model::kNoPin;
  onewire_model::BusState state = onewire_model::BusState::Off;
  uint16_t sensors = 0;          // entries of this bus' table
  uint16_t present = 0;          // of them answering
  uint16_t lost = 0;             // of them lost thermometers
  uint32_t crc_errors = 0;       // on this bus since it started
  bool scanning = false;         // a scan of this bus waits or runs
  bool too_many = false;         // its last scan found more devices than its table holds
  uint16_t duplicate_roms = 0;   // ROMs its last scan found that another bus already reads (kept there)
};

// State of the plugin for the dashboard and /api/status: the totals of all buses and each bus.  Any task (a copy).
struct OneWireStatus
{
  bool enabled = false;          // configuration in effect: at least one bus on
  uint8_t gpio = onewire_model::kNoPin; // pin of the first bus (deprecated single-bus field)
  onewire_model::BusState bus = onewire_model::BusState::Off; // worst state of the enabled buses (deprecated)
  onewire_model::Level level = onewire_model::Level::Off;
  uint16_t sensors = 0;          // entries of the sensor table (found by the scan or bound)
  uint16_t present = 0;          // sensors whose last read cycle gave a temperature
  uint16_t lost = 0;             // bound or found thermometers without a valid reading now
  uint16_t bound = 0;            // sensors a module port names
  uint16_t unsupported = 0;      // devices of another family (listed, never read)
  uint32_t crc_errors = 0;       // scratchpads or ROM codes with a wrong CRC since the start
  uint32_t read_errors = 0;      // reads without an answer (no presence, all FF / 0) since the start
  bool scanning = false;         // a scan waits or runs
  bool scanned = false;          // a scan finished since the start
  uint32_t last_scan_age_s = 0;  // seconds since the last finished scan (valid with `scanned`)
  uint8_t last_scan_found = 0;   // devices the last scan found
  onewire_model::SearchResult last_scan_result = onewire_model::SearchResult::Done;
  bool too_many = false;         // a last scan found more devices than its table holds (or the board limit)
  uint16_t binding_issues = 0;
  uint16_t duplicate_roms = 0;   // sum of the buses' duplicate_roms
  BoardConfigState config = BoardConfigState::Missing; // load state of /plugins/onewire.json
  bool no_memory = false;        // a bus is on, but the working state got no memory: 1-Wire off (idle status)
  bool awaiting_sensors = false; // onewire_model::awaiting_sensors(): an empty bus is information, not a fault
  uint8_t bus_count = 0;         // entries of `buses`: every bus of the configuration in effect
  OneWireBusStatus buses[onewire_model::kBusMax];
};

// One sensor of the table for the web page.  Any task (a copy).
struct OneWireSensorView
{
  char rom[onewire_model::kRomTextLen + 1] = {}; // 16 hex digits; the binding target is "onewire/<rom>"
  onewire_model::Family family = onewire_model::Family::Unsupported;
  char bus[onewire_model::kBusIdMax + 1] = {}; // id of the bus whose table holds it ("ow2")
  uint8_t gpio = onewire_model::kNoPin;         // pin of that bus
  uint32_t clu_sn = 0;          // SN the CLU gives this sensor (low 32 bits of the serial, F-82)
  bool found = false;           // seen by a scan since the start
  bool bound = false;           // a module port names it
  uint32_t sn = 0;              // bound module (ONE_WIRE)
  bool present = false;         // last read cycle gave a temperature
  bool lost = false;            // a thermometer that failed cfg::kOneWireLostAfterReads read cycles in a row
  bool has_value = false;       // a temperature was read since the start
  int16_t tenths = 0;           // last temperature in 1/10 degree, corrected when `corrected` (valid with has_value)
  bool corrected = false;       // a switched-on entry of the thermometer correction applies to it
  int16_t raw_tenths = 0;       // the same reading before the correction (valid with has_value)
  uint8_t bits = 0;             // resolution of that reading
  uint32_t age_s = 0;           // seconds since that reading
  uint32_t errors = 0;          // failed reads since the start
  onewire_model::ReadError last_error = onewire_model::ReadError::Ok;
};

// Status of the plugin.  Any task; before the cluio task runs: off defaults.
OneWireStatus onewire_status();

// Sensors of the table.  Any task.  onewire_sensor_at() is false out of range or when the view is busy
// for longer than cfg::kOneWireViewLockWaitMs.
size_t onewire_sensor_count();
bool onewire_sensor_at(size_t index, OneWireSensorView &out);

// Binding irregularities of the 1-Wire plugin (same shape as the ESP32 ones).  Any task.
size_t onewire_binding_issue_count();
bool onewire_binding_issue_at(size_t index, BindingIssueView &out);

// Configuration last saved (equal to the one in effect except for a moment after a save).  Any task.
// false = not loaded yet or the mutex is busy (out: defaults).
bool onewire_config_saved(onewire_model::Config &out);

// How /plugins/onewire.json was read at start.  Any task.
BoardConfigState onewire_config_state();

// True when an enabled 1-Wire bus of the configuration in effect takes `gpio`: the ESP32 plugin does not use
// it.  Any task.
bool onewire_pin_taken(uint8_t gpio);
// onewire_pin_taken() on a board with the 1-Wire plugin; false without it (no bus takes a pin).  Any task.
inline bool onewire_pin_in_use(uint8_t gpio)
{
  if constexpr (board::kFeatures.onewire)
  {
    return onewire_pin_taken(gpio);
  }
  else
  {
    return false;
  }
}

// Records the configuration just written to /plugins/onewire.json (after write_file() returned Ok); the
// cluio task applies it in its next loop.  false = not handed over (it applies after a restart).
// Called from the HTTP handler.
bool note_onewire_config_saved(const onewire_model::Config &config);

// Asks the cluio task for a scan of every enabled bus (each after its read cycle in progress).  false = no
// bus is on.  Called from the HTTP handler.
bool onewire_request_scan();

// --- 1-Wire thermometer correction (onewire_cal.cpp; operator 2026-10-19, docs/odstepstwa.md) ---

// Per-sensor coefficients y = a * x + b (lib/plugins/onewire_model sensor_calibration.h), written through write_file().
inline constexpr char kOneWireCalPath[] = "/plugins/onewire-cal.json";

// State of the correction.  Any task (a copy of atomics).
struct OneWireCalStatus
{
  bool enabled = false;   // setting ow_calibration as the cluio task last took it
  bool active = false;    // the table is in memory and applied (enabled and allocated)
  bool pending = false;   // a setting change or a saved file waits for the cluio task
  bool no_memory = false; // the table could not be allocated (the readings pass through unchanged)
  BoardConfigState file = BoardConfigState::Missing; // how the file was read last (meaningful while active)
  uint8_t count = 0;      // entries of the table
  uint8_t applied = 0;    // of them switched on
  uint8_t max = 0;        // entries the table holds (the board's sensor limit)
};
OneWireCalStatus onewire_cal_status();

// Copy of entry `index` of the table.  false out of range, while off or while the table is busy for longer than
// cfg::kOneWireViewLockWaitMs.  Any task.
bool onewire_cal_entry_at(size_t index, onewire_model::CalEntry &out);

// Records that /plugins/onewire-cal.json was just written (after write_file() returned Ok); the cluio task reads it
// again in its next loop.  Called from the HTTP handler.
void note_onewire_cal_saved();

// --- RS485 / Modbus RTU transport (docs/clu-plugins.md 15; the cluio task owns the buses) ---
//
// One bus per enabled /plugins/rs485-<n>.json (bus index n - 1).  Consumers submit Modbus jobs to a bus and take
// the result later by ticket from their own task; the cluio task runs one transaction per bus at a time.  A bus
// that is switched off or re-routed ends its queued and active jobs with TxError::Aborted (a switched-off bus
// frees its queue: take() then answers Unknown).

// State and counters of bus `index` for the web page; `id` is "rs485-<index + 1>".
struct Rs485BusView
{
  char id[board_model::kBusIdMax + 1] = {};
  modbus_rtu::BusState state = modbus_rtu::BusState::Off;
  modbus_rtu::BusStats stats;
  bool slave = false;            // the bus answers a master from the GATE slave map (counters count requests)
  bool slave_map_failed = false; // the last GATE slave map could not be stored (no memory)
};

// Copies the view of bus `index` (< board_model::kMaxRs485Buses); false when the bus is not configured.  A bus
// whose lock is busy answers its last view read (shown off with zero counters only before the first read,
// Z-863).  Any task (HTTP handlers).
bool rs485_view(uint8_t index, Rs485BusView &out);

// Queues `job` on bus `index`; `ticket` set on Ok.  NoBus while the bus is off or in conflict, Full when its queue
// is full, Invalid for a request outside the Modbus limits.  Any task except cluio (bounded lock wait; a busy lock
// answers Full).
modbus_rtu::SubmitResult rs485_submit(uint8_t index, const modbus_rtu::Job &job, uint32_t &ticket);

// Result of `ticket` on bus `index`: Done (copied, ticket freed), Pending, or Unknown (taken, cancelled, expired
// after cfg::kRs485ResultKeepMs, or the bus was switched off).  A busy lock answers Pending.  Consumer's task.
modbus_rtu::TakeResult rs485_take(uint8_t index, uint32_t ticket, modbus_rtu::Result &out);

// Withdraws a queued job or drops a result; false when unknown or in flight.  Consumer's task.
bool rs485_cancel(uint8_t index, uint32_t ticket);

// Slave role of the GATE (ModbusSlaveConfigRTU, docs/gate-modbus/modbus.md 8.1): while a map is published the first
// enabled bus answers a Modbus master from it with the given serial format and takes no jobs (submit answers NoBus).
// publish copies the map (PSRAM) and the format; `serial` nullptr ends the role.  false when the lock was busy, the
// transport is not running or the copy could not be allocated (the caller publishes again).  Grenton task.
bool rs485_slave_publish(const modbus_rtu::SerialParams *serial, const modbus_rtu::SlaveRegister *entries,
                         uint16_t count);
// Stores the registers of map entry `index`; false when the lock was busy or the index is outside the map.
bool rs485_slave_set(uint16_t index, const uint16_t *regs);
// Takes the oldest map entry a master wrote; false when none (or the lock was busy).
bool rs485_slave_take(uint16_t &index, uint16_t *regs);

// --- Modbus channel plugin (docs/clu-plugins.md 16; the cluio task owns it) ---
//
// Register channels of /plugins/modbus.json on the RS485 buses, bound to module ports ("modbus/<id>").  Built with
// the rs485 and modbus features: callers use these inside if constexpr (docs/architektura.md G3).  With the GATE
// identity the channels are hidden and do not run (cluio.cpp, bus_files.cpp force_gate_rs485).

// Channel file (written through write_file()).
inline constexpr char kModbusConfigPath[] = "/plugins/modbus.json";

// State of the plugin for the dashboard and /api/status.  Any task (a copy).
struct ModbusStatus
{
  uint16_t channels = 0;       // channels of the configuration in effect
  uint16_t bound = 0;          // of them bound to a port that fits
  uint16_t no_data = 0;        // bound input channels, not paused, without a valid answer (never or timed out)
  uint16_t failing = 0;        // bound channels whose last transaction or value failed
  uint16_t binding_issues = 0; // "modbus/..." port bindings to a missing or unfitting channel
  uint32_t errors = 0;         // failed transactions and refused values since the start
  bool no_memory = false;      // channels configured, but the working state could not be allocated
  BoardConfigState config = BoardConfigState::Missing; // load state of /plugins/modbus.json
};

// One channel for the web page.  Any task (a copy).
struct ModbusChannelView
{
  char id[modbus_model::kIdMax + 1] = {};
  bool bound = false;           // linked to a port that fits the register type (works)
  bool linked = false;          // a module port names the channel ("modbus/<id>"), fitting or not
  uint32_t sn = 0;              // linked module (0 when not linked)
  const char *port = "";        // linked port id (catalogue literal)
  BindingIssue issue = BindingIssue::None; // linked: KindMismatch when the port does not fit
  bool output = false;          // bound to a DOUT / AnalogOUT (written), else read
  bool paused = false;
  bool has_value = false;       // input: a valid value that did not time out; output: a value was written
  double value = 0;             // input: last valid value (port units); output: last value written
  uint32_t age_s = 0;           // seconds since that value
  uint32_t errors = 0;          // failed transactions and refused values since the start
  modbus_model::ChannelError last_error = modbus_model::ChannelError::None; // of the last transaction
  uint8_t last_exception = 0;   // exception code of the last Exception error (0 = none)
};

// Status of the plugin.  Any task; before the cluio task runs: defaults.
ModbusStatus modbus_status();

// Channels of the configuration in effect.  Any task; modbus_channel_at() is false out of range or when the view is
// busy for longer than cfg::kModbusViewLockWaitMs.
size_t modbus_channel_count();
bool modbus_channel_at(size_t index, ModbusChannelView &out);

// Binding irregularities of the Modbus plugin (same shape as the ESP32 ones).  Any task.
size_t modbus_binding_issue_count();
bool modbus_binding_issue_at(size_t index, BindingIssueView &out);

// Operating limit of the channel file (the board limit modbus_channels).  Any task.
modbus_model::Limits modbus_limits();

// Configuration last saved (equal to the one in effect except for a moment after a save).  Any task; `out` should be
// in PSRAM (about 4 KB).  false = not loaded yet or the mutex is busy (out: defaults).
bool modbus_config_saved(modbus_model::Config &out);

// How /plugins/modbus.json was read at start.  Any task.
BoardConfigState modbus_config_state();

// Records the configuration just written to /plugins/modbus.json (after write_file() returned Ok); the cluio task
// applies it in its next loop.  false = not handed over (it applies after a restart).  Called from the HTTP handler.
bool note_modbus_config_saved(const modbus_model::Config &cfg);

// --- Plugin buses and board resources (docs/clu-plugins.md 4.3) ---

// Plugins of this build per bus kind: with the board's bus_max they limit the buses PUT /api/board/buses accepts.
// The own I2C buses and the expanders count only on a board with the i2c_expander feature, the RS485 buses only
// with the rs485 and modbus features (build_limits()).
constexpr uint8_t kBuildUartPlugins = board_model::kMaxRs485Buses; // the RS485 transport runs every bus of the list
constexpr uint8_t kBuildOneWirePlugins = onewire_model::kBusMax; // the 1-Wire plugin runs up to bus_max buses
constexpr uint8_t kBuildI2cPlugins = board_model::kMaxI2cBuses;  // the PCF857x plugin runs up to bus_max own buses
// Operator expanders: the PCF857x instances of the board left after its own devices, at most the list storage (8 on the
// S3 boards).
constexpr uint8_t kBuildExpanderPlugins =
    board::kLimits.pcf_instances - board::kSpec.device_count < board_model::kMaxExpanders
        ? static_cast<uint8_t>(board::kLimits.pcf_instances - board::kSpec.device_count)
        : board_model::kMaxExpanders;

// Limits of this build on this board.  Any task.
board_model::ResourceLimits build_limits();

// File of the own I2C buses; the RS485 and expander files are numbered by position (rs485_path, expander_path).
inline constexpr char kI2cBusesPath[] = "/plugins/i2c.json";

// "/plugins/rs485-<index + 1>.json" and "/plugins/pcf<index + 1>.json" into `out`.
void rs485_path(uint8_t index, char *out, size_t cap);
void expander_path(uint8_t index, char *out, size_t cap);

// Saved RS485, own I2C and expander lists (the 1-Wire list is filled from the 1-Wire file).  Any task.  false = not
// loaded yet or the mutex is busy (out: the defaults of the board).
bool buses_saved(board_model::BusesConfig &out);

// Records the lists just written (after every write_file() / remove_file() returned Ok) and changes the revision.
// false = not recorded (mutex busy).  Called from an HTTP handler.
bool note_buses_saved(const board_model::BusesConfig &cfg);

// Worst load state of the bus files at start (Loaded when every present file was valid, Missing without files).
BoardConfigState buses_config_state();

// Revision of the board configuration (board, 1-Wire and bus files) since start; changes with every save.  Any task.
uint16_t board_rev();

// Saved configurations of all plugins and their claims (about 3 KB: the caller keeps it in PSRAM).
struct ResourceView
{
  board_model::BusesConfig buses;
  Esp32Config esp32;
  onewire_model::Config onewire;
  board_model::ClaimSet claims;
};

// Fills `out` from the saved configurations (ESP32 channels first: the existing owner, then the buses).  false =
// a configuration was busy or the claim storage is full.  Any task (HTTP handlers).
bool resource_view(ResourceView &out);

// --- PCF857x expander plugin and own I2C buses (docs/clu-plugins.md 14; the cluplug task owns them) ---
// Only on a board with the i2c_expander feature: callers use these inside if constexpr (docs/architektura.md G3).

// One channel of an expander for the web page.
struct ExpanderChannelView
{
  char id[kPcfChannelIdMax + 1] = {};
  PcfMode mode = PcfMode::Off;     // din / dout / off
  bool invert = false;             // logical level = inverted pin level (active_low of a board device too)
  bool value = false;              // din: filtered sample level; dout: level written
  bool bound = false;              // a module port names the channel
  uint32_t sn = 0;                 // that module
  const char *port = "";           // its port id (catalogue literal)
};

// One expander instance (board device first, then pcf1..pcf8).  Any task (a copy, about 0.5 KB: callers keep it in
// PSRAM).
struct ExpanderView
{
  char id[kPcfInstanceIdMax + 1] = {};
  char name[kPcfNameMax + 1] = {};
  bool builtin = false;
  PcfState state = PcfState::Off;
  char bus[kPcfInstanceIdMax + 1] = {};
  uint8_t addr = 0;
  uint8_t int_gpio = kPcfNoGpio;
  uint8_t count = 0;
  ExpanderChannelView ch[kPcfMaxChannels];
};

// Number of instances and one of them (index 0..expander_count()-1).  Any task; false out of range or when the
// view is busy for longer than cfg::kPcfViewLockWaitMs.
size_t expander_count();
bool expander_at(size_t index, ExpanderView &out);

// Instances whose state is no_ack, pin_conflict or addr_conflict, plus own buses that failed to start.  Any task.
size_t expander_fault_count();

// True while the plugin state, an expander instance or the published view could not be allocated (the expander
// is then missing from expander_at()).  Any task.
bool expander_no_memory();

// Binding irregularities of the expander channels (same shape as the ESP32 ones).  Any task.
size_t expander_binding_issue_count();
bool expander_binding_issue_at(size_t index, BindingIssueView &out);

// State text of board device `index` of the spec ("ok", "no_ack", ...; "off" before the plugin started).  Any task.
const char *board_device_state(uint8_t index);

// State of own I2C bus `index` (position in /plugins/i2c.json) for the dashboard.  Any task.
struct OwnI2cView
{
  char id[board_model::kBusIdMax + 1] = {};
  bool enabled = false;
  bool running = false;
  bool failed = false; // enabled, but the controller did not start
  bool pin_conflict = false; // not started: its pins conflict with the board or another plugin (Z-874 A4-03)
};
size_t own_i2c_count();
bool own_i2c_at(size_t index, OwnI2cView &out);

// Index of the own bus with id `bus_id`, or -1.  Any task.
int own_i2c_index(const char *bus_id);

// Result of the last scan of an own bus (the board bus has bsp::i2c_scan_snapshot()).
struct OwnI2cScanView
{
  uint32_t seq = 0;
  uint32_t started_ms = 0;
  uint32_t duration_ms = 0;
  bool complete = false;
  uint8_t found[16] = {};
};

// Asks the cluplug task for a scan of own bus `index`; the copy of its last result.  Any task.
void own_i2c_scan_request(uint8_t index);
bool own_i2c_scan_view(uint8_t index, OwnI2cScanView &out);

} // namespace plugins
