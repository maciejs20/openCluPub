// AES-128-CBC of the Grenton frames on mbedTLS (the AesCbc interface of lib/proto/grenton_proto, D-12): encrypt and
// decrypt whole blocks with a copy of the IV. Grenton task.

#include "grenton/proto/crypto/aes_mbedtls.h"

#include <mbedtls/aes.h>

#include <cstring>

#include "core/log.h"

namespace grenton
{
namespace
{
constexpr const char *kTag = "clu";

// True for a non-empty whole number of AES blocks that fits the output.
bool block_ok(size_t n, size_t out_n)
{
  return n > 0 && n % proto::kAesBlock == 0 && out_n >= n;
}

// Runs AES-128-CBC in `mode` (MBEDTLS_AES_ENCRYPT or MBEDTLS_AES_DECRYPT) over `in` (whole blocks) with `key` and a
// copy of `iv` into `out`; false on a bad size or an mbedTLS error (logged with `what`).
bool crypt_cbc(int mode, std::span<const uint8_t> key, std::span<const uint8_t> iv, std::span<const uint8_t> in,
               std::span<uint8_t> out, const char *what)
{
  if (key.size() != proto::kAesBlock || iv.size() != proto::kAesBlock || !block_ok(in.size(), out.size()))
  {
    return false;
  }
  uint8_t iv_copy[proto::kAesBlock];
  std::memcpy(iv_copy, iv.data(), sizeof iv_copy);
  mbedtls_aes_context ctx;
  mbedtls_aes_init(&ctx);
  const int set = mode == MBEDTLS_AES_ENCRYPT ? mbedtls_aes_setkey_enc(&ctx, key.data(), 128)
                                              : mbedtls_aes_setkey_dec(&ctx, key.data(), 128);
  const int rc = set == 0 ? mbedtls_aes_crypt_cbc(&ctx, mode, in.size(), iv_copy, in.data(), out.data()) : set;
  mbedtls_aes_free(&ctx);
  if (rc != 0)
  {
    LOGW(kTag, "AES %s failed (%d)", what, rc);
    return false;
  }
  return true;
}
} // namespace

// Encrypts `plain` (whole blocks) with `key` and `iv` into `out`; false on a bad size or an mbedTLS error.
bool MbedAes::encrypt(std::span<const uint8_t> key, std::span<const uint8_t> iv, std::span<const uint8_t> plain,
                      std::span<uint8_t> out)
{
  return crypt_cbc(MBEDTLS_AES_ENCRYPT, key, iv, plain, out, "encrypt");
}

// Decrypts `cipher` (whole blocks) with `key` and `iv` into `out`; false on a bad size or an mbedTLS error.
bool MbedAes::decrypt(std::span<const uint8_t> key, std::span<const uint8_t> iv, std::span<const uint8_t> cipher,
                      std::span<uint8_t> out)
{
  return crypt_cbc(MBEDTLS_AES_DECRYPT, key, iv, cipher, out, "decrypt");
}

} // namespace grenton
