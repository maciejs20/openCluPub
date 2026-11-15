// Purpose: asynchronous SmartPanel background manager for image decoding and color fills.
// Decodes skin JPEGs and solid color backgrounds on the App thread (Core 1, priority 1).
// Skin JPEGs are copied from the assets partition (assets::read_copy, D-47, Z-201) into a PSRAM buffer kept only
// for the decode; a missing one gives the plain colour.  A failed load is retried (bounded) and never published.
// State hand-over to the UI task (Core 1, priority 4) uses generation counters under a mutex.

#include "ui/smartpanel/background.h"
#include "smartpanel_background.h"
#include "smartpanel_skins.h"
#include "bsp/board.h"
#include "core/psram.h"
#include "core/log.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"
#include "app/app_config.h"
#include "asset_image.h"
#include "assets/assets.h"
#include "rom/tjpgd.h"
#include "cpu_stats.h"
#include <Arduino.h>
#include <cstdio>
#include <cstring>

namespace ui::smartpanel
{

namespace
{
constexpr const char *kTag = "sp_bg";
constexpr size_t kTjpgdWorkBufSize = 4096;
constexpr int kWidth = static_cast<int>(board::kLcdWidth);
constexpr int kHeight = static_cast<int>(board::kLcdHeight);

using smartpanel_background::LoadError;

// Internal state structure protected by s_mutex.
struct BgState
{
  char requested_skin[16] = {};
  bool release_requested = true;
  uint16_t *buffer = nullptr;
  void *work_buffer = nullptr;
  uint32_t request_generation = 0;
  uint32_t ready_generation = 0;
  uint32_t failed_generation = 0; // request the loader gave up on (no retry until a new request)
  bool failed = false;            // failed_generation is valid
  uint8_t attempts = 0;           // load attempts of the request being loaded
  LoadError error = LoadError::None;
};

BgState s_state;
SemaphoreHandle_t s_mutex = nullptr;
StaticSemaphore_t s_mutex_buf;

// Attempt bookkeeping of the app loop (step() only, no lock): request the attempts count for and time of the
// last failed attempt.
uint32_t s_attempt_gen = 0;
uint8_t s_attempts = 0;
uint32_t s_last_attempt_ms = 0;
// Longest JPEG copy so far [ms]: logged at debug level on a new maximum (step() only, op. 2026-11-01).
uint32_t s_copy_ms_max = 0;

// Structure to stream JPEG bytes into TJpgDec.
struct JpegStream
{
  const uint8_t *data;
  size_t size;
  size_t offset;
};

// Global pointer to destination buffer used by out_func during decode (app loop only).
uint16_t *s_decode_dest = nullptr;

// TJpgDec input function: next bytes of the JpegStream (bounds in smartpanel_background::read_stream).
UINT in_func(JDEC *decoder, BYTE *buf, UINT len)
{
  JpegStream *stream = static_cast<JpegStream *>(decoder->device);
  return static_cast<UINT>(smartpanel_background::read_stream(stream->data, stream->size, stream->offset, buf, len));
}

// TJpgDec output function. Converts RGB888 blocks to dithered RGB565 in place with clipping; 0 aborts the decode.
UINT out_func(JDEC *decoder, void *bitmap, JRECT *rect)
{
  (void)decoder;
  if (s_decode_dest == nullptr)
  {
    return 0; // abort
  }
  const uint8_t *src = static_cast<const uint8_t *>(bitmap);
  const int block_w = rect->right - rect->left + 1;
  const int block_h = rect->bottom - rect->top + 1;
  smartpanel_background::dither_block(s_decode_dest, src, rect->left, rect->top, block_w, block_h, kWidth, kWidth,
                                      kHeight);
  return 1; // Continue decompression
}

// Frees the buffers when the release request is still current and marks it done.  App loop.
void release_buffers(uint32_t req_gen)
{
  uint16_t *buf_to_free = nullptr;
  void *work_to_free = nullptr;
  {
    rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kSmartPanelBgLockWaitMs));
    if (lock.locked() && s_state.release_requested)
    {
      buf_to_free = s_state.buffer;
      work_to_free = s_state.work_buffer;
      s_state.buffer = nullptr;
      s_state.work_buffer = nullptr;
      s_state.ready_generation = req_gen;
      s_state.attempts = 0;
      s_state.error = LoadError::None;
      s_state.failed = false;
    }
  }
  if (buf_to_free != nullptr)
  {
    LOGI(kTag, "freeing background buffer in PSRAM (free before: %zu)", psram::sizes().free);
    psram::release(buf_to_free);
    LOGI(kTag, "background buffer freed (free after: %zu)", psram::sizes().free);
  }
  if (work_to_free != nullptr)
  {
    psram::release(work_to_free);
  }
}

