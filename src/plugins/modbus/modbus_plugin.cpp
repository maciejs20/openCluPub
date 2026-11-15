// Modbus channel plugin (docs/clu-plugins.md 16): one step of the cluio task, after the RS485 transport step.
//
// Stages of step():
//   1. a configuration saved from the web page (and the file at start): applied by channel id - a channel whose
//      transaction fields are unchanged keeps its state, the others start from scratch; the working state exists
//      only while the configuration has channels,
//   2. the RS485 bus list on a board revision change: each channel's bus index and the serial format of its bus,
//   3. bindings from the port-outputs snapshot (copied only when its seq changed): the port that names each channel
//      ("modbus/<id>", mqtt_model::find_plugin_port) and whether its register type fits (modbus_model::binding_issue),
//   4. results of the requests in flight (plugins::rs485_take): a read gives the input its value (DIN from a bit,
//      AnalogIN raw / divisor in volts within the port range), a read before a bit-field write gives the current
//      word, a write records the value written; every failure counts and is logged once until the next success,
//   5. inputs: "no data" after max(3 x period, 10 s) without a valid answer (the value port is unreported again, Lua
//      keeps the last value, a DIN keeps its state), values to grenton on change, all again after a Lua load; a
//      paused input is not read and never times out, its paused flag goes to the value port,
//   6. requests: per bus at most one channel in flight; due writes first in file order, then due reads in turn
//      (modbus_model::pick_next); an output follows the output policy of the ESP32 plugin (0 at the start, nothing
//      while Lua is not loaded, the port value with Lua) and is written on change or every period > 0,
//   7. the view for the web page and the dashboard.
// With the GATE identity the channels are hidden and do not run (cluio.cpp; the GATE's ModbusRTU objects own the
// first bus, bus_files.cpp force_gate_rs485).
//
// Memory (operator 2026-10-13, state only while used): the working state s_w and the snapshot copy exist only while
// the configuration has channels; a configuration change takes temporary blocks only for that step (PSRAM).
//
// Thread safety: s_w (PSRAM) belongs to the cluio task except s_w->view, s_w->views and s_w->view_issues, which are
// copied under s_view_mu (bounded wait) for the HTTP handlers; s_w itself is set and cleared under s_view_mu, so a
// handler checks it for nullptr after taking the lock.  s_ready and s_no_memory are std::atomic (load/store only).

#include "plugins/modbus/modbus_plugin.h"

#include <Arduino.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>

#include "app/app_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"
#include "grenton/grenton.h"
#include "status_hold.h"

