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
#include "plugins/pcf857x/pcf857x_view.h"
#include "plugins/registry.h"
#include "target_parse.h"

namespace plugins::pcf857x
{
namespace
{

namespace devices = grenton::devices;
using port_lookup::DinTarget;

// A board device title is copied whole into Inst::name and ExpanderView::name (Z-761): no runtime cut is possible.
static_assert(pcf_titles_fit(board::kSpec.devices, board::kSpec.device_count, kPcfNameMax),
              "a board expander title is longer than kPcfNameMax");

constexpr const char *kTag = "pcf857x";

// Logs a failed GPIO driver call `what` on `gpio` with the IDF error name; returns true when it succeeded.  The pin
// stays as the driver left it (the channel shows its last state).  Caller's task.
bool check_gpio(esp_err_t err, const char *what, int gpio)
{
  if (err != ESP_OK)
  {
    LOGW(kTag, "%s(GPIO%d) failed: %s", what, gpio, esp_err_to_name(err));
    return false;
  }
  return true;
}

static_assert(board::kSpec.device_count + kBuildExpanderPlugins <= kSlots,
              "cfg::kPcfMaxInstances must hold every board device and every operator expander");
static_assert(kBuildExpanderPlugins <= board_model::kMaxExpanders, "operator expanders beyond the list storage");

// Run state of one channel (cluplug task).
struct Chan
{
  char id[kPcfChannelIdMax + 1] = {};
  DinChannelFilter dinf;
  EdgeMergeState edge;
  DinTarget target{};
  bool level = false;      // din: last sample level; dout: level driven
  bool has_lua = false;    // dout: a DOUT port names the channel and Lua is loaded
  bool bound = false;      // din: a DIN names it
  bool filtered = false;   // din: bound to a module with a module filter
  uint32_t sn = 0;         // module of the port that names the channel (view)
  const char *port = "";
  PortHint hint;           // place of that port in the snapshot copy (port_lookup, Z-771)
};

// Run state of one instance (PSRAM, allocated on start).
struct Inst
{
  PcfInstance pi;
  char name[kPcfNameMax + 1] = {};
  uint8_t bus = own_i2c::kBoardBus;
  PcfState state = PcfState::Off;
  bool active = false;          // I/O runs (state ok or no_ack)
  bool write_failed = false;    // the chip refused the last write (NACK, bus error, bus stopped)
  bool write_pending = false;   // the bus stayed busy: the write goes again on the retry grid, not a chip fault
  uint32_t last_write_try = 0;
  uint16_t levels = 0;          // logical output levels (bit = channel)
  // Input port: the last word read, whether one was read, whether the last read failed (NACK, bus error) and the
  // time of the last read attempt (INT-gated / retry decision of pcf_model).
  uint16_t word = 0;
  bool has_word = false;
  bool read_failed = false;
  uint32_t last_try = 0;
  Chan ch[kPcfMaxChannels];
};

// Work memory of the plugin (PSRAM, allocated once).
struct Work
{
  board_model::BusesConfig cfg;   // bus configuration in effect
  board_model::BusesConfig next;  // scratch for a new one
  bool bus_failed[board_model::kMaxI2cBuses] = {};
  bool bus_conflict[board_model::kMaxI2cBuses] = {}; // not started for a pin conflict (Z-874 A4-03)
  Published pub;
};

Work *s_w = nullptr;
Inst *s_inst[kSlots] = {};
bool s_started = false;
// The instances started by init() follow a deep-sleep wake (wake cause set): they keep the chip's latch.
bool s_from_sleep = false;
uint16_t s_seen_rev = 0;
uint32_t s_seen_gen = 0xFFFFFFFFu;
// Binding sequence (grenton::port_targets_seq) of the last binding check (Z-771): a snapshot copy after a DOUT value
// change keeps the bindings; new bus lists force the next check.  cluplug task only.
uint32_t s_checked_targets = 0xFFFFFFFFu;
bool s_lua_loaded = false;
uint32_t s_lua_loads = 0;
bool s_force_apply = false;
// The saved bus lists could not be copied (copy_saved timeout): the next poll reads them again.
bool s_buses_pending = false;
uint8_t s_issue_count = 0;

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

// Port read of a pin sample (cluplug task): the INT-gated / retry decision of pcf_model, then at most one read with
// the bus mutex only tried (cfg::kPcfReadLockWaitMs).  A busy bus keeps the last word; a NACK or bus error marks the
// chip failed (the last word stays the sample, so the bound DIN sees no change).  Returns true with `word` when the
// instance has a word.
bool read_port(Inst &in, uint32_t now_ms, uint16_t &word)
{
  const bool has_int = in.pi.int_gpio != kPcfNoGpio;
  // A pin read only: far below the 1 ms the INT check may take.
  const bool int_low = has_int && gpio_get_level(static_cast<gpio_num_t>(in.pi.int_gpio)) == 0;
  const PcfSampleAction act =
      pcf_sample_action(has_int, int_low, in.has_word, in.read_failed, now_ms, in.last_try, cfg::kPcfRetryMs);
  if (act == PcfSampleAction::Read)
  {
    in.last_try = now_ms;
    uint8_t buf[2] = {};
    const size_t len = in.pi.count > 8 ? 2u : 1u;
    supervisor::mark(supervisor::Task::CluPlug, supervisor::Stage::CluPlugI2c);
    const i2c_bus::Result r = own_i2c::read(in.bus, in.pi.addr, buf, len, cfg::kPcfReadLockWaitMs);
    if (r == i2c_bus::Result::Ok)
    {
      in.word = static_cast<uint16_t>(buf[0] | (len == 2 ? buf[1] << 8 : 0xFF00));
      in.has_word = true;
      in.read_failed = false;
    }
    else if (r == i2c_bus::Result::Nack || r == i2c_bus::Result::Error)
    {
      in.read_failed = true;
    }
  }
  if (act == PcfSampleAction::Skip || !in.has_word)
  {
    return false;
  }
  word = in.word;
  return true;
}

// True for a bit of `mask`.
bool has_bit(uint16_t mask, uint8_t bit)
{
  return (mask & (1u << bit)) != 0;
}

// Writes the logical levels `levels` of the output channels (inputs and unused pins high) on every call, also an
// equal word (every DOUT write reaches the chip).  A NACK or bus error starts the once-per-second retry.
void write_levels(Inst &in, uint16_t levels, uint32_t now_ms)
{
  in.levels = levels;
  const uint16_t word = pcf_write_word(in.pi.count, in.pi.out_mask, levels, in.pi.invert_mask);
  const uint8_t buf[2] = {static_cast<uint8_t>(word & 0xFFu), static_cast<uint8_t>(word >> 8)};
  supervisor::mark(supervisor::Task::CluPlug, supervisor::Stage::CluPlugI2c);
  const i2c_bus::Result r = own_i2c::write(in.bus, in.pi.addr, buf, in.pi.count > 8 ? 2u : 1u);
  in.last_write_try = now_ms;
  in.write_pending = r == i2c_bus::Result::Busy;
  if (!in.write_pending)
  {
    in.write_failed = r != i2c_bus::Result::Ok;
  }
}

// Bus index of bus id `bus` in `cfg` (own_i2c::kBoardBus for "board"), or -1 when the bus is not configured.
int bus_index(const board_model::BusesConfig &cfg, const char *bus)
{
  if (std::strcmp(bus, "board") == 0)
  {
    return board::kHasBoardI2c ? own_i2c::kBoardBus : -1;
  }
  for (uint8_t i = 0; i < cfg.i2c_count; ++i)
  {
    if (std::strcmp(cfg.i2c[i].id, bus) == 0)
    {
      return i;
    }
  }
  return -1;
}

// Starts slot `slot` with instance `pi`: conflict states stay without I/O; otherwise the outputs go off (inactive
// level by polarity, inputs high) and the inputs are read from the next pin sample pass on.
void start_instance(uint8_t slot, const PcfInstance &pi, const char *name, int bus, PcfState conflict,
                    uint32_t now_ms)
{
  void *mem = psram::allocate(sizeof(Inst), "pcf857x instance", kTag);
  note_no_memory(slot, mem == nullptr);
  if (mem == nullptr)
  {
    LOGE(kTag, "%s: alloc failed, not started", pi.id);
    return;
  }
  Inst *in = new (mem) Inst();
  s_inst[slot] = in;
  in->pi = pi;
  std::snprintf(in->name, sizeof in->name, "%s", name);
  for (uint8_t b = 0; b < pi.count; ++b)
  {
    pcf_channel_id(pi, b, in->ch[b].id, sizeof in->ch[b].id);
  }
  const bool bus_up = bus == own_i2c::kBoardBus || (bus >= 0 && own_i2c::running(static_cast<uint8_t>(bus)));
  in->bus = bus >= 0 ? static_cast<uint8_t>(bus) : own_i2c::kBoardBus;
  in->state = conflict != PcfState::Ok ? conflict : (bus_up ? PcfState::Ok : PcfState::Off);
  if (in->state != PcfState::Ok)
  {
    LOGW(kTag, "%s not started: %s", pi.id, pcf_state_name(in->state));
    return;
  }
  in->active = true;
  // Power-up: every output off (output_policy PowerUp); after a deep-sleep wake the chip kept its latch, which is the
  // current state (decision 2026-10-09, 4.6): read it and write nothing (pcf_model pcf_output_start).
  uint8_t latch[2] = {0xFF, 0xFF};
  bool latch_ok = false;
  if constexpr (board::kFeatures.deep_sleep)
  {
    latch_ok = s_from_sleep && pi.out_mask != 0 &&
               own_i2c::read(in->bus, pi.addr, latch, pi.count > 8 ? 2u : 1u, cfg::kOwnI2cLockWaitMs) ==
                   i2c_bus::Result::Ok;
  }
  const PcfOutputStart st = pcf_output_start(s_from_sleep, latch_ok, static_cast<uint16_t>(latch[0] | latch[1] << 8),
                                             pi.out_mask, pi.invert_mask);
  if (st.write)
  {
    write_levels(*in, st.levels, now_ms);
  }
  else
  {
    in->levels = st.levels;
    LOGI(kTag, "%s outputs kept over deep sleep (0x%04X)", pi.id, st.levels);
  }
  if (pi.int_gpio != kPcfNoGpio)
  {
    // The PCF857x INT output is open drain: the pull-up keeps it high between changes.
    const auto int_pin = static_cast<gpio_num_t>(pi.int_gpio);
    check_gpio(gpio_set_direction(int_pin, GPIO_MODE_INPUT), "gpio_set_direction", pi.int_gpio);
    check_gpio(gpio_set_pull_mode(int_pin, GPIO_PULLUP_ONLY), "gpio_set_pull_mode", pi.int_gpio);
  }
  LOGI(kTag, "%s started at 0x%02X (%u channels, in 0x%04X, out 0x%04X)", pi.id, pi.addr,
       static_cast<unsigned>(pi.count), pi.in_mask, pi.out_mask);
}

// Stops slot `slot`: outputs off first (removed or changed expander, output policy), then the INT pin and the run
// state.
void stop_instance(uint8_t slot, uint32_t now_ms)
{
  Inst *in = s_inst[slot];
  if (in == nullptr)
  {
    return;
  }
  if (in->active && in->pi.out_mask != 0)
  {
    write_levels(*in, 0, now_ms);
  }
  if (in->active && in->pi.int_gpio != kPcfNoGpio)
  {
    check_gpio(gpio_reset_pin(static_cast<gpio_num_t>(in->pi.int_gpio)), "gpio_reset_pin", in->pi.int_gpio);
  }
  LOGI(kTag, "%s stopped", in->pi.id);
  in->~Inst();
  psram::release(in);
  s_inst[slot] = nullptr;
}

// Conflict state of every operator expander and own I2C bus of the saved configuration: check_resources() over
// every claim (ESP32 channels, 1-Wire, RS485, I2C) round by round (board_model::claim_conflicts); an error on an
// expander's group gives that expander addr_conflict (rule 9) or pin_conflict (its INT pin), an error on an own I2C
// bus's group marks that bus in `bus_out` (not started, Z-863 A4-03).  The claim view (about 1.4 KB) exists only for
// this call, like the RS485 plugin's; without memory or without the saved lists everything stays ok (the same as
// before a check).
void find_conflicts(PcfState (&out)[board_model::kMaxExpanders], bool (&bus_out)[board_model::kMaxI2cBuses])
{
  for (PcfState &s : out)
  {
    s = PcfState::Ok;
  }
  for (bool &b : bus_out)
  {
    b = false;
  }
  const psram::Array<ResourceView> work = psram::make_array<ResourceView>(1);
  if (!work)
  {
    return;
  }
  ResourceView &v = *new (&work[0]) ResourceView();
  if (!resource_view(v))
  {
    return;
  }
  board_model::ClaimSet &set = v.claims;
  board_model::AllocError err[board_model::kMaxClaimGroups];
  board_model::claim_conflicts(board::kSpec, board_config_active(), set, build_limits(), err);
  for (uint8_t g = 0; g < set.group_count; ++g)
  {
    const board_model::AllocError e = err[g];
    if (e == board_model::AllocError::Ok)
    {
      continue;
    }
    if (set.list[g] == board_model::ClaimList::Expander && set.index[g] < board_model::kMaxExpanders)
    {
      const bool addr = e == board_model::AllocError::I2cAddrBoard || e == board_model::AllocError::I2cAddrTaken ||
                        e == board_model::AllocError::I2cAddrRange;
      out[set.index[g]] = addr ? PcfState::AddrConflict : PcfState::PinConflict;
    }
    else if (set.list[g] == board_model::ClaimList::I2c && set.index[g] < board_model::kMaxI2cBuses)
    {
      bus_out[set.index[g]] = true;
    }
  }
}

// True when an own I2C bus that runs is now in conflict (`bus_conflict`, find_conflicts); cluplug task.
bool running_conflict(const bool (&bus_conflict)[board_model::kMaxI2cBuses])
{
  for (uint8_t i = 0; i < board_model::kMaxI2cBuses; ++i)
  {
    if (bus_conflict[i] && own_i2c::running(i))
    {
      return true;
    }
  }
  return false;
}

// Stops every expander on an own bus and restarts the own buses of `next`; a bus in conflict is not started
// (Z-863 A4-03).  cluplug task.
void restart_buses(const board_model::BusesConfig &next, const bool (&bus_conflict)[board_model::kMaxI2cBuses],
                   uint32_t now_ms)
{
  const uint8_t base = board::kSpec.device_count;
  for (uint8_t i = 0; i < kBuildExpanderPlugins; ++i)
  {
    if (s_inst[base + i] != nullptr && s_inst[base + i]->bus != own_i2c::kBoardBus)
    {
      stop_instance(static_cast<uint8_t>(base + i), now_ms);
    }
  }
  supervisor::mark(supervisor::Task::CluPlug, supervisor::Stage::CluPlugI2c);
  for (uint8_t i = 0; i < board_model::kMaxI2cBuses; ++i)
  {
    own_i2c::stop(i);
    const bool wanted = i < next.i2c_count && next.i2c[i].enabled;
    if (wanted && bus_conflict[i])
    {
      LOGE(kTag, "%s: pins in conflict with the board or another plugin, not started", next.i2c[i].id);
    }
    s_w->bus_conflict[i] = wanted && bus_conflict[i];
    s_w->bus_failed[i] = wanted && (bus_conflict[i] || !own_i2c::start(i, next.i2c[i]));
  }
}

// Applies the bus configuration `next`: a changed own bus list stops every expander on an own bus and restarts the
// buses; then every changed or removed expander stops (outputs off) and the new ones start.  cluplug task.
void apply_buses(const board_model::BusesConfig &next, uint32_t now_ms)
{
  const uint8_t base = board::kSpec.device_count;
  // Claims first: an own bus whose pins break a board rule or another plugin's claim is not started, and a running
  // one that came into conflict (board function mode changed) restarts the buses so it stops (Z-863 A4-03).
  PcfState conflict[board_model::kMaxExpanders];
  bool bus_conflict[board_model::kMaxI2cBuses];
  find_conflicts(conflict, bus_conflict);
  const bool buses_changed =
      !s_started || !board_model::i2c_list_equal(s_w->cfg, next) || running_conflict(bus_conflict);
  if (buses_changed)
  {
    restart_buses(next, bus_conflict, now_ms);
  }
  // Operator expanders only as far as the board has instance slots for them (kBuildExpanderPlugins).
  for (uint8_t i = 0; i < kBuildExpanderPlugins; ++i)
  {
    const auto slot = static_cast<uint8_t>(base + i);
    const bool changed = !s_started || !board_model::expander_entry_equal(s_w->cfg, next, i) ||
                         (s_inst[slot] == nullptr && i < next.expander_count) ||
                         (s_inst[slot] != nullptr && conflict[i] != PcfState::Ok);
    if (!changed)
    {
      continue;
    }
    stop_instance(slot, now_ms);
    // A removed entry no longer misses memory; a kept one sets the bit again when its start fails.
    note_no_memory(slot, false);
    if (i < next.expander_count)
    {
      PcfInstance pi;
      pcf_operator_instance(next.expanders[i], pi);
      start_instance(slot, pi, next.expanders[i].name, bus_index(next, next.expanders[i].bus), conflict[i], now_ms);
    }
  }
  s_w->cfg = next;
  s_force_apply = true;
  s_seen_gen = 0xFFFFFFFFu;
  s_checked_targets = 0xFFFFFFFFu;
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
  const uint8_t before = s_issue_count;
  s_issue_count = 0;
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
      if (s_issue_count < cfg::kCluPlugIssueMax)
      {
        BindingIssueView &v = s_w->pub.issues[s_issue_count];
        v = BindingIssueView{};
        v.sn = mod.sn;
        v.port = port.id;
        std::snprintf(v.target, sizeof v.target, "%s", mod.target[p]);
        v.issue = issue;
      }
      s_issue_count = static_cast<uint8_t>(s_issue_count < UINT8_MAX ? s_issue_count + 1 : s_issue_count);
    }
  }
  if (s_issue_count != before)
  {
    LOGW(kTag, "expander bindings with an irregularity: %u", static_cast<unsigned>(s_issue_count));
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

// Chip state of an active instance: a failed read or write is no_ack (logged once), an answer again is ok (logged
// once) and rewrites the outputs (a chip that lost power starts with every pin high); a failed write is retried once
// per cfg::kPcfRetryMs.
void update_state(Inst &in, uint32_t now_ms)
{
  if (!in.active)
  {
    return;
  }
  if ((in.write_failed || in.write_pending) && pcf_retry_due(now_ms, in.last_write_try, cfg::kPcfRetryMs))
  {
    write_levels(in, in.levels, now_ms);
  }
  const bool failed = in.write_failed || in.read_failed;
  const PcfState next = failed ? PcfState::NoAck : PcfState::Ok;
  if (next == in.state)
  {
    return;
  }
  in.state = next;
  if (failed)
  {
    LOGW(kTag, "%s: no answer at 0x%02X, retried every %lu ms", in.pi.id, in.pi.addr,
         static_cast<unsigned long>(cfg::kPcfRetryMs));
    return;
  }
  LOGI(kTag, "%s answers again", in.pi.id);
  if (in.pi.out_mask != 0)
  {
    write_levels(in, in.levels, now_ms);
  }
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
  p.issue_count = s_issue_count;
  publish(p);
}

// One pass of one instance: bindings after a snapshot change, outputs (every DOUT write changes the snapshot
// generation, so an equal value is applied too; nothing is written without Lua), inputs (port read on a pin sample
// pass), chip state.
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
