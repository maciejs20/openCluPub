// 1-Wire automatic binding in the grenton task (A-131, op. 2026-12-02; docs/clu-plugins.md 12.1): the request of the
// bus plugin (thermometers a finished scan pass found that no module names) is applied to a copy of the module list
// (devices::auto_bind_sensor: the first hub module with room), checked like a write from the web page
// (devices::check_auto_bind) and saved once per request through commit_list(); the view for /api/status lists the
// thermometers left unbound with the reason and, rechecked every cfg::kOneWireNewCheckMs, the bound thermometers the
// loaded project has no ONEW_SENSOR object for (Object Manager needs a discovery).  Nothing new is stored: the view is
// derived from the live list and the loaded project.
//
// Threads: post_onewire_bind() runs on the cluio task (no wait), copy_onewire_bind() on any task (bounded wait),
// poll_onewire_bind() on the grenton task; the request slot and the view are guarded by Runtime::ow_bind_mu, the work
// copies of OneWireBindBox belong to the grenton task.

#include "grenton/internal/runtime.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "app/app_config.h"
#include "core/log.h"
#include "bsp/board.h"
#include "core/rtos_lock.h"
#include "grenton/engine.h"
#include "hub_sensors.h"
#include "onewire_proto.h"
#include "plugins/plugins.h"