// Allocates the background and decoder work buffers and publishes them under the lock (bounded retries with a
// watchdog feed).  true with `buf`/`work_buf` set; false (logged, nothing kept) otherwise.  App loop.
bool allocate_buffers(uint16_t *&buf, void *&work_buf)
{
  const size_t buf_bytes = static_cast<size_t>(board::kLcdWidth) * board::kLcdHeight * sizeof(uint16_t);
  LOGI(kTag, "allocating %zu byte background buffer in PSRAM (free before: %zu)", buf_bytes, psram::sizes().free);
  buf = static_cast<uint16_t *>(psram::allocate(buf_bytes, "sp_bg_buf", kTag));
  if (buf == nullptr)
  {
    LOGE(kTag, "failed to allocate background buffer in PSRAM");
    return false;
  }
  work_buf = psram::allocate(kTjpgdWorkBufSize, "tjpgd_work", kTag);
  if (work_buf == nullptr)
  {
    LOGE(kTag, "failed to allocate TJpgDec work buffer");
    psram::release(buf);
    buf = nullptr;
    return false;
  }
  // Each retry takes up to kSmartPanelBgLockWaitMs + delay, well under the watchdog interval.
  for (int retry = 0; retry < cfg::kSmartPanelBgPublishRetries; ++retry)
  {
    supervisor::feed(supervisor::Task::App);
    rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kSmartPanelBgLockWaitMs));
    if (lock.locked())
    {
      s_state.buffer = buf;
      s_state.work_buffer = work_buf;
      return true;
    }
    vTaskDelay(pdMS_TO_TICKS(cfg::kSmartPanelBgPublishRetryMs));
  }
  LOGE(kTag, "failed to publish background buffer: lock timeout");
  psram::release(buf);
  psram::release(work_buf);
  buf = nullptr;
  work_buf = nullptr;
  return false;
}

// Decodes the JPEG copy `jpeg` (`size` bytes) of skin `id` into `buf`; DecodeFailed (logged) when TJpgDec refuses it
// or the size is not the screen size.  App loop.
LoadError decode(const char *id, const uint8_t *jpeg, size_t size, uint16_t *buf, void *work_buf)
{
  const uint32_t start_ms = millis();
  JpegStream stream{jpeg, size, 0};
  JDEC jdec;
  JRESULT rc = jd_prepare(&jdec, in_func, work_buf, kTjpgdWorkBufSize, &stream);
  if (rc != JDR_OK)
  {
    LOGE(kTag, "TJpgDec prepare failed: %d", rc);
    return LoadError::DecodeFailed;
  }
  if (jdec.width != board::kLcdWidth || jdec.height != board::kLcdHeight)
  {
    LOGE(kTag, "TJpgDec image size mismatch: %u x %u (expected %u x %u)", jdec.width, jdec.height,
         static_cast<unsigned>(board::kLcdWidth), static_cast<unsigned>(board::kLcdHeight));
    return LoadError::DecodeFailed;
  }
  s_decode_dest = buf;
  rc = jd_decomp(&jdec, out_func, 0);
  s_decode_dest = nullptr;
  if (rc != JDR_OK)
  {
    LOGE(kTag, "TJpgDec decompress failed: %d", rc);
    return LoadError::DecodeFailed;
  }
  LOGI(kTag, "skin %s decoded in %u ms (%u x %u, free PSRAM after: %zu)", id,
       static_cast<unsigned>(millis() - start_ms), jdec.width, jdec.height, psram::sizes().free);
  return LoadError::None;
}

