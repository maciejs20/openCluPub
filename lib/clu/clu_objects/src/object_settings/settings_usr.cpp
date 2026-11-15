// Purpose: SETTINGS.USR of the CLU (see settings_usr.h): the record list in blocks of the object table allocator
// (PSRAM on the board, one block per record), the first-update rule, the file codec with CRC-32, the restore and the
// flush, and the flush timing.  Grenton task only.

#include "object_settings/settings_usr.h"

#include "object_table.h"

#include <cstdint>
#include <cstring>

namespace clu_objects::object_settings
{
namespace
{

// Name of the record blocks on the memory page.
constexpr const char *kBlockName = "settings_usr";
// CRC-32 polynomial (reflected) of crc_32_buf (table dump 0x1bca4).
constexpr std::uint32_t kCrcPoly = 0xEDB88320u;

// One record in RAM (struct l_module_settings): list links, type, CRC, id, length and the data after it.
struct Record
{
  Record *next = nullptr;
  Record *prev = nullptr;
  std::uint8_t type = 0;
  std::uint32_t crc = 0;
  std::uint32_t id = 0;
  std::uint32_t len = 0;

  // The data bytes right after the record in its block.
  std::uint8_t *data() { return reinterpret_cast<std::uint8_t *>(this + 1); }
  // The same, read only.
  const std::uint8_t *data() const { return reinterpret_cast<const std::uint8_t *>(this + 1); }
};

// List head (a sentinel like set_ctx.obj_list), the change flag (set_ctx.update) and the MD5 hook.
Record s_head;
bool s_update = false;
Md5Fn s_md5 = nullptr;

// Makes the list empty (the sentinel points at itself), like INIT_LIST_HEAD.
void init_head()
{
  if (s_head.next == nullptr)
  {
    s_head.next = &s_head;
    s_head.prev = &s_head;
  }
}

// list_add: puts `rec` right after the head (newest first).
void add_head(Record *rec)
{
  init_head();
  rec->next = s_head.next;
  rec->prev = &s_head;
  s_head.next->prev = rec;
  s_head.next = rec;
}

// list_del of `rec` and its block freed.
void remove(Record *rec)
{
  rec->prev->next = rec->next;
  rec->next->prev = rec->prev;
  object_table::release_block(rec, sizeof(Record) + rec->len, kBlockName);
}

// get_object: the record of `type` and `id`, or nullptr.
Record *find(std::uint8_t type, std::uint32_t id)
{
  init_head();
  for (Record *rec = s_head.next; rec != &s_head; rec = rec->next)
  {
    if (rec->type == type && rec->id == id)
    {
      return rec;
    }
  }
  return nullptr;
}

// allocate_memory: a zeroed record with `len` data bytes; nullptr without memory or when the size wraps.
Record *allocate(std::uint32_t len)
{
  const std::size_t bytes = sizeof(Record) + static_cast<std::size_t>(len);
  // On the 32-bit target a huge `len` wraps the sum below the record header size.
  if (bytes < sizeof(Record))
  {
    return nullptr;
  }
  void *block = object_table::allocate_block(bytes, kBlockName);
  if (block == nullptr)
  {
    return nullptr;
  }
  auto *rec = new (block) Record();
  rec->len = len;
  return rec;
}

// get_or_create_object: the record of `type` / `id`, or a new one of `size` bytes added at the head (which marks the
// list changed).  A record of another length (from a foreign file) is replaced, so the fields always fit.
Record *get_or_create(std::uint8_t type, std::uint32_t id, std::uint32_t size)
{
  Record *rec = find(type, id);
  if (rec != nullptr && rec->len == size)
  {
    return rec;
  }
  if (rec != nullptr)
  {
    remove(rec);
  }
  rec = allocate(size);
  if (rec == nullptr)
  {
    return nullptr;
  }
  rec->type = type;
  rec->id = id;
  add_head(rec);
  s_update = true;
  return rec;
}

// The MD5 of the first `hash_count` fields; false without the hook.
bool hash_fields(const Field *fields, int hash_count, std::uint8_t out[kHashSize])
{
  constexpr int kMaxParts = 8;
  if (s_md5 == nullptr || hash_count < 0 || hash_count > kMaxParts)
  {
    return false;
  }
  Bytes parts[kMaxParts];
  for (int i = 0; i < hash_count; ++i)
  {
    parts[i] = Bytes{fields[i].ptr, fields[i].len};
  }
  s_md5(parts, hash_count, out);
  return true;
}

// True when every field lies inside a record of `size` data bytes, after the hash.
bool fields_fit(const Field *fields, int count, std::uint32_t size)
{
  for (int i = 0; i < count; ++i)
  {
    if (fields[i].ptr == nullptr || fields[i].offset < kHashSize ||
        static_cast<std::uint32_t>(fields[i].offset) + fields[i].len > size)
    {
      return false;
    }
  }
  return true;
}

// store_data: the fields go into the record with memmove_ext (a change marks the list); with `update_hash` the hash
// of the fields is written too (that alone marks nothing, like the CLU).
bool store(std::uint8_t type, std::uint32_t id, std::uint32_t size, const Field *fields, int count, int hash_count,
           bool update_hash)
{
  Record *rec = get_or_create(type, id, size);
  if (rec == nullptr)
  {
    return false;
  }
  bool changed = false;
  for (int i = 0; i < count; ++i)
  {
    std::uint8_t *dst = rec->data() + fields[i].offset;
    if (std::memcmp(dst, fields[i].ptr, fields[i].len) != 0)
    {
      std::memmove(dst, fields[i].ptr, fields[i].len);
      changed = true;
    }
  }
  std::uint8_t hash[kHashSize] = {};
  if (update_hash && hash_fields(fields, hash_count, hash))
  {
    std::memcpy(rec->data(), hash, kHashSize);
  }
  s_update = s_update || changed;
  return true;
}

// validate_hash: true when the record of `type` / `id` exists and its hash equals the hash of the fields now.
bool hash_matches(std::uint8_t type, std::uint32_t id, std::uint32_t size, const Field *fields, int hash_count)
{
  const Record *rec = find(type, id);
  std::uint8_t hash[kHashSize] = {};
  if (rec == nullptr || rec->len != size || !hash_fields(fields, hash_count, hash))
  {
    return false;
  }
  return std::memcmp(rec->data(), hash, kHashSize) == 0;
}

// restore_data: the record fields back to the object.
void restore_fields(std::uint8_t type, std::uint32_t id, const Field *fields, int count)
{
  Record *rec = find(type, id);
  if (rec == nullptr)
  {
    return;
  }
  for (int i = 0; i < count; ++i)
  {
    std::memcpy(fields[i].ptr, rec->data() + fields[i].offset, fields[i].len);
  }
}

// Little-endian 32-bit value at `p`.
std::uint32_t get_u32(const std::uint8_t *p)
{
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

// Writes `v` little endian at `p`.
void put_u32(std::uint8_t *p, std::uint32_t v)
{
  p[0] = static_cast<std::uint8_t>(v);
  p[1] = static_cast<std::uint8_t>(v >> 8);
  p[2] = static_cast<std::uint8_t>(v >> 16);
  p[3] = static_cast<std::uint8_t>(v >> 24);
}

// Reads exactly `n` bytes through `read`; false on a short read.
bool read_full(ReadFn read, void *ud, std::uint8_t *dst, std::size_t n)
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
  return true;
}

// The raw 32-bit value of a list pointer as the CLU writes it.
std::uint32_t raw_pointer(const Record *p)
{
  return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p));
}

} // namespace

