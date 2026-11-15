#pragma once

// Purpose: public interface between the Lua interpreter (Vm) and the class plugins in
// lib/clu/clu_objects, lib/modules/modules_objects and lib/smartpanel/smartpanel_objects: the class/module
// catalogue, tick and reset hooks, and access to the object slots of the running script.  Everything here is
// called from the grenton task only (and from the main thread of a native test), so nothing is locked.
//
// Class and module catalogue.  A plugin registers itself before the grenton task starts
// (or at the beginning of a native test).  After that the catalogue is read only by that task.
// A missing entry for a class number gives nil (F-41).  An entry without a feature table is a
// stub (D-18).

#include "xml_types.h"
#include "slot_cap.h"
#include "timer_step.h"
#include "clu_status.h"

#include <cstddef>
#include <cstdint>
#include <ctime>

struct lua_State;

namespace grenton::runtime
{

constexpr std::size_t kFeatureTextCap = 48;
// CLU feature 22 NTPServer, kept in the panel settings (settings::kNtpServerMax): the one limit of the shared core
// (clu_status.h, the CLU rejects a text of 100 characters or more).
constexpr std::size_t kNtpServerMax = clu_object::kNtpServerMax;
// A live value holds the whole NTPServer; feature cells keep kFeatureTextCap.
constexpr std::size_t kLiveTextCap = kNtpServerMax + 1;

// Feature cell kept by the host; the plugin only sets start values.  16 bytes: the number and the flags.  A string
// feature (is_str) has its kFeatureTextCap-byte text in the same block as the cells of its object, after them;
// `text_offset` is the distance in bytes from the cell to that text (0 = no text).  The cell is never copied (the
// offset is relative to its address).  It holds no std::atomic, so the block may live in PSRAM.
struct FeatureCell
{
  double number = 0;
  bool used = false;
  bool writable = false;
  bool is_int = true;
  bool is_bool = false;
  bool is_str = false;
  std::uint16_t text_offset = 0;

  FeatureCell() = default;
  FeatureCell(const FeatureCell &) = delete;
  FeatureCell &operator=(const FeatureCell &) = delete;

