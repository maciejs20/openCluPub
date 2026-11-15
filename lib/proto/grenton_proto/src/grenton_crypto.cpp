// Frame cryptography of the CLU protocol without an own AES (F-10, D-12, see grenton_crypto.h): key mixing, data
// mangling, PKCS#7 padding and seal/open over the injected AesCbc. Pure logic, tested natively.

#include "grenton_crypto.h"

#include <cstdint>
#include <cstring>

namespace grenton::proto
{
namespace
{

// True when the byte ranges [a, a+a_len) and [b, b+b_len) share at least one byte; empty or null ranges never overlap.
bool ranges_overlap(const uint8_t *a, size_t a_len, const uint8_t *b, size_t b_len)
{
  if (a == nullptr || b == nullptr || a_len == 0 || b_len == 0)
  {
    return false;
  }
  const auto a0 = reinterpret_cast<uintptr_t>(a);
  const auto b0 = reinterpret_cast<uintptr_t>(b);
  return a0 < b0 + b_len && b0 < a0 + a_len;
}

// Nachodzenie inne niż dokładna równość zakresów. Zapis w miejscu (ten sam
// wskaźnik i ta sama długość) zostaje – algorytm czyta bajt, zanim go nadpisze.
bool partial_overlap(const uint8_t *in, size_t in_len, const uint8_t *out, size_t out_len)
{
  if (in == nullptr || out == nullptr || in_len == 0 || out_len == 0)
  {
    return false;
  }
  if (in == out && in_len == out_len)
  {
    return false;
  }
  return ranges_overlap(in, in_len, out, out_len);
}

// True when key and IV are one AES block (16 B) each.
bool key_iv_ok(std::span<const uint8_t> key, std::span<const uint8_t> iv)
{
  return key.size() == kAesBlock && iv.size() == kAesBlock;
}

// Length of `plain_len` bytes after PKCS#7 padding: always at least one pad byte, a whole number of blocks.
size_t padded_size(size_t plain_len)
{
  return (plain_len / kAesBlock + 1) * kAesBlock;
}

} // namespace

// Crypt_genSecretKey: mixes the 8-character secret into the 16-byte `base` and writes the key to `out`; false (out
// untouched) when `out` partly overlaps an input.
bool mix(std::span<const uint8_t, kAesBlock> base, std::span<const uint8_t, kSecretLength> secret,
         std::span<uint8_t, kAesBlock> out)
{
  if (partial_overlap(base.data(), base.size(), out.data(), out.size()) ||
      partial_overlap(secret.data(), secret.size(), out.data(), out.size()))
  {
    return false;
  }
  for (size_t i = 0; i < kSecretLength; ++i)
  {
    out[i] = static_cast<uint8_t>(base[i] ^ secret[i]);
    out[kSecretLength + i] = static_cast<uint8_t>(base[kSecretLength + i] ^ secret[kSecretLength - 1 - i]);
  }
  return true;
}

// Crypt_MangleData on signed bytes (Java remainder) from `data` into `out` of the same size; in place allowed, false on
// a size mismatch or a partial overlap.
bool mangle(std::span<const uint8_t> data, std::span<uint8_t> out)
{
  if (out.size() != data.size())
  {
    return false;
  }
  if (partial_overlap(data.data(), data.size(), out.data(), out.size()))
  {
    return false;
  }
  if (data.empty())
  {
    return true;
  }

  // Operacje na int8: reszta z dzielenia liczby ujemnej jest ujemna (Java byte,
  // dzielenie C++11 w stronę zera). uint8_t % dałby inny materiał discovery.
  int prev = static_cast<int8_t>(static_cast<uint8_t>(data[0] ^ data[data.size() - 1]));
  out[0] = static_cast<uint8_t>(prev);
  for (size_t i = 1; i < data.size(); ++i)
  {
    const int x = static_cast<int8_t>(data[i]);
    const int product = (1 + (prev % 13)) * (1 + (x % 19));
    prev = static_cast<int8_t>(static_cast<uint8_t>(product));
    out[i] = static_cast<uint8_t>(prev);
  }
  return true;
}

// Copies `plain` into `out` and appends the PKCS#7 padding; `written` = padded length.  false when `out` is too small
// or the ranges overlap (`written` stays 0).
bool pkcs7_pad(std::span<const uint8_t> plain, std::span<uint8_t> out, size_t &written)
{
  written = 0;
  const size_t total = padded_size(plain.size());
  if (out.size() < total || ranges_overlap(plain.data(), plain.size(), out.data(), out.size()))
  {
    return false;
  }
  if (!plain.empty())
  {
    std::memcpy(out.data(), plain.data(), plain.size());
  }
  const auto pad = static_cast<uint8_t>(total - plain.size());
  for (size_t i = plain.size(); i < total; ++i)
  {
    out[i] = pad;
  }
  written = total;
  return true;
}

// Checks and strips the PKCS#7 padding of `data` (no copy): Ok with the length without padding, BadPadding with the
// whole length, BadLength with 0.
UnpadResult pkcs7_unpad(std::span<const uint8_t> data)
{
  if (data.empty() || data.size() % kAesBlock != 0)
  {
    return UnpadResult{PadStatus::BadLength, 0};
  }
  const auto pad = data.back();
  if (pad < 1 || pad > kAesBlock)
  {
    return UnpadResult{PadStatus::BadPadding, data.size()};
  }
  for (size_t i = data.size() - pad; i < data.size(); ++i)
  {
    if (data[i] != pad)
    {
      return UnpadResult{PadStatus::BadPadding, data.size()};
    }
  }
  return UnpadResult{PadStatus::Ok, data.size() - pad};
}

// Pads `plain` into `out` and encrypts it in place with AES-CBC; Ok with a whole number of blocks, Failed on bad
// key/IV, small buffer, overlapping ranges or an AES error.
CryptResult seal(AesCbc &aes, std::span<const uint8_t> key, std::span<const uint8_t> iv, std::span<const uint8_t> plain,
                 std::span<uint8_t> out)
{
  if (!key_iv_ok(key, iv))
  {
    return CryptResult{CryptStatus::Failed, 0};
  }
  // Pad pisze do `out`, a potem szyfr idzie w miejscu. Nachodzące zakresy
  // zepsułyby jawną treść w trakcie kopiowania.
  if (ranges_overlap(plain.data(), plain.size(), out.data(), out.size()))
  {
    return CryptResult{CryptStatus::Failed, 0};
  }
  size_t padded = 0;
  if (!pkcs7_pad(plain, out, padded))
  {
    return CryptResult{CryptStatus::TooSmall, 0};
  }
  if (!aes.encrypt(key, iv, out.first(padded), out.first(padded)))
  {
    return CryptResult{CryptStatus::Failed, 0};
  }
  return CryptResult{CryptStatus::Ok, padded};
}

// Decrypts `cipher` into `out` and strips the padding; BadLength for a size that is not whole blocks, BadPadding keeps
// the raw bytes in `out`, Failed on bad key/IV, overlap or an AES error.
CryptResult open(AesCbc &aes, std::span<const uint8_t> key, std::span<const uint8_t> iv,
                 std::span<const uint8_t> cipher, std::span<uint8_t> out)
{
  if (!key_iv_ok(key, iv))
  {
    return CryptResult{CryptStatus::Failed, 0};
  }
  if (cipher.empty() || cipher.size() % kAesBlock != 0)
  {
    return CryptResult{CryptStatus::BadLength, 0};
  }
  if (ranges_overlap(cipher.data(), cipher.size(), out.data(), out.size()))
  {
    return CryptResult{CryptStatus::Failed, 0};
  }
  if (out.size() < cipher.size())
  {
    return CryptResult{CryptStatus::TooSmall, 0};
  }
  if (!aes.decrypt(key, iv, cipher, out.first(cipher.size())))
  {
    return CryptResult{CryptStatus::Failed, 0};
  }
  const UnpadResult unpadded = pkcs7_unpad(out.first(cipher.size()));
  if (unpadded.status == PadStatus::BadLength)
  {
    return CryptResult{CryptStatus::BadLength, 0};
  }
  if (unpadded.status == PadStatus::BadPadding)
  {
    return CryptResult{CryptStatus::BadPadding, cipher.size()};
  }
  return CryptResult{CryptStatus::Ok, unpadded.size};
}

// True for exactly 8 ASCII characters 0x21-0x7E (D-12).
bool secret_valid(std::string_view text)
{
  if (text.size() != kSecretLength)
  {
    return false;
  }
  for (const char ch : text)
  {
    const auto c = static_cast<unsigned char>(ch);
    if (c < kSecretMinChar || c > kSecretMaxChar)
    {
      return false;
    }
  }
  return true;
}

} // namespace grenton::proto
