// Thermometer correction of the 1-Wire plugin (operator 2026-10-19, docs/odstepstwa.md; logic in
// lib/plugins/onewire_model sensor_calibration.h): follows the settings switch ow_calibration and the saves of
// /plugins/onewire-cal.json.  While the switch is on, the table (PSRAM, the board's sensor limit of entries, about
// 20 B each) is in memory and the plugin applies it (onewire_plugin.cpp); while off, nothing is allocated and the
// readings pass through unchanged.  The file is read here, by the cluio task, like the MQTT channel file; it is
// written by the cluplug task through write_file() from the HTTP handler.
//
// Thread safety: s_table and s_count are written only by the cluio task, under s_mu (bounded wait), and read by it
// without the lock; the HTTP handlers copy entries under s_mu.  The flags and the status counters are std::atomic
// (internal RAM), like the change gate s_gate (change_gate.h); s_gen is cluio-only.

#include "plugins/onewire/onewire_plugin.h"

#include <ArduinoJson.h>
#include <LittleFS.h>

#include <atomic>
#include <new>
#include <type_traits>

#include "app/app_config.h"
#include "bsp/board.h"
#include "change_gate.h"
#include "core/config_store.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"

namespace plugins
{
namespace
{

namespace ow = onewire_model;

constexpr const char *kTag = "onewire";

// The table holds one entry per sensor the board allows.
// The limit is a uint8_t field of the board spec, so only the lower bound needs a check.
static_assert(std::is_same_v<decltype(board::kLimits.sensors), uint8_t>, "sensor limit is not a uint8_t");
static_assert(board::kLimits.sensors >= 1, "sensor limit below 1");
constexpr uint8_t kCap = board::kLimits.sensors;
// A full table written by the firmware must fit the plugin file writer.
static_assert(ow::cal_text_max(kCap) <= cfg::kCluPlugWriteMaxBytes, "calibration file above the file writer limit");
static_assert(std::is_trivially_destructible_v<ow::CalEntry>, "table freed without destructor calls");

ow::CalEntry *s_table = nullptr;
uint8_t s_count = 0;
StaticSemaphore_t s_mu_buf;
SemaphoreHandle_t s_mu = nullptr;
// A settings change or a save waits for the cluio task; pending at start so the first step reads the switch.  It
// stays pending until the new table is in use (Z-767).
ow::ChangeGate s_gate;
std::atomic<bool> s_enabled{false};
std::atomic<bool> s_active{false};
std::atomic<bool> s_no_memory{false};
std::atomic<uint8_t> s_file{static_cast<uint8_t>(BoardConfigState::Missing)};
std::atomic<uint8_t> s_view_count{0};
std::atomic<uint8_t> s_view_applied{0};
// Changes with every table change; the sensors keep their coefficients until it moves (cluio task only).  Starts at
// 1 so a sensor entry with 0 looks its coefficients up once.
uint32_t s_gen = 1;

// Settings listener: only notes the change (config_store.h).
void on_settings(uint32_t changed)
{
  if ((changed & config_store::kChangedOneWire) != 0)
  {
    s_gate.note();
  }
}

// The switch of the settings, read without a Settings copy on the cluio stack.
bool setting_on()
{
  return config_store::flag(&settings::Settings::ow_calibration);
}

// Reads and parses the file into `out` (kCap entries); `count` = entries taken (0 unless Loaded).
BoardConfigState read_file(ow::CalEntry *out, uint8_t &count)
{
  count = 0;
  if (!core_fs::is_mounted())
  {
    return BoardConfigState::NoFiles;
  }
  if (!core_fs::present(kOneWireCalPath))
  {
    return BoardConfigState::Missing;
  }
  File file = LittleFS.open(kOneWireCalPath, "r");
  if (!file)
  {
    LOGE(kTag, "%s: open failed", kOneWireCalPath);
    return BoardConfigState::ReadError;
  }
  JsonDocument doc(psram::json());
  const DeserializationError err = deserializeJson(doc, file);
  file.close();
  if (err == DeserializationError::NoMemory)
  {
    LOGE(kTag, "%s: no memory to parse", kOneWireCalPath);
    return BoardConfigState::ReadError;
  }
  if (err)
  {
    LOGW(kTag, "%s: not JSON (%s), no correction", kOneWireCalPath, err.c_str());
    return BoardConfigState::Invalid;
  }
  const ow::CalResult r = ow::parse_calibration(doc.as<JsonVariantConst>(), out, kCap, count);
  if (r.error != ow::CalError::Ok)
  {
    LOGW(kTag, "%s: invalid (error %u, entry %u), no correction", kOneWireCalPath, static_cast<unsigned>(r.error),
         static_cast<unsigned>(r.index));
    count = 0;
    return BoardConfigState::Invalid;
  }
  return BoardConfigState::Loaded;
}

// Entries of `t` that are switched on.
uint8_t applied_of(const ow::CalEntry *t, uint8_t n)
{
  uint8_t k = 0;
  for (uint8_t i = 0; t != nullptr && i < n; ++i)
  {
    k = static_cast<uint8_t>(k + (t[i].enabled ? 1 : 0));
  }
  return k;
}

// Publishes table `t` of `n` entries (nullptr = off) under s_mu and frees the previous one outside the lock.  false
// when the lock stays busy (the caller retries in the next loop).
bool swap_table(ow::CalEntry *t, uint8_t n)
{
  ow::CalEntry *old = nullptr;
  {
    rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kOneWireViewLockWaitMs));
    if (!lock.locked())
    {
      return false;
    }
    old = s_table;
    s_table = t;
    s_count = n;
  }
  psram::release(old);
  s_view_count.store(n, std::memory_order_release);
  s_view_applied.store(applied_of(t, n), std::memory_order_release);
  s_active.store(t != nullptr, std::memory_order_release);
  ++s_gen;
  return true;
}