namespace plugins
{
namespace
{

namespace devices = grenton::devices;
using modbus_model::ChannelError;
using modbus_model::PortRole;

constexpr const char *kTag = "modbus";
constexpr uint8_t kBuses = board_model::kMaxRs485Buses;
// Bus index of a channel whose bus is not in the bus list.
constexpr uint8_t kNoBus = 0xFF;
// Consumer id of the plugin channels in the bus queues (the GATE objects will have their own).
constexpr uint8_t kOwner = 1;

static_assert(cfg::kModbusMaxChannels > 0, "a board with the modbus feature has a channel limit");

// What the request in flight of a channel is.
enum class Phase : uint8_t
{
  Idle = 0,
  Read,         // input read
  ReadForWrite, // read of the current word before a bit-field write
  Write,        // output write
};

// Run-time state of one channel (cluio task).
struct ChanRt
{
  bool linked = false;             // a module port names the channel, fitting or not
  uint32_t link_sn = 0;
  const char *link_port = "";
  BindingIssue issue = BindingIssue::None;
  bool bound = false;              // linked and the register type fits the port
  uint32_t sn = 0;
  uint8_t position = 0;            // port position in the type's port list
  uint8_t din_number = 0;          // BinaryIn: DIN number within its class
  PortRole role = PortRole::None;
  mqtt_model::Range range{};       // NumberIn: range of the port (value_info)
  uint8_t bus = kNoBus;            // index of the channel's bus in the bus list
  Phase phase = Phase::Idle;
  uint32_t ticket = 0;             // request in flight (0 = none)
  uint8_t ticket_bus = kNoBus;     // its bus
  double write_value = 0;          // value of the write in flight
  bool read_ever = false;
  uint32_t read_ms = 0;            // start of the last read (or failed submit)
  modbus_model::InputState input;
  mqtt_model::Delivery delivery;
  bool no_data_pending = false;    // NumberIn: the "no data" event waits for room in the queue
  bool pause_seen = false;         // NumberIn: paused flag of the port as last posted
  modbus_model::OutputState output;
  double want = 0;                 // output: the value the policy wants now (valid with want_valid)
  bool want_valid = false;
  bool has_value = false;
  double value = 0;
  uint32_t value_ms = 0;
  uint32_t errors = 0;
  ChannelError last_error = ChannelError::None;
  uint8_t last_exception = 0;
  bool error_logged = false;       // a failure was logged; cleared by the next success
};

// One RS485 bus of the saved list.
struct BusInfo
{
  char id[board_model::kBusIdMax + 1] = {};
  modbus_rtu::SerialParams serial;
};

// Whole working state (PSRAM), allocated only while the configuration has channels.
struct Work
{
  modbus_model::Config cfg;
  ChanRt ch[cfg::kModbusMaxChannels];
  BusInfo bus[kBuses];
  uint8_t bus_count = 0;
  bool buses_read = false;
  uint16_t rev_seen = 0;
  uint8_t last[kBuses] = {};       // last channel served per bus (reads go in turn after it)
  bool lua_loaded = false;
  uint32_t lua_loads = 0;          // grenton load counter seen last (a fast reload keeps lua_loaded true)
  uint32_t last_seq = 0xFFFFFFFFu;
  uint32_t errors = 0;
  uint8_t issue_count = 0;
  BindingIssueView issues[cfg::kCluPlugIssueMax];
  modbus_model::Candidate cand[cfg::kModbusMaxChannels];
  modbus_rtu::Job job;             // request being built (about 270 B: not on the cluio stack)
  modbus_rtu::Result result;       // result being handled
  // Published copies (under s_view_mu).
  ModbusStatus view;
  ModbusChannelView views[cfg::kModbusMaxChannels];
  uint8_t view_count = 0;
  uint8_t view_issue_count = 0;
  BindingIssueView view_issues[cfg::kCluPlugIssueMax];
};

Work *s_w = nullptr;
grenton::PortOutputsSnapshot *s_snap = nullptr;
StaticSemaphore_t s_view_mu_buf;
SemaphoreHandle_t s_view_mu = nullptr;
// Last status read under s_view_mu, answered while it is busy (Z-863 A4-07).  Only under s_hold_mu, held just for
// one copy of the status, so its bounded wait practically never fails.  Written and read by any status reader.
status_hold::Held<ModbusStatus> s_status_held;
StaticSemaphore_t s_hold_mu_buf;
SemaphoreHandle_t s_hold_mu = nullptr;
std::atomic<bool> s_ready{false};
// Channels configured but no memory for the working state (dashboard); logged once per episode.
std::atomic<bool> s_no_memory{false};

// --- Working state ---

// Allocates the working state and the snapshot copy; published under s_view_mu.  false (logged) without memory.
bool open_work()
{
  void *mem = psram::allocate(sizeof(Work), "modbus work", kTag);
  void *snap = psram::allocate(sizeof(grenton::PortOutputsSnapshot), "modbus outputs snapshot", kTag);
  if (mem == nullptr || snap == nullptr)
  {
    psram::release(mem);
    psram::release(snap);
    if (!s_no_memory.load(std::memory_order_acquire))
    {
      LOGE(kTag, "no memory for the working state (%u B): channels do not run", static_cast<unsigned>(sizeof(Work)));
    }
    s_no_memory.store(true, std::memory_order_release);
    return false;
  }
  Work *w = new (mem) Work();
  grenton::PortOutputsSnapshot *sn = new (snap) grenton::PortOutputsSnapshot{};
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kModbusViewLockWaitMs));
  if (!lock.locked())
  {
    sn->~Outputs();
    psram::release(snap);
    w->~Work();
    psram::release(mem);
    return false;
  }
  s_w = w;
  s_snap = sn;
  s_no_memory.store(false, std::memory_order_release);
  return true;
}

// Withdraws the request of channel `c` (a queued one is cancelled; a result in flight expires in the transport).
void drop_request(ChanRt &c)
{
  if (c.ticket != 0 && c.ticket_bus != kNoBus)
  {
    rs485_cancel(c.ticket_bus, c.ticket);
  }
  c.ticket = 0;
  c.phase = Phase::Idle;
}

// Frees the working state (no channels any more).  The handlers see nullptr under s_view_mu; with the lock busy the
// next loop tries again.  false when not freed.
bool close_work()
{
  Work *w = s_w;
  grenton::PortOutputsSnapshot *sn = s_snap;
  {
    rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kModbusViewLockWaitMs));
    if (!lock.locked())
    {
      return false;
    }
    s_w = nullptr;
    s_snap = nullptr;
  }
  for (ChanRt &c : w->ch)
  {
    drop_request(c);
  }
  sn->~Outputs();
  psram::release(sn);
  w->~Work();
  psram::release(w);
  LOGI(kTag, "no channels, state freed");
  return true;
}

