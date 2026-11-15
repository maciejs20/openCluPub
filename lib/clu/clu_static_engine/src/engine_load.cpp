// Project load of the static engine (static_engine.h): three passes over the files (the name count of om.lua, the
// counting parse, the fill parse, both parses in the CLU order main.lua, user.lua, om.lua) with the names block and
// the exactly sized action pool between them (operator 2026-10-19 RAM layout), the elements checked against the
// module families the board runs (A-105), the object state block sized from the parsed objects and seeded like the
// CLU's constructors, the load list run like om.lua's top level, and the run state of a new script (Vm::recycle of the
// Lua engine).

#include "static_engine.h"

#include "engine_cells.h"

#include <cstdio>
#include <cstring>
#include <new>

#include "clu_status.h"
#include "clu_ZWAVE_2_ft00000003_fv203_ht00000013_hv00000001.h"
#include "feature_tables.h"
#include "io8.h"
#include "main_parser.h"
#include "module_2_0_DIGITAL_INPUT_MINI_FM_fv01_02.h"
#include "module_2_0_IO_MODULE_DIN_8_fv02_02.h"
#include "module_one_wire_fv03_28.h"
#include "name_scan.h"
#include "om_parser.h"
#include "program_layout.h"
#include "storage_space.h"
#include "storage_store.h"
#include "typed_cells.h"
#include "user_script.h"

