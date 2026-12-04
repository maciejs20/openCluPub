#pragma once

// Grenton protocol task: loads user.lua and om.lua, handles UDP 1234 and TFTP 69.
// Call start() once, after net::start().
// status() and the port-bridge API may be called from other tasks; they return copies.
//
// Thread safety:
//   status()             – any task (reads a snapshot under a mutex)
//   request()            - any task (atomic flag, performed by the grenton task)
//   post_port_input()    – cluplug task (never waits)
//   take_port_input()    – grenton task only
//   port_outputs_seq()   – any task (std::atomic read)
//   port_inputs_seq()    – any task (std::atomic read)
//   port_targets_seq()   – any task (std::atomic read)
//   copy_port_outputs()  – cluplug task (copies the snapshot under a mutex with timeout)
//   devices_value(), devices_module(), queue_devices_doc(), devices_result() – httpd task
//   find_element_name() – any task
//   gate_mode(), identity_name() – any task
//   gate_alarm_forget(), gate_alarm_confirm_hub(), gate_alarm_restore_map() – httpd task (wait for the grenton task)
//   gate_alarm_status(), gate_alarm_view_copy(), gate_alarm_map_json(), gate_alarm_restore_check() – any task
//   project_stored()     – any task
//   post_onewire_bind()  – cluio task (never waits)
//   copy_onewire_bind()  – any task (copies under a mutex with timeout)
//
// Dependency exception (CLAUDE.md §1): the grenton task calls power_manager (power_manager.h only):
// set_grenton_inhibit() (D-07), status() for the LCD state, and set_cpu_boost() around every script
// load, so the load runs at the active CPU clock also with the screen off (operator decision 2026-10-12).

#include <ArduinoJson.h>

#include "bsp/board.h"
#include "app/app_config.h"
#include "grenton_devices.h"
#include "port_reading.h"
#include "sensor_autobind.h"
#include "loop_meter.h"
#include "tree_names.h"

#include <cstddef>
#include <cstdint>