// --- Stage 1: configuration ---

// Applies `next` (channels > 0) by channel id against s_w->cfg: a channel with equal transaction fields keeps its
// state (a resumed one starts a new "no data" window or writes once), the others start from scratch; requests of
// channels not kept are withdrawn.  `prev` is a temporary copy of the old states.  Bindings are redone next stage.
void apply_config(const modbus_model::Config &next, ChanRt *prev, uint32_t now_ms)
{
  const modbus_model::Config &cur = s_w->cfg;
  bool kept[cfg::kModbusMaxChannels] = {};
  for (uint8_t i = 0; i < cur.count; ++i)
  {
    prev[i] = s_w->ch[i];
  }
  for (uint8_t i = 0; i < next.count; ++i)
  {
    const int j = modbus_model::find_channel(cur, next.ch[i].id);
    const bool keep = j >= 0 && modbus_model::work_equal(cur.ch[j], next.ch[i]);
    s_w->ch[i] = keep ? prev[j] : ChanRt{};
    if (!keep)
    {
      continue;
    }
    kept[j] = true;
    if (cur.ch[j].paused && !next.ch[i].paused)
    {
      modbus_model::input_resume(s_w->ch[i].input, now_ms);
      modbus_model::output_resume(s_w->ch[i].output);
    }
  }
  for (uint8_t j = 0; j < cur.count; ++j)
  {
    if (!kept[j])
    {
      drop_request(prev[j]);
    }
  }
  for (uint8_t i = next.count; i < cfg::kModbusMaxChannels; ++i)
  {
    s_w->ch[i] = ChanRt{};
  }
  s_w->cfg = next;
  s_w->last_seq = 0xFFFFFFFFu;
  s_w->buses_read = false;
  LOGI(kTag, "channels in effect: %u", static_cast<unsigned>(next.count));
}

// Takes a saved configuration into temporary blocks (PSRAM) and applies it; an empty one frees the working state.
// Without memory the hand-off flag goes up again for the next loop.
void take_config(uint32_t now_ms)
{
  if (!modbus::config_pending())
  {
    return;
  }
  const psram::Array<modbus_model::Config> next = psram::make_array<modbus_model::Config>(1);
  const psram::Array<ChanRt> prev = psram::make_array<ChanRt>(cfg::kModbusMaxChannels);
  if (!next || !prev)
  {
    modbus::retry_pending_config();
    return;
  }
  modbus_model::Config &cfg_next = *new (&next[0]) modbus_model::Config();
  if (!modbus::take_pending_config(cfg_next))
  {
    return;
  }
  if (cfg_next.count == 0)
  {
    if (s_w != nullptr && !close_work())
    {
      modbus::retry_pending_config();
    }
    s_no_memory.store(false, std::memory_order_release);
    return;
  }
  if (s_w == nullptr && !open_work())
  {
    modbus::retry_pending_config();
    return;
  }
  for (uint8_t i = 0; i < cfg::kModbusMaxChannels; ++i)
  {
    new (&prev[i]) ChanRt();
  }
  apply_config(cfg_next, prev.get(), now_ms);
}

// --- Stage 2: buses ---

// Reads the saved RS485 list on a board revision change and gives every channel its bus index (kNoBus when its bus
// is not in the list; a switched-off bus keeps its index and refuses the requests).  A busy list waits a loop.
void refresh_buses()
{
  const uint16_t rev = board_rev();
  if (s_w->buses_read && rev == s_w->rev_seen)
  {
    return;
  }
  const psram::Array<board_model::BusesConfig> work = psram::make_array<board_model::BusesConfig>(1);
  if (!work)
  {
    return;
  }
  board_model::BusesConfig &buses = *new (&work[0]) board_model::BusesConfig();
  if (!buses_saved(buses))
  {
    return;
  }
  s_w->bus_count = buses.rs485_count < kBuses ? buses.rs485_count : kBuses;
  for (uint8_t b = 0; b < s_w->bus_count; ++b)
  {
    const board_model::Rs485Bus &src = buses.rs485[b];
    std::snprintf(s_w->bus[b].id, sizeof s_w->bus[b].id, "%s", src.id);
    s_w->bus[b].serial.baud = src.baud;
    s_w->bus[b].serial.parity = static_cast<modbus_rtu::Parity>(src.parity);
    s_w->bus[b].serial.stop = static_cast<modbus_rtu::StopBits>(src.stop);
  }
  for (uint8_t i = 0; i < s_w->cfg.count; ++i)
  {
    s_w->ch[i].bus = kNoBus;
    for (uint8_t b = 0; b < s_w->bus_count; ++b)
    {
      if (std::strcmp(s_w->bus[b].id, s_w->cfg.ch[i].bus) == 0)
      {
        s_w->ch[i].bus = b;
      }
    }
  }
  s_w->buses_read = true;
  s_w->rev_seen = rev;
}

