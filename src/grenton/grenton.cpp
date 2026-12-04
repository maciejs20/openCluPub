// Grenton module entry points: task start, the operator requests of the web page and the port bridge
// (post_port_input / take_port_input / copy_port_outputs).
// Called from multiple tasks; see grenton.h for per-function thread requirements.

#include "grenton/grenton.h"

#include <Arduino.h>
#include <freertos/idf_additions.h>

#include <atomic>
#include <cstdio>
#include <new>

#include "app/app_config.h"
#include "core/config_store.h"
#include "core/log.h"
#include "core/mem_steps.h"
#include "core/rtos_lock.h"
#include "core/psram.h"
#include "core/task_start.h"
#include "grenton/engine.h"
#include "grenton/internal/runtime.h"
#include "bsp/board.h"
#include "module_voltage.h"
#include "paused_ports.h"
#include "task_loop.h"

namespace grenton
{
namespace
{
constexpr const char *kTag = "clu";
// Requested operator actions (bits of Request).  Internal RAM (a module-level atomic): the
// read-modify-write operations below need it on Xtensa.  Written by any task, cleared by the grenton
// task.
std::atomic<std::uint8_t> s_requests{0};
// The port value queue could not be created at start (written once by start(), read by the fault pass).  SRAM.
std::atomic<bool> s_port_queue_failed{false};
} // namespace

namespace
{
// Active identity: 0 not read yet, 1 CLU, 2 GATE.  Internal RAM; plain load/store only (every writer stores the same
// value, read from the settings of this boot).
std::atomic<std::uint8_t> s_identity{0};
constexpr std::uint8_t kIdentityClu = 1;
constexpr std::uint8_t kIdentityGate = 2;
} // namespace

// Reads grenton_identity once (first call after boot) and keeps it: the setting takes effect only after a restart.
// Called through gate_mode() only on a board with kGateAvailable (never in a gatealarm image).
bool gate_mode_read()
{
  std::uint8_t v = s_identity.load(std::memory_order_acquire);
  if (v == 0)
  {
    v = settings::identity_is_gate(config_store::get()) ? kIdentityGate : kIdentityClu;
    s_identity.store(v, std::memory_order_release);
  }
  return v == kIdentityGate;
}

// "gate-alarm" in a gatealarm image, else "gate-modbus" or "clu" (the settings texts).
const char *identity_name()
{
  if constexpr (kGateAlarm)
  {
    return settings::kIdentityGateAlarm;
  }
  return gate_mode() ? settings::kIdentityGateModbus : settings::kIdentityClu;
}

// Records an operator action for the grenton task; false while the task does not run.
// A status read that timed out still records the action (task_loop::request_accepted, Z-152).
bool request(Request action)
{
  const Snapshot st = status();
  if (!task_loop::request_accepted(st.read_ok, st.running))
  {
    return false;
  }
  s_requests.fetch_or(static_cast<std::uint8_t>(action));
  return true;
}

namespace internal
{

// Takes the recorded actions (bits of Request) and clears them.  Grenton task only.
std::uint8_t take_requests()
{
  return s_requests.exchange(0);
}

} // namespace internal

// Returns the type mask of the board features (constant, any task).
devices::TypeMask module_types()
{
  return devices::type_mask(board::kFeatures.smartpanel);
}

// Value-input queue of the numeric ports: PSRAM first (only tasks use it), internal RAM when PSRAM has no room; a
// failure is logged and shown as the fault clu.portQueueNoMemory.  App task, from start().
static void create_port_value_queue(internal::Runtime &rt)
{
  if (rt.port_value_queue == nullptr)
  {
    rt.port_value_queue = xQueueCreateWithCaps(static_cast<UBaseType_t>(cfg::kGrentonPortValueQueueLen),
                                               sizeof(PortValueEvent), psram::kHeapCaps);
    if (rt.port_value_queue == nullptr)
    {
      LOGW(kTag, "port value queue not in PSRAM, using internal RAM");
    }
    if (rt.port_value_queue == nullptr)
    {
      rt.port_value_queue = xQueueCreate(static_cast<UBaseType_t>(cfg::kGrentonPortValueQueueLen),
                                         sizeof(PortValueEvent));
    }
    if (rt.port_value_queue == nullptr)
    {
      LOGE(kTag, "port value queue alloc failed: no values from data sources");
      s_port_queue_failed.store(true, std::memory_order_relaxed);
    }
  }
}

// Store of the 1-Wire automatic binding (A-131) and its mutex, before the cluio task can post.  Without the store the
// plugin's requests are refused and the thermometers stay unbound (logged once, here).  App task, from start().
static void create_onewire_bind_store(internal::Runtime &rt)
{
  if (rt.ow_bind_mu == nullptr)
  {
    rt.ow_bind_mu = xSemaphoreCreateMutexStatic(&rt.ow_bind_mu_buf);
  }
  if (rt.ow_bind == nullptr)
  {
    void *mem = psram::allocate(sizeof(internal::OneWireBindBox), "ow_bind", kTag);
    rt.ow_bind = mem != nullptr ? new (mem) internal::OneWireBindBox{} : nullptr;
    if (rt.ow_bind == nullptr)
    {
      LOGE(kTag, "1-Wire bind store alloc failed: no automatic binding");
    }
  }
}

// Registers the plugins, creates the queues and mutexes and starts the grenton task.
void start()
{
  // The module list follows the board's TF-Bus module and 1-Wire sensor limits (the CLU bounds stay for parsing).
  devices::set_limits(devices::Limits{static_cast<std::uint8_t>(board::kLimits.tfbus_modules),
                                      static_cast<std::uint8_t>(board::kLimits.sensors),
                                      static_cast<std::uint8_t>(board::kLimits.sensors_per_hub)});
  // The fixed module set of the board (none on a board whose list is configured on the web page).  The rules of a
  // set are installed as hooks only with one, so a board without a set does not link them (Z-802).
  if constexpr (board::kModuleSet.count > 0)
  {
    devices::set_module_set(board::kModuleSet, devices::kFixedSetHooks);
  }
  else
  {
    devices::set_module_set(board::kModuleSet);
  }
  // The engine's allocators, the class catalogue of the identity and the SmartPanel queues (grenton/engine.h).
  engine::prepare();
  LOGI(kTag, "identity %s", identity_name());
  internal::Runtime &rt = internal::runtime();
  if (rt.status_mu == nullptr)
  {
    rt.status_mu = xSemaphoreCreateMutexStatic(&rt.status_mu_buf);
  }
  // Port-input queue initialisation (SRAM, static buffer).
  if (rt.port_input_queue == nullptr)
  {
    rt.port_input_queue = xQueueCreateStatic(
        static_cast<UBaseType_t>(cfg::kGrentonPortQueueLen),
        sizeof(PortInputEvent),
        rt.port_input_storage,
        &rt.port_input_queue_buf);
  }
  create_port_value_queue(rt);
  // Output snapshot mutex.
  if (rt.port_outputs_mu == nullptr)
  {
    rt.port_outputs_mu = xSemaphoreCreateMutexStatic(&rt.port_outputs_mu_buf);
  }
  if constexpr (board::kFeatures.onewire)
  {
    create_onewire_bind_store(rt);
  }
  internal::listen_config();
  const cfg::TaskSpec &spec = cfg::kTaskGrenton;
  // Stack in PSRAM (cfg::kTaskGrenton.psram_stack, 0.2.7); task_start logs a failure with the memory figures.  The task
  // runs its own start as soon as it exists when it shares the core with this caller at a higher priority, so the free
  // RAM before the creation goes to the task as its argument and the task ends the "task" memory step itself.
  const std::uint32_t task_mark = mem_steps::begin();
  if (!task_start::start(spec, internal::task, reinterpret_cast<void *>(static_cast<std::uintptr_t>(task_mark)),
                         nullptr))
  {
    LOGE(kTag, "task create failed");
  }
}

// See grenton.h.
bool port_queue_no_memory()
{
  return s_port_queue_failed.load(std::memory_order_relaxed);
}

// --- Port bridge (docs/clu-plugins.md 4.5) ---

// Enqueues a port-input event from the cluplug or ui task without waiting.
// Overflow is tracked atomically. A refused event is not lost: the caller (esp32_plugin, the
// IO_MODULE_DIN_8 screen) keeps it in its edge state and offers it again later (edge_submit).
bool post_port_input(const PortInputEvent &ev)
{
  internal::Runtime &rt = internal::runtime();
  if (rt.port_input_queue == nullptr)
  {
    return false;
  }
  // Merge policy is the caller's responsibility (edge_merge in lib/plugins/plugins_model).
  // If the queue is full we count the refusal and report it to the caller.
  const BaseType_t sent = xQueueSend(rt.port_input_queue, &ev, 0);
  if (sent != pdPASS)
  {
    // During the hardware test pause the grenton task drains the queue itself; a refusal there is no fault (Z-1016).
    if (task_loop::counts_port_overflow(internal::pause_active()))
    {
      rt.port_input_overflow.fetch_add(1, std::memory_order_relaxed);
    }
    return false;
  }
  return true;
}

// Dequeues a port-input event without blocking.
// Must be called from the grenton task.
bool take_port_input(PortInputEvent &ev)
{
  internal::Runtime &rt = internal::runtime();
  if (rt.port_input_queue == nullptr)
  {
    return false;
  }
  return xQueueReceive(rt.port_input_queue, &ev, 0) == pdPASS;
}

// Enqueues a value event without waiting; false when the queue is missing or full.
bool post_port_value(const PortValueEvent &ev)
{
  internal::Runtime &rt = internal::runtime();
  if (rt.port_value_queue == nullptr)
  {
    return false;
  }
  return xQueueSend(rt.port_value_queue, &ev, 0) == pdPASS;
}

// Dequeues a value event without blocking.  Grenton task.
bool take_port_value(PortValueEvent &ev)
{
  internal::Runtime &rt = internal::runtime();
  if (rt.port_value_queue == nullptr)
  {
    return false;
  }
  return xQueueReceive(rt.port_value_queue, &ev, 0) == pdPASS;
}

// Returns the current output-snapshot sequence number.  Readable from any task.
std::uint32_t port_outputs_seq()
{
  return internal::runtime().port_outputs_seq.load(std::memory_order_relaxed);
}

// Copies the output snapshot under a mutex with the module's lock wait; the copy reuses the blocks of `snapshot`
// while the list keeps its shape (devices::copy_outputs), so a steady list allocates nothing.  false on a lock
// timeout or without memory (`snapshot` is then empty).  cluplug task.
bool copy_port_outputs(PortOutputsSnapshot &snapshot)
{
  internal::Runtime &rt = internal::runtime();
  const PortOutputsSnapshot *const held = rt.port_outputs_snap.load(std::memory_order_acquire);
  if (held == nullptr || rt.port_outputs_mu == nullptr)
  {
    return false;
  }
  rtos::MutexLock lock(rt.port_outputs_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  return devices::copy_outputs(*held, snapshot);
}

// Copies the loop diagnostics window under status_mu (the grenton task writes it under the same lock).  Any task.
bool copy_loop_report(task_loop::LoopReport &out)
{
  internal::Runtime &rt = internal::runtime();
  if (rt.status_mu == nullptr)
  {
    return false;
  }
  rtos::MutexLock lock(rt.status_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked() || !rt.loop_report.valid)
  {
    return false;
  }
  out = rt.loop_report;
  return true;
}

// Copies the devices.json reason under status_mu (the grenton task writes it under the same lock).  Any task.
bool copy_devices_file_reason(char *dst, std::size_t cap)
{
  if (dst == nullptr || cap == 0)
  {
    return false;
  }
  dst[0] = '\0';
  internal::Runtime &rt = internal::runtime();
  if (rt.status_mu == nullptr)
  {
    return false;
  }
  rtos::MutexLock lock(rt.status_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  std::snprintf(dst, cap, "%s", rt.devices_file_reason);
  return true;
}

// Lists the numeric input ports without data from the port-outputs snapshot.  Any task.
bool copy_value_port_issues(ValuePortIssue *out, std::size_t cap, std::size_t &count, std::size_t &total)
{
  count = 0;
  total = 0;
  internal::Runtime &rt = internal::runtime();
  const PortOutputsSnapshot *const held = rt.port_outputs_snap.load(std::memory_order_acquire);
  if (held == nullptr || rt.port_outputs_mu == nullptr)
  {
    return false;
  }
  // The scan writes a small list (cfg::kGrentonValueIssuesMax entries) on the caller's stack.
  devices::ValueIssue found[cfg::kGrentonValueIssuesMax];
  const std::size_t want = cap < cfg::kGrentonValueIssuesMax ? cap : cfg::kGrentonValueIssuesMax;
  rtos::MutexLock lock(rt.port_outputs_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  count = devices::value_port_issues(*held, found, want, total);
  for (std::size_t i = 0; i < count; ++i)
  {
    devices::TypeView type{};
    devices::PortView port{};
    const char *type_name = held->modules[found[i].module].type;
    out[i].sn = found[i].sn;
    out[i].type = devices::find_type(type_name, type) ? type.name : "";
    out[i].port = devices::port_at(type_name, found[i].position, port) ? port.id : "";
  }
  return true;
}

// Copies the readings of one module of the port-outputs snapshot.  Any task.
ReadingsCopy copy_module_readings(std::uint8_t index, devices::ModuleReadings &out)
{
  internal::Runtime &rt = internal::runtime();
  const PortOutputsSnapshot *const held = rt.port_outputs_snap.load(std::memory_order_acquire);
  if (held == nullptr || rt.port_outputs_mu == nullptr)
  {
    return ReadingsCopy::Unavailable;
  }
  rtos::MutexLock lock(rt.port_outputs_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked())
  {
    return ReadingsCopy::Unavailable;
  }
  return devices::module_readings(*held, index, proto::kModuleSupplyVoltage, out) ? ReadingsCopy::Ok
                                                                                  : ReadingsCopy::End;
}

} // namespace grenton
