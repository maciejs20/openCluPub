// Asset image parsing and validation (asset_image.h): little-endian field reads, the table CRC32 and the
// bounds of every entry, the per-entry data CRC, lookup by name, the upload pre-check and its Polish texts.

#include "asset_image.h"

#include <array>
#include <cstdio>
#include <cstring>

namespace asset_image
{
namespace
{

// Byte offsets of the header fields.
constexpr std::size_t kOffVersion = 4;
constexpr std::size_t kOffCount = 6;
constexpr std::size_t kOffHeaderBytes = 8;
constexpr std::size_t kOffImageBytes = 12;
constexpr std::size_t kOffTableCrc = 16;
// Byte offsets of the fields after the name in an entry.
constexpr std::size_t kOffEntryOffset = kNameBytes;
constexpr std::size_t kOffEntrySize = kNameBytes + 4;
constexpr std::size_t kOffEntryCrc = kNameBytes + 8;
// Reflected IEEE polynomial of CRC32.
constexpr std::uint32_t kCrcPoly = 0xEDB88320u;

// 256-entry CRC32 table, built at compile time (1 KB of constants).
constexpr std::array<std::uint32_t, 256> make_crc_table()
{
  std::array<std::uint32_t, 256> t{};
  for (std::uint32_t i = 0; i < 256; ++i)
  {
    std::uint32_t c = i;
    for (int k = 0; k < 8; ++k)
    {
      c = (c & 1u) != 0 ? (kCrcPoly ^ (c >> 1)) : (c >> 1);
    }
    t[i] = c;
  }
  return t;
}
constexpr std::array<std::uint32_t, 256> kCrcTable = make_crc_table();

// Little-endian u16 at `p`.
std::uint16_t rd16(const std::uint8_t *p)
{
  return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

// Little-endian u32 at `p`.
std::uint32_t rd32(const std::uint8_t *p)
{
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

// Reads entry `index` of the table that starts right after the header; no checks.
void read_entry(const std::uint8_t *data, std::size_t index, Entry &out)
{
  const std::uint8_t *p = data + kHeaderBytes + index * kEntryBytes;
  std::memcpy(out.name, p, kNameBytes);
  out.offset = rd32(p + kOffEntryOffset);
  out.size = rd32(p + kOffEntrySize);
  out.crc32 = rd32(p + kOffEntryCrc);
}

// True when the name of `e` is terminated inside its field and not empty, and its data lies between the end of
// the table and the end of the image (64-bit sum: no overflow of offset + size).
bool entry_ok(const Entry &e, const Header &h)
{
  if (e.name[0] == '\0' || std::memchr(e.name, '\0', kNameBytes) == nullptr)
  {
    return false;
  }
  const std::uint64_t end = static_cast<std::uint64_t>(e.offset) + e.size;
  return e.offset >= h.header_bytes && end <= h.image_bytes;
}

// Header field checks in order of the layout (magic, version, count, header size, image size); `data` holds at least
// kHeaderBytes.  Fills `out` field by field as far as the checks pass.
Error parse_header_fields(const std::uint8_t *data, std::size_t avail, Header &out)
{
  if (rd32(data) != kMagic)
  {
    return Error::BadMagic;
  }
  out.version = rd16(data + kOffVersion);
  if (out.version != kVersion)
  {
    return Error::BadVersion;
  }
  out.count = rd16(data + kOffCount);
  if (out.count == 0 || out.count > kMaxEntries)
  {
    return Error::BadCount;
  }
  out.header_bytes = rd32(data + kOffHeaderBytes);
  if (out.header_bytes != kHeaderBytes + out.count * kEntryBytes)
  {
    return Error::BadHeader;
  }
  out.image_bytes = rd32(data + kOffImageBytes);
  if (out.image_bytes < out.header_bytes || out.image_bytes > avail)
  {
    return Error::BadImageSize;
  }
  return Error::None;
}

// Entry table checks of a header that passed parse_header_fields(): the table inside the `readable` bytes, its CRC,
// then every entry's bounds.
Error check_table(const std::uint8_t *data, std::size_t readable, Header &out)
{
  // The table is read below: it must be inside the readable bytes (an upload's first chunk; with readable == avail
  // the image size check already holds).
  if (out.header_bytes > readable)
  {
    return Error::TooSmall;
  }
  out.table_crc = rd32(data + kOffTableCrc);
  if (crc32(data + kHeaderBytes, out.count * kEntryBytes) != out.table_crc)
  {
    return Error::BadTableCrc;
  }
  for (std::size_t i = 0; i < out.count; ++i)
  {
    Entry e;
    read_entry(data, i, e);
    if (!entry_ok(e, out))
    {
      return Error::BadEntry;
    }
  }
  return Error::None;
}

// Header checks, then the table.  `readable` bytes at `data` may be read (the header and the table must lie in them,
// else TooSmall); `avail` is the image size limit.
Error parse_bounded(const std::uint8_t *data, std::size_t readable, std::size_t avail, Header &out)
{
  out = Header{};
  if (data == nullptr || readable < kHeaderBytes || avail < kHeaderBytes)
  {
    return Error::TooSmall;
  }
  const Error header = parse_header_fields(data, avail, out);
  return header != Error::None ? header : check_table(data, readable, out);
}

// Polish sentence of every Error in enum order (upload_error_text); BadVersion is formatted with the versions
// instead.  The header and table faults share one text (the operator rebuilds the image).
constexpr const char *kErrorTexts[] = {
  "obraz assets poprawny",                                  // None
  "plik za krótki – to nie jest obraz assets",              // TooSmall
  "to nie jest obraz assets (brak nagłówka PGAS)",          // BadMagic
  nullptr,                                                  // BadVersion
  "uszkodzony nagłówek albo tabela obrazu assets",          // BadCount
  "uszkodzony nagłówek albo tabela obrazu assets",          // BadHeader
  "rozmiar pliku nie zgadza się z nagłówkiem obrazu assets", // BadImageSize
  "uszkodzony nagłówek albo tabela obrazu assets",          // BadTableCrc
  "uszkodzony nagłówek albo tabela obrazu assets",          // BadEntry
  "zapisany obraz assets ma błędną sumę kontrolną",         // BadEntryCrc
  "obraz assets większy niż partycja assets",               // TooLarge
  "rozmiar pliku nie zgadza się z nagłówkiem obrazu assets", // SizeMismatch
};
static_assert(sizeof kErrorTexts / sizeof kErrorTexts[0] == static_cast<std::size_t>(Error::SizeMismatch) + 1,
              "one text per Error");

} // namespace

// Byte-wise table CRC; the running value is kept inverted between calls like zlib.
std::uint32_t crc32(const std::uint8_t *data, std::size_t n, std::uint32_t crc)
{
  std::uint32_t c = ~crc;
  for (std::size_t i = 0; i < n; ++i)
  {
    c = kCrcTable[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
  }
  return ~c;
}

// The whole image is readable: the table limit and the image limit are both `avail`.
Error parse(const std::uint8_t *data, std::size_t avail, Header &out)
{
  return parse_bounded(data, avail, avail, out);
}

// Partition size first (nothing else matters when it cannot fit), then the header and table of the first chunk
// against the body length, then the exact size.
Error check_upload(const std::uint8_t *first, std::size_t fill, std::size_t total, std::size_t partition_bytes,
                   Header &out)
{
  if (total > partition_bytes)
  {
    out = Header{};
    return Error::TooLarge;
  }
  const Error e = parse_bounded(first, fill < total ? fill : total, total, out);
  if (e != Error::None)
  {
    return e;
  }
  return out.image_bytes == total ? Error::None : Error::SizeMismatch;
}

// Only a partition overflow is "payload too large"; every other refusal is a bad request.
int upload_http_status(Error e)
{
  if (e == Error::None)
  {
    return 200;
  }
  return e == Error::TooLarge ? 413 : 400;
}

// One Polish sentence per cause (kErrorTexts); BadVersion names the found and the expected version.
void upload_error_text(Error e, std::uint16_t found, char *out, std::size_t n)
{
  if (out == nullptr || n == 0)
  {
    return;
  }
  if (e == Error::BadVersion)
  {
    std::snprintf(out, n, "obraz assets w wersji %u, firmware oczekuje wersji %u – użyj assets.bin z tej samej "
                          "kompilacji", static_cast<unsigned>(found), static_cast<unsigned>(kVersion));
    return;
  }
  const auto index = static_cast<std::size_t>(e);
  const char *text = index < sizeof kErrorTexts / sizeof kErrorTexts[0] ? kErrorTexts[index] : nullptr;
  std::snprintf(out, n, "%s", text != nullptr ? text : "nieznany błąd obrazu assets");
}

// Table read of an accepted image.
bool entry_at(const std::uint8_t *data, const Header &h, std::size_t index, Entry &out)
{
  if (index >= h.count)
  {
    return false;
  }
  read_entry(data, index, out);
  return true;
}

// CRC of the entry data against its table value.
Error verify_entry(const std::uint8_t *data, const Entry &e)
{
  return crc32(data + e.offset, e.size) == e.crc32 ? Error::None : Error::BadEntryCrc;
}

// parse(), the exact size, then every entry CRC (see asset_image.h).
Error verify_image(const std::uint8_t *data, std::size_t n, Header &out)
{
  const Error e = parse(data, n, out);
  if (e != Error::None)
  {
    return e;
  }
  if (out.image_bytes != n)
  {
    return Error::SizeMismatch;
  }
  for (std::size_t i = 0; i < out.count; ++i)
  {
    Entry entry;
    if (!entry_at(data, out, i, entry) || verify_entry(data, entry) != Error::None)
    {
      return Error::BadEntryCrc;
    }
  }
  return Error::None;
}

// Linear scan of the table (at most kMaxEntries names).
bool find(const std::uint8_t *data, const Header &h, const char *name, Entry &out)
{
  if (name == nullptr)
  {
    return false;
  }
  for (std::size_t i = 0; i < h.count; ++i)
  {
    read_entry(data, i, out);
    if (std::strncmp(out.name, name, kNameBytes) == 0)
    {
      return true;
    }
  }
  out = Entry{};
  return false;
}

// Steps in the order of the start check.
State decide(bool partition_found, bool mapped, Error parse_error, std::uint32_t bad_entries, int fonts_ready,
             int fonts_expected)
{
  if (!partition_found)
  {
    return State::NoPartition;
  }
  if (!mapped)
  {
    return State::MapFailed;
  }
  if (parse_error != Error::None)
  {
    return State::Invalid;
  }
  if (bad_entries > 0)
  {
    return State::Damaged;
  }
  return fonts_ready < fonts_expected ? State::Incomplete : State::Ok;
}

// Every hi-res size with the SmartPanel screen, none without it.
int fonts_expected(bool smartpanel, int hires_sizes)
{
  return smartpanel ? hires_sizes : 0;
}

// The two states of a usable image.
bool upload_accepted(State s)
{
  return s == State::Ok || s == State::Incomplete;
}

// Text of a state for the API and the log.
const char *state_code(State s)
{
  switch (s)
  {
    case State::NotChecked: return "not_checked";
    case State::Ok: return "ok";
    case State::NoPartition: return "no_partition";
    case State::MapFailed: return "map_failed";
    case State::Invalid: return "invalid";
    case State::Damaged: return "damaged";
    case State::Incomplete: return "incomplete";
    case State::Updating: return "updating";
  }
  return "unknown";
}

// Text for the API and the log.
const char *error_code(Error e)
{
  switch (e)
  {
    case Error::None: return "ok";
    case Error::TooSmall: return "too_small";
    case Error::BadMagic: return "bad_magic";
    case Error::BadVersion: return "bad_version";
    case Error::BadCount: return "bad_count";
    case Error::BadHeader: return "bad_header";
    case Error::BadImageSize: return "bad_image_size";
    case Error::BadTableCrc: return "bad_table_crc";
    case Error::BadEntry: return "bad_entry";
    case Error::BadEntryCrc: return "bad_entry_crc";
    case Error::TooLarge: return "too_large";
    case Error::SizeMismatch: return "size_mismatch";
  }
  return "unknown";
}

} // namespace asset_image
