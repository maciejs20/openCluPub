#pragma once

// Port lookup shared by the plugins of the cluplug task (ESP32, PCF857x): which module port of the output snapshot
// names a plugin channel ("<plugin>/<channel>"), the DOUT value it drives and the DIN it feeds with the data of the
// module input filter.  Internal header of the plugins module, not API for the rest of the firmware.
//
// Threads: cluplug task only (reads the snapshot copy the ESP32 plugin owns).

#include <cstdint>

#include "channel_binding.h"
#include "din_module_filter.h"
#include "grenton/grenton.h"

namespace plugins::port_lookup
{

// The DIN a channel drives, and what the module filter needs of it (the module type's filter kind, the Inertion
// byte and its send counter from the snapshot).
struct DinTarget
{
  uint32_t sn;
  uint8_t number;
  bool has_kind;
  din_module_filter::FilterKind kind;
  uint8_t inertia;
  uint8_t inertia_seq;
};

// Starts a new binding generation of the snapshot copy (Z-771): every PortHint is stale from now on.  The ESP32
// plugin, which owns the copy, calls it when it copied a snapshot with changed bindings or when a copy failed (the
// copy may be empty then).
void bindings_changed();

// Finds the port whose target names `channel_id` of `plugin_id` in `snap` (nullptr = no snapshot); one port per
// channel, the first in module and port order.  false when no port names it.  With `hint` (the caller's per-channel
// PortHint) a lookup in the same binding generation reads the place from the hint; a stale hint is filled again.
bool find_port(const grenton::PortOutputsSnapshot *snap, const char *plugin_id, const char *channel_id,
               const grenton::devices::OutputModule *&mod, uint8_t &position, PortHint *hint = nullptr);

// Lua value of the DOUT port that names the channel.  false when no output port names it.  `hint` as in find_port().
bool output_value(const grenton::PortOutputsSnapshot *snap, const char *plugin_id, const char *channel_id,
                  int32_t &value, PortHint *hint = nullptr);

// Module input driven by the channel: SN and the DIN number within its class (F-36), with the filter data of its
// module.  false when no DIN port names the channel.  `hint` as in find_port().
bool find_din(const grenton::PortOutputsSnapshot *snap, const char *plugin_id, const char *channel_id,
              DinTarget &target, PortHint *hint = nullptr);

// EdgePostFn for edge_submit(): offers the merged event to the DIN of `context` (a DinTarget).  true when queued.
bool post_edge(void *context, bool value, uint8_t edges);

} // namespace plugins::port_lookup