  // Text of a string feature, "" for a cell without text storage.
  const char *text() const;
  // Stores `value` truncated to kFeatureTextCap - 1 bytes (the CLU cell size); ignored without text storage.
  void set_text(const char *value);
};
static_assert(sizeof(FeatureCell) == 16, "numeric feature cell must stay 16 bytes");

// Allocator of the per-object state of the runtime (feature cells, event lists): returns `bytes` (not necessarily
// zeroed) or nullptr; `name` labels the block for the host's log.  The firmware passes PSRAM first.
using ObjectAllocateFn = void *(*)(std::size_t bytes, const char *name);
// Releases a block of ObjectAllocateFn (nullptr allowed).
using ObjectReleaseFn = void (*)(void *ptr);

// Installs the allocator pair of the per-object state; nullptr for either restores std::calloc / std::free.
// Called once at start, before the first script load.
void set_object_allocator(ObjectAllocateFn allocate, ObjectReleaseFn release);

// Installs the allocator pair of the fixed blocks of one Vm (the object slot table, the job pool and its jobs; not
// counted as per-object state); nullptr for either restores std::calloc / std::free.  The firmware passes PSRAM first
// and internal RAM only within its script reserve (Z-515).  Called once at start, before the first Vm::open().
void set_runtime_allocator(ObjectAllocateFn allocate, ObjectReleaseFn release);
// Zeroed block of `bytes` from the runtime allocator (`name` labels it for the host); nullptr for 0 bytes or without
// memory.
void *allocate_runtime_block(std::size_t bytes, const char *name);
// Releases a block of allocate_runtime_block(); nullptr is ignored.
void release_runtime_block(void *ptr);

// Blocks and bytes of per-object state the runtime holds now (feature cells and texts, event lists).
struct ObjectMemStats
{
  std::size_t blocks = 0;
  std::size_t bytes = 0;
};
ObjectMemStats object_mem_stats();

// Zeroed block of `bytes` from the installed allocator, counted in object_mem_stats(); nullptr without memory.
void *allocate_object_block(std::size_t bytes, const char *name);
// Gives back a block of allocate_object_block() of the same `bytes` (nullptr is ignored).
void release_object_block(void *ptr, std::size_t bytes);

// openClu clock and version; null pointers mean the host does not provide that value.
struct HostClock
{
  const char *firmware = nullptr;
  std::uint32_t (*uptime_s)() = nullptr;
  std::int64_t (*epoch)() = nullptr;
  // CLU features 22 and 23: current panel settings (Vm::set_time_values).
  const char *ntp_server = "";
  std::uint32_t time_zone = 0;
  std::int8_t telnet_level = 0;
  // CLU feature 32 TelnetLogLevelDev (lLocalCluClass_TelnetLogLevelDev, dump:273895).
  std::int8_t telnet_dev_level = 0;
  // True when the Lua VM is running the emergency script after a load error (State = 3, dump:445532).
  bool emergency = false;
  // True when the emergency script itself failed (State = 4, LEDS_MODE_PANIC, dump:445698).
  bool panic = false;
  // True when a module object of om.lua is not on the panel's module list (State = 6, dump:376557).
  bool module_missing = false;
};

enum class LiveKind : std::uint8_t
{
  Absent = 0, // nie jest cechą liczoną; gospodarz czyta komórkę
  Nil,
  Int,
  Number,
  Bool,
  Text,
};

struct LiveValue
{
  LiveKind kind = LiveKind::Absent;
  std::int64_t integer = 0;
  double number = 0;
  bool flag = false;
  char text[kLiveTextCap] = {};
};

// kLuaTimerStepMs (the 100 ms LUATIMER_DELAY step of the virtual objects) is defined once in timer_step.h of
// clu_engine_core, which both engines share.

// Klasa obiektu Lua. `execute` i zdarzenia zostają w gospodarzu, dopóki wtyczka
// nie ma własnej metody – dziś zwracają nil, jak zaślepka.
struct ClassPlugin
{
  int class_id = 0;
  const char *name = "";
  const grenton::gen::XmlFeature *features = nullptr;
  std::size_t feature_count = 0;
  void (*seed)(FeatureCell &cell, int index) = nullptr;
  void (*read)(int index, const HostClock &clock, LiveValue &out) = nullptr;
  // true = wtyczka zapisała cechę. false = gospodarz zapisuje sam, gdy cecha jest do zapisu.
  bool (*write)(lua_State *state, int index) = nullptr;
  // Setter with its own results: -1 = not handled (the host goes on with `write` and the cell),
  // otherwise the number of values the plugin pushed (0 is a valid answer, e.g. a rejected NTPServer).
  // Checked before `write`.
  int (*write_results)(lua_State *state, int index) = nullptr;
  bool (*push)(lua_State *state, int index) = nullptr;
  // self jest argumentem 1, numer metody argumentem 2, dalsze argumenty od 3.
  // Brak wskaźnika: execute zostaje zaślepką.
  int (*execute)(lua_State *state) = nullptr;
  // Po utworzeniu obiektu. Argumenty OBJECT:new zostają na stosie.
  void (*construct)(lua_State *state, int slot) = nullptr;
  // true = obiekt jest w instalacji (nie liczy się jako zaślepka).
  bool (*accept)(lua_State *state) = nullptr;
  // Getter with its own result count, checked before `push`: -1 = not handled (push, read and the cell follow),
  // otherwise the number of values the plugin pushed (0 is a valid answer: the CLU getter returned nothing).
  int (*push_results)(lua_State *state, int index) = nullptr;
  // Control function of the class (L_BASE_ITEM.control, 5th argument of l_base_class_create in the CLU): drives
  // object `slot` with `value` the way a Thermostat output does (not obj:set).  nullptr = the class has none,
  // and control_object() then does nothing (in 5.15.24 classes 4, 5, 13 and 52 have one: N:112757, N:113079,
  // N:119108, N:130900).
  void (*control)(lua_State *state, int slot, float value) = nullptr;
  // Pool check of OBJECT:new, before the object is made: false = the class pool is full and OBJECT:new returns
  // nil (l_base_class_create with a NULL device, us:4273-4284).  nullptr = no pool limit in the plugin.
  bool (*reserve)(lua_State *state) = nullptr;
  // Event address of OnInit for the controller object (class 0): 0 on CLU_ZWAVE_2 (dump:374844), 1 on
  // CLU_GATE_MODBUS fv578 (its XML); unused for other classes.
  int on_init_event = 0;
};

// Moduł z katalogu OM. Składa się z klas zarejestrowanych osobno.
// hwVer i tekst fwVer nie są w wygenerowanej tabeli, więc ich tu nie ma.
struct ModulePlugin
{
  const char *name = "";
  const char *type_id = "";
  const char *fw_type = "";
  const char *fw_api_ver = "";
};

// Allocator of the class table (PSRAM on the board, 0.2.7).  Set it before the first register_class(): the
// table is allocated once by the first registration (the C++ heap when no allocator was set).
void set_class_allocator(void *(*allocate)(std::size_t bytes));

// false = catalogue full, class number already registered, or no memory for the class table.
bool register_class(const ClassPlugin &plugin);

// Class variant: chooses the plugin of one new object of `class_id` from the OBJECT:new arguments
// (still on the stack) before its features are seeded.  The CLU has one Lua class per class number
// (class 12 is always lAnalogINClass, dump:269960-269963), but OM describes class 12 with a different
// table on each module (AnalogIN on ANALOG_DIN, PowerSupplyVoltage elsewhere).  A nullptr result keeps
// the registered plugin of the class; the chosen plugin serves the object for its whole life.
// false = table full or the class already has a variant.
bool register_variant(int class_id, const ClassPlugin *(*variant)(lua_State *state));
// Variant function of `class_id`, or nullptr.
const ClassPlugin *(*find_variant(int class_id))(lua_State *state);
// Registers a module of the OM catalogue; false = table full.
bool register_module(const ModulePlugin &plugin);

// Plugin of class `class_id`, or nullptr when the class is not registered.
const ClassPlugin *find_class(int class_id);
// Number of registered classes.
int class_count();
// Class at position `index` in registration order, or nullptr when out of range.
const ClassPlugin *class_at(int index);

// Number of registered modules.
int module_count();
// Module at position `index` in registration order, or nullptr when out of range.
const ModulePlugin *module_at(int index);

// Każde wołanie to jeden krok kLuaTimerStepMs. Gospodarz woła to z pętli zadania.
bool register_tick(void (*tick)(lua_State *state));
// Runs every registered tick once (one kLuaTimerStepMs step).
void run_ticks(lua_State *state);
// A registered tick callback.
using TickFn = void (*)(lua_State *state);
// Number of registered ticks and the tick at `index` (nullptr when out of range); the Vm runs each one as its own
// protected host step.
int tick_count();
TickFn tick_at(int index);

// Poll callbacks: the CLU fires ON_STORAGE_TICK (and the client tick) when its ClientsPollInterval
// countdown ends (on_timer img:0x97854-0x978b0).  A plugin registers its poll work here; the CLU
// plugin runs them all with run_poll_ticks().  Grenton task only.
bool register_poll_tick(void (*tick)(lua_State *state));
void run_poll_ticks(lua_State *state);
// Marks one client poll tick of the CLU as due; Vm::poll_clients() handles it on its next call.
void note_client_poll(lua_State *state);

// Functions of the Lua library `global` (5.15.24 loadedlibs, IMG 0x2637c: opened last, it puts its functions
// into _G, e.g. getMeasurementKey, F-90).  A plugin registers them before the first script load; the Vm adds
// them to every new state.  false = table full or no name/function.
bool register_global_function(const char *name, int (*fn)(lua_State *state));
// Number of registered `global` functions and the entry `index` (nullptr name for an index out of range).
int global_function_count();
const char *global_function_name(int index);
int (*global_function_at(int index))(lua_State *state);

// A plugin that keeps its own state tied to slot numbers (counters, timers) registers a
// clearing function here.  The Vm calls every one of them each time it starts a new script
// (load_scripts), because slot numbers of the old script point at other objects afterwards.
bool register_reset(void (*reset)());
// Runs every registered reset callback (new script).
void run_resets();

// Dostęp do obiektu z metody wtyczki albo z taktu. Slot pochodzi z userdata
// (argument 1) albo z collect_class_slots. Cechy tylko do odczytu w XML
// wtyczka i tak zapisuje – tak stan timera zmienia firmware, nie skrypt.
int self_slot(lua_State *state);
// Class number of the module object in om.lua (OBJECT:new(2, 0x<SN>, 0x<hwType>, "<snhex>"), F-36).
constexpr int kModuleClass = 2;
// Serial number of the module object at stack position `index`.  Module elements receive such
// an object as argument 3 of OBJECT:new (e.g. OBJECT:new(3, mm_370000846, 0, "DIN8447")), so
// the element's construct callback reads the SN from there.  false = not a class 2 object,
// `sn` is left unchanged.  The SN is stored by the module object's construct callback with
// set_slot_address().
bool module_object_sn(lua_State *state, int index, std::uint32_t &sn);
// Hardware type of the module object at stack position `index` (argument 4 of
// OBJECT:new(2, <SN>, <hwType>, ...), e.g. 0x19 ANALOG_DIN, 0x37 DIGITAL_INPUT_MINI_FM, 0xff 1-Wire).
// Stored by the module object's construct callback with set_slot_number().  false = not a class 2
// object, `hw` is left unchanged.
bool module_object_hw(lua_State *state, int index, std::uint8_t &hw);
// Reads an integer feature cell of `slot`.  False when the slot or feature is missing or is text.
bool read_int_feature(lua_State *state, int slot, int index, std::int64_t &value);
// Reads a numeric (float) feature value.  False when slot or feature is missing or is text.
bool read_float_feature(lua_State *state, int slot, int index, double &value);
// Reads a string feature.  Copies at most `cap-1` bytes into `out` and NUL-terminates.
// Returns false when the slot or feature is missing or is not a string cell.
bool read_str_feature(lua_State *state, int slot, int index, char *out, std::size_t cap);
// Writes an integer feature cell of `slot`.  False when the slot or feature is missing or is text.
bool write_int_feature(lua_State *state, int slot, int index, std::int64_t value);
// Writes a float feature.  Sets is_int=false so the value is pushed as a Lua number.
// Returns false when the slot or feature is missing or is a string cell.
bool write_float_feature(lua_State *state, int slot, int index, double value);
// Writes a string feature.  Copies at most kFeatureTextCap-1 bytes from `text` and
// NUL-terminates.  Returns false when the slot or feature is missing or is not a string cell.
bool write_str_feature(lua_State *state, int slot, int index, const char *text);
// Marks whether `slot` counts as an installed object (not a stub).
void set_slot_counting(lua_State *state, int slot, bool counting);
// True when `slot` counts as an installed object.
bool slot_counting(lua_State *state, int slot);
// Fills `out` with up to `cap` slots of class `class_id` in creation order; returns how many.
int collect_class_slots(lua_State *state, int class_id, int *out, int cap);
// Kind of optional argument passed to an event handler (mirrors CLU EVENT_ARGS_* enum,
// dump:385598; F-72).
enum class EventArgsKind : std::uint8_t
{
  None = 0, // handler receives only sender (light userdata)
  Int  = 1, // handler receives sender + {1 = integer value}
  Float = 2, // handler receives sender + {1 = number value} (EVENT_ARGS_FLOAT, e.g. AnalogIN OnValueChange)
};

// Optional typed argument accompanying an event (passed to the handler as a Lua table).
struct EventArgs
{
  EventArgsKind kind = EventArgsKind::None;
  std::int64_t  int_val = 0;
  double        float_val = 0;

