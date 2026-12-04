// 1-Wire plugin (docs/clu-plugins.md 13): one step of the cluio task, for up to bus_max.onewire buses.
//
// Stages of step():
//   1. configuration (start file or a save from the web page), applied per bus without a restart
//      (lib/plugins/onewire_model bus_change): an unchanged bus keeps running with its sensors, a changed one is
//      stopped (its connected sensors disconnect as when the plugin is switched off, 13.7) and started again, a
//      removed one is stopped and freed once its disconnect reports went to grenton,
//   2. driver life cycle of every bus (bsp/onewire_bus on RMT, one TX/RX pair per bus; a failed start is tried
//      again after cfg::kOneWireRestartMs) and the pin conflict with the ESP32 plugin,
//   3. bindings from the port-outputs snapshot (copied only when its seq changed): "onewire/<rom>" on the
//      temperature port of a ONE_WIRE module or of a SmartPanel (a plain value there); the ROM is the identity
//      across buses (the target names no bus); a bound ROM no bus holds joins the table of the first running bus
//      with room even before a scan; after a complete scan pass the thermometers no port names are posted to the
//      grenton task, which binds each to a hub module with room (A-131, grenton::post_onewire_bind; once the
//      binding check after the pass ran),
//   4. one bus operation per step, the buses taken in turn (next_bus): chosen by lib/plugins/onewire_model Cycle
//      of that bus (an automatic scan every cfg::kOneWireAutoScanMs, A-131; a bound ROM a pass misses stays bound,
//      its loss comes only from failed reads): a search step, the conversion of all its sensors (skip ROM,
//      convert T), or the scratchpad
//      read of one sensor (match ROM, bounded retries); the wait for the conversion is a state, never a block; a
//      cycle starts every cfg::kOneWirePeriodMs (60 s); the value a sensor reports is the average of its last
//      cfg::kOneWireAverageReads valid readings (lib/plugins/onewire_model sensor_read, D-42).  A ROM a scan finds
//      that another bus claims stays there (warning duplicate_rom); one that bus no longer claims moves here
//      (place_rom),
//   5. delivery to grenton (post_port_value), with the thermometer correction of onewire_cal.cpp applied when it is
//      on (operator 2026-10-19; the coefficients are cached per sensor until the table changes, and a change sends
//      the corrected value again): the value of a sensor that answers with the identity and the
//      connect report its object still needs, disconnect and "no data" of a lost one (lib/plugins/onewire_model
//      SensorLink); a refused post stays pending; after a Lua load or a new binding the values go again,
//   6. the view for the web page and the dashboard (totals and one entry per bus; the corrected and the raw
//      temperature), which the MQTT temperatures read too.
//
// Memory (operator 2026-10-13): the common working state s_w and the snapshot copy exist only while a bus is
// switched on in the configuration (open_work), and are freed once every bus is off and every disconnect report
// has gone to grenton (close_work).  Each enabled bus has its own state (BusRt, PSRAM: its sensor table of
// onewire_model::kSensorCap entries and its views), allocated when the bus is enabled and freed when it is
// removed or switched off; its RMT driver takes 512 B of internal RAM while it runs (bsp/onewire_bus).
//
// Thread safety: s_w and the BusRt blocks (PSRAM) belong to the cluio task except s_w->view, s_w->view_issues and
// each BusRt's views, which are copied under s_view_mu (bounded wait) for the HTTP handlers; s_w and the bus
// pointers are set and cleared under s_view_mu, so a handler checks them for nullptr after taking the lock.

#include "plugins/onewire/onewire_plugin.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>

#include "app/app_config.h"
#include "bsp/board.h"
#include "bsp/onewire_bus/onewire_bus.h"
#include "bus_set.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"
#include "grenton/grenton.h"
#include "hub_sensors.h"
#include "reading_average.h"
#include "retry_gate.h"
#include "sensor_link.h"
#include "status_hold.h"

