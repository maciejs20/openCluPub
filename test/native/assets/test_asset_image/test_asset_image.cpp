// Tests of lib/assets/asset_image (D-47): CRC32 against zlib, the fixture written by scripts/build/build_assets.py
// (same layout in Python and C++), every refusal of parse() and verify_entry() on images built here, the upload
// pre-check with its HTTP status and Polish texts, and the reader gate of the mapped partition (Z-188).
// Run: bash .claude/skills/openclu-coding/test.sh test_asset_image

#include <unity.h>

#include <cstdio>
#include <cstring>
#include <vector>

#include "asset_image.h"
#include "reader_gate.h"

using asset_image::Entry;
using asset_image::Error;
using asset_image::Header;

namespace
{

// Appends a little-endian u16.
void put16(std::vector<std::uint8_t> &v, std::uint16_t x)
{
  v.push_back(static_cast<std::uint8_t>(x));
  v.push_back(static_cast<std::uint8_t>(x >> 8));
}

// Appends a little-endian u32.
void put32(std::vector<std::uint8_t> &v, std::uint32_t x)
{
  for (int i = 0; i < 4; ++i)
  {
    v.push_back(static_cast<std::uint8_t>(x >> (8 * i)));
  }
}

// Writes a little-endian u32 at `at`.
void set32(std::vector<std::uint8_t> &v, std::size_t at, std::uint32_t x)
{
  for (int i = 0; i < 4; ++i)
  {
    v[at + i] = static_cast<std::uint8_t>(x >> (8 * i));
  }
}

// One entry to build: name and data.
struct Item
{
  const char *name;
  const char *data;
};

// Builds an image like scripts/build/build_assets.py: header, table, data at 16-byte aligned offsets.
std::vector<std::uint8_t> build(const Item *items, std::size_t n)
{
  const std::uint32_t header_bytes =
      static_cast<std::uint32_t>(asset_image::kHeaderBytes + n * asset_image::kEntryBytes);
  std::vector<std::uint8_t> table;
  std::vector<std::uint8_t> data;
  std::uint32_t offset = header_bytes;
  for (std::size_t i = 0; i < n; ++i)
  {
    while (offset % asset_image::kDataAlign != 0)
    {
      data.push_back(0);
      ++offset;
    }
    const std::size_t len = std::strlen(items[i].data);
    char name[asset_image::kNameBytes] = {};
    std::strncpy(name, items[i].name, sizeof name - 1);
    table.insert(table.end(), name, name + sizeof name);
    put32(table, offset);
    put32(table, static_cast<std::uint32_t>(len));
    put32(table, asset_image::crc32(reinterpret_cast<const std::uint8_t *>(items[i].data), len));
    data.insert(data.end(), items[i].data, items[i].data + len);
    offset += static_cast<std::uint32_t>(len);
  }
  std::vector<std::uint8_t> img;
  put32(img, asset_image::kMagic);
  put16(img, asset_image::kVersion);
  put16(img, static_cast<std::uint16_t>(n));
  put32(img, header_bytes);
  put32(img, offset);
  put32(img, asset_image::crc32(table.data(), table.size()));
  img.resize(asset_image::kHeaderBytes, 0);
  img.insert(img.end(), table.begin(), table.end());
  img.insert(img.end(), data.begin(), data.end());
  return img;
}

// Recomputes the table CRC of `img` after a test changed the table.
void fix_table_crc(std::vector<std::uint8_t> &img, std::size_t n)
{
  set32(img, 16, asset_image::crc32(img.data() + asset_image::kHeaderBytes, n * asset_image::kEntryBytes));
}

// Two-entry image used by most tests.
const Item kTwo[] = {{"font/hires1", "abcdefghijk"}, {"skin/leather", "JPEG-DATA-0123456789"}};

} // namespace

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// CRC32 equals zlib.crc32: check value of "123456789", empty input, and continuation over two parts.
void test_crc32_matches_zlib()
{
  const auto *s = reinterpret_cast<const std::uint8_t *>("123456789");
  TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, asset_image::crc32(s, 9));
  TEST_ASSERT_EQUAL_HEX32(0u, asset_image::crc32(s, 0));
  TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, asset_image::crc32(s + 4, 5, asset_image::crc32(s, 4)));
}

