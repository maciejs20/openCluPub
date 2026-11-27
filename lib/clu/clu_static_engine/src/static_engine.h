#pragma once

// Public header of clu_static_engine, the executor of the static engine (LITE, A-100): it loads an Object Manager
// project (main.lua, user.lua, om.lua through the clu_static_script parsers) into tables sized by the board, keeps
// the objects of the fixed module set with their feature cells, drives the shared module logic (module_logic io8,
// analog_in, one_wire) as their FeatureHost, runs the CLU object (model features, status reads, the 100 ms timer and
// OnInit) and the remote CLU calls, keeps the user variables of om.lua with their Storage persistence (the shared
// store of clu_engine_core storage_store.h), runs the load list and the actions of the event slots from an event
// queue (a value of another CLU as an argument waits for its reply like the CLU's coroutine), answers req: bodies
// (req_grammar.h / req_answer.h) and keeps the client reports (clientRegister).  Everything the CLU does in its Lua
// state that the static grammar describes is done here once, for the firmware (src/grenton/lite/) and the native
// tests alike; files, clock, memory, sockets and settings come through the Platform hooks.
//
// Memory (operator 2026-10-19 RAM layout, docs/architektura.md "LITE variant"): per load, from three passes over the
// project files: the names block (objects, user variables) from the name count, the action pool (event slot
// references, packed action records, load list, variable string buffers, anomaly list, then the event queue and the
// waiting bodies) sized exactly by the counting parse, and the object state block (feature cells, AnalogIN and
// ONEW_SENSOR fields) from the objects.  The line buffer lives only during the load.  Without a project (a failed
// start, forget, emergency) none of them exists.  Client tables grow on demand like the CLU's; Storage boxes come
// from the store's allocator.  A block that cannot be taken refuses the project (LoadFailure); nothing is allocated
// in the work path and nothing is read from the files after the load.
// Threads: the grenton task only (one Engine per firmware, a fresh one per native test).  Invariants: slots are the
// program object indexes 0 .. objects-1 (< Sizes::objects, the io8 slot count); events raised by the module logic
// are queued and run after the current call returns (FeatureHost contract).

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "client_table.h"
#include "clu_object.h"
#include "clu_status.h"
#include "clu_timer.h"
#include "feature_host.h"
#include "lua_args.h"
#include "lua_arith.h"
#include "hub_report.h"
#include "one_wire.h"
#include "remote_call.h"
#include "static_program.h"
#include "req_answer.h"
#include "value_events.h"
#include "xml_types.h"

namespace module_logic::typed_cells
{
struct Layout;
}