namespace grenton::static_engine
{
namespace
{

namespace xml_clu = grenton::gen::clu_ZWAVE_2_ft00000003_fv203_ht00000013_hv00000001;
namespace xml_io8 = grenton::gen::module_2_0_IO_MODULE_DIN_8_fv02_02;
namespace xml_mini = grenton::gen::module_2_0_DIGITAL_INPUT_MINI_FM_fv01_02;
namespace xml_ow = grenton::gen::module_one_wire_fv03_28;
namespace io8 = module_logic::io8;
namespace clu = grenton::runtime::clu_object;

// File names on volume a: as the file store keeps them.
constexpr const char *kMainFile = "MAIN.LUA";
constexpr const char *kUserFile = "USER.LUA";
constexpr const char *kOmFile = "OM.LUA";
// Flags of a feature cell: engine_cells.h.
using namespace cells;
// Class numbers of the element objects the static engine runs (the module XML tables).
constexpr int kSupplyClass = 12;
constexpr int kOneWireClass = 23;

// A module type the static engine runs, with the element classes of its XML (class, count).
struct ModuleTable
{
  const char *name;
  const grenton::gen::XmlModuleObject *objects;
  std::size_t count;
};
constexpr ModuleTable kModuleTables[] = {
    {xml_io8::kModuleName, xml_io8::kObjects, xml_io8::kObjectsCount},
    {xml_mini::kModuleName, xml_mini::kObjects, xml_mini::kObjectsCount},
    {xml_ow::kModuleName, xml_ow::kObjects, xml_ow::kObjectsCount},
};

// A feature table.
struct Table
{
  const grenton::gen::XmlFeature *features = nullptr;
  std::size_t count = 0;
};

// Rounds `n` up to the alignment of every block member (8 bytes: doubles and 64-bit fields).
constexpr std::size_t align8(std::size_t n)
{
  return (n + 7u) & ~static_cast<std::size_t>(7u);
}

// Number of cells of a table: its highest index + 1 (the CLU keeps one cell per property index).
std::uint8_t cells_of(const Table &t)
{
  int max_index = -1;
  for (std::size_t i = 0; i < t.count; ++i)
  {
    max_index = t.features[i].index > max_index ? t.features[i].index : max_index;
  }
  return static_cast<std::uint8_t>(max_index + 1);
}

// Text features of a table ("str" value type).
std::uint16_t texts_of(const Table &t)
{
  std::uint16_t n = 0;
  for (std::size_t i = 0; i < t.count; ++i)
  {
    n = static_cast<std::uint16_t>(n + (t.features[i].value_type != nullptr &&
                                        std::strcmp(t.features[i].value_type, "str") == 0));
  }
  return n;
}

// Feature table of an object kind (`hw` tells the supply tables of the two modules apart).
Table table_of(Kind kind, std::uint8_t hw)
{
  namespace t = module_logic::tables;
  switch (kind)
  {
  case Kind::Dout:
    return Table{t::kDoutFeatures, t::kDoutFeatureCount};
  case Kind::Din:
    return Table{t::kDinFeatures, t::kDinFeatureCount};
  case Kind::Supply:
    return hw == static_cast<std::uint8_t>(0x37) ? Table{t::kMiniVoltageFeatures, t::kMiniVoltageFeatureCount}
                                                 : Table{t::kIo8VoltageFeatures, t::kIo8VoltageFeatureCount};
  case Kind::OneWire:
    return Table{xml_ow::kFw0Obj0Features, xml_ow::kFw0Obj0FeaturesCount};
  case Kind::Module:
    return Table{t::kModuleFeatures, t::kModuleFeatureCount};
  case Kind::Clu:
    return Table{xml_clu::kFeatures, xml_clu::kFeaturesCount};
  case Kind::Storage:
    return Table{grenton::runtime::storage_space::kFeatures, 2};
  default:
    return Table{};
  }
}

// Engine kind of an element class.
Kind element_kind(int cls)
{
  switch (cls)
  {
  case io8::kDoutClass:
    return Kind::Dout;
  case io8::kDinClass:
    return Kind::Din;
  case kSupplyClass:
    return Kind::Supply;
  case kOneWireClass:
    return Kind::OneWire;
  default:
    return Kind::None;
  }
}

// True when module type `type` (a name the board compiles) has an element of class `cls` with number `index`.
bool element_in_module(const char *type, int cls, std::uint8_t index)
{
  for (const ModuleTable &m : kModuleTables)
  {
    if (std::strcmp(m.name, type) != 0)
    {
      continue;
    }
    for (std::size_t i = 0; i < m.count; ++i)
    {
      if (m.objects[i].class_id == cls && index < m.objects[i].count)
      {
        return true;
      }
    }
  }
  return false;
}

// Sink of a file read: hands one chunk to the parser `s`.
template <typename Parser> void feed_sink(void *s, std::string_view chunk)
{
  static_cast<Parser *>(s)->feed(chunk);
}

// The engine whose platform gives the Storage boxes their memory (the engine is one per firmware; every native test
// configures its own before use).
Engine *s_store_owner = nullptr;

// storage_store Allocate over the owner's platform.
void *store_allocate(std::size_t bytes, const char *name)
{
  return s_store_owner != nullptr ? s_store_owner->platform_allocate(bytes, name) : nullptr;
}

// storage_store Release over the owner's platform.
void store_release(void *block, std::size_t, const char *)
{
  if (s_store_owner != nullptr)
  {
    s_store_owner->platform_release(block);
  }
}

} // namespace

// Frees every block (the clients and their lists too); the store keeps no hook into a gone engine.
Engine::~Engine()
{
  release_all();
  if (s_store_owner == this)
  {
    s_store_owner = nullptr;
    grenton::runtime::storage_store::set_allocator(nullptr, nullptr);
  }
}

// Keeps the sizes and hooks; a second configure starts from nothing.  The bus input counts as read once already (the
// CLU voltage task measures from boot, before the scripts start; the Lua CLU object does the same at registration).
// The Storage boxes take their memory from this engine's platform from now on.
void Engine::configure(const Sizes &sizes, const Platform &platform)
{
  release_all();
  sizes_ = sizes;
  pf_ = platform;
  p_.var_text_step = sizes_.text_step;
  p_.var_text_max = sizes_.text_max;
  clients_.configure(&Engine::client_alloc, this);
  clu_.bus.first_read = true;
  s_store_owner = this;
  grenton::runtime::storage_store::set_allocator(&store_allocate, &store_release);
}

// A block of the platform (Storage boxes); nullptr without memory.
void *Engine::platform_allocate(std::size_t bytes, const char *name)
{
  return pf_.allocate != nullptr ? pf_.allocate(pf_.ctx, bytes, name) : nullptr;
}

// Frees a block of platform_allocate().
void Engine::platform_release(void *block)
{
  if (pf_.release != nullptr && block != nullptr)
  {
    pf_.release(pf_.ctx, block);
  }
}

// Frees the names block, the action pool (with the queue and the waits) and the line buffer of a load; the program
// is empty afterwards.
void Engine::release_load_blocks()
{
  release_texts();
  for (std::uint8_t i = 0; waits_ != nullptr && i < sizes_.waits; ++i)
  {
    if (waits_[i].text_heap)
    {
      pf_.release(pf_.ctx, waits_[i].text);
    }
  }
  void **blocks[] = {&names_block_, &pool_, reinterpret_cast<void **>(&line_)};
  for (void **block : blocks)
  {
    if (*block != nullptr && pf_.release != nullptr)
    {
      pf_.release(pf_.ctx, *block);
    }
    *block = nullptr;
  }
  queue_ = nullptr;
  waits_ = nullptr;
  queue_head_ = 0;
  queue_count_ = 0;
  names_bytes_ = 0;
  pool_bytes_ = 0;
  ss::reset(p_, ss::Tables{});
}

// Frees the object state block of the previous load (the slots and their fields).
void Engine::release_object_block()
{
  if (object_block_ != nullptr)
  {
    pf_.release(pf_.ctx, object_block_);
  }
  object_block_ = nullptr;
  object_bytes_ = 0;
  slots_ = nullptr;
  values_ = nullptr;
  flags_ = nullptr;
  text_index_ = nullptr;
  texts_ = nullptr;
  supply_ = nullptr;
  sensors_ = nullptr;
  cell_count_ = 0;
  text_count_ = 0;
  supply_count_ = 0;
  sensor_count_ = 0;
}

// Every block of the engine; nothing is left to the allocator.
void Engine::release_all()
{
  if (pf_.release == nullptr)
  {
    return;
  }
  drop_all_clients();
  clients_.release();
  if (lists_ != nullptr)
  {
    pf_.release(pf_.ctx, lists_);
    lists_ = nullptr;
    list_counts_ = nullptr;
    list_cap_ = 0;
  }
  if (report_ != nullptr)
  {
    pf_.release(pf_.ctx, report_);
    report_ = nullptr;
  }
  if (log_buf_ != nullptr)
  {
    pf_.release(pf_.ctx, log_buf_);
    log_buf_ = nullptr;
  }
  release_object_block();
  release_load_blocks();
  loaded_ = false;
  ready_ = false;
  init_pending_ = false;
  unblock_pending_ = false;
}

// One parse of the project in the CLU order: main.lua first; user.lua and om.lua only when main.lua requires them, in
// its order (Lua_Task runs main.lua, which requires user, then om).  A required file that does not open stops the
// start like the failed require.  The program keeps its tables (reset(p_, p_.t)) only for the counting parse; the
// fill parse starts from prepare_fill().
bool Engine::parse_files()
{
  ss::MainParser main_parser(p_, line_, sizes_.line_bytes);
  if (!pf_.read_file(pf_.ctx, kMainFile, &feed_sink<ss::MainParser>, &main_parser))
  {
    ss::report(p_, ss::File::Main, 0, ss::AnomalyKind::MissingFile);
    failure_ = LoadFailure::MissingMain;
    return false;
  }
  main_parser.finish();
  if (p_.user_line != 0)
  {
    ss::UserScriptScanner user;
    if (!pf_.read_file(pf_.ctx, kUserFile, &feed_sink<ss::UserScriptScanner>, &user))
    {
      // `require "user"` fails ("module 'user' not found", F-90): main.lua stops there, om.lua never loads.
      ss::report(p_, ss::File::User, 0, ss::AnomalyKind::MissingFile);
      failure_ = LoadFailure::MissingUser;
      return false;
    }
    ss::note_user_script(p_, user.finish());
  }
  if (p_.om_required)
  {
    ss::OmParser om(p_, line_, sizes_.line_bytes);
    if (!pf_.read_file(pf_.ctx, kOmFile, &feed_sink<ss::OmParser>, &om))
    {
      ss::report(p_, ss::File::Om, 0, ss::AnomalyKind::MissingFile);
      failure_ = LoadFailure::MissingOm;
      return false;
    }
    om.finish();
  }
  return true;
}

// The names block from the name count of om.lua, the counting parse, the exact action pool with the queue and the
// waiting bodies at its tail, then the fill parse; false with failure() set.
bool Engine::count_and_lay_out()
{
  ss::NameScan scan(line_, sizes_.line_bytes);
  // A project without om.lua is fine here; parse_files() below decides whether main.lua requires it.
  const bool scanned = pf_.read_file(pf_.ctx, kOmFile, &feed_sink<ss::NameScan>, &scan);
  const ss::NamesLayout nl = ss::names_layout(scan.finish(), sizes_.objects);
  if (nl.bytes > 0)
  {
    names_block_ = pf_.allocate(pf_.ctx, nl.bytes, "static names");
    if (names_block_ == nullptr)
    {
      failure_ = LoadFailure::NoMemory;
      return false;
    }
    names_bytes_ = nl.bytes;
  }
  ss::reset(p_, ss::place_names(names_block_, nl));
  if (!parse_files())
  {
    return false;
  }
  if (!scanned && p_.om_required)
  {
    // om.lua read now but failed in the name scan (Z-892): the names block was sized from a part of the file.
    ss::report(p_, ss::File::Om, 0, ss::AnomalyKind::MissingFile);
    failure_ = LoadFailure::MissingOm;
    return false;
  }
  check_elements();
  const ss::PoolSizes sizes = ss::pool_sizes(p_);
  const std::size_t queue = align8(sizeof(Queued) * sizes_.queue);
  const std::size_t waits = align8(sizeof(Wait) * sizes_.waits) + align8(sizes_.wait_text) * sizes_.waits;
  const ss::PoolLayout layout = ss::pool_layout(sizes, 0, sizes_.anomalies, queue + waits);
  pool_ = sizes.fits ? pf_.allocate(pf_.ctx, layout.bytes, "static pool") : nullptr;
  if (pool_ == nullptr)
  {
    failure_ = LoadFailure::NoMemory;
    return false;
  }
  pool_bytes_ = layout.bytes;
  ss::prepare_fill(p_, ss::place_pool(pool_, layout));
  auto *tail = static_cast<unsigned char *>(pool_) + layout.tail;
  queue_ = new (tail) Queued[sizes_.queue];
  waits_ = new (tail + queue) Wait[sizes_.waits];
  char *text = reinterpret_cast<char *>(tail + queue + align8(sizeof(Wait) * sizes_.waits));
  for (std::uint8_t i = 0; i < sizes_.waits; ++i)
  {
    waits_[i].text = text + static_cast<std::size_t>(i) * align8(sizes_.wait_text);
    waits_[i].text_cap = sizes_.wait_text;
  }
  if (!parse_files())
  {
    return false;
  }
  check_elements();
  return true;
}

// Every element of a module object must be an element class of a module type the board runs (ModuleType anomaly
// otherwise; it stays a stub of Kind::None).  Run after each parse (the counting parse sizes the anomaly list).
void Engine::check_elements()
{
  for (std::uint16_t i = 0; i < p_.objects; ++i)
  {
    const ss::Object &o = p_.t.objects[i];
    std::uint8_t hw = 0;
    if (o.kind == ss::ObjectKind::Element && kind_of(o, hw) == Kind::None)
    {
      ss::report(p_, ss::File::Om, o.line, ss::AnomalyKind::ModuleType);
    }
  }
}

// Engine kind of program object `o` and the hardware type of its module (elements and module objects): an element
// of a module type the board does not run, or of a class the static engine has no object for, is Kind::None.
Kind Engine::kind_of(const ss::Object &o, std::uint8_t &hw) const
{
  hw = 0;
  switch (o.kind)
  {
  case ss::ObjectKind::Clu:
    return Kind::Clu;
  case ss::ObjectKind::RemoteClu:
    return Kind::RemoteClu;
  case ss::ObjectKind::Module:
    hw = static_cast<std::uint8_t>(o.hw_type & 0xFFu);
    return Kind::Module;
  case ss::ObjectKind::Storage:
    return Kind::Storage;
  case ss::ObjectKind::Virtual:
    return Kind::Virtual;
  case ss::ObjectKind::Element:
    break;
  }
  if (o.module >= p_.objects)
  {
    return Kind::None;
  }
  hw = static_cast<std::uint8_t>(p_.t.objects[o.module].hw_type & 0xFFu);
  const char *type = pf_.module_type(pf_.ctx, hw);
  return type != nullptr && element_in_module(type, o.cls, o.index) ? element_kind(o.cls) : Kind::None;
}

// Counts the cells, texts, supply and sensor fields of the parsed objects and takes one block for them and the
// slots; false without memory.
bool Engine::size_object_block()
{
  std::uint32_t cells = 0;
  std::uint32_t texts = 0;
  std::uint16_t supplies = 0;
  std::uint16_t sensors = 0;
  for (std::uint16_t i = 0; i < p_.objects; ++i)
  {
    std::uint8_t hw = 0;
    const Kind kind = kind_of(p_.t.objects[i], hw);
    const Table t = table_of(kind, hw);
    cells += cells_of(t);
    texts += texts_of(t);
    supplies = static_cast<std::uint16_t>(supplies + (kind == Kind::Supply));
    sensors = static_cast<std::uint16_t>(sensors + (kind == Kind::OneWire));
  }
  if (cells > 0xFFFFu || texts >= kNoText)
  {
    return false;
  }
  const std::size_t slot_bytes = align8(sizeof(Slot) * p_.objects);
  const std::size_t value_bytes = align8(sizeof(double) * cells);
  const std::size_t flag_bytes = align8(2u * cells);
  const std::size_t text_bytes = align8(sizeof(char[kTextCap]) * texts);
  const std::size_t supply_bytes = align8(sizeof(grenton::value_events::AnalogIn) * supplies);
  const std::size_t sensor_bytes = align8(sizeof(SensorState) * sensors);
  const std::size_t bytes = slot_bytes + value_bytes + flag_bytes + text_bytes + supply_bytes + sensor_bytes;
  auto *base = static_cast<unsigned char *>(pf_.allocate(pf_.ctx, bytes, "static objects"));
  if (base == nullptr)
  {
    return false;
  }
  object_block_ = base;
  object_bytes_ = bytes;
  slots_ = new (base) Slot[p_.objects];
  values_ = new (base + slot_bytes) double[cells];
  flags_ = base + slot_bytes + value_bytes;
  text_index_ = flags_ + cells;
  texts_ = reinterpret_cast<char (*)[kTextCap]>(flags_ + flag_bytes);
  supply_ = new (flags_ + flag_bytes + text_bytes) grenton::value_events::AnalogIn[supplies];
  sensors_ = new (flags_ + flag_bytes + text_bytes + supply_bytes) SensorState[sensors];
  cell_count_ = 0;
  text_count_ = 0;
  supply_count_ = 0;
  sensor_count_ = 0;
  return true;
}

namespace
{

// True when feature `index` of an object of `kind` is a float cell: DOUT VoltageValue / Power / Overload
// (lDoutClass_Init) and the Load of DOUT, DIN and a module supply AnalogIN (lmeasure_load ann:160280, Z-844).
bool float_feature(Kind kind, int index)
{
  namespace tc = module_logic::typed_cells;
  switch (kind)
  {
  case Kind::Dout:
    return io8::dout_number_feature(index) || tc::float_cell(tc::kDout, index);
  case Kind::Din:
    return tc::float_cell(tc::kDin, index);
  case Kind::Supply:
    return tc::float_cell(tc::kAnalogIn, index);
  default:
    return false;
  }
}

} // namespace

// Flags of feature `f`: in use, writable when the XML lets OM set it, and its type (text with its text slot, flag
// for "confirmation", else an integer); a DOUT VoltageValue / Power / Overload is a float (lDoutClass_Init), and so is
// the Load of DOUT, DIN and the AnalogIN of a module supply (lmeasure_load ann:160280, Z-844).
std::uint8_t Engine::seed_flags(Kind kind, const grenton::gen::XmlFeature &f, std::size_t at)
{
  std::uint8_t flags = kUsed | (f.can_set ? kWritable : 0);
  if (f.value_type != nullptr && std::strcmp(f.value_type, "str") == 0)
  {
    if (text_index_[at] == kNoText)
    {
      text_index_[at] = static_cast<std::uint8_t>(text_count_);
      texts_[text_count_++][0] = '\0';
    }
    return flags | kText;
  }
  if (f.value_type != nullptr && std::strcmp(f.value_type, "confirmation") == 0)
  {
    return flags | kBool;
  }
  return float_feature(kind, f.index) ? flags : flags | kInt;
}

// Start value of feature `index` of a new object: DIN HoldDelay / HoldInterval (lDinClass_Init, F-70), CLU State 1
// (system OK); every other cell 0.
double Engine::seed_value(Kind kind, int index)
{
  double start = 0.0;
  if (kind == Kind::Din)
  {
    io8::din_start_value(index, start);
  }
  else if (kind == Kind::Clu)
  {
    start = clu::seed(index);
  }
  return start;
}

// Seeds object `index`: its kind, address (element: module SN; module, CLU, remote CLU: its own), number, the cells of
// its class table and its fields.
void Engine::seed_slot(int index)
{
  const ss::Object &o = p_.t.objects[index];
  Slot &s = slots_[index];
  s = Slot{};
  s.kind = kind_of(o, s.hw);
  const bool element = o.kind == ss::ObjectKind::Element;
  s.sn = element ? (o.module < p_.objects ? p_.t.objects[o.module].address : 0) : o.address;
  s.number = element ? o.index : 0;
  const Table t = table_of(s.kind, s.hw);
  s.first = cell_count_;
  s.cells = cells_of(t);
  for (std::uint8_t c = 0; c < s.cells; ++c)
  {
    values_[s.first + c] = 0.0;
    flags_[s.first + c] = 0;
    text_index_[s.first + c] = kNoText;
  }
  for (std::size_t i = 0; i < t.count; ++i)
  {
    const std::size_t at = s.first + static_cast<std::size_t>(t.features[i].index);
    flags_[at] = seed_flags(s.kind, t.features[i], at);
    values_[at] = seed_value(s.kind, t.features[i].index);
  }
  cell_count_ = static_cast<std::uint16_t>(cell_count_ + s.cells);
  if (s.kind == Kind::Supply)
  {
    s.extra = supply_count_;
    supply_[supply_count_++] = grenton::value_events::AnalogIn{};
  }
  else if (s.kind == Kind::OneWire)
  {
    s.extra = sensor_count_;
    sensors_[sensor_count_++] = SensorState{};
  }
}

// Per-kind construction after the cells: the module list check of every module object (lModuleClass, Connected and
// State 6), the CLU model and timer of the first CLU object (lLocalCluClass_Init, its a:\LOGS.ON check), the DIN marks
// of the module logic.  The QoS peer list of the RemoteClu objects stays empty: QoS is 0 while om.lua builds them
// (it is set later in OnInit), so no peer is added (FUN_000c44f6).
void Engine::seed_objects()
{
  module_missing_ = false;
  clu_slot_ = -1;
  for (std::uint16_t i = 0; i < p_.objects; ++i)
  {
    seed_slot(i);
    Slot &s = slots_[i];
    if (s.kind == Kind::Module)
    {
      const bool known = pf_.module_known(pf_.ctx, s.sn, s.hw);
      values_[s.first + module_logic::tables::kModuleConnected] = known ? 1.0 : 0.0;
      module_missing_ = module_missing_ || !known;
    }
    else if (s.kind == Kind::Clu && clu_slot_ < 0)
    {
      clu_slot_ = i;
      clu::construct(clu_);
      clu::timer_construct(timer_);
      log_enabled_ = pf_.log_enabled(pf_.ctx);
    }
    else if (s.kind == Kind::Din)
    {
      io8::din_construct(i);
    }
  }
}

// A new script: the queue and the waiting bodies are dropped, the clients go (the CLU drops them with its Lua
// state), OnInit is armed from `now_ms` and the timers stay blocked until it ran.
void Engine::reset_runtime(std::uint32_t now_ms)
{
  queue_head_ = 0;
  queue_count_ = 0;
  queue_peak_ = 0;
  for (std::uint8_t i = 0; waits_ != nullptr && i < sizes_.waits; ++i)
  {
    char *text = waits_[i].text;
    const std::uint16_t cap = waits_[i].text_cap;
    const bool heap = waits_[i].text_heap;
    waits_[i] = Wait{};
    waits_[i].text = text;
    waits_[i].text_cap = cap;
    waits_[i].text_heap = heap;
  }
  drop_all_clients();
  polls_due_ = 0;
  gate_.reset();
  gate_.arm(now_ms);
  tick_at_ = 0;
  ready_ = false;
  init_pending_ = false;
  unblock_pending_ = false;
  emergency_ = false;
  supply_pending_ = false;
}

// The object state of a parsed project: block taken, objects seeded; false without memory.
bool Engine::build_objects(std::uint32_t now_ms)
{
  if (!size_object_block())
  {
    failure_ = LoadFailure::NoMemory;
    return false;
  }
  clu::reset(clu_);
  seed_objects();
  reset_runtime(now_ms);
  return true;
}

// The load of Lua_Task: module logic reset, the line buffer, the three passes with their blocks, objects, the load
// list (om.lua's top level), SYSTEM.Init.  A failure frees every block of the load (the anomaly counts stay in
// program(); the list needs the pool, so a start that fails before it has none).
bool Engine::load(std::uint32_t now_ms)
{
  loaded_ = false;
  failure_ = LoadFailure::None;
  release_object_block();
  release_load_blocks();
  reset_runtime(now_ms);
  // A new project puts other objects under the same slots (io8 per-slot state and the Inertion bytes).
  io8::reset_state();
  line_ = static_cast<char *>(pf_.allocate(pf_.ctx, sizes_.line_bytes, "static line"));
  if (line_ == nullptr)
  {
    failure_ = LoadFailure::NoMemory;
    return false;
  }
  const bool parsed = count_and_lay_out();
  pf_.release(pf_.ctx, line_);
  line_ = nullptr;
  if (!parsed || !build_objects(now_ms))
  {
    const ss::Program kept = p_;
    release_object_block();
    release_load_blocks();
    keep_counts(kept);
    return false;
  }
  loaded_ = true;
  supply_pending_ = true;
  run_load_list();
  // SYSTEM.Init of main.lua (lSystem_Init): the OnInit timing starts; the CLU checks a:\CONFIG.TXT once here.
  if (p_.system_init && gate_.note_system_init() && !pf_.config_txt_opens(pf_.ctx))
  {
    pf_.bad_main_at_init(pf_.ctx);
  }
  return true;
}

// The anomaly counts of a failed load in an empty program (no table survives the load, nothing of the project runs:
// no checkAlive either).
void Engine::keep_counts(const ss::Program &kept)
{
  for (std::size_t i = 0; i < ss::kAnomalyKinds; ++i)
  {
    p_.kind_counts[i] = kept.kind_counts[i];
  }
  p_.anomalies_dropped = static_cast<std::uint16_t>(kept.anomalies + kept.anomalies_dropped);
}

// The emergency script: no objects and no blocks; its checkAlive answers "emergency" when the file is the CLU's
// default text.  The anomaly counts of the failed start stay.
void Engine::enter_emergency(bool default_script, std::uint32_t now_ms)
{
  const ss::Program kept = p_;
  release_object_block();
  release_load_blocks();
  keep_counts(kept);
  reset_runtime(now_ms);
  std::snprintf(p_.check_alive, sizeof p_.check_alive, "%s", default_script ? "emergency" : "");
  loaded_ = true;
  emergency_ = true;
  ready_ = true;
  emergency_at_ = now_ms;
}

// req: readiness like l_local_clu_is_ready: ONINIT_CFM, or in emergency mode more than 3000 ms after its start.
bool Engine::ready() const
{
  const std::uint32_t now = pf_.now_ms != nullptr ? pf_.now_ms(pf_.ctx) : emergency_at_;
  return grenton::runtime::clu_object::clu_is_ready(emergency_, now, emergency_at_, ready_);
}

// Forget: nothing of the project stays, no block.
void Engine::close()
{
  drop_all_clients();
  release_object_block();
  release_load_blocks();
  loaded_ = false;
  ready_ = false;
  init_pending_ = false;
  unblock_pending_ = false;
  emergency_ = false;
  failure_ = LoadFailure::None;
}

// Object `index`, or nullptr outside the loaded objects.
const Slot *Engine::slot(int index) const
{
  return slots_ != nullptr && index >= 0 && index < p_.objects ? &slots_[index] : nullptr;
}

// The address of the first CLU object.
std::uint32_t Engine::declared_clu_ip() const
{
  const Slot *s = slot(clu_slot_);
  return s != nullptr ? s->sn : 0;
}

// Elements of the run (not the stubs): class from the program, SN and number from the slot.
bool Engine::element_at(std::size_t index, int &cls, std::uint32_t &sn, std::uint8_t &number,
                        const char *&symbol) const
{
  const Slot *s = slot(static_cast<int>(index));
  if (s == nullptr || p_.t.objects[index].kind != ss::ObjectKind::Element || s->kind == Kind::None)
  {
    return false;
  }
  cls = p_.t.objects[index].cls;
  sn = s->sn;
  number = s->number;
  symbol = p_.t.objects[index].name;
  return true;
}

} // namespace grenton::static_engine
