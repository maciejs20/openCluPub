// GATE slave map of the RS485 transport (see rs485_plugin.h, docs/gate-modbus/modbus.md 8): the copy of the
// ModbusSlaveRTU registers the grenton task publishes, the serial format of ModbusSlaveConfigRTU, the queue of entries
// a master wrote, and the request serve the cluio task calls.
//
// Thread safety: every field below s_mu is shared between the grenton task (publish, set, take) and cluio (role,
// serve): only under s_mu with a bounded wait.  The arrays are PSRAM, replaced as a whole by publish: the new copy is
// allocated before the lock and the old one freed after it.  s_ready and s_map_failed are atomic.

#include "plugins/rs485/rs485_plugin.h"
#include "plugins/plugins.h"

#include <atomic>

#include "app/app_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"

namespace plugins
{
namespace rs485::slave
{
namespace
{

constexpr const char *kTag = "rs485";

StaticSemaphore_t s_mu_buf;
SemaphoreHandle_t s_mu = nullptr;
std::atomic<bool> s_ready{false};
std::atomic<bool> s_map_failed{false};

// s_mu: role, format and the map with its storage.
bool s_active = false;
modbus_rtu::SerialParams s_serial;
modbus_rtu::SlaveMap s_map;
modbus_rtu::SlaveRegister *s_entries = nullptr;
uint16_t *s_queue = nullptr;

// Frees one map storage (either pointer may be null).
void release(modbus_rtu::SlaveRegister *entries, uint16_t *queue)
{
  if (entries != nullptr)
  {
    psram::release(entries);
  }
  if (queue != nullptr)
  {
    psram::release(queue);
  }
}

} // namespace

// Static mutex: no heap, created once.
void init()
{
  s_mu = xSemaphoreCreateMutexStatic(&s_mu_buf);
  s_ready.store(s_mu != nullptr, std::memory_order_release);
}

// Bounded lock; unchanged when busy.
void role(bool &active, modbus_rtu::SerialParams &serial)
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
  if (lock.locked())
  {
    active = s_active;
    serial = s_serial;
  }
}

// Bounded lock; a busy lock is a request not heard.
modbus_rtu::ServeResult serve(const uint8_t *frame, std::size_t len, uint8_t *out, std::size_t cap,
                              std::size_t &out_len, uint8_t &exception)
{
  out_len = 0;
  exception = 0;
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
  if (!lock.locked())
  {
    return modbus_rtu::ServeResult::Silent;
  }
  return s_map.serve(frame, len, out, cap, out_len, exception);
}

// Atomic flag.
bool map_failed()
{
  return s_map_failed.load();
}

} // namespace rs485::slave

// Copy outside the lock, swap under it, old copy freed after it.  The failure of an allocation is logged once until a
// publish succeeds.
bool rs485_slave_publish(const modbus_rtu::SerialParams *serial, const modbus_rtu::SlaveRegister *entries,
                         uint16_t count)
{
  using namespace rs485::slave;
  if (!s_ready.load(std::memory_order_acquire))
  {
    return false;
  }
  const uint16_t n = serial != nullptr ? count : 0;
  modbus_rtu::SlaveRegister *e = nullptr;
  uint16_t *q = nullptr;
  if (n != 0)
  {
    e = static_cast<modbus_rtu::SlaveRegister *>(
        psram::allocate(sizeof(modbus_rtu::SlaveRegister) * n, "rs485 slave map", kTag));
    q = static_cast<uint16_t *>(psram::allocate(sizeof(uint16_t) * n, "rs485 slave queue", kTag));
    if (e == nullptr || q == nullptr)
    {
      release(e, q);
      if (!s_map_failed.exchange(true))
      {
        LOGE(kTag, "slave map of %u registers: no memory", static_cast<unsigned>(n));
      }
      return false;
    }
    for (uint16_t i = 0; i < n; ++i)
    {
      e[i] = entries[i];
    }
  }
  modbus_rtu::SlaveRegister *old_e = nullptr;
  uint16_t *old_q = nullptr;
  bool was_active = false;
  {
    rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
    if (!lock.locked())
    {
      release(e, q);
      return false;
    }
    was_active = s_active;
    old_e = s_entries;
    old_q = s_queue;
    s_entries = e;
    s_queue = q;
    s_map.init(e, q, n);
    s_active = serial != nullptr;
    if (serial != nullptr)
    {
      s_serial = *serial;
    }
  }
  release(old_e, old_q);
  s_map_failed.store(false);
  if (was_active != (serial != nullptr))
  {
    LOGI(kTag, "GATE slave role %s (%u registers)", serial != nullptr ? "on" : "off", static_cast<unsigned>(n));
  }
  return true;
}

// Bounded lock.
bool rs485_slave_set(uint16_t index, const uint16_t *regs)
{
  using namespace rs485::slave;
  if (!s_ready.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
  return lock.locked() && s_map.set(index, regs);
}

// Bounded lock.
bool rs485_slave_take(uint16_t &index, uint16_t *regs)
{
  using namespace rs485::slave;
  if (!s_ready.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
  return lock.locked() && s_map.take(index, regs);
}

} // namespace plugins
