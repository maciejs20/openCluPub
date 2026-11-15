#pragma once

// AES-128-CBC dla ramek Grentona (mbedTLS). Wołać z zadania `grenton`.
// Klucz i IV nie są logowane. Wejście i wyjście mogą być tym samym buforem.

#include "grenton_crypto.h"

namespace grenton
{

class MbedAes final : public proto::AesCbc
{
public:
  bool encrypt(std::span<const uint8_t> key, std::span<const uint8_t> iv, std::span<const uint8_t> plain,
               std::span<uint8_t> out) override;
  bool decrypt(std::span<const uint8_t> key, std::span<const uint8_t> iv, std::span<const uint8_t> cipher,
               std::span<uint8_t> out) override;
};

} // namespace grenton