// The fixture written by scripts/build/build_assets.py (entries font/test = "hello asset", skin/x = 19 bytes) is
// accepted, with the offsets, sizes and CRCs of the Python writer.
void test_python_fixture_accepted()
{
  std::FILE *f = std::fopen("test/native/fixtures/assets/small.bin", "rb");
  TEST_ASSERT_NOT_NULL_MESSAGE(f, "fixture test/native/fixtures/assets/small.bin missing");
  std::vector<std::uint8_t> img(512);
  const std::size_t n = std::fread(img.data(), 1, img.size(), f);
  std::fclose(f);
  TEST_ASSERT_EQUAL_size_t(147, n);
  Header h;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::None), static_cast<int>(asset_image::parse(img.data(), n, h)));
  TEST_ASSERT_EQUAL_UINT16(2, h.count);
  TEST_ASSERT_EQUAL_UINT32(112, h.header_bytes);
  TEST_ASSERT_EQUAL_UINT32(147, h.image_bytes);
  Entry e;
  TEST_ASSERT_TRUE(asset_image::find(img.data(), h, "font/test", e));
  TEST_ASSERT_EQUAL_UINT32(112, e.offset);
  TEST_ASSERT_EQUAL_UINT32(11, e.size);
  TEST_ASSERT_EQUAL_HEX32(0x35925A9Au, e.crc32);
  TEST_ASSERT_EQUAL_MEMORY("hello asset", img.data() + e.offset, 11);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::None), static_cast<int>(asset_image::verify_entry(img.data(), e)));
  TEST_ASSERT_TRUE(asset_image::find(img.data(), h, "skin/x", e));
  TEST_ASSERT_EQUAL_UINT32(128, e.offset);
  TEST_ASSERT_EQUAL_UINT32(19, e.size);
}

// A good image: header fields, entries in order, lookup by exact name only, unknown index and null name.
void test_parse_good_image_and_find()
{
  const std::vector<std::uint8_t> img = build(kTwo, 2);
  Header h;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::None),
                        static_cast<int>(asset_image::parse(img.data(), img.size(), h)));
  TEST_ASSERT_EQUAL_UINT16(asset_image::kVersion, h.version);
  TEST_ASSERT_EQUAL_UINT32(img.size(), h.image_bytes);
  Entry e;
  TEST_ASSERT_TRUE(asset_image::entry_at(img.data(), h, 1, e));
  TEST_ASSERT_EQUAL_STRING("skin/leather", e.name);
  TEST_ASSERT_EQUAL_UINT32(0, e.offset % asset_image::kDataAlign);
  TEST_ASSERT_FALSE(asset_image::entry_at(img.data(), h, 2, e));
  TEST_ASSERT_TRUE(asset_image::find(img.data(), h, "font/hires1", e));
  TEST_ASSERT_EQUAL_UINT32(11, e.size);
  TEST_ASSERT_FALSE(asset_image::find(img.data(), h, "font/hires", e));
  TEST_ASSERT_FALSE(asset_image::find(img.data(), h, "skin/leather2", e));
  TEST_ASSERT_FALSE(asset_image::find(img.data(), h, nullptr, e));
  TEST_ASSERT_EQUAL_UINT32(0, e.size);
}

// Too few bytes, null data, an erased partition (0xFF) and another magic.
void test_parse_too_small_and_magic()
{
  std::vector<std::uint8_t> img = build(kTwo, 2);
  Header h;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::TooSmall), static_cast<int>(asset_image::parse(img.data(), 31, h)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::TooSmall), static_cast<int>(asset_image::parse(nullptr, 4096, h)));
  const std::vector<std::uint8_t> erased(4096, 0xFF);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadMagic),
                        static_cast<int>(asset_image::parse(erased.data(), erased.size(), h)));
  img[0] ^= 1;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadMagic),
                        static_cast<int>(asset_image::parse(img.data(), img.size(), h)));
}