// One load attempt of an image skin: copies the JPEG `entry` (`size` bytes) through the flash driver into a
// temporary PSRAM buffer, checks its CRC and decodes it into `buf`.  Returns the cause of a failure.  App loop.
LoadError load_image(const smartpanel_skins::SkinSpec *spec, const char *entry, size_t size, uint16_t *buf,
                     void *work_buf)
{
  LOGI(kTag, "decoding skin %s (%zu bytes JPEG, free PSRAM before: %zu)", spec->id, size, psram::sizes().free);
  uint8_t *copy = static_cast<uint8_t *>(psram::allocate(size, "sp_bg_jpeg", kTag));
  if (copy == nullptr)
  {
    LOGE(kTag, "no PSRAM for the %zu byte JPEG copy", size);
    return LoadError::NoMemory;
  }
  const uint32_t copy_start = millis();
  const bool copied = assets::read_copy(entry, copy, size);
  const uint32_t copy_ms = millis() - copy_start;
  if (cpustats::note_max(s_copy_ms_max, copy_ms))
  {
    LOGD(kTag, "JPEG copy: new max %u ms", static_cast<unsigned>(copy_ms));
  }
  const LoadError err = copied ? decode(spec->id, copy, size, buf, work_buf) : LoadError::ReadFailed;
  psram::release(copy);
  return err;
}

// Fills `buf` with the plain colour of `spec` (plain skin or skin image missing from the assets partition).
void fill_plain(const smartpanel_skins::SkinSpec *spec, uint16_t *buf)
{
  smartpanel_background::fill_solid_color(buf, spec->bg_color, kWidth, kHeight);
}

// Stores the result of an attempt for request `req_gen` under the lock: ready, retry later or given up.
void finish_attempt(uint32_t req_gen, const char *skin, LoadError err)
{
  ++s_attempts;
  const smartpanel_background::AfterAttempt next =
      smartpanel_background::after_attempt(err == LoadError::None, s_attempts, cfg::kSmartPanelBgLoadAttempts);
  if (next == smartpanel_background::AfterAttempt::Retry)
  {
    s_last_attempt_ms = millis();
    LOGW(kTag, "skin %s: load attempt %u of %u failed (%s), retry in %u ms", skin, static_cast<unsigned>(s_attempts),
         static_cast<unsigned>(cfg::kSmartPanelBgLoadAttempts), smartpanel_background::load_error_code(err),
         static_cast<unsigned>(cfg::kSmartPanelBgRetryDelayMs));
  }
  else if (next == smartpanel_background::AfterAttempt::GiveUp)
  {
    LOGE(kTag, "skin %s: not loaded after %u attempts (%s), background not shown", skin,
         static_cast<unsigned>(s_attempts), smartpanel_background::load_error_code(err));
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kSmartPanelBgLockWaitMs));
  if (!lock.locked() || s_state.request_generation != req_gen)
  {
    // A newer request (or a busy lock) wins: the next step() starts over for the current request.
    return;
  }
  s_state.attempts = s_attempts;
  if (next == smartpanel_background::AfterAttempt::Ready)
  {
    s_state.ready_generation = req_gen;
    s_state.error = LoadError::None;
    return;
  }
  s_state.error = err;
  if (next == smartpanel_background::AfterAttempt::GiveUp)
  {
    s_state.failed_generation = req_gen;
    s_state.failed = true;
  }
}

} // namespace

// Initializes the background manager state and RTOS synchronization mutex.
void init()
{
  if (s_mutex == nullptr)
  {
    s_mutex = xSemaphoreCreateMutexStatic(&s_mutex_buf);
  }
  s_state = BgState{};
  s_decode_dest = nullptr;
}

// Requests allocation and decoding/fill for the specified skin.
void request_skin(const char *skin_id)
{
  if (s_mutex == nullptr)
  {
    return;
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kSmartPanelBgLockWaitMs));
  if (!lock.locked())
  {
    LOGW(kTag, "request_skin lock timeout");
    return;
  }

  if (skin_id == nullptr || *skin_id == '\0')
  {
    if (!s_state.release_requested || s_state.buffer != nullptr)
    {
      s_state.release_requested = true;
      s_state.requested_skin[0] = '\0';
      s_state.request_generation++;
    }
  }
  else
  {
    if (s_state.release_requested || std::strcmp(s_state.requested_skin, skin_id) != 0)
    {
      s_state.release_requested = false;
      std::strncpy(s_state.requested_skin, skin_id, sizeof(s_state.requested_skin) - 1);
      s_state.requested_skin[sizeof(s_state.requested_skin) - 1] = '\0';
      s_state.request_generation++;
      // A new request starts with no attempts and no error.
      s_state.attempts = 0;
      s_state.error = LoadError::None;
      s_state.failed = false;
    }
  }
}

