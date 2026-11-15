// Project load of the static engine (src/grenton/lite/, built only without Lua), like the CLU's Lua_Task: the
// executor's load of main.lua, user.lua and om.lua, the tree names and the CLU address check after a start; after a
// failed start (a missing file main.lua requires, no memory for the tables) the CLU path: the error history, the bad
// main.lua rule and the emergency state (a:\EMERGNCY.LUA: its default text answers checkAlive "emergency").  Also the
// executor's opening (engine::open), reload (engine::reload) and forget (engine::forget).  Grenton task only.

#include "grenton/lite/lite.h"

#include <Arduino.h>

#include <cstdio>

#include "clu_emergency.h"
#include "grenton_frames.h"
#include "storage_store.h"

#include "app/app_config.h"
#include "core/config_store.h"
#include "core/log.h"
#include "core/mem_steps.h"
#include "core/supervisor.h"
#include "grenton/clu/files/user_storage.h"
#include "grenton/modules/names/element_names.h"
#include "grenton/proto/tcp/tcp.h"

namespace grenton::internal
{

namespace
{
constexpr const char *kTag = "clu";

// The error text a:\ERROR_LUA.TXT keeps for a failed start of the static engine (the Lua engine writes the Lua
// error message; the static engine names the cause in the words of the Lua message, Z-723).
const char *failure_text(static_engine::LoadFailure f)
{
  switch (f)
  {
  case static_engine::LoadFailure::MissingMain:
    return "cannot open a:\\main.lua";
  case static_engine::LoadFailure::MissingUser:
    return "module 'user' not found";
  case static_engine::LoadFailure::MissingOm:
    return "module 'om' not found";
  case static_engine::LoadFailure::NoMemory:
    return "not enough memory";
  default:
    return "";
  }
}

// ElementSource of the tree names over the executor's objects (ctx = the executor): its elements, the other objects
// passed on with an empty symbol; the source ends at the last object.
bool element_source(void *ctx, std::size_t index, tree_names::Element &out)
{
  const auto *e = static_cast<const static_engine::Engine *>(ctx);
  if (index >= e->program().objects)
  {
    return false;
  }
  int cls = 0;
  std::uint32_t sn = 0;
  std::uint8_t number = 0;
  const char *symbol = "";
  out = tree_names::Element{};
  if (e->element_at(index, cls, sn, number, symbol))
  {
    out.sn = sn;
    out.class_id = static_cast<std::uint8_t>(cls);
    out.number = number;
    out.symbol = symbol;
  }
  return true;
}

// Streams OM.LUA through the local reader and publishes the tree names of the project (F-45); none without the file.
void publish_names()
{
  Runtime &rt = internal::runtime();
  tftp::Reader *reader = rt.files != nullptr ? rt.files->read_local(tftp::Volume::A, "OM.LUA") : nullptr;
  if (reader == nullptr)
  {
    return;
  }
  publish_element_names(&element_source, &lite().engine, reader);
  reader->close();
}

// True when a:\EMERGNCY.LUA holds exactly the CLU's default text (written by ensure_emergency_script() when missing).
bool emergency_is_default()
{
  Runtime &rt = internal::runtime();
  tftp::Reader *reader =
      rt.files != nullptr ? rt.files->read_local(tftp::Volume::A, clu_emergency::kScriptName) : nullptr;
  if (reader == nullptr)
  {
    return false;
  }
  clu_emergency::DefaultScriptCheck check;
  std::uint8_t buf[64];
  std::size_t at = 0;
  while (at < reader->size())
  {
    const std::size_t got = reader->read(at, buf, sizeof buf);
    if (got == 0)
    {
      break;
    }
    check.feed(reinterpret_cast<const char *>(buf), got);
    at += got;
  }
  reader->close();
  return check.matches();
}

// After a successful start: loaded, counted, the tree names, the CLU address of OBJECT:new(0, ip, ...) compared with
// the panel's (D-06).
void after_started()
{
  Runtime &rt = internal::runtime();
  const static_engine::Engine &e = lite().engine;
  rt.scripts_loaded = true;
  count_lua_load();
  rt.lua_note[0] = '\0';
  const grenton::static_script::Program &p = e.program();
  LOGI(kTag, "static project loaded: %u objects, %u variables, %u events, %u actions, %u anomalies, %u B",
       static_cast<unsigned>(p.objects), static_cast<unsigned>(p.vars), static_cast<unsigned>(p.events),
       static_cast<unsigned>(p.actions), static_cast<unsigned>(p.anomalies + p.anomalies_dropped),
       static_cast<unsigned>(e.names_bytes() + e.pool_bytes() + e.object_bytes()));
  publish_names();
  const std::uint32_t ip = e.declared_clu_ip();
  rt.clu_ip[0] = '\0';
  if (ip != 0)
  {
    char text[proto::kIpv4TextCap];
    proto::format_ipv4(ip, text);
    std::snprintf(rt.clu_ip, sizeof rt.clu_ip, "%s", text);
  }
  check_clu_ip();
}

// A failed start after `elapsed_ms` (Lua_Task after Lua_Execute): the read error path (Z-881) or the error history
// with the bad main.lua rename and restart when the CLU does it (after_load_failure), then the emergency state.
void after_failed(std::uint32_t elapsed_ms)
{
  Runtime &rt = internal::runtime();
  LiteState &l = lite();
  rt.scripts_loaded = false;
  const char *text = failure_text(l.engine.failure());
  LOGW(kTag, "static project not loaded: %s", text);
  // A quick end with main.lua renames it and restarts the board (does not return then).
  after_load_failure(elapsed_ms, text);
  if (rt.files_ok && rt.files != nullptr)
  {
    ensure_emergency_script();
  }
  const bool default_script = emergency_is_default();
  l.engine.enter_emergency(default_script, host_now_ms());
  rt.scripts_loaded = true;
  count_lua_load();
  rt.emergency_mode = true;
  // The CLU turns telnet logging on in emergency mode (telnsrv_set_dbg_enabled(TRUE), useful-source.c:16158).
  rt.telnet.force_logging(true);
  const char *note = default_script ? "tryb awaryjny" : "tryb awaryjny: nieznany skrypt";
  std::snprintf(rt.lua_note, sizeof rt.lua_note, "%s", note);
  LOGW(kTag, "CLU emergency mode active: %s", default_script ? "default script" : "a:\\EMERGNCY.LUA not run");
}

} // namespace

// The load of Lua_Task through the executor, with the state of the old project dropped first.
void load_lite_project()
{
  Runtime &rt = internal::runtime();
  LiteState &l = lite();
  rt.scripts_loaded = false;
  rt.emergency_mode = false;
  // Emergency mode ends with the reload (the CLU reboots instead): telnet logging follows the levels again.
  rt.telnet.force_logging(false);
  // The QoS peers belong to the old project's RemoteClu objects.
  tcp::close_qos();
  // The names belong to the loaded project: none until this load succeeds (F-45).
  publish_element_names(nullptr, nullptr, nullptr);
  rt.clu_ip[0] = '\0';
  rt.clu_ip_cmp = grenton_ip::CluIpCompare::NoCluIp;
  if (!rt.files_ok || rt.files == nullptr)
  {
    std::snprintf(rt.lua_note, sizeof rt.lua_note, "%s", "pliki skryptów niedostępne");
    LOGW(kTag, "static project skipped, no file store");
    l.engine.close();
    return;
  }
  const std::uint32_t start_ms = static_cast<std::uint32_t>(millis());
  note_emergency_cause(EmergencyCause::LoadError);
  begin_project_load();
  if (l.engine.load(host_now_ms()))
  {
    after_started();
  }
  else
  {
    after_failed(static_cast<std::uint32_t>(millis()) - start_ms);
  }
  publish_lite_report();
}

} // namespace grenton::internal

