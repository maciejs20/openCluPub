// Read-only JSON view of the GATE ALARM mapper for the web page (docs/gate-alarm/alarm.md 3.6, GET /api/gate-alarm):
// connection, counters, zones, scenes, inputs, outputs, problems, unsupported objects and the enabled controls.
// Written in pieces into a caller-provided sink, so the caller can stream or buffer it. No code ever appears. Pure
// function, no module state; called by the task that owns the Mapper.
#pragma once

#include "bewave_mapper.h"

#include <cstddef>
#include <cstdint>
#include <functional>

namespace bewave_map
{

// Receives one piece of the view text; returns false to stop (the view is then incomplete).
using ViewSink = std::function<bool(const char *text, std::size_t len)>;

// Data the mapper does not hold.
struct ViewExtras
{
  std::uint32_t oversize = 0;              // messages the gateway dropped before parsing
  const char *const *unsupported = nullptr; // om.lua names of the Jablotron objects (not supported, alarm.md 2.6)
  std::size_t unsupported_count = 0;
};

// Problem kinds of the "problems" list (alarm.md 3.2, 3.5, 2.5).
enum class ProblemKind : std::uint8_t
{
  OutsideRange,   // device id above 256
  NoFreeNr,       // zone or scene without a free number
  UsedByScenes,   // output device whose id belongs to the scene numbers while scenes are on
  NameTooLong,    // command topic of the current name does not fit
  NotPublishable, // name holds an MQTT wildcard
  NoSn,           // profile or scene message without sn (keyed by its name)
};

// JSON text of a problem kind ("outside_range", "no_free_nr", "used_by_scenes", "name_too_long",
// "not_publishable", "no_sn").
const char *problem_text(ProblemKind k);

// Writes the view of `m` to `sink`; times are seconds of the `now_ms` clock (uptime_s when it is the uptime in ms),
// null when the event never happened. Returns false when the sink stopped.
bool view_json(const Mapper &m, const ViewExtras &extras, const ViewSink &sink);

} // namespace bewave_map
