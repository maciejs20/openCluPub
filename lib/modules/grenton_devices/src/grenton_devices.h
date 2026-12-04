#pragma once

// Module list for openClu (docs/grenton.md 8.2-8.3). Pure logic: validation and JSON
// for `/grenton/devices.json`. File I/O, HTTP and config.txt are handled by the
// `grenton` task.
//
// May be called from any thread; a List or an Outputs is used by one thread at a time (the owner copies it for
// others with copy_list / copy_outputs).  Memory on demand (operator decision 2026-10-13): a list holds an array of
// modules grown in steps as modules are added, and every module its port rows sized by the port count of its type
// (one row for a 1-Wire sensor), all through the allocator hook (set_allocator; PSRAM on openClu).  Limits like
// the CLU (P-11): 48 TF-Bus modules (OM maxTfBusModules, F-02) and 160 1-Wire sensors (OWR_MODULES_COUNT, F-91).
//
// The catalogue (docs/grenton.md 8.4): IO_MODULE_DIN_8, SMART_PANEL_FM_4, ANALOG_DIN,
// DIGITAL_INPUT_MINI_FM and the 1-Wire sensor ONE_WIRE.  A 1-Wire sensor is not a TF-Bus module:
// it hangs on a hub module (field `hub`, DIGITAL_INPUT_MINI_FM or ANALOG_DIN, at most
// kMaxSensorsPerHub per hub) and appears in config.txt after the TF-Bus lines as `<SN>:ff:28:03`.
// Numeric ports (PortKind::Value / ValueOut) carry a value channel: kind, unit and range
// (value_info), and a "no data" state until a data source reports (value_port_issues).
// Default SN follows `moduleSerial` in tools/grenton-sim/lib/device.js: slot
// counted from 1. An empty target string means default assignment.

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

#include "board_types.h"

