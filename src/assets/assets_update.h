#pragma once

// Upload of the assets partition over the web (POST /api/ota/assets, 0.3.26): the writer the web handler drives
// chunk by chunk.  Separate from assets.h because it needs the asset_image library, which is built only on a board
// with the assets feature; include it only from code of that feature (src/assets/, src/web/ota_assets.cpp).
//
// Order: check() the first chunk (nothing touched yet), start() (one PSRAM buffer of the whole image), write() every
// following chunk into that buffer, finish(): the whole image is verified (header, table, every entry CRC), and only
// then the readers are stopped and the mapping released (assets.h), the partition erased and written sector by
// sector, the first sector last, and the start check of the written image runs; an accepted image is put into use
// without a restart.  A cut connection or a refused image before the flash phase frees the buffer and keeps the old
// image in use.  Only a flash failure inside finish() erases the first sector again and leaves the state "invalid":
// the panel keeps running without fonts and skins until the next upload.
//
// Threads: the httpd task, one upload at a time (the web OTA lock).  The object holds the whole image in PSRAM until
// finish() or its end.

#include <esp_err.h>

#include <cstddef>
#include <cstdint>

#include "asset_image.h"
#include "core/supervisor.h"

namespace assets
{

// Result of start().
enum class StartResult : std::uint8_t
{
  Ok,
  NoMemory, // no PSRAM block for the whole image; nothing changed
};

// Result of finish().
enum class FinishResult : std::uint8_t
{
  Ok,          // written, checked and in use
  Invalid,     // the received image failed the full check (error()); nothing changed, the old image stays
  ReadersBusy, // a reader of the mapped partition did not leave in time; nothing changed
  FlashError,  // erasing or writing the partition failed (the old image was already released)
  Refused,     // the written image failed the start check (error())
};

class ImageUpdate
{
public:
  ImageUpdate() = default;
  // Frees the image buffer.  An upload cut before finish() changed nothing in flash; one cut inside the flash phase of
  // finish() (only a flash error returns there) erases the first sector, state invalid.
  ~ImageUpdate();
  ImageUpdate(const ImageUpdate &) = delete;
  ImageUpdate &operator=(const ImageUpdate &) = delete;

  // Size of the partition, 0 when the partition table has none.
  static std::size_t partition_bytes();

  // Pre-check of the first chunk (`fill` bytes) of a body of `total` bytes (asset_image::check_upload()).  Fills the
  // found format version for the error text.
  asset_image::Error check(const std::uint8_t *first, std::size_t fill, std::size_t total, std::uint16_t &version);

  // Allocates one PSRAM buffer of the whole image (the size of check(), at most partition_bytes()) and copies the
  // checked first chunk (`fill` bytes) into it.  Nothing in flash changes.
  StartResult start(const std::uint8_t *first, std::size_t fill);

  // Copies the next chunk into the buffer at the running offset; ESP_ERR_INVALID_SIZE past the image size.
  esp_err_t write(const std::uint8_t *data, std::size_t n);

  // Verifies the whole received image, then releases the image in use, erases and writes the partition (first sector
  // last) and runs the start check (feeding `wdt`); `err` = flash error of FlashError.
  FinishResult finish(supervisor::WdtRequestGuard &wdt, esp_err_t &err);

  // Reason of Refused (and of a failed upload in the state copy).
  asset_image::Error error() const { return error_; }
  // State of the check of finish().
  asset_image::State state() const { return state_; }
  // Format version and content checksum of the accepted header.
  const asset_image::Header &header() const { return header_; }

private:
  // Erases the partition up to the image end and writes the buffer, the first sector last (feeding `wdt`).
  esp_err_t write_flash(supervisor::WdtRequestGuard &wdt);
  // Failure in the flash phase: erases the first sector again and marks the state invalid with `why`.
  void fail(asset_image::Error why);

  asset_image::Header header_;
  asset_image::Error error_ = asset_image::Error::None;
  asset_image::State state_ = asset_image::State::NotChecked;
  std::uint8_t *image_ = nullptr; // PSRAM buffer of the whole image
  std::size_t total_ = 0;
  std::size_t offset_ = 0;  // next write position in image_
  bool released_ = false;   // the image in use was released (flash phase of finish() reached)
  bool finished_ = false;
};

} // namespace assets
