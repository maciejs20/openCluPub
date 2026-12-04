// PCF857x expander plugin (see pcf857x_plugin.h): instances, own I2C buses, the port read of a pin sample, inputs
// through the module filter, outputs by the output policy, chip errors and the published view.
//
// Slots: board device d in slot d, operator expander pcf<n> in slot device_count + n - 1.  Each instance's run state
// (Inst, about 0.5 KB) is allocated in PSRAM when it starts and freed when it stops; the work memory is one PSRAM
// block allocated on the first instance or bus and kept.  The input ports are read on the pin sample passes of the
// cluplug task (every cfg::kPinSampleMs, operator 2026-10-19, Z-752; before 0.5.6 by the dinsamp task).
//
// Thread safety: Inst, Work and every s_ variable belong to the cluplug task.  Lock order of a transfer: the bus
// mutex only (board bus: i2c_bus's own mutex, the last in every order).

#include "plugins/pcf857x/pcf857x_plugin.h"

#include <Arduino.h>
#include <driver/gpio.h>
#include <esp_sleep.h>

#include <cstdio>
#include <cstring>
#include <new>

#include "app/app_config.h"
#include "board_expander.h"
#include "bsp/board.h"
#include "channel_binding.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "din_channel_filter.h"
#include "edge_merge.h"
#include "grenton/grenton.h"
#include "grenton_devices.h"
#include "output_policy.h"
#include "pcf_model.h"
#include "pin_clock.h"
#include "plugins/host/long_work.h"
#include "plugins/host/port_lookup.h"
#include "plugins/pcf857x/own_i2c.h"
#include "plugins/pcf857x/pcf857x_internal.h"
#include "plugins/pcf857x/pcf857x_view.h"
#include "plugins/registry.h"
#include "target_parse.h"

