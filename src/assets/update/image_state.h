#pragma once

// Hand-over between the upload writer of the assets partition (update/image_update.cpp) and the module state
// (assets.cpp: mapping, reader gate, result copy).  Internal to the assets module; the rest of the firmware uses
// assets_update.h.
//
// Threads: the httpd task, one upload at a time (the web OTA lock).  Order of an upload: release_for_update() before
// the first erase, reopen_after_update() after the last write, mark_invalid() when the upload fails after the
// release.  Between release and a successful reopen the reader gate stays closed and the partition unmapped.

#include <esp_partition.h>

#include "asset_image.h"
#include "core/supervisor.h"

namespace assets
{

// The "assets" partition of the partition table, nullptr when the table has none.  Any task.
const esp_partition_t *partition();

// Stops every reader of the mapped partition: clears the hi-res fonts, closes the reader gate, waits up to
// cfg::kAssetsReaderWaitMs for the admitted readers to leave (feeding `wdt`), then unmaps the partition and sets the
// state to "updating".  false when the readers did not leave in time: the image is put back into use unchanged.
bool release_for_update(supervisor::WdtRequestGuard &wdt);

// Maps and checks the written image like the start check (feeding `wdt` per entry) and publishes the result.  An
// accepted image (asset_image::upload_accepted()) is put into use: fonts registered, gate opened, generation()
// advanced.  A refused one is unmapped again, the gate stays closed.  Returns the state of the check; `error` is the
// parse result (Error::BadEntryCrc when entries failed their CRC).
asset_image::State reopen_after_update(supervisor::WdtRequestGuard &wdt, asset_image::Error &error);

// After a failed upload (the header sector is erased): state "invalid" with `error`, nothing in use, gate closed.
void mark_invalid(asset_image::Error error);

} // namespace assets
