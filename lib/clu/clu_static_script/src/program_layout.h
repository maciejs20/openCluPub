#pragma once

// Layout of the two blocks of a static program (operator 2026-10-19 RAM layout, docs/architektura.md "LITE
// variant"): the names block (objects, user variables, their names) sized by count_names() (name_scan.h), and the
// action pool (event slot references, load list, action records, variable string buffers, anomaly list, then the
// caller's own tail) sized exactly by a counting parse (pool_sizes()).  The caller takes each block from its
// allocator and places the tables on it; nothing here allocates.  Every table starts on an 8-byte boundary.
// Pure logic; any task.

#include <cstddef>
#include <cstdint>

#include "name_scan.h"
#include "static_program.h"

namespace grenton::static_script
{

// Table sizes and bytes of the names block.
struct NamesLayout
{
  std::uint16_t objects = 0;
  std::uint16_t vars = 0;
  std::uint16_t names = 0;
  std::size_t bytes = 0; // 0: no block needed
};
// The names block of `c`, the objects at most `object_cap` (the board's object slots; more are TableFull).
NamesLayout names_layout(const NameCounts &c, std::uint16_t object_cap);
// The names tables on `block` (layout.bytes bytes; nullptr gives empty tables).
Tables place_names(void *block, const NamesLayout &layout);

// Table sizes and bytes of the action pool.
struct PoolLayout
{
  PoolSizes sizes;
  std::uint16_t anomalies = 0; // list entries kept
  std::size_t tail = 0;        // offset of the caller's tail (its queue and waiting bodies)
  std::size_t bytes = 0;       // the whole pool with the tail
};
// The pool of a counting parse: its sizes, the anomaly list of the parse plus `more_anomalies` (reported by the
// caller after the parse) at most `anomaly_cap` entries, and `tail_bytes` of the caller.
PoolLayout pool_layout(const PoolSizes &sizes, std::uint32_t more_anomalies, std::uint16_t anomaly_cap,
                       std::size_t tail_bytes);
// The pool tables on `block` (layout.bytes bytes); the caller's tail is at block + layout.tail.
Tables place_pool(void *block, const PoolLayout &layout);

} // namespace grenton::static_script
