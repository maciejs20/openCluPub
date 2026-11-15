// RS485 / Modbus RTU transport (see rs485_plugin.h, docs/clu-plugins.md 15): one bus owner per enabled
// /plugins/rs485-<n>.json.
//
// Configuration: on the first step and on every board revision change the saved bus list and the claims of every
// plugin are read (resource_view, check_resources); a bus whose UART unit, enable switch, pins or DE changed has its
// queued and active jobs aborted (TxError::Aborted to their owners), its driver removed and installed again with the
// new routing.  Baud rate, parity and stop bits are per job (set before a transaction only when they differ).
//
// Transactions: per step and bus at most one UART operation: write the next request (after the t3.5 gap), or check
// that the transmitter is empty, or read what arrived; the wait is the deadline of modbus_rtu::Transaction.  A failed
// UART call ends the bus' jobs, removes the driver (state driver_error) and retries the install after
// cfg::kRs485RestartMs; a transmitter that does not empty within the job's timeout counts as such a failure.
//
// GATE slave role (rs485_slave.cpp): while the grenton task publishes a slave map, the first enabled bus aborts its
// jobs, takes the slave serial format and answers requests instead: per step one UART operation (read and serve a
// complete request, write the reply, or wait for the transmitter); the request ends at a complete length or t3.5 of
// silence (modbus_rtu::SlaveReceiver), the echo of the reply is dropped on a bus without DE.
//
// Thread safety: s_bus[i] (the pointer), Bus::queue, Bus::stats and s_info[] are shared with the consumers and the
// HTTP handlers: only under s_mu (bounded wait).  The rest of Bus (transaction, driver fields) belongs to the cluio
// task.  s_ready is atomic (set after s_mu exists).  A bus is freed only by cluio after its pointer was cleared
// under s_mu.

#include "plugins/rs485/rs485_plugin.h"
#include "plugins/plugins.h"

#include <esp_timer.h>

#include <atomic>
#include <cstdio>
#include <new>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"
#include "modbus_runtime.h"
#include "status_hold.h"
#include "plugins/rs485/rs485_uart.h"