// Reads the buffer and generations under the lock; false (outputs cleared) without init or on lock timeout.
bool get_ready_buffer(uint16_t *&buf, uint32_t &ready_gen, uint32_t &req_gen)
{
  buf = nullptr;
  ready_gen = 0;
  req_gen = 0;
  if (s_mutex == nullptr)
  {
    return false;
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kSmartPanelBgLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  ready_gen = s_state.ready_generation;
  req_gen = s_state.request_generation;
  buf = s_state.buffer;
  return true;
}

// Copy of the load state for the dashboard; default without init or on lock timeout.
Status status()
{
  Status st;
  if (s_mutex == nullptr)
  {
    return st;
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kSmartPanelBgLockWaitMs));
  if (!lock.locked())
  {
    return st;
  }
  std::memcpy(st.skin, s_state.requested_skin, sizeof(st.skin));
  st.ready = !s_state.release_requested && s_state.ready_generation == s_state.request_generation;
  st.failed = s_state.failed && s_state.failed_generation == s_state.request_generation;
  st.attempts = s_state.attempts;
  st.error = smartpanel_background::load_error_code(s_state.error);
  return st;
}

// Executes pending background operations (allocations, frees, solid fills, JPEG decoding); an image load is
// retried after cfg::kSmartPanelBgRetryDelayMs and given up after cfg::kSmartPanelBgLoadAttempts attempts.
void step()
{
  if (s_mutex == nullptr)
  {
    return;
  }

  char current_skin[16] = {};
  bool release_req = false;
  uint32_t req_gen = 0;
  uint16_t *buf = nullptr;
  void *work_buf = nullptr;
  {
    rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kSmartPanelBgLockWaitMs));
    if (!lock.locked())
    {
      return;
    }
    if (s_state.ready_generation == s_state.request_generation ||
        (s_state.failed && s_state.failed_generation == s_state.request_generation))
    {
      return; // up to date, or given up until the next request
    }
    std::memcpy(current_skin, s_state.requested_skin, sizeof(current_skin));
    release_req = s_state.release_requested;
    req_gen = s_state.request_generation;
    buf = s_state.buffer;
    work_buf = s_state.work_buffer;
  }

  if (release_req)
  {
    release_buffers(req_gen);
    return;
  }

  // Attempts are counted per request; a retry waits for the delay after the failed attempt.
  if (req_gen != s_attempt_gen)
  {
    s_attempt_gen = req_gen;
    s_attempts = 0;
  }
  else if (s_attempts > 0 &&
           !smartpanel_background::retry_due(millis(), s_last_attempt_ms, cfg::kSmartPanelBgRetryDelayMs))
  {
    return;
  }

  if (buf == nullptr && !allocate_buffers(buf, work_buf))
  {
    finish_attempt(req_gen, current_skin, LoadError::NoMemory);
    return;
  }

  const smartpanel_skins::SkinSpec *spec = smartpanel_skins::skin_for_id(current_skin);
  supervisor::mark(supervisor::Task::App, supervisor::Stage::UiBackground);
  LoadError err = LoadError::None;
  if (spec->image_id == nullptr)
  {
    LOGI(kTag, "rendering plain skin %s (color: 0x%06x)", spec->id, static_cast<unsigned>(spec->bg_color));
    fill_plain(spec, buf);
  }
  else
  {
    // Skin JPEGs are entries "skin/<image_id>" of the assets partition (D-47); without one the plain colour.
    char entry[asset_image::kNameBytes];
    std::snprintf(entry, sizeof entry, "skin/%s", spec->image_id);
    std::size_t jpeg_size = 0;
    if (!assets::entry_size(entry, jpeg_size))
    {
      LOGE(kTag, "skin image %s not in the assets partition: plain colour", entry);
      fill_plain(spec, buf);
    }
    else
    {
      err = load_image(spec, entry, jpeg_size, buf, work_buf);
    }
  }
  supervisor::mark(supervisor::Task::App, supervisor::Stage::Idle);
  finish_attempt(req_gen, current_skin, err);
}

} // namespace ui::smartpanel
