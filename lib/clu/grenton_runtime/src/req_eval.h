#pragma once

// Execution of req: bodies in Lua 5.3. Only from the grenton task.
// Compilation prepends `return` (F-31). The last result goes through format_readable (several
// results: the CLU formats the last one), no result gives `nil`. A compile or runtime error sends
// no answer, as on the CLU (the completion runs only on LUA_OK). `diag` text is for the dashboard,
// in Polish.

#include <climits>
#include <cstddef>
#include <cstdint>
#include <string_view>

// <climits> przed lua.hpp: na ESP <limits.h> nie ma LLONG_MAX, a Lua 5.3 go wymaga.
#include "lua.hpp"

#include "class_catalog.h"
#include "clu_env.h"
#include "telnet_log.h"
#include "client_table.h"
#include "clu_object.h"
#include "remote_call.h"
#include "event_ring.h"
#include "text_builder.h"

namespace grenton::runtime
{

struct EventList;
struct JobPool;
struct QueuedEvent;

// Answer buffer of a req: on the CLU (STRING_BUFFER_SIZE of luaHlp_ReadableResult, useful-asm.txt
// 0x3cd8c-0x3cda6): a text of strlen < 2048 is answered whole, a longer one as an empty value (F-32).
constexpr std::size_t kReqResultCap = 2048;

enum class ReqKind : std::uint8_t
{
  Value = 0,    // `out` ma tekst odpowiedzi
  CompileError, // brak odpowiedzi
  RuntimeError, // no answer (the CLU completion runs only on LUA_OK)
  TooLong,      // brak odpowiedzi
  Pending,      // korutyna oddała sterowanie; odpowiedź po poll_jobs
};

struct ReqReply
{
  ReqKind kind = ReqKind::CompileError;
  char diag[48] = {};
  char detail[160] = {}; // komunikat interpretera, do dziennika
  // Id of the deferred req: job (Z-874 A3-09): set by eval() with Pending and by take_req() on its answer, so the host
  // ties each answer to its own job like the CLU coroutine (udp_call_complete), not to the frame session that two
  // senders may share.  Never 0 for a job; 0 otherwise.
  std::uint32_t job = 0;
};

// Room of the Lua text of one runtime error kept for the host log (Z-880): a log entry holds 200 characters
// (cfg::kLogTextMax), the rest of the line is the object name and the counts.
constexpr std::size_t kLuaErrorTextCap = 160;
// Runtime errors queued between two takes by the host (one per loop pass); a repeat of a queued sender and text is
// merged into its entry, so this bounds distinct errors per loop pass, not errors.
constexpr std::size_t kLuaErrorQueue = 4;

// Where a runtime error of a coroutine happened (Z-880): at the start of an event handler (or OnInit) or after a
// parked coroutine (SYSTEM.Wait, a remote call) was resumed.
enum class LuaErrorSite : std::uint8_t
{
  Start = 0,
  Resume,
};

// One queued runtime Lua error of an event handler or a resumed coroutine (not req:, not the main job, not a slice
// timeout: those have their own reports).
struct LuaError
{
  // Sender slot of the object event, -1 for a coroutine without one.
  std::int16_t sender = -1;
  LuaErrorSite site = LuaErrorSite::Start;
  // Errors of this sender with this text merged into the entry (at least 1).
  std::uint16_t count = 0;
  char text[kLuaErrorTextCap] = {};
};

struct LoadStep;

class Vm
{
public:
  Vm() = default;
  Vm(const Vm &) = delete;
  Vm &operator=(const Vm &) = delete;
  ~Vm();

  // alloc == nullptr → alokator Lua. false = brak pamięci na stan.
  bool open(lua_Alloc alloc, void *ud);
  bool opened() const;
  // Lua error text of the last failed start (a:\main.lua, the modules it requires, the end of the main job, or
  // the emergency script), "" after a start without one; for the CLU error history a:\ERROR_LUA.TXT (Z-106).
  const char *load_error() const;
  // Closes the state and frees all its memory; opened() is false afterwards and the next
  // load_main() or load_emergency() opens it again with the same allocator (Z-39).
  void close();
  // Returns the underlying Lua state; only valid after open().
  // Use only from the grenton task (single-threaded access to the Lua VM).
  lua_State *state() const { return state_; }

  // budget_ms == 0 albo now_ms == nullptr: bez limitu czasu.
  // The hook keeps the task watchdog fed through the pace callback (set_pace, D-31), so the budget may be as
  // long as the 10 s slice.
  // session to numer z ramki req:. Przy Pending odpowiedź schodzi w take_req po poll_jobs.
  ReqReply eval(std::string_view body, char *out, std::size_t cap, std::uint32_t (*now_ms)(), std::uint32_t budget_ms,
                std::uint32_t session = 0);

