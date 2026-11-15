#pragma once

// Own icons of the SmartPanel thermostat page, drawn for this project (not taken from any Grenton file):
//   - mode icon: two arrows chasing each other in a loop, 23 x 14, in place of the module's default mode icon
//     (7.0.6 `acm`, 6.x `chmode`; hypothesis Z-197: the original differs in details),
//   - heat icon: three heat waves over a bar, 11 x 11 (7.0.6 `ah1`, heating active),
//   - cool icon: snowflake, 12 x 12 (7.0.6 `ac1`, cooling active).
// Encoding as IconBitmap: 1 bit per pixel, MSB = left pixel, rows top to bottom, 1 = lit.
// The pictures are shown in the comments ('#' = lit).
//
// Thread safety: constant data; callable from any context.

#include <cstdint>

#include "icon_table.h"

namespace smartpanel_oled
{

// ......###########......
// ....##...........##....
// ...#...............#...
// ..#.................#..
// ..#...............#####
// ..#................###.
// ....................#..
// .......................
// .###...................
// #####...............#..
// ..#.................#..
// ...#...............#...
// ....##...........##....
// ......###########......
inline constexpr std::uint8_t kThermModeIconData[] = {
    0x03, 0xff, 0x80, 0x0c, 0x00, 0x60, 0x10, 0x00, 0x10, 0x20, 0x00, 0x08, 0x20, 0x00, 0x3e,
    0x20, 0x00, 0x1c, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0xf8, 0x00, 0x08,
    0x20, 0x00, 0x08, 0x10, 0x00, 0x10, 0x0c, 0x00, 0x60, 0x03, 0xff, 0x80};

// ...........
// ..#..#..#..
// .#..#..#...
// .#..#..#...
// ..#..#..#..
// ...#..#..#.
// ...#..#..#.
// ..#..#..#..
// .#..#..#...
// ...........
// ###########
inline constexpr std::uint8_t kThermHeatIconData[] = {
    0x00, 0x00, 0x24, 0x80, 0x49, 0x00, 0x49, 0x00, 0x24, 0x80, 0x12, 0x40,
    0x12, 0x40, 0x24, 0x80, 0x49, 0x00, 0x00, 0x00, 0xff, 0xe0};

// .....##.....
// ..#..##..#..
// ...#.##.#...
// ....####....
// #..######..#
// ############
// ############
// #..######..#
// ....####....
// ...#.##.#...
// ..#..##..#..
// .....##.....
inline constexpr std::uint8_t kThermCoolIconData[] = {
    0x06, 0x00, 0x26, 0x40, 0x16, 0x80, 0x0f, 0x00, 0x9f, 0x90, 0xff, 0xf0,
    0xff, 0xf0, 0x9f, 0x90, 0x0f, 0x00, 0x16, 0x80, 0x26, 0x40, 0x06, 0x00};

// Default mode icon of the thermostat page (23 x 14).
inline IconBitmap therm_mode_icon()
{
  return IconBitmap{kThermModeIconData, 23u, 14u, 3u};
}

// Heating-active icon of the thermostat page (11 x 11).
inline IconBitmap therm_heat_icon()
{
  return IconBitmap{kThermHeatIconData, 11u, 11u, 2u};
}

// Cooling-active icon of the thermostat page (12 x 12).
inline IconBitmap therm_cool_icon()
{
  return IconBitmap{kThermCoolIconData, 12u, 12u, 2u};
}

} // namespace smartpanel_oled
