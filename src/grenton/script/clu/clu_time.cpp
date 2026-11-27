// CLU features 22 NTPServer and 23 TimeZone are openClu settings (D-23): Object Manager sets them in OnInit, the web
// page in its form; config_store is the one source of truth.  Lua glue of the grenton task (src/grenton/script/, built
// only with Lua): the settings go to the Vm; the Vm's setter stores them through store_time_config() of the generic
// clu/clu_host.cpp.  Grenton task only.

#include "grenton/script/script.h"

#include "core/config_store.h"

namespace grenton::engine
{

// Passes the NTP server and the time zone of the settings to the Lua VM after the settings listener flagged a change.
// Grenton task.
void apply_settings()
{
  internal::Runtime &rt = internal::runtime();
  runtime::Vm *vm = internal::script().lua;
  if (vm == nullptr || !rt.time_dirty.exchange(false))
  {
    return;
  }
  const settings::Settings cfg = config_store::get();
  vm->set_time_values(cfg.ntp_server, cfg.time_zone);
}

} // namespace grenton::engine
