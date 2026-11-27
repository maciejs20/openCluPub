// cluio task: host of the Lane::Slow plugins (docs/clu-plugins.md 4.2): the MQTT plugin (12), the 1-Wire
// plugin (13), the RS485 / Modbus RTU transport (15) and the Modbus channel plugin (16; both on boards with the rs485
// and modbus features), one step of each per loop.  Core 0, priority 1 (below grenton=2), period
// cfg::kCluIoPeriodMs; spec cfg::kTaskCluIo.  Every loop feeds the supervisor; the plugins mark their
// stages (CluIoMqtt, CluIoMqttClient, CluIoOneWire, CluIoRs485, CluIoModbus).  An RS485 step is at most one
// non-blocking UART call per bus; a Modbus channel step only takes results and queues requests.  The 1-Wire step is
// one bus operation (at most about 25 ms: a scratchpad read with one retry), so it shares the task instead of taking
// a new stack.  The task creates its lwIP semaphore at its start (Z-742).

#include "plugins/host/host_internal.h"

#include <Arduino.h>

#include <atomic>

#include "app/app_config.h"
#include "grenton/grenton.h"
#include "plugins/modbus/modbus_plugin.h"
#include "plugins/mqtt/mqtt_plugin.h"
#include "plugins/onewire/onewire_plugin.h"
#include "plugins/rs485/rs485_plugin.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/mem_steps.h"
#include "core/sockets.h"
#include "core/supervisor.h"
#include "core/task_start.h"

namespace plugins
{
namespace
{

constexpr const char *kTag = "cluio";
// The RS485 transport is built only on a board with both features (scripts/build/features.py "rs485_modbus").
constexpr bool kRs485 = board::kFeatures.rs485 && board::kFeatures.modbus;
// Set by the cluio task after the init and the first step of its plugins; read by the app loop (plugins::started()).
std::atomic<bool> s_started{false};

// cluio task body: registers with the supervisor, initialises the MQTT plugin (files, settings), the
// 1-Wire plugin, the RS485 transport and the Modbus channels (not in GATE mode), then runs one step of each per
// period (the channels after the transport, so a result finished in this loop is taken in the same loop).  After the
// first step the start is reported done (cluio_started()).  Each init is one boot memory step (mem_steps).
void task_cluio(void *)
{
  supervisor::register_task(supervisor::Task::CluIo);
  // This task makes its first socket call only when an MQTT session publishes; lwIP would then create the task's
  // semaphore inside the RAM the session took and split the largest free block for good after the session (Z-742).
  sockets::prepare_task();
  LOGI(kTag, "cluio task started");
  std::uint32_t mark = 0;
  // The MQTT and 1-Wire plugins exist only with their board features (a gatealarm image has neither,
  // docs/gate-alarm/alarm.md 9.1); their headers are thin (scripts/build/features.py).
  if constexpr (board::kFeatures.mqtt)
  {
    mark = mem_steps::begin();
    mqtt::init();
    mem_steps::end("mqtt plugin", kTag, mark);
  }
  if constexpr (board::kFeatures.onewire)
  {
    mark = mem_steps::begin();
    onewire::init();
    mem_steps::end("1-wire plugin", kTag, mark);
  }
  // The Modbus channels are hidden and do not run while openClu is a GATE (operator M-A 2026-10-14): the GATE's
  // own ModbusRTU objects use the bus.
  const bool channels = !grenton::gate_mode();
  if constexpr (kRs485)
  {
    mark = mem_steps::begin();
    rs485::init();
    if (channels)
    {
      modbus::init();
    }
    mem_steps::end("rs485 and modbus", kTag, mark);
  }
  while (true)
  {
    supervisor::feed(supervisor::Task::CluIo);
    if constexpr (board::kFeatures.mqtt)
    {
      mqtt::step(static_cast<uint32_t>(millis()));
    }
    if constexpr (board::kFeatures.onewire)
    {
      onewire::step(static_cast<uint32_t>(millis()));
    }
    if constexpr (kRs485)
    {
      rs485::step(static_cast<uint32_t>(millis()));
      if (channels)
      {
        modbus::step(static_cast<uint32_t>(millis()));
      }
    }
    supervisor::mark(supervisor::Task::CluIo, supervisor::Stage::Idle);
    s_started.store(true, std::memory_order_release);
    vTaskDelay(pdMS_TO_TICKS(cfg::kCluIoPeriodMs));
  }
}

} // namespace

namespace host
{

// Creates the cluio FreeRTOS task with cfg::kTaskCluIo.
void start_cluio()
{
  const cfg::TaskSpec &spec = cfg::kTaskCluIo;
  // Stack in PSRAM (cfg::kTaskCluIo.psram_stack); task_start logs a failure with the memory figures.
  if (!task_start::start(spec, task_cluio, nullptr, nullptr))
  {
    LOGE(kTag, "cluio task create failed");
    note_start_fault(StartFault::CluIoTask);
  }
}

// The cluio start flag.
bool cluio_started()
{
  return s_started.load(std::memory_order_acquire);
}

} // namespace host
} // namespace plugins