namespace grenton::static_engine
{

namespace ss = grenton::static_script;

// Board sizes (board_spec Limits) and engine tuning (app_config.h) of the tables.
struct Sizes
{
  std::uint16_t objects = 0;          // object_slots: program objects and io8 slots
  std::uint16_t anomalies = 0;        // static_anomalies
  std::uint8_t waits = 0;             // static_waits: bodies waiting at once for a remote call reply
  std::uint16_t line_bytes = 0;       // script_line_bytes
  std::uint16_t text_step = 0;        // step of the text buffers of user variables and waiting bodies (P-45)
  std::uint16_t text_max = 0;         // static_text_max: the largest such buffer (a longer text is cut and counted)
  std::uint16_t wait_text = 0;        // bytes a waiting body keeps of its string values and of the reply at first
  std::uint16_t queue = 0;            // raised events waiting to run
  std::uint16_t events_per_pass = 0;  // most queued events run in one loop pass (the rest waits for the next)
  std::size_t report_max = 0;         // client_report_bytes: one client report with its NUL
};

// Hooks into the firmware.  Every pointer must be set before configure() except where marked optional.
struct Platform
{
  void *ctx = nullptr;
  // Memory of the blocks (internal RAM on a board without PSRAM, within the script reserve); nullptr = no memory.
  void *(*allocate)(void *ctx, std::size_t bytes, const char *name) = nullptr;
  void (*release)(void *ctx, void *ptr) = nullptr;
  // Streams file `name` of volume a: to `sink` in chunks; false when it does not open.
  bool (*read_file)(void *ctx, const char *name, void (*sink)(void *s, std::string_view chunk), void *s) = nullptr;
  // Host millisecond clock (wraps).
  std::uint32_t (*now_ms)(void *ctx) = nullptr;
  // openClu's module list has module `sn` with hardware type `hw` (low byte; 0 = any type).
  bool (*module_known)(void *ctx, std::uint32_t sn, std::uint32_t hw) = nullptr;
  // Catalogue type name of a module hardware type the board compiles (board ModuleTypes); nullptr = not run.
  const char *(*module_type)(void *ctx, std::uint8_t hw) = nullptr;
  // Sends `body` to the CLU at `ip` as req: of `session`; false when nothing could be sent (openClu's own address
  // counts as sent: nothing runs it and the call ends by its session life, rule of UDPs_SendReq).
  bool (*send_remote)(void *ctx, std::uint32_t ip, std::uint32_t session, const char *body) = nullptr;
  // What openClu knows for the CLU status features (firmware, uptime, clock, settings, telnet levels, flags).
  void (*status_input)(void *ctx, grenton::runtime::clu_object::StatusInput &in) = nullptr;
  // Unix time (0 while not synchronised) and uptime of openClu; false without a clock.
  bool (*clock)(void *ctx, std::int64_t &epoch, std::uint32_t &uptime_s) = nullptr;
  // CLU log a:\LOG.TXT: a:\LOGS.ON opens (checked when the CLU object is built), append one entry with CRLF, and the
  // file text into `buf` (cap bytes) with its whole length in `len` (false without the file).
  bool (*log_enabled)(void *ctx) = nullptr;
  bool (*log_append)(void *ctx, const char *text, std::size_t n) = nullptr;
  bool (*log_read)(void *ctx, char *buf, std::size_t cap, std::size_t &len) = nullptr;
  // Console line of the CLU (print).
  void (*console)(void *ctx, const char *text) = nullptr;
  // SetDateTime: the local wall-clock written like unix time; true when the clock was set.
  bool (*set_wall_time)(void *ctx, double local_wall) = nullptr;
  // NTPServer (nullptr: unchanged) and TimeZone (negative: unchanged) into openClu's settings (D-23).
  bool (*store_time)(void *ctx, const char *ntp_server, std::int64_t time_zone) = nullptr;
  // TelnetLogLevel (dev false) or TelnetLogLevelDev (dev true), 0..4.
  void (*set_telnet_level)(void *ctx, bool dev, std::int8_t level) = nullptr;
  // SYSTEM.Init check of the CLU (lSystem_ReadConfigTxt): a:\CONFIG.TXT opens; without it the bad main.lua rule.
  bool (*config_txt_opens)(void *ctx) = nullptr;
  void (*bad_main_at_init)(void *ctx) = nullptr;
  // A remote call that was not sent or not answered (optional; the dashboard counter is the engine's).
  void (*remote_failed)(void *ctx) = nullptr;
  // Watchdog feed before every timer step it catches up (optional).
  void (*feed)(void *ctx) = nullptr;
  // Telnet log of the CLU (optional): logging on (telnsrv debug), and one dated line of the CLU (developer false) or
  // the developer kind at `level` (the Storage overflow lines).
  bool (*telnet_on)(void *ctx) = nullptr;
  void (*telnet_line)(void *ctx, bool developer, std::int8_t level, const char *text) = nullptr;
};

// Why the last load did not start the project.
enum class LoadFailure : std::uint8_t
{
  None,
  NoMemory,    // a block of the load (line, names, pool, objects) could not be taken, or the records pass 64 KB
  MissingMain, // a:\MAIN.LUA does not open (the CLU starts its emergency script, NEW-16)
  MissingUser, // main.lua requires user.lua and it does not open (require fails, main.lua stops)
  MissingOm,   // main.lua requires om.lua and it does not open or reads short
};

// Kind of an engine object (what its OBJECT:new made on this board).
enum class Kind : std::uint8_t
{
  None,      // an element the board does not run (ModuleType anomaly): a stub, every call answers nil
  Clu,
  RemoteClu,
  Module,
  Dout,
  Din,
  Supply,    // PowerSupplyVoltage AnalogIN of IO_MODULE_DIN_8 / DIGITAL_INPUT_MINI_FM
  OneWire,   // ONEW_SENSOR
  Storage,
  Virtual,   // A-103: kept so the lines using it are recognised; never called
};

// One engine object (index = program object index = io8 slot).
struct Slot
{
  Kind kind = Kind::None;
  std::uint8_t number = 0;          // element number within its class (fourth argument of OBJECT:new)
  std::uint8_t cells = 0;           // feature cells of the object
  std::uint8_t hw = 0;              // module: hardware type (low byte)
  std::uint16_t first = 0;          // first cell in the cell pool
  std::uint16_t extra = 0xFFFF;     // Supply / OneWire: index in its field pool
  std::uint32_t sn = 0;             // element: module SN; module: SN; CLU / remote CLU: IP address
};

// Counters of the engine for the dashboard (since the engine was configured; the program counts are per load).
struct Counters
{
  std::uint32_t events_dropped = 0;    // queue full, or no waiting place for a body with a remote call
  std::uint32_t action_errors = 0;     // an action that raised a Lua error in the CLU: its body stopped there
  std::uint32_t remote_failed = 0;     // remote calls not sent or not answered within their session life
  std::uint32_t remote_too_long = 0;   // remote calls whose text does not fit one datagram (counted by the platform)
  std::uint32_t reports_too_long = 0;  // client reports over report_max or without memory
  std::uint32_t text_cut = 0;          // string values cut to a variable buffer or a waiting body (A-102)
  ss::ReqStats req{};                  // req: bodies refused, unanswered, answered
  bool has_refused = false;            // a body was refused since the last answer
  ss::AnomalyKind last_refused_kind = ss::AnomalyKind::Unsupported;
  char last_refused[64] = {};          // the start of the last refused body
};

// Result of answer(): the answer text is out[0 .. len) when `answered`; otherwise the body was refused (`refused`,
// with the anomaly kind) or accepted without an answer (`why`).
struct ReqResult
{
  bool answered = false;
  std::uint16_t len = 0;
  bool refused = false;
  ss::AnomalyKind kind = ss::AnomalyKind::Unsupported;
  ss::NoAnswer why = ss::NoAnswer::None;
};

// One changed client report to send (text = the client's own copy, valid until the next poll_clients()).
struct ClientReport
{
  char ip[16] = {};
  std::uint16_t port = 0;
  const char *text = nullptr;
  std::size_t len = 0;
};

class Engine final : public module_logic::FeatureHost
{
public:
  Engine() = default;
  Engine(const Engine &) = delete;
  Engine &operator=(const Engine &) = delete;
  ~Engine();

