#pragma once

// Program of the static engine (LITE variant, docs/architektura.md "LITE variant", A-100): what the parsers of
// om.lua (om_parser.h) and main.lua (main_parser.h) read from an Object Manager project, as plain data for the
// executor (lib/clu/clu_static_engine): the declared objects and user variables (names block), and the action pool:
// per object and event index four action slots (a null reference when empty), the packed action records they point
// to, the load list (top-level statements om.lua runs while it is required), the string buffers of the user
// variables and the anomaly list (every line the static grammar does not run).
//
// Memory (operator 2026-10-19, docs/architektura.md "LITE variant", RAM layout): nothing here allocates.  The
// executor sizes every table from counting passes over the same files: the names block from count_names()
// (name_scan.h), the action pool exactly from a first parse with `fill` false (pool_sizes()), then fills both in a
// second parse after prepare_fill().  A full table is an anomaly (TableFull), never an overflow.
// Threads: one parser fills one Program; afterwards only the executor's task reads it and changes the values of the
// user variables (Variable) and nothing else.

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace grenton::static_script
{

// Longest object name kept: the Lua engine's Vm keeps 23 characters of an object name (tree_names::kSymbolMax);
// a longer declaration is the NameTooLong anomaly.
constexpr std::size_t kObjectNameMax = 23;
// Longest event function name kept (`EventsFor_` + a 23-character object name + `_` + event number fits).
constexpr std::size_t kFunctionNameMax = 47;
// Longest user variable name kept: the Storage key limit of the CLU (storage_store.h kKeyMax, Storage_AddKey), so
// every variable can be registered; a longer declaration is the NameTooLong anomaly.
constexpr std::size_t kVariableNameMax = 100;
// Most arguments of one execute after its method index: a limit of the static engine (A-100), not of the CLU; the
// production project uses at most 2 (`LED3542:execute(1, 10800000, 1000)`).  More is the Unsupported anomaly.
constexpr std::size_t kMaxArgs = 4;
// Action slots of one event of one object (operator 2026-10-19): the first three actions of a body take one slot
// each, the fourth slot holds the fourth action and every further one as a run of records (each but the last marked
// `more`), so a body of any length (OnInit) keeps its CLU order.
constexpr std::uint8_t kSlotsPerEvent = 4;
// Event vectors of an object: add_event keeps no index of 16 or more (lBaseClass_AddEventHandler, F-90:
// 0x970fe `CMP R4,#16`).
constexpr std::uint8_t kEventVectors = 16;
// Longest checkAlive() answer kept from main.lua (8 hex digits, line 2 of config.txt, docs/grenton.md F-39).
constexpr std::size_t kCheckAliveMax = 15;
// "No index" in an object, variable or slot reference; also the empty slot.
constexpr std::uint16_t kNone = 0xFFFF;
// Most bytes of the records (a slot reference is 2 bytes and kNone marks the empty slot).
constexpr std::uint32_t kRecordBytesMax = 0xFFFE;

// Object classes of OBJECT:new with a fixed meaning (docs/grenton.md F-36): 0 this CLU, 1 another CLU, 2 a module,
// 44 the Storage object STO99999.
constexpr std::uint8_t kCluClass = 0;
constexpr std::uint8_t kRemoteCluClass = 1;
constexpr std::uint8_t kModuleClass = 2;
constexpr std::uint8_t kStorageClass = 44;
// Event index of OnInit on the CLU object: the CLU_ZWAVE_2 event table lists {0, "OnInit"}
// (lib/clu/clu_xml_tables/src/clu_ZWAVE_2_ft00000003_fv203_ht00000013_hv00000001.h).
constexpr std::uint8_t kOnInitEvent = 0;

// What an OBJECT:new declaration made.
enum class ObjectKind : std::uint8_t
{
  Clu,       // OBJECT:new(0, <ip>, "<name>"): this CLU
  RemoteClu, // OBJECT:new(1, <ip>, "<name>"): another CLU, target of `execute(0, "<lua>")`
  Module,    // mm_<SN> = OBJECT:new(2, <sn>, <hw type>, "<sn hex>")
  Element,   // OBJECT:new(<class>, mm_<SN>, <index>, "<name>"): an IO element of a module
  Storage,   // OBJECT:new(44, "STO99999")
  Virtual,   // OBJECT:new(<class>, "<name>") of any other class (A-103: not run, every use is an anomaly)
};

// One declared object.
struct Object
{
  char name[kObjectNameMax + 1] = {};
  // Clu / RemoteClu: IP address as OM writes it (0xC0000266 = 192.0.2.102); Module: serial number.
  std::uint32_t address = 0;
  // Module: hardware type (third argument), the Lua integer value (0x014800030001 stays whole: 64-bit lua_Integer,
  // docs/grenton-pomiary.md P-10).
  std::uint64_t hw_type = 0;
  std::uint16_t module = kNone; // Element: index of its module object in Tables::objects
  std::uint8_t cls = 0;         // first argument of OBJECT:new
  std::uint8_t index = 0;       // Element: number within its class on the module (third argument)
  ObjectKind kind = ObjectKind::Virtual;
  // Event vectors with slots: kSlotsPerEvent * events references from Tables::refs[slots] (highest bound event + 1;
  // 0 = no binding, no reference).  Kept from the counting parse into the fill parse.
  std::uint8_t events = 0;
  std::uint16_t slots = kNone;
  // Event indexes bound in this parse (one body per object and event, P-44).
  std::uint16_t bound = 0;
  std::uint16_t line = 0; // om.lua line of the declaration (65535 for any line above)
};

// Kind of one value: a literal, the result of a call, or (only as an action argument) a reference resolved when the
// action runs.
enum class ArgKind : std::uint8_t
{
  Nil,
  Boolean, // integer 0 or 1
  Integer, // a Lua 5.3 integer (64 bits; a decimal numeral above that range is a Float, as in Lua)
  Float,   // a float (double, docs/grenton.md D-02)
  String,  // text
  Get,     // `OBJ:get(feature)`: object, feature
  Var,     // `getVar("x")` or the bare name of a declared user variable: object = variable index
  Remote,  // `CLUr:execute(m, "<lua>")`: object = the RemoteClu, feature = m, text = the body sent verbatim
  Global,  // `getVar("x")` or the bare name of a global om.lua does not declare (P-46): text = the name, read at run
           // time (nil until a setVar creates it, like `_G[name]`)
  Expr,    // an arithmetic expression (P-47, Z-740 (5)): feature = its item count; object = its first item, in the
           // ExprItems of a parsed action or req: body, or the record offset of that item in a decoded action
           // (read the items with expr_item(); `text` then views their record bytes)
  Op,      // an operator item of an expression: feature = ExprOp
};

// Operators of an expression item (Lua 5.3 arithmetic, lvm.c OP_ADD .. OP_DIV, OP_UNM).
enum class ExprOp : std::uint8_t
{
  Add,
  Sub,
  Mul,
  Div,
  Neg, // unary minus
};

// Deepest operand stack of one expression: a limit of the static engine (A-100, P-47), not of the CLU; an
// expression Object Manager writes from a compound setter (`getVar("x")+5`, `OBJ:get(n)*2`) needs 2.  Deeper is the
// Unsupported anomaly.
constexpr std::uint8_t kExprDepthMax = 4;
// Most expression items (operands and operators) of one action or one req: body, shared by its expressions: a limit
// of the static engine (A-100, P-47).  More is the Unsupported anomaly.
constexpr std::uint8_t kExprItemsMax = 16;

// A value of the static engine: a literal, a reference of an action argument (Get, Var, Remote, Expr), an operator
// item of an expression (Op) or the result of an object call (never a reference).  A String views text in the
// action pool, a req: body or the host's text.
struct Value
{
  ArgKind kind = ArgKind::Nil;
  std::uint8_t feature = 0;     // Get: feature index; Remote: method index
  std::uint16_t object = kNone; // Get, Remote: object index; Var: variable index
  std::int64_t integer = 0;     // Boolean (0 or 1), Integer
  double number = 0.0;          // Float
  std::string_view text;        // String, Remote
};

// The expression items of one action or one req: body while it is parsed, in evaluation order (reverse Polish: an
// operand pushes its value, an operator replaces the top one or two values by its result, so the operands come in
// the order Lua evaluates them and every operator where Lua applies it).
struct ExprItems
{
  Value item[kExprItemsMax];
  std::uint8_t count = 0;
};

// Kind of one action.
enum class ActionKind : std::uint8_t
{
  Execute,       // OBJ:execute(index, args...)
  Set,           // OBJ:set(feature, arg): one argument
  RemoteExecute, // CLUn:execute(index, "<lua>") on a RemoteClu: one String argument, the text sent verbatim
  SetVar,        // setVar("x", arg): the OM helper with the conversion of _type (target = variable)
  Assign,        // top-level `x = <literal>` of a user variable declaration (target = variable; no conversion)
  SetGlobal,     // setVar("x", arg) of a name om.lua does not declare (P-46): args[0] the name (String), args[1] the
                 // value; the OM helper creates the global (`_G[name] = value`)
};

// One action, as decode_action() reads it from its record.
struct Action
{
  ActionKind kind = ActionKind::Execute;
  std::uint8_t index = 0; // method index of execute, feature index of set
  std::uint8_t argc = 0;
  std::uint16_t target = kNone; // object, or variable for SetVar / Assign
  Value args[kMaxArgs];
};

// `_type["x"]` of a user variable (the OM type names of configurations/i.java ParamTypes; Z-740): the setVar helper
// converts with tostring for "string", tonumber for "number", toboolean for "boolean", and stores any other value
// unchanged; it also sets the global `t` to the type text (var_type_name()).  A `_type` entry with another text is the
// Unsupported anomaly.
enum class VarType : std::uint8_t
{
  None, // no _type entry
  String,
  Number,
  Boolean,
  TimeStamp, // "time_stamp"
  Table,     // "table"
  Other,     // "other"
};

// The OM type text of `type` ("" for None).
std::string_view var_type_name(VarType type);
// The VarType of an OM type text; false for a text that is no OM type.
bool var_type_of(std::string_view text, VarType &out);

// One user variable (a global of om.lua the static engine keeps): name, type and current value.  A String value
// lives in its own buffer of text_cap bytes: in Tables::var_text from the load, or in `heap` once a longer value grew
// it (operator 2026-10-19, P-45: 64 B steps up to the board's static_text_max, never shrunk; a longer value is cut and
// counted).
struct Variable
{
  std::uint16_t name = 0; // offset of the NUL-terminated name in Tables::names
  std::uint8_t name_len = 0;
  VarType type = VarType::None;
  ArgKind kind = ArgKind::Nil; // Nil, Boolean, Integer, Float or String
  std::uint16_t text = kNone;  // offset of the string buffer in Tables::var_text (kNone: never a string)
  std::uint16_t text_cap = 0;  // counting parse: longest string literal + 1; fill parse: buffer bytes
  std::uint16_t text_len = 0;
  std::uint16_t line = 0;   // om.lua line of the declaration
  std::int64_t integer = 0; // Boolean (0 or 1), Integer
  double number = 0.0;      // Float
  char *heap = nullptr;     // the grown buffer (the executor's block), nullptr while the text is in var_text
};

// Why a line is not run.
enum class AnomalyKind : std::uint8_t
{
  UserCall,      // call of a user.lua function (A-101), also `onInitScript(nil)`; in a req: body any global call
  Unsupported,   // a line outside the static grammar (if/local/for, table argument, expression, unknown method)
  LineTooLong,   // longer than the line buffer (`script_line_bytes`)
  TableFull,     // no room left in a table (objects, records past kRecordBytesMax, a file changed between passes)
  UnknownObject, // a name that is no declared object, or add_event of a function that is not the last one
  UserVariable,  // a global that is no declared user variable (getVar/setVar/bare name), or a value of no plain type
  VirtualObject, // OBJECT:new of a virtual class and every line using such an object (A-103)
  NameTooLong,   // object, function, variable or checkAlive name longer than kept
  Missing,       // main.lua ended without a line of its fixed shape (line 0)
  UserScript,    // user.lua has statements but is not run (A-101): one anomaly at the `require "user"` line
  MissingFile,   // a file main.lua requires (user.lua, om.lua) or main.lua itself is not in the store: the CLU's
                 // `require` (or the start) fails, so the project does not run (line of the require, 0 for main.lua)
  ModuleType,    // an element of a module the board's fixed module set does not run (A-105), or of an element class
                 // the static engine has no object for; every line using it is UnknownObject
};
constexpr std::size_t kAnomalyKinds = 12;

// File an anomaly belongs to.
enum class File : std::uint8_t
{
  Om,
  Main,
  User,
};

// One line that is not run.
struct Anomaly
{
  std::uint16_t line = 0; // 1-based (65535 for any line above; 0 = the whole file)
  AnomalyKind kind = AnomalyKind::Unsupported;
  File file = File::Om;
};

// The caller's tables (any pointer may be nullptr with capacity 0).  Names block: objects, vars, names.  Action
// pool: refs, load, records, var_text, anomalies.
struct Tables
{
  Object *objects = nullptr;
  std::uint16_t object_cap = 0;
  Variable *vars = nullptr;
  std::uint16_t var_cap = 0;
  char *names = nullptr; // NUL-terminated variable names, back to back
  std::uint16_t names_cap = 0;
  std::uint16_t *refs = nullptr; // event slots: record offset or kNone
  std::uint16_t ref_cap = 0;
  std::uint16_t *load = nullptr; // record offsets of the load list, in om.lua order
  std::uint16_t load_cap = 0;
  std::uint8_t *records = nullptr; // packed action records (action_record.cpp)
  std::uint16_t record_cap = 0;
  char *var_text = nullptr; // string buffers of the user variables
  std::uint16_t var_text_cap = 0;
  Anomaly *anomalies = nullptr;
  std::uint16_t anomaly_cap = 0;
};

// A parsed project: the caller's tables and how much of each is used.
struct Program
{
  Tables t{};
  // False: the counting parse (objects and variables are kept, every pool table only counted); true: the fill parse.
  bool fill = false;
  // Step of the string buffers of the user variables (tuning of the executor, app_config.h): a buffer is the longest
  // string literal om.lua stores into the variable with its NUL, rounded up to the step (P-45).
  std::uint16_t var_text_step = 0;
  // Largest string buffer of a user variable (board static_text_max; 0 = no bound).
  std::uint16_t var_text_max = 0;
  std::uint16_t objects = 0;
  std::uint16_t vars = 0;
  std::uint16_t names = 0; // bytes of Tables::names used
  std::uint32_t refs = 0;  // references the bindings need (counting) / of the objects laid out (fill)
  std::uint16_t loads = 0; // load list entries
  std::uint32_t record_bytes = 0;
  // Most record bytes at any time of the parse: a function body is written before its add_event decides whether it
  // stays, so a dropped body (none in OM output) needs its bytes while it is read.
  std::uint32_t record_peak = 0;
  std::uint32_t var_text = 0; // bytes of the variable string buffers
  std::uint16_t actions = 0;  // records
  std::uint16_t events = 0;   // bindings kept (object, event)
  std::uint16_t anomalies = 0;
  // Anomalies that did not fit in the list (counted in kind_counts all the same).
  std::uint16_t anomalies_dropped = 0;
  // Anomalies per AnomalyKind (saturating at 65535).
  std::uint16_t kind_counts[kAnomalyKinds] = {};
  // checkAlive() answer of main.lua ("" until read) and whether main.lua had its whole fixed shape.
  char check_alive[kCheckAliveMax + 1] = {};
  bool main_complete = false;
  // main.lua line of `require "user"` (0 = none): the line of the UserScript anomaly (note_user_script()).
  std::uint16_t user_line = 0;
  // note_user_script() already ran for this program (it reports at most once).
  bool user_noted = false;
  // main.lua read `require "om"` and `SYSTEM.Init()` (in its fixed order): om.lua is loaded and SYSTEM.Init runs.
  bool om_required = false;
  bool system_init = false;
  // om.lua defines the OM helpers by their exact text (om_boilerplate.cpp): getVar (a req: `getVar("x")` and the
  // Var arguments call it, Z-700), setVar (the SetVar actions) and toboolean (setVar of a "boolean" variable).
  bool get_var = false;
  bool set_var = false;
  bool to_boolean = false;
};

// Sizes of the action pool a counting parse needs (pool_sizes()).
struct PoolSizes
{
  std::uint16_t refs = 0;
  std::uint16_t loads = 0;
  std::uint16_t record_bytes = 0;
  std::uint16_t var_text = 0;
  std::uint16_t anomalies = 0; // every anomaly of the parse (the caller caps the list)
  bool fits = true;            // false when a total exceeds 65535 (the project is refused)
};

// Starts an empty program on the caller's tables (`t` by value: reset(p, p.t) keeps the tables); `fill` false.
void reset(Program &p, Tables t);
// Pool sizes of a finished counting parse (variable buffers rounded up to var_text_step, at most var_text_max).
PoolSizes pool_sizes(const Program &p);
// Lays out the fill parse on the pool tables of `t` (the names block of `p` stays): every object with events gets
// its slot references (all empty), every variable that may hold a string its buffer, the counters of the pool and
// the anomalies restart, `fill` true.  The caller parses the same files again; declarations keep their slots.
void prepare_fill(Program &p, const Tables &t);

// Adds one anomaly (the list keeps the first anomaly_cap; every one is counted in kind_counts).
void report(Program &p, File file, std::uint32_t line, AnomalyKind kind);

// Index of the object called `name`, or kNone.
std::uint16_t find_object(const Program &p, std::string_view name);
// Index of the user variable called `name`, or kNone.
std::uint16_t find_variable(const Program &p, std::string_view name);
// Name of variable `index` ("" outside the table).
std::string_view variable_name(const Program &p, std::uint16_t index);
// The variable may hold a string (no type, "string" or another type setVar stores unchanged).
bool may_hold_text(VarType type);

// Appends the record of `a` (counting: only its size) and returns its offset, or kNone when the records would pass
// kRecordBytesMax (TableFull).  `items` holds the items of its Expr arguments (nullptr: it has none).
std::uint16_t add_action(Program &p, const Action &a, const ExprItems *items = nullptr);
// Bytes the record of `a` takes (`items` as for add_action()).
std::size_t action_bytes(const Action &a, const ExprItems *items = nullptr);
// Reads the expression item at record offset `offset` of a filled program (an operand or an Op) and advances
// `offset` past it; false outside the records.
bool expr_item(const Program &p, std::uint16_t &offset, Value &out);
// Reads the record at `offset` of a filled program into `out` (Strings view the pool) and its `more` flag; false
// for an offset outside the records.  `next` is the offset after the record.
bool decode_action(const Program &p, std::uint16_t offset, Action &out, bool &more, std::uint16_t &next);
// Marks the record at `offset` as followed by another of the same slot (fill parse).
void set_more(Program &p, std::uint16_t offset, bool more);
// Reference of slot `k` of event `event` of object `object` (kNone: empty, no slots or out of range).
std::uint16_t slot_ref(const Program &p, std::uint16_t object, std::uint8_t event, std::uint8_t k);

// Position in the body of one event: the slot, and inside the run of the fourth slot the next record.
struct BodyPos
{
  std::uint8_t slot = 0;
  std::uint16_t offset = kNone;
};
// The next action of the body of (object, event) from `pos` (BodyPos{} = the first) into `out`; false at its end
// (an empty slot ends the body: slots fill in order).
bool next_action(const Program &p, std::uint16_t object, std::uint8_t event, BodyPos &pos, Action &out);
// Actions of the body of (object, event).
std::uint16_t body_length(const Program &p, std::uint16_t object, std::uint8_t event);

// Anomalies of one kind.
std::uint16_t count_of(const Program &p, AnomalyKind kind);

// Bytes of a string buffer that holds `need` bytes: rounded up to `step` (0: unrounded), at most `max` (0: no
// bound); the variable buffers of the load and their growth (P-45).
std::uint16_t text_buffer_bytes(std::size_t need, std::uint16_t step, std::uint16_t max);

// Line number as stored in a table entry (65535 for any line above).
std::uint16_t line16(std::uint32_t line);

// Short English id of an anomaly kind for the status JSON ("user_call", ..., "module_type"); "unsupported" for an
// out-of-range value.
const char *anomaly_kind_name(AnomalyKind kind);
// Short id of a file: "om", "main", "user".
const char *file_name(File file);

// Reports user.lua once main.lua was read (A-101, operator 2026-10-19): one UserScript anomaly at the
// `require "user"` line when user.lua has statements (user_script.h) and main.lua requires it; nothing for an empty
// user.lua, one with only comments, or a main.lua without `require "user"` (then no CLU runs it either).  A second
// call does nothing.
void note_user_script(Program &p, bool user_has_statements);

} // namespace grenton::static_script
