#pragma once

// Tree names of the module elements (docs/grenton.md F-45), internal to the grenton module.  After
// every script load the grenton task parses the `-- NAME_IO` comments of om.lua and names the module
// elements of the engine (its tree_names::ElementSource) with them; the result is a table (SN, class,
// number) -> tree name that other tasks look up through grenton::find_element_name().  Engine-neutral.
//
// Threads: init_element_names(), publish_element_names() and retry_element_names() only from the grenton
// task; the table is read by any task under the module mutex (grenton.h).  Invariant: the table always
// belongs to the scripts loaded now (cleared at the start of every load; a table held back by a busy lock
// is published on the next loop pass).

#include <cstddef>

#include "tftp_server.h"
#include "tree_names.h"

namespace grenton::internal
{

// Creates the mutex.  Grenton task, at start, before the first script load.
void init_element_names();

// Rebuilds the table from om.lua read through `om` and the elements the engine lists through `source` with `ctx`
// (`source` or `om` nullptr = scripts not loaded or no file: the table is emptied) and its counters
// (grenton::element_names_stats()).  The file is read twice in chunks of cfg::kGrentonTreeNamesChunkBytes on the
// task stack (tree_names::Collector, no copy of the file): the first pass counts the `NAME_IO` pairs, the second fills
// the pair table of that many rows (at most cfg::kGrentonTreeNamesMax).
// The table is allocated for this load with one row per named element and replaces the previous one; the parsed pairs
// exist only during the call.  The caller closes `om`.  Without memory the names stay empty (logged).  When the names
// lock is busy the new table is kept pending (the old names stay readable) until retry_element_names() publishes it.
// Grenton task only.
void publish_element_names(tree_names::ElementSource source, void *ctx, tftp::Reader *om);

// Publishes a table left pending by a busy lock (no-op when nothing is pending).  Called every loop pass.  Grenton
// task only.
void retry_element_names();

} // namespace grenton::internal