  // Starts the project like Lua_Task / Lua_Execute of the CLU (N:180729-180850): a fresh state, `file`
  // (kMainFile) read through the module-file hooks and compiled as chunk "@a:\\main.lua", run as the main job
  // (a coroutine standing in for the CLU main thread, D-04) until its first SYSTEM.Loop yield.  The yield means
  // started (scripts_loaded()); an error or a return before it is a failed start with the Lua text in
  // load_error().  A later end of the main job is reported by main_ended().  The hook keeps `feed` called and
  // aborts after `budget_ms` of the synchronous part (D-10); 0 / nullptr = no limit.
  bool load_main(const char *file, std::uint32_t (*now_ms)(), std::uint32_t budget_ms, void (*feed)());
  // Starts the emergency script like LuaRunEmergency (N:180770): a fresh state, `file` (kEmergencyFile) read
  // through the module-file hooks, or the text `fallback` when the file cannot be read; chunk
  // "@a:\\emergncy.lua", run as the main job until its first yield.  Sets scripts_loaded() and emergency();
  // false (panic()) on a load error or when the script does not reach its loop.  The synchronous part runs under
  // the same load budget as load_main (`feed`, `budget_ms` via `now_ms`; deviation: the CLU has no limit there);
  // a timeout gives load_diag() "przekroczony czas wczytywania".  0 / nullptr = no limit.
  bool load_emergency(const char *file, const char *fallback, std::size_t fallback_n, std::uint32_t (*now_ms)(),
                      std::uint32_t budget_ms, void (*feed)());
  // True once after the main job of a started project ended (returned or raised an error) in a later loop pass;
  // load_error() then holds its Lua text ("" for a plain return).  The host treats it like a failed start
  // (Lua_Task after Lua_Execute returns).  Cleared by the next start.
  bool main_ended() const;
  bool scripts_loaded() const;
  // True once the ONINIT_CFM internal event ran for the current start (clu_ctx.is_ready, F-43): the CLU runs a
  // req: only then (handle_pending_udp_call, dump:377033).  False again after the next reset or load.  In emergency
  // mode: more than 3000 ms after the emergency start (l_local_clu_is_ready, dump 273402-273420).
  bool ready() const;
  // True when the VM is running the emergency script (the start failed, dump:445532).
  bool emergency() const;
  // True when the emergency script itself failed: its load failed or its loop ended (LuaRunEmergency
  // returned, LEDS_MODE_PANIC, dump:445698).  Cleared by the next load.
  bool panic() const;
  int stub_count() const;
  // Number of object slots created by the last script load.
  int object_count() const;
  // Module element in object slot `index` (0 <= index < object_count()): Lua class, module serial
  // number, number within the class and the symbol (last text argument of OBJECT:new, e.g. "DIN1314").
  // false when the slot is not a module element (CLU, remote CLU, the module object itself, or no
  // module serial number).  Only from the task that owns the Vm.
  bool element_at(int index, int &class_id, std::uint32_t &sn, std::uint8_t &number, const char *&symbol) const;
  // Any object in slot `index` (0 <= index < object_count()): Lua class, address (IP in host order for
  // the CLU (0) and a remote CLU (1), module SN for a module and its elements, 0 otherwise) and the
  // symbol (e.g. "CLU100000002").  false for an index out of range.  Only from the task that owns the Vm.
  bool object_at(int index, int &class_id, std::uint32_t &address, const char *&symbol) const;
  // Addresses of object slot `index` for the `lsmod` lines of port 24: the slot record and the Lua userdata of the
  // object (nullptr when the object has none).  Both stay valid until the next script load.  false for an index out
  // of range.  Only from the task that owns the Vm.
  bool object_ptrs(int index, const void *&slot, const void *&lua) const;
  const char *load_diag() const;
  // Tekst wersji jak FirmwareVersion CLU. uptime_s i epoch mogą być puste (wtedy 0 / brak czasu).
  void set_runtime(const char *firmware, std::uint32_t (*uptime_s)(), std::int64_t (*epoch)());
  // Zegar do SYSTEM.Wait w korutynie, sen poza nią i limit tego snu (D-04).
  void set_host(std::uint32_t (*now_ms)(), void (*sleep_ms)(std::uint32_t), std::uint32_t wait_cap_ms);
  // Ustawienie zegara panelu z SetDateTime. Puste w teście, który nie chce ruszać czasu.
  void set_time_adjust(void (*set_unix)(std::int64_t));
  // Cechy CLU 22 NTPServer i 23 TimeZone to ustawienia panelu. Gospodarz podaje bieżące wartości
  // przy starcie i po każdej zmianie z WWW; zapis z Lua idzie przez `store` (ntp_server == nullptr
  // i time_zone < 0 znaczą „bez zmian”; false = odrzucony). Bez `store` wartość zostaje tylko w Vm.
  void set_time_values(const char *ntp_server, std::uint32_t time_zone);
  void set_time_config(bool (*store)(const char *ntp_server, std::int64_t time_zone));
  // Time one event, OnInit or parked coroutine may run without yielding when no outer run (eval,
  // load_main) has a deadline (D-10; 0 = 2000 ms). Measured with the clock from set_host; without
  // that clock there is no limit.
  void set_slice_limit(std::uint32_t slice_ms);
  // Bound of one run_events() call: at most `events` events and `pass_ms` milliseconds of the set_host clock (0 = no
  // bound of that kind; without a clock no time bound); the rest stays queued for the next call, so an event cycle
  // of the project never holds the task.
  void set_event_pass(std::uint16_t events, std::uint32_t pass_ms);
  // run_events() calls stopped by that bound with events still queued, since the Vm was made (saturates at 65535).
  std::uint16_t event_pass_limits() const { return event_pass_limits_; }
  void set_telnet(telnetlog::Queue *queue);
  void set_console(void (*console)(const char *));
  // CLU log a:\LOG.TXT (P-17): `enabled` tells whether a:\LOGS.ON opens (asked once per CLU object creation,
  // init_logging), `append` writes one entry (text, then CRLF), `push` pushes the whole file text (false =
  // nothing pushed: no file or no memory).
  void set_clu_log(bool (*enabled)(), bool (*append)(const char *, std::size_t), bool (*push)(lua_State *));
  // Check of SYSTEM.Init (lSystem_ReadConfigTxt, 5.15.24 N:141668-141716): `config_exists` tells whether
  // a:\CONFIG.TXT opens; when it does not, `bad_main` runs (the host renames a present MAIN.LUA to BAD_M.LUA
  // and restarts, decision clu_emergency::init_needs_bad_main).  Called on the first SYSTEM.Init only.
  void set_config_check(bool (*config_exists)(void *ud), void (*bad_main)(void *ud), void *ud);
  telnetlog::Queue *telnet_queue() const { return telnet_queue_; }
  void (*console() const)(const char *) { return console_; }
  bool wait_shortened() const;
  int dropped_events() const;
  // Event handlers refused because the Lua heap had no room for their coroutine or event arguments (the preparation
  // runs under a protected call, Z-543), since the Vm was made.
  int events_no_memory() const { return events_no_memory_; }
  // Host hook of a Lua panic (an error outside any protected call; lua_atpanic of every state open() makes): called
  // with the error text ("?" when it is not a string).  The hook should not return (the firmware restarts); when it
  // does, Lua calls abort().  Process-wide, set once before the first open() by the task that owns the Vm.
  static void set_panic_hook(void (*hook)(const char *message));
  // Number of event/OnInit/loop coroutines aborted by the slice limit since open() (D-10), and the
  // Lua error text of the last one ("" before the first). req: timeouts are reported in their answer.
  std::uint32_t slice_timeouts() const;
  const char *last_slice_timeout() const;
  // Number of panel host steps (object tick, client report, internal event handler or observer) that ended with a
  // Lua error since open() and the Lua text of the last one ("" before the first); the step is skipped and the panel
  // runs on.  Reset by close().
  std::uint32_t host_step_errors() const;
  const char *last_host_step_error() const;
  // Number of event handler and resumed coroutines (not req:, not the main job) that ended with a Lua error other
  // than the slice limit since open() (Z-880; on the CLU coroutine_man_process drops them silently, dump:250454).
  // Reset by close().
  std::uint32_t lua_errors() const { return lua_errors_; }
  // Takes the oldest queued runtime error (its text copied before the coroutine was freed); false when none.  The
  // queue holds kLuaErrorQueue distinct errors; the host takes them every loop pass.
  bool take_lua_error(LuaError &out);
  // Errors counted while the queue was full (no text kept) since the last call, which clears the count.
  std::uint32_t take_lua_errors_unqueued();
  // Host observer of failed event handlers: called with the sender slot when a Lua handler of an object event
  // could not start (no free coroutine) or ended with a Lua error (Error), at the start or after a resume, or when
  // a remote call of that handler to another CLU could not be sent or got no answer in its session time (Remote;
  // the Lua result stays as on the CLU).  nullptr (default) = none.  Grenton task only, like every Vm call.
  using HandlerFailHook = void (*)(lua_State *state, int sender_slot, HandlerFail kind);
  void set_handler_fail_hook(HandlerFailHook hook) { handler_fail_hook_ = hook; }