  // Constructs an EventArgs with no argument (handler receives only sender).
  static constexpr EventArgs none() { return {}; }
  // Constructs an EventArgs carrying one integer value.
  static constexpr EventArgs with_int(std::int64_t v) { return {EventArgsKind::Int, v, 0}; }
  // Constructs an EventArgs carrying one number (Lua float).
  static constexpr EventArgs with_number(double v) { return {EventArgsKind::Float, 0, v}; }
};

// Internal subscriber of object events (l_base_class_add_internal_event of the CLU): called for every event raised
// on any object, before its Lua handlers, with the event argument.  A plugin uses it to react to events of
// objects it is bound to (a Thermostat to its Source object).  Grenton task only.
using EventObserver = void (*)(lua_State *state, int slot, int event, const EventArgs &args);

// Registers an event observer before the first script load; the same function twice is accepted and ignored.
// false = null pointer or the list is full.
bool register_event_observer(EventObserver observer);

// Calls every registered event observer for event `event` of `slot` (the Vm does it for each raised event).
void notify_event_observers(lua_State *state, int slot, int event, const EventArgs &args);

// Slot of the CLU object (OBJECT:new userdata) at stack position `index`; -1 for any other value.
int object_slot(lua_State *state, int index);

// Class number of object `slot`; -1 when the slot is out of range.
int slot_class(lua_State *state, int slot);

// Runs the control function of the class of object `slot` with `value` (ClassPlugin::control).  false when the
// slot is out of range or its class has no control function (nothing happens then, like the CLU).
bool control_object(lua_State *state, int slot, float value);

// Internal handler of an internal event without an object slot (for example vector 0 of the hidden Scheduler of a
// Thermostat): runs from the event queue in its FIFO place, with `ctx` given at queueing.
using InternalHandler = void (*)(lua_State *state, void *ctx, const EventArgs &args);

// Queues a call of `handler` behind the events already queued (lua_cmd_system_event of an internal subscription).
// Without memory for the entry it is dropped and counted with the dropped events.  Grenton task only.
void queue_internal_event(lua_State *state, InternalHandler handler, void *ctx, const EventArgs &args = {});

// True when the running Lua code may yield to the task loop: inside a coroutine that is not the main job (the CLU
// main thread never yields, except SYSTEM.Loop, D-04).
bool can_yield(lua_State *state);

// Event raising: every raise below queues the event (lua_cmd_system_event of the CLU); the internal observers and
// the Lua handlers run in FIFO order when the queue runs, right after the current Lua call (end of the req:, of the
// resumed coroutine, of the timer step).
// Fires event `event` on slot `slot` without an argument table; handler receives only sender.
void raise_event(lua_State *state, int slot, int event);

// Fires event `event` on slot `slot` with an integer argument table ({1 = value});
// handler signature: function(sender, event_args) (F-72).
void raise_event_with_int(lua_State *state, int slot, int event, std::int64_t value);

// Fires event `event` on slot `slot` with a number argument table ({1 = value}, a Lua float),
// like lua_cmd_system_event_with_args(..., EVENT_ARGS_FLOAT) of the CLU (lAnalogINClass_Isr,
// dump 0xa2b40-0xa2b4c; l1WireClass_Isr, dump:312872-313106).
void raise_event_with_number(lua_State *state, int slot, int event, double value);

// Number of an element within its class (DIN 0-7, DOUT 0-7: the fourth argument of
// OBJECT:new) and lookup of an element by (class, module SN, number).  The module SN of the
// element is kept in the slot address (set_slot_address), the number next to it.  Both live
// in the Vm slot, so they vanish with it on every new script.  An element without a module
// SN (address 0) is never found.
void set_slot_number(lua_State *state, int slot, std::uint8_t number);
// Number of the element within its class; 0 when the slot is out of range.
std::uint8_t slot_number(lua_State *state, int slot);
// Slot of the element of class `class_id` with module SN `sn` (!= 0) and number `number`,
// or -1.
int find_module_element(lua_State *state, int class_id, std::uint32_t sn, std::uint8_t number);

// Remote calls and object address.  Only from the grenton task, while Lua runs.
// The meaning of the address depends on the class: for RemoteClu (1) and CLU (0) it is the
// IP address; for the module object (2) and its elements (DIN, DOUT) it is the module serial
// number (OBJECT:new(2, <SN>, <hwType>, "<snhex>")).
// New session number of a remote call.
std::uint32_t issue_remote_session(lua_State *state);
// Sends a remote call `body` to the CLU at `ip`; false when it could not be sent.
bool dispatch_remote(lua_State *state, std::uint32_t ip, std::uint32_t session, const char *body);
// Kind of a failed event handler reported to the host (Vm::set_handler_fail_hook).
enum class HandlerFail : std::uint8_t
{
  Error,  // Lua error, or no free coroutine to start it
  Remote, // remote call to another CLU not sent or not answered in time
};
// Reports a remote call of the running code that could not be sent or got no answer; the host hears of it only
// when an object event handler runs.  Lua behaviour unchanged.
void note_remote_failed(lua_State *state);
// Parks the coroutine of `slot` until the reply of `session` or `deadline_ms`.
void park_remote(lua_State *state, std::uint32_t session, int slot, std::uint32_t deadline_ms);
// Marks the running coroutine as waiting for a host-driven condition of object `slot`: it is resumed on every
// poll_jobs pass, and its continuation checks the condition and parks again (the SYSTEM.Loop kind).  Call only when
// can_yield() is true, right before lua_yieldk.
void park_poll(lua_State *state, int slot);
// True when object `slot` has at least one Lua handler for event `event` (add_event); false for an unknown slot.
bool has_event_handler(lua_State *state, int slot, int event);
// Odpowiedź innego CLU albo nullptr. Wskaźnik ważny do release_remote_reply() albo końca zadania.
const char *remote_reply(lua_State *state, std::uint32_t session);
// Frees the reply of `session`.
void release_remote_reply(lua_State *state, std::uint32_t session);
// Stores the address (IP or module SN, see above) of `slot`.
void set_slot_address(lua_State *state, int slot, std::uint32_t address);
// Address of `slot`; 0 when not set or out of range.
std::uint32_t slot_address(lua_State *state, int slot);
// Symbol / name of object slot `slot` (e.g. "CAL8833"); "" when out of range.
const char *slot_name(lua_State *state, int slot);
// Asks the host whether module `sn` of type `hw` is on the panel's module list.
bool ask_module(lua_State *state, std::uint32_t sn, std::uint32_t hw);
// Counts one module object whose module is not on the panel's module list (dashboard, Vm::missing_modules).
void note_missing_module(lua_State *state);
// Host millisecond clock; 0 without one.
std::uint32_t host_now(lua_State *state);
// Local time and epoch from host clock; false when host clock is not set.
bool host_local_time(lua_State *state, std::tm &out, std::int64_t *epoch_out = nullptr);
// Clock sources of the emulated CLU clock: the synchronised system time (0 = not valid) and the seconds
// since the panel started; false when the host gave neither hook.
bool host_clock(lua_State *state, std::int64_t &epoch, std::uint32_t &uptime_s);
// SetDateTime CLU. Puste, gdy gospodarz nie podał funkcji (test bez zegara).
void apply_unix_time(lua_State *state, std::int64_t unix_s);
// SetDateTime of the CLU and GATE objects: `wall` is the local wall clock written like unix time (Z-12); it is split
// with the panel zone rules (mktime, daylight saving included) and the resulting UTC goes to apply_unix_time().
// True when the time was applied (the caller then marks its clock as set).
bool apply_local_wall_time(lua_State *state, double wall);
// Zapis cech CLU 22/23 do ustawień panelu. ntp_server == nullptr i time_zone < 0 znaczą „bez zmian”.
// Wartości są już sprawdzone przez wtyczkę. false = gospodarz odrzucił; wtedy Vm zostawia stare.
bool store_time_config(lua_State *state, const char *ntp_server, std::int64_t time_zone);

// Sets the telnet user log level (0..4) of the Vm and its telnet queue.
void set_telnet_level(lua_State *, std::int8_t);
// Sets the telnet developer log level (0..4) of the Vm and its telnet queue.
void set_telnet_dev_level(lua_State *, std::int8_t);
// True when a:\LOGS.ON opens now (init_logging of the CLU object, asked once per CLU object creation); false
// without a Vm or hook.
bool clu_log_enabled(lua_State *);
// Appends `n` bytes of `text` and CRLF to a:\LOG.TXT (AddToLog); false when it was not stored.
bool clu_log_append(lua_State *, const char *text, std::size_t n);
// Kind of a telnet log line (telnetlog::Type: developer 0, user 1, CLU 2).
enum class TelnetKind : std::uint8_t
{
  Developer = 0,
  User = 1,
  Clu = 2,
};
// True when telnet logging is on (telnsrv_is_telnet_logging_port_enabled); false without a Vm or queue.
bool telnet_logging_on(lua_State *);
// Queues `text` as a telnet log line of `kind` at `level` with the date (telnet_log(kind, level, 1, 1, text));
// false when the queue filters it out or there is none.
bool telnet_log_text(lua_State *, TelnetKind kind, std::int8_t level, const char *text);
// Writes `text` to the CLU console (the console hook of the Vm, the panel log); nothing without one.
void console_print(lua_State *, const char *text);
// Pushes the CLU log text (feature Log); false when there is none.
bool clu_log_push(lua_State *);

} // namespace grenton::runtime
