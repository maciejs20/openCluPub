#pragma once

// Facts and small decisions of the CLU Lua environment (compliance section 3.4), kept apart from the Vm so
// they are tested natively: the predefined global `ff`, the event vector check of add_event, the module
// search path of `require` and the mapping of its file names onto the panel volumes, the cap of
// SYSTEM.Wait outside a coroutine, the pacing of the Lua hook and the module pools of OBJECT:new(2, ...).
// Pure functions without state; callable from any task (the Vm calls them on the grenton task).

#include <cstddef>
#include <cstdint>

namespace grenton::runtime::clu_env
{

// Global `ff` = 255, set before the libraries open (_lua_predefine_constants, dump:445403, F-90).
constexpr const char *kFfName = "ff";
constexpr std::int64_t kFfValue = 255;

// Event vectors per object (L_BASE_EVENTS_COUNT: lBaseClass_AddEventHandler `CMP R4,#16`, dump:271466,
// 0x970fe) and callbacks per vector (L_BASE_REFS_FOR_EVENT, `CMP.W R8,#6`, 0x9713e).
constexpr int kEventVectors = 16;
constexpr int kRefsPerEvent = 6;

// add_event vector: the CLU keeps the low byte of the integer (`uint_8 vector`, dump:271466) and answers
// nil for a byte >= kEventVectors.  Returns false for such a vector; `vector` gets the byte either way.
bool event_vector(std::int64_t raw, std::uint8_t &vector);

// Low byte of a Lua integer, the way the CLU reads a class number (`char c = luaL_checkinteger`, 5.15.24
// N:110043) and a feature or method index (`(uint8)luaL_checkinteger`, lBaseClass_Get/Set/Execute
// dump:271567-271772): 262 -> 6, 257 -> 1, -1 -> 255 (Z-209, N-2).
std::uint8_t index_byte(std::int64_t raw);

// package.path of the CLU (LUA_PATH_DEFAULT, dump:40115, 0x26710) with the panel's volume m: searched
// after a: (D-29).  The CLU path has no m: entries.
constexpr const char *kCluLuaPath = "a:\\?.lua;a:\\?/init.lua;a:\\?.lua;a:\\?/init.lua;./?.lua;./?/init.lua";
constexpr const char *kPanelLuaPath =
    "a:\\?.lua;a:\\?/init.lua;a:\\?.lua;a:\\?/init.lua;m:\\?.lua;m:\\?/init.lua;./?.lua;./?/init.lua";
// package.cpath of the CLU (LUA_CPATH_DEFAULT, dump:40145); the C searchers never find a file on either.
constexpr const char *kCluLuaCPath = "a:\\?.so;a:\\loadall.so;./?.so";

// Files Lua_Task and LuaRunEmergency of the CLU run (Lua_Execute("a:\\main.lua"), N:180729; "a:\\emergncy.lua",
// N:180770); the chunk names are "@" and these names.
constexpr const char *kMainFile = "a:\\main.lua";
constexpr const char *kEmergencyFile = "a:\\emergncy.lua";

// Volume of a module file on the panel.
enum class Volume : std::uint8_t
{
  A = 0,
  M = 1,
};

// Maps a file name built from the path ("a:\\name.lua", "m:\\name.lua") onto a panel volume and the name
// the file store keeps (upper case, as the TFTP store saves it).  False for any other volume ("./x.lua"),
// an empty name, a name with a directory ('/' or '\\' after the volume) or a name that does not fit `cap`.
bool module_file(const char *path, Volume &volume, char *name, std::size_t cap);

// Plan of SYSTEM.Wait outside a coroutine: the time to block and whether it was cut to the cap (D-30).
struct WaitPlan
{
  std::uint32_t sleep_ms = 0;
  bool shortened = false;
};

// timeout_ms is the signed low 32 bits of the argument (dump:377354); a negative one returns at once.
WaitPlan plan_wait(std::int32_t timeout_ms, std::uint32_t cap_ms);

// Lua heap size (LUA_GCCOUNT, KB) above which SYSTEM:Loop runs a full collection (l_system_loop dump 377478-377493
// `MOVW #2201` / `BLT`, ann:156272 `0x898 < n`).
constexpr int kGcTriggerKb = 2200;

// True when SYSTEM:Loop collects: the heap is more than kGcTriggerKb KB (Z-847).
bool gc_due(int heap_kb);

// True when the Lua hook has to hand the task back (feed the watchdog, yield one tick): at least
// `period_ms` passed since the last time it did (D-31).  Wrap-around safe; period 0 = never.
bool pace_due(std::uint32_t now_ms, std::uint32_t last_ms, std::uint32_t period_ms);

// Life of the CLU session of a remote call `CLUx:execute(0, body)` in ms (5.15.24 UDPs_SendReq FUN_000c382e
// N:145179, UDPs_SessionRefresh_unsafe FUN_000c3c2e N:145458, build/audit-3.1-protocol.md row 2): the session
// counter starts at 0 when the body contains ":get(" or "getVar(", else at 40; every 10 ms UDP timer tick adds 1
// and the session is killed above 40.  So 410 ms for a read, 10 ms for any other call.  nullptr = other call.
std::uint32_t remote_session_ms(const char *body);

// Pool a module object takes on the CLU (lBaseClass_createModule, dump:270213): a 1-Wire module
// (hardware type 0xFF), a DALI gear (0x28) or a TF-Bus module (any other type).
enum class ModulePool : std::uint8_t
{
  TfBus = 0,
  OneWire = 1,
  DaliGear = 2,
};
constexpr int kModulePools = 3;

// Pool of the hardware type argument (argument 4 of OBJECT:new(2, ...), compared as a 64-bit integer).
ModulePool module_pool(std::uint64_t hw_type);

// Slots of a pool: TFB_MODULES_COUNT 66 (TFBus_CreateModule `CMP.W R9,#66`, 0xbb14e), OWR_MODULES_COUNT
// 160 (one_wire_find_first_free, 0xc31f4), DALI_OBJECT_NR 128 (dali_gear_find_free_slot, 0x960a6).  None
// of them checks whether the module is on the bus; a full pool makes OBJECT:new return nil (F-91).
int pool_capacity(ModulePool pool);

// Diagnostic of a successful load for the dashboard (Polish): "zaślepki N" for objects without a panel
// plugin (D-18), "moduły spoza listy M" for module objects whose module is not on the panel's module list,
// both as "zaślepki N, spoza listy M" (at most 30 bytes for N <= 400, M <= 354, so the status still fits its
// "; Wait skrócone" suffix), "" when there is neither.  Cut to `cap`.
void format_load_diag(char *out, std::size_t cap, int stubs, int missing_modules);

// Deadline `span_ms` after `now_ms` on the wrapping 32-bit millisecond clock; 0 means "no deadline" to the time hook,
// so a sum of exactly 0 gives 1.
std::uint32_t deadline_after(std::uint32_t now_ms, std::uint32_t span_ms);

} // namespace grenton::runtime::clu_env