namespace plugins
{
namespace rs485
{
namespace
{

constexpr const char *kTag = "rs485";
constexpr uint8_t kBuses = board_model::kMaxRs485Buses;

// Run state of one enabled bus (PSRAM, allocated when the bus is enabled, freed when it is disabled).
struct Bus
{
  modbus_rtu::Transaction tx;
  modbus_rtu::Slot slots[cfg::kRs485QueueSlots];
  modbus_rtu::BusQueue queue; // s_mu
  modbus_rtu::BusStats stats; // s_mu
  modbus_rtu::Job job;        // the active job (copied out of its slot); after it ends, the last one (frame space)
  uint32_t ticket = 0;        // of the active job, 0 = none
  uart::Pins pins;
  modbus_rtu::PortConfig port;
  modbus_rtu::SerialParams serial; // last applied to the driver
  modbus_rtu::EchoMode echo = modbus_rtu::EchoMode::Unknown;
  std::atomic<bool> installed{false}; // read by rs485_submit (load/store only: PSRAM, no CAS)
  std::atomic<bool> slave{false};     // slave role; read by rs485_submit and rs485_view (load/store only)
  bool replying = false;              // slave: a reply is being sent
  modbus_rtu::SlaveReceiver request;  // slave: bytes of the request being received
  uint8_t reply[modbus_rtu::kMaxAdu] = {};
  std::size_t reply_len = 0;
  bool abort_pending = false;  // abort_jobs found the lock busy: the queue is aborted on the next step
  bool error_reported = false; // a failing transaction was logged; cleared by the next good one
  uint32_t last_end_us = 0;    // end of the last frame (t3.5 gap)
  uint32_t tx_start_ms = 0;
  uint32_t tx_budget_ms = 0; // transmitter deadline of the master frame in flight (Z-863 A4-01)
  uint32_t retry_ms = 0;       // next install attempt after a driver failure
  bool install_fail_logged = false; // install failure already logged in this episode (cleared when the UART is up)
  uint8_t rx[modbus_rtu::kMaxAdu] = {};
};

// What the view shows of a bus (s_mu).
struct Info
{
  bool configured = false;
  modbus_rtu::BusState state = modbus_rtu::BusState::Off;
};

StaticSemaphore_t s_mu_buf;
SemaphoreHandle_t s_mu = nullptr;
// Last view of each bus read under s_mu, answered while s_mu is busy (Z-863 A4-07).  Only under s_hold_mu, which is
// held just for a copy of one view, so its bounded wait practically never fails.  Written and read by any viewer.
status_hold::Held<Rs485BusView> s_held[kBuses];
StaticSemaphore_t s_hold_mu_buf;
SemaphoreHandle_t s_hold_mu = nullptr;
std::atomic<bool> s_ready{false};
Bus *s_bus[kBuses] = {};
Info s_info[kBuses] = {};
// cluio task only.
modbus_rtu::PortConfig s_port[kBuses] = {};
bool s_applied = false;
uint16_t s_rev_seen = 0;
// Slave role last known from rs485_slave.cpp (kept while its lock is busy).
bool s_slave_wanted = false;
modbus_rtu::SerialParams s_slave_serial;
// Set when the last apply_config() failed: the next step applies the list again.
bool s_retry = false;
// Bus state allocation failure already logged (the retry runs every step; logged once until a success).
bool s_alloc_logged[kBuses] = {};

// Microsecond clock for the t3.5 gap (wraps after 71 minutes; the gap test is wrap safe).
uint32_t now_us()
{
  return static_cast<uint32_t>(esp_timer_get_time());
}

// True when `a` is at or after `b` on the wrapping millisecond clock.
bool reached(uint32_t a, uint32_t b)
{
  return static_cast<int32_t>(a - b) >= 0;
}

// Sets the view state of bus `i`; a busy lock leaves the old state (the next change sets it).
void set_state(uint8_t i, modbus_rtu::BusState st)
{
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
  if (lock.locked())
  {
    s_info[i].state = st;
  }
}

// Port and pins of bus config `p`: the board UART takes the transceiver lines, with the board's DE pin when the spec
// has one; an own bus takes its configured pins.
uart::Pins pins_of(const modbus_rtu::PortConfig &p)
{
  uart::Pins out;
  const bool board_uart = p.uart == board_model::kUartBoard;
  constexpr int kBoardDe = board::kRs485De != 0xFF ? board::kRs485De : -1;
  out.port = board_uart ? board_model::kBoardUartUnit : p.uart;
  out.tx = board_uart ? board::kRs485Tx : (p.tx != modbus_rtu::kNoPin ? p.tx : -1);
  out.rx = board_uart ? board::kRs485Rx : (p.rx != modbus_rtu::kNoPin ? p.rx : -1);
  if (board_uart)
  {
    out.de = kBoardDe;
  }
  else
  {
    out.de = p.de == modbus_rtu::kNoPin ? -1 : p.de;
  }
  return out;
}

// Installs the driver of `b`; a failure is logged once per episode (attempts are cfg::kRs485RestartMs apart, the bus
// state shows DriverError meanwhile), the next success logs the UART up again (Z-933).  cluio task.
void install(uint8_t i, Bus &b, uint32_t now_ms)
{
  supervisor::mark(supervisor::Task::CluIo, supervisor::Stage::CluIoRs485);
  const char *step = "";
  const esp_err_t err = uart::install(b.pins, b.serial, step);
  b.installed.store(err == ESP_OK);
  b.retry_ms = now_ms + cfg::kRs485RestartMs;
  b.last_end_us = now_us();
  if (b.installed)
  {
    LOGI(kTag, "rs485-%u: UART%d up (tx %d rx %d de %d, %lu baud)", i + 1u, b.pins.port, b.pins.tx, b.pins.rx,
         b.pins.de, static_cast<unsigned long>(b.serial.baud));
    b.install_fail_logged = false;
  }
  else if (!b.install_fail_logged)
  {
    b.install_fail_logged = true;
    LOGE(kTag, "rs485-%u: %s failed: %s (retry in %lu s)", i + 1u, step, esp_err_to_name(err),
         static_cast<unsigned long>(cfg::kRs485RestartMs / 1000u));
  }
  set_state(i, b.installed ? modbus_rtu::BusState::Ok : modbus_rtu::BusState::DriverError);
}

// Removes the driver of `b` (own pins reset; the board transceiver lines stay).
void uninstall(uint8_t i, Bus &b)
{
  if (!b.installed)
  {
    return;
  }
  const esp_err_t err = uart::remove(b.pins, b.port.uart != board_model::kUartBoard);
  if (err != ESP_OK)
  {
    LOGW(kTag, "rs485-%u: driver removal: %s", i + 1u, esp_err_to_name(err));
  }
  b.installed.store(false);
}

// Ends every queued and active job of `b` with Aborted; the transaction in flight is dropped.  A busy lock leaves
// the abort to the next step of the bus (abort_pending).
void abort_jobs(Bus &b, uint32_t now_ms)
{
  b.tx.abort();
  b.tx.reset();
  b.ticket = 0;
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
  b.abort_pending = !lock.locked();
  if (lock.locked())
  {
    b.queue.abort_all(now_ms);
  }
}

// A UART call failed during a transaction: jobs aborted, driver removed, install retried later.
void driver_failed(uint8_t i, Bus &b, const char *what, esp_err_t err, uint32_t now_ms)
{
  LOGE(kTag, "rs485-%u: %s failed: %s (driver restarts in %lu s)", i + 1u, what, esp_err_to_name(err),
       static_cast<unsigned long>(cfg::kRs485RestartMs / 1000u));
  abort_jobs(b, now_ms);
  uninstall(i, b);
  b.retry_ms = now_ms + cfg::kRs485RestartMs;
  set_state(i, modbus_rtu::BusState::DriverError);
}

// Frees the state of stopped bus `i` (driver already removed): the pointer is cleared under s_mu first, so no
// consumer can hold it.  False when the lock stayed busy (state kept; step() tries again, Z-524 m-19).
bool release_bus(uint8_t i)
{
  Bus *b = s_bus[i];
  {
    rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
    if (!lock.locked())
    {
      return false;
    }
    s_bus[i] = nullptr;
  }
  LOGI(kTag, "rs485-%u stopped", i + 1u);
  b->~Bus();
  psram::release(b);
  return true;
}

// Stops bus `i`: jobs aborted, driver removed; `release` frees its state (release_bus).  A busy lock keeps the state
// allocated and stopped; step() frees it on a later pass.
void stop_bus(uint8_t i, bool release, uint32_t now_ms)
{
  Bus *b = s_bus[i];
  if (b == nullptr)
  {
    return;
  }
  supervisor::mark(supervisor::Task::CluIo, supervisor::Stage::CluIoRs485);
  abort_jobs(*b, now_ms);
  uninstall(i, *b);
  if (release && !release_bus(i))
  {
    LOGW(kTag, "rs485-%u: lock busy, state freed later", i + 1u);
  }
}

// Starts bus `i` with `port` and the file's serial format: state allocated on first use, driver installed.  false
// when the state could not be allocated or registered (no memory, lock busy): the caller retries on the next step.
bool start_bus(uint8_t i, const modbus_rtu::PortConfig &port, const modbus_rtu::SerialParams &serial, uint32_t now_ms)
{
  Bus *b = s_bus[i];
  if (b == nullptr)
  {
    void *mem = psram::allocate(sizeof(Bus), "rs485 bus state", kTag);
    if (mem == nullptr)
    {
      if (!s_alloc_logged[i])
      {
        LOGE(kTag, "rs485-%u: state alloc failed (%u B)", i + 1u, static_cast<unsigned>(sizeof(Bus)));
        s_alloc_logged[i] = true;
      }
      set_state(i, modbus_rtu::BusState::DriverError);
      return false;
    }
    s_alloc_logged[i] = false;
    b = new (mem) Bus();
    rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
    if (!lock.locked())
    {
      b->~Bus();
      psram::release(b);
      return false;
    }
    b->queue.init(b->slots, cfg::kRs485QueueSlots);
    s_bus[i] = b;
  }
  b->port = port;
  b->pins = pins_of(port);
  b->serial = serial;
  b->echo = modbus_rtu::EchoMode::Unknown;
  install(i, *b, now_ms);
  s_port[i] = port;
  return true;
}

// Marks the buses whose claims fail check_resources() (round by round, like the expanders: the failing group leaves
// the check so the next error shows).  Bounded by the group count.
void find_conflicts(ResourceView &v, bool (&conflict)[kBuses])
{
  board_model::ClaimSet &set = v.claims;
  for (uint8_t round = 0; round < set.group_count; ++round)
  {
    const board_model::AllocResult r = board_model::check_resources(board::kSpec, board_config_active(), set.groups,
                                                                    set.group_count, build_limits());
    if (r.error == board_model::AllocError::Ok || r.plugin >= set.group_count)
    {
      return;
    }
    if (set.list[r.plugin] == board_model::ClaimList::Rs485 && set.index[r.plugin] < kBuses)
    {
      conflict[set.index[r.plugin]] = true;
    }
    set.groups[r.plugin].count = 0;
  }
}

// Driver part and serial format of list entry `i` of `buses` (disabled when missing or in conflict).
modbus_rtu::PortConfig port_of(const board_model::BusesConfig &buses, uint8_t i, bool conflict,
                               modbus_rtu::SerialParams &serial)
{
  modbus_rtu::PortConfig p;
  if (i >= buses.rs485_count)
  {
    return p;
  }
  using BP = board_model::Parity;
  using MP = modbus_rtu::Parity;
  using BS = board_model::StopBits;
  using MS = modbus_rtu::StopBits;
  static_assert(static_cast<uint8_t>(BP::Even) == static_cast<uint8_t>(MP::Even) &&
                    static_cast<uint8_t>(BP::Odd) == static_cast<uint8_t>(MP::Odd) &&
                    static_cast<uint8_t>(BS::Two) == static_cast<uint8_t>(MS::Two) &&
                    static_cast<uint8_t>(BS::OneHalf) == static_cast<uint8_t>(MS::OneHalf),
                "both enums keep the OM indices");
  const board_model::Rs485Bus &b = buses.rs485[i];
  p.enabled = b.enabled && !conflict;
  p.uart = b.uart;
  p.tx = b.tx;
  p.rx = b.rx;
  p.de = b.de;
  serial.baud = b.baud;
  serial.parity = static_cast<modbus_rtu::Parity>(b.parity);
  serial.stop = static_cast<modbus_rtu::StopBits>(b.stop);
  return p;
}

// Applies the saved bus list: changed buses stop and start again, the view learns which buses exist.  false when
// the configuration could not be read or a bus could not start (busy or out of memory): the next step tries again.
bool apply_config(uint32_t now_ms)
{
  const psram::Array<ResourceView> work = psram::make_array<ResourceView>(1);
  if (!work || !resource_view(work[0]))
  {
    return false;
  }
  ResourceView &v = work[0];
  bool conflict[kBuses] = {};
  find_conflicts(v, conflict);
  bool all_started = true;
  for (uint8_t i = 0; i < kBuses; ++i)
  {
    modbus_rtu::SerialParams serial;
    const modbus_rtu::PortConfig next = port_of(v.buses, i, conflict[i], serial);
    const bool configured = i < v.buses.rs485_count;
    const bool on = configured && v.buses.rs485[i].enabled;
    if (!s_applied || modbus_rtu::port_changed(s_port[i], next))
    {
      stop_bus(i, !next.enabled, now_ms);
      s_port[i] = next;
      if (next.enabled && !start_bus(i, next, serial, now_ms))
      {
        // A cleared port differs from `next`, so port_changed() starts the bus again on the retry.
        s_port[i] = {};
        all_started = false;
      }
    }
    rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
    if (lock.locked())
    {
      s_info[i].configured = configured;
      const bool driver_ok = s_bus[i] != nullptr && s_bus[i]->installed;
      s_info[i].state = modbus_rtu::bus_state(on, conflict[i], driver_ok);
    }
  }
  // Applied once the list was read: a retry after a failed start restarts only the bus whose port was cleared.
  s_applied = true;
  return all_started;
}

// Starts the next queued job of `b` after the t3.5 gap plus the frame space of the previous job: serial format,
// request written, frame counted.
void start_next(uint8_t i, Bus &b, uint32_t now_ms)
{
  if (!modbus_rtu::gap_elapsed(now_us(), b.last_end_us, b.serial, b.job.frame_space_chars))
  {
    return;
  }
  {
    rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
    if (!lock.locked())
    {
      return;
    }
    if (b.abort_pending)
    {
      b.queue.abort_all(now_ms);
      b.abort_pending = false;
    }
    b.queue.expire(now_ms, cfg::kRs485ResultKeepMs);
    modbus_rtu::Slot *slot = b.queue.next();
    if (slot == nullptr)
    {
      return;
    }
    b.job = slot->job;
    b.ticket = slot->ticket;
  }
  const uint8_t changes = modbus_rtu::serial_changes(b.serial, true, b.job.serial);
  esp_err_t err = changes != 0 ? uart::apply_serial(b.pins.port, changes, b.job.serial) : ESP_OK;
  if (err != ESP_OK)
  {
    driver_failed(i, b, "serial parameters", err, now_ms);
    return;
  }
  b.serial = b.job.serial;
  // The request was validated at submit; a refusal here cannot happen, the job still gets an answer.
  if (!b.tx.start(b.job.request, b.job.serial, b.job.timeout_ms, modbus_rtu::echo_possible(b.port), b.echo))
  {
    abort_jobs(b, now_ms);
    return;
  }
  err = uart::write(b.pins.port, b.tx.frame(), b.tx.frame_length());
  if (err != ESP_OK)
  {
    driver_failed(i, b, "uart write", err, now_ms);
    return;
  }
  b.tx_start_ms = now_ms;
  b.tx_budget_ms = modbus_model::tx_budget_ms(b.job.serial, b.tx.frame_length(), cfg::kRs485TxSlackMs);
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
  if (lock.locked())
  {
    modbus_rtu::stats_sent(b.stats);
  }
}

// Logs the first failing transaction of a run and the first good one after it.
void log_result(uint8_t i, Bus &b, modbus_rtu::TxError e)
{
  if (e == modbus_rtu::TxError::None && b.error_reported)
  {
    LOGI(kTag, "rs485-%u: unit %u answers again", i + 1u, b.job.request.unit);
    b.error_reported = false;
  }
  else if (e != modbus_rtu::TxError::None && e != modbus_rtu::TxError::Aborted && !b.error_reported)
  {
    const modbus_rtu::Response &r = b.tx.response();
    LOGW(kTag, "rs485-%u: unit %u fc %u: %s%s%s", i + 1u, b.job.request.unit,
         static_cast<unsigned>(b.job.request.fc), modbus_rtu::tx_error_name(e),
         e == modbus_rtu::TxError::Exception ? " " : "",
         e == modbus_rtu::TxError::Exception ? modbus_rtu::exception_name(r.raw_exception) : "");
    b.error_reported = true;
  }
}

// Hands the result of the finished transaction to its owner and the statistics.  A busy lock keeps the
// transaction finished: the next step hands it over.
void finish(uint8_t i, Bus &b, uint32_t now_ms)
{
  modbus_rtu::Result result;
  result.error = b.tx.error();
  result.response = b.tx.response();
  {
    rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
    if (!lock.locked())
    {
      return;
    }
    b.queue.complete(b.ticket, result, now_ms);
    modbus_rtu::stats_result(b.stats, result.error, b.job.request.unit, now_ms);
  }
  log_result(i, b, result.error);
  b.echo = b.tx.echo_learnt();
  b.last_end_us = now_us();
  b.tx.reset();
  b.ticket = 0;
}

// Waiting for the transmitter, bounded by the frame's wire time plus slack, not by the response timeout (a stuck
// transmitter is a driver failure; Z-863 A4-01).
void step_tx(uint8_t i, Bus &b, uint32_t now_ms)
{
  const esp_err_t err = uart::tx_done(b.pins.port);
  if (err == ESP_OK)
  {
    b.tx.sent(now_ms);
    return;
  }
  if (err != ESP_ERR_TIMEOUT || modbus_model::tx_overdue(now_ms - b.tx_start_ms, b.tx_budget_ms))
  {
    driver_failed(i, b, "uart transmit", err, now_ms);
  }
}

// One read of what arrived, then the deadline.
void step_wait(uint8_t i, Bus &b, uint32_t now_ms)
{
  std::size_t got = 0;
  const esp_err_t err = uart::read(b.pins.port, b.rx, sizeof b.rx, got);
  if (err != ESP_OK)
  {
    driver_failed(i, b, "uart read", err, now_ms);
    return;
  }
  b.tx.receive(b.rx, got, now_ms);
  b.tx.poll(now_ms);
}

// Applies the serial format `serial` when it differs from the driver's; false after a driver failure.
bool apply_format(uint8_t i, Bus &b, const modbus_rtu::SerialParams &serial, uint32_t now_ms)
{
  const uint8_t changes = modbus_rtu::serial_changes(b.serial, true, serial);
  const esp_err_t err = changes != 0 ? uart::apply_serial(b.pins.port, changes, serial) : ESP_OK;
  if (err != ESP_OK)
  {
    driver_failed(i, b, "serial parameters", err, now_ms);
    return false;
  }
  b.serial = serial;
  return true;
}

// Enters or leaves the slave role of `b`: entering aborts the master jobs and clears the receiver.
void set_slave(Bus &b, bool on, uint32_t now_ms)
{
  if (b.slave.load() == on)
  {
    return;
  }
  if (on)
  {
    abort_jobs(b, now_ms);
  }
  b.slave.store(on);
  b.replying = false;
  b.request.reset();
}

// Counts a served request (and its reply) under the transport lock; a busy lock skips the count.
void count_served(Bus &b, modbus_rtu::ServeResult r, uint8_t exception, uint8_t unit, bool sent, uint32_t now_ms)
{
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
  if (lock.locked())
  {
    modbus_rtu::stats_served(b.stats, r, exception, unit, now_ms);
    if (sent)
    {
      modbus_rtu::stats_sent(b.stats);
    }
  }
}

// One slave step: wait for the reply to leave (then expect its echo on a bus without DE), or read what arrived and
// serve a complete request.  A transmitter that does not empty within cfg::kRs485SlaveTxMaxMs is a driver failure.
void step_slave(uint8_t i, Bus &b, uint32_t now_ms)
{
  if (b.replying)
  {
    const esp_err_t err = uart::tx_done(b.pins.port);
    if (err == ESP_OK)
    {
      b.replying = false;
      b.last_end_us = now_us();
      if (modbus_rtu::echo_possible(b.port))
      {
        b.request.expect_echo(b.reply, b.reply_len);
      }
    }
    else if (err != ESP_ERR_TIMEOUT || now_ms - b.tx_start_ms > cfg::kRs485SlaveTxMaxMs)
    {
      driver_failed(i, b, "uart transmit", err, now_ms);
    }
    return;
  }
  std::size_t got = 0;
  const esp_err_t err = uart::read(b.pins.port, b.rx, sizeof b.rx, got);
  if (err != ESP_OK)
  {
    driver_failed(i, b, "uart read", err, now_ms);
    return;
  }
  b.request.push(b.rx, got, now_us());
  if (!b.request.ready(now_us(), b.serial))
  {
    return;
  }
  uint8_t exception = 0;
  const modbus_rtu::ServeResult r =
      slave::serve(b.request.frame(), b.request.length(), b.reply, sizeof b.reply, b.reply_len, exception);
  const uint8_t unit = b.request.length() != 0 ? b.request.frame()[0] : 0;
  b.request.consume();
  const bool reply = r == modbus_rtu::ServeResult::Reply && b.reply_len != 0;
  if (reply)
  {
    const esp_err_t werr = uart::write(b.pins.port, b.reply, b.reply_len);
    if (werr != ESP_OK)
    {
      driver_failed(i, b, "uart write", werr, now_ms);
      return;
    }
    b.replying = true;
    b.tx_start_ms = now_ms;
  }
  count_served(b, r, exception, unit, reply, now_ms);
}

// One step of an enabled bus.
void step_bus(uint8_t i, Bus &b, uint32_t now_ms)
{
  if (!b.installed)
  {
    if (reached(now_ms, b.retry_ms))
    {
      install(i, b, now_ms);
    }
    return;
  }
  supervisor::mark(supervisor::Task::CluIo, supervisor::Stage::CluIoRs485);
  if (b.slave.load())
  {
    if (apply_format(i, b, s_slave_serial, now_ms))
    {
      step_slave(i, b, now_ms);
    }
    return;
  }
  switch (b.tx.state())
  {
  case modbus_rtu::TxState::Idle:
    start_next(i, b, now_ms);
    return;
  case modbus_rtu::TxState::Tx:
    step_tx(i, b, now_ms);
    return;
  case modbus_rtu::TxState::Wait:
    step_wait(i, b, now_ms);
    break;
  case modbus_rtu::TxState::Done:
  case modbus_rtu::TxState::Error:
    break;
  }
  if (b.tx.state() == modbus_rtu::TxState::Done || b.tx.state() == modbus_rtu::TxState::Error)
  {
    finish(i, b, now_ms);
  }
}

// Bus `index` under the held lock, or nullptr.
Bus *bus_locked(uint8_t index)
{
  return index < kBuses ? s_bus[index] : nullptr;
}

} // namespace

// Static mutex: no heap, created once.
void init()
{
  s_mu = xSemaphoreCreateMutexStatic(&s_mu_buf);
  s_hold_mu = xSemaphoreCreateMutexStatic(&s_hold_mu_buf);
  slave::init();
  s_ready.store(s_mu != nullptr, std::memory_order_release);
}

// Configuration first (on a revision change), then the slave role (on the first enabled bus only), then the state of
// disabled buses left by a busy stop is freed, then each bus.
void step(uint32_t now_ms)
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return;
  }
  const uint16_t rev = board_rev();
  if (!s_applied || s_retry || rev != s_rev_seen)
  {
    supervisor::mark(supervisor::Task::CluIo, supervisor::Stage::CluIoRs485);
    s_retry = !apply_config(now_ms);
    if (!s_retry)
    {
      s_rev_seen = rev;
    }
  }
  slave::role(s_slave_wanted, s_slave_serial);
  // State of a disabled bus whose stop met a busy lock (stop_bus); a still busy lock retries silently next step.
  for (uint8_t i = 0; i < kBuses; ++i)
  {
    if (s_bus[i] != nullptr && !s_port[i].enabled)
    {
      release_bus(i);
    }
  }
  bool first = true;
  for (uint8_t i = 0; i < kBuses; ++i)
  {
    if (s_bus[i] != nullptr && s_port[i].enabled)
    {
      set_slave(*s_bus[i], first && s_slave_wanted, now_ms);
      first = false;
      step_bus(i, *s_bus[i], now_ms);
    }
  }
}

} // namespace rs485

