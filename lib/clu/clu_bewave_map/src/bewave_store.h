// Persisted beWave mapping, format v1 (docs/gate-alarm/alarm.md 3.3): `v`, `hub`, `zones` and `scenes`
// (`nr`, `sn` as text, `name`), `devices` (`id`, `name`, `type`, `in` = "violation" / "input_state" / null, `out`).
// Only numbered profiles and scenes are written; a profile or scene seen without sn is written with `"sn":null` and
// keyed by its name on load. Pure functions over a Table, no file access (the caller writes temp + rename); any task.
#pragma once

#include "bewave_table.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace bewave_map
{

// Store format version written and accepted.
inline constexpr int kStoreVersion = 1;

// Result of load_json.
enum class LoadResult : std::uint8_t
{
  Ok,
  Damaged, // not JSON, unknown v, wrong types, Nr out of range, duplicate Nr/sn/id or over capacity; table empty
};

// Serialises `table` into `out` (NUL-terminated); `len` = bytes without the NUL. False when it does not fit `cap`.
bool write_json(const Table &table, char *out, std::size_t cap, std::size_t &len);

// Replaces the content of `table` with the stored mapping in `text`; on Damaged the table is left empty.
LoadResult load_json(std::string_view text, Table &table);

} // namespace bewave_map