namespace grenton::devices
{

constexpr uint16_t kSchemaVersion = 1;
// TF-Bus modules of one controller (OM maxTfBusModules, F-02) and 1-Wire sensors (OWR_MODULES_COUNT, F-91).
constexpr size_t kMaxBusModules = 48;
constexpr size_t kMaxSensors = 160;
// Entries of a list: both kinds together (fits the uint8_t indexes of the list).
constexpr size_t kMaxModules = kMaxBusModules + kMaxSensors;
static_assert(kMaxModules <= 255, "list indexes are uint8_t");
constexpr size_t kMaxPortsPerModule = 17;
constexpr size_t kTypeMax = 24;
constexpr size_t kNameMax = 32;
static_assert(kNameMax == board_model::kFixedNameMax, "a board module name fits the module name (Z-936)");
// target: "<plugin>/<channel>", 16+1+16 = 33 characters (docs/clu-plugins.md 4.4)
constexpr size_t kTargetMax = 33;
constexpr uint32_t kSnMax = 0x7fffffffu;

// Default CLU serial number when the settings give none: the last four MAC bytes big-endian, masked to a positive
// 31-bit number (kSnMax) and 0 replaced by 1.  Used by the grenton task and by GET /api/config; pure, any thread.
constexpr uint32_t sn_from_mac(const uint8_t mac[6])
{
  const uint32_t sn = ((static_cast<uint32_t>(mac[2]) << 24) | (static_cast<uint32_t>(mac[3]) << 16) |
                       (static_cast<uint32_t>(mac[4]) << 8) | mac[5]) &
                      kSnMax;
  return sn == 0 ? 1u : sn;
}
// 1-Wire sensors carry the low 32 bits of the ROM serial (TFBus_2_0_HandleOneWireDiscovery,
// dump 0xb98a8-0xb98be); the production project has b2317c2a (2989587498), above kSnMax.
constexpr uint32_t kSnMaxOneWire = 0xffffffffu;
// Sensors on one hub module: the CLU holds up to 160 sensors in all (OWR_MODULES_COUNT,
// one_wire_max_elements dump 0xc3214) and has no per-hub limit; 25 per hub is the operator's
// limit (A-30: 20 from plan step 4.2, 2026-10-12; 25 since op. 2026-12-02), checked against that table.
constexpr size_t kMaxSensorsPerHub = 25;

// Limits of the board the list runs on, each at most the CLU bound above (the parser keeps the CLU bounds).  A
// board may have smaller numbers; at a limit the list is refused as the CLU refuses a list past its own.
struct Limits
{
  uint8_t bus_modules = kMaxBusModules;
  uint8_t sensors = kMaxSensors;
  uint8_t sensors_per_hub = kMaxSensorsPerHub;
};

// Sets the board limits (each clamped to its CLU bound).  Called once at start, before any task validates a list;
// afterwards read-only, so every task may read them.
void set_limits(const Limits &limits);
// The board limits in force (the CLU bounds until set_limits()).
const Limits &limits();

// The fixed module set rules (check_module_set, build_module_set, check_sensors_kept, below) reached through
// function pointers, so an image whose board has no set does not link them (Z-802, G5: the library never sees the
// board).  A null hook gives what its rule gives for an empty set: check and sensors_kept accept, build is not used
// (the list stays as read).
struct ModuleSetHooks;

// Sets the module set of the board (board_model::ModuleSet of the board spec; count 0 = the list is configured on
// the web page) and the hooks of its rules (kFixedSetHooks with a set, none without).  Called once at start like
// set_limits(); afterwards read-only.  The set and the hooks table must outlive the program (the board spec tables,
// kFixedSetHooks); only a pointer to the hooks is kept.
void set_module_set(const board_model::ModuleSet &set, const ModuleSetHooks &hooks);
void set_module_set(const board_model::ModuleSet &set);
// The module set in force (none until set_module_set()).
const board_model::ModuleSet &module_set();

enum class PortKind : uint8_t
{
  In = 0,
  Out,
  Value,    // numeric value read by Lua (analog input, temperature, supply voltage)
  ValueOut, // numeric value set by Lua (analog output)
};

// What a numeric port measures or drives (the binding target type of its value channel).
enum class ValueKind : uint8_t
{
  None = 0,    // not a numeric port
  Voltage,     // supply voltage of the module, reported as a constant reading (no binding)
  AnalogIn,    // AnalogIN 0-10 V
  AnalogOut,   // AnalogOUT 0-10 V
  Temperature, // ONEW_SENSOR, degrees Celsius
  Light,       // illuminance in % (PANELSENSLIGHT of SMART_PANEL_FM_4)
};

enum class Error : uint8_t
{
  None = 0,
  Schema,
  TooMany,
  TypeUnknown,
  TypeMismatch,
  FieldMissing,
  SnInvalid,
  SnDuplicate,
  SnIsPanel,
  NameInvalid,
  PortUnknown,
  TargetInvalid,
  NoMemory,
  RevMismatch,        // stale rev in a PUT (the module list changed since the last GET)
  SmartPanelDuplicate,  // at most one SMART_PANEL_FM_4 per controller (operator decision 2026-10-11)
  HubMissing,           // 1-Wire sensor without `hub`
  HubInvalid,           // `hub` names no hub module of the list
  HubFull,              // more than kMaxSensorsPerHub sensors on one hub
  HubNotAllowed,        // `hub` on a module that is not a 1-Wire sensor
  TypeChanged,          // a write changes the type of a module already on the list (operator 2026-10-13: never;
                        // remove the module and add a new one)
  ModuleTypeNotOnBoard, // a catalogue type the board does not offer (SMART_PANEL_FM_4 without the SmartPanel feature)
  TooManyModules,       // more TF-Bus modules than the board limit (Limits::bus_modules, below the CLU bound)
  FixedModules,         // the TF-Bus modules differ from the fixed module set of the board (added, removed, other
                        // type or SN; with a locked set also another name)
  FixedBinding,         // a port binding of a locked module set, or a locked binding (FixedBinding::locked), differs
                        // from the board table
  FixedSensor,          // a write of a locked module set removes a 1-Wire sensor or moves it to another hub or source
  SensorPresent,        // a write removes a 1-Wire bus thermometer that answers now (op. 2026-12-02, A-131)
};

// Module types a board offers: bit i = catalogue type at index i (type_at).  Board-dependent behaviour enters the
// library only as this parameter; the firmware builds it from the board features (type_mask).
using TypeMask = uint32_t;
constexpr TypeMask kAllTypes = 0xffffffffu;

// One port of a module type: its id in the port list and its direction.
struct PortView
{
  const char *id = nullptr;
  PortKind kind = PortKind::In;
};

// Value channel of a numeric port: what it carries, its unit and the range of the CLU feature.
struct ValueInfo
{
  ValueKind kind = ValueKind::None;
  const char *unit = "";
  double min = 0;
  double max = 0;
};

// Read-only view of one catalogue type: identity sent on TF-Bus and the number of ports.
struct TypeView
{
  const char *name = nullptr;
  uint8_t hw_type = 0;
  uint8_t hw_ver = 0;
  uint8_t fw_type = 0;
  uint16_t fw_api_ver = 0;
  const char *fw_ver = nullptr;
  uint8_t port_count = 0;
  bool one_wire = false; // a 1-Wire sensor (needs `hub`, own config.txt line, not in CONFIG.JSON)
  bool hub = false;      // may carry 1-Wire sensors
};

// Identity of a TF-Bus line. `fw_ver` points to a literal of the type catalogue.
struct BusModule
{
  uint32_t sn = 0;
  uint8_t hw_type = 0;
  uint8_t hw_ver = 0;
  uint8_t fw_type = 0;
  uint16_t fw_api_ver = 0;
  const char *fw_ver = nullptr;
  bool one_wire = false; // 1-Wire line `<SN>:ff:28:03` (no bit-7 masking), left out of the JSON files
  bool no_supply = false; // diagnostic voltage 0.0 V (SMART_PANEL_FM_4 measures no supply, P-3)
};

// Allocator hook of the lists (malloc / free by default; PSRAM on openClu).
using AllocFn = void *(*)(size_t bytes);
using FreeFn = void (*)(void *ptr);
// Installs the allocator of every later list and output allocation; nullptr restores malloc / free.  Call before
// the first list exists.
void set_allocator(AllocFn alloc, FreeFn release);

// One port target: "<plugin>/<channel>", empty = default assignment.
using Target = char[kTargetMax + 1];

// One module of a list.  `target` has `port_count` rows (index = position in the type's port list), owned by the
// list that holds the module.
struct Module
{
  char type[kTypeMax + 1] = {};
  uint32_t sn = 0;
  // 1-Wire sensor: SN of its hub module; 0 for every other type.
  uint32_t hub = 0;
  char name[kNameMax + 1] = {};
  uint8_t port_count = 0;
  Target *target = nullptr;
};

// Module list: `count` modules in an array of `cap` grown on demand.  Not copyable (copy_list); movable.
struct List
{
  Module *modules = nullptr;
  uint8_t count = 0;
  uint8_t cap = 0;
  uint32_t rev = 0; // write counter: grows with every client apply_json; gives 409 on a stale write

