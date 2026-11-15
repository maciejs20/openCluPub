#pragma once

// Autotest panelu – szybkie sprawdzenie sprzętu i konfiguracji systemu.
// Uruchamiany z WWW (POST /api/selftest) i z ekranu (zakładka Diagnostyka).
// Trwa < 1 s; korzysta z I2C pod muteksem magistrali, więc można go wołać
// z dowolnego zadania (nie z przerwań).

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

namespace diag
{

enum class Result : uint8_t
{
  Pass = 0,
  Warn,
  Fail,
};

const char *result_name(Result r);

struct Check
{
  const char *name;
  Result result;
  char detail[72];
};

constexpr size_t kMaxChecks = 16;

struct Report
{
  Check checks[kMaxChecks];
  size_t count = 0;
  uint32_t duration_ms = 0;
  Result overall = Result::Pass;
};

void run(Report &out);
void to_json(const Report &report, JsonObject out);

} // namespace diag