// set_size of the base table entry of `type`.
std::uint32_t data_size(std::uint8_t type)
{
  switch (type)
  {
  case kTypeHarmonogram:
    return 1368;
  case kTypeCalendar:
    return 320;
  case kTypeThermostat:
    return 28;
  case kTypeEventScheduler:
    return 328;
  default:
    return 0;
  }
}

// Bitwise CRC-32 (the same values as the table of crc_32_buf).
std::uint32_t crc32(const std::uint8_t *data, std::size_t n)
{
  std::uint32_t crc = 0xFFFFFFFFu;
  for (std::size_t i = 0; i < n; ++i)
  {
    crc ^= data[i];
    for (int bit = 0; bit < 8; ++bit)
    {
      crc = (crc & 1u) != 0 ? (crc >> 1) ^ kCrcPoly : crc >> 1;
    }
  }
  return crc ^ 0xFFFFFFFFu;
}

// Header bytes: next, prev, type with three zero pad bytes, crc, id, len.
void encode_header(const Header &h, std::uint8_t out[kHeaderSize])
{
  std::memset(out, 0, kHeaderSize);
  put_u32(out, h.next);
  put_u32(out + 4, h.prev);
  out[8] = h.type;
  put_u32(out + 12, h.crc);
  put_u32(out + 16, h.id);
  put_u32(out + 20, h.len);
}

// Header fields from the 24 bytes.
Header parse_header(const std::uint8_t in[kHeaderSize])
{
  Header h;
  h.next = get_u32(in);
  h.prev = get_u32(in + 4);
  h.type = in[8];
  h.crc = get_u32(in + 12);
  h.id = get_u32(in + 16);
  h.len = get_u32(in + 20);
  return h;
}

// Installs the MD5 hook.
void set_md5(Md5Fn fn)
{
  s_md5 = fn;
}

// First-update rule and later stores (see the header).
bool store_or_restore(std::uint8_t type, std::uint32_t id, const Field *fields, int count, int hash_count,
                      bool &was_updated)
{
  const std::uint32_t size = data_size(type);
  if (size == 0 || fields == nullptr || count <= 0 || hash_count > count || !fields_fit(fields, count, size))
  {
    return false;
  }
  if (was_updated)
  {
    return store(type, id, size, fields, count, hash_count, false);
  }
  was_updated = true;
  if (hash_matches(type, id, size, fields, hash_count))
  {
    restore_fields(type, id, fields, count);
    return false;
  }
  return store(type, id, size, fields, count, hash_count, true);
}