  List() = default;
  ~List();
  List(const List &) = delete;
  List &operator=(const List &) = delete;
  List(List &&other) noexcept;
  List &operator=(List &&other) noexcept;
};

// Counts the TF-Bus modules (`bus`) and the 1-Wire sensors (`sensors`) of `list`; a module of an unknown type
// counts as a TF-Bus module.
void count_kinds(const List &list, size_t &bus, size_t &sensors);
// Removes every module of `list` and frees its memory; `rev` stays.
void clear_list(List &list);
// Makes `dst` a deep copy of `src` (modules, targets, rev).  false without memory: `dst` is then empty.
bool copy_list(const List &src, List &dst);
// Removes the last module of `list` and frees its targets (an append rolled back); nothing on an empty list.
void remove_last_module(List &list);
// Appends a module of `type_name` (empty name and targets, SN 0) and returns it; nullptr for an unknown type, a
// full list (kMaxModules) or no memory.
Module *append_module(List &list, const char *type_name);

// What the grenton task does with the module list under openClu's identity (operator M-A 2026-10-14): the CLU
// identity reads devices.json at start (a default IO_MODULE_DIN_8 when it is missing or invalid) and saves changes
// from the web page; the GATE identity keeps the file dormant – not read, not written, the list empty.
struct ListPolicy
{
  bool load_file = true;      // read devices.json at start
  bool default_module = true; // one IO_MODULE_DIN_8 when the file is missing or invalid
  bool accept_put = true;     // apply and save a list from the web page
};
// Policy of the CLU identity (`gate` false) or the GATE identity.
ListPolicy list_policy(bool gate);

struct ValidationResult
{
  Error error = Error::None;
  char field[64] = {};
  // ModuleTypeNotOnBoard: the refused type; SnInvalid: the type whose SN range was broken; SensorPresent: the ROM
  // text of the answering thermometer (all for describe_error); empty otherwise.
  char type[kTypeMax + 1] = {};
  bool ok() const
  {
    return error == Error::None;
  }
};

// Per-port state published to the cluplug task: for each module of the list, the target string of
// every port and the Lua value of every output port.
//   value[p] is indexed by the position p in the type's port list (port_at), not by the
//   number of the DOUT object within its class (see port_of_object).
//   Values are only meaningful for PortKind::Out ports; every other port keeps 0.

// One module of the output state.  Every per-port array has `port_count` entries (index = position in the type's
// port list) in one block owned by the Outputs that holds the module (`level` is its start).
struct OutputModule
{
  uint32_t sn = 0;
  // Mirrors Module::hub: SN of the hub of a 1-Wire sensor (HubSerialNumber of the 1-Wire plugin); else 0.
  uint32_t hub = 0;
  char type[kTypeMax + 1] = {};
  uint8_t port_count = 0;
  // PortKind::ValueOut ports: the value Lua set (volts for AnalogOUT; 0 = the CLU start value).  PortKind::Value
  // ports with a source: the last value a data source gave (set_value_level, valid while `reported`).
  double *level = nullptr;
  // PortKind::Out ports: the value Lua set.  PortKind::In ports: the last state given to the DIN object
  // (set_din_value; 0 again after a list change, like every input).
  int32_t *value = nullptr;
  // Mirrors Module::target: the channel this port drives.
  Target *target = nullptr;
  // PortKind::Value ports with a binding source: true once a data source (the MQTT plugin) reported a
  // value since the list was built; false again when the source timed out (set_value_reported).
  bool *reported = nullptr;
  // PortKind::Value ports whose data source is paused by the operator (an MQTT input channel, Z-178): a
  // paused port is neither reported nor "no data" (set_value_paused); false again with a new list.
  bool *paused = nullptr;
  // DIN ports: the Inertion byte the CLU sent last ((uint8)(Inertion / 10)) and a counter of the sends (1-255,
  // 0 = none since the last Lua load), so the ESP32 plugin applies every send, also an equal byte
  // (set_din_inertia, clear_din_inertia).  Kept over a list change like the output values.
  uint8_t *inertia = nullptr;
  uint8_t *inertia_seq = nullptr;
};

// Output state of the list: `count` modules in an array of `cap`.  Not copyable (copy_outputs); movable.
struct Outputs
{
  OutputModule *modules = nullptr;
  uint8_t count = 0;
  uint8_t cap = 0;

