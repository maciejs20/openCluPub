#pragma once

// Input structures of the fault evaluation (fault_eval.h) for the areas evaluated in stage O2 (operator 2026-11-25):
// plain values copied by the firmware readers (src/diag/fault_read_*.cpp) from the public getters of the owning
// modules, and the per-instance name list. Pure data: any task; the reader owns one copy per pass.

#include <cstddef>
#include <cstdint>

#include "task_loop.h"

namespace faults
{

// Bytes of a source text (23 characters + terminator); longer sources are cut.
constexpr std::size_t kSourceBytes = 24;
// Most names of one input list (tasks, modules, services); further names are only counted (`extra`).
constexpr uint8_t kMaxNames = 8;

// A short list of static names (task, module or service names): the source texts of a per-instance code.
struct Names
{
  const char *name[kMaxNames] = {};
  uint8_t count = 0;
  uint16_t extra = 0; // names a full list could not take (the rest count of their code)

  // Appends `n` (a text that lives until evaluate() returns) while there is room; a full list, or a nullptr (a text
  // the TextPool could not copy), counts it in `extra`.
  void add(const char *n);
};

// Most copied source texts of one pass (per-instance names of the plugin areas: file, expander, bus, channel ids,
// GPIO and binding texts); further copies give nullptr and their instance is only counted.
constexpr uint8_t kPoolTexts = 48;

// Copies of per-instance source texts of one pass, held by the firmware reader next to the inputs (allocated once
// with them), so the Names pointers stay valid until evaluate() returns. Reset at the start of every pass.
struct TextPool
{
  char text[kPoolTexts][kSourceBytes] = {};
  uint8_t used = 0;