// --- Stage 3: bindings ---

// Binds channel `i` to the port that names it in the snapshot copy: the link for the page, then, when the register
// type fits the port, the role, range and DIN number.
void bind_channel(uint8_t i)
{
  ChanRt &c = s_w->ch[i];
  c.bound = false;
  c.linked = false;
  c.link_port = "";
  c.issue = BindingIssue::None;
  const mqtt_model::PortLink link =
      mqtt_model::find_plugin_port(s_snap->modules, s_snap->count, modbus_model::kPluginId, s_w->cfg.ch[i].id);
  devices::PortView port;
  if (!link.found || !devices::port_at(s_snap->modules[link.module].type, link.position, port))
  {
    return;
  }
  const devices::OutputModule &mod = s_snap->modules[link.module];
  const uint8_t p = link.position;
  devices::ValueInfo info;
  const devices::ValueKind vkind = devices::value_info(mod.type, p, info) ? info.kind : devices::ValueKind::None;
  c.role = modbus_model::port_role(port.kind, vkind);
  c.linked = true;
  c.link_sn = mod.sn;
  c.link_port = port.id;
  c.issue = modbus_model::binding_issue(mod.target[p], c.role, vkind, s_w->cfg);
  if (c.issue != BindingIssue::None)
  {
    return;
  }
  c.bound = true;
  c.sn = mod.sn;
  c.position = p;
  c.range = mqtt_model::Range{info.min, info.max};
  devices::ObjectClass cls = devices::ObjectClass::Dout;
  uint8_t number = 0;
  c.din_number = devices::object_of_port(mod.type, p, cls, number) ? number : 0;
  c.pause_seen = mod.paused[p];
}

// Checks every "modbus/..." binding of the snapshot copy; keeps the first cfg::kCluPlugIssueMax and counts all.
// Logged when the count changes.
void check_bindings()
{
  const uint8_t before = s_w->issue_count;
  s_w->issue_count = 0;
  for (uint8_t m = 0; m < s_snap->count; ++m)
  {
    const devices::OutputModule &mod = s_snap->modules[m];
    for (uint8_t p = 0; p < mod.port_count; ++p)
    {
      devices::PortView port;
      if (mod.target[p][0] == '\0' || !devices::port_at(mod.type, p, port))
      {
        continue;
      }
      devices::ValueInfo info;
      const devices::ValueKind vkind = devices::value_info(mod.type, p, info) ? info.kind : devices::ValueKind::None;
      const BindingIssue issue =
          modbus_model::binding_issue(mod.target[p], modbus_model::port_role(port.kind, vkind), vkind, s_w->cfg);
      if (issue == BindingIssue::None)
      {
        continue;
      }
      if (s_w->issue_count < cfg::kCluPlugIssueMax)
      {
        BindingIssueView &v = s_w->issues[s_w->issue_count];
        v.sn = mod.sn;
        v.port = port.id;
        std::snprintf(v.target, sizeof v.target, "%s", mod.target[p]);
        v.issue = issue;
      }
      if (s_w->issue_count < UINT8_MAX)
      {
        ++s_w->issue_count;
      }
    }
  }
  if (s_w->issue_count != before)
  {
    LOGW(kTag, "port bindings with an irregularity: %u", static_cast<unsigned>(s_w->issue_count));
  }
}

// Copies the snapshot when its seq changed (or after a configuration change) and binds every channel again.
void refresh_bindings()
{
  const uint32_t seq = grenton::port_outputs_seq();
  if (seq == s_w->last_seq || !grenton::copy_port_outputs(*s_snap))
  {
    return;
  }
  s_w->last_seq = seq;
  for (uint8_t i = 0; i < s_w->cfg.count; ++i)
  {
    bind_channel(i);
  }
  check_bindings();
}

// --- Stage 4: results ---

