#pragma once

// Asset image of the "assets" flash partition (decision D-47, docs/architektura.md): the hi-res OLED fonts and
// the skin JPEGs, built by scripts/build/build_assets.py into bin/assets.bin and read in place through a flash mapping,
// so they are not part of the firmware rodata that the SDK copies to PSRAM.
//
// Layout (little endian):
//   header, kHeaderBytes:   u32 magic "PGAS", u16 version, u16 entry count, u32 header bytes (header + table),
//                           u32 image bytes, u32 CRC32 of the entry table, 12 reserved bytes (zero)
//   entry table, count x kEntryBytes: char name[kNameBytes] (NUL padded), u32 offset, u32 size, u32 CRC32
//   data: each entry at its offset (aligned to kDataAlign), inside the image.
// CRC32 is the IEEE/zlib one (Python zlib.crc32).
//
// Pure functions without hardware; any task.  Invariant: parse() accepts an image only when every entry lies
// inside it, so entry_at()/find() on an accepted header never point outside the `avail` bytes given to parse().

#include <cstddef>
#include <cstdint>

namespace asset_image
{

// "PGAS" read as a little-endian u32.
inline constexpr std::uint32_t kMagic = 0x53414750u;
// Format version the firmware expects; scripts/build/build_assets.py writes the same number.
inline constexpr std::uint16_t kVersion = 1;
inline constexpr std::size_t kHeaderBytes = 32;
inline constexpr std::size_t kEntryBytes = 40;
inline constexpr std::size_t kNameBytes = 28;
inline constexpr std::size_t kMaxEntries = 32;
inline constexpr std::size_t kDataAlign = 16;

// Result of a check; error_code() gives its API text.
enum class Error : std::uint8_t
{
  None,
  TooSmall,     // fewer bytes than the header
  BadMagic,     // not an asset image (e.g. an erased partition: 0xFF)
  BadVersion,   // another format version than kVersion
  BadCount,     // no entries or more than kMaxEntries
  BadHeader,    // header bytes do not match the entry count
  BadImageSize, // image larger than the bytes available or smaller than its header
  BadTableCrc,  // entry table damaged
  BadEntry,     // a name not terminated or empty, or data outside the image
  BadEntryCrc,  // data of an entry damaged
  TooLarge,     // upload: the image is larger than the partition
  SizeMismatch, // upload: the body length differs from the image size in the header
};

// Header fields of an accepted image (version also of a refused one, when the magic matched).
struct Header
{
  std::uint16_t version = 0;
  std::uint16_t count = 0;
  std::uint32_t header_bytes = 0;
  std::uint32_t image_bytes = 0;
  std::uint32_t table_crc = 0; // CRC32 of the entry table: covers every entry CRC, so it identifies the content
};

// One entry of the table.
struct Entry
{
  char name[kNameBytes] = {};
  std::uint32_t offset = 0;
  std::uint32_t size = 0;
  std::uint32_t crc32 = 0;
};

// CRC32 (IEEE, reflected, as zlib) of `n` bytes, continuing from `crc` (0 for a new sum).
std::uint32_t crc32(const std::uint8_t *data, std::size_t n, std::uint32_t crc = 0);

// Checks the header and the entry table of the image at `data` (`avail` readable bytes) and fills `out`.
// The entry data CRCs are not checked here (verify_entry()).  Returns Error::None when accepted.
Error parse(const std::uint8_t *data, std::size_t avail, Header &out);

// Check of an upload (POST /api/ota/assets) before anything is erased: `first` is the first received chunk
// (`fill` bytes), `total` the body length, `partition_bytes` the size of the target partition.  The header and the
// whole entry table must lie in `first` (at most kHeaderBytes + kMaxEntries * kEntryBytes bytes); the entries are
// bounds-checked against `total`, which must equal the image size of the header and fit the partition.  Fills
// `out` like parse() (the version also on BadVersion).  Returns Error::None when the upload may start.
Error check_upload(const std::uint8_t *first, std::size_t fill, std::size_t total, std::size_t partition_bytes,
                   Header &out);

// HTTP status of a refused upload: 413 for TooLarge, 400 for every other refusal (200 for None).
int upload_http_status(Error e);

// Polish reason of a refused or failed upload for the API answer and the page, into `out` (`n` bytes, always
// terminated); `found` is the format version of the image (named for BadVersion together with kVersion).
void upload_error_text(Error e, std::uint16_t found, char *out, std::size_t n);

// Entry `index` of an accepted image into `out`; false when `index` >= the entry count.
bool entry_at(const std::uint8_t *data, const Header &h, std::size_t index, Entry &out);

// Compares the CRC32 of the data of `e` (of an accepted image) with the table: None or BadEntryCrc.
Error verify_entry(const std::uint8_t *data, const Entry &e);

// Full check of a received upload held whole in memory (`n` bytes at `data`) before anything is erased: header and
// table (parse()), image size equal to `n`, and the CRC of every entry.  Fills `out` like parse().  Returns
// Error::None when the image may be written; SizeMismatch when the header names another size, BadEntryCrc for damaged
// entry data, the parse() error otherwise (a truncated upload: BadImageSize or TooSmall).
Error verify_image(const std::uint8_t *data, std::size_t n, Header &out);
// Entry named `name` of an accepted image into `out`; false when there is none (or `name` is null).
bool find(const std::uint8_t *data, const Header &h, const char *name, Entry &out);

// State of the asset partition after the start check (firmware src/assets/, /api/status "assets.state").
enum class State : std::uint8_t
{
  NotChecked,  // the check has not run (before setup, or a build without it)
  Ok,          // image accepted, every entry CRC good, all hi-res fonts in use
  NoPartition, // the partition table has no "assets" partition (old table: flash over USB)
  MapFailed,   // esp_partition_mmap failed
  Invalid,     // parse() refused the image (not flashed, other version, damaged header)
  Damaged,     // some entries failed their CRC and are not used
  Incomplete,  // a hi-res font entry is missing or of another size than the firmware expects
  Updating,    // an upload rewrites the partition: nothing of it is in use until the written image is checked
};

// Result of the start check from its steps: no partition, mapping failed, parse error, number of entries with
// a bad CRC, number of hi-res font sizes in use (of `fonts_expected`).  The first failing step wins.
State decide(bool partition_found, bool mapped, Error parse_error, std::uint32_t bad_entries, int fonts_ready,
             int fonts_expected);

// Hi-res font sizes the start check requires (`fonts_expected` of decide()): all `hires_sizes` on a board with the
// SmartPanel screen, which registers them; none without it, where no font is registered and none is missing.
int fonts_expected(bool smartpanel, int hires_sizes);

// True when an uploaded image may be put into use: Ok, or Incomplete (a valid image whose hi-res fonts belong to
// another firmware build - kept in use like at start).  Every other state means the write failed: the upload is
// refused.
bool upload_accepted(State s);

// API text of `s`: "not_checked", "ok", "no_partition", "map_failed", "invalid", "damaged", "incomplete",
// "updating".
const char *state_code(State s);

// API text of `e`: "ok", "too_small", "bad_magic", "bad_version", "bad_count", "bad_header", "bad_image_size",
// "bad_table_crc", "bad_entry", "bad_entry_crc", "too_large", "size_mismatch".
const char *error_code(Error e);

} // namespace asset_image
