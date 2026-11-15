// Screen image routes of the web API (docs/api.md, docs/architektura.md "Obraz ekranu") and the "display" object
// of /api/status (fill_display_status, api_screen.h); built only on a board with a display:
// POST /api/screen/wake - wakes a sleeping screen like a touch and waits for its first new frame (0.1.267).
// POST /api/screen/touch - login required: a touch gesture drawn on the preview (0.1.277), checked by
// lib/ui/touch_replay and handed to the ui task, which replays it like the real touch controller.
// GET /api/screen - wakes a sleeping screen the same way (operator decision 2026-10-13, variant B), then
// the frame the panel shows now at half size (400 x 240, 2 x 2 mean, Z-160), as the
// 16-byte header of lib/ui/screen_capture and the pixels packed with its lossless run-length code; the
// browser unpacks them, scales the image up and makes a PNG.
// The page asks when the user presses a button and every 30 s while the SmartPanel tab is visible.
// The frame is pinned by the ui task only while
// this handler packs it into a PSRAM snapshot (paced slices of cfg::kScreenEncodeLines rows, 0.2.8; in PARTIAL
// the ui renders between slices, so an image may combine two consecutive states; pin checked after each);
// the pin is then released and the snapshot goes out at the speed of the link, so a slow client
// never holds the frame or the screen.  Since 0.2.7 the image response is written to the socket without
// blocking: each wait at most cfg::kScreenSendStepMs, the request watchdog fed between waits, the whole send
// within cfg::kScreenSendMaxMs.  The snapshot block is freed after cfg::kScreenSnapshotIdleFreeMs without a request
// (screen_idle_step from the app loop queues the free on the httpd task, Z-187 c).

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_random.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <lwip/sockets.h>

#include "app/app_config.h"
#include "bsp/board.h"
#include "bsp/display/display.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "frame_stats.h"
#include "power/power_manager.h"
#include "power_policy.h"
#include "screen_capture.h"
#include "touch_replay.h"
#include "ui/ui.h"
#include "web/api_screen.h"
#include "web/auth.h"
#include "web/http_server.h"
#include "web/http_util.h"
#include "web/routes.h"