  // true = jakaś korutyna jeszcze czeka. Wołać z pętli zadania, po advance.
  void poll_jobs(std::uint32_t now_ms);
  // Takes one finished req: answer; false when none waits.  `reply.job` names the job of the answer (eval() gave it).
  bool take_req(std::uint32_t &session, char *out, std::size_t cap, ReqReply &reply);
  // True while the deferred req: job `job` (ReqReply::job of its eval()) still runs in a coroutine or its answer
  // waits for take_req. False after the answer was taken and after a script reload dropped the coroutine; the host
  // then forgets where that answer was to go.  Each job is its own entry, also when two share a frame session.
  bool req_pending(std::uint32_t job) const;

  void set_remote(bool (*send)(std::uint32_t ip, std::uint32_t session, const char *body, void *ud), void *ud);
  void deliver_remote(std::uint32_t session, std::string_view text);
  void set_module_known(bool (*known)(std::uint32_t sn, std::uint32_t hw, void *ud), void *ud);
  // Module files for `require` (D-29): `size` tells whether `name` (upper case, as stored) exists on `volume`
  // and how long it is; `read` copies exactly `size` bytes.  Without them no file is found.  The callbacks
  // run on the task that runs Lua.
  using ModuleFileSize = bool (*)(clu_env::Volume volume, const char *name, std::size_t &size, void *ud);
  using ModuleFileRead = bool (*)(clu_env::Volume volume, const char *name, char *dst, std::size_t size, void *ud);
  void set_module_files(ModuleFileSize size, ModuleFileRead read, void *ud);
  // Hook pacing (D-31): every `period_ms` of Lua running without a yield the hook calls `pace` (the host
  // feeds the task watchdog and blocks one tick).  Measured with the clock from set_host; nullptr or 0 = off.
  void set_pace(void (*pace)(), std::uint32_t period_ms);
  // Module objects (OBJECT:new(2, ...)) whose module is not on the panel's module list, in the last load.
  int missing_modules() const;
  // OBJECT:new calls of the last load answered nil because the pool of a virtual class was full (64, R-1).
  int pool_full() const;
  // Highest object_count() of any load since the Vm was made (the board limit object_slots, /api/status).
  int object_peak() const;

