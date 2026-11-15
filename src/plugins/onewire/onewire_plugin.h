#pragma once

// 1-Wire plugin (docs/clu-plugins.md 13): internal interface between the plugin parts and the host tasks.
// Not API for the rest of the firmware (outside the module only plugins/plugins.h).
//
//   onewire_plugin.cpp - the plugin step of the cluio task: driver life cycle of every bus, scan, conversion,
//                        reads, sensor tracking, delivery to grenton, bindings, the view
//   onewire_files.cpp  - /plugins/onewire.json: load at start (cluplug), saved copy, hand-off, bus pins
//   onewire_cal.cpp    - /plugins/onewire-cal.json: the thermometer correction table while ow_calibration is on
//
// Threads: load_config() from the cluplug task once at start; init(), step() and the cal_* functions from the cluio
// task only.

#include <cstdint>

#include "plugins/plugins.h"

namespace plugins::onewire
{

// --- Plugin (cluio task) ---

// Creates the view mutex.  The working state is allocated by step() only while a bus is switched on in the
// configuration (each bus' own state only while that bus is on) and freed when it is switched off (operator
// 2026-10-13).  Called once at the
// start of the cluio task.
void init();

// One step of the plugin (see onewire_plugin.cpp).  Called from every cluio loop.
void step(uint32_t now_ms);

// --- Files (onewire_files.cpp) ---

// Reads /plugins/onewire.json (defaults when missing or invalid), keeps the saved copy, publishes the
// pins the buses take and hands the configuration to the cluio task.  Called once by the cluplug task at
// start, before the ESP32 plugin takes its pins.
void load_config();

// True when a configuration waits for the cluio task (take_pending_config would take it).  Any task.
bool config_pending();

// True and `out` filled when a configuration (the one loaded at start, or one saved from the web page)
// waits for the cluio task.
bool take_pending_config(onewire_model::Config &out);

// True once after onewire_request_scan().  cluio task.
bool take_scan_request();

// --- Thermometer correction (onewire_cal.cpp) ---

// Creates the table mutex and registers the settings listener.  Called by init().
void cal_init();

// Follows a change of the setting ow_calibration or a save of the file: reads the file into a fresh table while on,
// frees the table while off.  Called at the start of every step().
void cal_step();

// Counter that changes with every table change (cached coefficients are looked up again when it moved).
uint32_t cal_generation();

// Coefficients of `rom` in the table (off when the correction is off or the sensor is not listed).
onewire_model::Coeff cal_coeff(const onewire_model::Rom &rom);

} // namespace plugins::onewire
