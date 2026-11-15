#pragma once

// NVS store of the SmartPanel flash copy (docs/tfbus-spec.md §5.1, deviation A-118: the module's flash rows
// 0x1FB..0x1FE as one NVS blob, the same contents and write rule, another medium).  Internal to src/tfbus/.
//
// The tfbus task never writes NVS (a write blocks for milliseconds): it puts a new image into the one slot and the
// app loop (store_step, priority 1) writes it.  Hand-off: one PSRAM slot and an SRAM atomic state.  Free: only the
// tfbus task may fill the slot; Posted: only the app loop reads it, then sets Free again.  Plain loads and stores
// (one writer per transition), no RMW.
//
// Threads: init() and read() from setup() before the tfbus task starts; slot() and post() only from the tfbus task;
// write_step() only from the app loop; state() from any task.

#include <cstddef>
#include <cstdint>

#include "tfbus_snapshot.h"

namespace tfbus::store
{

// NVS namespace and key of the copy.
inline constexpr char kNamespace[] = "tfbus";
inline constexpr char kCopyKey[] = "sp_copy";

// Allocates the slot of `len` bytes (PSRAM, once); false without memory (logged).
bool init(std::size_t len);

// Reads the stored copy into the slot once and logs what it found; the slot is Free afterwards.  Stored: the slot
// holds the copy (read it with slot_bytes() before the task starts).
status::CopyRead read();

// The slot's bytes (nullptr before init()).
const uint8_t *slot_bytes();

// tfbus task: the slot to fill when it is Free, nullptr while a write is pending (or before init()).
uint8_t *slot();

// tfbus task: the filled slot is handed to the app loop.
void post();

// App loop: writes a posted slot into NVS and frees it; logs each write result once.
void write_step();

// The store figures for the snapshot.
status::CopyStore state();

}  // namespace tfbus::store
