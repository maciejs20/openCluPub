#pragma once

// Storage boxes of the panel (class 44, STO99999) in the hidden file /user-storage.txt, for both project engines
// (user_storage_file.cpp over clu_engine_core storage_store.h): the budget and the load at start, the save after a
// change.  Internal to the grenton module.  Threads: grenton task only.  Invariant: the boxes survive project reloads
// like the CLU's GFS; only the start loads them.

#include <cstdint>

namespace grenton::internal
{

// Sets the store budget (cfg::kGrentonStorageMaxBytes) and loads the boxes of the file.  Grenton task, at start,
// after the engine set the store's allocator.
void load_user_storage();
// Saves the boxes when they changed and the conditions are met; a failed save waits for the retry period.
void step_save_storage_snapshot(std::uint32_t now);
// Operator release of blocked saves (Z-874 A3-03): retries keeping the unreadable file aside; with `overwrite` the
// block is lifted also when that fails (the next save replaces the file).  No effect while saves are not blocked.
void release_storage_block(bool overwrite);

} // namespace grenton::internal
