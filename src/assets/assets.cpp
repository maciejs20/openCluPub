// Asset partition (assets.h): finds the "assets" partition, maps it with esp_partition_mmap (the data stays in
// flash), checks the image with lib/assets/asset_image, registers the hi-res fonts and keeps the result for the
// dashboard, the memory page and the skin decoder.  The reader gate and the release / re-open around an upload over
// the web (update/image_state.h, Z-188) live here too, because they change the same mapping and state.

#include "assets/assets.h"

#include <esp_err.h>
#include <esp_partition.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <cstring>

#include "copy_bounded.h"
#include "app/app_config.h"
#include "assets/assets_status.h"
#include "assets/smartpanel/hires_fonts.h"
#include "assets/update/image_state.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"
#include "reader_gate.h"

namespace assets
{
namespace
{

constexpr const char *kTag = "assets";
// Name prefix of the skin entries ("skin/<id>").
constexpr const char kSkinPrefix[] = "skin/";
// Bits of the bad-entry mask (one per entry, asset_image::kMaxEntries entries at most).
static_assert(asset_image::kMaxEntries <= 32, "bad-entry mask is 32 bits");

// Result copy for status(): written by init() (setup, before any reader) and by the upload (httpd task) under
// s_status_lock; read under the lock.
Status s_status;
SemaphoreHandle_t s_status_lock = nullptr;
// Mapping, accepted header and bad-entry mask: read only by readers admitted through s_gate (or by the code that
// opens the image while no reader is admitted); changed only by init() and by the upload while the gate is closed
// and empty.
const std::uint8_t *s_base = nullptr;
asset_image::Header s_header;
std::uint32_t s_bad_mask = 0;
bool s_usable = false;
esp_partition_mmap_handle_t s_handle = 0;
bool s_mapped = false;
const esp_partition_t *s_partition = nullptr; // the "assets" partition of the table (also when its image is refused)
// Readers of the mapped data against the upload (Z-188).  Static in internal RAM (atomics with read-modify-write).
asset_image::ReaderGate s_gate;
// Images put into use since start (generation()).
std::atomic<std::uint32_t> s_generation{0};

// Copies `name` as the first bad entry of `st` when none is recorded yet.
void note_bad(Status &st, const char *name)
{
  if (st.first_bad[0] == '\0')
  {
    core_text::copy_bounded(st.first_bad, name, sizeof st.first_bad - 1);
  }
}

// Writes `st` as the result copy under the lock; a lock timeout keeps the previous copy and is logged.
void publish(const Status &st)
{
  const rtos::MutexLock lock(s_status_lock, pdMS_TO_TICKS(cfg::kAssetsLockWaitMs));
  if (!lock.locked())
  {
    LOGE(kTag, "status lock timeout: result not published");
    return;
  }
  s_status = st;
}

// Maps the whole partition `p` for data reads; false (logged) when the mapping fails.
bool map_partition(const esp_partition_t *p)
{
  const void *ptr = nullptr;
  const esp_err_t err = esp_partition_mmap(p, 0, p->size, ESP_PARTITION_MMAP_DATA, &ptr, &s_handle);
  if (err != ESP_OK)
  {
    LOGE(kTag, "mmap of partition %s failed (%s)", p->label, esp_err_to_name(err));
    return false;
  }
  s_base = static_cast<const std::uint8_t *>(ptr);
  s_mapped = true;
  return true;
}

// Releases the mapping (no MMU pages kept for an image that is not in use).
void unmap_partition()
{
  if (s_mapped)
  {
    esp_partition_munmap(s_handle);
    s_mapped = false;
  }
  s_base = nullptr;
}

// Watchdog step of a long open: the setup checkpoint at start, the request watchdog during an upload.
void checkpoint(supervisor::WdtRequestGuard *wdt)
{
  if (wdt != nullptr)
  {
    wdt->feed();
  }
  else
  {
    supervisor::setup_checkpoint();
  }
}

// Checks the CRC of every entry of the accepted image (one watchdog step per entry: about 1 MB is read through the
// cache); a bad entry is logged, marked unusable and counted in `st`.  Sums the data bytes and the skins.
void check_entries(Status &st, supervisor::WdtRequestGuard *wdt)
{
  for (std::size_t i = 0; i < s_header.count; ++i)
  {
    asset_image::Entry e;
    asset_image::entry_at(s_base, s_header, i, e);
    checkpoint(wdt);
    st.data_bytes += e.size;
    if (asset_image::verify_entry(s_base, e) != asset_image::Error::None)
    {
      s_bad_mask |= 1u << i;
      ++st.bad_entries;
      note_bad(st, e.name);
      LOGE(kTag, "entry %s: CRC mismatch, not used", e.name);
      continue;
    }
    if (std::strncmp(e.name, kSkinPrefix, sizeof kSkinPrefix - 1) == 0)
    {
      ++st.skins;
    }
  }
}

// Logs the result `st` once: one info line when everything is in use, one error line otherwise.
void log_result(const Status &st)
{
  const char *state = asset_image::state_code(st.state);
  if (st.state == asset_image::State::Ok)
  {
    LOGI(kTag, "partition at 0x%x: %u of %u B, %u entries, %u fonts, %u skins, checksum %08x",
         static_cast<unsigned>(st.partition_offset), static_cast<unsigned>(st.image_bytes),
         static_cast<unsigned>(st.partition_size), static_cast<unsigned>(st.entries),
         static_cast<unsigned>(st.fonts_ready), static_cast<unsigned>(st.skins), static_cast<unsigned>(st.checksum));
    return;
  }
  LOGE(kTag, "%s (image: %s, version %u, expected %u; bad entries %u, first %s): fonts %u of 3, skins %u - "
             "upload bin/assets.bin (web page or USB)",
       state, asset_image::error_code(st.error), static_cast<unsigned>(st.version),
       static_cast<unsigned>(asset_image::kVersion), static_cast<unsigned>(st.bad_entries),
       st.first_bad[0] != '\0' ? st.first_bad : "-", static_cast<unsigned>(st.fonts_ready),
       static_cast<unsigned>(st.skins));
}

// Opens the image of the partition `p` (may be null): map, parse, entry CRCs, fonts; the first failing step decides
// the state (decide()).  A refused image is unmapped again.  Fills `st` and the module mapping state; true when the
// image is usable.  Runs only while no reader is admitted (setup, or an upload with the gate closed and empty).
bool open_image(const esp_partition_t *p, Status &st, supervisor::WdtRequestGuard *wdt)
{
  st = Status{};
  s_bad_mask = 0;
  s_usable = false;
  s_header = asset_image::Header{};
  bool mapped = false;
  if (p == nullptr)
  {
    LOGE(kTag, "no partition \"%s\" in the partition table", kPartitionLabel);
  }
  else
  {
    st.partition_offset = p->address;
    st.partition_size = p->size;
    mapped = map_partition(p);
  }
  if (mapped)
  {
    st.error = asset_image::parse(s_base, st.partition_size, s_header);
    st.version = s_header.version;
    s_usable = st.error == asset_image::Error::None;
  }
  if (s_usable)
  {
    st.image_bytes = s_header.image_bytes;
    st.entries = s_header.count;
    st.checksum = s_header.table_crc;
    check_entries(st, wdt);
    // The hi-res fonts serve only the SmartPanel screen (rule G3: no link reference on a board without it).  After
    // an upload (wdt set) a damaged image is refused and unmapped, so none of its fonts may be handed out; at start
    // the good entries of a damaged image stay in use.
    const bool fonts_allowed = wdt == nullptr || st.bad_entries == 0;
    if constexpr (board::kFeatures.smartpanel)
    {
      if (fonts_allowed)
      {
        st.fonts_ready = static_cast<std::uint8_t>(register_hires_fonts(st.first_bad));
      }
    }
    else
    {
      (void)fonts_allowed;
    }
  }
  else if (mapped)
  {
    unmap_partition();
  }
  // The hi-res fonts are required only where the SmartPanel screen uses them; without it none is registered and
  // a missing font is not a fault (the dashboard would otherwise warn about missing fonts).
  st.state = asset_image::decide(p != nullptr, mapped, st.error, st.bad_entries, st.fonts_ready,
                                 asset_image::fonts_expected(board::kFeatures.smartpanel, kHiResFontSizes));
  log_result(st);
  return s_usable;
}

// Table lookup by name: true with `e` filled for a usable entry; false when the image is not usable, the entry
// is missing or failed its CRC.  The caller is an admitted reader or the code that opens the image.
bool find_entry(const char *name, asset_image::Entry &e)
{
  if (!s_usable || name == nullptr)
  {
    return false;
  }
  for (std::size_t i = 0; i < s_header.count; ++i)
  {
    asset_image::entry_at(s_base, s_header, i, e);
    if (std::strncmp(e.name, name, sizeof e.name) != 0)
    {
      continue;
    }
    return (s_bad_mask & (1u << i)) == 0;
  }
  return false;
}

// Puts the opened image back into use after a release that found readers still inside: fonts again, gate open.
void restore_in_use()
{
  if constexpr (board::kFeatures.smartpanel)
  {
    char first_bad[asset_image::kNameBytes] = {};
    register_hires_fonts(first_bad);
  }
  s_gate.open();
}

} // namespace

// Enters the reader gate (counted also when refused).
ReadGuard::ReadGuard() : admitted_(s_gate.enter())
{
}

// Leaves the reader gate.
ReadGuard::~ReadGuard()
{
  s_gate.leave();
}

// Creates the result lock, opens the image and opens the reader gate for an accepted one.  Setup only, once.
void init()
{
  if (s_status_lock != nullptr)
  {
    return;
  }
  s_status_lock = xSemaphoreCreateMutex();
  if (s_status_lock == nullptr)
  {
    LOGE(kTag, "no memory for the status lock");
  }
  s_partition = partition();
  Status st;
  if (open_image(s_partition, st, nullptr))
  {
    s_generation.fetch_add(1);
    s_gate.open();
  }
  // No reader runs yet: the copy is written directly when the lock could not be created.
  if (s_status_lock == nullptr)
  {
    s_status = st;
    return;
  }
  publish(st);
}

// Copy of the result under the lock; a lock timeout gives the "not_checked" default (logged).
Status status()
{
  const rtos::MutexLock lock(s_status_lock, pdMS_TO_TICKS(cfg::kAssetsLockWaitMs));
  if (!lock.locked())
  {
    if (s_status_lock != nullptr)
    {
      LOGW(kTag, "status lock timeout");
    }
    return s_status_lock == nullptr ? s_status : Status{};
  }
  return s_status;
}

// See assets/assets.h.
FaultView fault_view()
{
  const Status a = status();
  FaultView v;
  v.ok = a.state == asset_image::State::Ok;
  v.unchecked = a.state == asset_image::State::NotChecked;
  v.updating = a.state == asset_image::State::Updating;
  return v;
}

// Lookup in the accepted image; an entry that failed its CRC is not handed out.
bool find(const char *name, const std::uint8_t *&data, std::size_t &size)
{
  data = nullptr;
  size = 0;
  asset_image::Entry e;
  if (!find_entry(name, e))
  {
    return false;
  }
  data = s_base + e.offset;
  size = e.size;
  return true;
}

// Table lookup as an admitted reader; no pointer into the mapping leaves the gate.
bool entry_size(const char *name, std::size_t &size)
{
  size = 0;
  const ReadGuard guard;
  asset_image::Entry e;
  if (!guard.admitted() || !find_entry(name, e))
  {
    return false;
  }
  size = e.size;
  return true;
}

// Counter read.
std::uint32_t generation()
{
  return s_generation.load();
}

// Flash-driver read of the entry (not through the mapping) and CRC check of the copy, as an admitted reader (the
// table is read through the mapping).
bool read_copy(const char *name, std::uint8_t *dest, std::size_t size)
{
  const ReadGuard guard;
  asset_image::Entry e;
  if (dest == nullptr || !guard.admitted() || !find_entry(name, e) || e.size != size || s_partition == nullptr)
  {
    LOGE(kTag, "entry %s: no usable entry of %u B to copy", name != nullptr ? name : "-",
         static_cast<unsigned>(size));
    return false;
  }
  const esp_err_t err = esp_partition_read(s_partition, e.offset, dest, e.size);
  if (err != ESP_OK)
  {
    LOGE(kTag, "entry %s: flash read failed (%s)", name, esp_err_to_name(err));
    return false;
  }
  const std::uint32_t crc = asset_image::crc32(dest, e.size);
  if (crc != e.crc32)
  {
    LOGE(kTag, "entry %s: copy CRC 0x%08x, expected 0x%08x", name, static_cast<unsigned>(crc),
         static_cast<unsigned>(e.crc32));
    return false;
  }
  return true;
}

// Partition lookup by label and subtype.
const esp_partition_t *partition()
{
  return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(kPartitionSubtype),
                                  kPartitionLabel);
}