  // Object slots of one load: the board limit, clamped to 1..kMaxStubs (the CLU maxObjects, F-02).  Only before the
  // first open(): the slot table is allocated there for this many objects and kept until the Vm is destroyed.
  void set_object_slots(int slots);
  int object_slots() const;
  // The first OBJECT:new of the last load refused because every object slot was taken (it answered nil like a
  // full class pool, F-75): the limit, the object's name (its last string argument) and how many were refused.
  // count == 0 when nothing was refused.
  struct SlotOverflow
  {
    int max = 0;
    int count = 0;
    char name[24] = {};
  };
  const SlotOverflow &slot_overflow() const;
  // Coroutine jobs at once (the board limit, clamped to 1..256 = CFG_L_SYSTEM_MAX_COROUTINES, P-15): past it a new
  // job is refused like on the CLU with a full pool.  Before open(); a pool already made keeps its size.
  void set_max_coroutines(int count);
  // Finished req: answers that wait at once for take_req() (the board limit, clamped to 1..4; each holds a 2 KB answer,
  // F-32): a parked req: resumes only while one is free, so a smaller queue only delays answers to the next
  // poll_jobs(), it loses none (Z-515).  Before open(); a pool already made keeps its size.
  void set_req_answer_slots(int count);
  // Coroutine jobs in use now (req: bodies, events, the main job) and the most in use at once since the Vm was made
  // (the board limit coroutines, /api/status).  Only from the task that owns the Vm.
  int jobs_used() const;
  int jobs_peak() const;

  // Report sent to the client address (port from clientRegister, usually 4344).  `text` points at the
  // client's own copy (`len` bytes, NUL-terminated), valid until the next call into the Vm.
  struct ClientReport
  {
    char ip[16] = {};
    std::uint16_t port = 0;
    const char *text = nullptr;
    std::size_t len = 0;
  };

  // Runs the client poll ticks the CLU object marked as due (note_client_poll, every ClientsPollInterval);
  // without one it does nothing.  Returns the reports whose text changed, at most `cap`; when `cap` came back the
  // pass may go on: the caller calls again until fewer come back (Z-746).  Client life: 60 poll ticks.
  int poll_clients(ClientReport *out, int cap);
  // openClu bound of one client report, NUL included (the CLU has none, Z-13).  Set by the host from
  // app_config.h before the scripts load.
  void set_client_report_max(std::size_t bytes);
  // Reports refused because they were over the bound or memory ran out (since open).
  std::uint32_t client_reports_too_long() const;
  // Changed reports of MQTT clients (SYSTEM:mqttRegister) since open: the CLU publishes them to the Grenton cloud,
  // which the panel does not emulate (A-21), so they are built but not handed to the host.
  std::uint32_t client_reports_cloud() const;

  // The panel's lua_timer_process.  First the OnInit step: once SYSTEM.Init ran and `now_ms` is at least
  // kLuaTimerStepMs after the start (process_init_delay, dump:358605-358622), OnInit (event 0, argument {3456})
  // of every CLU object and the init confirmation that unblocks the timers are queued (on_lua_timer_init,
  // US:12846-12853) and the event queue runs.  Then one timer step for every 100 ms since the previous step,
  // with no limit on the steps caught up (the CLU tick_timers has none, 5.15.24 N:143923); `feed` (may be
  // nullptr) runs before every step so a long catch-up keeps the task watchdog fed.  The timers are stamped
  // when om.lua starts (with the clock of set_host) and stay blocked until the init confirmation, which then
  // catches up the whole time from the stamp, like lua_timer_unblock in lClientClass_OnInitConfirmation
  // (dump:275420).  Without a host clock the first unblocked call only stores the time.  During the catch-up
  // the pace callback (set_pace) runs every pace period of host-clock time (D-31).  The event queue runs after
  // every step.  Returns the number of steps run (0 while blocked or unarmed).
  std::uint32_t advance(std::uint32_t now_ms, void (*feed)() = nullptr);

