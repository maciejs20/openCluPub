#pragma once

// Hand-over of the hi-res OLED font bitmaps from the asset partition to lib/smartpanel/smartpanel_oled (D-47). Internal
// to the assets module (not an API for the rest of the firmware): register_hires_fonts() is called when an image is
// opened (assets::init() in setup before the ui task starts, or after an accepted upload while the reader gate is
// closed), clear_hires_fonts() before an upload unmaps the partition.

#include "asset_image.h"

namespace assets
{

// Font sizes the firmware expects in the image (font/hires1..3).
inline constexpr int kHiResFontSizes = 3;

// Registers every hi-res size whose entry is usable and has the generated size; returns the sizes in use.  The
// name of the first missing or refused entry goes to `first_bad` when it is still empty.  Logs each refusal.
int register_hires_fonts(char (&first_bad)[asset_image::kNameBytes]);

// Unregisters every hi-res size: the OLED text falls back to the low-res font (the font pointers are atomics, any
// task).  Before the partition is unmapped for an upload.
void clear_hires_fonts();

} // namespace assets
