// Purpose: registration of the Grenton object classes of the panel identity (CLU: built-in classes and module
// plugins; GATE: only the classes the caller passes) into the runtime catalogue.

#include "clu_registry.h"

#include "calendar/calendar.h"
#include "clu/clu.h"
#include "event_scheduler/event_scheduler.h"
#include "io_din8/io_din8.h"
#include "module_obj/module_obj.h"
#include "pid/pid.h"
#include "presence/presence.h"
#include "push/push.h"
#include "remote/remote.h"
#include "scheduler/scheduler.h"
#include "statistics/statistics.h"
#include "storage/storage.h"
#include "sunrise/sunrise.h"
#include "thermostat/thermostat.h"
#include "timer/timer.h"
#include "value_io/value_io.h"

namespace clu_registry
{
namespace
{

// Built-in classes registered (set once, grenton task or native test thread).
bool s_ready = false;
// Extra registrations already done: the SmartPanel classes (CLU identity) or the GATE list (GATE CLU object, GATE
// Timer and the five Modbus classes of stages 29-31).
constexpr std::size_t kMaxExtra = 8;
Registration s_extra_done[kMaxExtra] = {};
std::size_t s_extra_count = 0;

// True when `fn` was already registered by an earlier call.
bool extra_done(Registration fn)
{
  for (std::size_t i = 0; i < s_extra_count; ++i)
  {
    if (s_extra_done[i] == fn)
    {
      return true;
    }
  }
  return false;
}

// Registers the extras not registered before; false when one fails or the record of done extras is full.
bool register_extras(const Registration *extra, std::size_t n)
{
  for (std::size_t i = 0; i < n; ++i)
  {
    if (extra[i] == nullptr || extra_done(extra[i]))
    {
      continue;
    }
    if (s_extra_count >= kMaxExtra || !extra[i]())
    {
      return false;
    }
    s_extra_done[s_extra_count++] = extra[i];
  }
  return true;
}

// Registers the class plugins and modules (the Scheduler before the Thermostat: its tick runs first, so the
// recalculations it queues run in the same 100 ms step).  false when the catalogue refuses one.
bool register_plugins()
{
  return clu_objects::clu::register_plugin() && modules_objects::io_din8::register_plugin() &&
         clu_objects::storage::register_plugin() && clu_objects::timer::register_plugin() &&
         clu_objects::remote::register_plugin() && clu_objects::module_obj::register_plugin() &&
         clu_objects::calendar::register_plugin() && clu_objects::scheduler::register_plugin() &&
         clu_objects::thermostat::register_plugin() && clu_objects::presence::register_plugin() &&
         clu_objects::pid::register_plugin() && clu_objects::sunrise::register_plugin() &&
         clu_objects::event_scheduler::register_plugin() && clu_objects::push::register_plugin() &&
         clu_objects::statistics::register_plugin() &&
         modules_objects::value_io::register_plugin();
}

} // namespace

// Registers all built-in object classes, virtual objects and module descriptors of the CLU identity (every virtual
// class of the CLU 5.15.24 has its plugin since 0.2.27; an unknown class number gives nil, F-41), then the extras.
// The GATE identity registers only its extras (GATE CLU object, GATE Timer, Modbus classes): no module classes.
bool register_all(Identity identity, const Registration *extra, std::size_t n)
{
  if (extra == nullptr && n > 0)
  {
    return false;
  }
  if (identity == Identity::Clu && !s_ready)
  {
    if (!register_plugins())
    {
      return false;
    }
    s_ready = true;
  }
  return register_extras(extra, n);
}

// The CLU identity with the board's extras.
bool register_all(const Registration *extra, std::size_t n)
{
  return register_all(Identity::Clu, extra, n);
}

// Returns the IP address declared in the CLU constructor during script loading.
std::uint32_t declared_clu_ip_u32()
{
  return clu_objects::clu::get_declared_ip_u32();
}

// Clears the stored declared CLU IP address.
void reset_declared_clu_ip()
{
  clu_objects::clu::reset_declared_ip();
}

} // namespace clu_registry
