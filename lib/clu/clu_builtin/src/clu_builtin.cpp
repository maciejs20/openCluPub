// Purpose: registration of the built-in CLU_ZWAVE_2 object classes (clu_objects, modules_objects) through
// clu_registry, ahead of the board's extra registrations.

#include "clu_builtin.h"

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

namespace clu_builtin
{

// Registers the class plugins and modules (the Scheduler before the Thermostat: its tick runs first, so the
// recalculations it queues run in the same 100 ms step).  Every virtual class of the CLU 5.15.24 has its plugin
// since 0.2.27; an unknown class number gives nil (F-41).  false when the catalogue refuses one.
bool register_classes()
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

// The built-in classes first (once), then the board's extras; a null list with n > 0 registers nothing.
bool register_all(const clu_registry::Registration *extra, std::size_t n)
{
  if (extra == nullptr && n > 0)
  {
    return false;
  }
  static constexpr clu_registry::Registration kBuiltin[] = {&register_classes};
  return clu_registry::register_all(clu_registry::Identity::Clu, kBuiltin, 1) &&
         clu_registry::register_all(clu_registry::Identity::Clu, extra, n);
}

} // namespace clu_builtin