// Another version is refused and reported; zero and too many entries; header size not matching the count.
void test_parse_version_count_header()
{
  std::vector<std::uint8_t> img = build(kTwo, 2);
  Header h;
  img[4] = static_cast<std::uint8_t>(asset_image::kVersion + 1);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadVersion),
                        static_cast<int>(asset_image::parse(img.data(), img.size(), h)));
  TEST_ASSERT_EQUAL_UINT16(asset_image::kVersion + 1, h.version);
  img = build(kTwo, 2);
  img[6] = 0;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadCount),
                        static_cast<int>(asset_image::parse(img.data(), img.size(), h)));
  img[6] = static_cast<std::uint8_t>(asset_image::kMaxEntries + 1);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadCount),
                        static_cast<int>(asset_image::parse(img.data(), img.size(), h)));
  img = build(kTwo, 2);
  set32(img, 8, 32 + 40);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadHeader),
                        static_cast<int>(asset_image::parse(img.data(), img.size(), h)));
}

// Image size larger than the bytes available (one byte short) or smaller than the header; exactly fits.
void test_parse_image_size()
{
  std::vector<std::uint8_t> img = build(kTwo, 2);
  Header h;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadImageSize),
                        static_cast<int>(asset_image::parse(img.data(), img.size() - 1, h)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::None),
                        static_cast<int>(asset_image::parse(img.data(), img.size(), h)));
  set32(img, 12, 32 + 2 * 40 - 1);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadImageSize),
                        static_cast<int>(asset_image::parse(img.data(), img.size(), h)));
}

// A changed table byte fails the table CRC; with the CRC fixed, entries outside the image or with a bad name
// are refused: data past the end, data inside the table, offset + size overflowing 32 bits, empty name,
// name without NUL.
void test_parse_table_crc_and_entries()
{
  std::vector<std::uint8_t> img = build(kTwo, 2);
  Header h;
  img[32 + 1] ^= 0x20;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadTableCrc),
                        static_cast<int>(asset_image::parse(img.data(), img.size(), h)));
  const std::size_t e1 = 32 + 40;
  img = build(kTwo, 2);
  set32(img, e1 + 32, 21);  // size of entry 1 one byte too long
  fix_table_crc(img, 2);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadEntry),
                        static_cast<int>(asset_image::parse(img.data(), img.size(), h)));
  img = build(kTwo, 2);
  set32(img, e1 + 28, 32);  // offset inside the table
  fix_table_crc(img, 2);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadEntry),
                        static_cast<int>(asset_image::parse(img.data(), img.size(), h)));
  img = build(kTwo, 2);
  set32(img, e1 + 28, 0xFFFFFFF0u);
  set32(img, e1 + 32, 0x20u);
  fix_table_crc(img, 2);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadEntry),
                        static_cast<int>(asset_image::parse(img.data(), img.size(), h)));
  img = build(kTwo, 2);
  img[e1] = '\0';
  fix_table_crc(img, 2);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadEntry),
                        static_cast<int>(asset_image::parse(img.data(), img.size(), h)));
  img = build(kTwo, 2);
  std::memset(img.data() + e1, 'n', asset_image::kNameBytes);
  fix_table_crc(img, 2);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadEntry),
                        static_cast<int>(asset_image::parse(img.data(), img.size(), h)));
}

// A changed data byte is found by verify_entry() of that entry only; parse() still accepts the image.
void test_verify_entry_crc()
{
  std::vector<std::uint8_t> img = build(kTwo, 2);
  Header h;
  Entry a;
  Entry b;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::None),
                        static_cast<int>(asset_image::parse(img.data(), img.size(), h)));
  TEST_ASSERT_TRUE(asset_image::entry_at(img.data(), h, 0, a));
  TEST_ASSERT_TRUE(asset_image::entry_at(img.data(), h, 1, b));
  img[b.offset + b.size - 1] ^= 0x01;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::None),
                        static_cast<int>(asset_image::parse(img.data(), img.size(), h)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::None), static_cast<int>(asset_image::verify_entry(img.data(), a)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadEntryCrc),
                        static_cast<int>(asset_image::verify_entry(img.data(), b)));
}

