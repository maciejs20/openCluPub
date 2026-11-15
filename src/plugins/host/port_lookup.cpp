// Port lookup of the cluplug plugins (see port_lookup.h): walks the output snapshot copy for the port that names a
// channel (or reads its place from the caller's hint within one binding generation, Z-771) and reads its DOUT value
// or its DIN with the module filter data.

#include "plugins/host/port_lookup.h"

#include "channel_binding.h"
#include "din_channel_filter.h"
#include "grenton_devices.h"
#include "plugins/plugins.h"

namespace plugins::port_lookup
{

namespace devices = grenton::devices;

namespace
{
// Binding generation of the snapshot copy (cluplug task only); UINT32_MAX is never used, it marks a fresh hint.
uint32_t s_gen = 0;

// Every module, every port, first match; `module` and `port` get the place.
bool scan_port(const grenton::PortOutputsSnapshot &snap, const char *plugin_id, const char *channel_id,
               uint8_t &module, uint8_t &port)
{
  for (uint8_t m = 0; m < snap.count; ++m)
  {
    for (uint8_t p = 0; p < snap.modules[m].port_count; ++p)
    {
      if (target_names_channel(snap.modules[m].target[p], plugin_id, channel_id))
      {
        module = m;
        port = p;
        return true;
      }
    }
  }
  return false;
}
} // namespace

// Next generation, skipping the fresh-hint mark.
void bindings_changed()
{
  ++s_gen;
  if (s_gen == UINT32_MAX)
  {
    s_gen = 0;
  }
}

// The hint's place within its generation, else a scan that fills the hint.
bool find_port(const grenton::PortOutputsSnapshot *snap, const char *plugin_id, const char *channel_id,
               const devices::OutputModule *&mod, uint8_t &position, PortHint *hint)
{
  if (snap == nullptr)
  {
    return false;
  }
  if (hint != nullptr)
  {
    const uint8_t ports = hint->module < snap->count ? snap->modules[hint->module].port_count : 0;
    if (port_hint_usable(*hint, s_gen, snap->count, ports))
    {
      if (hint->found)
      {
        mod = &snap->modules[hint->module];
        position = hint->port;
      }
      return hint->found;
    }
  }
  uint8_t m = 0;
  uint8_t p = 0;
  const bool found = scan_port(*snap, plugin_id, channel_id, m, p);
  if (hint != nullptr)
  {
    *hint = PortHint{s_gen, m, p, found};
  }
  if (found)
  {
    mod = &snap->modules[m];
    position = p;
  }
  return found;
}

// The port must be a DOUT (PortKind::Out).
bool output_value(const grenton::PortOutputsSnapshot *snap, const char *plugin_id, const char *channel_id,
                  int32_t &value, PortHint *hint)
{
  const devices::OutputModule *mod = nullptr;
  uint8_t p = 0;
  if (!find_port(snap, plugin_id, channel_id, mod, p, hint))
  {
    return false;
  }
  devices::PortView port;
  if (!devices::port_at(mod->type, p, port) || port.kind != devices::PortKind::Out)
  {
    return false;
  }
  value = mod->value[p];
  return true;
}

// The snapshot is indexed by the port position; the Lua object is numbered within its class (F-36).
bool find_din(const grenton::PortOutputsSnapshot *snap, const char *plugin_id, const char *channel_id,
              DinTarget &target, PortHint *hint)
{
  const devices::OutputModule *mod = nullptr;
  uint8_t p = 0;
  if (!find_port(snap, plugin_id, channel_id, mod, p, hint))
  {
    return false;
  }
  devices::ObjectClass object_class = devices::ObjectClass::Dout;
  uint8_t number = 0;
  if (!devices::object_of_port(mod->type, p, object_class, number) || object_class != devices::ObjectClass::Din)
  {
    return false;
  }
  target.sn = mod->sn;
  target.number = number;
  target.has_kind = din_filter_kind(mod->type, target.kind);
  target.inertia = mod->inertia[p];
  target.inertia_seq = mod->inertia_seq[p];
  return true;
}

// deliver_input() with the target's DIN.
bool post_edge(void *context, bool value, uint8_t edges)
{
  const DinTarget *target = static_cast<const DinTarget *>(context);
  return deliver_input(target->sn, target->number, value, edges);
}

} // namespace plugins::port_lookup