namespace plugins
{
namespace
{

namespace devices = grenton::devices;
namespace ow = onewire_model;

constexpr const char *kTag = "onewire";

// The averaging window must fit the structure of lib/plugins/onewire_model.
static_assert(cfg::kOneWireAverageReads >= 1 && cfg::kOneWireAverageReads <= ow::kAverageCap,
              "kOneWireAverageReads outside 1..kAverageCap");

// Run-time state of one sensor of a bus table (cluio task).
struct SensorRt
{
  ow::Family family = ow::Family::Unsupported;
  bool found = false;          // seen by a scan of its bus since that bus' last scan started
  bool bound = false;          // a module port names it
  bool was_bound = false;      // binding before the current binding check (unbind_all)
  uint32_t sn = 0;             // bound module: ONE_WIRE, or SMART_PANEL_FM_4 (`panel`)
  uint32_t hub = 0;            // hub of a ONE_WIRE module (devices.json "hub"); 0 for a panel
  uint8_t position = 0;        // its temperature port
  bool panel = false;          // bound to the temperature port of a SmartPanel (operator 2026-11-17): a plain value,
                               // no identity and no disconnect report (openClu keeps its last temperature)
  ow::Track track;
  ow::Average avg;             // last valid readings (D-42); cleared when the sensor is lost
  bool has_value = false;
  int32_t sixteenths = 0;      // value reported: average of the last valid readings (D-42)
  uint8_t bits = 12;
  uint32_t value_ms = 0;
  uint32_t errors = 0;
  ow::ReadError last_error = ow::ReadError::Ok;
  ow::SensorLink link;         // connection of the bound object: identity and connect reports go with a value
  bool value_pending = false;  // the last reading waits for room in the grenton queue
  bool lost_pending = false;   // the disconnect report waits for room in the queue
  ow::Coeff cal;               // thermometer correction of this ROM (onewire_cal.cpp), valid for cal_gen
  uint32_t cal_gen = 0;        // table generation `cal` was looked up for (0 = never)
};

// State of one bus (PSRAM), allocated while the bus is enabled; `removed` keeps it until its reports went.
struct BusRt
{
  ow::BusConfig cfg;           // id, switch, pin in effect
  onewire_bus::Bus drv;
  bool removed = false;        // gone from the configuration or switched off: freed once nothing is pending
  bool running = false;        // the driver works this step
  ow::Rom roms[ow::kSensorCap];
  SensorRt s[ow::kSensorCap];
  uint8_t count = 0;
  ow::Cycle cycle;
  ow::RomSearch search;
  bool scan_active = false;
  uint8_t scan_steps = 0;
  uint8_t scan_found = 0;
  bool scan_new = false;       // the pass added a ROM the table did not hold (Cycle::scan_step_done)
  bool scan_full = false;
  uint16_t scan_dups = 0;
  uint32_t last_scan_ms = 0;
  ow::BusState state = ow::BusState::Off;
  // After a failed driver start the next try waits cfg::kOneWireRestartMs; never tried = due at once (R-1).
  retry_gate::RetryGate start_retry{cfg::kOneWireRestartMs};
  OneWireBusStatus status;     // built by the cluio task
  bool scanned = false;
  uint8_t last_scan_found = 0;
  ow::SearchResult last_scan_result = ow::SearchResult::Done;
  uint32_t read_errors = 0;
  // Published copies (under s_view_mu).
  OneWireSensorView views[ow::kSensorCap];
  uint8_t view_count = 0;
};

// Common working state, allocated (PSRAM first) only while a bus is on; the snapshot copy is a separate block.
struct Work
{
  ow::Config cfg;
  bool have_cfg = false;
  BusRt *bus[ow::kBusMax] = {};  // slots, matched to the configuration by bus id
  uint8_t last_bus = ow::kNoBus; // slot stepped last (round robin)
  bool bus_no_memory = false;    // a bus state could not be allocated (logged once per episode)
  uint32_t last_seq = 0xFFFFFFFFu;
  bool lua_loaded = false;
  uint32_t lua_loads = 0;        // grenton load counter seen last (a fast reload keeps lua_loaded true)
  bool bind_due = false;         // a pass finished: post its unbound thermometers after the next binding check
  grenton::OneWireBindRequest bind_req; // the request being posted (A-131)
  BindingIssues issues;
  OneWireStatus status;          // built by the cluio task, copied into `view`
  // Published copies (under s_view_mu).
  OneWireStatus view;
  BindingIssues view_issues;
};

// Working state and snapshot copy while a bus is on (nullptr while off).  Set and cleared by the cluio task
// under s_view_mu.
Work *s_w = nullptr;
grenton::PortOutputsSnapshot *s_snap = nullptr;
StaticSemaphore_t s_view_mu_buf;
SemaphoreHandle_t s_view_mu = nullptr;
std::atomic<bool> s_ready{false};
// A bus is on but the common working state could not be allocated (dashboard: bus error); logged once per
// episode.  Set by the cluio task.
std::atomic<bool> s_no_memory{false};

// True when a bus of `c` is switched on.
bool any_enabled(const ow::Config &c)
{
  for (uint8_t i = 0; i < c.bus_count && i < ow::kBusMax; ++i)
  {
    if (c.buses[i].enabled)
    {
      return true;
    }
  }
  return false;
}

// Logs a state change of bus `b` (the state is checked every step; only a change is logged).
void set_state(BusRt &b, ow::BusState next)
{
  if (b.state != next)
  {
    LOGI(kTag, "%s: %s", b.cfg.id, ow::bus_state_name(next));
    b.state = next;
  }
}

// Entries of every bus table (the board limit counts them all).
uint16_t total_sensors()
{
  uint16_t n = 0;
  for (BusRt *b : s_w->bus)
  {
    n += b != nullptr ? b->count : 0;
  }
  return n;
}

// Slot of the bus with id `id`, or ow::kNoBus.
uint8_t slot_of(const char *id)
{
  for (uint8_t i = 0; i < ow::kBusMax; ++i)
  {
    if (s_w->bus[i] != nullptr && !s_w->bus[i]->removed && std::strcmp(s_w->bus[i]->cfg.id, id) == 0)
    {
      return i;
    }
  }
  return ow::kNoBus;
}

// --- Stage 1 and 2: configuration and drivers ---

// Every present sensor of a stopped bus is lost for the CLU object (disconnect once and "no data").
void drop_sensors(BusRt &b)
{
  for (uint8_t i = 0; i < b.count; ++i)
  {
    SensorRt &x = b.s[i];
    if (x.track.present)
    {
      x.lost_pending = x.lost_pending || (ow::sensor_end(x.link, true).disconnect && x.bound);
      x.value_pending = false;
    }
    x.track = ow::Track{};
    ow::average_reset(x.avg);
  }
}

// Stops the driver and the cycle of bus `b`; the RMT pair and the pin are released.
void stop_bus(BusRt &b)
{
  if (b.drv.running())
  {
    b.drv.stop();
  }
  b.running = false;
  b.cycle.stop();
  b.scan_active = false;
  drop_sensors(b);
}

// Allocates the state of bus `c` in a free slot and publishes it under s_view_mu; false without memory or a
// free slot (logged once per episode) or with the lock busy (the next step tries again).
bool open_bus(const ow::BusConfig &c)
{
  uint8_t slot = ow::kNoBus;
  for (uint8_t i = 0; i < ow::kBusMax && slot == ow::kNoBus; ++i)
  {
    slot = s_w->bus[i] == nullptr ? i : slot;
  }
  void *mem = slot != ow::kNoBus ? psram::allocate(sizeof(BusRt), "onewire bus state", kTag) : nullptr;
  if (mem == nullptr)
  {
    if (!s_w->bus_no_memory)
    {
      LOGE(kTag, "%s: no bus state (%u B, or no free slot)", c.id, static_cast<unsigned>(sizeof(BusRt)));
      s_w->bus_no_memory = true;
    }
    return false;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kOneWireViewLockWaitMs));
  if (!lock.locked())
  {
    psram::release(mem);
    return false;
  }
  BusRt *b = new (mem) BusRt{};
  b->cfg = c;
  b->cycle.set_auto_scan(cfg::kOneWireAutoScanMs);
  s_w->bus[slot] = b;
  s_w->bus_no_memory = false;
  LOGI(kTag, "%s: bus state allocated (%u B)", c.id, static_cast<unsigned>(sizeof(BusRt)));
  return true;
}

// Frees the state of slot `i` under s_view_mu; with the lock busy the next step tries again.  The bound ROMs of
// its table are placed again by the next binding check.
void close_bus(uint8_t i)
{
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kOneWireViewLockWaitMs));
  if (!lock.locked())
  {
    return;
  }
  BusRt *b = s_w->bus[i];
  s_w->bus[i] = nullptr;
  LOGI(kTag, "%s: bus state freed", b->cfg.id);
  b->~BusRt();
  psram::release(b);
  s_w->last_seq = 0xFFFFFFFFu;
}

// True when removed bus `b` still has a report for grenton.
bool has_pending(const BusRt &b)
{
  for (uint8_t i = 0; i < b.count; ++i)
  {
    if (b.s[i].lost_pending || (b.s[i].value_pending && b.s[i].track.present))
    {
      return true;
    }
  }
  return false;
}

