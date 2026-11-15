// The static engine's fields of the dashboard (src/grenton/lite/, built only without Lua; engine::fill_status, called
// last by publish_status()): the snapshot counters the Lua engine fills too (dropped events, refused client reports,
// the module logic allocation), the project report with its anomaly list (grenton.script on /api/status and
// /health/ready, published with every status) and the memory rows of the executor (engine::publish_memory).
// Grenton task only.

#include "grenton/lite/lite.h"

#include <cstdio>

#include "io8.h"

namespace grenton::internal
{
namespace
{

namespace ss = grenton::static_script;

// Load failure id of the report.
const char *load_error_of(const LiteState &l)
{
  if (!internal::runtime().files_ok)
  {
    return "no_files";
  }
  // A stored project file existed but could not be read (Z-881): the failure below would name it as missing.
  if (internal::emergency_cause() == EmergencyCause::ReadError)
  {
    return "read_error";
  }
  switch (l.engine.failure())
  {
  case static_engine::LoadFailure::NoMemory:
    return "no_memory";
  case static_engine::LoadFailure::MissingMain:
    return "missing_main";
  case static_engine::LoadFailure::MissingUser:
    return "missing_user";
  case static_engine::LoadFailure::MissingOm:
    return "missing_om";
  default:
    return "none";
  }
}

// Sum of the counters of an array (saturating).
template <std::size_t N> std::uint32_t total(const std::uint32_t (&counts)[N])
{
  std::uint64_t sum = 0;
  for (const std::uint32_t c : counts)
  {
    sum += c;
  }
  return static_cast<std::uint32_t>(sum < 0xFFFFFFFFu ? sum : 0xFFFFFFFFu);
}

// The program counts, the object slots of the board and the bytes of the load's blocks.
void fill_program(const static_engine::Engine &e, const static_engine::Sizes &z, ScriptReport &r)
{
  const ss::Program &p = e.program();
  r.objects = p.objects;
  r.objects_max = z.objects;
  r.events = p.events;
  r.actions = p.actions;
  r.variables = p.vars;
  r.names_bytes = static_cast<std::uint32_t>(e.names_bytes());
  r.pool_bytes = static_cast<std::uint32_t>(e.pool_bytes());
  r.object_bytes = static_cast<std::uint32_t>(e.object_bytes());
  r.text_bytes = static_cast<std::uint32_t>(e.text_bytes());
  std::uint32_t all = 0;
  for (const std::uint16_t c : p.kind_counts)
  {
    all += c;
  }
  r.anomaly_total = static_cast<std::uint16_t>(all < 0xFFFFu ? all : 0xFFFFu);
  r.anomalies_dropped = p.anomalies_dropped;
}

// Entry `i` of the program's anomaly list (ctx = the program) with the string ids of clu_static_script.
void anomaly_entry(const void *ctx, std::size_t i, ScriptAnomaly &out)
{
  const ss::Anomaly &a = static_cast<const ss::Program *>(ctx)->t.anomalies[i];
  out.kind = ss::anomaly_kind_name(a.kind);
  out.file = ss::file_name(a.file);
  out.line = a.line;
}

} // namespace

// The report of the executor and the kept anomalies (string ids of clu_static_script, valid for the run).
void publish_lite_report()
{
  const LiteState &l = lite();
  const static_engine::Engine &e = l.engine;
  ScriptReport r;
  r.engine = "static";
  r.loaded = e.loaded();
  r.emergency = e.emergency();
  r.ready = e.ready();
  r.load_error = load_error_of(l);
  const ss::Program &p = e.program();
  fill_program(e, lite_sizes(), r);
  r.clients = static_cast<std::uint16_t>(e.client_count());
  const static_engine::Counters &c = e.counters();
  r.req_answered = c.req.answered;
  r.req_refused = total(c.req.refused);
  r.req_unanswered = total(c.req.unanswered);
  r.req_last_kind = c.has_refused ? ss::anomaly_kind_name(c.last_refused_kind) : "";
  std::snprintf(r.req_last_refused, sizeof r.req_last_refused, "%s", c.last_refused);
  r.events_dropped = c.events_dropped;
  r.action_errors = c.action_errors;
  r.remote_failed = c.remote_failed;
  r.reports_dropped = c.reports_too_long;
  r.text_cut = c.text_cut;
  // The list goes from the program's own table (no copy on the task stack).
  publish_script_report(r, p.anomalies, &anomaly_entry, &p);
}

} // namespace grenton::internal

namespace grenton::engine
{

// The engine's fields of `next` (the Lua-only ones stay 0: no Lua heap, slices, coroutines, port 24, SmartPanel) and
// the project report published with it.
void fill_status(Snapshot &next)
{
  using namespace internal;
  const static_engine::Counters &c = lite().engine.counters();
  next.events_dropped = task_loop::saturate_count16(c.events_dropped);
  next.client_reports_dropped += c.reports_too_long;
  next.object_alloc_failed = module_logic::io8::alloc_failed();
  publish_lite_report();
}

// The executor's blocks are listed on the memory page by the platform allocator (psram::allocate with a name); no
// extra rows.
void publish_memory() {}

} // namespace grenton::engine