// Records a failure of channel `i` (`exception` for an Exception); logged once until the next success.
void fail(uint8_t i, ChannelError e, uint8_t exception)
{
  ChanRt &c = s_w->ch[i];
  ++c.errors;
  ++s_w->errors;
  c.last_error = e;
  c.last_exception = e == ChannelError::Exception ? exception : 0;
  if (!c.error_logged)
  {
    LOGW(kTag, "%s: %s (exception %u)", s_w->cfg.ch[i].id, modbus_model::channel_error_name(e),
         static_cast<unsigned>(c.last_exception));
    c.error_logged = true;
  }
}

// Records a success of channel `i`; the first one after a failure is logged.
void succeed(uint8_t i)
{
  ChanRt &c = s_w->ch[i];
  if (c.error_logged)
  {
    LOGI(kTag, "%s: answering again", s_w->cfg.ch[i].id);
  }
  c.error_logged = false;
  c.last_error = ChannelError::None;
  c.last_exception = 0;
}

// Queues s_w->job on the channel's bus; false (failure recorded) when refused.  A bus index outside the bus list
// (kNoBus after refresh_buses, e.g. a bit-field write after its read) is refused as "no bus" before the list is read.
bool submit(uint8_t i, Phase phase)
{
  ChanRt &c = s_w->ch[i];
  if (c.bus >= s_w->bus_count)
  {
    fail(i, modbus_model::submit_error(modbus_rtu::SubmitResult::NoBus), 0);
    return false;
  }
  s_w->job.owner = kOwner;
  s_w->job.timeout_ms = cfg::kModbusResponseTimeoutMs;
  s_w->job.serial = s_w->bus[c.bus].serial;
  uint32_t ticket = 0;
  const modbus_rtu::SubmitResult r = rs485_submit(c.bus, s_w->job, ticket);
  if (r != modbus_rtu::SubmitResult::Ok)
  {
    fail(i, modbus_model::submit_error(r), 0);
    return false;
  }
  c.ticket = ticket;
  c.ticket_bus = c.bus;
  c.phase = phase;
  return true;
}

// A read of input channel `i` finished well: its value (DIN 0/1, value port within its range) waits for delivery.
void read_done(uint8_t i, uint32_t now_ms)
{
  ChanRt &c = s_w->ch[i];
  double decoded = 0;
  if (!modbus_model::decode_read(s_w->cfg.ch[i], s_w->result.response, decoded))
  {
    fail(i, ChannelError::Frame, 0);
    return;
  }
  double v = 0;
  if (!modbus_model::input_value(c.role, decoded, c.range, v))
  {
    fail(i, ChannelError::OutOfRange, 0);
    return;
  }
  succeed(i);
  modbus_model::input_received(c.input, now_ms);
  c.has_value = true;
  c.value = v;
  c.value_ms = now_ms;
  mqtt_model::delivery_offer(c.delivery, v);
}

// The current word arrived: the write of the bit field goes out at once (the bus is free: this channel held it).
void current_done(uint8_t i, uint32_t now_ms)
{
  ChanRt &c = s_w->ch[i];
  const modbus_model::Channel &def = s_w->cfg.ch[i];
  const uint64_t raw = modbus_model::response_raw(def, s_w->result.response);
  if (!modbus_model::build_write(def, c.write_value, raw, s_w->job.request))
  {
    modbus_model::write_failed(c.output, now_ms);
    fail(i, ChannelError::OutOfRange, 0);
    return;
  }
  if (!submit(i, Phase::Write))
  {
    modbus_model::write_failed(c.output, now_ms);
  }
}

// Takes the result of channel `i`'s request when it is done and handles it by its phase.
void collect(uint8_t i, uint32_t now_ms)
{
  ChanRt &c = s_w->ch[i];
  if (c.ticket == 0)
  {
    return;
  }
  const modbus_rtu::TakeResult t = rs485_take(c.ticket_bus, c.ticket, s_w->result);
  if (t == modbus_rtu::TakeResult::Pending)
  {
    return;
  }
  const Phase phase = c.phase;
  c.ticket = 0;
  c.phase = Phase::Idle;
  // A ticket the transport no longer knows ended with the bus (switched off or re-routed).
  const modbus_rtu::TxError e = t == modbus_rtu::TakeResult::Unknown ? modbus_rtu::TxError::Aborted
                                                                     : s_w->result.error;
  if (e != modbus_rtu::TxError::None)
  {
    if (phase != Phase::Read)
    {
      modbus_model::write_failed(c.output, now_ms);
    }
    fail(i, modbus_model::channel_error(e), s_w->result.response.raw_exception);
    return;
  }
  switch (phase)
  {
  case Phase::Read: read_done(i, now_ms); break;
  case Phase::ReadForWrite: current_done(i, now_ms); break;
  case Phase::Write:
    succeed(i);
    modbus_model::write_done(c.output, c.write_value, now_ms);
    c.has_value = true;
    c.value = c.write_value;
    c.value_ms = now_ms;
    break;
  case Phase::Idle: break;
  }
}

