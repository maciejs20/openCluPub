#pragma once

// Purpose: migration of the object settings of versions 0.2.0-0.2.25 (the text file /object-settings.txt of the
// panel, A-46) into the CLU a:\SETTINGS.USR (settings_usr.h), kept for one version (operator NEW-13, 2026-10-14).
// The old file is copied once into one block (PSRAM on the board) before the first start, and every plugin asks
// for its old line at the first update of an object: a line whose FNV-1a baseline hash equals the hash of the
// object's om.lua values gives its runtime values back (the rule of the old file), and the plugin stores them in
// SETTINGS.USR.  The text line format: "<class_id> <key> <hash hex> <state> <payload>", the key being the CLU
// pool index (Scheduler, Thermostat) or the object symbol (Calendar).
// Threads: grenton task only.  Invariant: at most one staged copy; legacy_clear() frees it.

#include <cstddef>
#include <cstdint>

namespace clu_objects::object_settings
{

// LittleFS paths of the old text file and of its temporary file.
inline constexpr const char *kObjectSettingsPath = "/object-settings.txt";
inline constexpr const char *kObjectSettingsTmpPath = "/object-settings.txt.tmp";

// 32-bit FNV-1a hash of `state` (4 bytes) and the text `rule`, the baseline hash of the old file.
std::uint32_t compute_baseline_hash(const char *rule, int state);

// Parses one line "<class_id> <name> <hash hex> <state> [payload]" (separators space or tab, CR/LF at the end
// ignored).  false for a missing or oversized field, a field that is not a number, or a negative class id.
bool parse_entry(const char *line, std::size_t len, int &class_id, char *name_out, std::size_t name_cap,
                 std::uint32_t &baseline_hash, int &state, char *payload_out, std::size_t payload_cap);

// Which old file to read: the main file, else the temporary one left by an interrupted save, else none.
const char *select_object_settings_load_path(bool main_exists, bool tmp_exists);


// Decodes hex text `hex` (even length) into `out`; `len` gets the byte count.  false for an odd length, a non-hex
// digit or more than `cap` bytes.
bool hex_decode(const char *hex, char *out, std::size_t cap, std::size_t &len);

// Line walker: from `offset`, sets `line` and `len` (without the '\n') and moves `offset` past it; false at the end.
bool next_line(const char *text, std::size_t size, std::size_t &offset, const char *&line, std::size_t &len);

// Keeps a copy of the old file text for the migration (replacing an earlier one); false without memory.
bool legacy_stage(const char *text, std::size_t size);
// True while a staged copy exists.
bool legacy_active();
// Finds the line of `class_id` with `key`: its hash, state and payload (copied into `payload`, terminated, at most
// `payload_cap` - 1 bytes).  false when there is no such line or the payload does not fit.
bool legacy_find(int class_id, const char *key, std::uint32_t &hash, int &state, char *payload,
                 std::size_t payload_cap);
// Frees the staged copy (after the first SETTINGS.USR written, or a new start without the old file).
void legacy_clear();

} // namespace clu_objects::object_settings
