// Firmware hooks of the static engine executor (src/grenton/lite/, built only without Lua): memory within the script
// reserve, the files of volume a: streamed from the file store, the host clock, the module list and the compiled
// module families, the remote call send, the CLU status inputs, settings, telnet levels and log, SetDateTime and
// the SYSTEM.Init check; plus the executor sizes from the board spec.  Grenton task only.

#include "grenton/lite/lite.h"

#include <Arduino.h>
#include <esp_heap_caps.h>

#include <sys/time.h>

#include <cstring>

#include "board_lookup.h"
#include "board_memory.h"
#include "clu_model.h"
#include "grenton_devices.h"

#include "app/app_config.h"
#include "bsp/board.h"
#include "bsp/bsp.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "net/net.h"
#include "core/uptime.h"

namespace grenton::internal
{
namespace
{

constexpr const char *kTag = "clu";
// Internal RAM as the heap API sees it (byte-addressable internal memory).
constexpr std::uint32_t kInternalCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
// Bytes of one read of a project file on the task stack (the parsers take chunks split anywhere).
constexpr std::size_t kReadChunk = 256;

// A block of the executor: PSRAM first where the board has it; a block from internal RAM only while it leaves the
// board's script reserve free (Z-515: the network keeps its memory), else nothing (the executor refuses the
// project).  Listed on the memory page under `name`.
void *allocate(void *, std::size_t bytes, const char *name)
{
  if constexpr (!board::kPlacement.psram_first)
  {
    const auto free_b = static_cast<std::uint32_t>(heap_caps_get_free_size(kInternalCaps));
    if (!board_model::internal_grant(free_b, static_cast<std::uint32_t>(bytes), cfg::kLuaReserveInternal))
    {
      return nullptr;
    }
  }
  return psram::allocate(bytes, name, kTag);
}

// Frees a block of allocate().
void release(void *, void *ptr)
{
  psram::release(ptr);
}

// Streams file `name` of volume a: to `sink` in kReadChunk pieces with a watchdog feed per piece; false when it does
// not open (or there is no file store) or a read stops short: that is a read error of the project (Z-892, Z-881),
// counted so the load fails with cause read_error like on the Lua engine, never a truncated project that runs.
bool read_file(void *, const char *name, void (*sink)(void *s, std::string_view chunk), void *s)
{
  Runtime &rt = internal::runtime();
  tftp::Reader *reader = rt.files_ok && rt.files != nullptr ? rt.files->read_local(tftp::Volume::A, name) : nullptr;
  if (reader == nullptr)
  {
    return false;
  }
  char buf[kReadChunk];
  std::size_t at = 0;
  while (at < reader->size())
  {
    const std::size_t got = reader->read(at, reinterpret_cast<std::uint8_t *>(buf), sizeof buf);
    if (got == 0)
    {
      break;
    }
    sink(s, std::string_view(buf, got));
    at += got;
    supervisor::feed(supervisor::Task::Grenton);
  }
  const bool whole = at >= reader->size();
  reader->close();
  if (!whole)
  {
    rt.files->note_read_failure();
  }
  return whole;
}

// Host clock of the executor.
std::uint32_t now_ms(void *)
{
  return host_now_ms();
}

// The module list check (modules/catalog.cpp).
bool module_known(void *, std::uint32_t sn, std::uint32_t hw)
{
  return module_on_list(sn, hw);
}

// Catalogue type of a hardware type when the board compiles its family (board ModuleTypes, A-105).
const char *module_type(void *, std::uint8_t hw)
{
  const char *name = devices::type_name_of_hw(hw);
  return name != nullptr && board_model::module_type_compiled(board::kModuleTypes, name) ? name : nullptr;
}

// The remote call with the QoS of the executor's CLU object.
bool send_remote(void *, std::uint32_t ip, std::uint32_t session, const char *body)
{
  return send_remote_call(ip, session, body, lite().engine.qos());
}

// Firmware text, uptime, the panel clock, the CLU settings, the telnet levels and the emergency flag.
void status_input(void *, runtime::clu_object::StatusInput &in)
{
  const LiteState &l = lite();
  in.firmware = firmware_text();
  in.has_uptime = true;
  in.uptime_s = uptime::seconds();
  in.has_epoch = true;
  in.epoch = panel_epoch();
  in.ntp_server = l.ntp_server;
  in.time_zone = l.time_zone;
  in.telnet_level = l.telnet_level;
  in.telnet_dev_level = l.telnet_dev_level;
  in.emergency = internal::runtime().emergency_mode;
}

// Unix time of the panel (0 while not synchronised) and its uptime.
bool clock(void *, std::int64_t &epoch, std::uint32_t &uptime_s)
{
  epoch = panel_epoch();
  uptime_s = uptime::seconds();
  return true;
}

// a:\LOGS.ON check (clu/clu_host.cpp).
bool log_enabled(void *)
{
  return clu_log_enabled();
}

// One entry of a:\LOG.TXT (clu/clu_host.cpp).
bool log_append(void *, const char *text, std::size_t n)
{
  return clu_log_append(text, n);
}

// The text of a:\LOG.TXT into `buf` (at most `cap` bytes) and its whole length; false without the file.
bool log_read(void *, char *buf, std::size_t cap, std::size_t &len)
{
  Runtime &rt = internal::runtime();
  if (rt.files == nullptr || !rt.files_ok || !rt.files->clu_log_exists())
  {
    return false;
  }
  len = rt.files->clu_log_bytes();
  std::size_t at = 0;
  while (at < cap)
  {
    const std::size_t got = rt.files->read_clu_log(at, buf + at, cap - at);
    if (got == 0)
    {
      break;
    }
    at += got;
  }
  len = len > at ? len : at;
  return true;
}

// Console line of the CLU (print, "Log PRINT ONLY") at debug level.
void console(void *, const char *text)
{
  LOGD("clu", "%s", text);
}

// SetDateTime: the wall-clock read in the panel zone (clu_model local_wall_to_utc) set as the system time.
bool set_wall_time(void *, double wall)
{
  std::int64_t utc = 0;
  if (!clu_objects::clu::local_wall_to_utc(wall, utc))
  {
    return false;
  }
  timeval tv{};
  tv.tv_sec = static_cast<time_t>(utc);
  if (settimeofday(&tv, nullptr) != 0)
  {
    return false;
  }
  // The clock source and the board RTC follow (feature `rtc`, A-110; confirmed by the operator 2026-10-22).
  net::note_time_set();
  bsp::rtc_store_now();
  return true;
}

// NTPServer / TimeZone into the panel settings (clu/clu_host.cpp).
bool store_time(void *, const char *ntp_server, std::int64_t time_zone)
{
  return store_time_config(ntp_server, time_zone);
}

// TelnetLogLevel / TelnetLogLevelDev: kept in the glue state and given to the telnet queue.
void set_telnet_level(void *, bool dev, std::int8_t level)
{
  LiteState &l = lite();
  if (dev)
  {
    l.telnet_dev_level = level;
    internal::runtime().telnet.set_dev_level(level);
  }
  else
  {
    l.telnet_level = level;
    internal::runtime().telnet.set_user_level(level);
  }
}

// lSystem_ReadConfigTxt (emergency/bad_main.cpp).
bool config_opens(void *)
{
  return config_txt_opens(nullptr);
}

// The bad main.lua rule at SYSTEM.Init (emergency/bad_main.cpp).
void bad_main(void *)
{
  bad_main_at_init(nullptr);
}

// Watchdog feed of the timer catch-up.
void feed(void *)
{
  supervisor::feed(supervisor::Task::Grenton);
}

// Telnet logging of the CLU is on (the queue of port 23).
bool telnet_on(void *)
{
  return internal::runtime().telnet.enabled();
}

// One dated telnet line of the CLU (developer false) or the developer kind at `level` (the Storage overflow lines).
void telnet_line(void *, bool developer, std::int8_t level, const char *text)
{
  internal::runtime().telnet.log(developer ? telnetlog::Type::Developer : telnetlog::Type::Clu, level, true, "%s",
                                 text);
}

} // namespace

// The hook table.
static_engine::Platform lite_platform()
{
  static_engine::Platform p;
  p.allocate = &allocate;
  p.release = &release;
  p.read_file = &read_file;
  p.now_ms = &now_ms;
  p.module_known = &module_known;
  p.module_type = &module_type;
  p.send_remote = &send_remote;
  p.status_input = &status_input;
  p.clock = &clock;
  p.log_enabled = &log_enabled;
  p.log_append = &log_append;
  p.log_read = &log_read;
  p.console = &console;
  p.set_wall_time = &set_wall_time;
  p.store_time = &store_time;
  p.set_telnet_level = &set_telnet_level;
  p.config_txt_opens = &config_opens;
  p.bad_main_at_init = &bad_main;
  p.feed = &feed;
  p.telnet_on = &telnet_on;
  p.telnet_line = &telnet_line;
  return p;
}

// The board's limits (object slots, anomaly list, waiting bodies, line buffer, text bound), the engine tuning of
// app_config.h and the client report bound; the program tables themselves are sized by each load (operator
// 2026-10-19 RAM layout).
static_engine::Sizes lite_sizes()
{
  const board_model::Limits &l = board::kLimits;
  static_engine::Sizes s;
  s.objects = l.object_slots;
  s.anomalies = l.static_anomalies;
  s.text_step = cfg::kGrentonStaticTextStep;
  s.text_max = l.static_text_max;
  s.wait_text = cfg::kGrentonStaticWaitTextBytes;
  s.waits = l.static_waits;
  s.line_bytes = l.script_line_bytes;
  s.queue = cfg::kGrentonStaticEventQueue;
  s.events_per_pass = cfg::kGrentonStaticEventsPerPass;
  s.report_max = cfg::kGrentonClientReportMaxBytes;
  return s;
}

} // namespace grenton::internal