namespace plugins::pcf857x
{
namespace detail
{

Work *s_w = nullptr;
Inst *s_inst[kSlots] = {};
bool s_started = false;
bool s_from_sleep = false;
uint16_t s_seen_rev = 0;
uint32_t s_seen_gen = 0xFFFFFFFFu;
uint32_t s_checked_targets = 0xFFFFFFFFu;
bool s_lua_loaded = false;
uint32_t s_lua_loads = 0;
bool s_force_apply = false;
bool s_buses_pending = false;

} // namespace detail

using namespace detail;

namespace
{

namespace devices = grenton::devices;
using port_lookup::DinTarget;

// A board device title is copied whole into Inst::name and ExpanderView::name (Z-761): no runtime cut is possible.
static_assert(pcf_titles_fit(board::kSpec.devices, board::kSpec.device_count, kPcfNameMax),
              "a board expander title is longer than kPcfNameMax");

constexpr const char *kTag = "pcf857x";

static_assert(board::kSpec.device_count + kBuildExpanderPlugins <= kSlots,
              "cfg::kPcfMaxInstances must hold every board device and every operator expander");
static_assert(kBuildExpanderPlugins <= board_model::kMaxExpanders, "operator expanders beyond the list storage");

// Allocates the work memory once.  false (logged) when PSRAM and SRAM have no block.
bool ensure_work()
{
  if (s_w != nullptr)
  {
    return true;
  }
  void *mem = psram::allocate(sizeof(Work), "pcf857x state", kTag);
  note_no_memory(kNoMemoryWorkBit, mem == nullptr);
  if (mem == nullptr)
  {
    LOGE(kTag, "state alloc failed (%u B): expanders off", static_cast<unsigned>(sizeof(Work)));
    return false;
  }
  s_w = new (mem) Work();
  return true;
}

// Module port direction as the binding check sees it (value ports fit no expander channel).
PortDir dir_of(devices::PortKind kind)
{
  switch (kind)
  {
  case devices::PortKind::In: return PortDir::In;
  case devices::PortKind::Out: return PortDir::Out;
  case devices::PortKind::Value:
  case devices::PortKind::ValueOut:
    break;
  }
  return PortDir::Value;
}

// Slot of the instance named by the plugin part of `target`, or -1.
int slot_of_target(const char *target)
{
  TargetParts parts;
  if (target == nullptr || target[0] == '\0' || parse_target(target, parts) != TargetParseError::Ok)
  {
    return -1;
  }
  for (uint8_t s = 0; s < kSlots; ++s)
  {
    if (s_inst[s] != nullptr && std::strcmp(s_inst[s]->pi.id, parts.plugin) == 0)
    {
      return s;
    }
  }
  return -1;
}

// Binding issue of one port bound to an instance: its channels as refs (din / dout; an off channel or an instance
// without I/O is disabled), then check_binding().
BindingIssue binding_issue(const Inst &in, const char *target, PortDir dir)
{
  ChannelRef refs[kPcfMaxChannels];
  for (uint8_t b = 0; b < in.pi.count; ++b)
  {
    refs[b].id = in.ch[b].id;
    refs[b].kind = has_bit(in.pi.out_mask, b) ? ChannelKind::DigitalOut : ChannelKind::DigitalIn;
    refs[b].enabled = in.active && (has_bit(in.pi.in_mask, b) || has_bit(in.pi.out_mask, b));
  }
  return check_binding(target, dir, in.pi.id, refs, in.pi.count);
}

// Checks every binding of the snapshot to an instance and keeps the issues for the view; logs a count change.
void check_bindings(const grenton::PortOutputsSnapshot *snap)
{
  BindingIssues &issues = s_w->pub.issues;
  const uint8_t before = issues.count();
  issues.clear();
  for (uint8_t m = 0; snap != nullptr && m < snap->count; ++m)
  {
    const devices::OutputModule &mod = snap->modules[m];
    for (uint8_t p = 0; p < mod.port_count; ++p)
    {
      const int slot = slot_of_target(mod.target[p]);
      devices::PortView port;
      if (slot < 0 || !devices::port_at(mod.type, p, port))
      {
        continue;
      }
      const BindingIssue issue = binding_issue(*s_inst[slot], mod.target[p], dir_of(port.kind));
      if (issue == BindingIssue::None)
      {
        continue;
      }
      BindingIssueView v;
      v.sn = mod.sn;
      v.port = port.id;
      std::snprintf(v.target, sizeof v.target, "%s", mod.target[p]);
      v.issue = issue;
      issues.add(v);
    }
  }
  if (issues.count() != before)
  {
    LOGW(kTag, "expander bindings with an irregularity: %u", static_cast<unsigned>(issues.count()));
  }
}

// Port that names channel `b` of `in` for the view (module and port id).
void port_of(const grenton::PortOutputsSnapshot *snap, const Inst &in, Chan &c)
{
  const devices::OutputModule *mod = nullptr;
  uint8_t p = 0;
  devices::PortView port;
  c.sn = 0;
  c.port = "";
  if (port_lookup::find_port(snap, in.pi.id, c.id, mod, p, &c.hint) && devices::port_at(mod->type, p, port))
  {
    c.sn = mod->sn;
    c.port = port.id;
  }
}

// Input bindings of `in`: a new DIN or module type resets the module filter (on the pin sample grid), the Inertion
// byte is applied once per send.
void update_inputs(Inst &in, const grenton::PortOutputsSnapshot *snap)
{
  for (uint8_t b = 0; b < in.pi.count; ++b)
  {
    Chan &c = in.ch[b];
    port_of(snap, in, c);
    if (!has_bit(in.pi.in_mask, b))
    {
      continue;
    }
    DinTarget t{};
    c.bound = port_lookup::find_din(snap, in.pi.id, c.id, t, &c.hint);
    const bool filtered = c.bound && t.has_kind;
    if (filtered && (!c.filtered || c.target.sn != t.sn || c.target.number != t.number || c.target.kind != t.kind))
    {
      din_filter_bind(c.dinf, t.kind, cfg::kPinSampleMs);
    }
    c.filtered = filtered;
    c.target = t;
    if (filtered)
    {
      din_filter_inertia(c.dinf, t.inertia, t.inertia_seq);
    }
  }
}

// One pin sample of channel `b` from the port word: through the module filter (a filtered DIN) or straight as a
// change.  Returns true when an event was offered.
bool feed_sample(Inst &in, uint8_t b, uint16_t word)
{
  Chan &c = in.ch[b];
  const bool level = pcf_level(word, b, has_bit(in.pi.invert_mask, b));
  const bool changed = level != c.level;
  c.level = level;
  bool post = false;
  if (c.filtered && din_filter_sample(c.dinf, level, post))
  {
    edge_submit(c.edge, true, post, &port_lookup::post_edge, &c.target);
    return true;
  }
  if (!c.filtered && c.bound && changed)
  {
    edge_submit(c.edge, true, level, &port_lookup::post_edge, &c.target);
    return true;
  }
  return false;
}

// On a pin sample pass reads the port and feeds every input channel; a kept event (failed insert) is offered again,
// an unbound channel drops its edge.
void read_inputs(Inst &in, uint32_t now_ms, bool pin_sample)
{
  if (!in.active || in.pi.in_mask == 0)
  {
    return;
  }
  uint16_t offered = 0;
  uint16_t word = 0;
  if (pin_sample && read_port(in, now_ms, word))
  {
    for (uint8_t b = 0; b < in.pi.count; ++b)
    {
      if (has_bit(in.pi.in_mask, b) && feed_sample(in, b, word))
      {
        offered = static_cast<uint16_t>(offered | (1u << b));
      }
    }
  }
  for (uint8_t b = 0; b < in.pi.count; ++b)
  {
    Chan &c = in.ch[b];
    if (!has_bit(in.pi.in_mask, b) || has_bit(offered, b))
    {
      continue;
    }
    if (c.bound)
    {
      edge_submit(c.edge, false, false, &port_lookup::post_edge, &c.target);
      continue;
    }
    bool value = false;
    uint8_t edges = 0;
    edge_merge_take(c.edge, value, edges);
  }
}

// Drives the outputs of `in` from the snapshot: each output channel gets the value of its DOUT, off without one.
void apply_outputs(Inst &in, const grenton::PortOutputsSnapshot *snap, uint32_t now_ms)
{
  if (!in.active || in.pi.out_mask == 0)
  {
    return;
  }
  uint16_t levels = 0;
  for (uint8_t b = 0; b < in.pi.count; ++b)
  {
    if (!has_bit(in.pi.out_mask, b))
    {
      continue;
    }
    int32_t value = 0;
    OutputInput oi;
    oi.event = OutputEvent::LuaApply;
    oi.port_seen = port_lookup::output_value(snap, in.pi.id, in.ch[b].id, value, &in.ch[b].hint);
    oi.port_value = value;
    in.ch[b].has_lua = oi.port_seen;
    if (output_action(oi).level)
    {
      levels = static_cast<uint16_t>(levels | (1u << b));
    }
  }
  write_levels(in, levels, now_ms);
}

// Lua state change of the module filters (like the ESP32 plugin): an unload resets every filter to the module's
// power-up state, a load offers every filtered level once; an unload also stops showing Lua as driving.
void lua_changed(bool unloaded, bool loaded)
{
  for (Inst *in : s_inst)
  {
    for (uint8_t b = 0; in != nullptr && b < in->pi.count; ++b)
    {
      Chan &c = in->ch[b];
      if (unloaded)
      {
        c.has_lua = false;
      }
      if (c.filtered && unloaded)
      {
        din_filter_lua_unloaded(c.dinf);
      }
      if (c.filtered && loaded)
      {
        din_filter_lua_loaded(c.dinf);
      }
    }
  }
}

// View of one instance.
void fill_view(const Inst &in, ExpanderView &v)
{
  std::snprintf(v.id, sizeof v.id, "%s", in.pi.id);
  std::snprintf(v.name, sizeof v.name, "%s", in.name);
  std::snprintf(v.bus, sizeof v.bus, "%s", in.pi.bus);
  v.builtin = in.pi.builtin;
  v.state = in.state;
  v.addr = in.pi.addr;
  v.int_gpio = in.pi.int_gpio;
  v.count = in.pi.count;
  for (uint8_t b = 0; b < kPcfMaxChannels; ++b)
  {
    v.ch[b] = ExpanderChannelView{};
  }
  for (uint8_t b = 0; b < in.pi.count; ++b)
  {
    const Chan &c = in.ch[b];
    ExpanderChannelView &cv = v.ch[b];
    std::snprintf(cv.id, sizeof cv.id, "%s", c.id);
    cv.mode = has_bit(in.pi.out_mask, b) ? PcfMode::Dout : has_bit(in.pi.in_mask, b) ? PcfMode::Din : PcfMode::Off;
    cv.invert = has_bit(in.pi.invert_mask, b);
    cv.value = cv.mode == PcfMode::Dout ? has_bit(in.levels, b) : c.level;
    cv.bound = c.sn != 0;
    cv.sn = c.sn;
    cv.port = c.port;
  }
}

// Builds the published copy (instances, faults, issues, own buses) and hands it over.
void publish_all()
{
  Published &p = s_w->pub;
  uint8_t faults = 0;
  for (uint8_t s = 0; s < kSlots; ++s)
  {
    p.used[s] = s_inst[s] != nullptr;
    if (s_inst[s] == nullptr)
    {
      continue;
    }
    fill_view(*s_inst[s], p.inst[s]);
    const PcfState st = s_inst[s]->state;
    faults = static_cast<uint8_t>(faults + (st == PcfState::NoAck || st == PcfState::PinConflict ||
                                            st == PcfState::AddrConflict ? 1 : 0));
  }
  p.bus_count = s_w->cfg.i2c_count;
  for (uint8_t i = 0; i < p.bus_count; ++i)
  {
    OwnI2cView &b = p.buses[i];
    std::snprintf(b.id, sizeof b.id, "%s", s_w->cfg.i2c[i].id);
    b.enabled = s_w->cfg.i2c[i].enabled;
    b.running = own_i2c::running(i);
    b.failed = s_w->bus_failed[i];
    b.pin_conflict = s_w->bus_conflict[i];
    faults = static_cast<uint8_t>(faults + (b.failed ? 1 : 0));
  }
  p.fault_count = faults;
  publish(p);
}

// One pass of one instance: bindings after a snapshot change, outputs (every DOUT write changes the snapshot
// generation, so an equal value is applied too; nothing is written without Lua), inputs (port read on a pin sample
// pass), the configuration check of a TCA9554, chip state.
void poll_instance(Inst &in, const grenton::PortOutputsSnapshot *snap, bool snap_changed, uint32_t now_ms,
                   bool pin_sample)
{
  if (snap_changed)
  {
    update_inputs(in, snap);
  }
  if ((snap_changed || s_force_apply) && s_lua_loaded)
  {
    apply_outputs(in, snap, now_ms);
  }
  read_inputs(in, now_ms, pin_sample);
  check_config(in, now_ms);
  update_state(in, now_ms);
}

// Reads the saved bus lists and applies them; the revision is consumed only when the copy succeeded.  On a failed
// copy the running expanders stay as they are (the board defaults are applied only at the first start, when nothing
// runs yet) and the next poll tries again.  cluplug task.
void load_buses(uint32_t now_ms)
{
  const uint16_t rev = board_rev();
  s_buses_pending = !buses_saved(s_w->next);
  if (s_buses_pending)
  {
    if (!s_started)
    {
      apply_buses(s_w->next, now_ms);
    }
    return;
  }
  s_seen_rev = rev;
  apply_buses(s_w->next, now_ms);
}

} // namespace

// The board devices, then the bus files.
void init()
{
  if (!ensure_work())
  {
    return;
  }
  // A wake from deep sleep exists only on a board with the feature; elsewhere the wake query and the latch read are
  // not built (Z-803, Z-933 U-02).
  s_from_sleep = false;
  if constexpr (board::kFeatures.deep_sleep)
  {
    s_from_sleep = esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_UNDEFINED;
  }
  const auto now = static_cast<uint32_t>(millis());
  for (uint8_t d = 0; d < board::kSpec.device_count; ++d)
  {
    PcfInstance pi;
    if (pcf_builtin_instance(board::kSpec.devices[d], pi))
    {
      start_instance(d, pi, board::kSpec.devices[d].title, own_i2c::kBoardBus, PcfState::Ok, now);
    }
    else
    {
      LOGW(kTag, "%s: device kind not driven by this plugin", board::kSpec.devices[d].id);
    }
  }
  load_buses(now);
  s_started = true;
  s_from_sleep = false;
  publish_all();
}

// Stages: configuration, scan, Lua state, snapshot (bindings, outputs), inputs and chip state, view.
void poll(uint32_t now_ms, bool lua_loaded, uint32_t lua_loads, bool pin_sample)
{
  if (s_w == nullptr)
  {
    return;
  }
  if (s_buses_pending || board_rev() != s_seen_rev)
  {
    // Bus files read, buses and expanders restarted: long work, below httpd (Z-770).
    const host::LongWorkGuard low;
    load_buses(now_ms);
  }
  own_i2c::service_scan();
  own_i2c::release_stopped();
  const bool reloaded = lua_loads != s_lua_loads;
  s_lua_loads = lua_loads;
  lua_changed((!lua_loaded && s_lua_loaded) || (reloaded && lua_loaded && s_lua_loaded),
              lua_loaded && (reloaded || !s_lua_loaded));
  s_force_apply = s_force_apply || (lua_loaded && !s_lua_loaded);
  s_lua_loaded = lua_loaded;
  uint32_t gen = 0;
  uint32_t targets = 0;
  const grenton::PortOutputsSnapshot *snap = builtin_esp32().outputs_snapshot(gen, targets);
  const bool snap_changed = gen != s_seen_gen;
  s_seen_gen = gen;
  // The binding sequence of the ESP32 plugin's copy, not a fresh reading: a rebuild after that copy must not mark
  // the old layout as checked (Z-863 A4-04).
  if (snap_changed && bindings_stale(s_checked_targets, targets))
  {
    check_bindings(snap);
  }
  for (uint8_t s = 0; s < kSlots; ++s)
  {
    if (s_inst[s] != nullptr)
    {
      poll_instance(*s_inst[s], snap, snap_changed, now_ms, pin_sample);
    }
  }
  s_force_apply = s_force_apply && !s_lua_loaded;
  publish_all();
}

// The plugin part names a running or stopped instance.
bool owns_target(const char *target)
{
  return slot_of_target(target) >= 0;
}

} // namespace plugins::pcf857x