// --- Stage 5: inputs ---

// Posts the paused flag of value input `c` when the port does not have it yet; a refused post is tried again.
void deliver_pause(ChanRt &c, bool paused)
{
  if (c.role != PortRole::NumberIn || c.pause_seen == paused)
  {
    return;
  }
  grenton::PortValueEvent ev{c.sn, c.position, false, 0.0f};
  ev.pause_report = true;
  ev.paused = paused;
  if (grenton::post_port_value(ev))
  {
    c.pause_seen = paused;
  }
}

// Posts "no data" or the pending value of input `c` (a DIN and a value port on change); a refused post stays pending.
void deliver_input(ChanRt &c)
{
  if (c.no_data_pending)
  {
    const grenton::PortValueEvent ev{c.sn, c.position, false, 0.0f};
    c.no_data_pending = !grenton::post_port_value(ev);
  }
  if (!mqtt_model::delivery_due(c.delivery, true))
  {
    mqtt_model::delivery_skip(c.delivery);
    return;
  }
  bool posted = false;
  if (c.role == PortRole::BinaryIn)
  {
    const grenton::PortInputEvent ev{c.sn, c.din_number, c.delivery.value != 0.0, 1};
    posted = grenton::post_port_input(ev);
  }
  else
  {
    const grenton::PortValueEvent ev{c.sn, c.position, true, static_cast<float>(c.delivery.value)};
    posted = grenton::post_port_value(ev);
  }
  if (posted)
  {
    mqtt_model::delivery_done(c.delivery);
  }
}

// "No data", replay after a Lua load and the deliveries of every bound input channel.
void step_inputs(uint32_t now_ms, bool lua_reloaded)
{
  for (uint8_t i = 0; i < s_w->cfg.count; ++i)
  {
    ChanRt &c = s_w->ch[i];
    const modbus_model::Channel &def = s_w->cfg.ch[i];
    if (!c.bound || modbus_model::port_is_output(c.role))
    {
      continue;
    }
    if (modbus_model::input_tick(c.input, now_ms, def.period_ms, def.paused) == modbus_model::InputEvent::NoData)
    {
      LOGW(kTag, "%s: no valid answer for %lu ms", def.id,
           static_cast<unsigned long>(modbus_model::no_data_ms(def.period_ms)));
      c.has_value = false;
      c.no_data_pending = c.role == PortRole::NumberIn;
      // The next value is posted even when equal to the last one: the port has no data now.
      c.delivery = mqtt_model::Delivery{};
    }
    if (lua_reloaded && c.input.has_value)
    {
      mqtt_model::delivery_replay(c.delivery);
    }
    deliver_pause(c, def.paused);
    deliver_input(c);
  }
}

// --- Stage 6: requests ---

// Value of output port of channel `c` in the snapshot copy (DOUT 0/1, AnalogOUT volts); false when its module is
// gone.
bool port_value(const ChanRt &c, double &out)
{
  for (uint8_t m = 0; m < s_snap->count; ++m)
  {
    const devices::OutputModule &mod = s_snap->modules[m];
    if (mod.sn == c.sn && c.position < mod.port_count)
    {
      out = c.role == PortRole::BinaryOut ? (mod.value[c.position] != 0 ? 1.0 : 0.0) : mod.level[c.position];
      return true;
    }
  }
  return false;
}

// Scheduler view of channel `i` at `now_ms`; an output also decides its wanted value (output policy).
modbus_model::Candidate candidate(uint8_t i, uint32_t now_ms)
{
  ChanRt &c = s_w->ch[i];
  const modbus_model::Channel &def = s_w->cfg.ch[i];
  modbus_model::Candidate k;
  k.bus = c.bound ? c.bus : kNoBus;
  k.busy = c.ticket != 0;
  if (!c.bound || c.bus == kNoBus)
  {
    return k;
  }
  if (!modbus_model::port_is_output(c.role))
  {
    k.read = !def.paused && modbus_model::read_due(c.read_ever, c.read_ms, def.period_ms, now_ms,
                                                   c.last_error != ChannelError::None, cfg::kModbusRetryMs);
    return k;
  }
  double pv = 0;
  if (port_value(c, pv))
  {
    c.want_valid = modbus_model::output_want(c.output, s_w->lua_loaded, pv, c.want) || c.want_valid;
  }
  k.write = c.want_valid && modbus_model::write_due(c.output, c.want, def.period_ms, cfg::kModbusRetryMs, now_ms,
                                                    def.paused);
  return k;
}

