#pragma once

// Compile-time switch of the experimental build, read only through the constant below under `if constexpr` or in
// constant expressions (never by #if in other files).  Constants only: use from any task.
//
// OPENCLU_EXPERIMENTAL_BUILD: the RS485 bus, the Modbus channels and the GATE MODBUS identity.  Off unless the build
// sets -DOPENCLU_EXPERIMENTAL_BUILD=1 in its source flags, e.g. from the [private_build] section of a local
// platformio_local.ini (docs/targets.md).  op. 2026-11-27 (Z-991): a public image never sets it; the feature table
// entry "rs485_modbus" of scripts/build/features.py leaves that code out of every other build, and
// board_select::kClass reports the features off (board_model::build_class).

#ifndef OPENCLU_EXPERIMENTAL_BUILD
#define OPENCLU_EXPERIMENTAL_BUILD 0
#endif

namespace experimental_build
{

// True in an experimental build: RS485, Modbus and the GATE MODBUS identity are compiled in where the board has them.
inline constexpr bool kOn = OPENCLU_EXPERIMENTAL_BUILD != 0;

} // namespace experimental_build