namespace grenton
{

// Fills the slot when it is free; the lock is taken without waiting.
bool post_onewire_bind(const OneWireBindRequest &request)
{
  internal::Runtime &rt = internal::runtime();
  if (rt.ow_bind == nullptr)
  {
    return false;
  }
  const rtos::MutexLock lock(rt.ow_bind_mu, 0);
  if (!lock.locked() || rt.ow_bind->request_full)
  {
    return false;
  }
  rt.ow_bind->request = request;
  rt.ow_bind->request_full = true;
  return true;
}

// Copies the published view under the lock.
bool copy_onewire_bind(OneWireBindView &out)
{
  out = OneWireBindView{};
  internal::Runtime &rt = internal::runtime();
  if (rt.ow_bind == nullptr)
  {
    return false;
  }
  const rtos::MutexLock lock(rt.ow_bind_mu, pdMS_TO_TICKS(cfg::kOneWireBindLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  out = rt.ow_bind->view;
  return true;
}

} // namespace grenton

namespace grenton::internal
{
namespace
{

namespace ow = onewire_model;

constexpr const char *kTag = "clu";

// Moves a waiting request into the work copy; false when none waits or the lock is busy (the next pass tries again).
bool take_request(OneWireBindBox &box, SemaphoreHandle_t mu)
{
  const rtos::MutexLock lock(mu, pdMS_TO_TICKS(cfg::kOneWireBindLockWaitMs));
  if (!lock.locked() || !box.request_full)
  {
    return false;
  }
  box.work_request = box.request;
  box.request_full = false;
  return true;
}

// Binds the thermometer `rom` on `next` (SN of F-82, name "1W <rom>", source "onewire/<rom>"; a hub module is created
// when the list has none, op. 2026-12-02).  `hub` gets the SN of a created hub, else 0.  Returns the result.
devices::AutoBind bind_rom(Runtime &rt, devices::List &next, const ow::Rom &rom, std::uint32_t &hub)
{
  char text[ow::kRomTextLen + 1];
  ow::rom_to_text(rom, text);
  char name[ow::kSensorNameLen + 1];
  ow::sensor_name(&rom, 0, name, sizeof name);
  char target[devices::kTargetMax + 1];
  std::snprintf(target, sizeof target, "%s%s", devices::kOneWireTargetPrefix, text);
  const devices::SensorBind in{ow::clu_sensor_sn(rom), name, target, true, rt.sn, grenton::module_types()};
  return devices::auto_bind_sensor(next, in, &hub);
}

// Checks and saves `next` (the live list with `added` new entries); true when saved.  A failure is logged once until
// a save succeeds; the thermometers are then listed as save_failed and the next pass tries again.
bool commit_bound(Runtime &rt, OneWireBindBox &box, devices::List &next, std::uint8_t added)
{
  next.rev = rt.work->devices.rev + 1;
  const devices::ValidationResult checked =
      devices::check_auto_bind(rt.sn, rt.work->devices, next, grenton::module_types());
  const CommitOutcome outcome = checked.ok() ? commit_list(rt, next) : CommitOutcome::Publish;
  if (outcome == CommitOutcome::Ok)
  {
    LOGI(kTag, "1-Wire: %u new sensor(s) bound", static_cast<unsigned>(added));
    box.commit_failed = false;
    return true;
  }
  if (!box.commit_failed)
  {
    LOGW(kTag, "1-Wire: new sensors not bound (%s, outcome %u)", checked.ok() ? "save" : checked.field,
         static_cast<unsigned>(outcome));
    box.commit_failed = true;
  }
  return false;
}

// Lists every thermometer of the work request whose outcome (after the save) needs a warning, and remembers a saved
// created hub.
void record_results(OneWireBindBox &box, bool saved, std::uint32_t hub)
{
  OneWireBindView &view = box.work_view;
  for (std::uint8_t i = 0; i < box.work_request.count && i < cfg::kOneWireBindMax; ++i)
  {
    const devices::AutoBind r = devices::bind_outcome(box.results[i], saved);
    if (devices::listed_unbound(r) && view.unbound_count < cfg::kOneWireBindMax)
    {
      OneWireUnbound &u = view.unbound[view.unbound_count++];
      ow::Rom rom;
      std::memcpy(rom.b, box.work_request.roms[i], sizeof rom.b);
      ow::rom_to_text(rom, u.rom);
      u.reason = r;
    }
  }
  if (saved && hub != 0 && box.created_count < cfg::kOneWireNewHubsMax &&
      std::find(box.created_hubs, box.created_hubs + box.created_count, hub) == box.created_hubs + box.created_count)
  {
    box.created_hubs[box.created_count++] = hub;
  }
}

// Applies the work request to a copy of the live list; only a list with an added entry is saved.  The unbound list of
// the work view is replaced by the results of this request.
void apply_request(Runtime &rt, OneWireBindBox &box)
{
  box.work_view.unbound_count = 0;
  devices::List next;
  // An empty request only clears the unbound list; the list is copied only when there is something to bind.
  if (box.work_request.count == 0 || !devices::list_policy(gate_mode()).accept_put ||
      !devices::copy_list(rt.work->devices, next))
  {
    return;
  }
  std::uint8_t added = 0;
  std::uint32_t created = 0;
  for (std::uint8_t i = 0; i < box.work_request.count && i < cfg::kOneWireBindMax; ++i)
  {
    ow::Rom rom;
    std::memcpy(rom.b, box.work_request.roms[i], sizeof rom.b);
    std::uint32_t hub = 0;
    box.results[i] = bind_rom(rt, next, rom, hub);
    created = hub != 0 ? hub : created;
    added += box.results[i] == devices::AutoBind::Added ? 1 : 0;
  }
  record_results(box, added > 0 && commit_bound(rt, box, next, added), created);
}

// Drops from the created hubs every one that is no longer on the live list, so a hub created again with the same SN
// is remembered once.
void prune_created(const Runtime &rt, OneWireBindBox &box)
{
  std::uint8_t kept = 0;
  for (std::uint8_t h = 0; h < box.created_count; ++h)
  {
    bool listed = false;
    for (std::uint8_t i = 0; i < rt.work->devices.count && !listed; ++i)
    {
      listed = rt.work->devices.modules[i].sn == box.created_hubs[h];
    }
    if (listed)
    {
      box.created_hubs[kept++] = box.created_hubs[h];
    }
  }
  box.created_count = kept;
}

// The created hubs that still carry a sensor of the new list go into the view.
void refresh_hubs(const OneWireBindBox &box, OneWireBindView &view)
{
  view.hub_count = 0;
  for (std::uint8_t h = 0; h < box.created_count; ++h)
  {
    bool named = false;
    for (std::uint8_t i = 0; i < view.new_count && !named; ++i)
    {
      named = view.news[i].hub_sn == box.created_hubs[h];
    }
    if (named)
    {
      view.new_hubs[view.hub_count++] = box.created_hubs[h];
    }
  }
}

// True when the bus plugin's view has `rom` answering: seen by a scan of its bus or read in the last cycle, and not
// lost (op. 2026-12-02: a lost thermometer may be removed).  Fails open: a view that is busy (lock timeout), a plugin
// that is not ready or a board without 1-Wire count as not answering, so the removal is allowed.
bool rom_present(const char *rom)
{
  if constexpr (board::kFeatures.onewire)
  {
    const std::size_t n = plugins::onewire_sensor_count();
    for (std::size_t i = 0; i < n; ++i)
    {
      plugins::OneWireSensorView v;
      if (plugins::onewire_sensor_at(i, v) && std::strcmp(v.rom, rom) == 0)
      {
        return (v.present || v.found) && !v.lost;
      }
    }
  }
  return false;
}

// Has-object callback of devices::new_sensor(): the open project's ONEW_SENSOR objects.
bool has_object(std::uint32_t sn)
{
  return engine::onewire_object(sn);
}

// Rebuilds the new-sensor list of the work view from the live list and the loaded project.
void refresh_new(const Runtime &rt, OneWireBindView &view)
{
  view.new_count = 0;
  view.new_total = 0;
  const devices::List &list = rt.work->devices;
  for (std::uint8_t i = 0; i < list.count; ++i)
  {
    char rom[sizeof OneWireNewSensor::rom];
    if (!devices::new_sensor(list.modules[i], &has_object, rom, sizeof rom))
    {
      continue;
    }
    ++view.new_total;
    if (view.new_count < cfg::kOneWireBindMax)
    {
      OneWireNewSensor &n = view.news[view.new_count++];
      std::snprintf(n.rom, sizeof n.rom, "%s", rom);
      n.hub_sn = list.modules[i].hub;
    }
  }
}

// Publishes the work view; on a lock timeout the next recheck publishes it.
void publish_view(OneWireBindBox &box, SemaphoreHandle_t mu)
{
  const rtos::MutexLock lock(mu, pdMS_TO_TICKS(cfg::kOneWireBindLockWaitMs));
  if (lock.locked())
  {
    box.view = box.work_view;
  }
}

} // namespace

// A waiting request first (saved list, unbound list), then the new-sensor recheck when due or after a request.
void poll_onewire_bind(std::uint32_t now_ms)
{
  Runtime &rt = runtime();
  if (rt.ow_bind == nullptr || rt.work == nullptr)
  {
    return;
  }
  OneWireBindBox &box = *rt.ow_bind;
  const bool request = take_request(box, rt.ow_bind_mu);
  if (request)
  {
    apply_request(rt, box);
  }
  if (!request && box.checked && now_ms - box.last_check_ms < cfg::kOneWireNewCheckMs)
  {
    return;
  }
  box.checked = true;
  box.last_check_ms = now_ms;
  refresh_new(rt, box.work_view);
  prune_created(rt, box);
  refresh_hubs(box, box.work_view);
  publish_view(box, rt.ow_bind_mu);
}

// The bus plugin's views decide "answers now" (rom_present).
devices::ValidationResult check_bus_sensor_removal(const devices::List &base, const devices::List &next)
{
  return devices::check_sensor_removal(base, next, &rom_present);
}

} // namespace grenton::internal