  // Sizes and hooks; call once before the first load (a later call releases every block first).
  void configure(const Sizes &sizes, const Platform &platform);

  // --- project ---

  // Loads the project at host time `now_ms` like the CLU's Lua_Task runs main.lua: the module logic state reset, the
  // program parsed (main.lua, then user.lua when required, then om.lua when required), the objects built.  True when
  // the project runs; false with failure() set (no project, the caller follows the CLU's failed start).  The
  // anomalies stay readable in program() also after a failure of a required file.
  bool load(std::uint32_t now_ms);
  // The CLU emergency script after a failed start (EMERGNCY.LUA, F-74): no objects; `default_script` true when the
  // file holds the CLU's default text (checkAlive answers "emergency"), false when it holds another script the
  // static engine cannot run (checkAlive gets no answer).  No OnInit: ready 3000 ms after `now_ms` (ready()).
  void enter_emergency(bool default_script, std::uint32_t now_ms);
  // Forget (docs/grenton.md 5.4): the project and its clients are dropped and the object state freed.
  void close();
  bool loaded() const { return loaded_; }
  bool emergency() const { return emergency_; }
  // OnInit ran (ONINIT_CFM): req: bodies are answered, the timers run (F-43); in emergency mode only after more
  // than 3000 ms from the emergency start (clu_object::clu_is_ready).
  bool ready() const;
  LoadFailure failure() const { return failure_; }
  const ss::Program &program() const { return p_; }
  const Slot *slot(int index) const;
  const Counters &counters() const { return counters_; }
  // Queued events waiting now and the most at once since the load.
  std::uint16_t queue_peak() const { return queue_peak_; }
  // Bytes of the names block, the action pool and the object state block of the loaded project (0 without one).
  std::size_t names_bytes() const { return names_bytes_; }
  std::size_t pool_bytes() const { return pool_bytes_; }
  std::size_t object_bytes() const { return object_bytes_; }
  // Bytes of the text blocks taken after the load: grown variable and wait buffers and the globals setVar created
  // (P-45, P-46; 0 without them).
  std::size_t text_bytes() const { return text_bytes_; }
  // The value of user variable `var` (a declared one, or a global setVar created: index program().vars and up; a
  // String views its buffer); false outside the variables.
  bool var_value(std::uint16_t var, ss::Value &out) const;
  // setVar of user variable `var` (the OM helper: the global `t` set to its _type text, then the conversion by
  // _type); false = a Lua error (no toboolean helper, no memory for `t`).
  bool set_var(std::uint16_t var, const ss::Value &value);
  // The variable index of global `name` (declared, or created by a setVar; kNone: neither, nil), and setVar of a
  // global by name, which creates it like `_G[name] = value` (P-46); false = a Lua error (no memory).
  std::uint16_t find_global(std::string_view name) const;
  bool set_global(std::string_view name, const ss::Value &value);