namespace grenton
{

// Per-port output value + target mapping exported to the cluplug task (devices::Outputs).
// Index layout mirrors devices::List: modules[m].value[p] is the Lua integer value of
// the port at position p of the module's type port list (devices::port_at), not the
// number of the DOUT object within its class; modules[m].target[p] is the target string.
// Values are meaningful for PortKind::Out ports and, since 0.2.52, for PortKind::In ports (the last state the
// DIN object got); modules[m].level[p] is the value an AnalogOUT (PortKind::ValueOut) holds, the value channel of
// that port, or the last value a data source gave a PortKind::Value port (valid while reported[p]).
// `type` lets the cluplug task convert between positions and object numbers
// (devices::object_of_port / port_of_object).
using PortOutputsSnapshot = devices::Outputs;

// Why the Lua VM runs the CLU emergency script: none, a load error of the project, (GATE identity) a ModbusRTU
// object with DataType float and DataWidth 16 or 48, which sends the GATE into emergency mode (M:6304), or a stored
// project file that existed but could not be read (Z-881, openClu addition A-128: no rename, one retry), or no
// a:\MAIN.LUA and no a:\BAD_M.LUA stored at the start (the CLU's own reaction, overview "Lua_Task"; the page
// treats it as the wait for Object Manager while no project key is set, A-130).
enum class EmergencyCause : uint8_t
{
  None = 0,
  LoadError,
  GateModbusFloat,
  ReadError,
  NoProject,
};

struct Snapshot
{
  // False only in the copy status() returns when its lock wait ran out (Z-152): every other field is
  // then empty and must not be taken as the module state; the caller keeps its last value.
  bool read_ok = false;
  bool running = false;
  bool enabled = false;
  bool factory = false;
  bool project_key_set = false;
  bool tftp = false;
  bool files = false;
  bool udp = false;
  bool tftp_listen = false;
  bool devices = false;
  bool workspace = false;
  bool lua_loaded = false;
  // Cause when the Lua VM is running the CLU emergency script (dump:445532); None otherwise.  One byte like the bool
  // it replaced: the snapshot must not grow.
  EmergencyCause lua_emergency = EmergencyCause::None;
  // TCP frame channel 2001 listener open (0.2.25; it stays closed after a failed open, like the CLU).  In the padding
  // before events_dropped: a copy of the snapshot lives on task stacks, so it must not grow.
  bool tcp_listen = false;
  // Module list diagnostics (MD-1): devices.json could not be used (the default list runs), the port-outputs refresh
  // was skipped for lack of memory, an io_din8 or value_io object state could not be allocated, 1-Wire sensors
  // without a hub removed at load (saturating 255).  Four bytes before events_dropped, no padding added.
  bool devices_file_rejected = false;
  // devices.json exists but could not be read at start (Z-891): default list, saves refused until a restart.
  bool devices_file_read_error = false;
  bool outputs_refresh_skipped = false;
  bool object_alloc_failed = false;
  std::uint8_t sensors_dropped = 0;
  // Sources a locked fixed module lost at the start load (Z-936, saturating 255).
  std::uint8_t bindings_dropped = 0;
  uint16_t events_dropped = 0;
  // Event runs of the Lua VM stopped by the per-pass bound with events still queued (an event loop of the project,
  // saturating 65535).  In the padding after events_dropped: the snapshot must not grow.
  uint16_t event_pass_limits = 0;
  // Event/OnInit coroutines aborted after cfg::kGrentonLuaSliceMs without yielding (D-10), since the current project
  // start.
  std::uint32_t lua_slice_timeouts = 0;
  // openClu host steps (object tick, client report, internal event) that ended with a Lua error and were skipped,
  // since the current project start.
  std::uint32_t lua_host_errors = 0;
  std::uint8_t telnet_level = 0;
  bool telnet_listen = false;
  bool telnet_client = false;
  // OBJECT:new calls of the last load answered nil because a virtual class pool of 64 was full (R-1), at most 255.
  // Kept next to the telnet flags so the snapshot (a copy lives in internal RAM) has no padding gap.
  std::uint8_t pool_full = 0;
  std::uint32_t telnet_dropped = 0;
  // Service shell port 24: listener open, client connected, login data set in grenton_secrets.h.
  bool telnet_shell_listen = false;
  bool telnet_shell_client = false;
  bool telnet_shell_credentials = false;
  // True when FreeDraw drawing command buffer exceeded capacity (512 commands).
  bool freedraw_overflow = false;
  // Number of port-input events dropped because the queue was full (docs/clu-plugins.md 4.5).
  std::uint32_t port_input_overflow = 0;
  // Port-output updates (DOUT/AOUT values, DIN states, Inertion bytes) lost because the waiting queue was full, and
  // the lock timeouts that made updates wait for the next pass (Z-933, G-02).
  std::uint32_t port_updates_lost = 0;
  std::uint32_t port_updates_deferred = 0;
  // Number of successful script loads since start (the ESP32 plugin sees a reload it was too slow to see as
  // lua_loaded false: module reset and level offer, S2).
  std::uint32_t lua_loads = 0;
  std::uint32_t clu_log_bytes = 0;
  std::uint32_t lua_heap_used = 0;
  std::uint32_t lua_heap_peak = 0;
  std::uint32_t lua_heap_limit = 0;
  std::uint32_t lua_heap_denied = 0;
  // Lua allocations refused because PSRAM had no block while the limit allowed them (0.1.263, Z-187).
  std::uint32_t lua_heap_failed = 0;
  // Per-operation file buffers that could not be allocated: a built file (CONFIG.JSON, ...), the shell copy block,
  // the old Object Settings or Storage text (Z-187, Z-718; saturates).
  std::uint16_t file_buffer_no_memory = 0;
  // Frames dropped or not sent because their buffer block could not be allocated: a received UDP frame, a resp:
  // answer, an execute(0, lua) to another CLU (Z-515; saturates).
  std::uint16_t frame_no_memory = 0;
  std::uint16_t remote_too_long = 0;
  // True while the last save of the user Storage boxes to a:\ failed; retried with a backoff (Z-154).
  bool storage_save_failed = false;
  // True when the last req_start_ftp could not write the project key to NVS (the CLU ignores that result and starts
  // TFTP anyway; after a restart the old key would come back).
  bool key_store_failed = false;
  // True when a Thermostat found the Scheduler pool (64) full, so it has no hidden Scheduler and its Data / Min /
  // Max answer nil (A-36), since the last script load.
  bool therm_no_scheduler = false;
  // TCP channel 2001 (0.2.25), in the padding after the flags above: the QoS link to another CLU up, connected
  // clients, frames and answers dropped since start (an answer the client socket did not take at once, I-22, a frame
  // without memory, a client that could not be taken), saturating at 255.
  bool qos_link = false;
  std::uint8_t tcp_clients = 0;
  std::uint8_t tcp_dropped = 0;
  // Client reports not sent: over cfg::kGrentonClientReportMaxBytes or no memory (Z-13), since the
  // Lua machine was opened (Vm part) and since start (frame part).
  std::uint32_t client_reports_dropped = 0;
  // Changed reports of MQTT clients (SYSTEM:mqttRegister) since the Lua machine was opened: the CLU publishes them to
  // the Grenton cloud, which openClu does not emulate (A-21), so they go nowhere.
  std::uint32_t client_reports_cloud = 0;
  // SmartPanel touch inputs lost because the input queue was full (Z-155), since start.  A release the
  // ui task posts again later is not counted.
  std::uint32_t smartpanel_input_dropped = 0;
  // SmartPanel button presses the grenton task could not deliver (no open Lua, no PANEL_BUTTON with that number)
  // and failed Lua handlers of PANEL_BUTTON events (error or no free coroutine), since start; each also shows the
  // red error frame of the SmartPanel view.
  std::uint32_t smartpanel_key_undelivered = 0;
  std::uint32_t smartpanel_key_handler_errors = 0;
  // Remote calls to another CLU made by PANEL_BUTTON handlers that could not be sent (no network, UDP error) or got
  // no answer in the remote session time, since start; also shows the red error frame.
  std::uint32_t smartpanel_key_remote_failed = 0;
  // SmartPanel thermostat page: objects whose Object_X_Id the CLU code refuses (over 23 characters, or "CLU"
  // without "->"), and requests dropped by the full request ring of 15, since the last script load.
  std::uint8_t smartpanel_therm_ids_refused = 0;
  // Event handlers refused because the Lua heap had no room for their coroutine or arguments (Z-543), since start,
  // saturating at 255.  In the padding byte before udp_send_failed: the snapshot does not grow.
  std::uint8_t events_no_memory = 0;
  // UDP datagrams the socket refused (sendto error, e.g. ENOMEM when Wi-Fi had no TX buffer), since start,
  // saturating at 65535 (0.2.7); the dashboard shows a warning.  Placed after the
  // 8-bit fields so it is aligned without a gap.
  std::uint16_t udp_send_failed = 0;
  std::uint32_t smartpanel_therm_req_dropped = 0;
  uint32_t sn = 0;
  char phase[12] = {};
  char ip[16] = {};
  // Różnica adresu z OBJECT:new(0, ip, ...) vs rt.ip (D-06)
  char clu_ip[16] = {};
  bool ip_mismatch = false;
  // Stan adresu z OM: wynik ostatniego req_set_clu_ip i ewentualna rozbieżność
  uint8_t om_ip_result = 0xffu; // grenton_ip::OmIpResult (0xff = jeszcze nie było req_set_clu_ip)
  bool om_ip_pending = false;  // true = oczekiwanie na potwierdzenie przez net
  uint8_t ip_mismatch_reason = 0; // grenton_ip::IpMismatch (zakodowany jako uint8_t)
  // Tryb adresu z ustawień
  char ip_mode[8] = {};
  // Adres nadany przez OM (gdy ustawiony)
  char om_ip_addr[16] = {};
  // Adres z ostatniego req_set_clu_ip
  char om_req_ip[16] = {};
  char lua[48] = {};
  char lua_req[48] = {}; // ostatnie odrzucone req:; puste, gdy ostatnie się udało
  // OBJECT:new calls of the last load refused because every object slot of the board was taken (answered nil, F-75),
  // the limit and the name of the first one (/api/status grenton.limit_overflow); count 0 = none.
  std::uint16_t slot_overflow_count = 0;
  std::uint16_t slot_overflow_max = 0;
  char slot_overflow_name[24] = {};
  // Visibility fields of the audit 2026-10-28 (Z-864), at the end so the block stays aligned (4 + 4 + 16 + 4 bytes):
  // frames no key opened and frames the key phase rejected since start, saturating (A3-02), with the sender of the
  // last dropped one ("" = none yet);
  std::uint16_t frames_not_opened = 0;
  std::uint16_t frames_rejected = 0;
  // frames dropped in the running burst (not opened + rejected), 0 once a frame is handled again (Z-1002);
  std::uint16_t frames_dropped_burst = 0;
  // req: answers lost because every deferred slot (cfg::kGrentonDeferredReqMax) was used, since start (A3-08);
  std::uint32_t req_queue_full = 0;
  char frames_refused_from[16] = {};
  // the user Storage file could not be read at start (the boxes came up empty; A3-03) and, when it could not be kept
  // aside as /user-storage.bad either, its saves wait so the only copy is not replaced;
  bool storage_load_failed = false;
  bool storage_save_blocked = false;
  // a:\SETTINGS.USR was not fully restored, or its last write failed, until a write succeeds (A3-04).
  bool object_settings_failed = false;
  // The Secret Key in use is the derived fallback, and its device seed lives only in RAM this boot (/api/status
  // grenton.key_derived, key_seed_volatile).
  bool key_derived = false;
  bool key_seed_volatile = false;
  // Objects without an openClu plugin (stubs) and module objects whose module is not on the module list, of the
  // loaded Lua scripts (0 while none are loaded); /api/status clu.lua_stubs,
  // lua_missing_modules and the fault model read the numbers instead of the "lua" text.
  std::uint16_t lua_stubs = 0;
  std::uint16_t lua_missing_modules = 0;
};

void start();

// True when a:\\MAIN.LUA is stored on LittleFS (stat(), not fopen: Z-881); false while the storage is not mounted.
// Any task; used by setup() before start() (serial wait, Z-882).
bool project_stored();
// True when a:\BAD_M.LUA (a project set aside after a failed start) is stored; same probe and tasks as
// project_stored().
bool bad_main_stored();
Snapshot status();

// Use of the board limits by the module (/api/status "board.limits"): TF-Bus modules and 1-Wire sensors of the
// published module list and the size of its JSON, object slots of the last script load (and the most of any load),
// coroutine jobs in use (and the most at once).  Peaks since start.  Any task: atomics written by the grenton task.
struct Usage
{
  std::uint16_t modules = 0;
  std::uint16_t sensors = 0;
  std::uint16_t object_slots = 0;
  std::uint16_t object_slots_peak = 0;
  std::uint16_t coroutines = 0;
  std::uint16_t coroutines_peak = 0;
  std::uint32_t devices_json = 0;
};
Usage usage();

// The board can take the CLU_GATE_MODBUS identity: the GATE classes are built only with RS485 and Modbus
// (scripts/build/features.py "rs485_modbus") and the Lua engine, which runs them (its directory src/grenton/script/).
// Modbus-only GATE behaviour (RS-485 forced on, the Modbus step, the TCP register map, the emergency float objects)
// asks this switch.
inline constexpr bool kGateAvailable = board::kFeatures.rs485 && board::kFeatures.modbus && board::kFeatures.lua;

// The image is the gatealarm firmware class: it always runs the CLU_GATE_ALARM identity (docs/gate-alarm/alarm.md
// 1.3, 9.1; features.py "gate_alarm").
inline constexpr bool kGateAlarm = board::kFeatures.gate_alarm;

// The image can run a GATE identity (GATE MODBUS by the setting, or the gatealarm class): the shared GATE behaviour
// (no module list, the GATE firmware texts and type numbers, the GATE start cause, the catalogue policy, the screen)
// asks this switch.
inline constexpr bool kGateBuild = kGateAvailable || kGateAlarm;

// True when openClu runs a GATE identity: constant true in a gatealarm image; with kGateAvailable CLU_GATE_MODBUS
// (D-01 note, operator M-A 2026-10-14) by the grenton_identity setting read at the first call after boot and kept (a
// change of the setting restarts openClu).  In this mode there is no TF-Bus module list (devices.json stays on
// flash, unread), no module classes and the Modbus channels of the plugin do not run.  Any task.  Constant false on
// a board without kGateBuild, so the GATE branches of its callers are not built there (op. 2026-10-23).
// The identity read and kept by grenton.cpp (call through gate_mode()).  Any task.
bool gate_mode_read();
// GATE identity of this boot: true in a gatealarm image, gate_mode_read() on a board with kGateAvailable, else false.
// Any task.
inline bool gate_mode()
{
  if constexpr (kGateAlarm)
  {
    return true;
  }
  else if constexpr (kGateAvailable)
  {
    return gate_mode_read();
  }
  else
  {
    return false;
  }
}
// Active identity name for /api/status: "clu", "gate-modbus" or "gate-alarm" (the gatealarm image).  Any task.
const char *identity_name();
// GATE identity (0.3.15): true when the last register map of the ModbusServer objects could not be built (no memory;
// their requests stay unanswered until a build succeeds).  Defined only where kGateAvailable; any task (atomic).
bool gate_tcp_map_failed();
// True when start() could not create the port value queue (no memory): values of the data sources (MQTT, 1-Wire,
// Modbus) never reach the module objects this boot (fault clu.portQueueNoMemory).  Any task (atomic).
bool port_queue_no_memory();
// True when the SmartPanel thermostat page state could not be allocated (no memory; the page stays off this boot,
// fault clu.spThermNoMemory).  Defined only with the `smartpanel` feature: call under `if constexpr`.  Any task
// (atomic).
bool smartpanel_therm_no_memory();

// Module types this board offers (SMART_PANEL_FM_4 only with the SmartPanel feature): the mask the device list is
// validated with and the type list of /api/grenton/devices follows.  Any task; constant.
devices::TypeMask module_types();

// --- GATE ALARM runtime (gatealarm image, script/gate_alarm/gate_alarm_runtime.cpp, docs/gate-alarm/alarm.md 3.3,
// 3.4, 5.1, D11, D12): the grenton task owns the beWave mapper and /gate-alarm/map.json.  Defined only in the
// gatealarm image: call only under `if constexpr (kGateAlarm)`. ---

// Table kind of a forget request.
enum class GateAlarmKind : std::uint8_t
{
  Device,
  Zone,
  Scene,
};

// Answer of a GATE ALARM request.
enum class GateAlarmAnswer : std::uint8_t
{
  Ok = 0,
  NotFound,    // forget: no entry with that number
  NotMissing,  // forget: the entry is present (only missing entries are forgotten)
  NotSeen,     // confirm_hub: the MAC is not the hub now seen
  WriteFailed, // restore: the map file could not be written
  Busy,        // another request is pending or the lock wait ran out
  Timeout,     // the grenton task did not answer within cfg::kGateAlarmRequestWaitMs (it still performs it)
  Absent,      // the mapper is not running (no memory at start)
};

// Forgets the missing entry `nr` (device id, zone or scene Nr) and frees its number.  httpd task (waits).
GateAlarmAnswer gate_alarm_forget(GateAlarmKind kind, std::uint16_t nr);
// Confirms `mac` as the hub (D11).  httpd task (waits).
GateAlarmAnswer gate_alarm_confirm_hub(const char *mac);
// Checks the "gate_alarm_map" object of a backup (bewave_map load_json with the board limits) and writes its
// normalised text into `out` (`cap` bytes, at least cfg::kGateAlarmMapFileMax + 1); false when it is damaged or too
// large.  Any task (pure).
bool gate_alarm_restore_check(JsonVariantConst map, char *out, std::size_t cap, std::size_t &len);
// Has the grenton task write the checked map text of `len` bytes and reload the table from it.  httpd task (waits).
GateAlarmAnswer gate_alarm_restore_map(const char *text, std::size_t len);
// Parses the last saved map (the content of /gate-alarm/map.json) into `out`; false when none is saved yet, the
// mapper is not running or the lock wait ran out.  Any task.
bool gate_alarm_map_json(JsonDocument &out);

// Status of the GATE ALARM runtime for /api/status.
struct GateAlarmStatus
{
  bool running = false;           // the mapper exists (false: no memory at start, Satel objects read State 0)
  std::uint8_t state = 0;         // Satel State
  std::uint8_t last_error = 0;    // Satel LastError (docs/gate-alarm/alarm.md 5.3)
  bool snapshot_complete = false; // the retained snapshot ended (quiet time passed)
  bool hub_confirmed = false;     // a hub is stored and no other hub is seen
  bool map_damaged = false;       // the map file was damaged at start and renamed to /gate-alarm/map.bad
  bool map_save_failed = false;   // the last map save failed (too large or file error)
  bool jablotron_in_use = false;  // the project creates Jablotron objects (stubs)
  bool other_hub = false;         // another hub than the stored one is seen (D11)
  bool hub_seen = false;          // a system message with a MAC arrived since start
  std::uint8_t reason = 0;        // bewave_map::StateReason of State 0 (0 = none)
  std::uint32_t messages = 0;
  std::uint32_t unknown = 0;
  std::uint32_t oversize = 0;
  std::uint32_t over_capacity = 0;
  std::uint32_t unknown_values = 0; // unknown field values (once per object until a known value returns)
  std::uint32_t sent = 0;
  std::uint32_t coalesced = 0;
  std::uint32_t refused = 0;
  std::uint32_t dropped = 0;
  std::uint32_t unconfirmed = 0;
};
// Copies the status; false when the lock wait ran out (`out` unchanged).  Any task.
bool gate_alarm_status(GateAlarmStatus &out);
// JSON text of GateAlarmStatus::reason (bewave_map::state_reason_text: "mqtt_off", "no_prefix", "other_hub",
// "broker", "no_live_message"); nullptr for 0 (State 1).  Any task (pure).
const char *gate_alarm_reason_text(std::uint8_t reason);
// Copies the JSON view of the table (bewave_map::view_json) into a block of its current length + 1 (psram::allocate,
// freed with psram::release; M1: never the cfg::kGateAlarmViewMax worst case per request); `len` its length.
// nullptr when none is published yet, without memory or when the lock wait ran out.  Any task.
char *gate_alarm_view_copy(std::size_t &len);

// Operator actions of the web page (docs/grenton.md 5.4).  request() only records the action (any
// task, never waits); the grenton task performs it in its next loop and the result shows in status().
enum class Request : std::uint8_t
{
  Reload = 1, // load user.lua and om.lua again (as after an upload from OM)
  Forget = 2, // forget the project: key, OM files, Storage boxes, OM address; then reload (no scripts)
  StorageRetry = 4,     // blocked Storage saves: retry keeping the unreadable file aside (Z-874 A3-03)
  StorageOverwrite = 8, // blocked Storage saves: retry, and when that fails let the saves overwrite the file
};
// false when the grenton task is not running (nothing recorded).
bool request(Request action);

// Pauses (true) or resumes (false) the CLU emulation for the full hardware test (Z-1016): the grenton task stops
// serving Object Manager and the project within one loop pass and goes on where it stopped after the resume.  Any
// task, never waits.
void set_paused(bool paused);
// True while the grenton task stands in the pause.  Any task.
bool paused();

// Lista modułów TF-Bus (docs/grenton.md 8.3, D-22). Odczyt i zapis wolno wołać
// spoza zadania grenton: odczyt jest kopią, zapis wykonuje to zadanie.
// Largest devices.json, from the board limit (board::kLimits.devices_json_bytes, 64 KB: 48 modules with every port
// bound and 160 sensors (P-11) fit with room to spare).
constexpr std::size_t kDevicesJsonCap = board::kLimits.devices_json_bytes;

// Port bridge (docs/clu-plugins.md 4.5).
//
// Input direction  (cluplug → grenton):
//   post_port_input() – enqueue from the cluplug task; consecutive changes to the same
//                       (sn, port_index) before dequeue are merged by the caller using
//                       edge_merge (lib/plugins/plugins_model).
//   take_port_input() – dequeue from grenton task.
//
// Output direction (grenton → cluplug):
//   port_outputs_seq() – increments atomically on every DOUT value change or device
//                        list change; readable from any task.
//   copy_port_outputs() – copies the snapshot under a mutex; call from cluplug only
//                         when seq has changed.
// port_index is the number of the DIN object within its class (DIN 0-7), the number
// the Lua object was created with, not the position in the module's port list.
struct PortInputEvent
{
  std::uint32_t sn;
  std::uint8_t port_index;
  bool value;
  std::uint8_t edge_count;
};

// Enqueues a port-input event from the cluplug task; never waits.
// Returns false if the queue is full (increments the overflow counter).
bool post_port_input(const PortInputEvent &ev);

// Dequeues a port-input event; returns false if the queue is empty.
// Must be called from the grenton task.
bool take_port_input(PortInputEvent &ev);

// Value input of a numeric port from a data source (the MQTT plugin, docs/clu-plugins.md 12.4, and the
// 1-Wire plugin, 13).  `position` is the position of the port in the module's port list (devices::port_at),
// not an object number.  has_value false = the source timed out: the port shows "no data" again; Lua keeps
// the last value (a CLU module that stops reporting does not change the feature either).
// 1-Wire sensor only (ONEW_SENSOR object with SN `sn`, fed by the bus or an MQTT channel): `lost` with
// has_value false is a failed read; `has_ident` carries the identity report (vector 7, HubSerialNumber and
// SensorSerialNumber), applied before the value as the CLU does on the first response; a reading and a loss
// pass the model of the sensor's hub module, which decides the value and state records the object gets
// (value_io::apply_one_wire_report, N-3/N-4).
// `pause_report` (any value input with a source): the event only sets the "paused" flag of the port to
// `paused`; a paused port is not "no data" on the dashboard (Z-178); has_value and value are ignored.
struct PortValueEvent
{
  std::uint32_t sn;
  std::uint8_t position;
  bool has_value;
  float value;
  bool lost = false;
  bool has_ident = false;
  std::uint32_t hub_sn = 0;
  std::uint64_t sensor_sn = 0; // 48-bit sensor serial (Z-1004)
  bool pause_report = false;
  bool paused = false;
};

// Enqueues a value event from the cluio task; never waits.  Returns false when the queue is full
// (the caller keeps the value and offers it again; the newest value wins).
bool post_port_value(const PortValueEvent &ev);

// Dequeues a value event; returns false if the queue is empty.  Grenton task only.
bool take_port_value(PortValueEvent &ev);

// Current output-snapshot sequence number (std::atomic, any task).
// Incremented on every DOUT value change or device-list change.
std::uint32_t port_outputs_seq();

// Input-state sequence number (std::atomic, any task): incremented when the grenton task stores a DIN state given to
// a DIN object or a value (or its loss) a data source gave a value input in the snapshot (value[] / level[] /
// reported[] of PortKind::In / Value ports).  port_outputs_seq() does not move then, so the plugins that only bind
// ports do not rebind; the MQTT mirror copies the snapshot when either number moved.
std::uint32_t port_inputs_seq();

// Binding sequence number (std::atomic, any task, Z-771): incremented when the snapshot is rebuilt from a changed
// module list (new modules, ports or bindings), always before port_outputs_seq() moves for that rebuild.  The
// cluplug plugins check every binding again only when it moved; a DOUT value change does not move it.
std::uint32_t port_targets_seq();

// Copies the output snapshot under a mutex with timeout.
// Returns true when the snapshot is filled; false if not ready or timed out.
// Must be called from the cluplug task when seq has changed.
bool copy_port_outputs(PortOutputsSnapshot &snapshot);

// One numeric input port without data (an AnalogIN or a 1-Wire sensor no data source reported yet),
// for the dashboard.  `type` and `port` point to literals of the module catalogue.
struct ValuePortIssue
{
  std::uint32_t sn = 0;
  const char *type = "";
  const char *port = "";
};

// Copies at most `cap` ports without data into `out` (`count`) and counts all of them (`total`),
// under the port-outputs mutex with the module's lock wait.  Any task (httpd for /api/status).
// false = no snapshot yet or the lock wait ran out.
bool copy_value_port_issues(ValuePortIssue *out, std::size_t cap, std::size_t &count, std::size_t &total);

// Result of copy_module_readings().
enum class ReadingsCopy : std::uint8_t
{
  Ok = 0,      // `out` holds module `index`
  End,         // `index` is past the last module of the snapshot
  Unavailable, // no port snapshot yet, or the lock wait ran out
};

// Copies the current value of every port of module `index` of the port-outputs snapshot (devices::module_readings,
// the supply ports with the fixed module voltage, A-4) into `out`, under the port-outputs mutex with the module's lock
// wait; the lock is held for this one module only.  Any task (httpd for GET /api/grenton/ports).
ReadingsCopy copy_module_readings(std::uint8_t index, devices::ModuleReadings &out);

// Copies the last finished window of the loop diagnostics (Z-104: passes, chosen sleep and the input that decided
// it, early wakes, microseconds per step) into `out`, under the status mutex.  Any task.  false = no window yet or
// the lock wait ran out (`out` unchanged).
bool copy_loop_report(task_loop::LoopReport &out);

// State of the project engine for the dashboard (/api/status grenton.script, /health/ready), filled by the Lua engine:
// loaded, emergency, ready, load_error and the object counts.
struct ScriptReport
{
  // The engine of the image: "lua" (the key stays for the API, G6).
  const char *engine = "lua";
  bool loaded = false;    // the project (or the CLU emergency state) runs
  bool emergency = false; // the CLU emergency state after a failed start
  bool ready = false;     // OnInit ran: req: frames are answered (F-43)
  // none, no_files, read_error, load_error, gate_modbus_float, no_interpreter, emergency_failed.
  const char *load_error = "none";
  std::uint16_t objects = 0, objects_max = 0; // declared objects and the board's object slots
};
// Copy of the report (the empty report before the first publish); any task, under the module's lock (a lock wait that
// runs out gives the last copy the caller passed in unchanged and false).
bool copy_script_report(ScriptReport &out);

// Copies the Polish reason why devices.json was not used (empty when it was loaded or absent) into `dst` of `cap`
// bytes, under the status mutex.  Any task.  false = the lock wait ran out (`dst` is then empty).
bool copy_devices_file_reason(char *dst, std::size_t cap);

// Tree names of the module elements (docs/grenton.md F-45): (module SN, Lua class 3 DIN / 4 DOUT,
// number within the class) -> name of the OM project tree ("x100000003_DIN_01").  Rebuilt by the
// grenton task after every script load; empty while no scripts are loaded.
using ElementName = tree_names::Named;

// Result of find_element_name().
enum class NameLookup : std::uint8_t
{
  Found = 0, // the name is in `out`
  Missing,   // the element has no tree name (or no scripts are loaded)
  Busy,      // the lock wait ran out, or the grenton task has not started yet
};

// Copies the tree name of element (sn, Lua class, number within the class) into `out` (`cap` bytes, cut and
// NUL-terminated), waiting at most `wait_ms` for the lock.  Any task (the httpd task adds the names to the module list
// one port at a time, Z-743, instead of copying the whole table).
NameLookup find_element_name(std::uint32_t sn, std::uint8_t class_id, std::uint8_t number, char *out, std::size_t cap,
                             std::uint32_t wait_ms);

// Counters of the last rebuild (std::atomic, any task): named elements and names lost (malformed
// `NAME_IO` line, a symbol named twice differently, full table).
void element_names_stats(std::uint16_t &named, std::uint16_t &issues);

enum class DevicesStatus : std::uint8_t
{
  Ok = 0,
  Invalid,
  Storage,
  Absent,
  Busy,
};

struct DevicesReply
{
  DevicesStatus status = DevicesStatus::Absent;
  char message[80] = {};
  char field[64] = {};
};

// Result of reading a part of the published device list.
enum class DevicesRead : std::uint8_t
{
  Ok = 0,  // the part is in `out` (null for a member the list does not have)
  End,     // devices_module(): no module of that index
  Busy,    // no list published yet, or the lock wait ran out
  Invalid, // the published text is not a JSON object with a "modules" array
};

// Parses root member `key` of the published devices.json into `out` (a copy: `out` holds the value), under the
// status mutex for the time of the parse; `generation` gets the publish count of the list read, so a reader taking
// the list in parts sees when it was replaced in between.  httpd task (GET /api/grenton/devices, Z-743: the list is
// sent a part at a time instead of being copied whole).
DevicesRead devices_value(const char *key, JsonDocument &out, std::uint32_t &generation);
// Parses module `index` of the "modules" array of the published devices.json into `out`, the same way.
DevicesRead devices_module(std::size_t index, JsonDocument &out, std::uint32_t &generation);

enum class DevicesQueue : std::uint8_t
{
  Queued = 0,
  Busy,
  Absent,
};

// Hands a client write to the grenton task (Z-772): `doc` (not null, allocated with new) is the body parsed through
// devices::put_filter().  On Queued the grenton task owns `doc` and deletes it, and `id` gets the request number;
// on Busy or Absent the caller keeps it.
DevicesQueue queue_devices_doc(JsonDocument *doc, std::uint32_t &id);
// true = zlecenie `id` skończone i `out` jest wypełnione.
bool devices_result(std::uint32_t id, DevicesReply &out);

// --- 1-Wire automatic binding (A-131, op. 2026-12-02; docs/clu-plugins.md 12.1) ---

// Thermometers a finished scan pass found that no module names (the ROM codes, 8 bytes each, at most
// cfg::kOneWireBindMax); the grenton task binds each to a hub module with room (devices::auto_bind_sensor).
struct OneWireBindRequest
{
  std::uint8_t count = 0;
  std::uint8_t roms[cfg::kOneWireBindMax][8] = {};
};

// Hands a request to the grenton task; false when the previous one was not taken yet, the lock is busy or the
// request store is missing (the plugin posts again after its next pass).  cluio task, never waits.
bool post_onewire_bind(const OneWireBindRequest &request);

// A thermometer bound in openClu (ONE_WIRE entry, source "onewire/<rom>") whose SN has no ONEW_SENSOR object in the
// loaded project: Object Manager needs a discovery.
struct OneWireNewSensor
{
  char rom[17] = {};
  std::uint32_t hub_sn = 0;
};

// A thermometer of the last request that was not bound, and why.
struct OneWireUnbound
{
  char rom[17] = {};
  devices::AutoBind reason = devices::AutoBind::NoHub;
};

// The view of /api/status "onewire": the new sensors (first cfg::kOneWireBindMax of `new_total`) and the
// thermometers of the last request left unbound.
struct OneWireBindView
{
  std::uint16_t new_total = 0;
  std::uint8_t new_count = 0;
  OneWireNewSensor news[cfg::kOneWireBindMax] = {};
  std::uint8_t unbound_count = 0;
  OneWireUnbound unbound[cfg::kOneWireBindMax] = {};
  // Hub modules the automatic binding created (op. 2026-12-02) that still carry a new sensor: discovery needed.
  std::uint8_t hub_count = 0;
  std::uint32_t new_hubs[cfg::kOneWireNewHubsMax] = {};
};

// Copies the view; false (with `out` empty) without a view or on a lock timeout.  Any task; `out` is about 1 KB:
// keep it off the stack.
bool copy_onewire_bind(OneWireBindView &out);

// Per-object state of the running script (feature cells, event lists, object tables) for /api/memory: all bytes
// at the last memory publish and the bytes that fell back to internal RAM (0 when PSRAM took every block).
struct ObjectMemory
{
  std::uint32_t bytes = 0;
  std::uint32_t internal_bytes = 0;
};
// Copy of the counters (std::atomic, any task).  Defined by the Lua engine (src/grenton/script/): call only under
// `if constexpr (board::kFeatures.lua)`.
ObjectMemory object_memory();

// Runtime Lua errors of the running project for /api/status (Z-880): event handlers and resumed coroutines that
// ended with a Lua error since the project start (not req:, the main.lua end, load errors or slice timeouts: they
// have their own fields), and the last one with the object's Lua symbol, its Lua text and when it was taken
// (millis()).  Kept outside Snapshot so the snapshot copies on task stacks do not grow by the text.
struct LuaErrorReport
{
  std::uint32_t count = 0;
  std::uint32_t last_ms = 0;
  char object[24] = {};
  char text[160] = {}; // runtime::kLuaErrorTextCap
};
// Copies the report under status_mu (the grenton task writes it under the same lock); false when the lock wait ran
// out.  Any task.  Defined by the Lua engine (src/grenton/script/): call only under `if constexpr
// (board::kFeatures.lua)`.
bool copy_lua_errors(LuaErrorReport &out);

// The SmartPanel snapshot and input API of the ui is in grenton/smartpanel/smartpanel_api.h.

} // namespace grenton
