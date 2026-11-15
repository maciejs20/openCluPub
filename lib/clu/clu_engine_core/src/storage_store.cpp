// Lua-free user store of the Storage object (storage_store.h): boxes, registered features, budget, GFS space, key
// list text, the binary snapshot and the old text snapshot of one version.  Moved unchanged in behaviour from
// clu_objects storage.cpp (LITE 0.5.2) so both engines keep the same store.

#include "storage_store.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include "storage_space.h"

namespace grenton::runtime::storage_store
{
namespace
{

namespace space = grenton::runtime::storage_space;

// Block names on the memory page.
constexpr const char *kBoxBlock = "storage_box";
constexpr const char *kFeatureBlock = "storage_feature";
// The old text snapshot (before 0.2.26): longest number field ("%.17g", "%lld").
constexpr std::size_t kNumberCap = 40;
// Number format of a NUMBER box in the key list (Storage_GetKeyList, 5.15.24 IMG 0x3512c).
constexpr const char *kKeyListNumber = "%.20g";

// The store (lua_ctorage_ctx): boxes in insertion order, the byte count and budget, the features in registration
// order, the poll group index (ctx + 0x22) and the overflow flag (ctx + 0x24).  Grenton task only.
struct State
{
  Box *boxes = nullptr;
  std::size_t used = 0;
  std::size_t budget = 0;
  bool dirty = false;
  Feature *features = nullptr;
  std::uint16_t feature_count = 0;
  std::uint16_t group = 0;
  bool overflow = false;
};

State s;

// Default allocator: the C heap (native tests, a host that sets none).
void *heap_allocate(std::size_t bytes, const char *)
{
  return std::malloc(bytes);
}

// Default release of heap_allocate().
void heap_release(void *block, std::size_t, const char *)
{
  std::free(block);
}

Allocate s_allocate = &heap_allocate;
Release s_release = &heap_release;

// Snapshot bytes of one box.
std::size_t box_bytes(std::size_t key_len, std::size_t value_len)
{
  return kRecordHead + key_len + value_len;
}

// Allocation size of a box block.
std::size_t box_block(std::size_t key_len, std::size_t value_len)
{
  return sizeof(Box) + key_len + value_len + 1;
}

// The box with `key` and the one before it (nullptr for the first); nullptr when missing.
Box *find_mutable(const char *key, std::size_t key_len, Box **prev)
{
  Box *before = nullptr;
  for (Box *box = s.boxes; box != nullptr; box = box->next)
  {
    if (box->key_len == key_len && std::memcmp(box->key(), key, key_len) == 0)
    {
      *prev = before;
      return box;
    }
    before = box;
  }
  return nullptr;
}

// Unlinks and frees `box` (`prev` is the box before it or nullptr).
void drop_box(Box *box, Box *prev)
{
  (prev != nullptr ? prev->next : s.boxes) = box->next;
  s.used -= box_bytes(box->key_len, box->value_len);
  s_release(box, box_block(box->key_len, box->value_len), kBoxBlock);
}

// Links `box` at the end of the list and counts its bytes.
void append_box(Box *box)
{
  Box **tail = &s.boxes;
  while (*tail != nullptr)
  {
    tail = &(*tail)->next;
  }
  *tail = box;
  s.used += box_bytes(box->key_len, box->value_len);
}

// Appends a new box at the end of the list; nullptr without memory.
Box *new_box(const char *key, std::size_t key_len, std::uint8_t kind, const void *data, std::size_t len)
{
  void *block = s_allocate(box_block(key_len, len), kBoxBlock);
  if (block == nullptr)
  {
    return nullptr;
  }
  auto *box = new (block) Box();
  box->kind = kind;
  box->key_len = static_cast<std::uint16_t>(key_len);
  box->value_len = static_cast<std::uint16_t>(len);
  std::memcpy(box->key(), key, key_len);
  if (len > 0)
  {
    std::memcpy(box->value(), data, len);
  }
  box->value()[len] = 0;
  append_box(box);
  return box;
}

// Smallest free feature id from 1 (FUN_000c8fa4): the first of 1..count not used, else count + 1.
std::uint16_t free_feature_id()
{
  for (std::uint16_t id = 1; id <= s.feature_count; ++id)
  {
    bool used = false;
    for (const Feature *f = s.features; f != nullptr && !used; f = f->next)
    {
      used = f->id == id;
    }
    if (!used)
    {
      return id;
    }
  }
  return static_cast<std::uint16_t>(s.feature_count + 1);
}

// Writes `v` little endian into `out`.
void put_u16(std::uint8_t *out, std::size_t v)
{
  out[0] = static_cast<std::uint8_t>(v);
  out[1] = static_cast<std::uint8_t>(v >> 8);
}

// CRC-32 (poly 0xEDB88320, init and final 0xFFFFFFFF) continued over `n` more bytes; 0 starts a new sum.
std::uint32_t crc_update(std::uint32_t crc, const std::uint8_t *data, std::size_t n)
{
  crc ^= 0xFFFFFFFFu;
  for (std::size_t i = 0; i < n; ++i)
  {
    crc ^= data[i];
    for (int bit = 0; bit < 8; ++bit)
    {
      crc = (crc & 1u) != 0 ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
  }
  return crc ^ 0xFFFFFFFFu;
}

// Writes `n` bytes and folds them into the CRC; false on a short write.
bool emit(WriteFn write, void *ud, std::uint32_t &crc, const std::uint8_t *data, std::size_t n)
{
  crc = crc_update(crc, data, n);
  return write(data, n, ud);
}

// Reads exactly `n` bytes and folds them into the CRC; false on a short read.
bool take(ReadFn read, void *ud, std::uint32_t &crc, std::uint8_t *dst, std::size_t n)
{
  std::size_t got = 0;
  while (got < n)
  {
    const std::size_t step = read(dst + got, n - got, ud);
    if (step == 0)
    {
      return false;
    }
    got += step;
  }
  crc = crc_update(crc, dst, n);
  return true;
}

// Reads one record of a binary snapshot into a new box; Loaded, Corrupt or NoMemory.
LoadResult read_record(ReadFn read, void *ud, std::uint32_t &crc, std::size_t &left)
{
  std::uint8_t head[kRecordHead];
  if (left < kRecordHead || !take(read, ud, crc, head, kRecordHead))
  {
    return LoadResult::Corrupt;
  }
  const std::size_t key_len = static_cast<std::size_t>(head[1]) | (static_cast<std::size_t>(head[2]) << 8);
  const std::size_t value_len = static_cast<std::size_t>(head[3]) | (static_cast<std::size_t>(head[4]) << 8);
  if (head[0] > kKindInteger || key_len > kKeyMax || value_len > kTextMax || left < box_bytes(key_len, value_len))
  {
    return LoadResult::Corrupt;
  }
  void *block = s_allocate(box_block(key_len, value_len), kBoxBlock);
  if (block == nullptr)
  {
    return LoadResult::NoMemory;
  }
  auto *box = new (block) Box();
  box->kind = head[0];
  box->key_len = static_cast<std::uint16_t>(key_len);
  box->value_len = static_cast<std::uint16_t>(value_len);
  if (!take(read, ud, crc, box->key(), key_len + value_len))
  {
    s_release(box, box_block(key_len, value_len), kBoxBlock);
    return LoadResult::Corrupt;
  }
  box->value()[value_len] = 0;
  append_box(box);
  left -= box_bytes(key_len, value_len);
  return LoadResult::Loaded;
}

// Old text format: decodes the escaped text of a "t" line into `out` (kTextMax bytes, `len` set); false on a bad
// escape or a text longer than kTextMax.
bool unescape(const char *src, std::size_t n, char *out, std::size_t &len)
{
  len = 0;
  for (std::size_t i = 0; i < n; ++i)
  {
    char c = src[i];
    if (c == '\\')
    {
      if (i + 1 >= n || (src[i + 1] != 'n' && src[i + 1] != '\\'))
      {
        return false;
      }
      c = src[i + 1] == 'n' ? '\n' : '\\';
      i += 1;
    }
    if (len >= kTextMax)
    {
      return false;
    }
    out[len++] = c;
  }
  return true;
}

// Old text format: stores the number field of a "b", "i" or "n" line; false when it is not a number of that type.
bool add_text_number(const char *key, char type, const char *src, std::size_t n)
{
  char number[kNumberCap];
  if (n == 0 || n >= sizeof number)
  {
    return false;
  }
  std::memcpy(number, src, n);
  number[n] = '\0';
  char *end = nullptr;
  if (type == 'n')
  {
    const double value = std::strtod(number, &end);
    return end != number && *end == '\0' && add_key(key, kKindNumber, &value, sizeof value) == kAddOk;
  }
  const long long value = std::strtoll(number, &end, 10);
  if (end == number || *end != '\0')
  {
    return false;
  }
  if (type == 'b')
  {
    const std::uint8_t flag = value != 0 ? 1 : 0;
    return add_key(key, kKindBool, &flag, 1) == kAddOk;
  }
  const std::int64_t integer = value;
  return type == 'i' && add_key(key, kKindInteger, &integer, sizeof integer) == kAddOk;
}

// Old text format: one line "<type> <key> <value>" into a box (the key ends at the first space after it).
void add_text_line(const char *line, std::size_t n, char *work)
{
  if (n < 4 || line[1] != ' ')
  {
    return;
  }
  const char *key = line + 2;
  const char *end = line + n;
  const char *gap = static_cast<const char *>(std::memchr(key, ' ', static_cast<std::size_t>(end - key)));
  if (gap == nullptr || gap == key || static_cast<std::size_t>(gap - key) > kKeyMax)
  {
    return;
  }
  char key_text[kKeyMax + 1];
  std::memcpy(key_text, key, static_cast<std::size_t>(gap - key));
  key_text[gap - key] = '\0';
  const char *value = gap + 1;
  const auto value_n = static_cast<std::size_t>(end - value);
  std::size_t len = 0;
  if (line[0] == 's' && value_n <= kTextMax)
  {
    add_key(key_text, kKindText, value, value_n);
  }
  else if (line[0] == 't' && unescape(value, value_n, work, len))
  {
    add_key(key_text, kKindText, work, len);
  }
  else
  {
    add_text_number(key_text, line[0], value, value_n);
  }
}

// One key list entry `{"key",<value>}` of `box`.
void key_entry(TextSink sink, void *ud, const Box &box)
{
  sink(ud, "{\"", 2);
  sink(ud, reinterpret_cast<const char *>(box.key()), box.key_len);
  sink(ud, "\",", 2);
  if (box.kind == kKindBool)
  {
    const bool on = box.value_len > 0 && box.value()[0] != 0;
    sink(ud, on ? "true" : "false", on ? 4 : 5);
  }
  else if (box.kind == kKindNumber && box.value_len == sizeof(double))
  {
    double v = 0;
    std::memcpy(&v, box.value(), sizeof v);
    char text[kNumberCap];
    const int n = std::snprintf(text, sizeof text, kKeyListNumber, v);
    sink(ud, text, n > 0 ? static_cast<std::size_t>(n) : 0u);
  }
  else if (box.kind == kKindText)
  {
    sink(ud, "\"", 1);
    sink(ud, reinterpret_cast<const char *>(box.value()), box.value_len);
    sink(ud, "\"", 1);
  }
  sink(ud, "}", 1);
}

} // namespace

// Allocator of the blocks (nullptr: the C heap).
void set_allocator(Allocate allocate, Release release)
{
  s_allocate = allocate != nullptr ? allocate : &heap_allocate;
  s_release = release != nullptr ? release : &heap_release;
}

// Storage_AddKey.
int add_key(const char *key, std::uint8_t kind, const void *data, std::size_t len)
{
  const std::size_t key_len = std::strlen(key);
  if (key_len > kKeyMax)
  {
    return kAddKeyTooLong;
  }
  len = len > kTextMax ? kTextMax : len;
  Box *prev = nullptr;
  Box *old = find_mutable(key, key_len, &prev);
  if (old != nullptr && old->kind == kind && old->value_len == len && std::memcmp(old->value(), data, len) == 0)
  {
    return kAddOk;
  }
  const std::size_t old_bytes = old != nullptr ? box_bytes(old->key_len, old->value_len) : 0;
  if (s.budget != 0 && s.used - old_bytes + box_bytes(key_len, len) > s.budget)
  {
    return kAddFailed;
  }
  // Allocate before dropping: without memory the old value stays (the new box goes behind every old one, so
  // `prev` stays valid).
  if (new_box(key, key_len, kind, data, len) == nullptr)
  {
    return kAddFailed;
  }
  if (old != nullptr)
  {
    drop_box(old, prev);
  }
  s.dirty = true;
  return kAddOk;
}

// The box with `key`.
const Box *find_box(const char *key, std::size_t key_len)
{
  Box *prev = nullptr;
  return find_mutable(key, key_len, &prev);
}

// Removes the box with `key` (dirty when one went).
bool remove_box(const char *key, std::size_t key_len)
{
  Box *prev = nullptr;
  Box *box = find_mutable(key, key_len, &prev);
  if (box == nullptr)
  {
    return false;
  }
  drop_box(box, prev);
  s.dirty = true;
  return true;
}

// Frees every box.
void erase_boxes()
{
  while (s.boxes != nullptr)
  {
    drop_box(s.boxes, nullptr);
  }
  s.dirty = true;
}

// Property 0 Keys: "{" + entries joined by "," + "}".
void key_list(TextSink sink, void *ud)
{
  sink(ud, "{", 1);
  for (const Box *box = s.boxes; box != nullptr; box = box->next)
  {
    if (box != s.boxes)
    {
      sink(ud, ",", 1);
    }
    key_entry(sink, ud, *box);
  }
  sink(ud, "}", 1);
}

// True when a feature with `key` is registered.
bool feature_known(const char *key)
{
  for (const Feature *f = s.features; f != nullptr; f = f->next)
  {
    if (std::strcmp(f->key(), key) == 0)
    {
      return true;
    }
  }
  return false;
}

// Appends a feature entry with the next free id; false without memory.
bool add_feature(const char *key)
{
  const std::size_t len = std::strlen(key);
  void *block = s_allocate(sizeof(Feature) + len + 1, kFeatureBlock);
  if (block == nullptr)
  {
    return false;
  }
  auto *f = new (block) Feature();
  f->id = free_feature_id();
  f->key_len = static_cast<std::uint16_t>(len);
  std::memcpy(f->key(), key, len + 1);
  Feature **tail = &s.features;
  while (*tail != nullptr)
  {
    tail = &(*tail)->next;
  }
  *tail = f;
  s.feature_count = static_cast<std::uint16_t>(s.feature_count + 1);
  return true;
}

// Registered features.
std::uint16_t feature_count()
{
  return s.feature_count;
}

// lStorage_handlePollingTickEvent / FUN_000c8e1c: the group index (wrapping, A-entry of NEW-3) and its first feature.
const Feature *poll_group_start()
{
  if (s.feature_count == 0)
  {
    return nullptr;
  }
  const int groups = (s.feature_count + kPollGroup - 1) / kPollGroup;
  if (s.group >= groups)
  {
    s.group = 0;
  }
  const Feature *f = s.features;
  for (int skip = s.group * kPollGroup; skip > 0 && f != nullptr; --skip)
  {
    f = f->next;
  }
  s.group = static_cast<std::uint16_t>(s.group + 1 < groups ? s.group + 1 : 0);
  return f;
}

// One poll round over the next group.
bool poll_round(ValueOf value_of, void *ud)
{
  bool overflow = false;
  const Feature *f = poll_group_start();
  for (int stored = 0; f != nullptr && stored < kPollGroup; f = f->next)
  {
    FeatureValue v;
    value_of(ud, f->key(), v);
    if (v.kind == kKindNone)
    {
      continue;
    }
    overflow = add_key(f->key(), v.kind, v.data, v.len) == kAddFailed || overflow;
    stored += 1;
  }
  return overflow;
}

// The overflow telnet decision with the episode flag.
OverflowLines overflow_step(bool overflow, bool logging)
{
  OverflowLines lines;
  if (overflow)
  {
    if (!s.overflow && logging)
    {
      lines.clu = true;
      s.overflow = true;
    }
    if (!logging)
    {
      s.overflow = false;
    }
    return lines;
  }
  if (s.overflow)
  {
    s.overflow = false;
    lines.gone = true;
  }
  return lines;
}

// The feature added once, the stored box of the key.
const Box *register_key(const char *key)
{
  if (!feature_known(key))
  {
    add_feature(key);
  }
  return find_box(key, std::strlen(key));
}

// Sets the byte budget (0 = none).
void set_budget(std::size_t bytes)
{
  s.budget = bytes;
}

// The byte budget.
std::size_t budget()
{
  return s.budget;
}

// Bytes of the boxes.
std::size_t used_bytes()
{
  return s.used;
}

// GFS usedSpace of the boxes: the store's own BlockAllocInfo plus, per box, two BlockAllocInfo, the key and the
// content (the type byte and the value) – __GFS_CalculateUsedSpace / GFS_Write (dump:404288-405023).
std::size_t gfs_used_bytes()
{
  std::size_t used = space::kEmptyStoreBytes;
  for (const Box *box = s.boxes; box != nullptr; box = box->next)
  {
    used += space::box_bytes(box->key_len, box->value_len);
  }
  return used;
}

// Frees every box and feature; the budget stays.
void clear()
{
  while (s.boxes != nullptr)
  {
    drop_box(s.boxes, nullptr);
  }
  while (s.features != nullptr)
  {
    Feature *f = s.features;
    s.features = f->next;
    s_release(f, sizeof(Feature) + f->key_len + 1, kFeatureBlock);
  }
  const std::size_t budget = s.budget;
  s = State{};
  s.budget = budget;
}

// Changed since the last saved snapshot.
bool is_dirty()
{
  return s.dirty;
}

// Marks the last snapshot as saved.
void note_snapshot_saved()
{
  s.dirty = false;
}

// Writes every box and the CRC.
bool write_snapshot(WriteFn write, void *ud)
{
  if (write == nullptr)
  {
    return false;
  }
  std::uint32_t crc = 0;
  for (const Box *box = s.boxes; box != nullptr; box = box->next)
  {
    std::uint8_t head[kRecordHead];
    head[0] = box->kind;
    put_u16(head + 1, box->key_len);
    put_u16(head + 3, box->value_len);
    if (!emit(write, ud, crc, head, kRecordHead) || !emit(write, ud, crc, box->key(), box->key_len) ||
        !emit(write, ud, crc, box->value(), box->value_len))
    {
      return false;
    }
  }
  std::uint8_t tail[4];
  tail[0] = static_cast<std::uint8_t>(crc);
  tail[1] = static_cast<std::uint8_t>(crc >> 8);
  tail[2] = static_cast<std::uint8_t>(crc >> 16);
  tail[3] = static_cast<std::uint8_t>(crc >> 24);
  return write(tail, sizeof tail, ud);
}

// Reads the records and checks the CRC; a broken snapshot leaves an empty store.
LoadResult load_snapshot(ReadFn read, void *ud, std::size_t size)
{
  erase_boxes();
  s.dirty = false;
  if (size == 0 || read == nullptr)
  {
    return LoadResult::Empty;
  }
  if (size < 4)
  {
    return LoadResult::Corrupt;
  }
  std::uint32_t crc = 0;
  std::size_t left = size - 4;
  LoadResult result = LoadResult::Loaded;
  while (left > 0 && result == LoadResult::Loaded)
  {
    result = read_record(read, ud, crc, left);
  }
  std::uint8_t tail[4] = {};
  std::uint32_t ignored = 0;
  if (result == LoadResult::Loaded && take(read, ud, ignored, tail, sizeof tail))
  {
    const std::uint32_t stored = static_cast<std::uint32_t>(tail[0]) | (static_cast<std::uint32_t>(tail[1]) << 8) |
                                 (static_cast<std::uint32_t>(tail[2]) << 16) |
                                 (static_cast<std::uint32_t>(tail[3]) << 24);
    if (stored == crc)
    {
      return LoadResult::Loaded;
    }
  }
  erase_boxes();
  s.dirty = false;
  return result == LoadResult::NoMemory ? LoadResult::NoMemory : LoadResult::Corrupt;
}

// Letters of the old text lines.
bool is_text_snapshot(std::uint8_t first)
{
  return first == 'b' || first == 'i' || first == 'n' || first == 's' || first == 't';
}

// Parses the old text snapshot line by line (budget applies; the work block for an escaped text lives only here).
bool load_text_snapshot(const char *text, std::size_t size)
{
  erase_boxes();
  auto *work = static_cast<char *>(s_allocate(kTextMax + 1, kBoxBlock));
  if (work == nullptr)
  {
    return false;
  }
  std::size_t at = 0;
  while (text != nullptr && at < size)
  {
    const std::size_t start = at;
    while (at < size && text[at] != '\n')
    {
      at += 1;
    }
    add_text_line(text + start, at - start, work);
    at += at < size ? 1 : 0;
  }
  s_release(work, kTextMax + 1, kBoxBlock);
  s.dirty = true;
  return true;
}

} // namespace grenton::runtime::storage_store