  // Runs the queued events now (the same as at the end of eval, poll_jobs and every advance step); for events the
  // host raised outside a Lua call.  Nothing while the queue is already running.
  void run_events();

private:
  // True when client entry `index` exists and is the client `was` (poll_clients after Lua code ran).
  bool same_client_at(int index, const Client &was) const;
  // True when the request/slice deadline or the evaluation budget of the running code has passed.
  static bool time_limit_passed(const Vm &vm);
  static void time_hook(lua_State *state, lua_Debug *debug);
  bool install_script_api();
  // Body of open() run inside lua_pcall (the Vm as light userdata at index 1): the CLU libraries, the Vm key in the
  // registry and the script API; a memory error there fails the open instead of a Lua panic (Z-515).  Pushes true
  // when the script API is installed.
  static int open_protected(lua_State *state);
  bool recycle();
  bool reopenable() const;
  static int stub_get(lua_State *state);
  static int stub_set(lua_State *state);
  static int stub_execute(lua_State *state);
  static int stub_add_event(lua_State *state);
  static int object_new(lua_State *state);
  bool take_module_pool(lua_State *state);
  // Queues event `event` of `slot` (lua_cmd_system_event): its internal observers and Lua handlers run when the
  // queue runs.  Without memory for the entry the event is dropped and counted (dropped_events()).
  void call_event(lua_State *state, int slot, int event, const EventArgs &args = {});
  // Queues an internal handler call (an internal event of a plugin object without a slot).
  void queue_internal(InternalHandler handler, void *ctx, const EventArgs &args);
  // Runs one queued entry: the observers and Lua handlers of an object event, or the internal handler.
  void dispatch_event(QueuedEvent &entry);
  void release_events();
  void ensure_jobs();
  void release_jobs();
  void spawn_fn(int ref, int sender_slot, const EventArgs &args);
  // Calls the HandlerFailHook with `sender_slot` (nothing without a hook or a sender).
  void note_handler_fail(int sender_slot, HandlerFail kind = HandlerFail::Error);
  // Counts the Lua error on top of `co` (a failed resume of a handler of `sender_slot` at `site`) and queues its text
  // for take_lua_error(); nothing for an error raised by the slice limit (counted by end_slice).  Call before the
  // coroutine is freed.
  void note_lua_error(lua_State *co, int sender_slot, LuaErrorSite site);
  // Resumes `job` with `nargs` arguments, marking its event sender as the running handler (remote-call failures
  // are linked to it).
  int resume_job(lua_State *co, int sender, int nargs);
  bool arm_slice();
  // Clears the req: run budget (deadline, clock, budget) so no later slice sees it as an outer limit.
  void disarm_req_budget();
  void end_slice(bool armed, lua_State *co, int status, bool report);
  // Runs `fn(ctx)` on state_ as one protected host step under the time hook and the slice deadline; the previous
  // hook of state_ is restored after it.  False (and counted in host_step_errors) on a Lua error; false without a
  // state (not counted).
  bool host_step(lua_CFunction fn, void *ctx);
  // One timer step of the registered ticks, each as a host step (advance()).
  void run_tick_steps();
  // Host step bodies (light userdata argument = their context record, see host_step.cpp).
  static int tick_step(lua_State *state);
  static int report_step(lua_State *state);
  static int internal_event_step(lua_State *state);
  static int observers_step(lua_State *state);
  static int load_main_step(lua_State *state);
  static int load_emergency_step(lua_State *state);
  // Runs a load step body under lua_pcall on state_ (no hook needed: compiling runs no Lua code): the load status
  // with the chunk or the message on the stack, or LUA_ERRMEM with load_error() "not enough memory" and nothing
  // pushed when the step itself failed.
  int protected_load(lua_CFunction fn, LoadStep &step);
  void note_yield(std::uint8_t kind, std::uint32_t ready_at, std::uint32_t session, int slot);
  bool collect_chunk(lua_State *co, int status, char *out, std::size_t cap, ReqReply &reply);
  int alloc_job();
  void free_job(int index);
  void note_job_end(bool is_main, int status, lua_State *co);
  // True when parked job `index` may be resumed at `now_ms` (poll_jobs, jobs_ set).
  bool job_due(int index, std::uint32_t now_ms) const;
  // Resumes due job `index` for one slice and records its new park or its end (poll_jobs).
  void resume_parked_job(int index);
  // Moves the chunk on the top of state_ into a new main job and resumes it until its first yield; true when it
  // yielded (started), false on an error or a return (the Lua text in load_error()).
  bool start_main_job(bool emergency);
  // Reads `file` through the module-file hooks and compiles it as "@<file>" (mode as luaL_loadbufferx) on top of
  // `state`: LUA_OK with the chunk, or an error status with the message; LUA_ERRFILE "cannot open <file>" when the
  // panel cannot read it (A-entry text, the CLU appends strerror).
  int load_clu_file(lua_State *state, const char *file, const char *mode);
  // Starts a state for a new start (recycle) and resets the start flags; false when no state can be opened.
  bool begin_start();
  // Arms / disarms the load budget shared by load_main and load_emergency (D-10).
  void begin_load_budget(std::uint32_t (*now_ms)(), std::uint32_t budget_ms, void (*feed)());
  void end_load_budget();
  // Runs the OnInit step of advance() when it is due (see advance()).
  void run_on_init(std::uint32_t now_ms);
  // True when the queue of finished req: answers has room for one more.
  bool done_slot_free() const;
  void finish_req(int index, int status);
  ReqReply run_req_chunk(const char *chunk, std::size_t chunk_len, std::uint32_t session, char *out, std::size_t cap);
  bool slot_in_range(int slot) const;
  FeatureCell *cell_at(int slot, int index);
  static int system_init(lua_State *state);
  static int system_loop(lua_State *state);
  static int system_loop_cont(lua_State *state, int status, lua_KContext ctx);
  static int system_wait(lua_State *state);
  static int system_wait_cont(lua_State *state, int status, lua_KContext ctx);
  static int system_client_register(lua_State *state);
  static int system_client_destroy(lua_State *state);
  static int system_mqtt_register(lua_State *state);
  static int system_mqtt_destroy(lua_State *state);
  static int system_fetch_values(lua_State *state);
  static int open_system_lib(lua_State *state);
  static int open_object_lib(lua_State *state);
  static int file_searcher(lua_State *state);
  static int lua_loadfile(lua_State *state);
  static int lua_dofile(lua_State *state);
  static int dofile_cont(lua_State *state, int status, lua_KContext ctx);
  static int co_isyieldable(lua_State *state);
  static int co_running(lua_State *state);
  static void unblock_timers(lua_State *state, void *ctx, const EventArgs &args);
  // True when `state` is the coroutine of the main job (the CLU main thread).
  bool is_main_thread(lua_State *state) const;
  bool load_module_file(lua_State *state, const char *name, const char *filename);
  void restart_pace();

