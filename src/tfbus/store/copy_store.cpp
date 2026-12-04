// NVS store of the type model's persistent block (copy_store.h).
#include "tfbus/store/copy_store.h"

#include <nvs.h>

#include <atomic>

#include "core/flash_writes.h"
#include "core/log.h"
#include "core/nvs_handle.h"
#include "core/psram.h"

namespace tfbus::store
{

namespace
{

constexpr const char *kTag = "tfbus";

// Slot states (SRAM atomic, plain loads and stores).
constexpr uint8_t kFree = 0;
constexpr uint8_t kPosted = 1;

// The slot (PSRAM, allocated once, never freed) and its size.
uint8_t *s_slot = nullptr;
std::size_t s_len = 0;
// NVS key of the blob (set by init(), before the task starts).
const char *s_key = kCopyKey;
std::atomic<uint8_t> s_state{kFree};
// Store figures (written by setup() and the app loop, read by the tfbus task for its snapshot).
std::atomic<bool> s_stored{false};
std::atomic<uint32_t> s_writes{0};
std::atomic<bool> s_failed{false};

// Reads the blob into the slot: found (with its length in `len`) or not; an open or read error other than "not
// found" is logged and counts as not found.
bool read_blob(std::size_t &len)
{
  core_nvs::Handle h;
  esp_err_t err = h.open(kNamespace, core_nvs::Mode::ReadOnly);
  if (err == ESP_OK)
  {
    len = s_len;
    err = nvs_get_blob(h.get(), s_key, s_slot, &len);
    h.close();
  }
  if (err == ESP_ERR_NVS_INVALID_LENGTH)
  {
    // A longer blob than the slot: found, of another size (nvs_get_blob sets `len` to the stored size then).
    return true;
  }
  if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND)
  {
    LOGW(kTag, "stored copy %s not read: %s", s_key, esp_err_to_name(err));
  }
  return err == ESP_OK;
}

// Writes the slot and commits.
esp_err_t write_blob()
{
  core_nvs::Handle h;
  esp_err_t err = h.open(kNamespace, core_nvs::Mode::ReadWrite);
  if (err != ESP_OK)
  {
    return err;
  }
  err = nvs_set_blob(h.get(), s_key, s_slot, s_len);
  if (err == ESP_OK)
  {
    err = nvs_commit(h.get());
  }
  h.close();
  if (err == ESP_OK)
  {
    flash_writes::note("tfbus_store", s_len);
  }
  return err;
}

} // namespace

// One PSRAM block for the slot and the key of its blob.
bool init(std::size_t len, const char *key)
{
  if (s_slot != nullptr)
  {
    return true;
  }
  s_key = key;
  s_slot = static_cast<uint8_t *>(psram::allocate(len, "tfbus copy", kTag));
  if (s_slot == nullptr)
  {
    LOGE(kTag, "stored copy slot alloc failed (%u B)", static_cast<unsigned>(len));
    return false;
  }
  s_len = len;
  return true;
}

// The blob, judged by status::copy_read; logged once.
status::CopyRead read()
{
  if (s_slot == nullptr)
  {
    return status::CopyRead::None;
  }
  std::size_t len = 0;
  const bool found = read_blob(len);
  const status::CopyRead r = status::copy_read(found, len, s_len);
  switch (r)
  {
  case status::CopyRead::Stored:
    LOGI(kTag, "stored copy %s read (%u B)", s_key, static_cast<unsigned>(len));
    break;
  case status::CopyRead::WrongSize:
    LOGW(kTag, "stored copy %s of another size ignored (%u B, not %u)", s_key, static_cast<unsigned>(len),
         static_cast<unsigned>(s_len));
    break;
  case status::CopyRead::None:
    LOGI(kTag, "no stored copy %s", s_key);
    break;
  }
  s_stored.store(r == status::CopyRead::Stored, std::memory_order_relaxed);
  return r;
}

// The slot.
const uint8_t *slot_bytes()
{
  return s_slot;
}

// Free: the tfbus task may fill it.
uint8_t *slot()
{
  return s_slot != nullptr && s_state.load(std::memory_order_acquire) == kFree ? s_slot : nullptr;
}

// The release store publishes the bytes written before it.
void post()
{
  s_state.store(kPosted, std::memory_order_release);
}

// One write per posted slot, then the slot is Free again.
void write_step()
{
  if (s_state.load(std::memory_order_acquire) != kPosted)
  {
    return;
  }
  const esp_err_t err = write_blob();
  s_state.store(kFree, std::memory_order_release);
  s_writes.store(s_writes.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
  s_failed.store(err != ESP_OK, std::memory_order_relaxed);
  if (err != ESP_OK)
  {
    LOGE(kTag, "stored copy %s not written: %s", s_key, esp_err_to_name(err));
    return;
  }
  s_stored.store(true, std::memory_order_relaxed);
  LOGI(kTag, "stored copy %s written (%u B)", s_key, static_cast<unsigned>(s_len));
}

// The figures; the size only while a copy is stored.
status::CopyStore state()
{
  status::CopyStore c;
  c.stored = s_stored.load(std::memory_order_relaxed);
  c.bytes = c.stored ? static_cast<uint16_t>(s_len) : 0;
  c.writes = s_writes.load(std::memory_order_relaxed);
  c.write_failed = s_failed.load(std::memory_order_relaxed);
  return c;
}

} // namespace tfbus::store