  // --- loop ---

  // One loop pass at `now_ms`: the queued events, OnInit when due, then every missed 100 ms timer step (CLU timer,
  // module logic tick, the events they raise) and the bodies whose remote call was answered or ran out of time.
  // Returns the timer steps run.
  std::uint32_t step(std::uint32_t now_ms);
  // True once after the first pass of a load (the fixed supply reports wait for it, like the module STATUS the CLU
  // postpones until Lua is initialised).
  bool take_supply_report();
  // The supply voltage report in hundredths of a volt to every PowerSupplyVoltage of the project (A-4).
  void report_supply(std::uint32_t hundredths);
  // A value report of AnalogIN `number` of module `sn` (an AnalogIN with a source, held across a reload).
  void apply_analog(std::uint32_t sn, std::uint8_t number, std::uint32_t hundredths);
  // A level of DIN `number` of module `sn` (port input of a plugin, MQTT).
  void apply_din_input(std::uint32_t sn, std::uint8_t number, bool level);
  // A report of the 1-Wire data source for the sensor with SN `sn` (identity, loss, reading); a new sensor on a hub
  // that already carries `hub_limit` sensors is not taken (module_logic one_wire hub_accepts).
  void apply_one_wire(std::uint32_t sn, const module_logic::one_wire::Report &report, std::uint8_t hub_limit);
  // Module-side output deadlines (every loop pass) and the time to the next one (UINT32_MAX = none).
  void poll_outputs(std::uint32_t now_ms);
  std::uint32_t outputs_left_ms(std::uint32_t now_ms) const;

  // --- frames ---

  // Answers one req: body (after the client_source rewrites; strings are decoded in place in `body`) into `out`
  // (ss::kReqAnswerCap bytes); counts refusals and missing answers.
  ReqResult answer(char *body, std::size_t len, char *out);
  // The resp: of remote call `session` arrived with its answer text (`len` bytes): its waiting body goes on in the
  // next pass with the value (remote.cpp push_result: true, false, nil, a number, else the text).
  void deliver_remote(std::uint32_t session, std::string_view reply);
  // Runs the client poll ticks the CLU timer marked: client life, report rebuild, the reports that changed into
  // `out` (at most `cap`), then the garbage collector of the CLU.  Returns the count filled; when `cap` came back
  // the pass may go on: the caller calls again until fewer come back (Z-746).
  int poll_clients(ClientReport *out, int cap);
  // Registered clients.
  int client_count() const { return clients_.count(); }