  // Longest req: body: the CLU receive buffer (UDPS_MAX_MESSAGE_SIZE = 2047, Udp_Task,
  // useful-asm.txt 0xc9586) bounds it; the CLU itself has no other limit.
  static constexpr std::size_t kMaxBody = 2047;
  // F-02: maxObjects = 400. Mniejszy limit urywa om.lua prawdziwego projektu.
  static constexpr int kMaxStubs = 400;
  // Indeks 35 to LastMeasurementSendTime w XML CLU.
  static constexpr int kFeatCap = 36;

  // One object of the script.  Fields ordered by size with the shortest types that hold their range (operator
  // 2026-10-13): 52 B on the panel instead of 64 B with int fields.
  struct StubSlot
  {
    FeatureCell *feat = nullptr;
    EventList *events = nullptr;
    // Pointer to the Lua full-userdata block for this slot (set in object_new); used as the
    // sender light userdata so that tostring(sender) == tostring(global_object) (F-72).
    void *lua_addr = nullptr;
    // Class plugin serving this object: the one of class_id or the one its variant chose in
    // OBJECT:new (register_variant).  nullptr for an unknown class.
    const ClassPlugin *plugin = nullptr;
    // RemoteClu / CLU: IP address.  Module (2) and its elements (DIN, DOUT): the module SN.
    std::uint32_t address = 0;
    // Size of the feature block (cells and texts) for release_object_block().
    std::uint16_t feat_bytes = 0;
    char name[24] = {};
    // Lua class: the low byte of the OBJECT:new class argument (clu_env::index_byte).
    std::uint8_t class_id = 0;
    // Feature cells of the object, at most kFeatCap.
    std::uint8_t feat_cap = 0;
    bool io = false; // features from the XML, not a stub
    bool counting = false;
    // Module element: number within the class (fourth argument of OBJECT:new).
    std::uint8_t number = 0;
  };
  static_assert(kFeatCap <= UINT8_MAX, "feat_cap holds kFeatCap");

  static void init_slot_features(StubSlot &slot);
  static bool push_feature(lua_State *state, const FeatureCell &feat);

