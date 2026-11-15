// Writer of an uploaded assets image (assets_update.h): pre-check of the first chunk, the whole image received into one
// PSRAM buffer and verified, then release of the mapped partition, sector-by-sector erase and write through the flash
// driver (no flash mapping here: check_targets.py), the first sector written last, then the start check of the
// written image through the module (update/image_state.h).

#include "assets/assets_update.h"

#include <esp_partition.h>

#include <algorithm>
#include <cstring>

#include "assets/update/image_state.h"
#include "core/log.h"
#include "core/psram.h"

namespace assets
{
namespace
{

constexpr const char *kTag = "assets";

// `n` rounded up to a multiple of `unit` (a power of two is not assumed).
std::size_t round_up(std::size_t n, std::size_t unit)
{
  return (n + unit - 1) / unit * unit;
}

} // namespace

// Only a flash phase left unfinished touches the partition; a cut upload just frees the buffer.
ImageUpdate::~ImageUpdate()
{
  if (released_ && !finished_)
  {
    LOGE(kTag, "flash phase of the upload ended early: partition left without an image");
    fail(asset_image::Error::BadMagic);
  }
  else if (image_ != nullptr && !finished_ && offset_ < total_)
  {
    LOGW(kTag, "upload ended after %u of %u B: old image kept", static_cast<unsigned>(offset_),
         static_cast<unsigned>(total_));
  }
  if (image_ != nullptr)
  {
    psram::release(image_);
  }
}

// Partition table lookup.
std::size_t ImageUpdate::partition_bytes()
{
  const esp_partition_t *p = partition();
  return p != nullptr ? p->size : 0;
}

// Pure check of the library against the partition size.
asset_image::Error ImageUpdate::check(const std::uint8_t *first, std::size_t fill, std::size_t total,
                                      std::uint16_t &version)
{
  const asset_image::Error e = asset_image::check_upload(first, fill, total, partition_bytes(), header_);
  version = header_.version;
  total_ = total;
  return e;
}

// One PSRAM block of the checked image size; nothing in flash changes.
StartResult ImageUpdate::start(const std::uint8_t *first, std::size_t fill)
{
  if (fill > total_)
  {
    return StartResult::NoMemory;
  }
  image_ = static_cast<std::uint8_t *>(psram::allocate(total_));
  if (image_ == nullptr)
  {
    LOGE(kTag, "no PSRAM block of %u B for the uploaded image: old image kept", static_cast<unsigned>(total_));
    return StartResult::NoMemory;
  }
  std::memcpy(image_, first, fill);
  offset_ = fill;
  LOGI(kTag, "upload of %u B started (version %u, checksum %08x)", static_cast<unsigned>(total_),
       static_cast<unsigned>(header_.version), static_cast<unsigned>(header_.table_crc));
  return StartResult::Ok;
}

// Copy into the buffer only: the flash is written by finish() after the full check.
esp_err_t ImageUpdate::write(const std::uint8_t *data, std::size_t n)
{
  if (image_ == nullptr || n > total_ - offset_)
  {
    return ESP_ERR_INVALID_SIZE;
  }
  std::memcpy(image_ + offset_, data, n);
  offset_ += n;
  return ESP_OK;
}

// Full check first (nothing changed on a refusal), then release, flash, start check; a refused image loses its header.
FinishResult ImageUpdate::finish(supervisor::WdtRequestGuard &wdt, esp_err_t &err)
{
  err = ESP_OK;
  asset_image::Header full;
  error_ = image_ != nullptr && offset_ == total_ ? asset_image::verify_image(image_, total_, full)
                                                  : asset_image::Error::BadImageSize;
  wdt.feed();
  if (error_ != asset_image::Error::None)
  {
    LOGE(kTag, "received image refused before writing: %s; old image kept", asset_image::error_code(error_));
    finished_ = true;
    return FinishResult::Invalid;
  }
  if (!release_for_update(wdt))
  {
    finished_ = true;
    return FinishResult::ReadersBusy;
  }
  released_ = true;
  err = write_flash(wdt);
  if (err != ESP_OK)
  {
    error_ = asset_image::Error::BadMagic;
    fail(error_);
    finished_ = true;
    return FinishResult::FlashError;
  }
  wdt.feed();
  asset_image::Error check_error = asset_image::Error::None;
  state_ = reopen_after_update(wdt, check_error);
  if (!asset_image::upload_accepted(state_))
  {
    error_ = check_error != asset_image::Error::None ? check_error : asset_image::Error::BadEntryCrc;
    LOGE(kTag, "written image refused: %s (%s)", asset_image::state_code(state_), asset_image::error_code(error_));
    fail(error_);
    finished_ = true;
    return FinishResult::Refused;
  }
  finished_ = true;
  LOGI(kTag, "upload of %u B written and in use (%s)", static_cast<unsigned>(total_),
       asset_image::state_code(state_));
  return FinishResult::Ok;
}

// Erase of the sectors the image reaches into, then the data from the second sector on in sector steps (watchdog fed
// after each), the first sector last: until it is written the partition has no valid header.
esp_err_t ImageUpdate::write_flash(supervisor::WdtRequestGuard &wdt)
{
  const esp_partition_t *p = partition();
  if (p == nullptr)
  {
    return ESP_ERR_NOT_FOUND;
  }
  const std::size_t sector = p->erase_size;
  const std::size_t end = std::min(round_up(total_, sector), static_cast<std::size_t>(p->size));
  for (std::size_t at = 0; at < end; at += sector)
  {
    const esp_err_t err = esp_partition_erase_range(p, at, sector);
    if (err != ESP_OK)
    {
      LOGE(kTag, "erase at %u failed (%s)", static_cast<unsigned>(at), esp_err_to_name(err));
      return err;
    }
    wdt.feed();
  }
  for (std::size_t at = sector; at < total_; at += sector)
  {
    const esp_err_t err = esp_partition_write(p, at, image_ + at, std::min(sector, total_ - at));
    if (err != ESP_OK)
    {
      LOGE(kTag, "write at %u failed (%s)", static_cast<unsigned>(at), esp_err_to_name(err));
      return err;
    }
    wdt.feed();
  }
  const esp_err_t err = esp_partition_write(p, 0, image_, std::min(sector, total_));
  if (err != ESP_OK)
  {
    LOGE(kTag, "write of the header sector failed (%s)", esp_err_to_name(err));
  }
  return err;
}

// The header sector erased again (a failed erase is logged; the state says invalid either way).
void ImageUpdate::fail(asset_image::Error why)
{
  const esp_partition_t *p = partition();
  if (p != nullptr)
  {
    const esp_err_t err = esp_partition_erase_range(p, 0, p->erase_size);
    if (err != ESP_OK)
    {
      LOGE(kTag, "erase of the header sector failed (%s)", esp_err_to_name(err));
    }
  }
  mark_invalid(why);
}

} // namespace assets
