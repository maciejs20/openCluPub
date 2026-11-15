// Purpose: migration of the old object settings text file (see object_settings.h): the line parser, the FNV-1a
// baseline hash, pool keys, hex payloads, and the staged copy of the file text looked up by class and key.

#include "object_settings.h"

#include "object_table.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace clu_objects::object_settings
{
namespace
{

constexpr std::uint32_t kFnvOffsetBasis = 0x811c9dc5u;
constexpr std::uint32_t kFnvPrime = 0x01000193u;

// Computes FNV-1a hash over raw buffer.
std::uint32_t fnv1a(const void *data, std::size_t len, std::uint32_t hash = kFnvOffsetBasis)
{
  const auto *bytes = static_cast<const std::uint8_t *>(data);
  for (std::size_t i = 0; i < len; ++i)
  {
    hash ^= bytes[i];
    hash *= kFnvPrime;
  }
  return hash;
}

// Room of a numeric field of an entry line (class id, hash, state) with its NUL.
constexpr std::size_t kNumberTokenCap = 32;

// Length of `line` without the CR and LF bytes at its end.
std::size_t trimmed_length(const char *line, std::size_t len)
{
  while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n'))
  {
    len -= 1;
  }
  return len;
}

// True for a field separator of an entry line.
bool blank(char c)
{
  return c == ' ' || c == '\t';
}

// Skips the separators at `pos`, then copies the next field into `dst` (`cap` bytes, terminated) and
// leaves `pos` after it.  false when the line ends first or the field does not fit.
bool read_token(const char *line, std::size_t len, std::size_t &pos, char *dst, std::size_t cap)
{
  while (pos < len && blank(line[pos]))
  {
    pos += 1;
  }
  if (pos >= len)
  {
    return false;
  }
  const std::size_t start = pos;
  while (pos < len && !blank(line[pos]))
  {
    pos += 1;
  }
  const std::size_t n = pos - start;
  if (n == 0 || n >= cap)
  {
    return false;
  }
  std::memcpy(dst, line + start, n);
  dst[n] = '\0';
  return true;
}

// Decimal number of the whole `text` into `out`; false when characters are left over.
bool parse_long(const char *text, long &out)
{
  char *endp = nullptr;
  out = std::strtol(text, &endp, 10);
  return *endp == '\0';
}

// Hexadecimal number of the whole `text` into `out`; false when characters are left over.
bool parse_hex(const char *text, unsigned long &out)
{
  char *endp = nullptr;
  out = std::strtoul(text, &endp, 16);
  return *endp == '\0';
}

// Copies the rest of the line after one separator at `pos` into `payload_out` (terminated); false when it
// does not fit `payload_cap`.
bool copy_payload(const char *line, std::size_t len, std::size_t pos, char *payload_out, std::size_t payload_cap)
{
  if (pos < len && blank(line[pos]))
  {
    pos += 1;
  }
  const std::size_t payload_len = len > pos ? len - pos : 0;
  if (payload_len >= payload_cap)
  {
    return false;
  }
  if (payload_len > 0)
  {
    std::memcpy(payload_out, line + pos, payload_len);
  }
  payload_out[payload_len] = '\0';
  return true;
}

} // namespace

// Computes 32-bit FNV-1a hash of baseline rule text and state.
std::uint32_t compute_baseline_hash(const char *rule, int state)
{
  std::uint32_t hash = kFnvOffsetBasis;
  const std::int32_t s = static_cast<std::int32_t>(state);
  hash = fnv1a(&s, sizeof s, hash);
  if (rule != nullptr && rule[0] != '\0')
  {
    hash = fnv1a(rule, std::strlen(rule), hash);
  }
  return hash;
}

// Parses one formatted entry line "<class_id> <name> <hash hex> <state> [payload]" (fields separated by
// spaces or tabs, CR/LF at the end ignored).  false for a missing or oversized field, a field that is not
// a number, or a negative class id; the outputs may then be partly written.
bool parse_entry(const char *line, std::size_t len, int &class_id, char *name_out, std::size_t name_cap,
                 std::uint32_t &baseline_hash, int &state, char *payload_out, std::size_t payload_cap)
{
  if (line == nullptr || len == 0 || name_out == nullptr || name_cap == 0 || payload_out == nullptr ||
      payload_cap == 0)
  {
    return false;
  }
  len = trimmed_length(line, len);
  std::size_t pos = 0;
  char number_buf[kNumberTokenCap];
  long cid = 0;
  unsigned long hash = 0;
  long st = 0;
  // Fields in order: a failure of one never reads the next (the outputs keep what was written so far).
  if (!read_token(line, len, pos, number_buf, sizeof number_buf) || !parse_long(number_buf, cid) || cid < 0 ||
      !read_token(line, len, pos, name_out, name_cap) ||
      !read_token(line, len, pos, number_buf, sizeof number_buf) || !parse_hex(number_buf, hash) ||
      !read_token(line, len, pos, number_buf, sizeof number_buf) || !parse_long(number_buf, st))
  {
    return false;
  }
  if (!copy_payload(line, len, pos, payload_out, payload_cap))
  {
    return false;
  }
  class_id = static_cast<int>(cid);
  baseline_hash = static_cast<std::uint32_t>(hash);
  state = static_cast<int>(st);
  return true;
}

// Determines which object settings file path to load, falling back to .tmp for recovery if main is absent.
const char *select_object_settings_load_path(bool main_exists, bool tmp_exists)
{
  if (main_exists)
  {
    return kObjectSettingsPath;
  }
  if (tmp_exists)
  {
    return kObjectSettingsTmpPath;
  }
  return nullptr;
}

namespace
{

// Value of hex digit `c`, or -1.
int hex_digit(char c)
{
  if (c >= '0' && c <= '9')
  {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f')
  {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F')
  {
    return c - 'A' + 10;
  }
  return -1;
}

} // namespace

// Hex text back to bytes.
bool hex_decode(const char *hex, char *out, std::size_t cap, std::size_t &len)
{
  len = 0;
  if (hex == nullptr || out == nullptr)
  {
    return false;
  }
  const std::size_t n = std::strlen(hex);
  if (n % 2 != 0 || n / 2 > cap)
  {
    return false;
  }
  for (std::size_t i = 0; i < n; i += 2)
  {
    const int hi = hex_digit(hex[i]);
    const int lo = hex_digit(hex[i + 1]);
    if (hi < 0 || lo < 0)
    {
      return false;
    }
    out[i / 2] = static_cast<char>((hi << 4) | lo);
  }
  len = n / 2;
  return true;
}

// Next line of `text` from `offset`.
bool next_line(const char *text, std::size_t size, std::size_t &offset, const char *&line, std::size_t &len)
{
  if (text == nullptr || offset >= size)
  {
    return false;
  }
  line = text + offset;
  len = 0;
  while (offset + len < size && line[len] != '\n')
  {
    ++len;
  }
  offset += len + (offset + len < size ? 1 : 0);
  return true;
}

namespace
{

// Name of the staged copy on the memory page.
constexpr const char *kLegacyBlock = "object_settings_old";
// Staged copy of the old file text and its size; nullptr while none.
char *s_legacy = nullptr;
std::size_t s_legacy_size = 0;
// Longest key of a line (object symbol or pool index) with its NUL.
constexpr std::size_t kKeyCap = 32;

} // namespace

// Copies the text into one block of the object table allocator.
bool legacy_stage(const char *text, std::size_t size)
{
  legacy_clear();
  if (text == nullptr || size == 0)
  {
    return false;
  }
  s_legacy = static_cast<char *>(object_table::allocate_block(size, kLegacyBlock));
  if (s_legacy == nullptr)
  {
    return false;
  }
  std::memcpy(s_legacy, text, size);
  s_legacy_size = size;
  return true;
}

// True while a copy is staged.
bool legacy_active()
{
  return s_legacy != nullptr;
}

// Walks the staged lines for the first one of `class_id` and `key`.
bool legacy_find(int class_id, const char *key, std::uint32_t &hash, int &state, char *payload, std::size_t payload_cap)
{
  if (s_legacy == nullptr || key == nullptr || payload == nullptr || payload_cap == 0)
  {
    return false;
  }
  std::size_t offset = 0;
  const char *line = nullptr;
  std::size_t len = 0;
  while (next_line(s_legacy, s_legacy_size, offset, line, len))
  {
    int cid = 0;
    char name[kKeyCap] = {};
    std::uint32_t h = 0;
    int st = 0;
    if (parse_entry(line, len, cid, name, sizeof name, h, st, payload, payload_cap) && cid == class_id &&
        std::strcmp(name, key) == 0)
    {
      hash = h;
      state = st;
      return true;
    }
  }
  payload[0] = '\0';
  return false;
}

// Frees the staged copy.
void legacy_clear()
{
  if (s_legacy != nullptr)
  {
    object_table::release_block(s_legacy, s_legacy_size, kLegacyBlock);
  }
  s_legacy = nullptr;
  s_legacy_size = 0;
}

} // namespace clu_objects::object_settings
