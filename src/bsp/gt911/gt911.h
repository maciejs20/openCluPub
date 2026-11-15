#pragma once

// Kontroler dotyku GT911 (I2C, linia INT na GPIO4, reset przez CH422G EXIO1).
//
// Odczyt odpytywaniem (bez przerwań): zadanie UI czyta stan co obieg pętli.
// Linia INT jest używana tylko do wybudzania z głębokiego snu.

#include <cstdint>

namespace gt911
{

struct Point
{
  uint16_t x;
  uint16_t y;
  uint16_t size;
  uint8_t id;
};

constexpr uint8_t kMaxPoints = 5;

struct Info
{
  char product_id[5]; // "911"
  uint16_t firmware;
  uint16_t x_max;
  uint16_t y_max;
  uint8_t address;
};

// Reset z wyborem adresu 0x5D i odczyt identyfikatora. Wymaga ch422g::init().
bool init();
// True after a successful init(); any task.
bool ready();
const Info &info();

// Outcome of one read().
enum class ReadResult : uint8_t
{
  Error,    // not started or an I2C error: the touch state is unknown
  NotReady, // no new frame since the last read: the touch state is unchanged
  Frame,    // a new frame; `count` points (0 = nothing touches)
};

// Reads the current points (ui task); `count` = points of a new frame.  See ReadResult.
ReadResult read(Point *points, uint8_t max_points, uint8_t &count);

// Poziom linii INT w spoczynku (bez dotyku) – zależy od konfiguracji
// fabrycznej GT911. Do wyboru zbocza wybudzenia z głębokiego snu.
// Wynik: 0 / 1, albo -1 gdy linia zmienia się w trakcie pomiaru (ktoś dotyka).
int int_idle_level(uint32_t sample_ms);

} // namespace gt911