// Takes a new configuration and applies it per bus: Keep leaves the bus running, Restart stops it (the next
// step starts it again on the new pin), Remove stops it and marks it for freeing.
void take_config()
{
  ow::Config next;
  if (!onewire::take_pending_config(next))
  {
    return;
  }
  s_w->cfg = next;
  s_w->have_cfg = true;
  s_w->last_seq = 0xFFFFFFFFu; // bindings are checked again with the new state
  for (BusRt *b : s_w->bus)
  {
    if (b == nullptr || b->removed)
    {
      continue;
    }
    const ow::BusChange change = ow::bus_change(b->cfg, next);
    if (change == ow::BusChange::Keep)
    {
      continue;
    }
    stop_bus(*b);
    b->start_retry.reset();
    const int k = ow::find_bus(next, b->cfg.id);
    if (change == ow::BusChange::Restart && next.buses[k].enabled)
    {
      LOGI(kTag, "%s: restarted with the new configuration", b->cfg.id);
      b->cfg = next.buses[k];
      continue;
    }
    LOGI(kTag, "%s: removed", b->cfg.id);
    b->removed = true;
    b->view_count = 0;
  }
}

// Gives every enabled bus of the configuration a state (allocated on demand).
void open_buses()
{
  for (uint8_t i = 0; s_w->have_cfg && i < s_w->cfg.bus_count; ++i)
  {
    const ow::BusConfig &c = s_w->cfg.buses[i];
    if (c.enabled && slot_of(c.id) == ow::kNoBus && !open_bus(c))
    {
      return;
    }
  }
}

// Decides whether bus `b` may run and starts its driver when it should.  The pin conflict is checked while the
// bus is not running (a save cannot create one; a restored or hand-edited file can).
bool drive_bus(BusRt &b, uint32_t now_ms)
{
  if (b.cfg.gpio == ow::kNoPin)
  {
    set_state(b, ow::BusState::NoPin);
    return false;
  }
  if (b.drv.running())
  {
    return true;
  }
  if (ow::pin_conflict(esp32_config_saved(), b.cfg.gpio))
  {
    set_state(b, ow::BusState::PinConflict);
    return false;
  }
  if (!b.start_retry.due(now_ms))
  {
    return false;
  }
  if (!b.drv.start(b.cfg.gpio))
  {
    set_state(b, ow::BusState::DriverError);
    b.start_retry.mark(now_ms);
    return false;
  }
  b.start_retry.reset();
  set_state(b, ow::BusState::Ok);
  return true;
}

// --- Stage 3: bindings ---

// Sink of port `p` of `mod` for a temperature value (None for a port that takes none).
devices::ValueSink port_sink(const devices::OutputModule &mod, uint8_t p)
{
  devices::ValueReport r;
  return devices::value_report(mod.type, p, 0.0, r) ? r.sink : devices::ValueSink::None;
}

// True when port `p` of `mod` takes a thermometer: the temperature port of a 1-Wire sensor module or of a
// SmartPanel.
bool sensor_port(const devices::OutputModule &mod, uint8_t p)
{
  const devices::ValueSink sink = port_sink(mod, p);
  return sink == devices::ValueSink::OneWire || sink == devices::ValueSink::PanelTemp;
}

// Bus slot and index of `rom` in the tables (removed buses excluded); false when no table holds it.
bool find_rom(const ow::Rom &rom, uint8_t &slot, uint8_t &index)
{
  for (uint8_t k = 0; k < ow::kBusMax; ++k)
  {
    const BusRt *b = s_w->bus[k];
    for (uint8_t i = 0; b != nullptr && !b->removed && i < b->count; ++i)
    {
      if (std::memcmp(b->roms[i].b, rom.b, sizeof rom.b) == 0)
      {
        slot = k;
        index = i;
        return true;
      }
    }
  }
  return false;
}

// Removes entry `i` of bus `b` (the later entries move up).
void remove_entry(BusRt &b, uint8_t i)
{
  for (uint8_t k = i; k + 1 < b.count; ++k)
  {
    b.roms[k] = b.roms[k + 1];
    b.s[k] = b.s[k + 1];
  }
  --b.count;
}

// Places `rom` on bus slot `slot` by place_rom(): known, added, moved from the bus that no longer claims it,
// refused as a duplicate (the other bus keeps it) or refused as full.  `index` = its entry on that bus.
ow::RomPlace place(uint8_t slot, const ow::Rom &rom, uint8_t &index)
{
  BusRt &b = *s_w->bus[slot];
  ow::RomOwner owner;
  uint8_t at = 0;
  if (find_rom(rom, owner.bus, at))
  {
    const SensorRt &x = s_w->bus[owner.bus]->s[at];
    owner.claimed = (x.found || x.track.present) && x.track.fails == 0;
  }
  const ow::RomPlace r = ow::place_rom(owner, slot, b.count, total_sensors(), board::kLimits.sensors);
  switch (r)
  {
  case ow::RomPlace::Known:
    index = at;
    break;
  case ow::RomPlace::Add:
    index = b.count++;
    b.roms[index] = rom;
    b.s[index] = SensorRt{};
    b.s[index].family = ow::family_of(rom);
    break;
  case ow::RomPlace::Move:
  {
    BusRt &from = *s_w->bus[owner.bus];
    index = b.count++;
    b.roms[index] = rom;
    b.s[index] = from.s[at];
    remove_entry(from, at);
    char text[ow::kRomTextLen + 1];
    ow::rom_to_text(rom, text);
    LOGI(kTag, "sensor %s moved from %s to %s", text, from.cfg.id, b.cfg.id);
    break;
  }
  case ow::RomPlace::Duplicate:
  case ow::RomPlace::Full:
    break;
  }
  return r;
}

// Records one binding issue (the first cfg::kCluPlugIssueMax are kept, all are counted).
void note_issue(const devices::OutputModule &mod, const devices::PortView &port, uint8_t p, BindingIssue issue)
{
  BindingIssueView v;
  v.sn = mod.sn;
  v.port = port.id;
  std::snprintf(v.target, sizeof v.target, "%s", mod.target[p]);
  v.issue = issue;
  s_w->issues.add(v);
}

// Entry of the bound `rom`: the table that holds it, else the first running bus with room.  nullptr when no bus
// takes it.
SensorRt *bound_entry(const ow::Rom &rom, uint8_t &slot, uint8_t &index)
{
  if (find_rom(rom, slot, index))
  {
    return &s_w->bus[slot]->s[index];
  }
  for (uint8_t k = 0; k < ow::kBusMax; ++k)
  {
    if (s_w->bus[k] != nullptr && !s_w->bus[k]->removed && s_w->bus[k]->running &&
        place(k, rom, index) == ow::RomPlace::Add)
    {
      slot = k;
      return &s_w->bus[k]->s[index];
    }
  }
  return nullptr;
}