// Restores the fields of an existing record without the hash rule.
bool restore_only(std::uint8_t type, std::uint32_t id, const Field *fields, int count)
{
  const std::uint32_t size = data_size(type);
  if (size == 0 || fields == nullptr || count <= 0 || !fields_fit(fields, count, size))
  {
    return false;
  }
  const Record *rec = find(type, id);
  if (rec != nullptr && rec->len == size)
  {
    restore_fields(type, id, fields, count);
  }
  return true;
}

// Removes one record (del_from_list sets the change flag).
bool remove_record(std::uint8_t type, std::uint32_t id)
{
  Record *rec = find(type, id);
  if (rec == nullptr)
  {
    return false;
  }
  remove(rec);
  s_update = true;
  return true;
}

// Drops every record and the pending change.
void clear()
{
  init_head();
  while (s_head.next != &s_head)
  {
    remove(s_head.next);
  }
  s_update = false;
}

// Reads records until the end, the end marker, a short data part (also a length beyond the `file_bytes` left), a CRC
// error or no memory.
RestoreResult restore(ReadFn read, void *ud, std::size_t file_bytes)
{
  clear();
  if (read == nullptr)
  {
    return RestoreResult::Ok;
  }
  RestoreResult result = RestoreResult::Ok;
  std::size_t left = file_bytes;
  while (true)
  {
    std::uint8_t raw[kHeaderSize];
    if (!read_full(read, ud, raw, kHeaderSize))
    {
      break;
    }
    left = left >= kHeaderSize ? left - kHeaderSize : 0;
    const Header h = parse_header(raw);
    if (h.len == kEndLength)
    {
      break;
    }
    // A length beyond the rest of the file cannot be read anyway (the CLU's short fread): stop before allocating.
    if (h.len > left)
    {
      result = RestoreResult::ShortData;
      break;
    }
    Record *rec = allocate(h.len);
    if (rec == nullptr)
    {
      result = RestoreResult::NoMemory;
      break;
    }
    rec->type = h.type;
    rec->crc = h.crc;
    rec->id = h.id;
    if (!read_full(read, ud, rec->data(), h.len))
    {
      object_table::release_block(rec, sizeof(Record) + rec->len, kBlockName);
      result = RestoreResult::ShortData;
      break;
    }
    if (crc32(rec->data(), rec->len) != rec->crc)
    {
      object_table::release_block(rec, sizeof(Record) + rec->len, kBlockName);
      result = RestoreResult::BadCrc;
      break;
    }
    add_head(rec);
    left -= h.len;
  }
  s_update = false;
  return result;
}

// Writes every record when a change is pending.
bool flush(const FileSink &sink)
{
  if (!s_update)
  {
    return true;
  }
  s_update = false;
  if (sink.open == nullptr || sink.write == nullptr || !sink.open(sink.ud))
  {
    s_update = true;
    return false;
  }
  init_head();
  bool ok = true;
  for (Record *rec = s_head.next; rec != &s_head && ok; rec = rec->next)
  {
    rec->crc = crc32(rec->data(), rec->len);
    Header h;
    h.next = raw_pointer(rec->next);
    h.prev = raw_pointer(rec->prev);
    h.type = rec->type;
    h.crc = rec->crc;
    h.id = rec->id;
    h.len = rec->len;
    std::uint8_t raw[kHeaderSize];
    encode_header(h, raw);
    ok = sink.write(raw, kHeaderSize, sink.ud) && sink.write(rec->data(), rec->len, sink.ud);
  }
  if (sink.close != nullptr)
  {
    sink.close(sink.ud);
  }
  if (!ok)
  {
    s_update = true;
    return false;
  }
  return !s_update;
}

// True while a change waits for the flush.
bool pending()
{
  return s_update;
}

// Records in the list.
std::size_t record_count()
{
  init_head();
  std::size_t n = 0;
  for (const Record *rec = s_head.next; rec != &s_head; rec = rec->next)
  {
    n += 1;
  }
  return n;
}

// First series kFlushPeriodMs after the start.
void FlushTimer::start(std::uint32_t now_ms)
{
  started_ = true;
  tries_left_ = kFlushTries;
  next_ms_ = now_ms + kFlushPeriodMs;
}

// True when a try is due (wrap-safe).
bool FlushTimer::due(std::uint32_t now_ms) const
{
  return started_ && static_cast<std::int32_t>(now_ms - next_ms_) >= 0;
}

// After a try: success waits for the next series; a failure retries 1 s later, after the fourth the series ends
// with that 1 s delay and the next one follows kFlushPeriodMs later (dump_settings_to_memory, l_module_settings_task).
void FlushTimer::done(bool ok, std::uint32_t now_ms)
{
  if (ok)
  {
    tries_left_ = kFlushTries;
    next_ms_ = now_ms + kFlushPeriodMs;
    return;
  }
  tries_left_ = static_cast<std::uint8_t>(tries_left_ - 1);
  if (tries_left_ > 0)
  {
    next_ms_ = now_ms + kFlushRetryMs;
    return;
  }
  tries_left_ = kFlushTries;
  next_ms_ = now_ms + kFlushRetryMs + kFlushPeriodMs;
}

} // namespace clu_objects::object_settings