  lua_State *state_ = nullptr;
  lua_Alloc alloc_ = nullptr;
  void *alloc_ud_ = nullptr;
  std::uint32_t (*now_ms_)() = nullptr;
  std::uint32_t started_ms_ = 0;
  std::uint32_t budget_ms_ = 0;
  void (*feed_)() = nullptr;
  bool timed_out_ = false;
  bool scripts_loaded_ = false;
  bool emergency_ = false;
  std::uint32_t emergency_at_ = 0; // host clock when the emergency script started (l_local_clu_emergency stamp)
  bool panic_ = false;
  // The main job of the last start ended in a loop pass (main_ended()).
  bool main_ended_ = false;
  // Timers blocked until the init confirmation (lua_timer_unblock).
  bool timers_blocked_ = true;
  // OnInit timing of this state (shared core): SYSTEM.Init ran (l_system_init: a second call returns nil only), OnInit
  // and the init confirmation queued (on_lua_timer_init runs once per start), and the host clock at the start (the
  // panel's "boot" of a start, A-1): OnInit is due 100 ms later.
  clu_object::OnInitGate on_init_;
  // True once on_init_ holds the start time (host clock at the start, else the first advance()).
  bool start_stamped_ = false;
  // Set by open(): a closed state may be opened again by a load (allocator kept).
  bool was_opened_ = false;
  int object_count_ = 0;
  int stub_count_ = 0;
  int stub_uses_ = 0;
  char load_diag_[48] = {};
  // openClu buffer of the Lua error text kept for load_error(); a longer message is cut.
  static constexpr std::size_t kLoadErrorCap = 256;
  char load_error_[kLoadErrorCap] = {};
  void note_load_error(lua_State *state);
  // Slot table of slot_capacity_ entries: one chunk from the first open(), grown by kSlotChunk while OBJECT:new needs
  // more (grow_slots), at most object_slots_; kept across loads, freed by the destructor.
  static constexpr int kSlotChunk = 16;
  StubSlot *stubs_ = nullptr;
  int slot_capacity_ = 0;
  int object_slots_ = kMaxStubs;
  bool grow_slots();
  // True when OBJECT:new may take slot object_count_ (grows the table; see script_load.cpp).
  bool next_slot_ready(lua_State *state);
  SlotOverflow slot_overflow_{};
  // Records one OBJECT:new refused for a full slot table (the name from its last string argument).
  void note_slot_overflow(lua_State *state);
  char chunk_[kMaxBody + 8] = {};
  char firmware_[24] = {};
  std::uint32_t (*uptime_s_)() = nullptr;
  std::int64_t (*epoch_)() = nullptr;
  std::uint32_t (*clock_ms_)() = nullptr;
  void (*sleep_ms_)(std::uint32_t) = nullptr;
  void (*set_unix_)(std::int64_t) = nullptr;
  char ntp_server_[kNtpServerMax + 1] = {};
  std::uint32_t time_zone_ = 0;
  bool (*store_time_)(const char *, std::int64_t) = nullptr;
  std::uint32_t wait_cap_ms_ = 2000;
  bool wait_shortened_ = false;
  int dropped_events_ = 0;
  int events_no_memory_ = 0;
  HandlerFailHook handler_fail_hook_ = nullptr;
  // Sender slot of the event handler being resumed, -1 outside one.
  int running_sender_ = -1;
  std::uint32_t slice_ms_ = 2000;
  std::uint32_t slice_timeouts_ = 0;
  char slice_detail_[96] = {};
  std::uint32_t host_step_errors_ = 0;
  char host_step_detail_[96] = {};
  // Runtime errors of event handlers and resumed coroutines (Z-880): total since open() and the queue for the host.
  std::uint32_t lua_errors_ = 0;
  LuaError lua_error_queue_[kLuaErrorQueue] = {};
  std::uint8_t lua_errors_queued_ = 0;
  std::uint32_t lua_errors_unqueued_ = 0;
  remote_call::Sessions remote_sessions_;
  std::uint32_t req_deadline_ = 0;
  // Last id given to a req: job (ReqReply::job); wraps, skipping 0.
  std::uint32_t last_req_job_ = 0;
  std::uint8_t park_kind_ = 0;
  std::uint32_t park_ready_ = 0;
  std::uint32_t park_session_ = 0;
  int park_slot_ = -1;
  JobPool *jobs_ = nullptr;
  int max_jobs_ = 256;
  int answer_slots_ = 4;
  // Coroutine of the main job (main.lua or the emergency script), nullptr without one.
  lua_State *main_co_ = nullptr;
  bool (*remote_send_)(std::uint32_t ip, std::uint32_t session, const char *body, void *ud) = nullptr;
  void *remote_ud_ = nullptr;
  bool (*module_known_)(std::uint32_t sn, std::uint32_t hw, void *ud) = nullptr;
  void *module_ud_ = nullptr;
  ModuleFileSize module_file_size_ = nullptr;
  ModuleFileRead module_file_read_ = nullptr;
  void *module_file_ud_ = nullptr;
  void (*pace_)() = nullptr;
  std::uint32_t pace_ms_ = 0;
  std::uint32_t pace_last_ = 0;
  int missing_modules_ = 0;
  // OBJECT:new answered nil because a class pool (ClassPlugin::reserve) was full, in this load.
  int pool_full_ = 0;
  // Peaks since the Vm was made; close() keeps them (object_peak(), jobs_peak()).
  int object_peak_ = 0;
  int jobs_peak_ = 0;
  // Objects of OBJECT:new(2, ...) per module pool in this load (clu_env::ModulePool, F-91).
  int module_pool_used_[clu_env::kModulePools] = {};

  telnetlog::Queue *telnet_queue_ = nullptr;
  void (*console_)(const char *) = nullptr;
  bool (*clu_log_enabled_)() = nullptr;
  bool (*clu_log_append_)(const char *, std::size_t) = nullptr;
  bool (*clu_log_push_)(lua_State *) = nullptr;
  bool (*config_exists_)(void *) = nullptr;
  void (*bad_main_)(void *) = nullptr;
  void *config_ud_ = nullptr;

  // Event queue (lua_cmd_system_event): a ring of entries in the Lua allocator, grown on demand (clu_engine_core).
  EventRing<QueuedEvent> events_;
  // True while run_events() runs the queue: events raised meanwhile are appended and run in the same pass.
  bool events_running_ = false;
  std::uint16_t events_per_pass_ = 0;
  std::uint32_t event_pass_ms_ = 0;
  std::uint16_t event_pass_limits_ = 0;
  std::int8_t telnet_level_ = 0;
  std::int8_t telnet_dev_level_ = 0;

  void release_features();

  // Report under construction; its block is kept between reports (grows only).
  TextBuilder report_;
  lua_Alloc report_alloc_ = nullptr;
  void *report_alloc_ud_ = nullptr;
  // Unbounded like the CLU until the host sets the panel bound.
  std::size_t client_report_max_ = SIZE_MAX;
  std::uint32_t client_reports_too_long_ = 0;

