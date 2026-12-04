#pragma once

// Wspólna magistrala I2C (GPIO8/9): ekspander CH422G i dotyk GT911.
//
// Z magistrali korzystają różne zadania (UI czyta dotyk, zasilanie przełącza
// podświetlenie, autotest skanuje urządzenia). Każda operacja – także
// wieloetapowa (zapis adresu rejestru + odczyt) – jest wykonywana pod jednym
// muteksem z ograniczonym czasem oczekiwania. Nie wolno używać obiektu Wire
// bezpośrednio poza tym modułem.

#include <cstddef>
#include <cstdint>

namespace i2c_bus
{

enum class Result : uint8_t
{
  Ok = 0,
  Busy,     // magistrala zajęta dłużej niż limit
  Nack,     // urządzenie nie odpowiada
  Error,    // błąd magistrali / limit czasu sprzętu
  NotReady, // magistrala nie została uruchomiona
};

// API text of a Result ("ok", "busy", "nack", "error", "not-ready").
const char *result_name(Result r);

// Creates the mutex and starts the bus; true when it is up.  Called once from bsp::init().
bool init();

// Odpowiedź na adres (do autotestu / wykrywania).
Result probe(uint8_t addr);

// Adresy 7-bitowe dla urządzeń; 0x00–0x07 i 0x78–0x7F zastrzega standard I2C.
constexpr uint8_t kFirstDeviceAddr = 0x08;
constexpr uint8_t kLastDeviceAddr = 0x77;
constexpr size_t kAddrMapBytes = 16; // 128 adresów, bit na adres

// Sprawdza kolejno wszystkie adresy urządzeń; bit `addr % 8` w `found[addr / 8]` = adres
// odpowiada. false = wynik niepełny (magistrala niegotowa, zajęta albo błąd sprzętu – skan
// kończy się na pierwszym takim błędzie, żeby zawieszona magistrala nie kosztowała
// limitu czasu na każdym adresie).
bool scan(uint8_t (&found)[kAddrMapBytes]);

// Zapis surowych bajtów (CH422G: "adres" urządzenia jest rejestrem).
Result write(uint8_t addr, const uint8_t *data, size_t len);

// Zapis 16-bitowego adresu rejestru (big-endian) i danych (GT911).
Result write_reg16(uint8_t addr, uint16_t reg, const uint8_t *data, size_t len);

// Zapis 16-bitowego adresu rejestru i odczyt `len` bajtów (GT911).
Result read_reg16(uint8_t addr, uint16_t reg, uint8_t *out, size_t len);

// Writes an 8-bit register address and reads `len` bytes (repeated START, one mutex hold; PCF85063 RTC).
Result read_reg8(uint8_t addr, uint8_t reg, uint8_t *out, size_t len);

// read_reg8() waiting at most `lock_wait_ms` for the bus (0 = try once; the TCA9554 registers of the expander plugin,
// whose pin sample must not wait).  A busy bus is not counted as an error.
Result read_reg8(uint8_t addr, uint8_t reg, uint8_t *out, size_t len, uint32_t lock_wait_ms);

// Reads `len` bytes (at most 120) from `addr` in one transaction (PCF857x port), waiting at most `lock_wait_ms` for
// the bus (0 = try once: a pin sample must not wait).  A short read is drained and counted as an error.
Result read(uint8_t addr, uint8_t *out, size_t len, uint32_t lock_wait_ms);

// Licznik błędów (diagnostyka).
uint32_t error_count();

} // namespace i2c_bus