// The full-buffer check accepts a good image and refuses a truncated one, a longer buffer and damaged entry data.
void test_verify_image_full_buffer()
{
  std::vector<std::uint8_t> img = build(kTwo, 2);
  Header h;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::None),
                        static_cast<int>(asset_image::verify_image(img.data(), img.size(), h)));
  TEST_ASSERT_EQUAL_UINT16(2, h.count);
  // Cut at half and one byte short: the image no longer fits the bytes received.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadImageSize),
                        static_cast<int>(asset_image::verify_image(img.data(), img.size() / 2, h)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadImageSize),
                        static_cast<int>(asset_image::verify_image(img.data(), img.size() - 1, h)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::TooSmall),
                        static_cast<int>(asset_image::verify_image(img.data(), 8, h)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::TooSmall), static_cast<int>(asset_image::verify_image(nullptr, 0, h)));
  // One byte more than the header names.
  std::vector<std::uint8_t> longer = img;
  longer.push_back(0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::SizeMismatch),
                        static_cast<int>(asset_image::verify_image(longer.data(), longer.size(), h)));
  // Damaged data of the last entry.
  img[img.size() - 1] ^= 0x01;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadEntryCrc),
                        static_cast<int>(asset_image::verify_image(img.data(), img.size(), h)));
}

// API texts of every error.
void test_error_codes()
{
  TEST_ASSERT_EQUAL_STRING("ok", asset_image::error_code(Error::None));
  TEST_ASSERT_EQUAL_STRING("too_small", asset_image::error_code(Error::TooSmall));
  TEST_ASSERT_EQUAL_STRING("bad_magic", asset_image::error_code(Error::BadMagic));
  TEST_ASSERT_EQUAL_STRING("bad_version", asset_image::error_code(Error::BadVersion));
  TEST_ASSERT_EQUAL_STRING("bad_count", asset_image::error_code(Error::BadCount));
  TEST_ASSERT_EQUAL_STRING("bad_header", asset_image::error_code(Error::BadHeader));
  TEST_ASSERT_EQUAL_STRING("bad_image_size", asset_image::error_code(Error::BadImageSize));
  TEST_ASSERT_EQUAL_STRING("bad_table_crc", asset_image::error_code(Error::BadTableCrc));
  TEST_ASSERT_EQUAL_STRING("bad_entry", asset_image::error_code(Error::BadEntry));
  TEST_ASSERT_EQUAL_STRING("bad_entry_crc", asset_image::error_code(Error::BadEntryCrc));
  TEST_ASSERT_EQUAL_STRING("too_large", asset_image::error_code(Error::TooLarge));
  TEST_ASSERT_EQUAL_STRING("size_mismatch", asset_image::error_code(Error::SizeMismatch));
}

// parse() reports the table CRC of the header: the content checksum of /api/status "assets.checksum".
void test_parse_reports_table_crc()
{
  const std::vector<std::uint8_t> img = build(kTwo, 2);
  Header h;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::None),
                        static_cast<int>(asset_image::parse(img.data(), img.size(), h)));
  const std::uint32_t expected =
      asset_image::crc32(img.data() + asset_image::kHeaderBytes, 2 * asset_image::kEntryBytes);
  TEST_ASSERT_EQUAL_HEX32(expected, h.table_crc);
}

// Upload pre-check: a whole image in the first chunk and a first chunk holding only header and table are accepted;
// the partition limit (at it: accepted, one byte above: TooLarge), a body longer or shorter than the header size,
// a table beyond the first chunk, a wrong magic and another version (reported) are refused.
void test_check_upload()
{
  const std::vector<std::uint8_t> img = build(kTwo, 2);
  const std::size_t n = img.size();
  const std::size_t table_end = asset_image::kHeaderBytes + 2 * asset_image::kEntryBytes;
  Header h;
  const auto check = [&](const std::uint8_t *d, std::size_t fill, std::size_t total, std::size_t part) {
    return static_cast<int>(asset_image::check_upload(d, fill, total, part, h));
  };
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::None), check(img.data(), n, n, 4096));
  TEST_ASSERT_EQUAL_UINT32(n, h.image_bytes);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::None), check(img.data(), table_end, n, 4096));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::None), check(img.data(), n, n, n));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::TooLarge), check(img.data(), n, n, n - 1));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::TooSmall), check(img.data(), table_end - 1, n, 4096));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::TooSmall), check(img.data(), 10, 10, 4096));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::TooSmall), check(nullptr, 0, n, 4096));

  // A longer body (trailing bytes) and a shorter one (the image does not fit the body).
  std::vector<std::uint8_t> longer = img;
  longer.push_back(0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::SizeMismatch),
                        check(longer.data(), longer.size(), longer.size(), 4096));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadImageSize), check(img.data(), n - 1, n - 1, 4096));

  std::vector<std::uint8_t> bad = img;
  bad[0] = 0xFF;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadMagic), check(bad.data(), n, n, 4096));
  bad = img;
  bad[4] = static_cast<std::uint8_t>(asset_image::kVersion + 1);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Error::BadVersion), check(bad.data(), n, n, 4096));
  TEST_ASSERT_EQUAL_UINT16(asset_image::kVersion + 1, h.version);
}

