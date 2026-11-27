#pragma once

// Purpose: Storage object (class 44) of CLU 5.15.24 (lStorage_*, N:125096-125440; store FUN_000c8920..FUN_000c9042,
// N:151048-151400; methods at IMG 0x225f8): one user store for the whole CLU with typed boxes kept in openClu's
// hidden snapshot file instead of the CLU GFS flash area, the methods 0 Set, 1 Get, 2 Delete, 3 Erase,
// 4 RegisterFeature, 5 RegisterObjectFeature, the properties 0 Keys and 1 UsedSpace, the events OnChange (0) and
// OnNotStored (1), and the poll of the
// registered user features on every CLU poll tick (ON_STORAGE_TICK) in groups of 25 with the overflow telnet lines.
// Boxes and features are allocated one by one when they are created (PSRAM on the board) and limited by a byte
// budget set by the host (the CLU limit is the unknown GFS size; operator NEW-4 2026-10-14: 64 KB).
// Only from the task that owns the Lua state (grenton).
// Invariants: a key is any bytes up to its first NUL, at most kKeyMax; a value at most kTextMax bytes; the budget
// counts the snapshot record of every box (kRecordHead + key + value) and is never exceeded by a Set or a poll.

#include <cstddef>
#include <cstdint>

#include "storage_store.h"

namespace clu_objects::storage
{

// Limits and snapshot layout of the shared store (clu_engine_core storage_store.h, the one definition).
constexpr std::size_t kKeyMax = grenton::runtime::storage_store::kKeyMax;
constexpr std::size_t kTextMax = grenton::runtime::storage_store::kTextMax;
constexpr int kPollGroup = grenton::runtime::storage_store::kPollGroup;
constexpr std::size_t kRecordHead = grenton::runtime::storage_store::kRecordHead;

// Result of storing one value, as Storage_AddKey returns it to lStorage_SetValue.
enum class SetResult : unsigned char
{
  Stored = 0,    // ret >= 0: OnChange (also for an unchanged value)
  NotStored = 1, // -1 (GFS write failure; openClu: the byte budget or no memory): OnNotStored
  Refused = 2,   // -3 key too long: no event
};

// Event a Set result raises: 0 OnChange, 1 OnNotStored, -1 none (lStorage_SetValue).
int set_event(SetResult result);

// Registers class 44 and its poll tick in the class catalog.
bool register_plugin();
// Sets the byte budget of the store (snapshot records of every box); 0 = no limit (tests without a host).
void set_budget(std::size_t bytes);
// Bytes the boxes take now (snapshot records), for the dashboard and tests.
std::size_t used_bytes();
// GFS usedSpace the boxes would take on the CLU (4 + per box 8 + key + 1 + value; dump:404288-405023), the "used" of
// property 1 UsedSpace.
std::size_t gfs_used_bytes();
// UsedSpace percent like Storage_CheckFreeSpacePercent: (uint32)((float)used * 100.0 / (float)total + 0.5); the
// openClu's total is the byte budget (A-54), 0 gives 0.
std::uint32_t used_space_percent(std::size_t used, std::size_t total);
// Empties the boxes and the registered features and frees them (forget, tests).  Grenton task only.
void clear();

// True when the boxes changed since the last saved snapshot.
bool is_dirty();
// Marks the last snapshot as written to flash.
void note_snapshot_saved();

// Sink, reader and load outcome of the snapshot: those of the shared store.
using WriteFn = grenton::runtime::storage_store::WriteFn;
// Writes the binary snapshot: every box as kind (CLU type byte), key length and value length (u16 little endian),
// key and value, then the CRC-32 of all those bytes (u32 little endian).  false when a write fails.
bool write_snapshot(WriteFn write, void *ud);

using ReadFn = grenton::runtime::storage_store::ReadFn;
using LoadResult = grenton::runtime::storage_store::LoadResult;
// Replaces the boxes with those of a binary snapshot of `size` bytes read through `read`.  Not dirty afterwards.
LoadResult load_snapshot(ReadFn read, void *ud, std::size_t size);
// True when the first byte of a snapshot file belongs to the old text format of versions before 0.2.26 (a type
// letter "b", "i", "n", "s" or "t"); the binary format starts with a kind 0..3.
bool is_text_snapshot(std::uint8_t first);
// Migration of the old text snapshot (one version, NEW-13): replaces the boxes with the lines of `text`
// ("<type> <key> <value>"); unreadable lines are skipped.  Dirty afterwards, so the next save writes the binary
// format.  false without memory.
bool load_text_snapshot(const char *text, std::size_t size);

} // namespace clu_objects::storage