// Binds the sensor named by port `p` of `mod`.  A newly bound sensor starts with a new object: one that
// answers gets its value again with the identity and the connect report.
void bind_port(const devices::OutputModule &mod, uint8_t p)
{
  ow::Rom rom;
  uint8_t slot = 0;
  uint8_t index = 0;
  SensorRt *x = ow::target_rom(mod.target[p], rom) ? bound_entry(rom, slot, index) : nullptr;
  if (x == nullptr)
  {
    return;
  }
  const bool moved = ow::binding_moved(x->was_bound, x->sn, x->position, mod.sn, p);
  x->bound = true;
  x->sn = mod.sn;
  x->panel = port_sink(mod, p) == devices::ValueSink::PanelTemp;
  x->hub = x->panel ? 0 : mod.hub;
  x->position = p;
  if (moved)
  {
    ow::sensor_reset(x->link);
    x->value_pending = x->track.present;
  }
}

// Clears the bound flag of every entry before a new binding check; `was_bound` keeps the previous one so an
// unchanged binding does not count as moved (bind_port).
void unbind_all()
{
  for (BusRt *b : s_w->bus)
  {
    for (uint8_t i = 0; b != nullptr && i < b->count; ++i)
    {
      b->s[i].was_bound = b->s[i].bound;
      b->s[i].bound = false;
    }
  }
}

// Checks the "onewire/..." bindings of module `mod` and binds the valid ones.
void check_module(const devices::OutputModule &mod, bool enabled)
{
  for (uint8_t p = 0; p < mod.port_count; ++p)
  {
    devices::PortView port;
    if (mod.target[p][0] == '\0' || !target_in_plugin(mod.target[p], ow::kPluginId) ||
        !devices::port_at(mod.type, p, port))
    {
      continue;
    }
    const BindingIssue issue = ow::binding_issue(mod.target[p], sensor_port(mod, p), enabled);
    if (issue != BindingIssue::None)
    {
      note_issue(mod, port, p, issue);
    }
    if (issue == BindingIssue::None || issue == BindingIssue::ChannelDisabled)
    {
      bind_port(mod, p);
    }
  }
}

// Copies the snapshot when its seq changed, binds the sensors again and checks every "onewire/..." binding
// (lib/plugins/onewire_model binding_issue).  The issue count is logged when it changes.
void refresh_bindings()
{
  const uint32_t seq = grenton::port_outputs_seq();
  if (seq == s_w->last_seq || !grenton::copy_port_outputs(*s_snap))
  {
    return;
  }
  s_w->last_seq = seq;
  unbind_all();
  const uint8_t before = s_w->issues.count();
  s_w->issues.clear();
  const bool enabled = any_enabled(s_w->cfg);
  for (uint8_t m = 0; m < s_snap->count; ++m)
  {
    check_module(s_snap->modules[m], enabled);
  }
  if (s_w->issues.count() != before)
  {
    LOGW(kTag, "port bindings with an irregularity: %u", static_cast<unsigned>(s_w->issues.count()));
  }
}

// Fills `req` with the thermometers of every bus table that the last passes found and no module port names (at most
// cfg::kOneWireBindMax, buses in slot order).
void collect_unbound(grenton::OneWireBindRequest &req)
{
  req.count = 0;
  for (const BusRt *b : s_w->bus)
  {
    for (uint8_t i = 0; b != nullptr && !b->removed && i < b->count && req.count < cfg::kOneWireBindMax; ++i)
    {
      const SensorRt &x = b->s[i];
      if (x.found && !x.bound && ow::thermometer_rom(b->roms[i]))
      {
        std::memcpy(req.roms[req.count++], b->roms[i].b, sizeof b->roms[i].b);
      }
    }
  }
}

// Posts the unbound thermometers of a finished pass to the grenton task (A-131), once the binding check after the
// pass ran (bindings current: a bound ROM is never posted); a refused post (the previous request still waits) is
// offered again at the next step.  An empty request clears the unbound list of the dashboard.
void post_auto_bind()
{
  if (!s_w->bind_due || s_w->last_seq == 0xFFFFFFFFu)
  {
    return;
  }
  collect_unbound(s_w->bind_req);
  s_w->bind_due = !grenton::post_onewire_bind(s_w->bind_req);
}

// --- Stage 4: bus operations ---

// Prepares the table of bus `b` for a new scan pass: a start or requested pass keeps only the bound entries (with
// their state), an automatic pass keeps every entry (an unbound thermometer seen again keeps its readings); in both
// the found marks are cleared.  A bound entry is never dropped by a scan (A-131: loss only by failed reads).
void compact_table(BusRt &b)
{
  if (!b.cycle.auto_pass())
  {
    b.count = ow::keep_entries(b.roms, b.s, b.count, false);
  }
  for (uint8_t i = 0; i < b.count; ++i)
  {
    b.s[i].found = false;
  }
}

// After a complete automatic pass of bus `b` (`r` Done or NoDevices): the unbound entries the pass did not see are
// gone from the bus and leave the table; the bound ones stay.
void prune_after_auto_pass(BusRt &b, ow::SearchResult r)
{
  if (b.cycle.auto_pass() && (r == ow::SearchResult::Done || r == ow::SearchResult::NoDevices))
  {
    b.count = ow::keep_entries(b.roms, b.s, b.count, true);
  }
}

// Ends a scan pass of bus `b`: state, log line (only a new problem or a changed device count), bus state.
void finish_scan(BusRt &b, ow::SearchResult r, uint32_t now_ms)
{
  const ow::ScanPass prev{ b.last_scan_result, b.status.too_many, b.last_scan_found };
  const ow::ScanPass now{ r, b.scan_full, b.scan_found };
  const ow::ScanLog line = ow::scan_log(!b.scanned, prev, now);
  b.scan_active = false;
  b.last_scan_ms = now_ms;
  b.scanned = true;
  b.last_scan_result = r;
  b.last_scan_found = b.scan_found;
  b.status.too_many = b.scan_full;
  b.status.duplicate_roms = b.scan_dups;
  // A normal pass logs nothing (Z-1006); a new problem warns once, a changed device count is noted.
  if (line == ow::ScanLog::Warn)
  {
    LOGW(kTag, "%s scan: %u device(s), %s%s", b.cfg.id, static_cast<unsigned>(b.scan_found),
         ow::search_result_name(r), b.scan_full ? ", table full" : "");
  }
  else if (line == ow::ScanLog::Info)
  {
    LOGI(kTag, "%s scan: %u device(s), was %u", b.cfg.id, static_cast<unsigned>(b.scan_found),
         static_cast<unsigned>(prev.found));
  }
  if (r == ow::SearchResult::NoDevices)
  {
    set_state(b, ow::BusState::NoDevices);
  }
  else if (r == ow::SearchResult::BusError)
  {
    set_state(b, ow::BusState::BusError);
  }
  else
  {
    set_state(b, ow::BusState::Ok);
  }
}