namespace web
{

namespace
{

constexpr const char *kTag = "screen";
// "\"" + 8 hex digits + "-" + up to 10 digits + "\"" + NUL
constexpr size_t kEtagMax = 24;
// Longest If-None-Match value read; a longer header is not one of ours and gets the full image.
constexpr size_t kIfNoneMatchMax = 96;
// Status line and headers of the image response: the fixed text is 110 characters, the length up to 10 digits
// and the ETag under kEtagMax; 192 leaves room.
constexpr size_t kResponseHeadMax = 192;

// Snapshot of a half-size preview of the board frame (Z-160): header, worst-case run-length code of the
// 400 x 240 preview and the room for one downscaled chunk.  The raw preview is 192 000 B; noise packs to
// at most 192 870 B, so even the worst case fits and no frame is refused for its content.
constexpr size_t kSnapshotBytes =
    screen_capture::half_snapshot_bytes(board::kLcdWidth, board::kLcdHeight, cfg::kScreenEncodeLines);
static_assert(cfg::kScreenEncodeLines % 2 == 0, "a chunk must hold whole 2 x 2 blocks");
static_assert(screen_capture::rle_bound_chunked(
                  static_cast<size_t>(screen_capture::half_size(board::kLcdWidth)) *
                      screen_capture::half_size(board::kLcdHeight),
                  static_cast<size_t>(screen_capture::half_size(board::kLcdWidth)) *
                      screen_capture::half_size(cfg::kScreenEncodeLines)) >=
                  static_cast<size_t>(screen_capture::half_size(board::kLcdWidth)) *
                      screen_capture::half_size(board::kLcdHeight) * 2,
              "the worst-case code bound covers the raw preview");
static_assert(kSnapshotBytes <= cfg::kScreenSnapshotMaxBytes, "half-size snapshot within about 200 KB");
// The pacing block must be at least one tick, or vTaskDelay() returns at once and the read runs at full speed.
static_assert(pdMS_TO_TICKS(cfg::kScreenEncodePauseMs) >= 1, "capture pause of at least one tick");

// Packed image of the last request: header and run-length code, then the chunk room.  Allocated in
// PSRAM on a request and freed after cfg::kScreenSnapshotIdleFreeMs without one (Z-187 c, free_idle_snapshot); the
// httpd task is its only user (requests and the free work item run one after another there), so it needs no lock.
uint8_t *s_snapshot = nullptr;
// Time of the last use of the snapshot (millis) and whether it is allocated: written by the httpd task, read by the
// app loop (screen_idle_step).  Load/store only.
std::atomic<uint32_t> s_snapshot_used_ms{0};
std::atomic<bool> s_snapshot_held{false};
// A free work item is queued and not yet run (app loop sets, httpd clears).  Internal RAM: exchange is a
// read-modify-write (CLAUDE.md §2).
std::atomic<bool> s_free_queued{false};
// Longest paced capture so far [ms] (httpd task only); a new maximum is logged once, at debug level.
uint32_t s_pack_max_ms = 0;

// Result of packing the pinned frame.
enum class Pack : uint8_t
{
  Ok,
  NoMemory, // no PSRAM block for the snapshot
  Revoked,  // the ui task took the frame back while it was packed
  Busy,     // PARTIAL: the ui task rendered for cfg::kScreenPinWaitMs without a free moment for a slice
};

// Identifier of this run in the ETag: the frame counter starts from 0 after every restart, so a
// tag cached before a restart must not match a new frame with the same number.
uint32_t boot_id()
{
  static const uint32_t id = esp_random();
  return id;
}

// Releases the frame pin on every return path of pack_frame().
struct CaptureRelease
{
  // Ends the transfer of ui::capture_begin().
  ~CaptureRelease() { ui::capture_end(); }
};

// Sets the headers shared by 200 and 304: the frame's ETag, revalidation on every use and the security headers every
// reply carries (web-auth.md: X-Frame-Options DENY, nosniff; Z-933).  4 headers, within httpd's limit of 8.
void set_cache_headers(httpd_req_t *req, const char *etag)
{
  httpd_resp_set_hdr(req, "ETag", etag);
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
  httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
  set_nosniff(req);
}

// Allocates the snapshot of kSnapshotBytes when it is not held (httpd task); later requests reuse it.  Every call
// is a use: the idle time starts again.  false without memory (logged on every failed attempt: one per user request).
bool ensure_snapshot()
{
  s_snapshot_used_ms.store(millis(), std::memory_order_relaxed);
  if (s_snapshot != nullptr)
  {
    return true;
  }
  s_snapshot = static_cast<uint8_t *>(psram::allocate(kSnapshotBytes, "screen snapshot", kTag));
  if (s_snapshot == nullptr)
  {
    LOGE(kTag, "no memory for the screen snapshot (%u B)", static_cast<unsigned>(kSnapshotBytes));
  }
  s_snapshot_held.store(s_snapshot != nullptr, std::memory_order_release);
  return s_snapshot != nullptr;
}

// httpd work item of screen_idle_step: frees the snapshot when it is still idle (a request may have used it after
// the item was queued).  httpd task, so no request is using it now.
void free_idle_snapshot(void *)
{
  s_free_queued.store(false, std::memory_order_release);
  const uint32_t idle = millis() - s_snapshot_used_ms.load(std::memory_order_relaxed);
  if (s_snapshot == nullptr || idle < cfg::kScreenSnapshotIdleFreeMs)
  {
    return;
  }
  psram::release(s_snapshot);
  s_snapshot = nullptr;
  s_snapshot_held.store(false, std::memory_order_release);
  LOGI(kTag, "screen snapshot freed after %lu ms idle", static_cast<unsigned long>(idle));
}

// Opens one slice of the pinned frame (ui::capture_slice_begin), blocking one tick between attempts while the ui
// task renders, at most cfg::kScreenPinWaitMs; the request watchdog is fed per attempt (httpd task).
screen_capture::SliceStart open_slice(supervisor::WdtRequestGuard &wdt)
{
  const uint32_t start = millis();
  for (;;)
  {
    wdt.feed();
    const screen_capture::SliceStart step =
        screen_capture::slice_start(ui::capture_slice_begin(), millis() - start, cfg::kScreenPinWaitMs);
    if (step != screen_capture::SliceStart::Wait)
    {
      return step;
    }
    vTaskDelay(1);
  }
}

// Downscales the pinned `frame` to half size and packs it into the snapshot after the header room,
// cfg::kScreenEncodeLines full rows per slice with a cfg::kScreenEncodePauseMs block after each (httpd task,
// pin held by the caller; 0.2.8 pacing, see app_config.h).  Each slice is read inside
// ui::capture_slice_begin/end, so in PARTIAL the ui renders only between slices.  After every slice the pin is
// checked (seqlock read side): a revoked pin means the slice may mix two frames.  A frame larger than the board
// frame does not fit the snapshot and is refused as NoMemory.  `payload` = bytes of code on Ok.  `cover_secret`: the
// Secret Key line is painted black in the preview (a viewer without a session, Z-916); its area is read again after
// every slice, because the ui renders between slices and widens it.
Pack pack_frame(const ui::Frame &frame, bool cover_secret, supervisor::WdtRequestGuard &wdt, size_t &payload)
{
  const size_t row_bytes = static_cast<size_t>(frame.width) *
                           screen_capture::bytes_per_pixel(screen_capture::PixelFormat::Rgb565);
  const size_t scratch_cap = screen_capture::half_chunk_bytes(frame.width, cfg::kScreenEncodeLines);
  if (!ensure_snapshot())
  {
    return Pack::NoMemory;
  }
  if (screen_capture::half_snapshot_bytes(frame.width, frame.height, cfg::kScreenEncodeLines) > kSnapshotBytes)
  {
    LOGE(kTag, "frame %ux%u larger than the snapshot", static_cast<unsigned>(frame.width),
         static_cast<unsigned>(frame.height));
    return Pack::NoMemory;
  }
  const screen_capture::ChunkPlan plan = screen_capture::plan_chunks(frame.bytes, row_bytes, cfg::kScreenEncodeLines);
  uint8_t *const code = s_snapshot + screen_capture::kHeaderBytes;
  // The chunk room is the tail of the snapshot, after the worst-case code.
  uint8_t *const scratch = s_snapshot + kSnapshotBytes - scratch_cap;
  const size_t cap = kSnapshotBytes - screen_capture::kHeaderBytes - scratch_cap;
  size_t used = 0;
  size_t offset = 0;
  size_t length = 0;
  for (size_t i = 0; screen_capture::chunk_at(plan, i, offset, length); ++i)
  {
    if (open_slice(wdt) == screen_capture::SliceStart::Timeout)
    {
      LOGW(kTag, "image %lu dropped at slice %u of %u: ui kept rendering for %lu ms",
           static_cast<unsigned long>(frame.seq), static_cast<unsigned>(i + 1), static_cast<unsigned>(plan.count),
           static_cast<unsigned long>(cfg::kScreenPinWaitMs));
      return Pack::Busy;
    }
    // Only the downscale reads the panel frame; the slice is closed before the packing of the small copy.
    const size_t half_pixels =
        screen_capture::downscale_2x2(frame.pixels + offset, frame.width, length / row_bytes, scratch, scratch_cap);
    ui::capture_slice_end();
    if (cover_secret)
    {
      ui::Frame now;
      ui::capture_cover(now);
      const screen_capture::Rect cover{now.cover_x, now.cover_y, now.cover_w, now.cover_h};
      screen_capture::cover_half_chunk(scratch, screen_capture::half_size(frame.width), offset / row_bytes,
                                       length / row_bytes, cover);
    }
    // The bound of rle_bound_chunked() covers every chunk, so 0 here only means an empty chunk.
    used += screen_capture::rle_encode(scratch, half_pixels, code + used, cap - used);
    if (!ui::capture_intact())
    {
      LOGW(kTag, "image %lu dropped after %u of %u slices: frame taken back by ui",
           static_cast<unsigned long>(frame.seq), static_cast<unsigned>(i + 1), static_cast<unsigned>(plan.count));
      return Pack::Revoked;
    }
    // The block keeps the capture's PSRAM reads spread out, leaving the bus to the LCD bounce refills.
    vTaskDelay(pdMS_TO_TICKS(cfg::kScreenEncodePauseMs));
  }
  payload = used;
  return Pack::Ok;
}

// Sends `len` bytes of `data` on socket `fd` (httpd task, no pin held), never blocking in the network stack:
// each send() runs with MSG_DONTWAIT, and when the TCP send buffer is full the handler waits in select() for at
// most cfg::kScreenSendStepMs, then feeds the request watchdog and tries again.  The 0.2.6 board coredump showed
// the blocking path stuck in lwip_netconn_do_write for over the 10 s watchdog (TCP window or Wi-Fi transmit
// memory gone), so no call here may wait longer than one step.  `start` is the time the response began (the
// cfg::kScreenSendMaxMs budget covers header and body); `sent` grows with every byte that went out.
screen_capture::SendStep send_fed(int fd, const uint8_t *data, size_t len, uint32_t start,
                                  supervisor::WdtRequestGuard &wdt, size_t &sent)
{
  size_t done = 0;
  for (;;)
  {
    wdt.feed();
    const size_t piece = len - done < cfg::kScreenSendChunkBytes ? len - done : cfg::kScreenSendChunkBytes;
    screen_capture::SendAttempt attempt = screen_capture::SendAttempt::Progress;
    const ssize_t n = piece > 0 ? send(fd, data + done, piece, MSG_DONTWAIT) : 0;
    if (n > 0)
    {
      done += static_cast<size_t>(n);
      sent += static_cast<size_t>(n);
    }
    else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
    {
      // Full send buffer: wait for room, at most one step, so the watchdog is fed at least once per step.
      fd_set wr;
      FD_ZERO(&wr);
      FD_SET(fd, &wr);
      timeval tv = {};
      tv.tv_sec = static_cast<time_t>(cfg::kScreenSendStepMs / 1000);
      tv.tv_usec = static_cast<suseconds_t>((cfg::kScreenSendStepMs % 1000) * 1000);
      const int ready = select(fd + 1, nullptr, &wr, nullptr, &tv);
      attempt = ready < 0 ? screen_capture::SendAttempt::Error : screen_capture::SendAttempt::Stalled;
    }
    else if (n < 0)
    {
      attempt = screen_capture::SendAttempt::Error;
    }
    const screen_capture::SendStep step = screen_capture::send_step(attempt, done, len, millis() - start,
                                                                    cfg::kScreenSendMaxMs);
    if (step != screen_capture::SendStep::Continue)
    {
      return step;
    }
  }
}

// Sends the packed image as one complete HTTP response written straight to the socket (status line, headers
// with Content-Length and the frame's ETag, then the `bytes` of the snapshot), with send_fed() bounding every
// wait.  ESP_OK after the last byte; ESP_FAIL when the connection failed or cfg::kScreenSendMaxMs passed (httpd
// then closes the socket, so the browser never takes a partial image for a whole one); the abort is logged once
// per request with the bytes sent.
esp_err_t send_snapshot(httpd_req_t *req, size_t bytes, uint32_t seq, const char *etag,
                        supervisor::WdtRequestGuard &wdt)
{
  const uint32_t start = millis();
  const int fd = httpd_req_to_sockfd(req);
  char head[kResponseHeadMax];
  const int head_len = std::snprintf(head, sizeof head,
                                     "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\n"
                                     "Content-Length: %u\r\nETag: %s\r\nCache-Control: no-cache\r\n\r\n",
                                     static_cast<unsigned>(bytes), etag);
  if (fd < 0 || head_len <= 0 || static_cast<size_t>(head_len) >= sizeof head)
  {
    LOGW(kTag, "image %lu not sent: no socket or header too long", static_cast<unsigned long>(seq));
    return ESP_FAIL;
  }
  size_t sent = 0;
  screen_capture::SendStep step = send_fed(fd, reinterpret_cast<const uint8_t *>(head),
                                           static_cast<size_t>(head_len), start, wdt, sent);
  if (step == screen_capture::SendStep::Done)
  {
    step = send_fed(fd, s_snapshot, bytes, start, wdt, sent);
  }
  if (step == screen_capture::SendStep::Done)
  {
    LOGD(kTag, "image %lu sent in %lu ms", static_cast<unsigned long>(seq),
         static_cast<unsigned long>(millis() - start));
    return ESP_OK;
  }
  LOGW(kTag, "image %lu cut after %u of %u B in %lu ms: %s", static_cast<unsigned long>(seq),
       static_cast<unsigned>(sent), static_cast<unsigned>(bytes + static_cast<size_t>(head_len)),
       static_cast<unsigned long>(millis() - start),
       step == screen_capture::SendStep::TimedOut ? "send limit passed" : "connection failed");
  return ESP_FAIL;
}

// Result of wake_screen().
enum class Wake : uint8_t
{
  Awake,   // the screen was on, or is on again and showed a new frame
  Refused, // the power manager refused (module output owns the screen, lock busy, deep sleep)
  Timeout, // no new frame within cfg::kScreenWakeWaitMs
};

// Wakes the screen through the power manager - the same effect as a touch: the screen-off timer starts
// again, so the screen goes dark after the normal timeout - and waits until the ui task renders and shows
// a new frame (bounded by cfg::kScreenWakeWaitMs, watchdog fed per check).  An awake screen only restarts
// the timer.  httpd task; `result` = the answer of the power manager.
Wake wake_screen(supervisor::WdtRequestGuard &wdt, power::RequestResult &result)
{
  // The counter does not move while the screen is off, so it is read before the wake is asked.
  const bool awake_before = ui::active();
  const uint32_t seq_before = ui::frame_seq();
  result = power_manager::request(power_manager::Action::Wake);
  if (result == power::RequestResult::Inhibited || result == power::RequestResult::InvalidInState)
  {
    LOGW(kTag, "screen wake refused: %s", power::request_result_name(result));
    return Wake::Refused;
  }
  const uint32_t start = millis();
  for (;;)
  {
    wdt.feed();
    const uint32_t elapsed = millis() - start;
    switch (screen_capture::wake_wait(awake_before, ui::active(), seq_before, ui::frame_seq(), elapsed,
                                      cfg::kScreenWakeWaitMs))
    {
    case screen_capture::WakeWait::Ready:
      if (!awake_before)
      {
        LOGI(kTag, "screen woken for the web page in %lu ms", static_cast<unsigned long>(elapsed));
      }
      return Wake::Awake;
    case screen_capture::WakeWait::Timeout:
      LOGW(kTag, "screen did not wake within %lu ms", static_cast<unsigned long>(cfg::kScreenWakeWaitMs));
      return Wake::Timeout;
    case screen_capture::WakeWait::Wait:
      break;
    }
    vTaskDelay(pdMS_TO_TICKS(cfg::kScreenWakePollMs));
  }
}

// Sends the error of a failed wake_screen() (Refused or Timeout).
esp_err_t send_wake_error(httpd_req_t *req, Wake w)
{
  if (w == Wake::Refused)
  {
    return send_error(req, 409,
                      "ekranu nie można teraz obudzić – steruje nim wyjście modułu albo trwa zmiana stanu");
  }
  return send_error(req, 503, "Ekran nie obudził się na czas");
}

// POST /api/screen/wake (httpd task).  No login: operator decision 2026-10-13 - waking only turns the screen
// on, like a touch.  404/503 without a working screen, 409 refused, 503 timeout; otherwise
// {"result", "state", "frame"}.  The cross-site guard still applies (a foreign page must not wake the screen).
esp_err_t handle_screen_wake(httpd_req_t *req)
{
  if (!require_everyday(req))
  {
    return ESP_OK;
  }
  const screen_capture::DisplayState ds = ui::display_state();
  if (ds == screen_capture::DisplayState::None)
  {
    return send_error(req, 404, "openClu nie ma ekranu");
  }
  if (ds == screen_capture::DisplayState::Failed)
  {
    return send_error(req, 503, "ekran nie działa");
  }
  supervisor::WdtRequestGuard wdt("http_wake");
  power::RequestResult result = power::RequestResult::Accepted;
  const Wake w = wake_screen(wdt, result);
  if (w != Wake::Awake)
  {
    return send_wake_error(req, w);
  }
  JsonDocument out(psram::json());
  out["result"] = power::request_result_name(result);
  out["state"] = ui::active() ? "active" : "screen_off";
  out["frame"] = ui::frame_seq();
  return send_json(req, 200, out);
}

// GET /api/screen.  A sleeping screen is woken first (wake_screen; 409 refused, 503 timeout).
// 404 without a screen, 503 with a failed screen, a running transfer, no frame yet,
// a ui task that did not pin the frame in time or took it back, or no memory for the snapshot; 304
// when If-None-Match names the frame now shown.
esp_err_t handle_screen(httpd_req_t *req)
{
  const screen_capture::DisplayState ds = ui::display_state();
  if (ds == screen_capture::DisplayState::None)
  {
    return send_error(req, 404, "openClu nie ma ekranu");
  }
  if (ds == screen_capture::DisplayState::Failed)
  {
    return send_error(req, 503, "ekran nie działa");
  }

  supervisor::WdtRequestGuard wdt("http_screen");
  // Wake before the ETag check: a sleeping screen still names its last frame.  No login: operator
  // decision 2026-10-13 (variant B), waking only turns the screen on, like a touch.
  if (!ui::active())
  {
    power::RequestResult result = power::RequestResult::Accepted;
    const Wake w = wake_screen(wdt, result);
    if (w != Wake::Awake)
    {
      return send_wake_error(req, w);
    }
  }

  char etag[kEtagMax];
  char inm[kIfNoneMatchMax];
  if (httpd_req_get_hdr_value_str(req, "If-None-Match", inm, sizeof(inm)) == ESP_OK &&
      screen_capture::format_etag(boot_id(), ui::frame_seq(), etag, sizeof(etag)) &&
      screen_capture::etag_matches(inm, etag))
  {
    httpd_resp_set_status(req, status_line(304));
    set_cache_headers(req, etag);
    return httpd_resp_send(req, nullptr, 0);
  }

  // The login is checked before the frame is pinned, so the pin is held only for the packing.
  const bool logged_in = has_session(req);
  ui::Frame frame;
  // Stage 1: pin and pack.  The pin lives only in this block.
  size_t payload = 0;
  const uint32_t pack_start = millis();
  {
    switch (ui::capture_begin(frame, cfg::kScreenPinWaitMs))
    {
    case ui::Capture::Ok:
      break;
    case ui::Capture::Busy:
      return send_error(req, 503, "obraz ekranu pobiera już inna przeglądarka – spróbuj za chwilę");
    case ui::Capture::NoFrame:
      return send_error(req, 503, "ekran nie pokazał jeszcze żadnej klatki");
    case ui::Capture::Timeout:
      LOGW(kTag, "ui did not pin the frame within %lu ms", static_cast<unsigned long>(cfg::kScreenPinWaitMs));
      return send_error(req, 503, "ekran nie oddał klatki na czas – spróbuj ponownie");
    }
    const CaptureRelease release;
    // Z-916 (op. 2026-11-05): without a login the Secret Key line is covered; the on-board screen shows it.
    switch (pack_frame(frame, !logged_in, wdt, payload))
    {
    case Pack::Ok:
      break;
    case Pack::NoMemory:
      return send_error(req, 503, "brak pamięci na obraz ekranu");
    case Pack::Revoked:
      return send_error(req, 503, "ekran zmienił się w czasie kopiowania – spróbuj ponownie");
    case Pack::Busy:
      return send_error(req, 503, "ekran nie oddał klatki na czas – spróbuj ponownie");
    }
  }
  const uint32_t pack_ms = millis() - pack_start;
  // The paced capture time is logged once per new maximum, like each image at debug level (op. 2026-11-01, routine
  // maxima cluttered the log).
  if (pack_ms > s_pack_max_ms)
  {
    s_pack_max_ms = pack_ms;
    LOGD(kTag, "image capture new max %lu ms (%u slices of %lu rows)", static_cast<unsigned long>(pack_ms),
         static_cast<unsigned>(screen_capture::slice_count(frame.height, cfg::kScreenEncodeLines)),
         static_cast<unsigned long>(cfg::kScreenEncodeLines));
  }
  LOGD(kTag, "image %lu packed at half size: %u -> %u B in %lu ms", static_cast<unsigned long>(frame.seq),
       static_cast<unsigned>(frame.bytes), static_cast<unsigned>(payload), static_cast<unsigned long>(pack_ms));

  // Stage 2: send the snapshot; the ui task already draws freely.
  screen_capture::FrameHeader header;
  header.width = screen_capture::half_size(frame.width);
  header.height = screen_capture::half_size(frame.height);
  header.seq = frame.seq;
  header.encoding = screen_capture::Encoding::Rle;
  uint8_t head[screen_capture::kHeaderBytes];
  screen_capture::encode_header(header, head);
  std::memcpy(s_snapshot, head, sizeof(head));
  screen_capture::format_etag(boot_id(), frame.seq, etag, sizeof(etag));
  // The response is written straight to the socket (send_snapshot), not through the httpd send path, whose
  // blocking send could outlast the request watchdog.
  return send_snapshot(req, sizeof(head) + payload, frame.seq, etag, wdt);
}

// Sends the error of a trace slot that could not be claimed (Busy, NoScreen, NoMemory).
esp_err_t send_touch_slot_error(httpd_req_t *req, ui::TouchSlot slot)
{
  if (slot == ui::TouchSlot::Busy)
  {
    return send_error(req, 409, "poprzedni dotyk jest jeszcze odtwarzany na ekranie – spróbuj za chwilę");
  }
  if (slot == ui::TouchSlot::NoMemory)
  {
    return send_error(req, 503, "brak pamięci na dotyk");
  }
  return send_error(req, 503, "ekran nie działa");
}

// POST /api/screen/touch (httpd task).  Login first; then 404/503 without a working screen, the body
// {"points": [{"x", "y", "t"}, ...]} (400 with the reason of lib/ui/touch_replay), 409 while the previous
// trace is still replayed.  The trace is copied straight into the ui module's slot; the answer comes at
// once with the number of points and the gesture time, so the page knows when to look at the screen.
esp_err_t handle_screen_touch(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  const screen_capture::DisplayState ds = ui::display_state();
  if (ds == screen_capture::DisplayState::None)
  {
    return send_error(req, 404, "openClu nie ma ekranu");
  }
  if (ds == screen_capture::DisplayState::Failed)
  {
    return send_error(req, 503, "ekran nie działa");
  }
  JsonDocument doc(psram::json());
  if (!read_json(req, doc, cfg::kScreenTouchMaxBody))
  {
    return ESP_OK;
  }
  touch_replay::Point *points = nullptr;
  uint16_t cap = 0;
  const ui::TouchSlot slot = ui::touch_claim(points, cap);
  if (slot != ui::TouchSlot::Ok)
  {
    return send_touch_slot_error(req, slot);
  }
  touch_replay::Limits limits;
  limits.width = static_cast<uint16_t>(board::kLcdWidth);
  limits.height = static_cast<uint16_t>(board::kLcdHeight);
  limits.max_points = cfg::kScreenTouchMaxPoints;
  limits.max_ms = cfg::kScreenTouchMaxMs;
  uint16_t count = 0;
  const touch_replay::TraceError err = touch_replay::parse_trace(doc["points"], limits, points, cap, count);
  if (err != touch_replay::TraceError::Ok)
  {
    ui::touch_cancel();
    return send_error(req, 400, touch_replay::trace_error_text(err), "points");
  }
  // Read before the commit: from then on the ui task owns the buffer.
  const uint16_t duration = points[count - 1].t;
  ui::touch_commit(count);
  JsonDocument out(psram::json());
  out["points"] = count;
  out["duration_ms"] = duration;
  return send_json(req, 200, out);
}

} // namespace

// Fills the "display" object of /api/status (api_screen.h): state of the screen ("none" = image without a
// screen, "ok", "failed") and the number of the frame shown now, which the page compares to fetch /api/screen only
// after a change; "pclk_hz" (pixel clock accepted by the driver) only when the panel driver runs; the frame statistics
// (render time, rendered area, full-frame renders, unconfirmed frame switches) only while the ui task runs.
void fill_display_status(JsonObject o)
{
  const screen_capture::DisplayState ds = ui::display_state();
  o["state"] = screen_capture::display_state_name(ds);
  if (ds != screen_capture::DisplayState::None)
  {
    o["frame"] = ui::frame_seq();
  }
  // Build configuration of the screen: LCD bounce-buffer lines of this image.
  if (ds != screen_capture::DisplayState::None)
  {
    o["bounce_lines"] = cfg::kLcdBounceLines;
  }
  if (display::ready())
  {
    o["pclk_hz"] = display::pclk_hz();
  }
  // Frame statistics (Z-200): only while the ui task runs; a busy lock leaves them out of this answer.
  frame_stats::Stats fs;
  if (ui::render_stats(fs))
  {
    o["frames"] = fs.frames;
    o["full_frames"] = fs.full_frames;
    o["switch_late"] = fs.switch_late;
    o["render_us_last"] = fs.render_us_last;
    o["render_us_max"] = fs.render_us_max;
    o["area_px_last"] = fs.area_px_last;
    o["area_px_max"] = fs.area_px_max;
  }
}


// Registers GET /api/screen, POST /api/screen/wake and POST /api/screen/touch (before register_assets).
void register_screen(httpd_handle_t server)
{
  static const httpd_uri_t routes[] = {
      {"/api/screen", HTTP_GET, handle_screen, nullptr},
      {"/api/screen/wake", HTTP_POST, handle_screen_wake, nullptr},
      {"/api/screen/touch", HTTP_POST, handle_screen_touch, nullptr},
  };
  for (const httpd_uri_t &route : routes)
  {
    register_route(server, route);
  }
}

// Queues free_idle_snapshot on the httpd task once the snapshot is idle long enough; one item at a time.  A refused
// queue is tried again on a later pass.  App loop.
void screen_idle_step(uint32_t now)
{
  if (!s_snapshot_held.load(std::memory_order_acquire) ||
      now - s_snapshot_used_ms.load(std::memory_order_relaxed) < cfg::kScreenSnapshotIdleFreeMs ||
      s_free_queued.exchange(true, std::memory_order_acq_rel))
  {
    return;
  }
  if (!queue_httpd_work(&free_idle_snapshot, nullptr))
  {
    s_free_queued.store(false, std::memory_order_release);
  }
}

} // namespace web