// Starts the request of channel `i`: a read, the read of the current word before a bit-field write, or the write.
void start(uint8_t i, uint32_t now_ms)
{
  ChanRt &c = s_w->ch[i];
  const modbus_model::Channel &def = s_w->cfg.ch[i];
  if (!modbus_model::port_is_output(c.role))
  {
    c.read_ever = true;
    c.read_ms = now_ms;
    modbus_model::build_read(def, s_w->job.request);
    submit(i, Phase::Read);
    return;
  }
  c.write_value = c.want;
  if (modbus_model::needs_current(def))
  {
    modbus_model::build_read(def, s_w->job.request);
    if (!submit(i, Phase::ReadForWrite))
    {
      modbus_model::write_failed(c.output, now_ms);
    }
    return;
  }
  if (!modbus_model::build_write(def, c.write_value, 0, s_w->job.request))
  {
    modbus_model::write_failed(c.output, now_ms);
    fail(i, ChannelError::OutOfRange, 0);
    return;
  }
  if (!submit(i, Phase::Write))
  {
    modbus_model::write_failed(c.output, now_ms);
  }
}

// Builds the scheduler view, then starts at most one request per bus that has none in flight.
void step_requests(uint32_t now_ms)
{
  const uint8_t n = s_w->cfg.count;
  for (uint8_t i = 0; i < n; ++i)
  {
    s_w->cand[i] = candidate(i, now_ms);
  }
  for (uint8_t b = 0; b < s_w->bus_count; ++b)
  {
    const int next = modbus_model::pick_next(s_w->cand, n, b, s_w->last[b]);
    if (next < 0)
    {
      continue;
    }
    s_w->last[b] = static_cast<uint8_t>(next);
    start(static_cast<uint8_t>(next), now_ms);
  }
}

// --- Stage 7: view ---

// Fills the view of channel `i`.
void fill_view(uint8_t i, uint32_t now_ms, ModbusChannelView &v)
{
  const ChanRt &c = s_w->ch[i];
  const modbus_model::Channel &def = s_w->cfg.ch[i];
  v = ModbusChannelView{};
  // memcpy, not snprintf: both buffers live in the one work block, which the compiler cannot prove apart
  // (-Wrestrict); the id is at most kIdMax characters.
  std::memcpy(v.id, def.id, sizeof v.id);
  v.id[sizeof v.id - 1] = '\0';
  v.bound = c.bound;
  v.linked = c.linked;
  v.sn = c.linked ? c.link_sn : 0;
  v.port = c.link_port;
  v.issue = c.issue;
  v.output = c.bound && modbus_model::port_is_output(c.role);
  v.paused = def.paused;
  v.has_value = c.has_value;
  v.value = c.value;
  v.age_s = c.has_value ? (now_ms - c.value_ms) / 1000u : 0;
  v.errors = c.errors;
  v.last_error = c.last_error;
  v.last_exception = c.last_exception;
}

// Builds the status and the channel views and copies them for the HTTP handlers (skipped when a reader holds the
// mutex longer than cfg::kModbusViewLockWaitMs; the next loop publishes again).
void publish_view(uint32_t now_ms)
{
  ModbusStatus st;
  st.channels = s_w->cfg.count;
  st.binding_issues = s_w->issue_count;
  st.errors = s_w->errors;
  st.config = modbus_config_state();
  for (uint8_t i = 0; i < s_w->cfg.count; ++i)
  {
    const ChanRt &c = s_w->ch[i];
    const bool input = c.bound && !modbus_model::port_is_output(c.role);
    st.bound = static_cast<uint16_t>(st.bound + (c.bound ? 1 : 0));
    st.no_data = static_cast<uint16_t>(
        st.no_data + (modbus_model::counts_no_data(input, s_w->cfg.ch[i].paused, c.input) ? 1 : 0));
    st.failing = static_cast<uint16_t>(st.failing + (c.bound && c.last_error != ChannelError::None ? 1 : 0));
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kModbusViewLockWaitMs));
  if (!lock.locked())
  {
    return;
  }
  s_w->view = st;
  s_w->view_count = s_w->cfg.count;
  for (uint8_t i = 0; i < s_w->cfg.count; ++i)
  {
    fill_view(i, now_ms, s_w->views[i]);
  }
  s_w->view_issue_count = s_w->issue_count;
  for (uint8_t i = 0; i < s_w->issue_count && i < cfg::kCluPlugIssueMax; ++i)
  {
    s_w->view_issues[i] = s_w->issues[i];
  }
}