// Records a ROM the scan of slot `slot` found: placed, or counted as a duplicate (warned) or as no room.
// Returns false when the pass has to end (no room).
bool scan_found_rom(uint8_t slot, const ow::Rom &rom)
{
  BusRt &b = *s_w->bus[slot];
  uint8_t index = 0;
  const ow::RomPlace r = place(slot, rom, index);
  if (r == ow::RomPlace::Duplicate)
  {
    ++b.scan_dups;
    char text[ow::kRomTextLen + 1];
    ow::rom_to_text(rom, text);
    LOGW(kTag, "%s: %s on another bus too (duplicate_rom), kept there", b.cfg.id, text);
    return true;
  }
  if (r == ow::RomPlace::Full)
  {
    b.scan_full = true;
    return false;
  }
  b.scan_new = b.scan_new || r == ow::RomPlace::Add;
  b.s[index].found = true;
  return true;
}

// One search step of slot `slot` (one device found per call); the pass is bounded by cfg::kOneWireScanMaxSteps.
void scan_step(uint8_t slot, uint32_t now_ms)
{
  BusRt &b = *s_w->bus[slot];
  if (!b.scan_active)
  {
    compact_table(b);
    b.search.begin();
    b.scan_active = true;
    b.scan_steps = 0;
    b.scan_found = 0;
    b.scan_new = false;
    b.scan_full = false;
    b.scan_dups = 0;
  }
  ow::Rom rom;
  ow::SearchResult r = ow::SearchResult::BusError;
  {
    const onewire_bus::Bus::Session session(b.drv); // one channel enable over the whole step (Z-233)
    r = b.search.next(b.drv, rom);
  }
  ++b.scan_steps;
  bool finished = r != ow::SearchResult::Found || b.scan_steps >= cfg::kOneWireScanMaxSteps;
  if (r == ow::SearchResult::Found)
  {
    ++b.scan_found;
    finished = !scan_found_rom(slot, rom) || finished;
  }
  else if (r == ow::SearchResult::CrcError)
  {
    ++b.status.crc_errors;
  }
  if (finished)
  {
    finish_scan(b, r, now_ms);
    prune_after_auto_pass(b, r);
    s_w->last_seq = 0xFFFFFFFFu; // bound ROMs dropped by compact_table() join again
    // A complete pass: its unbound thermometers go to the grenton task after the binding check (A-131).
    s_w->bind_due = s_w->bind_due || r == ow::SearchResult::Done || r == ow::SearchResult::NoDevices;
  }
  b.cycle.scan_step_done(finished, now_ms, finished && r == ow::SearchResult::NoDevices, b.scan_new);
}

// Reset, skip ROM, convert T: every thermometer of bus `b` starts its conversion at once.
void convert_all(BusRt &b, uint32_t now_ms)
{
  const onewire_bus::Bus::Session session(b.drv); // reset and write under one channel enable (Z-233)
  bool presence = false;
  if (!b.drv.reset(presence))
  {
    set_state(b, ow::BusState::BusError);
    b.cycle.converted(false, now_ms);
    return;
  }
  if (!presence)
  {
    set_state(b, ow::BusState::NoDevices);
    b.cycle.converted(false, now_ms);
    return;
  }
  const uint8_t cmd[] = {ow::kCmdSkipRom, ow::kCmdConvertT};
  const bool ok = b.drv.write_bytes(cmd, sizeof cmd);
  set_state(b, ok ? ow::BusState::Ok : ow::BusState::BusError);
  b.cycle.converted(ok, now_ms);
}

// Longest conversion of the thermometers in the table of `b` (12 bits until a reading says otherwise).
uint32_t conversion_time(const BusRt &b)
{
  uint32_t ms = 0;
  for (uint8_t i = 0; i < b.count; ++i)
  {
    const SensorRt &x = b.s[i];
    if (x.family == ow::Family::Unsupported)
    {
      continue;
    }
    const uint32_t t = x.has_value ? ow::conversion_ms(x.bits) : ow::kConversionMaxMs;
    ms = t > ms ? t : ms;
  }
  return ms == 0 ? ow::kConversionMaxMs : ms;
}

// Match ROM and read the scratchpad of sensor `i` of `b`, at most 1 + cfg::kOneWireReadRetries times, holding the
// bus (RMT channels enabled) over all attempts.
ow::ReadError read_scratchpad(BusRt &b, uint8_t i, ow::Reading &out)
{
  const onewire_bus::Bus::Session session(b.drv); // every attempt under one channel enable (Z-233)
  ow::ReadError err = ow::ReadError::NoResponse;
  for (uint8_t attempt = 0; attempt <= cfg::kOneWireReadRetries; ++attempt)
  {
    bool presence = false;
    if (!b.drv.reset(presence) || !presence)
    {
      err = ow::ReadError::NoResponse;
      continue;
    }
    uint8_t cmd[onewire_bus::Bus::kMaxWriteBytes] = {ow::kCmdMatchRom};
    std::memcpy(&cmd[1], b.roms[i].b, sizeof b.roms[i].b);
    cmd[9] = ow::kCmdReadScratchpad;
    uint8_t sp[ow::kScratchpadLen] = {};
    if (!b.drv.write_bytes(cmd, sizeof cmd) || !b.drv.read_bytes(sp, sizeof sp))
    {
      err = ow::ReadError::NoResponse;
      continue;
    }
    err = ow::parse_scratchpad(b.s[i].family, sp, out);
    if (err == ow::ReadError::Ok)
    {
      return err;
    }
    if (err == ow::ReadError::Crc)
    {
      ++b.status.crc_errors;
    }
  }
  return err;
}

// Reads sensor `i` of `b` and tracks it: a reading is kept and delivered, a failure counted; the transitions
// (connected, lost) are logged once each.
void read_sensor(BusRt &b, uint8_t i, uint32_t now_ms)
{
  SensorRt &x = b.s[i];
  if (x.family == ow::Family::Unsupported)
  {
    return;
  }
  ow::Reading reading;
  const ow::ReadError err = read_scratchpad(b, i, reading);
  const bool ok = err == ow::ReadError::Ok;
  x.last_error = err;
  // Tracking and the average in one step (lib/plugins/onewire_model sensor_read): a valid reading updates the
  // reported value (x.sixteenths), a loss clears the readings.
  const ow::TrackEvent event = ow::sensor_read(x.track, x.avg, ok, reading.sixteenths, cfg::kOneWireLostAfterReads,
                                               cfg::kOneWireAverageReads, x.sixteenths);
  if (ok)
  {
    x.has_value = true;
    x.bits = reading.bits;
    x.value_ms = now_ms;
    x.value_pending = true;
  }
  else
  {
    ++x.errors;
    if (err != ow::ReadError::Crc)
    {
      ++b.read_errors;
    }
  }
  char rom[ow::kRomTextLen + 1];
  switch (event)
  {
  case ow::TrackEvent::Connected:
    // The value of this reading carries the connect report (and the identity when the object has none).
    ow::rom_to_text(b.roms[i], rom);
    LOGI(kTag, "%s: sensor %s answers", b.cfg.id, rom);
    break;
  case ow::TrackEvent::Lost:
    ow::rom_to_text(b.roms[i], rom);
    LOGW(kTag, "%s: sensor %s lost (%s)", b.cfg.id, rom, ow::read_error_name(err));
    x.lost_pending = x.lost_pending || (ow::sensor_end(x.link, true).disconnect && x.bound);
    x.value_pending = false;
    break;
  case ow::TrackEvent::None:
    break;
  }
}