namespace rs485
{
namespace
{

// Stores `fresh` as the held view of bus `index` (read_ok) or replaces `out` by the held one (busy s_mu); a busy hold
// lock or no view held yet leaves `out` as it is (Z-863 A4-07).
void hold_view(uint8_t index, bool read_ok, Rs485BusView &out)
{
  rtos::MutexLock hold(s_hold_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
  if (!hold.locked())
  {
    return;
  }
  if (read_ok || s_held[index].known())
  {
    out = s_held[index].update(read_ok, out);
  }
}

} // namespace
} // namespace rs485

// Under the lock: configured flag, state, a copy of the counters.  A busy lock answers the last view read (Z-863).
bool rs485_view(uint8_t index, Rs485BusView &out)
{
  if (index >= rs485::kBuses || !rs485::s_ready.load(std::memory_order_acquire))
  {
    return false;
  }
  out = Rs485BusView{};
  std::snprintf(out.id, sizeof out.id, "rs485-%u", index + 1u);
  rtos::MutexLock lock(rs485::s_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
  if (!lock.locked())
  {
    rs485::hold_view(index, false, out);
    return true;
  }
  if (!rs485::s_info[index].configured)
  {
    return false;
  }
  out.state = rs485::s_info[index].state;
  const rs485::Bus *b = rs485::bus_locked(index);
  if (b != nullptr)
  {
    out.stats = b->stats;
    out.slave = b->slave.load();
  }
  out.slave_map_failed = rs485::slave::map_failed();
  rs485::hold_view(index, true, out);
  return true;
}

// Bounded lock; NoBus without a running bus.
modbus_rtu::SubmitResult rs485_submit(uint8_t index, const modbus_rtu::Job &job, uint32_t &ticket)
{
  if (!rs485::s_ready.load(std::memory_order_acquire))
  {
    return modbus_rtu::SubmitResult::NoBus;
  }
  rtos::MutexLock lock(rs485::s_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
  if (!lock.locked())
  {
    return modbus_rtu::SubmitResult::Full;
  }
  rs485::Bus *b = rs485::bus_locked(index);
  // A bus in the GATE slave role sends no requests (docs/gate-modbus/modbus.md 8.1).
  if (b == nullptr || !b->installed || b->slave.load())
  {
    return modbus_rtu::SubmitResult::NoBus;
  }
  return b->queue.submit(job, ticket);
}

// Bounded lock; Unknown without the bus.
modbus_rtu::TakeResult rs485_take(uint8_t index, uint32_t ticket, modbus_rtu::Result &out)
{
  if (!rs485::s_ready.load(std::memory_order_acquire))
  {
    return modbus_rtu::TakeResult::Unknown;
  }
  rtos::MutexLock lock(rs485::s_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
  if (!lock.locked())
  {
    return modbus_rtu::TakeResult::Pending;
  }
  rs485::Bus *b = rs485::bus_locked(index);
  return b == nullptr ? modbus_rtu::TakeResult::Unknown : b->queue.take(ticket, out);
}

// Bounded lock; false without the bus or on a busy lock.
bool rs485_cancel(uint8_t index, uint32_t ticket)
{
  if (!rs485::s_ready.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(rs485::s_mu, pdMS_TO_TICKS(cfg::kRs485LockWaitMs));
  rs485::Bus *b = lock.locked() ? rs485::bus_locked(index) : nullptr;
  return b != nullptr && b->queue.cancel(ticket);
}

} // namespace plugins