  // --- CLU object ---

  // MeasurementKey of the CLU object ("" while none).
  const char *measurement_key() const { return clu_.measurement_key; }
  // QoS of the CLU object (feature 24: 0 or 1, 0 after every load), the path of the remote calls.
  std::uint8_t qos() const { return clu_.qos; }
  // Address of OBJECT:new(0, ip, ...) of the project, 0 without a CLU object.
  std::uint32_t declared_clu_ip() const;
  // A module object of the project is not on openClu's module list (State 6).
  bool module_missing() const { return module_missing_; }
  // Element `index` for the tree names: class, module SN, number and symbol; false for an object that is no element.
  bool element_at(std::size_t index, int &cls, std::uint32_t &sn, std::uint8_t &number, const char *&symbol) const;

  // A block of the platform and its release (the Storage boxes of storage_store take their memory here).
  void *platform_allocate(std::size_t bytes, const char *name);
  void platform_release(void *block);

  // --- FeatureHost (the module logic calls these; the grenton task) ---

  bool read_int(int slot, int feature, std::int64_t &value) override;
  bool write_int(int slot, int feature, std::int64_t value) override;
  bool write_number(int slot, int feature, double value) override;
  void raise(int slot, int event) override;
  void raise_int(int slot, int event, std::int64_t arg) override;
  void raise_number(int slot, int event, double arg) override;
  std::uint32_t now_ms() override;
  std::uint32_t module_sn(int slot) override;
  std::uint8_t element_number(int slot) override;
  int find_element(int class_id, std::uint32_t sn, std::uint8_t number) override;
  double clu_feature(int feature) override;

  // --- object calls (the req: host and the actions; public for the native tests) ---

  // OBJ:get(feature) of object `slot`; false when the CLU would raise a Lua error.  A String result stays valid until
  // the next call.
  bool call_get(int slot, std::uint8_t feature, ss::Value &out);
  // OBJ:set(feature, value).
  bool call_set(int slot, std::uint8_t feature, const ss::Value &value, ss::Value &out);
  // OBJ:execute(method, args...).
  bool call_execute(int slot, std::uint8_t method, const ss::Value *args, std::uint8_t argc, ss::Value &out);

private:
  // A queued event (the CLU's event queue, lua_cmd_system_event) or the internal ONINIT_CFM entry.
  struct Queued
  {
    std::uint16_t slot = 0;
    std::uint8_t event = 0;
    bool unblock = false;
  };
  // A value a waiting body keeps (its strings in the wait's text).
  struct Held
  {
    ss::ArgKind kind = ss::ArgKind::Nil;
    std::uint16_t off = 0; // String: offset in the text
    std::uint16_t len = 0;
    std::int64_t bits = 0; // Boolean, Integer: the integer; Float: the bytes of the double
  };
  // Values a wait keeps: the arguments before the awaited one, the reply, and the operand stack of an expression
  // that waits inside (P-47) after them.
  static constexpr std::uint8_t kHeldMax = ss::kMaxArgs + ss::kExprDepthMax;
  // A body that waits for the reply of a remote call (the coroutine of the Lua engine parked in execute(0, ...)):
  // the body position after the action, the action (its record) with the arguments resolved before the call and the
  // index of the argument the reply fills (kStatementWait: a RemoteExecute statement, its result unused); a call
  // inside an expression argument also keeps where the expression goes on and its operand stack (held[kMaxArgs..]).
  struct Wait
  {
    bool used = false;
    bool replied = false;
    bool dead = false;          // an empty resp: ended the session: OnNoResponse and "error" at the next step
    std::uint16_t object = 0;   // the body's object and event
    std::uint8_t event = 0;
    ss::BodyPos pos{};          // where the body goes on after the action
    std::uint16_t action = 0;   // record of the action
    std::uint8_t arg = 0;       // argument the reply fills
    std::uint16_t remote = 0;   // slot of the RemoteClu object (OnNoResponse)
    std::uint32_t session = 0;
    std::uint32_t deadline = 0;
    bool in_expr = false;       // the reply is an operand of the expression of argument `arg`
    std::uint8_t expr_left = 0; // its items after the remote call
    std::uint8_t expr_depth = 0;
    std::uint16_t expr_at = 0;  // record offset of its next item
    Held held[kHeldMax]{};
    char *text = nullptr;       // text_cap bytes: sizes_.wait_text in the pool, or a grown block (text_heap)
    std::uint16_t text_used = 0;
    std::uint16_t text_cap = 0;
    bool text_heap = false;
  };
  // A global om.lua does not declare, created by setVar (P-46): its variable (name in `name`, heap buffer only).
  struct DynGlobal
  {
    ss::Variable v{};
    char name[ss::kVariableNameMax + 1] = {};
  };
  // Where a running body is: its event and the position after the current action; `coroutine` false for the load
  // list (om.lua's top level: a remote call is sent and returns nil at once, F-33).
  struct BodyRun
  {
    std::uint16_t object = 0;
    std::uint8_t event = 0;
    ss::BodyPos pos{};
    bool coroutine = true;
  };
  // An expression argument being evaluated (P-47): its next item, the items left and the operand stack.
  struct ExprRun
  {
    std::uint16_t at = 0;
    std::uint8_t left = 0;
    ss::ExprStack stack{};
  };
  // Outcome of one action.
  enum class Step : std::uint8_t
  {
    Done,   // the next action follows
    Error,  // a Lua error: the body ends
    Parked, // the body waits for a remote reply
  };
  // The ONEW_SENSOR fields and its hub model.
  struct SensorState
  {
    grenton::value_events::OneWire fields{};
    grenton::value_events::HubSensor hub{};
  };
  // Argument index of a RemoteExecute statement's own wait.
  static constexpr std::uint8_t kStatementWait = 0xFF;