// Fonts first, then the gate, then the wait for every counted reader: a reader that enters after the wait sees the
// gate closed and no mapped font (assets.h).
bool release_for_update(supervisor::WdtRequestGuard &wdt)
{
  const bool was_open = !s_gate.closed();
  if constexpr (board::kFeatures.smartpanel)
  {
    clear_hires_fonts();
  }
  s_gate.close();
  // Bounded wait for the readers inside (an OLED render, a skin copy) with the request watchdog fed.
  const TickType_t start = xTaskGetTickCount();
  while (!s_gate.idle())
  {
    if (xTaskGetTickCount() - start >= pdMS_TO_TICKS(cfg::kAssetsReaderWaitMs))
    {
      LOGE(kTag, "readers still inside after %u ms: upload refused", static_cast<unsigned>(cfg::kAssetsReaderWaitMs));
      if (was_open)
      {
        restore_in_use();
      }
      return false;
    }
    vTaskDelay(pdMS_TO_TICKS(cfg::kAssetsReaderPollMs));
    wdt.feed();
  }
  unmap_partition();
  s_usable = false;
  // The upload is the only writer after setup, so its own read needs no lock (a timeout must not lose the copy).
  Status st = s_status;
  st.state = asset_image::State::Updating;
  st.fonts_ready = 0;
  st.skins = 0;
  publish(st);
  LOGI(kTag, "partition released for an upload");
  return true;
}

// The same steps as the start check; only an accepted image opens the gate.
asset_image::State reopen_after_update(supervisor::WdtRequestGuard &wdt, asset_image::Error &error)
{
  Status st;
  open_image(s_partition, st, &wdt);
  error = st.error;
  if (error == asset_image::Error::None && st.bad_entries > 0)
  {
    error = asset_image::Error::BadEntryCrc;
  }
  if (!asset_image::upload_accepted(st.state))
  {
    // A damaged image keeps its mapping after open_image() (no font of it was registered); nothing may be used.
    unmap_partition();
    s_usable = false;
    publish(st);
    return st.state;
  }
  publish(st);
  s_generation.fetch_add(1);
  s_gate.open();
  return st.state;
}

// The header sector is erased: the partition holds no image until the next upload or USB flash.
void mark_invalid(asset_image::Error error)
{
  Status st = s_status; // the upload is the only writer: no lock for its own read
  st.state = asset_image::State::Invalid;
  st.error = error;
  st.image_bytes = 0;
  st.data_bytes = 0;
  st.entries = 0;
  st.bad_entries = 0;
  st.fonts_ready = 0;
  st.skins = 0;
  st.checksum = 0;
  publish(st);
}

} // namespace assets