  // Client table in blocks of the report allocator (PSRAM in firmware), grown on demand (clu_engine_core); each
  // client's `list` is the registry reference of its value table.
  ClientTable clients_;
  // A pass ended: its client collection waits for the next poll_clients(), after the caller sent the reports (Z-898).
  bool client_collect_due_ = false;
  std::uint32_t client_reports_cloud_ = 0;
  // Client poll ticks marked by the CLU object and not yet handled by poll_clients().
  std::uint32_t client_polls_due_ = 0;
  bool tick_armed_ = false;
  std::uint32_t tick_at_ = 0;

  friend int self_slot(lua_State *state);
  friend int object_slot(lua_State *state, int index);
  friend int slot_class(lua_State *state, int slot);
  friend bool control_object(lua_State *state, int slot, float value);
  friend bool module_object_sn(lua_State *state, int index, std::uint32_t &sn);
  friend bool module_object_hw(lua_State *state, int index, std::uint8_t &hw);
  friend void set_slot_number(lua_State *state, int slot, std::uint8_t number);
  friend std::uint8_t slot_number(lua_State *state, int slot);
  friend int find_module_element(lua_State *state, int class_id, std::uint32_t sn, std::uint8_t number);
  friend bool read_int_feature(lua_State *state, int slot, int index, std::int64_t &value);
  friend bool read_float_feature(lua_State *state, int slot, int index, double &value);
  friend bool read_str_feature(lua_State *state, int slot, int index, char *out, std::size_t cap);
  friend bool write_int_feature(lua_State *state, int slot, int index, std::int64_t value);
  friend bool write_float_feature(lua_State *state, int slot, int index, double value);
  friend bool write_str_feature(lua_State *state, int slot, int index, const char *text);
  friend void set_slot_counting(lua_State *state, int slot, bool counting);
  friend bool slot_counting(lua_State *state, int slot);
  friend int collect_class_slots(lua_State *state, int class_id, int *out, int cap);
  friend void raise_event(lua_State *state, int slot, int event);
  friend void raise_event_with_int(lua_State *state, int slot, int event, std::int64_t value);
  friend void raise_event_with_number(lua_State *state, int slot, int event, double value);
  friend std::uint32_t issue_remote_session(lua_State *state);
  friend bool dispatch_remote(lua_State *state, std::uint32_t ip, std::uint32_t session, const char *body);
  friend void note_remote_failed(lua_State *state);
  friend void park_remote(lua_State *state, std::uint32_t session, int slot, std::uint32_t deadline_ms);
  friend void park_poll(lua_State *state, int slot);
  friend bool has_event_handler(lua_State *state, int slot, int event);
  friend const char *remote_reply(lua_State *state, std::uint32_t session);
  friend void release_remote_reply(lua_State *state, std::uint32_t session);
  friend void set_slot_address(lua_State *state, int slot, std::uint32_t address);
  friend std::uint32_t slot_address(lua_State *state, int slot);
  friend const char *slot_name(lua_State *state, int slot);
  friend bool ask_module(lua_State *state, std::uint32_t sn, std::uint32_t hw);
  friend void note_missing_module(lua_State *state);
  friend std::uint32_t host_now(lua_State *state);
  friend bool host_local_time(lua_State *state, std::tm &out, std::int64_t *epoch_out);
  friend bool host_clock(lua_State *state, std::int64_t &epoch, std::uint32_t &uptime_s);
  friend void note_client_poll(lua_State *state);
  friend void apply_unix_time(lua_State *state, std::int64_t unix_s);
  friend bool store_time_config(lua_State *state, const char *ntp_server, std::int64_t time_zone);
  friend void set_telnet_level(lua_State *state, std::int8_t level);
  friend void set_telnet_dev_level(lua_State *state, std::int8_t level);
  friend bool clu_log_enabled(lua_State *state);
  friend bool clu_log_append(lua_State *state, const char *text, std::size_t n);
  friend bool clu_log_push(lua_State *state);
  friend void queue_internal_event(lua_State *state, InternalHandler handler, void *ctx, const EventArgs &args);
  friend bool can_yield(lua_State *state);

  // Frees the client table and the report blocks and unreferences the value tables.
  void release_clients();
  // Unreferences the value table of client `index` and removes it.
  void drop_client(int index);
  // Keeps a client of `key` with the report in `report_` and a reference to the table at `table`.
  bool remember_client(lua_State *state, int table, const ClientKey &key);
  // Builds the first report from the list at `list`, pushes it and keeps the client (a Lua error when it fails).
  bool register_client(lua_State *state, int list, const ClientKey &key);
  // Hands a changed report out (UDP) or counts it (MQTT); returns the new count of `out`.
  int hand_out_report(const Client &slot, ClientReport *out, int ready);
  // Builds the report of the list at `table` with `id` into `report_`.
  bool report_of(lua_State *state, int table, std::uint32_t id);
  // Pushes the value of one report entry.
  static void push_report_value(lua_State *state, int item);
};

} // namespace grenton::runtime
