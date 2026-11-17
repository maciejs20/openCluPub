// Project key of the CLU protocol in NVS: load at start, save after OM sets it, clear on "forget". CLU task (the
// grenton task); every ESP-IDF result is checked and logged.  The namespace is "clu_keys" since 0.10.0
// (op. 2026-11-05: the trademark word leaves the image); a key stored by firmware up to 0.9.x in the old namespace is
// moved at the first load and the old namespace erased (updates keep user data).

#include "grenton/proto/keys/keys_nvs.h"

#include <esp_random.h>
#include <nvs.h>

#include <cstring>

#include "core/flash_writes.h"
#include "core/log.h"

namespace grenton::keys_nvs
{
namespace
{
constexpr const char *kTag = "clu";
constexpr const char *kNamespace = "clu_keys";
// Namespace of firmware up to 0.9.x, read once for the move.
constexpr const char *kOldNamespace = "grenton";
constexpr const char *kKey = "pair";
// Random device seed of the fallback Secret Key, written once, never logged or returned outside the CLU task.
constexpr const char *kSeedKey = "seed";

struct Blob
{
  uint8_t key[proto::kAesBlock];
  uint8_t iv[proto::kAesBlock];
};
// Reads the blob of namespace `ns` into `out`; false when none is stored or it cannot be read (logged).
bool read_pair(const char *ns, proto::KeyPair &out)
{
  nvs_handle_t handle;
  const esp_err_t opened = nvs_open(ns, NVS_READONLY, &handle);
  if (opened == ESP_ERR_NVS_NOT_FOUND)
  {
    return false;
  }
  if (opened != ESP_OK)
  {
    LOGW(kTag, "NVS open failed: %s", esp_err_to_name(opened));
    return false;
  }
  Blob blob{};
  size_t len = sizeof blob;
  const esp_err_t err = nvs_get_blob(handle, kKey, &blob, &len);
  nvs_close(handle);
  if (err == ESP_ERR_NVS_NOT_FOUND)
  {
    return false;
  }
  if (err != ESP_OK || len != sizeof blob)
  {
    LOGW(kTag, "NVS pair read failed: %s", esp_err_to_name(err));
    return false;
  }
  std::memcpy(out.key, blob.key, sizeof out.key);
  std::memcpy(out.iv, blob.iv, sizeof out.iv);
  return true;
}

// Erases the whole namespace of firmware up to 0.9.x (it held only the key pair); logged on failure.
void erase_old_namespace()
{
  nvs_handle_t handle;
  if (nvs_open(kOldNamespace, NVS_READWRITE, &handle) != ESP_OK)
  {
    return;
  }
  esp_err_t err = nvs_erase_all(handle);
  if (err == ESP_OK)
  {
    err = nvs_commit(handle);
  }
  nvs_close(handle);
  if (err != ESP_OK)
  {
    LOGW(kTag, "NVS old key namespace erase failed: %s", esp_err_to_name(err));
    return;
  }
  flash_writes::note("keys", 0);
}

} // namespace

// Reads the stored key pair into `out`; a pair of firmware up to 0.9.x in the old namespace is stored under the new
// one first and the old namespace erased only after that write succeeded.  False when none is stored or it cannot be
// read (logged).
bool load(proto::KeyPair &out)
{
  if (read_pair(kNamespace, out))
  {
    return true;
  }
  if (!read_pair(kOldNamespace, out))
  {
    return false;
  }
  const bool moved = save(out);
  if (moved)
  {
    erase_old_namespace();
  }
  LOGI(kTag, "project key of firmware up to 0.9.x moved to the new namespace (%s)", moved ? "done" : "NOT saved");
  return true;
}

// Stores `pair` and commits; false (logged) on an NVS error.
bool save(const proto::KeyPair &pair)
{
  nvs_handle_t handle;
  const esp_err_t opened = nvs_open(kNamespace, NVS_READWRITE, &handle);
  if (opened != ESP_OK)
  {
    LOGW(kTag, "NVS open for write failed: %s", esp_err_to_name(opened));
    return false;
  }
  Blob blob{};
  std::memcpy(blob.key, pair.key, sizeof blob.key);
  std::memcpy(blob.iv, pair.iv, sizeof blob.iv);
  esp_err_t err = nvs_set_blob(handle, kKey, &blob, sizeof blob);
  if (err == ESP_OK)
  {
    err = nvs_commit(handle);
  }
  nvs_close(handle);
  if (err != ESP_OK)
  {
    LOGW(kTag, "NVS pair write failed: %s", esp_err_to_name(err));
    return false;
  }
  flash_writes::note("keys", sizeof blob);
  return true;
}

// Removes the stored key; true when it is gone (also when none was stored).
bool clear()
{
  nvs_handle_t handle;
  const esp_err_t opened = nvs_open(kNamespace, NVS_READWRITE, &handle);
  if (opened == ESP_ERR_NVS_NOT_FOUND)
  {
    return true;
  }
  if (opened != ESP_OK)
  {
    LOGW(kTag, "NVS open for clear failed: %s", esp_err_to_name(opened));
    return false;
  }
  const esp_err_t err = nvs_erase_key(handle, kKey);
  esp_err_t committed = ESP_OK;
  if (err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND)
  {
    committed = nvs_commit(handle);
  }
  nvs_close(handle);
  if ((err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) || committed != ESP_OK)
  {
    const bool erase_failed = err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND;
    LOGW(kTag, "NVS pair clear failed: %s", esp_err_to_name(erase_failed ? err : committed));
    return false;
  }
  flash_writes::note("keys", 0);
  return true;
}

// Reads the stored device seed into `out`; a missing one is created from the hardware RNG and stored.  Returns
// Stored, Volatile (a new seed that could not be stored: valid for this boot only) – never logs the bytes.
SeedState device_seed(std::uint8_t (&out)[kSeedLength])
{
  nvs_handle_t handle;
  const esp_err_t opened = nvs_open(kNamespace, NVS_READWRITE, &handle);
  if (opened == ESP_OK)
  {
    size_t len = sizeof out;
    const esp_err_t got = nvs_get_blob(handle, kSeedKey, out, &len);
    if (got == ESP_OK && len == sizeof out)
    {
      nvs_close(handle);
      return SeedState::Stored;
    }
  }
  esp_fill_random(out, sizeof out);
  esp_err_t err = opened;
  if (opened == ESP_OK)
  {
    err = nvs_set_blob(handle, kSeedKey, out, sizeof out);
    if (err == ESP_OK)
    {
      err = nvs_commit(handle);
    }
    nvs_close(handle);
  }
  if (err != ESP_OK)
  {
    LOGW(kTag, "NVS device seed write failed: %s (seed valid for this boot only)", esp_err_to_name(err));
    return SeedState::Volatile;
  }
  flash_writes::note("keys", sizeof out);
  return SeedState::Stored;
}

} // namespace grenton::keys_nvs