namespace grenton::engine
{

// Configures the executor with the board sizes and the firmware hooks, gives the telnet queue the CLU levels, copies
// the CLU settings and loads the project.  Grenton task, at start.
void open()
{
  using namespace internal;
  Runtime &rt = internal::runtime();
  LiteState &l = lite();
  l.engine.configure(lite_sizes(), lite_platform());
  // The Storage boxes (the registered user variables of the last run) before the project restores them; the store
  // takes its blocks from the executor's platform since configure().
  load_user_storage();
  l.open = true;
  rt.lua_ready = true;
  rt.telnet.set_user_level(l.telnet_level);
  rt.telnet.set_dev_level(l.telnet_dev_level);
  apply_settings();
  supervisor::mark(supervisor::Task::Grenton, supervisor::Stage::GrentonLuaLoad);
  const std::uint32_t mark = mem_steps::begin();
  load_lite_project();
  mem_steps::end("project", kTag, mark);
  note_emergency_state(static_cast<std::uint32_t>(millis()));
}

// Loads the project again (after a TFTP upload, req_reset, forget, the operator's reload) and publishes the status.
bool reload()
{
  using namespace internal;
  if (!lite().open)
  {
    return false;
  }
  supervisor::mark(supervisor::Task::Grenton, supervisor::Stage::GrentonLuaLoad);
  load_lite_project();
  note_emergency_state(static_cast<std::uint32_t>(millis()));
  publish_status();
  return internal::runtime().scripts_loaded;
}

// Forget (docs/grenton.md 5.4): the Storage boxes go like on the Lua engine (clu_objects::storage::clear), then the
// project, its clients and its object state; the static engine keeps no SETTINGS.USR records (A-102).  The reload
// that follows finds no project.
void forget()
{
  grenton::runtime::storage_store::clear();
  internal::lite().engine.close();
}

// The NTP server and the time zone of the settings for the CLU object (features 22, 23; D-23) after the settings
// listener flagged a change.
void apply_settings()
{
  internal::Runtime &rt = internal::runtime();
  internal::LiteState &l = internal::lite();
  if (!rt.time_dirty.exchange(false))
  {
    return;
  }
  const settings::Settings cfg = config_store::get();
  std::snprintf(l.ntp_server, sizeof l.ntp_server, "%s", cfg.ntp_server);
  l.time_zone = cfg.time_zone;
}

} // namespace grenton::engine