// One operation of the cycle of the next bus (round robin over the buses that have a state).
void bus_step(uint32_t now_ms)
{
  bool active[ow::kBusMax];
  for (uint8_t i = 0; i < ow::kBusMax; ++i)
  {
    active[i] = s_w->bus[i] != nullptr && !s_w->bus[i]->removed;
  }
  const uint8_t slot = ow::next_bus(s_w->last_bus, active, ow::kBusMax);
  if (slot == ow::kNoBus)
  {
    return;
  }
  s_w->last_bus = slot;
  BusRt &b = *s_w->bus[slot];
  const ow::Step st = b.cycle.next(now_ms, b.running, b.count, conversion_time(b), cfg::kOneWirePeriodMs);
  switch (st.phase)
  {
  case ow::Phase::Scan:
    scan_step(slot, now_ms);
    break;
  case ow::Phase::Convert:
    convert_all(b, now_ms);
    break;
  case ow::Phase::Read:
    if (st.index < b.count)
    {
      read_sensor(b, st.index, now_ms);
    }
    b.cycle.read_done();
    break;
  case ow::Phase::Off:
  case ow::Phase::Wait:
  case ow::Phase::Idle:
    break;
  }
}

// --- Stage 5: delivery ---

// Looks the coefficients of every sensor of `b` up again after a table change (onewire::cal_generation); a sensor
// whose coefficients changed sends its value again, so the module object gets the newly corrected value at once.
void refresh_calibration(BusRt &b)
{
  const uint32_t gen = onewire::cal_generation();
  for (uint8_t i = 0; i < b.count; ++i)
  {
    SensorRt &x = b.s[i];
    if (x.cal_gen == gen)
    {
      continue;
    }
    const ow::Coeff next = onewire::cal_coeff(b.roms[i]);
    const bool changed = ow::cal_differs(x.cal, next);
    x.cal = next;
    x.cal_gen = gen;
    x.value_pending = x.value_pending || (changed && x.has_value && x.track.present);
  }
}

// Posts the pending reports of every bound sensor of `b`, and the pending disconnects of a removed bus (whose
// entries the binding check unbound); a refused post stays pending for the next loop.  A
// value carries the identity its object still needs (lib/plugins/onewire_model SensorLink); the hub model on the
// grenton side turns the value and the loss into the module's records (N-3).  The link records a post only when
// taken.  After a Lua load the objects are new: the value of a sensor that answers goes again (the bus state
// decides, not the link); a load is also one too fast to show Lua unloaded (load counter, status_hold).
void deliver(BusRt &b, bool lua_reloaded)
{
  for (uint8_t i = 0; i < b.count; ++i)
  {
    SensorRt &x = b.s[i];
    // The disconnect goes before the bound test: a removed bus is unbound by the binding check that follows
    // its stop, and its entries still name their objects (ow::post_lost).
    if (x.panel)
    {
      x.lost_pending = false; // a panel keeps its last temperature; its object has no disconnect record
    }
    else if (ow::post_lost(x.lost_pending, x.bound, b.removed))
    {
      grenton::PortValueEvent ev{x.sn, x.position, false, 0.0f};
      ev.lost = true;
      x.lost_pending = !grenton::post_port_value(ev);
    }
    if (!x.bound)
    {
      continue;
    }
    if (lua_reloaded)
    {
      ow::sensor_reset(x.link);
      x.value_pending = x.value_pending || x.track.present;
    }
    if (x.value_pending && x.track.present)
    {
      const ow::SensorReport rep = ow::sensor_value_report(x.link);
      // Hundredths as the value, the grenton side rounds them back exactly: uncorrected the hub module's (raw * 6 +
      // raw / 4), corrected a * t + b rounded (lib/plugins/onewire_model cal_apply).
      const int32_t hundredths = ow::cal_apply(x.cal, x.sixteenths).hundredths;
      grenton::PortValueEvent ev{x.sn, x.position, true, static_cast<float>(hundredths) / 100.0f};
      // A panel temperature is a plain value (PanelTemp sink); only a ONE_WIRE object takes the identity.
      ev.has_ident = !x.panel && rep.ident;
      ev.hub_sn = x.panel ? 0 : x.hub;
      ev.sensor_sn = x.panel ? 0 : ow::sensor_serial48(b.roms[i]);
      if (grenton::post_port_value(ev))
      {
        x.value_pending = false;
        ow::sensor_value_sent(x.link);
      }
    }
  }
}

// --- Stage 6: view ---

// True for a thermometer that failed cfg::kOneWireLostAfterReads read cycles in a row (or never answered
// that many times): "zgubiony" on the page and the dashboard.
bool sensor_lost(const SensorRt &x)
{
  return x.family != ow::Family::Unsupported && !x.track.present && x.track.fails >= cfg::kOneWireLostAfterReads;
}

// Builds the status entry of bus `b` and adds its counts to the totals `st`.
void bus_status(BusRt &b, uint32_t now_ms, OneWireStatus &st)
{
  OneWireBusStatus &bs = b.status;
  std::snprintf(bs.id, sizeof bs.id, "%s", b.cfg.id);
  bs.gpio = b.cfg.gpio;
  bs.state = b.state;
  bs.sensors = b.count;
  bs.present = 0;
  bs.lost = 0;
  bs.scanning = b.cycle.scan_pending();
  for (uint8_t i = 0; i < b.count; ++i)
  {
    const SensorRt &x = b.s[i];
    bs.present += x.track.present ? 1 : 0;
    bs.lost += sensor_lost(x) ? 1 : 0;
    st.bound += x.bound ? 1 : 0;
    st.unsupported += x.family == ow::Family::Unsupported ? 1 : 0;
  }
  st.sensors += bs.sensors;
  st.present += bs.present;
  st.lost += bs.lost;
  st.crc_errors += bs.crc_errors;
  st.read_errors += b.read_errors;
  st.scanning = st.scanning || bs.scanning;
  st.too_many = st.too_many || bs.too_many;
  st.duplicate_roms += bs.duplicate_roms;
  // The newest finished scan of any bus stands for the deprecated single-bus scan fields.
  if (b.scanned && (!st.scanned || (now_ms - b.last_scan_ms) / 1000u <= st.last_scan_age_s))
  {
    st.scanned = true;
    st.last_scan_age_s = (now_ms - b.last_scan_ms) / 1000u;
    st.last_scan_found = b.last_scan_found;
    st.last_scan_result = b.last_scan_result;
  }
}