// HTTP status of a refusal: 413 only for a partition overflow.
void test_upload_http_status()
{
  TEST_ASSERT_EQUAL_INT(200, asset_image::upload_http_status(Error::None));
  TEST_ASSERT_EQUAL_INT(413, asset_image::upload_http_status(Error::TooLarge));
  TEST_ASSERT_EQUAL_INT(400, asset_image::upload_http_status(Error::BadMagic));
  TEST_ASSERT_EQUAL_INT(400, asset_image::upload_http_status(Error::SizeMismatch));
  TEST_ASSERT_EQUAL_INT(400, asset_image::upload_http_status(Error::BadEntryCrc));
}

// A null or zero-size output buffer is left untouched (nothing is written).
void test_upload_error_text_no_buffer()
{
  asset_image::upload_error_text(Error::BadMagic, 0, nullptr, 16);
  char text[4] = {'x', 'y', 'z', '\0'};
  asset_image::upload_error_text(Error::BadMagic, 0, text, 0);
  TEST_ASSERT_EQUAL_STRING("xyz", text);
}

// Polish texts of the upload refusals: the version text names both versions; a short buffer stays terminated.
void test_upload_error_text()
{
  char text[160];
  asset_image::upload_error_text(Error::BadMagic, 0, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("to nie jest obraz assets (brak nagłówka PGAS)", text);
  asset_image::upload_error_text(Error::BadVersion, 7, text, sizeof text);
  char expected[160];
  std::snprintf(expected, sizeof expected,
                "obraz assets w wersji 7, firmware oczekuje wersji %u – użyj assets.bin z tej samej kompilacji",
                static_cast<unsigned>(asset_image::kVersion));
  TEST_ASSERT_EQUAL_STRING(expected, text);
  asset_image::upload_error_text(Error::TooLarge, 0, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("obraz assets większy niż partycja assets", text);
  asset_image::upload_error_text(Error::SizeMismatch, 0, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("rozmiar pliku nie zgadza się z nagłówkiem obrazu assets", text);
  asset_image::upload_error_text(Error::BadTableCrc, 0, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("uszkodzony nagłówek albo tabela obrazu assets", text);
  asset_image::upload_error_text(Error::BadEntryCrc, 0, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("zapisany obraz assets ma błędną sumę kontrolną", text);
  asset_image::upload_error_text(Error::TooSmall, 0, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("plik za krótki – to nie jest obraz assets", text);
  char tiny[6];
  asset_image::upload_error_text(Error::BadMagic, 0, tiny, sizeof tiny);
  TEST_ASSERT_EQUAL_STRING("to ni", tiny);
}

// An upload is put into use only as Ok or Incomplete; every other state of the check refuses it.
void test_upload_accepted()
{
  using asset_image::State;
  TEST_ASSERT_TRUE(asset_image::upload_accepted(State::Ok));
  TEST_ASSERT_TRUE(asset_image::upload_accepted(State::Incomplete));
  TEST_ASSERT_FALSE(asset_image::upload_accepted(State::Damaged));
  TEST_ASSERT_FALSE(asset_image::upload_accepted(State::Invalid));
  TEST_ASSERT_FALSE(asset_image::upload_accepted(State::MapFailed));
  TEST_ASSERT_FALSE(asset_image::upload_accepted(State::NoPartition));
  TEST_ASSERT_FALSE(asset_image::upload_accepted(State::Updating));
  TEST_ASSERT_FALSE(asset_image::upload_accepted(State::NotChecked));
}

// Reader gate: closed at start (a reader is refused but counted until it leaves), open admits and counts readers,
// close refuses new readers and keeps every counted one until it leaves.
void test_reader_gate()
{
  asset_image::ReaderGate g;
  TEST_ASSERT_TRUE(g.closed());
  TEST_ASSERT_FALSE(g.enter());
  TEST_ASSERT_FALSE(g.idle());
  g.leave();
  TEST_ASSERT_TRUE(g.idle());
  g.open();
  TEST_ASSERT_FALSE(g.closed());
  TEST_ASSERT_TRUE(g.enter());
  TEST_ASSERT_TRUE(g.enter());
  g.close();
  TEST_ASSERT_FALSE(g.enter());
  g.leave();
  g.leave();
  TEST_ASSERT_FALSE(g.idle());
  g.leave();
  TEST_ASSERT_TRUE(g.idle());
  g.open();
  TEST_ASSERT_TRUE(g.enter());
  g.leave();
  TEST_ASSERT_TRUE(g.idle());
}

// Fonts required by the start check: every size with the SmartPanel, none without it; a board with assets but no
// SmartPanel registers no font and its check is Ok, the same image on a SmartPanel board is Incomplete.
void test_fonts_expected_depends_on_smartpanel()
{
  using asset_image::State;
  TEST_ASSERT_EQUAL_INT(3, asset_image::fonts_expected(true, 3));
  TEST_ASSERT_EQUAL_INT(0, asset_image::fonts_expected(false, 3));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(State::Ok),
                        static_cast<int>(asset_image::decide(true, true, Error::None, 0, 0,
                                                             asset_image::fonts_expected(false, 3))));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(State::Incomplete),
                        static_cast<int>(asset_image::decide(true, true, Error::None, 0, 0,
                                                             asset_image::fonts_expected(true, 3))));
}

// The first failing step decides; all good with every font in use is Ok; texts of every state.
void test_decide_state()
{
  using asset_image::State;
  const auto d = [](bool part, bool map, Error e, std::uint32_t bad, int fonts) {
    return static_cast<int>(asset_image::decide(part, map, e, bad, fonts, 3));
  };
  TEST_ASSERT_EQUAL_INT(static_cast<int>(State::NoPartition), d(false, false, Error::BadMagic, 1, 0));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(State::MapFailed), d(true, false, Error::BadMagic, 1, 0));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(State::Invalid), d(true, true, Error::BadMagic, 0, 0));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(State::Invalid), d(true, true, Error::BadVersion, 0, 0));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(State::Damaged), d(true, true, Error::None, 1, 3));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(State::Incomplete), d(true, true, Error::None, 0, 2));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(State::Ok), d(true, true, Error::None, 0, 3));
  TEST_ASSERT_EQUAL_STRING("not_checked", asset_image::state_code(State::NotChecked));
  TEST_ASSERT_EQUAL_STRING("ok", asset_image::state_code(State::Ok));
  TEST_ASSERT_EQUAL_STRING("no_partition", asset_image::state_code(State::NoPartition));
  TEST_ASSERT_EQUAL_STRING("map_failed", asset_image::state_code(State::MapFailed));
  TEST_ASSERT_EQUAL_STRING("invalid", asset_image::state_code(State::Invalid));
  TEST_ASSERT_EQUAL_STRING("damaged", asset_image::state_code(State::Damaged));
  TEST_ASSERT_EQUAL_STRING("incomplete", asset_image::state_code(State::Incomplete));
  TEST_ASSERT_EQUAL_STRING("updating", asset_image::state_code(State::Updating));
}

// Unity runner.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_crc32_matches_zlib);
  RUN_TEST(test_python_fixture_accepted);
  RUN_TEST(test_parse_good_image_and_find);
  RUN_TEST(test_parse_too_small_and_magic);
  RUN_TEST(test_parse_version_count_header);
  RUN_TEST(test_parse_image_size);
  RUN_TEST(test_parse_table_crc_and_entries);
  RUN_TEST(test_verify_entry_crc);
  RUN_TEST(test_verify_image_full_buffer);
  RUN_TEST(test_error_codes);
  RUN_TEST(test_decide_state);
  RUN_TEST(test_fonts_expected_depends_on_smartpanel);
  RUN_TEST(test_parse_reports_table_crc);
  RUN_TEST(test_check_upload);
  RUN_TEST(test_upload_http_status);
  RUN_TEST(test_upload_error_text);
  RUN_TEST(test_upload_error_text_no_buffer);
  RUN_TEST(test_upload_accepted);
  RUN_TEST(test_reader_gate);
  return UNITY_END();
}