  // Copies `s` (cut to kSourceBytes - 1 bytes, never inside a UTF-8 character) and returns the copy; nullptr when
  // the pool is full.
  const char *copy(const char *s);
  // Formats like snprintf into a copy (cut like copy()); nullptr when the pool is full.
  [[gnu::format(printf, 2, 3)]] const char *format(const char *fmt, ...);
};

// Emergency cause of the CLU emulation (grenton::EmergencyCause).
enum class CluEmergency : uint8_t
{
  None,
  LoadError, // the project scripts did not load: the CLU emergency script runs
  GateFloat, // a GATE Modbus object with float 16/48 bits (gate area, gate.floatEmergency)
  ReadError, // stored project files could not be read (Z-881)
};

// CLU emulation (area clu): the held Grenton snapshot, the project engine report and the module flags. The defaults
// describe a healthy running module, so a reader only fills what it reads. Counters are reduced to "since start
// above zero" (the explanation on the page reads the numbers from /api/status).
struct CluInputs
{
  bool present = false; // `clu` feature
  grenton::task_loop::ReadyIssue issue = grenton::task_loop::ReadyIssue::None; // the /health/ready issue
  bool factory = true;                // factory constants present
  bool emergency_read_error = false;  // health input: Emergency with unreadable project files
  bool lua = false;                   // Lua engine (`lua` feature)
  bool static_engine = false;         // static project engine (LITE)
  bool smartpanel = false;            // `smartpanel` feature
  bool gate_identity = false;         // GATE MODBUS or GATE ALARM identity: no module list by design
  // Setup.
  bool running = true;  // the task published a status
  bool workspace = true;
  bool enabled = true;  // Secret Key valid
  bool key_derived = false;
  bool project_key_set = true;
  bool key_store_failed = false;
  bool devices = true;
  // Module list (MD-1).
  bool devices_file_rejected = false;
  bool devices_file_read_error = false;
  bool sensors_dropped = false;
  bool bindings_dropped = false;
  bool outputs_refresh_skipped = false;
  bool object_alloc_failed = false;
  const char *overflow_name = nullptr; // first object refused by the board's object slots, nullptr when none
  // Listening.
  bool udp = true;
  bool tftp_listen = true;
  bool tcp_listen = true;
  bool shell_listen = true; // port 24 listener open
  bool shell_client = false;
  // Project state.
  bool lua_loaded = true;
  CluEmergency emergency = CluEmergency::None;
  uint16_t lua_stubs = 0;
  uint16_t lua_missing_modules = 0;
  bool lite_load_failed = false; // static engine: load_error not "none"
  bool lite_lines_skipped = false;
  bool lite_text_cut = false;
  bool lite_action_errors = false;
  // Run time (counters since start above zero, or state flags).
  bool events_dropped = false;
  bool event_loop = false;
  bool event_no_memory = false;
  bool script_timeout = false;
  bool lua_host_error = false;
  bool lua_error = false;
  bool lua_no_memory = false;
  bool lua_no_psram = false;
  bool tree_names = false;
  bool telnet_dropped = false;
  bool file_no_memory = false;
  bool frame_no_memory = false;
  bool call_rejected = false; // the last req: was refused (lua_req not empty)
  bool pool_full = false;
  bool freedraw_overflow = false;
  bool client_report_dropped = false;
  bool therm_no_scheduler = false;
  bool storage_load_failed = false;
  bool storage_save_failed = false;
  bool object_settings_failed = false;
  bool frames_rejected = false; // not opened or rejected
  bool replies_lost = false;
  // SmartPanel emulation.
  bool sp_touch_lost = false;
  bool sp_key_no_script = false;
  bool sp_key_errors = false;
  bool sp_remote_failed = false;
  bool sp_therm_ids_refused = false;
  bool sp_therm_queue_full = false;
  bool sp_therm_no_memory = false;
  // Ports, frames, address.
  bool value_ports_no_data = false;
  bool remote_too_long = false;
  bool tcp_dropped = false;
  bool udp_send_failed = false;
  bool ip_mismatch = false;
  uint8_t om_ip_result = 0xFF;    // grenton_ip::OmIpResult, 0xFF = no req_set_clu_ip yet
  uint8_t ip_mismatch_reason = 0; // grenton_ip::IpMismatch
  bool port_input_overflow = false;
  bool port_updates_lost = false;
  bool port_queue_no_memory = false;
};

// Area plugin: plugin host, ESP32 channels, files, board functions, bindings, sampler, pins, expanders, D9 flags.
// The defaults describe healthy plugins.
struct PluginAreaInputs
{
  bool esp32_config_failed = false;   // /plugins/esp32.json rejected (config_state_failed)
  Names files_rejected;               // other plugin files not used (file ids)
  bool board_defaults = false;        // board function file rejected: defaults run
  uint16_t channels_unavailable = 0;  // configured channels whose pin a board function takes
  bool adc_value = false;             // `adc_value` feature (analog value channels)
  uint16_t adc_errors = 0;            // voltage channels without a calibrated reading
  Names binding_invalid;              // "<sn>:<port>" of the binding issues other than a range mismatch
  Names range_mismatch;               // "<sn>:<port>" of the analog range mismatches
  uint32_t sampler_missed = 0;        // pin sample gaps above the tolerance since start
  Names pin_conflict;                 // "GPIO<n>" claimed by two plugins
  bool expanders = false;             // `i2c_expander` feature
  bool expander_no_memory = false;
  Names expander_no_ack;              // expander ids
  Names expander_off;                 // expander ids in pin_conflict, addr_conflict or off
  Names i2c_failed;                   // own I2C bus ids that did not start
  bool esp32_no_memory = false;       // the ESP32 plugin state or its outputs snapshot got no memory (D9)
  Names config_copy_no_memory;        // "board", "esp32", "modbus": saved configuration copy without memory (D9)
  Names task_failed;                  // "cluplug", "cluio": plugin task not created (D9)
};

// Area mqtt (`mqtt` feature): the plugin status (plugins::mqtt_status()).
struct MqttInputs
{
  bool present = false;
  bool enabled = false;          // switched on in the settings
  bool settings_valid = true;
  bool connected = true;
  bool flapping = false;
  bool mirror_no_memory = false;
  bool tls_insecure = false;
  bool channels_config_failed = false; // /plugins/mqtt.json rejected
  uint16_t no_data = 0;
  Names field_missing;           // channel names (or ids) whose last message lacks the JSON field
  bool decode_errors_recent = false;
  bool publish_failed_recent = false;
  uint32_t events_dropped = 0;
  uint16_t binding_issues = 0;
  bool no_memory = false;        // the plugin's working state got no memory: MQTT off (D9)
};

// Area onewire (`onewire` feature): the plugin and thermometer correction status.
struct OnewireInputs
{
  bool present = false;
  bool enabled = false;          // a bus is on in the configuration in effect
  bool config_failed = false;    // /plugins/onewire.json rejected
  Names bus_dead;                // enabled bus ids whose state is not ok
  Names sensor_lost;             // ROMs of lost bound bus sensors, "mqtt" topics of lost MQTT sensors, bus ids of
                                 // buses with lost unbound thermometers
  bool cal_failed = false;       // correction on, not pending, and not applied as saved
  Names crc_errors;              // bus ids with CRC errors since start
  Names too_many;                // bus ids whose last scan found too many devices
  Names duplicate_rom;           // bus ids with ROMs another bus reads
  uint16_t binding_issues = 0;
  bool no_memory = false;        // the plugin's working state got no memory: 1-Wire off (D9)
};

// Rise of a counter seen by successive reads (rose_within()); one per watched counter, owned by the reader.
struct CounterRise
{
  bool seen = false;    // a value was read before
  uint32_t last = 0;    // the last value read
  bool rose = false;    // the counter rose once
  uint32_t rose_ms = 0; // when it last rose
};

// Most RS485 buses of the evaluator inputs (board_model::kMaxRs485Buses is 2; the reader checks the relation).
constexpr uint8_t kMaxRs485 = 4;

// One RS485 bus (plugins::rs485_view()).
struct Rs485Bus
{
  const char *id = "";          // bus id (lives until evaluate() returns)
  bool dead = false;            // state driver_error or pin_conflict
  bool slave_map_failed = false;
  bool no_reply = false;        // its timeouts rose within cfg::kRs485NoReplyWindowMs (rose_within())
  bool error = false;           // a transmission error happened since start
  uint32_t error_age_s = 0;     // seconds since the last error (valid with `error`)
};

// Area rs485 (`rs485` and `modbus` features: the transport).
struct Rs485Inputs
{
  bool present = false;
  uint32_t recent_s = 600;      // cfg::kRs485RecentS
  Rs485Bus bus[kMaxRs485] = {};
  uint8_t count = 0;
};

// Area modbus (`modbus` feature): the channel status (plugins::modbus_status()).
struct ModbusInputs
{
  bool present = false;
  bool config_failed = false;   // /plugins/modbus.json rejected
  bool no_memory = false;
  uint16_t no_data = 0;
  uint16_t failing = 0;
  uint16_t binding_issues = 0;
};

// Inputs of the plugin areas. The first fields are the /health/ready inputs of 1.21.0 (unchanged); a code is active
// when its health input or its area input holds.
struct PluginInputs
{
  bool present = false; // CLU emulation (plugin host) in this image
  bool degraded = false;
  bool not_started = false;
  bool mqtt_present = false;
  bool mqtt_err = false;
  bool mqtt_settings_invalid = false;
  bool onewire_present = false;
  bool onewire_err = false;
  bool rs485_ok = true;
  PluginAreaInputs plugin;
  MqttInputs mqtt;
  OnewireInputs onewire;
  Rs485Inputs rs485;
  ModbusInputs modbus;
};

// Reason of the Satel State 0 of the GATE ALARM runtime (bewave_map::StateReason, mapped by the reader).
enum class GateAlarmReason : uint8_t
{
  None,
  MqttOff,
  NoPrefix,
  Broker,
  NoLiveMessage,
  OtherHub,
};

// Area gate: the GATE MODBUS identity (RS485 bus, ModbusServer map, float emergency) and the GATE ALARM runtime
// (grenton::gate_alarm_status(), the gatealarm image). The defaults describe a healthy gate.
struct GateInputs
{
  bool present = false;           // CLU emulation in this image
  bool modbus_identity = false;   // the identity is gate-modbus
  bool rs485 = false;             // `rs485` feature (the GATE bus rs485-1 can exist)
  bool bus_present = true;        // bus rs485-1 is configured
  bool bus_dead = false;          // its state is driver_error or pin_conflict
  bool tcp_map_failed = false;    // the ModbusServer register map got no memory
  bool float_emergency = false;   // project loaded, emergency cause gate_modbus_float
  const char *float_object = "";  // the Lua name of that object (lives until evaluate() returns)
  bool alarm = false;             // `gate_alarm` feature
  bool alarm_running = true;      // the mapper exists (false also while no status was read yet)
  uint8_t alarm_state = 1;        // Satel State
  GateAlarmReason reason = GateAlarmReason::None;
  bool map_damaged = false;
  bool map_save_failed = false;
  uint32_t unknown_values = 0;    // counters since start
  uint32_t refused = 0;
  uint32_t dropped = 0;
  uint32_t unconfirmed = 0;
  uint32_t oversize = 0;
  uint32_t over_capacity = 0;
  bool jablotron = false;         // the project creates Jablotron objects (stubs)
};

// True while counter `value` rose within `window_ms` before `now_ms` (`r` keeps the previous read; the first read
// never counts as a rise). Replaces the page's comparison of two status polls.
bool rose_within(CounterRise &r, uint32_t value, uint32_t now_ms, uint32_t window_ms);

} // namespace faults