  // Memory (engine_load.cpp).
  void release_load_blocks();
  void keep_counts(const ss::Program &kept);
  void release_object_block();
  void release_all();
  // Load steps (engine_load.cpp).
  bool parse_files();
  bool count_and_lay_out();
  bool build_objects(std::uint32_t now_ms);
  void check_elements();
  bool size_object_block();
  void seed_objects();
  void seed_slot(int index);
  Kind kind_of(const ss::Object &o, std::uint8_t &hw) const;
  std::uint8_t seed_flags(Kind kind, const grenton::gen::XmlFeature &f, std::size_t at);
  static double seed_value(Kind kind, int index);
  void reset_runtime(std::uint32_t now_ms);
  // Cells (engine_objects.cpp).
  bool cell(int slot, int feature, std::size_t &at) const;
  // The object slot at `slot`, or nullptr without slots or outside 0..objects-1.
  Slot *slot_at(int slot);
  ss::Value cell_value(std::size_t at) const;
  void write_cell(std::size_t at, const ss::Value &value);
  // Calls per kind (engine_objects.cpp, engine_clu.cpp, engine_vars.cpp).
  bool get_element(const Slot &s, int slot, std::uint8_t feature, ss::Value &out);
  bool set_element(Slot &s, int slot, std::uint8_t feature, const ss::Value &value, ss::Value &out);
  bool set_dout(int slot, std::uint8_t feature, const ss::Value &value, bool &handled);
  bool set_din(int slot, std::uint8_t feature, const ss::Value &value, bool &handled);
  bool set_typed(int slot, const module_logic::typed_cells::Layout &layout, std::uint8_t feature,
                 const ss::Value &value, bool &handled);
  bool set_field(const Slot &s, std::uint8_t feature, const ss::Value &value, bool &handled);
  bool execute_element(Slot &s, int slot, std::uint8_t method, const ss::Value *args, std::uint8_t argc);
  bool get_clu(int slot, std::uint8_t feature, ss::Value &out);
  bool set_clu(int slot, std::uint8_t feature, const ss::Value &value, ss::Value &out);
  bool set_clu_panel(std::uint8_t feature, const ss::Value &value, bool &handled);
  bool model_arg_of(std::uint8_t feature, const ss::Value &value, grenton::runtime::clu_object::Arg &arg);
  bool execute_clu(std::uint8_t method, const ss::Value *args, std::uint8_t argc);
  bool get_storage(std::uint8_t feature, ss::Value &out);
  bool execute_storage(int slot, std::uint8_t method, const ss::Value *args, std::uint8_t argc, ss::Value &out);
  bool storage_set(int slot, const ss::Value *args, std::uint8_t argc);
  bool storage_get(const ss::Value *args, std::uint8_t argc, ss::Value &out);
  bool storage_delete(int slot, const ss::Value *args, std::uint8_t argc);
  void storage_register(const ss::Value *args, std::uint8_t argc);
  void storage_poll();
  void clu_tick(std::uint32_t now_ms);
  // User variables (engine_vars.cpp).
  ss::Variable *variable(std::uint16_t var);
  const ss::Variable *variable(std::uint16_t var) const;
  ss::Variable *find_variable(std::uint16_t var) const;
  const char *var_text(const ss::Variable &v) const;
  char *var_text(ss::Variable &v);
  char *text_buffer(const ss::Variable &v) const;
  bool fit_var_text(ss::Variable &v, std::size_t need);
  std::uint16_t create_global(std::string_view name);
  bool set_type_global(ss::VarType type);
  void release_texts();
  void assign_var(std::uint16_t var, const ss::Value &value);
  bool convert_for(ss::VarType type, const ss::Value &value, ss::Value &out, char (&buf)[kNumberTextMax]) const;
  ss::Value long_text(std::string_view text);
  // Events and actions (engine_events.cpp).
  void queue(int slot, int event, bool unblock);
  void run_events();
  // Queues the pending OnInit entries and then the ONINIT_CFM entry while the queue has room.
  void queue_init_entries();
  void dispatch(const Queued &q);
  void run_body(BodyRun run);
  void run_load_list();
  Step run_action(const ss::Action &a, std::uint16_t record, ss::Value *values, std::uint8_t from, BodyRun &run);
  Step call_action(const ss::Action &a, std::uint16_t record, const ss::Value *values, BodyRun &run);
  Step resolve_args(const ss::Action &a, std::uint16_t record, ss::Value *values, std::uint8_t from, BodyRun &run);
  Step run_expr(std::uint16_t record, ss::Value *values, std::uint8_t arg, BodyRun &run, ExprRun &e);
  Step start_remote(std::uint16_t remote, std::uint8_t method, std::string_view body, std::uint16_t record,
                    std::uint8_t arg, const ss::Value *values, BodyRun &run, ss::Value &now,
                    const ExprRun *expr = nullptr);
  void park(Wait &w, const BodyRun &run, std::uint16_t record, std::uint8_t arg, const ss::Value *values,
            const ExprRun *expr);
  // A grown wait text a park still reads from (released when the park ends).
  struct KeptText
  {
    char *block = nullptr;
    std::uint16_t cap = 0;
  };
  void hold(Wait &w, Held &h, const ss::Value &v, KeptText *keep = nullptr);
  void grow_wait_text(Wait &w, std::size_t need, KeptText *keep);
  void release_kept(KeptText &keep);
  ss::Value held_value(const Wait &w, const Held &h) const;
  void resume(Wait &w);
  Step resume_expr(const Wait &w, std::uint16_t record, ss::Value *values, BodyRun &run);
  bool needs_wait(std::uint16_t object, std::uint8_t event) const;
  bool expr_waits(const ss::Value &v) const;
  void global_value(std::string_view name, ss::Value &out) const;
  Wait *free_wait();
  void note_remote_failed();
  void step_waits(std::uint32_t now_ms);
  void timer_steps(std::uint32_t now_ms, std::uint32_t &steps);
  // req: host and clients (engine_req.cpp).
  ss::ReqHost req_host();
  void note_refused(const char *body, std::size_t len, ss::AnomalyKind kind);
  bool keep_client(const ss::ClientKey &key, const ss::ReqList &list);
  int take_list_handle();
  bool store_list(int handle, const ss::ReqList &list);
  void drop_client(const ss::ClientKey &key);
  void drop_client_at(int index);
  void drop_all_clients();
  bool build_report(int client, std::size_t &len);
  // BlockAlloc of the client table over the platform hooks (lua_Alloc contract: grow keeps the old bytes).
  static void *client_alloc(void *ud, void *ptr, std::size_t old, std::size_t n);
  bool ensure_report_buffer();