  Outputs() = default;
  ~Outputs();
  Outputs(const Outputs &) = delete;
  Outputs &operator=(const Outputs &) = delete;
  Outputs(Outputs &&other) noexcept;
  Outputs &operator=(Outputs &&other) noexcept;
};

// Makes `dst` a copy of `src`, reusing the blocks of `dst` whose port count matches (no allocation when the list
// did not change since the last copy).  false without memory: `dst` is then empty.
bool copy_outputs(const Outputs &src, Outputs &dst);
// Removes every module of `outputs` and frees its memory.
void clear_outputs(Outputs &outputs);

// Rebuilds `outputs` from `list` after the module list changed.  Serial numbers, types and targets come from the
// list.  The value of an output is kept when `outputs` already had a module with the same SN and an output with the
// same number within the DOUT class (also an AnalogOUT level and a DIN Inertion byte; the match goes
// through object_of_port / port_of_object, so it survives a changed module order or type).  Any other port (new
// module, new output, input, value input or voltage port) gets the safe value 0.  Returns false, with `outputs`
// untouched, without memory for the new state.
bool refresh_outputs(const List &list, Outputs &outputs);

// Stores the value `volts` of AnalogOUT `number` of module `sn` in `outputs` (the value channel of
// the port).  false = no such module or no such AnalogOUT port; `outputs` is untouched.
bool set_output_level(Outputs &outputs, uint32_t sn, uint8_t number, double volts);

// Stores the state `on` of DIN `din_number` of module `sn` (value[] of its port; the MQTT mirror reads it).
// false = no such module or no such DIN port; `outputs` is untouched.
bool set_din_value(Outputs &outputs, uint32_t sn, uint8_t din_number, bool on);

// Stores the value `value` a data source gave the value input at `position` of module `sn` (level[] of the
// port).  false = the same cases as set_value_reported(); `outputs` is then untouched.
bool set_value_level(Outputs &outputs, uint32_t sn, uint8_t position, double value);

// Stores the Inertion byte `byte` the CLU sent for DIN `din_number` of module `sn` and counts the send (1-255,
// wrapping past 0).  false = no such module or no such DIN port; `outputs` is untouched.
bool set_din_inertia(Outputs &outputs, uint32_t sn, uint8_t din_number, uint8_t byte);
// Forgets every Inertion byte and send counter (a Lua load resets the modules).
void clear_din_inertia(Outputs &outputs);

// Hub module type of a 1-Wire sensor (its report rules, value_events hub_report.h).
enum class HubType : uint8_t
{
  None = 0,          // not a sensor, or its hub is not on the list
  DigitalInputMini,  // DIGITAL_INPUT_MINI_FM
  AnalogDin,         // ANALOG_DIN
};
// Type of the hub of the 1-Wire sensor `sensor_sn` in `outputs`.
HubType sensor_hub_type(const Outputs &outputs, uint32_t sensor_sn);

// AnalogIN number of ANALOG_DIN that is the module supply (AnalogIN7 in OM, the last of the seven channels;
// TFBus_2_0_ActionAin N:151765 takes it as the module voltage).
constexpr uint8_t kAnalogDinSupplyInput = 6;
// SNs of the ANALOG_DIN modules whose supply AnalogIN (port ain6) has no binding source: they get the fixed
// 24.0 V (N-8, like A-4).  Writes at most `cap` SNs; returns the number written.
size_t unbound_supply_inputs(const Outputs &outputs, uint32_t *sn_out, size_t cap);
// True when the port at `position` of `mod` is the supply AnalogIN (kAnalogDinSupplyInput) of an ANALOG_DIN with an
// empty target: the object carries the fixed 24.0 V (N-8, A-4), so it is never "no data".
bool unbound_supply_port(const OutputModule &mod, uint8_t position);

// What an emulated module of catalogue type `type` does with a TF-Bus request of the port 24 shell, as its firmware
// does it (docs/module-firmware/reference): the voltage record of its STATUS (the PowerSupplyVoltage report), the
// IO_MODULE_DIN_8 reset of outputs and inputs (modules_objects::io_din8::reset_module), the ANALOG_DIN reset of the
// AnalogOUT outputs (value_io::reset_module).
struct BusRequestEffect
{
  bool supply_report = false;
  bool io8_reset = false;
  bool analog_out_reset = false;
};
// FORCE_GET_STATUS (0x0B): IO_MODULE_DIN_8 sends the voltage record always (io-module-din-8.md 2.2); DIGITAL_IN_FM
// sends it with bit_nr 0, which the CLU drops (hypothesis of digital-in-fm.md 2.2, so nothing); ANALOG_DIN forces
// nothing (analog-din.md 2.2); other types (SMART_PANEL_FM_4) nothing (not analysed, Z-561).
BusRequestEffect force_status_effect(const char *type);
// RESET (0x07): IO_MODULE_DIN_8 outputs off and DIN 0 in the first reply, its voltage reported again
// (io-module-din-8.md 4.1, 3.1); DIGITAL_INPUT_MINI_FM its voltage reported again (hypothesis: the first STATUS after a
// reset carries it); ANALOG_DIN DAC 0 and ramp 0 (analog-din.md 4); other types nothing (Z-561).
BusRequestEffect reset_effect(const char *type);

// Marks the value input port at `position` of module `sn` as reported (a data source gave it a value)
// or not (the source timed out: "no data" again).  false = no such module, or the port is not a value
// input with a source (the supply voltage is a constant reading); `outputs` is then untouched.
bool set_value_reported(Outputs &outputs, uint32_t sn, uint8_t position, bool reported);

// Marks the value input port at `position` of module `sn` as paused by its data source (true) or not.  A
// paused port is left out of value_port_issues().  false = the same cases as set_value_reported().
bool set_value_paused(Outputs &outputs, uint32_t sn, uint8_t position, bool paused);

// Where a value from a data source goes in Lua (the grenton task calls the matching entry point).
enum class ValueSink : uint8_t
{
  None = 0,
  AnalogIn,   // value_io::apply_analog_input(number, hundredths of a volt)
  OneWire,    // value_io::apply_one_wire_report(hundredths of a degree)
  PanelTemp,  // smartpanel::set_sensor_value(PANELSENSTEMP, value)
  PanelLight, // smartpanel::set_sensor_value(PANELSENSLIGHT, value)
};

// A value of a data source turned into the report of the Lua object.
struct ValueReport
{
  ValueSink sink = ValueSink::None;
  uint8_t number = 0;   // number of the object within its class (AnalogIN 0-6)
  int32_t scaled = 0;   // AnalogIn: hundredths of a volt; OneWire: hundredths of a degree (rounded)
  double value = 0;     // PanelTemp / PanelLight: the value as it came
};

// Report for `value` at the value input `position` of `type_name`.  false = unknown type, position out
// of range, or not a value input with a sink (supply voltage, an output, a DIN).
bool value_report(const char *type_name, uint8_t position, double value, ValueReport &out);

// The last source value of one value port of module `sn`, as its Lua report.
struct HeldValueReport
{
  uint32_t sn = 0;
  ValueReport report;
};
// Reports of every value port whose source gave a value (`reported`, not `paused`) with an AnalogIn, PanelTemp or
// PanelLight sink (a OneWire sensor is left out: its hub model is separate).  A real module keeps measuring across a
// CLU script reload, so these values are given again after the reload.  Writes at most `cap` (`out` may be null);
// returns the total count.
size_t held_value_reports(const Outputs &outputs, HeldValueReport *out, size_t cap);

// One numeric input port without data, for the dashboard.
struct ValueIssue
{
  uint32_t sn = 0;
  uint8_t module = 0;   // index in Outputs::modules
  uint8_t position = 0; // position in the type's port list
};

// Lists the PortKind::Value ports with a binding source (not the constant supply voltage) that no
// data source reported yet and whose source is not paused (set_value_paused).  Fills at most `cap` entries;
// `total` counts all of them.  Returns the
// number of entries written.
size_t value_port_issues(const Outputs &outputs, ValueIssue *out, size_t cap, size_t &total);

// Value channel of the port at `position` of `type_name`; false for an unknown type, a position out
// of range or a port that is not numeric.
bool value_info(const char *type_name, uint8_t position, ValueInfo &out);
// API name of a value kind: "voltage", "analog_in", "analog_out", "temperature", "light"; "" for None.
const char *value_kind_name(ValueKind kind);

// Returns the Polish user-facing message for `error` (shown by the web page and API).
const char *error_message(Error error);
// Writes the Polish user-facing message of `result` into `out` (cap > 0): the error_message() text, or for
// ModuleTypeNotOnBoard "Typ modułu <typ> jest niedostępny na tej płytce".  Truncates to `cap` - 1 characters.
void describe_error(const ValidationResult &result, char *out, size_t cap);

// Outcome of loading devices.json at start (shown on the dashboard, MD-1).
enum class FileLoad : uint8_t
{
  Loaded,     // the file was applied
  NoFile,     // no file (first boot): the default list, no warning
  ParseError, // not valid JSON: the default list is used
  Rejected,   // apply_json refused it: the default list is used
  ReadError,  // the file exists but could not be read (Z-891): the default list, saves wait, a restart reads it again
};
// Classifies a load: NoFile when not `read`, ParseError when not `parsed`, Rejected when `result` is not ok,
// else Loaded.
FileLoad classify_file_load(bool read, bool parsed, const ValidationResult &result);
// The same, ReadError first when the file exists but could not be read (`read_failed`, Z-891).
FileLoad classify_file_load(bool read, bool read_failed, bool parsed, const ValidationResult &result);
// True when a save may replace /devices.json: never after a ReadError, whose file still holds the operator's list.
bool file_save_allowed(FileLoad load);

// Mask of the types a board offers: every catalogue type, without SMART_PANEL_FM_4 when `smartpanel` is false.
TypeMask type_mask(bool smartpanel);
// True when the catalogue type at `index` is in `allowed` (false for an index past the catalogue).
bool type_allowed(TypeMask allowed, size_t index);

// Number of module types in the catalogue.
size_t type_count();
// Fills `out` with the type at `index`; false when `index` is out of range.
bool type_at(size_t index, TypeView &out);
// Fills `out` with the type named `name`; false when the catalogue has no such type.
bool find_type(const char *name, TypeView &out);
// Name of the catalogue type with hardware type `hw` (the low byte of OBJECT:new(2, ...) argument 4); nullptr when
// the catalogue has none.
const char *type_name_of_hw(uint8_t hw);
// Fills `out` with the port at position `index` of `type_name`; false for an unknown type or
// a position out of range.
bool port_at(const char *type_name, uint8_t index, PortView &out);
// True when `type_name` has a port with id `port_id` of kind PortKind::In (a digital input); false for an unknown
// type or port, or a port of another kind.
bool port_is_input(const char *type_name, const char *port_id);

// Class of a Lua port object (the DIN / DOUT class of the module XML). Not the same
// numbering as the port position: `din0` is position 8 in the IO_MODULE_DIN_8 port list,
// but the Lua object is DIN number 0 (third argument of OBJECT:new, docs/grenton.md F-36).
enum class ObjectClass : uint8_t
{
  Dout = 0,
  Din,
  AnalogIn,  // class 12 on ANALOG_DIN
  AnalogOut, // class 13
  OneWire,   // class 23, number 0 on the sensor's own module object
  PanelSensTemp,  // class 20, PANELSENSTEMP of SMART_PANEL_FM_4
  PanelSensLight, // class 21, PANELSENSLIGHT of SMART_PANEL_FM_4
};

// Lua class numbers of the port objects in om.lua (OBJECT:new(4, mm_<SN>, 0, "DOU8676") is a DOUT,
// OBJECT:new(3, ...) a DIN; docs/grenton.md F-36; ANA6209 = OBJECT:new(12, mm_100000005, 0, ...),
// ONE2270 = OBJECT:new(23, mm_56591441, 0, ...) in the production om.lua).
constexpr uint8_t kLuaClassDin = 3;
constexpr uint8_t kLuaClassDout = 4;
constexpr uint8_t kLuaClassAnalogIn = 12;
constexpr uint8_t kLuaClassAnalogOut = 13;
constexpr uint8_t kLuaClassOneWire = 23;
// PANELSENSTEMP / PANELSENSLIGHT (module_SMART_PANEL_FM_4_fv07_03.h kObjects 20 and 21).
constexpr uint8_t kLuaClassPanelSensTemp = 20;
constexpr uint8_t kLuaClassPanelSensLight = 21;

// Lua class number of a port object class.
uint8_t lua_class_of(ObjectClass object_class);

// Position in the type's port list -> (class, number within the class).
// The class follows the port kind (Out -> Dout, In -> Din) or the value kind of a numeric port
// (AnalogIn, AnalogOut, Temperature -> OneWire); the number counts the ports of the same class
// before this one. false = unknown type, position out of range or the supply voltage port
// (`voltage`, not an element with a number of its own here); outputs are untouched.
bool object_of_port(const char *type_name, uint8_t position, ObjectClass &object_class, uint8_t &number);

// Inverse of object_of_port(): (class, number within the class) -> position in the
// type's port list. false = unknown type or no such object; `position` is untouched.
bool port_of_object(const char *type_name, ObjectClass object_class, uint8_t number, uint8_t &position);

// Socket from 1, like `buildModules` in device.js. The result is in the range 1..kSnMax.
uint32_t default_sn(uint32_t clu_sn, uint32_t slot);
// The SN a module added to `list` gets: the default SN of the first slot (from 1) that no module of `list` has, the
// rule of the page's suggestModuleSn (web/js/modules.js, panel SN + n).  add_module() and the automatic 1-Wire hub
// use it.
uint32_t free_default_sn(uint32_t clu_sn, const List &list);

// Returns an empty module list (no modules, rev 0).
List make_empty();

// Appends a module with the first free default SN (free_default_sn) and the type as its name.  On an error `list` stays
// (TooMany with field "modules" or "sensors" past the CLU / board limits, TooManyModules past the board limit,
// NoMemory, ModuleTypeNotOnBoard for a type outside `allowed`).
ValidationResult add_module(List &list, uint32_t clu_sn, const char *type_name, TypeMask allowed = kAllTypes);

// Checks every module of `list` (at most kMaxBusModules TF-Bus modules, field "modules", then at most
// limits().bus_modules, TooManyModules with field "modules[i]" of the first extra one; at most limits().sensors 1-Wire
// sensors, field "sensors"; at most limits().sensors_per_hub per hub; known type, a type in `allowed` (else
// ModuleTypeNotOnBoard, field "modules[i]"), SN in range, not openClu's SN, no duplicates, valid name and targets;
// last the module set rule of check_module_set()).  Returns the first error found, with its field path.
ValidationResult validate(uint32_t clu_sn, const List &list, TypeMask allowed = kAllTypes);

// Rows of config.txt: the TF-Bus modules in list order, then the 1-Wire sensors in list order (the
// order of the production CLU config.txt, F-03).  false = unknown type or a too small array; then
// `count` is 0.
bool export_bus(const List &list, BusModule *out, size_t cap, size_t &count);

// Writes `list` into `out` (keys schema, rev, modules); ports with an empty target are left out,
// `hub` only for a 1-Wire sensor.
void to_json(const List &list, JsonObject out);

// What fix_orphan_sensors() did with 1-Wire sensors that hung on no hub module.
struct OrphanFix
{
  static constexpr size_t kCap = 8; // entries kept for the log; the counts count them all
  uint32_t moved_sn[kCap] = {};     // sensor SN given a hub
  uint32_t moved_hub[kCap] = {};    // the hub it was given
  size_t moved = 0;
  uint32_t dropped_sn[kCap] = {};   // sensor SN removed: no hub module with room
  size_t dropped = 0;
};

// What build_module_set() changed in a stored list of a locked module set (op. 2026-11-09, Z-936): every port of a
// fixed module whose stored source was removed or replaced by the board table, and every fixed module whose stored
// name differed from the table.  The first kCap of each kind are kept for the log; the counts count them all.
struct FixedMigration
{
  static constexpr size_t kCap = 8;
  uint8_t binding_module[kCap] = {};        // position of the fixed module in the set (= among the TF-Bus modules)
  const char *binding_port[kCap] = {};      // port id (catalogue string)
  Target binding_old[kCap] = {};            // the stored source the table dropped
  size_t bindings = 0;
  uint8_t renamed_module[kCap] = {};        // position of the renamed fixed module
  char renamed_old[kCap][kNameMax + 1] = {}; // its stored name
  size_t renamed = 0;
};

// Every 1-Wire sensor (ONE_WIRE) whose `hub` is 0 or names no hub module of `list` is assigned to the first
// hub module of the list (list order) that has room (kMaxSensorsPerHub); without such a hub it is removed,
// keeping the order of the rest.  A real CLU cannot have a 1-Wire sensor without its hub module; such entries
// come from files of older versions (separate ONE_WIRE modules before 0.1.257).  Operator decision
// 2026-10-13: correct them this way with a log line instead of refusing the whole file.  Used when loading
// devices.json; a write from the web page is still refused with HubMissing / HubInvalid.
void fix_orphan_sensors(List &list, OrphanFix &fix);

// Serial number of the first hub module of `list` (list order) that carries fewer than limits().sensors_per_hub
// sensors, or 0 when there is none.  The hub choice of fix_orphan_sensors() and auto_bind_sensor().
uint32_t hub_with_room(const List &list);

// Applies JSON onto a copy of `base`. A missing `modules` key keeps the list from
// `base`. On error `out` is not modified. Unknown keys are ignored.
//
// check_rev: when true (default) the `rev` field in `in` must match `base.rev` or
// the call returns RevMismatch.  Pass false when loading from file: the counter
// must not reset on restart (a startup regression in 0.1.90-0.1.92, fixed in 0.1.93).
// orphans: when given (loading from file), 1-Wire sensors without a hub are corrected by fix_orphan_sensors()
// before validation and reported there; without it they are refused (HubMissing / HubInvalid).
// allowed: the types of the board (validate()); a module of another type gives ModuleTypeNotOnBoard.
// Fixed module set (module_set()): a file load (orphans given) passes the read list through build_module_set(); a
// client write keeps the set (check_module_set() in validate()) and, with a locked set, every sensor of `base`
// (check_sensors_kept()).
// migration: when given with `orphans` (loading from file of a board with a locked set), what the set changed in the
// stored fixed modules (build_module_set()).
ValidationResult apply_json(uint32_t clu_sn, const List &base, JsonObjectConst in, List &out,
                            bool check_rev = true, OrphanFix *orphans = nullptr, TypeMask allowed = kAllTypes,
                            FixedMigration *migration = nullptr);

// Streamed client write (Z-772, PUT /api/grenton/devices): the body is parsed through put_filter() so the document
// holds only the members apply_json() reads (`schema`, `rev`, `modules` and of each module `type`, `sn`, `hub`,
// `name`, `ports`) – a GET reply sent back carries the type catalogue and the tree names, which apply_json() ignores.
// Builds that filter in `filter` (its previous content dropped).
void put_filter(JsonDocument &filter);

// The filter turns a root `modules` that is neither an array nor null into null, which apply_json() reads as "keep
// the list"; with the first byte of the raw value (`modules_first`, '\0' = no member) this puts a number there
// instead, so apply_json() refuses it with TypeMismatch on `modules` as it refuses the raw value.  `in` filtered.
void restore_modules_kind(JsonObject in, char modules_first);

// Whether a client write may be refused for a stale `rev` before the rest of its body is read (Z-772): the raw texts
// of the root `schema` and `rev` values (nullptr = not read yet or not a number) give schema kSchemaVersion and a rev
// of plain digits that is not `list_rev`.  Then apply_json() would refuse the body with RevMismatch whatever follows
// (it checks schema and rev first); in every other case the whole body is parsed and apply_json() decides.
bool stale_rev_early(const char *schema_raw, const char *rev_raw, uint32_t list_rev);

// Module set rule of `list` (validate() applies it; nothing to check without a fixed set): the TF-Bus modules of
// the list, in list order, are exactly the modules of module_set(), the one at position i with the type of the set and
// the SN default_sn(clu_sn, i + 1); FixedModules with field "modules[i]" (the first wrong or extra one) or "modules"
// (one missing).  A locked set also needs the table name (FixedModule::name, Z-936) as the module name (FixedModules,
// "modules[i].name") and on
// every port the target of the board table, empty for a port the table does not list (FixedBinding,
// "modules[i].ports.<id>"); a set that is not locked needs the board target only on the ports of its locked bindings
// (FixedBinding::locked, Z-794; same error).  An open set (ModuleSet::open, Z-794) also takes further modules after
// the fixed ones; they are checked by validate() like the modules of a board without a fixed set.
ValidationResult check_module_set(uint32_t clu_sn, const List &list);

// The locked bindings of module_set() (FixedBinding::locked, Z-794) appended to `out` as {"module": n, "port": id,
// "target": "<plugin>/<channel>"}, n = position of the fixed module in the set (= among the TF-Bus modules of the
// list); nothing on a board without them.  Any task (the set is read-only after start).
void locked_bindings_to_json(JsonArray out);

// Client write rule of a locked module set (nothing to check otherwise): every 1-Wire sensor of `base` whose hub is a
// fixed module of the set stays on `next` with the same hub and the same source (target); FixedSensor with field
// "modules[i]" (index in `base`).  Sensors on a hub the user added to an open set stay free (Z-936).
ValidationResult check_sensors_kept(const List &base, const List &next);

// Builds `out` for a board with a fixed module set from a list read from devices.json (`loaded`, may be empty): the
// modules of the set in their order with the SNs of check_module_set(), their names and targets from the board table
// (locked set, or a module `loaded` does not have with the same type and SN) or from `loaded` (a locked binding always
// from the table); then the 1-Wire sensors
// of `loaded` in their order (every other TF-Bus module of `loaded` is dropped, except with an open set, which keeps
// them in their order among the sensors).  A sensor whose hub is gone is moved
// to a hub of the set by fix_orphan_sensors() (reported in `orphans`).  Returns validate() of `out`; on an error (no
// memory) `out` is empty.  Without a fixed set `out` is a copy of `loaded`.  `migration` (may be null): with a locked
// set, each stored fixed module (same type and SN) whose name or port sources differ from the table (Z-936).
ValidationResult build_module_set(uint32_t clu_sn, const List &loaded, List &out, OrphanFix &orphans,
                                  TypeMask allowed = kAllTypes, FixedMigration *migration = nullptr);

// The list a controller starts with when devices.json is missing or invalid: the fixed module set of the board
// (build_module_set() of an empty list), or an empty list on a board without one (P-8, op. 2026-10-13).
ValidationResult default_list(uint32_t clu_sn, List &out, TypeMask allowed = kAllTypes);

// See the declaration above set_module_set().
struct ModuleSetHooks
{
  ValidationResult (*check)(uint32_t clu_sn, const List &list) = nullptr;
  ValidationResult (*build)(uint32_t clu_sn, const List &loaded, List &out, OrphanFix &orphans,
                            TypeMask allowed, FixedMigration *migration) = nullptr;
  ValidationResult (*sensors_kept)(const List &base, const List &next) = nullptr;
};

// The hooks of a board with a fixed module set (src/grenton/grenton.cpp installs them only then).
inline constexpr ModuleSetHooks kFixedSetHooks{&check_module_set, &build_module_set, &check_sensors_kept};

// The hooks in force (set_module_set()).  Any task (read-only after start).
const ModuleSetHooks &module_set_hooks();

} // namespace grenton::devices
