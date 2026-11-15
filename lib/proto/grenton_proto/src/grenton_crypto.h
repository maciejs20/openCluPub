#pragma once

// Kryptografia ramek CLU bez własnego AES (F-10, D-12).
//
// Czysta funkcja: brak stanu, wolno wołać z dowolnego wątku. Szyfr dostarcza
// AesCbc – w firmware mbedTLS, w testach natywnych implementacja FIPS-197.
// Stałe fabryczne (cP/cQ/cR) tu nie występują; mix dostaje bazę od wywołującego.
//
// Zła długość szyfrogramu i złe dopełnienie PKCS#7 to osobne wyniki. CLU przy
// złej długości milczy, przy złym dopełnieniu i tak liczy odpowiedź (DISC 3.4,
// crypto.js decrypt). Wywołujący musi dostać surowe bajty także przy złym
// dopełnieniu – discovery bierze z nich pierwsze 31 B.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace grenton::proto
{

constexpr size_t kAesBlock = 16;
constexpr size_t kSecretLength = 8;
constexpr uint8_t kSecretMinChar = 0x21;
constexpr uint8_t kSecretMaxChar = 0x7e;

enum class PadStatus : uint8_t
{
  Ok = 0,
  BadLength,
  BadPadding,
};

enum class CryptStatus : uint8_t
{
  Ok = 0,
  BadLength,
  BadPadding,
  TooSmall,
  Failed,
};

struct CryptResult
{
  CryptStatus status = CryptStatus::Failed;
  size_t size = 0;
};

struct UnpadResult
{
  PadStatus status = PadStatus::BadLength;
  size_t size = 0;
};

// Szyfruje i odszyfrowuje całe bufory CBC (wielokrotność bloku). Klucz i IV
// mają po 16 B. Wejście i wyjście mogą być tym samym buforem.
class AesCbc
{
public:
  AesCbc() = default;
  virtual ~AesCbc() = default;
  AesCbc(const AesCbc &) = delete;
  AesCbc &operator=(const AesCbc &) = delete;

  virtual bool encrypt(std::span<const uint8_t> key, std::span<const uint8_t> iv, std::span<const uint8_t> plain,
                       std::span<uint8_t> out) = 0;
  virtual bool decrypt(std::span<const uint8_t> key, std::span<const uint8_t> iv, std::span<const uint8_t> cipher,
                       std::span<uint8_t> out) = 0;
};

// Klucz prywatny: bajty 0..7 = base[i] XOR secret[i], bajty 8..15 = base[8+i] XOR secret[7-i].
// Hasło nie jest rozszerzane do 16 B (Crypt_genSecretKey).
// false, gdy `out` częściowo nachodzi na `base` albo `secret` (odczyt w trakcie zapisu).
// Ten sam bufor co `base` jest dozwolony. Przy false `out` nie jest ruszany.
bool mix(std::span<const uint8_t, kAesBlock> base, std::span<const uint8_t, kSecretLength> secret,
         std::span<uint8_t, kAesBlock> out);

// Crypt_MangleData na bajtach ze znakiem (reszta z dzielenia jak w Javie).
// `out` musi mieć ten sam rozmiar co `data`. Pusty bufor jest poprawny.
// false przy częściowym nachodzeniu; ten sam zakres (zapis w miejscu) jest dozwolony.
bool mangle(std::span<const uint8_t> data, std::span<uint8_t> out);

// Dopisuje co najmniej jeden bajt dopełnienia. false – bufor za mały albo zakresy
// się pokrywają (wtedy `written` zostaje 0). Nie alokuje.
bool pkcs7_pad(std::span<const uint8_t> plain, std::span<uint8_t> out, size_t &written);

// Nie kopiuje bajtów. Przy Ok `size` to długość bez dopełnienia. Przy BadPadding
// `size` to długość całego bufora – surowe bajty zostają u wywołującego. Przy
// BadLength `size` jest 0.
UnpadResult pkcs7_unpad(std::span<const uint8_t> data);

// Size of the ciphertext of `plain` bytes: PKCS#7 adds 1..16 bytes up to the next whole block.
constexpr size_t sealed_size(size_t plain)
{
  return (plain / kAesBlock + 1) * kAesBlock;
}

// Largest plain text whose ciphertext (sealed_size) fits `cap` bytes; 0 also when `cap` holds no whole block (the
// caller then cannot seal anything and checks `cap` itself).
constexpr size_t max_sealable_plain(size_t cap)
{
  return cap < kAesBlock ? 0 : (cap / kAesBlock) * kAesBlock - 1;
}

// PKCS#7 + AesCbc::encrypt do bufora wywołującego. Zakresy `plain` i `out` nie
// mogą się pokrywać. Przy Ok `size` jest wielokrotnością bloku.
CryptResult seal(AesCbc &aes, std::span<const uint8_t> key, std::span<const uint8_t> iv,
                 std::span<const uint8_t> plain, std::span<uint8_t> out);

// AesCbc::decrypt + sprawdzenie PKCS#7. Przy Ok w `out` leży jawny tekst (`size`
// bez dopełnienia; za nim zostaje reszta bloku). Przy BadPadding `size` = długość
// szyfrogramu i `out` zawiera surowe bajty po odszyfrowaniu. Przy BadLength nic
// nie zapisuje. Nachodzące `cipher` i `out` – także ten sam bufor – dają Failed,
// bo odszyfrowanie pisze do `out` i nie może równocześnie czytać stamtąd szyfrogramu.
CryptResult open(AesCbc &aes, std::span<const uint8_t> key, std::span<const uint8_t> iv,
                 std::span<const uint8_t> cipher, std::span<uint8_t> out);

// Dokładnie 8 znaków ASCII 0x21–0x7E (D-12). Inne kodowanie dałoby inne bajty
// niż getBytes() OM przy tym samym tekście.
bool secret_valid(std::string_view text);

} // namespace grenton::proto