// Status entry of a configured bus without a state: off, or the driver error of a failed allocation.
OneWireBusStatus idle_bus_status(const ow::BusConfig &c, bool no_memory)
{
  OneWireBusStatus bs;
  std::snprintf(bs.id, sizeof bs.id, "%s", c.id);
  bs.gpio = c.gpio;
  bs.state = c.enabled && no_memory ? ow::BusState::DriverError : ow::BusState::Off;
  return bs;
}

// Totals and one entry per configured bus, in the order of the configuration.
void build_status(uint32_t now_ms)
{
  OneWireStatus &st = s_w->status;
  const BoardConfigState config = onewire_config_state();
  st = OneWireStatus{};
  st.config = config;
  st.enabled = s_w->have_cfg && any_enabled(s_w->cfg);
  ow::BusState states[ow::kBusMax];
  for (uint8_t i = 0; s_w->have_cfg && i < s_w->cfg.bus_count; ++i)
  {
    const ow::BusConfig &c = s_w->cfg.buses[i];
    const uint8_t slot = slot_of(c.id);
    if (slot != ow::kNoBus)
    {
      bus_status(*s_w->bus[slot], now_ms, st);
    }
    st.buses[i] = slot != ow::kNoBus ? s_w->bus[slot]->status : idle_bus_status(c, s_w->bus_no_memory);
    states[i] = st.buses[i].state;
    st.bus_count = static_cast<uint8_t>(i + 1);
  }
  st.gpio = st.bus_count > 0 ? st.buses[0].gpio : ow::kNoPin;
  st.bus = ow::worst_state(states, st.bus_count);
  if (!st.scanned)
  {
    st.last_scan_age_s = 0;
  }
  st.binding_issues = s_w->issues.count();
  st.awaiting_sensors = ow::awaiting_sensors(config == BoardConfigState::Missing, st.sensors);
  ow::HealthInput h;
  h.bus = st.bus;
  h.awaiting_sensors = st.awaiting_sensors;
  h.lost = st.lost;
  h.binding_issues = st.binding_issues;
  h.crc_errors = st.crc_errors;
  h.too_many = st.too_many;
  h.duplicate_roms = st.duplicate_roms;
  st.level = ow::health_level(h);
}

// Copies the sensor views of bus `b` (under s_view_mu).
void publish_bus_views(BusRt &b, uint32_t now_ms)
{
  b.view_count = b.count;
  for (uint8_t i = 0; i < b.count; ++i)
  {
    const SensorRt &x = b.s[i];
    OneWireSensorView &v = b.views[i];
    ow::rom_to_text(b.roms[i], v.rom);
    v.family = x.family;
    // memcpy of the equal-sized, terminated id: snprintf here makes GCC -Os (classic ESP32) report a false
    // -Wrestrict overlap.
    static_assert(sizeof v.bus == sizeof b.cfg.id, "bus id buffers differ");
    std::memcpy(v.bus, b.cfg.id, sizeof v.bus);
    v.bus[sizeof v.bus - 1] = '\0';
    v.gpio = b.cfg.gpio;
    v.clu_sn = ow::clu_sensor_sn(b.roms[i]);
    v.found = x.found;
    v.bound = x.bound;
    v.sn = x.sn;
    v.present = x.track.present;
    v.lost = sensor_lost(x);
    v.has_value = x.has_value;
    v.tenths = ow::cal_apply(x.cal, x.sixteenths).tenths;
    v.corrected = x.cal.on;
    v.raw_tenths = ow::to_tenths(x.sixteenths);
    v.bits = x.bits;
    v.age_s = x.has_value ? (now_ms - x.value_ms) / 1000u : 0;
    v.errors = x.errors;
    v.last_error = x.last_error;
  }
}

// Builds the status and the sensor views and copies them for the HTTP handlers (skipped when a reader
// holds the mutex longer than cfg::kOneWireViewLockWaitMs; the next loop publishes again).
void publish_view(uint32_t now_ms)
{
  build_status(now_ms);
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kOneWireViewLockWaitMs));
  if (!lock.locked())
  {
    return;
  }
  s_w->view = s_w->status;
  for (BusRt *b : s_w->bus)
  {
    if (b != nullptr && !b->removed)
    {
      publish_bus_views(*b, now_ms);
    }
  }
  s_w->view_issues = s_w->issues;
}

// Allocates the common working state when a configuration switches a bus on; it takes that configuration in its
// first step (take_config).  Published under s_view_mu.  Without memory false, logged once per episode.
bool open_work()
{
  void *mem = psram::allocate(sizeof(Work), "onewire plugin state", kTag);
  void *snap = psram::allocate(sizeof(grenton::PortOutputsSnapshot), "onewire outputs snapshot", kTag);
  if (mem == nullptr || snap == nullptr)
  {
    psram::release(mem);
    psram::release(snap);
    if (!s_no_memory.exchange(true, std::memory_order_acq_rel))
    {
      LOGE(kTag, "plugin state alloc failed (%u + %u B): 1-Wire off", static_cast<unsigned>(sizeof(Work)),
           static_cast<unsigned>(sizeof(grenton::PortOutputsSnapshot)));
    }
    return false;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kOneWireViewLockWaitMs));
  if (!lock.locked())
  {
    psram::release(mem);
    psram::release(snap);
    return false;
  }
  s_w = new (mem) Work{};
  s_snap = new (snap) grenton::PortOutputsSnapshot{};
  s_no_memory.store(false, std::memory_order_release);
  s_ready.store(true, std::memory_order_release);
  LOGI(kTag, "plugin state allocated (%u + %u B)", static_cast<unsigned>(sizeof(Work)),
       static_cast<unsigned>(sizeof(grenton::PortOutputsSnapshot)));
  return true;
}

// Frees every removed bus whose reports went to grenton.
void close_removed_buses()
{
  for (uint8_t i = 0; i < ow::kBusMax; ++i)
  {
    if (s_w->bus[i] != nullptr && s_w->bus[i]->removed && !has_pending(*s_w->bus[i]))
    {
      close_bus(i);
    }
  }
}

