#pragma once

// Grenton volumes per Object Manager identity.  openClu is one of two devices, the CLU (CLU_ZWAVE_2) or the
// GATE MODBUS (CLU_GATE_MODBUS), chosen by the setting grenton_identity at boot; each real device has its own file
// system, so the a: and m: volumes (and their `format` labels) of one identity must not be run or changed by the
// other (a CLU project's MAIN.LUA under the GATE classes ends at once and is renamed BAD_M.LUA).  The live volumes
// stay at /a and /m; the other identity's are kept under /identity/<name>/.  A marker file names the identity the
// live volumes belong to.  At boot, when the marker names another identity, every entry is swapped:
//   1. a live entry that is an empty directory is removed (core_fs recreates /a and /m at every mount, also after
//      an interrupted swap moved the real one away);
//   2. the live entry goes to the old identity's stash unless that stash already exists (then the live one is
//      already the new identity's, moved by an interrupted swap);
//   3. the new identity's stash becomes the live entry when there is no live one;
// then the marker is rewritten.  Every step is a rename, so a power loss at any point leaves a state the next boot
// finishes.  A missing marker (first boot with this version) makes the live volumes the current identity's.
//
// Threads: any (pure functions, no state).

#include <cstddef>

namespace clu_volume_owner
{

// Live directories of the CLU volumes a: and m: (one source for every path built on them).
inline constexpr const char kVolumeDirA[] = "/a";
inline constexpr const char kVolumeDirM[] = "/m";
// File system entries of one identity: the volumes and the label files of `format`.
inline constexpr const char *kEntries[] = {kVolumeDirA, kVolumeDirM, "/label_a", "/label_m"};
inline constexpr std::size_t kEntryCount = sizeof kEntries / sizeof kEntries[0];
// Marker naming the identity of the live entries, its temporary copy, and the stash directory.
inline constexpr const char *kOwnerPath = "/volumes_owner";
inline constexpr const char *kOwnerTmpPath = "/volumes_owner.tmp";
inline constexpr const char *kStashRoot = "/identity";
// Longest identity name kept in the marker (with the NUL).
inline constexpr std::size_t kNameCap = 16;

// What the boot does with the live entries.
enum class Plan
{
  Keep,  // the marker names the current identity
  Claim, // no marker: the live entries become the current identity's (marker written, nothing moved)
  Swap,  // the marker names another identity: swap every entry, then rewrite the marker
};

// Plan for marker text `stored` (nullptr or "" = no marker; a trailing line end is ignored) and identity `current`.
Plan plan(const char *stored, const char *current);

// Builds "/identity/<identity><entry>" in `dst`; false when it does not fit or a text is missing or empty.
bool stash_path(char *dst, std::size_t cap, const char *identity, const char *entry);

// State of one entry before its swap step.
struct EntryState
{
  bool live_exists = false;
  bool live_empty_dir = false; // the live entry is a directory without entries
  bool old_stash_exists = false;
  bool new_stash_exists = false;
};

// Renames of one swap step, in this order.
struct EntryActions
{
  bool remove_live = false;  // remove the empty live directory
  bool live_to_old = false;  // rename the live entry to the old identity's stash
  bool new_to_live = false;  // rename the new identity's stash to the live entry
};

// The swap step of one entry (rules 1-3 of the header).
EntryActions entry_actions(const EntryState &state);

} // namespace clu_volume_owner
