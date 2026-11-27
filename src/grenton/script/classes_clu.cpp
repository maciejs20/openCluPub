// Class set of the CLU_ZWAVE_2 identity of the grenton module (scripts/build/features.py "clu_classes": Lua on, not
// a GATE ALARM image): the built-in classes (lib/clu/clu_builtin) and the SmartPanel classes.  App task, from
// engine::prepare().

#include "grenton/script/script.h"

#include "clu_builtin.h"
#include "smartpanel_objects.h"

namespace grenton::internal
{

// Registers the built-in classes and the SmartPanel class catalogue (PANEL, PANEL_PAGE, PANEL_BUTTON, sensors). The
// SmartPanel classes are registered on every board: the CLU knows them even when its SmartPanel module is off the
// bus, so a project with PANEL objects loads with the module object Connected = false (A-10); only the panel hooks
// (screen, input, snapshot) need the feature.  Returns false when the catalogue refused one.
bool register_clu_classes()
{
  static constexpr clu_registry::Registration kExtra[] = {smartpanel::register_plugin};
  return clu_builtin::register_all(kExtra, sizeof kExtra / sizeof kExtra[0]);
}

} // namespace grenton::internal