  Sizes sizes_{};
  Platform pf_{};
  // Per load: the names block and the action pool (with the queue ring and the waits at its tail); the line buffer
  // only while loading.
  void *names_block_ = nullptr;
  void *pool_ = nullptr;
  std::size_t names_bytes_ = 0;
  std::size_t pool_bytes_ = 0;
  std::size_t object_bytes_ = 0;
  std::size_t text_bytes_ = 0;
  // Globals setVar created (P-46): blocks of the platform, variable index p_.vars + k.
  DynGlobal **globals_ = nullptr;
  std::uint16_t global_count_ = 0;
  std::uint16_t global_cap_ = 0;
  ss::Program p_{};
  char *line_ = nullptr;
  Queued *queue_ = nullptr;
  std::uint16_t queue_head_ = 0;
  std::uint16_t queue_count_ = 0;
  std::uint16_t queue_peak_ = 0;
  Wait *waits_ = nullptr;
  // Object state block (per load): slots, cell values, flags, text indexes, texts, supply and sensor fields.
  void *object_block_ = nullptr;
  Slot *slots_ = nullptr;
  double *values_ = nullptr;
  std::uint8_t *flags_ = nullptr;
  std::uint8_t *text_index_ = nullptr;
  char (*texts_)[48] = nullptr; // text cells of cells::kTextCap bytes
  grenton::value_events::AnalogIn *supply_ = nullptr;
  SensorState *sensors_ = nullptr;
  std::uint16_t cell_count_ = 0;
  std::uint16_t text_count_ = 0;
  std::uint16_t supply_count_ = 0;
  std::uint16_t sensor_count_ = 0;
  // State of the run.
  bool loaded_ = false;
  bool emergency_ = false;
  bool ready_ = false;
  std::uint32_t emergency_at_ = 0; // platform clock at enter_emergency (the CLU's emergency_timeout stamp)
  bool supply_pending_ = false;
  bool module_missing_ = false;
  LoadFailure failure_ = LoadFailure::None;
  std::uint32_t tick_at_ = 0;
  std::uint16_t events_this_pass_ = 0;
  // OnInit due but not all queued yet (a full queue never loses it): next object index to queue, and the
  // ONINIT_CFM entry still to queue after them.
  bool init_pending_ = false;
  std::uint16_t init_next_ = 0;
  bool unblock_pending_ = false;
  // CLU object (the first class-0 object of the project).
  int clu_slot_ = -1;
  grenton::runtime::clu_object::Model clu_{};
  grenton::runtime::clu_object::TimerState timer_{};
  grenton::runtime::clu_object::OnInitGate gate_{};
  bool log_enabled_ = false;
  std::uint32_t polls_due_ = 0;
  grenton::runtime::remote_call::Sessions sessions_{};
  // Clients (clientRegister) and their lists: `lists_[client.list]` is a block of `list_counts_` entries.
  grenton::runtime::ClientTable clients_{};
  // A pass ended: its client collection waits for the next poll_clients(), after the caller sent the reports (Z-898).
  bool collect_due_ = false;
  ss::ReqEntry **lists_ = nullptr;
  std::uint16_t *list_counts_ = nullptr;
  int list_cap_ = 0;
  char *report_ = nullptr;
  // Text of the last computed String result (status text, Log, number text).
  char result_text_[grenton::runtime::clu_object::kStatusTextCap] = {};
  char *log_buf_ = nullptr;
  Counters counters_{};
};

} // namespace grenton::static_engine
