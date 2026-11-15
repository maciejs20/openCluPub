#pragma once

// Board status: at boot gathers the chip facts once (chip model and revision, physical flash, flash size of the image
// header, end of the last partition, PSRAM found), runs the boot check of lib/core/board_spec (board_check.h)
// against the variant this image was built for, logs one line per result and keeps the report.  /api/status
// ("board", "hw.chip_rev"), /health/ready ("board") and the mounting of LittleFS and the core dump read it.
//
// init() once in setup(), before supervisor::early_init() (the core dump) and core_fs::init(); every getter from
// any task afterwards (the data does not change after init()).

#include <esp_partition.h>

#include <cstdint>

#include "board_check.h"

namespace board_status
{

// Gathers the facts and runs the check; a second call does nothing.
void init();

// The boot check report (empty before init()).
const board_model::CheckReport &report();

// The chip facts found at boot (zeros before init()).
const board_model::BootFacts &facts();

// Chip revision of esp_chip_info (major * 100 + minor), 0 before init().
uint16_t chip_rev();

// Build env name of this image (OPENCLU_ENV from scripts/build/board_features.py).
const char *env();

// True when `part` ends within the usable flash (it can be mounted); false for nullptr.
bool partition_usable(const esp_partition_t *part);

} // namespace board_status