// Lua state read from the grenton status: loaded flag and load counter (Snapshot::lua_loads).
struct LuaNow
{
  bool loaded = false;
  uint32_t loads = 0;
};

// Lua loaded and the load counter according to the grenton status; a status read that timed out keeps the last value
// (Z-152).  A function of its own so the grenton::Snapshot copy is off the stack before the rest of the step
// (noinline).
[[gnu::noinline]] LuaNow lua_loaded_now()
{
  const grenton::Snapshot gst = grenton::status();
  return LuaNow{status_hold::pick(gst.read_ok, gst.lua_loaded, s_w->lua_loaded),
                status_hold::pick(gst.read_ok, gst.lua_loads, s_w->lua_loads)};
}

} // namespace

namespace modbus
{

// View lock, then the file (its content is taken by the first step like a save).
void init()
{
  s_view_mu = xSemaphoreCreateMutexStatic(&s_view_mu_buf);
  s_hold_mu = xSemaphoreCreateMutexStatic(&s_hold_mu_buf);
  load_config();
  s_ready.store(s_view_mu != nullptr, std::memory_order_release);
}

// The seven stages of the header comment.
void step(uint32_t now_ms)
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return;
  }
  supervisor::mark(supervisor::Task::CluIo, supervisor::Stage::CluIoModbus);
  take_config(now_ms);
  if (s_w == nullptr)
  {
    return;
  }
  refresh_buses();
  refresh_bindings();
  // A reload too fast to show Lua unloaded is seen by the load counter (status_hold::lua_reloaded).
  const LuaNow lua = lua_loaded_now();
  const bool reloaded = status_hold::lua_reloaded(lua.loaded, lua.loads, s_w->lua_loaded, s_w->lua_loads);
  s_w->lua_loaded = lua.loaded;
  s_w->lua_loads = lua.loads;
  for (uint8_t i = 0; i < s_w->cfg.count; ++i)
  {
    collect(i, now_ms);
  }
  step_inputs(now_ms, reloaded);
  step_requests(now_ms);
  publish_view(now_ms);
}

} // namespace modbus

// --- Public API (plugins.h) ---

// Copy of the published status; the configured file state and the memory flag while no working state exists.  A
// busy view lock answers the last status read (Z-863 A4-07); a busy hold lock or none read yet: the defaults.
ModbusStatus modbus_status()
{
  ModbusStatus st;
  st.config = modbus_config_state();
  st.no_memory = s_no_memory.load(std::memory_order_acquire);
  if (!s_ready.load(std::memory_order_acquire))
  {
    return st;
  }
  bool read_ok = false;
  {
    rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kModbusViewLockWaitMs));
    read_ok = lock.locked();
    if (read_ok && s_w != nullptr)
    {
      st = s_w->view;
    }
  }
  rtos::MutexLock hold(s_hold_mu, pdMS_TO_TICKS(cfg::kModbusViewLockWaitMs));
  if (hold.locked() && (read_ok || s_status_held.known()))
  {
    st = s_status_held.update(read_ok, st);
  }
  return st;
}

// Channels in the published view (0 when busy or without channels).
size_t modbus_channel_count()
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return 0;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kModbusViewLockWaitMs));
  return lock.locked() && s_w != nullptr ? s_w->view_count : 0;
}

// Copy of one channel view.
bool modbus_channel_at(size_t index, ModbusChannelView &out)
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kModbusViewLockWaitMs));
  if (!lock.locked() || s_w == nullptr || index >= s_w->view_count)
  {
    return false;
  }
  out = s_w->views[index];
  return true;
}

// Count of the last published binding check.
size_t modbus_binding_issue_count()
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return 0;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kModbusViewLockWaitMs));
  return lock.locked() && s_w != nullptr ? s_w->view_issue_count : 0;
}

// Copy of one kept binding issue.
bool modbus_binding_issue_at(size_t index, BindingIssueView &out)
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kModbusViewLockWaitMs));
  if (!lock.locked() || s_w == nullptr || index >= s_w->view_issue_count || index >= cfg::kCluPlugIssueMax)
  {
    return false;
  }
  out = s_w->view_issues[index];
  return true;
}

} // namespace plugins
