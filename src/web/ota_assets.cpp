// Upload of the assets partition over the web: POST /api/ota/assets (body = raw assets.bin, 0.3.26).  Built only on
// a board with the assets feature (scripts/build/features.py); without it the route is not registered (404).
//
// Steps (httpd task, internal stack: the re-open maps flash, check_targets.py):
//  1. authentication, Content-Length present, one upload at a time with the firmware upload (409),
//  2. first chunk: header "PGAS", format version of this firmware, entry table, image size = body length and
//     <= partition (lib/assets/asset_image check_upload()) - a refusal here changes nothing,
//  3. the whole body is received into one PSRAM buffer (no block: refused, old image kept) and verified (header,
//     table, every entry CRC); a cut connection or a refused image frees the buffer and keeps the old image,
//  4. the readers of the mapped partition are stopped and the mapping released (assets.h, Z-188), the partition is
//     erased and written, the first sector last,
//  5. the written image passes the start check and is put into use without a restart; on a failure in steps 4-5 the
//     first sector is erased again: the panel keeps running without fonts and skins (dashboard warning) until the
//     next upload.

#include <esp_partition.h>

#include <cstdio>
#include <memory>
#include <new>

#include "app/app_config.h"
#include "asset_image.h"
#include "assets/assets_update.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "web/http_util.h"
#include "web/routes.h"
#include "web/upload_stream.h"

namespace web
{

namespace
{

constexpr const char *kTag = "ota";
// Room for the Polish refusal text of an image (asset_image::upload_error_text()).
constexpr std::size_t kImageErrorTextMax = 160;

// Refusal of the image with its Polish text and the HTTP status of the library.
esp_err_t fail_image(httpd_req_t *req, asset_image::Error e, std::uint16_t version)
{
  char text[kImageErrorTextMax];
  asset_image::upload_error_text(e, version, text, sizeof text);
  return upload_fail(req, asset_image::upload_http_status(e), text);
}


// Receives the first chunk, checks it and starts the update.  Returns true when writing may go on; false when the
// answer is sent (or the client vanished), `result` then holds what the handler returns.
bool begin_update(httpd_req_t *req, assets::ImageUpdate &update, std::uint8_t *buf, std::size_t total,
                  supervisor::WdtRequestGuard &wdt, std::size_t &fill, esp_err_t &result)
{
  const Recv r = receive_chunk(req, buf, 0, total, fill, wdt);
  if (r != Recv::Ok)
  {
    result = upload_recv_failed(req, r);
    return false;
  }
  std::uint16_t version = 0;
  const asset_image::Error e = update.check(buf, fill, total, version);
  if (e != asset_image::Error::None)
  {
    result = fail_image(req, e, version);
    return false;
  }
  if (update.start(buf, fill) != assets::StartResult::Ok)
  {
    result = upload_fail(req, 503, "brak pamięci na cały obraz assets – obecna grafika bez zmian");
    return false;
  }
  return true;
}

// Receives and writes the rest of the body after the first `received` bytes.  Same return contract as
// begin_update().
bool write_rest(httpd_req_t *req, UploadSession &session, assets::ImageUpdate &update, std::uint8_t *buf,
                std::size_t received, std::size_t total, supervisor::WdtRequestGuard &wdt, esp_err_t &result)
{
  while (received < total)
  {
    std::size_t fill = 0;
    const Recv r = receive_chunk(req, buf, received, total, fill, wdt);
    if (r != Recv::Ok)
    {
      result = upload_recv_failed(req, r);
      return false;
    }
    const esp_err_t err = update.write(buf, fill);
    if (err != ESP_OK)
    {
      result = upload_fail_idf(req, 400, "obraz assets dłuższy niż zapowiedziany", err);
      return false;
    }
    received += fill;
    session.progress(received, total);
  }
  return true;
}

// Answer of an accepted upload: bytes, format version, content checksum and the state of the check.
esp_err_t send_done(httpd_req_t *req, const assets::ImageUpdate &update, std::size_t total)
{
  char checksum[9];
  std::snprintf(checksum, sizeof checksum, "%08x", static_cast<unsigned>(update.header().table_crc));
  JsonDocument doc(psram::json());
  doc["ok"] = true;
  doc["bytes"] = total;
  doc["version"] = update.header().version;
  doc["checksum"] = static_cast<const char *>(checksum);
  doc["state"] = asset_image::state_code(update.state());
  return send_json(req, 200, doc);
}

// POST /api/ota/assets (task httpd): see the file comment.
esp_err_t handle_ota_assets(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  if (!upload_try_begin())
  {
    return send_error(req, 409, "aktualizacja już trwa");
  }
  UploadSession session(false);
  supervisor::WdtRequestGuard wdt("http_ota_assets");
  const std::size_t total = req->content_len;
  if (total == 0)
  {
    return upload_fail(req, 411, "brak Content-Length");
  }
  if (assets::ImageUpdate::partition_bytes() == 0)
  {
    return upload_fail(req, 409, "tablica partycji nie ma partycji assets – wgraj komplet przez USB");
  }
  LOGI(kTag, "receiving %u B of assets", static_cast<unsigned>(total));
  // Chunk buffer of the receive (plain new: above cfg::kMallocExtmemThreshold it comes from PSRAM).
  std::unique_ptr<std::uint8_t[]> buf(new (std::nothrow) std::uint8_t[cfg::kOtaChunkBytes]);
  if (!buf)
  {
    return upload_fail(req, 500, "brak pamięci");
  }
  // Declared after the buffer: on an early return the update ends (header erased, state invalid) first.
  assets::ImageUpdate update;
  esp_err_t result = ESP_OK;
  std::size_t fill = 0;
  if (!begin_update(req, update, buf.get(), total, wdt, fill, result))
  {
    return result;
  }
  session.progress(fill, total);
  if (!write_rest(req, session, update, buf.get(), fill, total, wdt, result))
  {
    return result;
  }
  esp_err_t err = ESP_OK;
  switch (update.finish(wdt, err))
  {
  case assets::FinishResult::Invalid:
    return fail_image(req, update.error(), update.header().version);
  case assets::FinishResult::ReadersBusy:
    return upload_fail(req, 503, "grafika jest właśnie używana – spróbuj ponownie za chwilę");
  case assets::FinishResult::FlashError:
    return upload_fail_idf(req, 500, "zapis obrazu assets do pamięci flash nieudany", err);
  case assets::FinishResult::Refused:
    return fail_image(req, update.error(), update.header().version);
  case assets::FinishResult::Ok:
    break;
  }
  session.succeeded(false);
  return send_done(req, update, total);
}

} // namespace

// Registers POST /api/ota/assets (called by register_ota() on a board with the assets feature).
void register_ota_assets(httpd_handle_t server)
{
  static const httpd_uri_t route = {"/api/ota/assets", HTTP_POST, handle_ota_assets, nullptr};
  register_route(server, route);
}

} // namespace web
