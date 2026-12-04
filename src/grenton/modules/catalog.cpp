// Device catalogue for the `grenton` task: loading devices.json from LittleFS,
// processing PUT requests from the HTTP handler, generating TFTP files (CONFIG.TXT,
// CONFIG.JSON, DIAGNOSTIC_PACK.JSON, CLOUD-PUBLIC.CRT, m:\DEBUG.BIN), and the snapshot copies the engine's value
// reports after a script load read (unbound supply inputs, the held source values of SP-1).
//
// All functions here run on the `grenton` task (core from cfg::kTaskGrenton) except devices_value, devices_module,
// queue_devices_doc and devices_result, which are called from `httpd`.

#include "grenton/internal/runtime.h"

#include <ArduinoJson.h>

#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <memory>
#include <utility>

#include "app/app_config.h"
#include "bsp/board.h"
#include "cjson_print.h"
#include "core/log.h"
#include "core/rtos_lock.h"
#include "json_stream.h"
#include "grenton/clu/files/cloud_cert.h"
#include "grenton/grenton.h"
#include "core/psram.h"
#include "module_voltage.h"
#include "pending_updates.h"

namespace grenton::internal
{
namespace
{
constexpr const char *kTag = "clu";

// Publishes of devices_pub since boot, written and read under rt.status_mu: a reader that takes the list in parts
// (GET /api/grenton/devices, Z-743) sees a replaced list by a changed count.  Grenton task (publish) and httpd task.
std::uint32_t s_devices_pub_gen = 0;

static_assert(grenton::kDevicesJsonCap == kDevicesJsonCap, "limit JSON listy modułów");

// Input-state sequence of the port-outputs snapshot (grenton::port_inputs_seq): written by the grenton task, read by
// any task.  Internal RAM (a std::atomic read-modify-write, CLAUDE.md §2).
std::atomic<std::uint32_t> s_port_inputs_seq{0};
// Binding sequence of the port-outputs snapshot (grenton::port_targets_seq, Z-771): written by the grenton task when
// the snapshot is rebuilt from the module list, read by the cluplug task.  Internal RAM (fetch_add).
std::atomic<std::uint32_t> s_port_targets_seq{0};

// Allocator hook of the module lists and output states: PSRAM first (psram::allocate).  Any task.
void *devices_alloc(std::size_t bytes)
{
  return psram::allocate(bytes);
}

// Publishes the current device list to the port-outputs snapshot and increments seq so the
// cluplug task re-reads it.  This is the only place that builds the snapshot from the list.
// Output values of modules that stay on the list survive (matched by SN and output number,
// see devices::refresh_outputs); everything else starts at 0.  Without memory for the new state the refresh is
// skipped (logged once per episode, Runtime::outputs_refresh_skipped shows it on the dashboard), the old snapshot
// stays and seq does not move.
// Caller must hold no locks.  Called from the grenton task only.
void publish_outputs_targets()
{
  Runtime &rt = runtime();
  grenton::PortOutputsSnapshot *const snap = rt.port_outputs_snap.load(std::memory_order_acquire);
  if (snap == nullptr || rt.port_outputs_mu == nullptr || rt.work == nullptr)
  {
    return;
  }
  {
    rtos::MutexLock lock(rt.port_outputs_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
    if (!lock.locked())
    {
      LOGW(kTag, "publish_outputs_targets: lock timeout");
      return;
    }
    if (!devices::refresh_outputs(rt.work->devices, *snap))
    {
      if (!rt.outputs_refresh_skipped)
      {
        LOGE(kTag, "outputs refresh skipped: no memory, old outputs kept");
        rt.outputs_refresh_skipped = true;
      }
      return;
    }
    rt.outputs_refresh_skipped = false;
    // The binding sequence moves before the unlock: a cluplug pass that copies the new snapshot (under this mutex)
    // and reads the sequence afterwards always sees the rebuild, even when it preempts this task at the unlock
    // (Z-771, Z-863 A4-04).
    s_port_targets_seq.fetch_add(1u, std::memory_order_release);
  } // lock released here
  rt.port_outputs_seq.fetch_add(1u, std::memory_order_release);
}

// Serialises the device list `list` to JSON into a new block of its size (PSRAM) and publishes it as devices_pub
// under status_mu (the old block is freed).  `json` / `len` get the published text for a save (valid until the
// next publish, grenton task only).  Returns false without memory, on lock timeout or if the JSON does not fit
// kDevicesJsonCap.
bool publish_device_list(const devices::List &list, const char **json = nullptr, std::size_t *len = nullptr)
{
  Runtime &rt = runtime();
  if (rt.work == nullptr || rt.status_mu == nullptr)
  {
    return false;
  }
  JsonDocument doc(psram::json());
  devices::to_json(list, doc.to<JsonObject>());
  const std::size_t n = measureJson(doc);
  if (n == 0 || n >= kDevicesJsonCap)
  {
    LOGW(kTag, "devices json does not fit");
    return false;
  }
  auto *text = static_cast<char *>(psram::allocate(n + 1));
  if (text == nullptr || serializeJson(doc, text, n + 1) != n)
  {
    LOGW(kTag, "devices json: no memory");
    psram::release(text);
    return false;
  }
  rtos::MutexLock lock(rt.status_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked())
  {
    LOGW(kTag, "devices json publish lock timeout");
    psram::release(text);
    return false;
  }
  psram::release(rt.work->devices_pub);
  rt.work->devices_pub = text;
  rt.devices_pub_len = n;
  ++s_devices_pub_gen;
  note_device_usage(list, n);
  if (json != nullptr && len != nullptr)
  {
    *json = text;
    *len = n;
  }
  return true;
}

// Stores the outcome of a PUT request (status code, message, field) in the
// runtime workspace so the HTTP handler can read it via devices_result().
void finish_device_put(std::uint8_t status, const char *message, const char *field)
{
  Runtime &rt = runtime();
  rt.work->put_status = status;
  std::snprintf(rt.work->put_message, sizeof rt.work->put_message, "%s", message != nullptr ? message : "");
  std::snprintf(rt.work->put_field, sizeof rt.work->put_field, "%s", field != nullptr ? field : "");
}

}

namespace
{

// The descriptor rows of the generated files from `list` (TF-Bus modules, then 1-Wire sensors) into `out` of `cap`
// rows; `count` gets their number.  false without memory or when a type is unknown.  Grenton task.
bool module_rows(const devices::List &list, proto::TfbusModule *out, std::size_t cap, std::size_t &count)
{
  count = 0;
  psram::Array<devices::BusModule> bus = psram::make_array<devices::BusModule>(cap);
  if (!bus || !devices::export_bus(list, bus.get(), cap, count))
  {
    return false;
  }
  for (std::size_t i = 0; i < count; ++i)
  {
    proto::TfbusModule &row = out[i];
    row = proto::TfbusModule{};
    row.sn = bus[i].sn;
    row.hw_type = bus[i].hw_type;
    row.hw_ver = bus[i].hw_ver;
    row.fw_type = bus[i].fw_type;
    row.fw_api_ver = bus[i].fw_api_ver;
    row.fw_ver = bus[i].fw_ver;
    row.attached = true;
    row.one_wire = bus[i].one_wire;
    row.no_supply = bus[i].no_supply;
  }
  return true;
}

// CONFIG.JSON (a:), DIAGNOSTIC_PACK.JSON or its console print kDiagnosticPackPrint (m:) of `id` and `rows` into `dst`
// of `cap` bytes; `size` gets the length.  false for another name, a full buffer or no memory.  Grenton task.
bool json_file(tftp::Volume volume, const char *name, const proto::CluIdentity &id,
               std::span<const proto::TfbusModule> rows, std::uint8_t *dst, std::size_t cap, std::size_t &size)
{
  JsonDocument doc(psram::json());
  const bool config = volume == tftp::Volume::A && std::strcmp(name, "CONFIG.JSON") == 0;
  const bool print = volume == tftp::Volume::M && std::strcmp(name, kDiagnosticPackPrint) == 0;
  const bool json_ok = config ? proto::write_config_json(id, rows, doc)
                              : (volume == tftp::Volume::M &&
                                 (print || std::strcmp(name, "DIAGNOSTIC_PACK.JSON") == 0) &&
                                 proto::write_diagnostic_json(id, rows, doc));
  if (!json_ok)
  {
    return false;
  }
  // All three in the cJSON_Print layout: CONFIG.JSON like create_config_json, the console `diagnostic_pack` like
  // diagnosticPackPrint and the file DIAGNOSTIC_PACK.JSON like diagnosticPackRefresh (cJSON_Print, then fopen of
  // DIAGNOSTIC_PACK_FILE; useful-source.c:13717-13741).
  const std::size_t n = proto::cjson_print(doc, reinterpret_cast<char *>(dst), cap);
  if (n == 0 || n >= cap)
  {
    return false;
  }
  size = n;
  return true;
}

} // namespace

// TFTP generated-file callback.  Called by the TFTP server (grenton task) when
// the Object Manager requests CONFIG.TXT, CONFIG.JSON, DIAGNOSTIC_PACK.JSON or
// DEBUG.BIN (m:, F-20).  Fills dst[0..cap-1] and sets size.  Returns false on error.
bool generated_file(
    tftp::Volume volume, const char *name, std::uint8_t *dst, std::size_t cap, std::size_t &size, void *)
{
  Runtime &rt = runtime();
  size = 0;
  if (volume == tftp::Volume::A && std::strcmp(name, "CLOUD-PUBLIC.CRT") == 0)
  {
    return copy_cloud_public_crt(dst, cap, size);
  }
  // DEBUG.BIN lives on m: (CLU writes it there via DumpDebug, dump:275197, F-20).
  // openClu has no CLU-style debug RAM log; an empty file is the honest answer
  // (confirmed by real CLU measurement: 0 B, docs/clu-firmware/verification/04-projekt.md).
  if (volume == tftp::Volume::M && std::strcmp(name, "DEBUG.BIN") == 0)
  {
    return true;
  }
  if (rt.work == nullptr)
  {
    return false;
  }
  // Rows of this call only, sized to the list (PSRAM).  GATE mode has an empty list: no module lines (hypothesis
  // of docs/gate-modbus/modbus.md 1.2, Z-539) and the GATE type numbers.
  const std::size_t rows_cap = rt.work->devices.count == 0 ? 1 : rt.work->devices.count;
  psram::Array<proto::TfbusModule> modules = psram::make_array<proto::TfbusModule>(rows_cap);
  std::size_t count = 0;
  if (!modules || !module_rows(rt.work->devices, modules.get(), rows_cap, count))
  {
    return false;
  }
  proto::CluIdentity id;
  id.sn = rt.sn;
  std::memcpy(id.mac, rt.report_mac, sizeof id.mac);
  id.ip = rt.ip;
  id.fw_ver = json_firmware_text();
  id.type = gate_type();
  id.telnet_logging = rt.telnet.enabled();
  const std::span<const proto::TfbusModule> rows(modules.get(), count);
  if (volume == tftp::Volume::A && std::strcmp(name, "CONFIG.TXT") == 0)
  {
    return proto::write_config_txt(id, rows, std::span<std::uint8_t>(dst, cap), size);
  }
  return json_file(volume, name, id, rows, dst, cap, size);
}

namespace
{

// Logs what fix_orphan_sensors() did while loading devices.json (one line per sensor, up to OrphanFix::kCap,
// then the count of the rest).  Grenton task.
void log_orphan_fix(const devices::OrphanFix &fix)
{
  for (std::size_t i = 0; i < fix.moved && i < devices::OrphanFix::kCap; ++i)
  {
    LOGW(kTag, "devices.json: 1-Wire sensor %lu had no hub module, assigned to %lu",
         static_cast<unsigned long>(fix.moved_sn[i]), static_cast<unsigned long>(fix.moved_hub[i]));
  }
  for (std::size_t i = 0; i < fix.dropped && i < devices::OrphanFix::kCap; ++i)
  {
    LOGW(kTag, "devices.json: 1-Wire sensor %lu had no hub module and no hub has room, removed",
         static_cast<unsigned long>(fix.dropped_sn[i]));
  }
  // Only the first kCap of each kind keep their serial numbers.
  const std::size_t cap = devices::OrphanFix::kCap;
  const std::size_t rest = (fix.moved > cap ? fix.moved - cap : 0) + (fix.dropped > cap ? fix.dropped - cap : 0);
  if (rest > 0)
  {
    LOGW(kTag, "devices.json: %u more 1-Wire sensors corrected", static_cast<unsigned>(rest));
  }
}

// Logs what the locked fixed module set changed in the stored fixed modules while loading devices.json (op.
// 2026-11-09, Z-936): one line per removed source and per rename, up to FixedMigration::kCap each, then the count of
// the rest.  `list` is the loaded list (the fixed modules first).  Grenton task.
void log_fixed_migration(const devices::FixedMigration &mig, const devices::List &list)
{
  constexpr std::size_t cap = devices::FixedMigration::kCap;
  for (std::size_t i = 0; i < mig.bindings && i < cap; ++i)
  {
    const std::uint8_t m = mig.binding_module[i];
    LOGW(kTag, "devices.json: fixed module %s port %s: binding %s removed",
         m < list.count ? list.modules[m].name : "?", mig.binding_port[i], mig.binding_old[i]);
  }
  for (std::size_t i = 0; i < mig.renamed && i < cap; ++i)
  {
    const std::uint8_t m = mig.renamed_module[i];
    LOGW(kTag, "devices.json: fixed module %s renamed to %s", mig.renamed_old[i],
         m < list.count ? list.modules[m].name : "?");
  }
  const std::size_t rest = (mig.bindings > cap ? mig.bindings - cap : 0) + (mig.renamed > cap ? mig.renamed - cap : 0);
  if (rest > 0)
  {
    LOGW(kTag, "devices.json: %u more fixed module changes", static_cast<unsigned>(rest));
  }
}

// Stores the reason of an unused devices.json under status_mu (copy_devices_file_reason reads it from any task).
// On a lock timeout the old text stays (logged).  Grenton task.
void set_devices_file_reason(Runtime &rt, const char *reason)
{
  if (rt.status_mu == nullptr)
  {
    std::snprintf(rt.devices_file_reason, sizeof rt.devices_file_reason, "%s", reason);
    return;
  }
  rtos::MutexLock lock(rt.status_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked())
  {
    LOGW(kTag, "devices.json reason: lock timeout");
    return;
  }
  std::snprintf(rt.devices_file_reason, sizeof rt.devices_file_reason, "%s", reason);
}

// Reads devices.json and applies it to the live list.  Returns the outcome; a ParseError or Rejected load stores its
// Polish reason, a Loaded one logs the 1-Wire corrections and keeps the count of removed sensors.  Grenton task.
devices::FileLoad load_device_file(Runtime &rt)
{
  // The file text lives only while it is parsed (PSRAM, kDevicesJsonCap).
  psram::Array<char> text = psram::make_array<char>(kDevicesJsonCap);
  std::size_t n = 0;
  // No memory for the text says nothing about the file: it counts as a read failure, the file is kept (Z-891).
  const fs_probe::FileRead read_state = rt.files == nullptr ? fs_probe::FileRead::Missing
                                        : !text ? fs_probe::FileRead::Failed
                                                : rt.files->load_devices_json(text.get(), kDevicesJsonCap, n);
  const bool read = read_state == fs_probe::FileRead::Ok;
  JsonDocument doc(psram::json());
  const bool parsed = read && deserializeJson(doc, text.get(), n) == DeserializationError::Ok;
  devices::ValidationResult result;
  // 1-Wire sensors of older files without a hub are moved to the first hub with room or dropped (operator
  // 2026-10-13); each one is logged here, the next save from the web page writes the corrected list.
  devices::OrphanFix orphans;
  // What a locked fixed module set replaced in the stored fixed modules (Z-936), logged like the orphans.
  devices::FixedMigration migration;
  if (parsed)
  {
    const devices::List no_devices;
    // check_rev=false: the rev counter in the file must survive restart unchanged;
    // rev mismatch check is only for client PUT requests (startup regression in 0.1.90-0.1.92).
    result = devices::apply_json(rt.sn, no_devices, doc.as<JsonObjectConst>(), rt.work->devices, false, &orphans,
                                 grenton::module_types(), &migration);
  }
  const devices::FileLoad load =
      devices::classify_file_load(read, read_state == fs_probe::FileRead::Failed, parsed, result);
  if (load == devices::FileLoad::Loaded)
  {
    log_orphan_fix(orphans);
    rt.sensors_dropped = static_cast<std::uint8_t>(orphans.dropped < 0xFFu ? orphans.dropped : 0xFFu);
    log_fixed_migration(migration, rt.work->devices);
    rt.bindings_dropped = static_cast<std::uint8_t>(migration.bindings < 0xFFu ? migration.bindings : 0xFFu);
  }
  else if (load == devices::FileLoad::ParseError)
  {
    set_devices_file_reason(rt, "niepoprawny JSON");
  }
  else if (load == devices::FileLoad::ReadError)
  {
    LOGE(kTag, "devices.json: exists but not read, saves wait");
    set_devices_file_reason(rt, "błąd odczytu pliku");
  }
  else if (load == devices::FileLoad::Rejected)
  {
    char reason[sizeof rt.devices_file_reason];
    devices::describe_error(result, reason, sizeof reason);
    set_devices_file_reason(rt, reason);
  }
  return load;
}

// Finishes a validated PUT through commit_list() and signals the outcome with its Polish message to the handler.
// Grenton task.
void commit_device_put(Runtime &rt, devices::List &next)
{
  switch (commit_list(rt, next))
  {
  case CommitOutcome::NotRead:
    finish_device_put(static_cast<std::uint8_t>(grenton::DevicesStatus::Storage),
                      "zapisana lista modułów nie została odczytana: uruchom openClu ponownie", "");
    return;
  case CommitOutcome::Publish:
    finish_device_put(static_cast<std::uint8_t>(grenton::DevicesStatus::Storage),
                      "lista modułów nie mieści się w odpowiedzi", "");
    return;
  case CommitOutcome::Save:
    finish_device_put(static_cast<std::uint8_t>(grenton::DevicesStatus::Storage), "zapis listy modułów nieudany", "");
    return;
  case CommitOutcome::Ok:
    finish_device_put(static_cast<std::uint8_t>(grenton::DevicesStatus::Ok), "", "");
    return;
  }
}

} // namespace

// Publishes `next`, saves it, and only when both succeed makes it the live list (MD-2).  A failed publish drops `next`
// (the live list and the published rev stay); a failed save publishes the live list again, so the next PUT with the
// old rev is accepted and OM never keeps the unsaved list.  NotRead: the stored list was not read at start (Z-891),
// so a save would replace it with one built on the default list.  Grenton task (a PUT, the 1-Wire automatic binding).
CommitOutcome commit_list(Runtime &rt, devices::List &next)
{
  if (!devices::file_save_allowed(rt.devices_file))
  {
    return CommitOutcome::NotRead;
  }
  const char *saved = nullptr;
  std::size_t saved_n = 0;
  if (!publish_device_list(next, &saved, &saved_n))
  {
    return CommitOutcome::Publish;
  }
  if (rt.files_ok && rt.files != nullptr && !rt.files->save_devices_json(saved, saved_n))
  {
    LOGW(kTag, "devices.json save failed");
    if (!publish_device_list(rt.work->devices))
    {
      LOGW(kTag, "devices json: live list not published again");
    }
    return CommitOutcome::Save;
  }
  rt.work->devices = std::move(next);
  rt.devices_ok = rt.work->devices.count > 0;
  // The saved file is the list now: a refused or corrected file of the start is no longer an issue.
  rt.devices_file = devices::FileLoad::Loaded;
  rt.sensors_dropped = 0;
  rt.bindings_dropped = 0;
  set_devices_file_reason(rt, "");
  // Refresh the targets snapshot (module configuration changed).
  publish_outputs_targets();
  return CommitOutcome::Ok;
}

// Loads devices.json from LittleFS and applies it to the runtime (on a board with a fixed module set the file is
// brought to the set: devices::build_module_set).  On parse failure, refusal or missing file, installs the default
// list (devices::default_list: the fixed set, or an empty list, P-8); a parse failure or refusal is kept for
// the dashboard (Runtime::devices_file, MD-1).  In GATE mode the list stays empty and the file is not read.
// Also allocates the port-outputs snapshot (PSRAM) on first call.
// Must be called from the grenton task.
void ensure_devices()
{
  Runtime &rt = runtime();
  rt.devices_ok = false;
  rt.devices_file = devices::FileLoad::NoFile;
  rt.sensors_dropped = 0;
  rt.bindings_dropped = 0;
  set_devices_file_reason(rt, "");
  if (rt.work == nullptr)
  {
    return;
  }
  // The module lists and output states take their memory as they grow (PSRAM first).
  devices::set_allocator(&devices_alloc, &psram::release);
  // Allocate the port-outputs snapshot head on first call (PSRAM, once per lifetime; its modules grow on demand).
  if (rt.port_outputs_snap.load(std::memory_order_acquire) == nullptr)
  {
    void *mem = psram::allocate(sizeof(grenton::PortOutputsSnapshot), "port_outputs_snap", kTag);
    if (mem != nullptr)
    {
      // Built first, published after: readers on other tasks take the pointer with an acquire load.
      rt.port_outputs_snap.store(new (mem) grenton::PortOutputsSnapshot{}, std::memory_order_release);
    }
    else
    {
      LOGW(kTag, "port_outputs_snap alloc failed");
    }
  }
  // GATE mode (operator M-A 2026-10-14): the module list stays dormant – devices.json is not read nor written, no
  // module objects, nothing for the port bridge; switching back to the CLU identity loads it again.
  const devices::ListPolicy policy = devices::list_policy(gate_mode());
  if (!policy.load_file)
  {
    devices::clear_list(rt.work->devices);
    publish_device_list(rt.work->devices);
    publish_outputs_targets();
    return;
  }
  rt.devices_file = load_device_file(rt);
  if (rt.devices_file == devices::FileLoad::Loaded)
  {
    rt.devices_ok = rt.work->devices.count > 0;
    publish_device_list(rt.work->devices);
    publish_outputs_targets();
    return;
  }
  if (rt.devices_file != devices::FileLoad::NoFile)
  {
    LOGW(kTag, "devices.json rejected, using the default module list");
  }
  // The fixed module set of the board, or an empty list on a board with a configurable list (P-8): the dashboard
  // reports the empty list ("Brak modułu w openClu").
  if (!devices::default_list(rt.sn, rt.work->devices, grenton::module_types()).ok())
  {
    LOGW(kTag, "default module list rejected");
    publish_device_list(rt.work->devices);
    return;
  }
  rt.devices_ok = rt.work->devices.count > 0;
  publish_device_list(rt.work->devices);
  publish_outputs_targets();
}

// Checks whether the HTTP handler has queued a new PUT body (parsed and filtered by the web server, Z-772) and, if
// so, validates it into a separate list and commits it (commit_device_put), then signals the result back to the
// handler (refused in GATE mode).
// Called from the grenton task main loop.
void poll_device_update()
{
  Runtime &rt = runtime();
  if (rt.work == nullptr)
  {
    return;
  }
  const std::uint32_t seq = rt.put_seq.load(std::memory_order_acquire);
  if (seq == rt.work->put_seen)
  {
    return;
  }
  // The parsed request is this task's from here on; it is deleted before the save (its memory is not needed then).
  std::unique_ptr<JsonDocument> doc(rt.work->put_doc);
  rt.work->put_doc = nullptr;
  if (doc == nullptr || !doc->is<JsonObject>())
  {
    finish_device_put(static_cast<std::uint8_t>(grenton::DevicesStatus::Invalid), "niepoprawny JSON", "");
  }
  else if (!devices::list_policy(gate_mode()).accept_put)
  {
    // devices.json must stay untouched in GATE mode (it comes back with the CLU identity).
    finish_device_put(static_cast<std::uint8_t>(grenton::DevicesStatus::Invalid),
                      "openClu działa jako bramka Modbus: lista modułów niedostępna", "");
  }
  else
  {
    // The new list is built apart from the live one (PSRAM through the devices allocator).
    devices::List next;
    devices::ValidationResult checked = devices::apply_json(
        rt.sn, rt.work->devices, doc->as<JsonObjectConst>(), next, true, nullptr, grenton::module_types());
    checked = checked.ok() ? check_bus_sensor_removal(rt.work->devices, next) : checked;
    doc.reset();
    if (!checked.ok())
    {
      // The message names the refused type for ModuleTypeNotOnBoard (Polish, shown on the web page).
      char message[sizeof rt.work->put_message];
      devices::describe_error(checked, message, sizeof message);
      finish_device_put(static_cast<std::uint8_t>(grenton::DevicesStatus::Invalid), message, checked.field);
    }
    else
    {
      commit_device_put(rt, next);
    }
  }
  rt.work->put_seen = seq;
  rt.put_done.store(seq, std::memory_order_release);
}

// Applies every queued port-output update under the snapshot mutex and moves the sequence counters they touch.  On
// a lock timeout the updates stay queued for the next call (the next update or the next loop pass) and the episode is
// logged once; the recovery is logged too (Z-933, G-02).  Grenton task only.
void apply_pending_updates()
{
  Runtime &rt = runtime();
  grenton::PortOutputsSnapshot *const held = rt.port_outputs_snap.load(std::memory_order_acquire);
  if (held == nullptr || rt.port_outputs_mu == nullptr || rt.pending_updates.size() == 0)
  {
    return;
  }
  devices::AppliedSeq moved;
  {
    rtos::MutexLock lock(rt.port_outputs_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
    if (!lock.locked())
    {
      if (rt.port_updates_deferred < UINT32_MAX)
      {
        ++rt.port_updates_deferred;
      }
      if (!rt.pending_updates_logged)
      {
        rt.pending_updates_logged = true;
        LOGW(kTag, "port outputs: lock timeout, %u updates wait", static_cast<unsigned>(rt.pending_updates.size()));
      }
      return;
    }
    for (std::size_t i = 0; i < rt.pending_updates.size(); ++i)
    {
      const devices::AppliedSeq seq = devices::apply_pending(*held, rt.pending_updates.at(i));
      moved.outputs = moved.outputs || seq.outputs;
      moved.inputs = moved.inputs || seq.inputs;
    }
    rt.pending_updates.clear();
  } // lock released here
  if (moved.outputs)
  {
    rt.port_outputs_seq.fetch_add(1u, std::memory_order_release);
  }
  if (moved.inputs)
  {
    s_port_inputs_seq.fetch_add(1u, std::memory_order_release);
  }
  if (rt.pending_updates_logged)
  {
    rt.pending_updates_logged = false;
    LOGI(kTag, "port outputs: waiting updates applied");
  }
}

namespace
{

// Queues one update and applies the queue (pending_updates.h).  Without a snapshot the update is dropped, as no
// reader exists yet.  A full queue counts the update as lost (shown on the dashboard).  Grenton task only.
void submit_update(const devices::PendingUpdate &update)
{
  Runtime &rt = runtime();
  if (rt.port_outputs_snap.load(std::memory_order_acquire) == nullptr || rt.port_outputs_mu == nullptr)
  {
    return;
  }
  if (!rt.pending_updates.add(update))
  {
    LOGW(kTag, "port outputs: update queue full, update lost");
  }
  apply_pending_updates();
}

} // namespace

// Updates a single DOUT value in the port-outputs snapshot (through the pending queue).  `dout_number` is the number
// of the DOUT object within its class (0-7).  Called from the grenton task via the io_din8 dout_change_cb injection.
void update_output_value(std::uint32_t sn, std::uint8_t dout_number, std::int32_t value)
{
  submit_update({ devices::PendingKind::DoutValue, sn, dout_number, static_cast<double>(value) });
}

// Stores the value of AnalogOUT `number` of module `sn` (volts) in the port-outputs snapshot (through the pending
// queue).  Called from the grenton task via the value_io analog_out_cb injection.
void update_output_level(std::uint32_t sn, std::uint8_t number, double volts)
{
  submit_update({ devices::PendingKind::AoutLevel, sn, number, volts });
}

// Stores the Inertion byte in the snapshot (through the pending queue); seq moves so the cluplug task copies it.
void update_din_inertia(std::uint32_t sn, std::uint8_t din_number, std::uint8_t byte)
{
  submit_update({ devices::PendingKind::DinInertia, sn, din_number, static_cast<double>(byte) });
}

// Clears the Inertion bytes of the snapshot (through the pending queue) and moves seq.
void clear_din_inertia()
{
  submit_update({ devices::PendingKind::ClearInertia, 0, 0, 0.0 });
}


// The module list of the workspace: a module with serial `sn` and (when `hw` is not 0) the same hardware type (the
// low byte of OBJECT:new(2, ...) argument 4).  Grenton task only.
bool module_on_list(std::uint32_t sn, std::uint32_t hw)
{
  Runtime &rt = runtime();
  if (rt.work == nullptr)
  {
    return false;
  }
  for (std::uint8_t i = 0; i < rt.work->devices.count; ++i)
  {
    const devices::Module &mod = rt.work->devices.modules[i];
    devices::TypeView type{};
    if (mod.sn == sn && devices::find_type(mod.type, type) &&
        (hw == 0 || type.hw_type == static_cast<std::uint8_t>(hw & 0xffu)))
    {
      return true;
    }
  }
  return false;
}

// Hub type from the snapshot under mutex; None on a lock timeout (the report then follows the DFM rules).
devices::HubType sensor_hub_type(std::uint32_t sensor_sn)
{
  Runtime &rt = runtime();
  const grenton::PortOutputsSnapshot *const held = rt.port_outputs_snap.load(std::memory_order_acquire);
  if (held == nullptr || rt.port_outputs_mu == nullptr)
  {
    return devices::HubType::None;
  }
  rtos::MutexLock lock(rt.port_outputs_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked())
  {
    LOGW(kTag, "sensor_hub_type: lock timeout");
    return devices::HubType::None;
  }
  return devices::sensor_hub_type(*held, sensor_sn);
}

// The ANALOG_DIN modules without a source on their supply input, copied under the mutex (the engine reports their
// voltage after the copy, outside the lock).  0 without the ANALOG_DIN module type: no such module can exist and
// the search is not built (Z-799).
std::size_t copy_unbound_supply_inputs(std::uint32_t *sns, std::size_t cap, const char *what)
{
  if constexpr (!board::kModuleTypes.analog_din)
  {
    return 0;
  }
  Runtime &rt = runtime();
  const grenton::PortOutputsSnapshot *const held = rt.port_outputs_snap.load(std::memory_order_acquire);
  if (held == nullptr || rt.port_outputs_mu == nullptr)
  {
    return 0;
  }
  rtos::MutexLock lock(rt.port_outputs_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked())
  {
    LOGW(kTag, "%s: lock timeout", what);
    return 0;
  }
  return devices::unbound_supply_inputs(*held, sns, cap);
}

// Held source values (devices::held_value_reports) copied out of the port-outputs snapshot into a fresh block
// (on-demand, freed by the caller's Array); 0 with no snapshot, nothing held, a lock timeout (logged with `what`) or
// no memory (logged).  The count is taken and the copy made under two short locks; the list may shrink in between,
// so the second count bounds the copy.
std::size_t copy_held_reports(psram::Array<devices::HeldValueReport> &out, const char *what)
{
  Runtime &rt = runtime();
  const grenton::PortOutputsSnapshot *const held = rt.port_outputs_snap.load(std::memory_order_acquire);
  if (held == nullptr || rt.port_outputs_mu == nullptr)
  {
    return 0;
  }
  std::size_t count = 0;
  {
    rtos::MutexLock lock(rt.port_outputs_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
    if (!lock.locked())
    {
      LOGW(kTag, "%s: lock timeout", what);
      return 0;
    }
    count = devices::held_value_reports(*held, nullptr, 0);
  }
  if (count == 0)
  {
    return 0;
  }
  out.reset(static_cast<devices::HeldValueReport *>(psram::allocate(count * sizeof(devices::HeldValueReport))));
  if (!out)
  {
    LOGW(kTag, "%s: no memory for %u held values", what, static_cast<unsigned>(count));
    return 0;
  }
  rtos::MutexLock lock(rt.port_outputs_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked())
  {
    LOGW(kTag, "%s: lock timeout", what);
    return 0;
  }
  const std::size_t now = devices::held_value_reports(*held, out.get(), count);
  return now < count ? now : count;
}

namespace
{

// The body of take_value_report() under the port-outputs mutex: the flags, the last value and the report.
bool take_value_report_locked(const grenton::PortValueEvent &ev, devices::ValueReport &out)
{
  Runtime &rt = runtime();
  grenton::PortOutputsSnapshot *const held = rt.port_outputs_snap.load(std::memory_order_acquire);
  if (held == nullptr || rt.port_outputs_mu == nullptr)
  {
    return false;
  }
  rtos::MutexLock lock(rt.port_outputs_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked())
  {
    LOGW(kTag, "take_value_report: lock timeout");
    return false;
  }
  if (ev.pause_report)
  {
    devices::set_value_paused(*held, ev.sn, ev.position, ev.paused);
    return false;
  }
  if (!devices::set_value_reported(*held, ev.sn, ev.position, ev.has_value))
  {
    return false;
  }
  if (!ev.has_value)
  {
    return false;
  }
  devices::set_value_level(*held, ev.sn, ev.position, ev.value);
  for (uint8_t m = 0; m < held->count; ++m)
  {
    if (held->modules[m].sn == ev.sn)
    {
      return devices::value_report(held->modules[m].type, ev.position, ev.value, out);
    }
  }
  return false;
}

} // namespace

// Stores the DIN state in the snapshot (through the pending queue); a module or DIN not on the list is dropped.
void update_din_state(std::uint32_t sn, std::uint8_t din_number, bool on)
{
  submit_update({ devices::PendingKind::DinState, sn, din_number, on ? 1.0 : 0.0 });
}

// Under the port-outputs mutex: the module's type gives the report, the flag and the last value record the data
// state (the input seq moves after the lock); a pause report only records the paused flag (no report).
bool take_value_report(const grenton::PortValueEvent &ev, devices::ValueReport &out)
{
  const bool ok = take_value_report_locked(ev, out);
  s_port_inputs_seq.fetch_add(1u, std::memory_order_release);
  return ok;
}

} // namespace grenton::internal

namespace grenton
{

// Returns the input-state sequence number.  Readable from any task.
std::uint32_t port_inputs_seq()
{
  return internal::s_port_inputs_seq.load(std::memory_order_acquire);
}

// Returns the binding sequence number.  Readable from any task.
std::uint32_t port_targets_seq()
{
  return internal::s_port_targets_seq.load(std::memory_order_acquire);
}

namespace
{

// What a devices read parses: one root member, or one element of the "modules" array.
struct DevicesPart
{
  const char *key;
  bool element;
  std::size_t index;
};

// Finds `part` in the published text and parses it into `out`, under status_mu (the text is replaced, never
// changed, by a publish); `generation` gets the publish count of the text read (0 without one).  httpd task.
DevicesRead read_devices_part(const DevicesPart &part, JsonDocument &out, std::uint32_t &generation)
{
  internal::Runtime &rt = internal::runtime();
  out.clear();
  generation = 0;
  if (!rt.work_ready.load(std::memory_order_acquire) || rt.status_mu == nullptr)
  {
    return DevicesRead::Busy;
  }
  rtos::MutexLock lock(rt.status_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked() || rt.devices_pub_len == 0 || rt.work->devices_pub == nullptr)
  {
    return DevicesRead::Busy;
  }
  generation = internal::s_devices_pub_gen;
  const char *text = rt.work->devices_pub;
  std::size_t begin = 0;
  std::size_t end = 0;
  if (part.element)
  {
    const json_stream::ElementFind found =
        json_stream::array_element(text, rt.devices_pub_len, part.key, part.index, begin, end);
    if (found != json_stream::ElementFind::Found)
    {
      return found == json_stream::ElementFind::End ? DevicesRead::End : DevicesRead::Invalid;
    }
  }
  else
  {
    const json_stream::MemberFind found = json_stream::member_span(text, rt.devices_pub_len, part.key, begin, end);
    if (found != json_stream::MemberFind::Found)
    {
      return found == json_stream::MemberFind::Missing ? DevicesRead::Ok : DevicesRead::Invalid;
    }
  }
  return deserializeJson(out, text + begin, end - begin) == DeserializationError::Ok ? DevicesRead::Ok
                                                                                     : DevicesRead::Invalid;
}

} // namespace

// Root member `key` of the published devices JSON (httpd task).
DevicesRead devices_value(const char *key, JsonDocument &out, std::uint32_t &generation)
{
  return read_devices_part(DevicesPart{key, false, 0}, out, generation);
}

// Module `index` of the published devices JSON (httpd task).
DevicesRead devices_module(std::size_t index, JsonDocument &out, std::uint32_t &generation)
{
  return read_devices_part(DevicesPart{"modules", true, index}, out, generation);
}

// Enqueues the parsed body of a PUT for the grenton task (see grenton.h); the document changes hands only on Queued.
// Called from the httpd task.
DevicesQueue queue_devices_doc(JsonDocument *doc, std::uint32_t &id)
{
  internal::Runtime &rt = internal::runtime();
  id = 0;
  if (!rt.work_ready.load(std::memory_order_acquire))
  {
    return DevicesQueue::Absent;
  }
  bool held = false;
  if (!rt.put_gate.compare_exchange_strong(held, true, std::memory_order_acq_rel))
  {
    return DevicesQueue::Busy;
  }
  const std::uint32_t seq = rt.put_seq.load(std::memory_order_acquire);
  if (rt.put_done.load(std::memory_order_acquire) != seq)
  {
    rt.put_gate.store(false, std::memory_order_release);
    return DevicesQueue::Busy;
  }
  rt.work->put_doc = doc;
  id = seq + 1;
  rt.put_seq.store(id, std::memory_order_release);
  rt.put_gate.store(false, std::memory_order_release);
  return DevicesQueue::Queued;
}

// Returns the result of the queued PUT request identified by id.
// Returns false if the grenton task has not finished processing id yet.
// Called from the httpd task.
bool devices_result(std::uint32_t id, DevicesReply &out)
{
  internal::Runtime &rt = internal::runtime();
  if (!rt.work_ready.load(std::memory_order_acquire) || rt.put_done.load(std::memory_order_acquire) != id)
  {
    return false;
  }
  out = {};
  out.status = static_cast<DevicesStatus>(rt.work->put_status);
  std::snprintf(out.message, sizeof out.message, "%s", rt.work->put_message);
  std::snprintf(out.field, sizeof out.field, "%s", rt.work->put_field);
  return true;
}

} // namespace grenton