// Switch on, or a save while on: a fresh table read from the file replaces the old one.  Without memory the old
// table (if any) stays and the error is logged once per episode; the next settings change or save tries again.
// Returns false only when the table lock was busy (the next step retries), true when the change is handled.
bool load_table()
{
  void *mem = psram::allocate(sizeof(ow::CalEntry) * kCap, "onewire calibration", kTag);
  if (mem == nullptr)
  {
    if (!s_no_memory.exchange(true, std::memory_order_acq_rel))
    {
      LOGE(kTag, "calibration table alloc failed (%u B): readings uncorrected",
           static_cast<unsigned>(sizeof(ow::CalEntry) * kCap));
    }
    return true;
  }
  s_no_memory.store(false, std::memory_order_release);
  ow::CalEntry *t = static_cast<ow::CalEntry *>(mem);
  for (uint8_t i = 0; i < kCap; ++i)
  {
    new (&t[i]) ow::CalEntry{};
  }
  uint8_t n = 0;
  const BoardConfigState state = read_file(t, n);
  if (!swap_table(t, n))
  {
    psram::release(t);
    return false;
  }
  s_file.store(static_cast<uint8_t>(state), std::memory_order_release);
  LOGI(kTag, "calibration on: %s, %u entr(ies), %u applied", board_config_state_name(state), static_cast<unsigned>(n),
       static_cast<unsigned>(s_view_applied.load(std::memory_order_acquire)));
  return true;
}

// Switch off: the table is freed (nothing when it was already off).  Returns false only when the table lock was busy
// (the next step retries).
bool drop_table()
{
  s_no_memory.store(false, std::memory_order_release);
  if (s_table == nullptr)
  {
    return true;
  }
  if (!swap_table(nullptr, 0))
  {
    return false;
  }
  LOGI(kTag, "calibration off, table freed");
  return true;
}

} // namespace

namespace onewire
{

// The table mutex and the settings listener.
void cal_init()
{
  s_mu = xSemaphoreCreateMutexStatic(&s_mu_buf);
  if (!config_store::add_listener(on_settings))
  {
    LOGE(kTag, "settings listener not registered: the correction switch applies after a restart");
  }
}

// Acts on a waiting settings change or save: the switch decides between a fresh table and none.  The change counts
// as applied (pending false) only after the table is in use; a busy lock leaves it pending for the next step.
void cal_step()
{
  uint32_t ticket = 0;
  if (!s_gate.begin(ticket))
  {
    return;
  }
  supervisor::mark(supervisor::Task::CluIo, supervisor::Stage::CluIoOneWire);
  const bool on = setting_on();
  s_enabled.store(on, std::memory_order_release);
  const bool done = on ? load_table() : drop_table();
  if (done)
  {
    s_gate.finish(ticket);
  }
}

// The counter of swap_table().
uint32_t cal_generation()
{
  return s_gen;
}

// Lookup without the lock: only this task writes the table.
onewire_model::Coeff cal_coeff(const onewire_model::Rom &rom)
{
  return ow::cal_lookup(s_table, s_count, rom);
}

} // namespace onewire

// --- Public API (plugins.h) ---

// Copies of the atomics; the file state only means something while the table is active.
OneWireCalStatus onewire_cal_status()
{
  OneWireCalStatus st;
  st.enabled = s_enabled.load(std::memory_order_acquire);
  st.active = s_active.load(std::memory_order_acquire);
  st.pending = s_gate.pending();
  st.no_memory = s_no_memory.load(std::memory_order_acquire);
  st.file = static_cast<BoardConfigState>(s_file.load(std::memory_order_acquire));
  st.count = s_view_count.load(std::memory_order_acquire);
  st.applied = s_view_applied.load(std::memory_order_acquire);
  st.max = kCap;
  return st;
}

// Copy under the mutex.
bool onewire_cal_entry_at(size_t index, onewire_model::CalEntry &out)
{
  if (s_mu == nullptr)
  {
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kOneWireViewLockWaitMs));
  if (!lock.locked() || s_table == nullptr || index >= s_count)
  {
    return false;
  }
  out = s_table[index];
  return true;
}

// The cluio task reads the file again (cal_step).
void note_onewire_cal_saved()
{
  s_gate.note();
}

} // namespace plugins