// True when the plugin may give its common memory back: no bus is on in the configuration and every bus state
// is freed.
bool may_close()
{
  if (s_w->have_cfg && any_enabled(s_w->cfg))
  {
    return false;
  }
  for (const BusRt *b : s_w->bus)
  {
    if (b != nullptr)
    {
      return false;
    }
  }
  return true;
}

// Frees the common working state; the handlers see nullptr under s_view_mu.  With the lock busy the next loop
// tries again.  cluio task.
void close_work()
{
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kOneWireViewLockWaitMs));
  if (!lock.locked())
  {
    return;
  }
  s_ready.store(false, std::memory_order_release);
  Work *w = s_w;
  grenton::PortOutputsSnapshot *sn = s_snap;
  s_w = nullptr;
  s_snap = nullptr;
  w->~Work();
  psram::release(w);
  // The snapshot's modules and port blocks belong to it: destroyed before the shell is freed (Z-187).
  if (sn != nullptr)
  {
    sn->~Outputs();
  }
  psram::release(sn);
  LOGI(kTag, "plugin off, state freed");
}

// While off: a waiting configuration that keeps every bus off is taken here (nothing to allocate); one that
// switches a bus on leaves the flag for take_config and returns true.
bool switched_on()
{
  if (!onewire::config_pending())
  {
    return false;
  }
  onewire_model::Config next;
  if (!onewire_config_saved(next))
  {
    return false;
  }
  if (any_enabled(next))
  {
    return true;
  }
  onewire::take_pending_config(next);
  s_no_memory.store(false, std::memory_order_release);
  return false;
}

// Status while the plugin holds no working state: every configured bus off (or the "no memory" error when one is
// on), with the load state of the configuration file.
OneWireStatus idle_status()
{
  OneWireStatus st;
  st.config = onewire_config_state();
  const bool no_memory = s_no_memory.load(std::memory_order_acquire);
  onewire_model::Config saved;
  onewire_config_saved(saved);
  ow::BusState states[ow::kBusMax];
  for (uint8_t i = 0; i < saved.bus_count && i < ow::kBusMax; ++i)
  {
    st.buses[i] = idle_bus_status(saved.buses[i], no_memory);
    states[i] = st.buses[i].state;
    st.bus_count = static_cast<uint8_t>(i + 1);
  }
  st.gpio = st.bus_count > 0 ? st.buses[0].gpio : ow::kNoPin;
  st.no_memory = no_memory;
  if (no_memory)
  {
    st.enabled = true;
    st.bus = ow::worst_state(states, st.bus_count);
    ow::HealthInput h;
    h.bus = st.bus;
    st.level = ow::health_level(h);
  }
  return st;
}

} // namespace

namespace onewire
{

// The view mutex and the thermometer correction; the working state follows the configuration (step).
void init()
{
  s_view_mu = xSemaphoreCreateMutexStatic(&s_view_mu_buf);
  cal_init();
}

// A scan the web page asked for (POST /api/plugins/onewire/scan) goes to every bus that is not removed.
void apply_scan_request()
{
  if (!take_scan_request())
  {
    return;
  }
  for (BusRt *b : s_w->bus)
  {
    if (b != nullptr && !b->removed)
    {
      b->cycle.request_scan();
    }
  }
}

// Stage 5 for every bus.  Lua state: a load hands the values over again.  A status read that timed out keeps the
// last value (Z-152).
void deliver_all()
{
  const grenton::Snapshot gst = grenton::status();
  const bool lua = status_hold::pick(gst.read_ok, gst.lua_loaded, s_w->lua_loaded);
  const uint32_t loads = status_hold::pick(gst.read_ok, gst.lua_loads, s_w->lua_loads);
  const bool reloaded = status_hold::lua_reloaded(lua, loads, s_w->lua_loaded, s_w->lua_loads);
  s_w->lua_loaded = lua;
  s_w->lua_loads = loads;
  for (BusRt *b : s_w->bus)
  {
    if (b != nullptr)
    {
      refresh_calibration(*b);
      deliver(*b, reloaded);
    }
  }
}

// The six stages of the header comment.
void step(uint32_t now_ms)
{
  // The correction follows its switch also while every bus is off (its table is shown on the page).
  cal_step();
  // Off: no working state; it is allocated when a configuration switches a bus on.
  if (s_w == nullptr && (!switched_on() || !open_work()))
  {
    return;
  }
  supervisor::mark(supervisor::Task::CluIo, supervisor::Stage::CluIoOneWire);
  take_config();
  open_buses();
  for (BusRt *b : s_w->bus)
  {
    if (b != nullptr && !b->removed)
    {
      b->running = drive_bus(*b, now_ms);
      if (!b->running && b->drv.running())
      {
        stop_bus(*b);
      }
    }
  }
  apply_scan_request();
  refresh_bindings();
  post_auto_bind();
  bus_step(now_ms);
  deliver_all();
  publish_view(now_ms);
  close_removed_buses();
  if (may_close())
  {
    close_work();
  }
}

} // namespace onewire

// --- Public API (plugins.h) ---

// Copy of the published status; the idle status (off, or "no memory") without a working state or while
// the view is busy.
OneWireStatus onewire_status()
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return idle_status();
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kOneWireViewLockWaitMs));
  return lock.locked() && s_w != nullptr ? s_w->view : idle_status();
}

// Sensors in the published views of every bus (0 when busy).
size_t onewire_sensor_count()
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return 0;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kOneWireViewLockWaitMs));
  if (!lock.locked() || s_w == nullptr)
  {
    return 0;
  }
  size_t n = 0;
  for (const BusRt *b : s_w->bus)
  {
    n += b != nullptr ? b->view_count : 0;
  }
  return n;
}

// Copy of one sensor view; the buses are counted in slot order.
bool onewire_sensor_at(size_t index, OneWireSensorView &out)
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kOneWireViewLockWaitMs));
  if (!lock.locked() || s_w == nullptr)
  {
    return false;
  }
  for (const BusRt *b : s_w->bus)
  {
    const size_t n = b != nullptr ? b->view_count : 0;
    if (index < n)
    {
      out = b->views[index];
      return true;
    }
    index -= n;
  }
  return false;
}

// Count of the last published binding check.
size_t onewire_binding_issue_count()
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return 0;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kOneWireViewLockWaitMs));
  return lock.locked() && s_w != nullptr ? s_w->view_issues.count() : 0;
}

// Copy of one kept binding issue.
bool onewire_binding_issue_at(size_t index, BindingIssueView &out)
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kOneWireViewLockWaitMs));
  if (!lock.locked() || s_w == nullptr || index >= s_w->view_issues.kept())
  {
    return false;
  }
  out = s_w->view_issues.at(index);
  return true;
}

} // namespace plugins
