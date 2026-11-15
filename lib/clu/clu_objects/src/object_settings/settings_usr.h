#pragma once

// Purpose: object settings of the CLU in a:\SETTINGS.USR like CLU 5.15.24 (l_module_settings_*, 5.13.02
// US:11806-12160 and 13896-13990; 5.15.24 N:147450-147900, N:157677-157738; base table IMG 0x217f8): a list of records
// (type, id, data) where every record's data starts with the 16-byte MD5 of the configured part of its object; the
// rule of l_module_store_or_restore_data at the first update of an object (equal hash: the saved runtime data
// return to the object; another hash: the om.lua values are stored with the new hash) and later updates that store
// without touching the hash; the binary file of 24-byte headers (raw list pointers, type, CRC-32 of the data, id,
// length) and data, read record by record at a start (a CRC error or a short record stops the reading, earlier
// records stay) and written whole by the flush (every 15 s, up to 4 tries 1 s apart, only after a change).
// MD5 comes from an injected hook (the ROM MD5 on the board), so the library has no hardware.
// Threads: grenton task only (plugins at their updates, the host at the start and for the flush).
// Invariants: records are kept in insertion order "newest first" like list_add of the CLU; a record's length is the
// set_size of its type when the panel created it; records of types the panel does not use stay and are written back.

#include <cstddef>
#include <cstdint>

namespace clu_objects::object_settings
{

// Record types (L_OBJECT_TYPE of the base table, IMG 0x21800 / 0x21820 / 0x21840 / 0x21860).
inline constexpr std::uint8_t kTypeCalendar = 0x0f;
inline constexpr std::uint8_t kTypeHarmonogram = 0x10;
inline constexpr std::uint8_t kTypeThermostat = 0x12;
inline constexpr std::uint8_t kTypeEventScheduler = 0x2b;

// Header of a record in the file (offsetof(struct l_module_settings, data)) and the MD5 at the start of its data.
inline constexpr std::size_t kHeaderSize = 24;
inline constexpr std::size_t kHashSize = 16;
// Length that ends the reading (`set.len == 0xffffffff` of l_module_settings_restore_from_file).
inline constexpr std::uint32_t kEndLength = 0xffffffffu;
// File name on volume a: as the store keeps it (L_SETT_FILE_PATH "a:\\settings.usr", IMG 0x217e8).
inline constexpr const char *kSettingsFile = "SETTINGS.USR";
// Temp of a SETTINGS.USR write (LittleFS root, outside volume a:, invisible to Object Manager), renamed over the
// file once complete.
inline constexpr const char *kSettingsTempPath = "/settings-usr.tmp";
// Flush of l_module_settings_task: CFG_SETTINGS_FLUSH_TO_MEMORY 15 000 ms, then dump_settings_to_memory with up to
// 4 tries 1000 ms apart (US:16236-16249).
inline constexpr std::uint32_t kFlushPeriodMs = 15000;
inline constexpr std::uint32_t kFlushRetryMs = 1000;
inline constexpr std::uint8_t kFlushTries = 4;

// set_size of a type (base table): HARM 1368, CAL 320, TERMOSTAT 28, EVENT_SCHEDULER 328; 0 for another type.
std::uint32_t data_size(std::uint8_t type);

// CRC-32 of crc_32_buf (poly 0xEDB88320, init and final 0xFFFFFFFF; "123456789" -> 0xCBF43926).
std::uint32_t crc32(const std::uint8_t *data, std::size_t n);

// One record header as it is in the file (little endian).  next / prev are the raw list pointers the CLU writes.
struct Header
{
  std::uint32_t next = 0;
  std::uint32_t prev = 0;
  std::uint8_t type = 0;
  std::uint32_t crc = 0;
  std::uint32_t id = 0;
  std::uint32_t len = 0;
};

// Writes `h` as the 24 header bytes (type at +8 with three zero bytes after it).
void encode_header(const Header &h, std::uint8_t out[kHeaderSize]);
// Reads the 24 header bytes.
Header parse_header(const std::uint8_t in[kHeaderSize]);

// A piece of memory given to the MD5 hook.
struct Bytes
{
  const void *data = nullptr;
  std::size_t len = 0;
};

// MD5 of the pieces in order (MD5_Init, MD5_Update for each piece, MD5_Final).
using Md5Fn = void (*)(const Bytes *parts, int count, std::uint8_t out[kHashSize]);
// Installs the MD5 hook; without one no hash matches (every first update stores, the om.lua values win).
void set_md5(Md5Fn fn);

// A field of an object kept in its record: `len` bytes at `ptr` of the object, at `offset` of the record data
// (after the hash, so offset >= kHashSize).
struct Field
{
  void *ptr = nullptr;
  std::uint16_t offset = 0;
  std::uint16_t len = 0;
};

// l_module_store_or_restore_data for object `id` of `type` with its `count` fields, the first `hash_count` of
// them hashed (hash_thermostat: all three; Harmonogram and Calendar: the text only).  At the first update
// (`was_updated` false) a record with the same hash gives its fields back to the object (returns false); otherwise
// the fields are stored with the new hash (true).  `was_updated` becomes true.  Later updates store the fields
// without the hash (true).  Changed bytes and a new record mark the list for the next flush.  false also without
// memory for a new record.
bool store_or_restore(std::uint8_t type, std::uint32_t id, const Field *fields, int count, int hash_count,
                      bool &was_updated);

// l_module_restore_data (dump:367321): the record of `type` / `id`, when there is one, gives its fields back to the
// object; no hash and no first-update flag (EventScheduler construct).  false only for fields that do not fit.
bool restore_only(std::uint8_t type, std::uint32_t id, const Field *fields, int count);

// delete_object (dump:366320): drops the record of `type` / `id` (a removal marks the list for the flush); false
// when there is none.
bool remove_record(std::uint8_t type, std::uint32_t id);

// Reader of the file for restore(): copies up to `n` bytes into `dst` and returns how many it read (0 at the end).
using ReadFn = std::size_t (*)(std::uint8_t *dst, std::size_t n, void *ud);

// Outcome of restore(): read to the end (or to the end marker), or stopped by a short data part, a CRC error or no
// memory (the records read before stay).
enum class RestoreResult : std::uint8_t
{
  Ok = 0,
  ShortData = 2,
  BadCrc = 3,
  NoMemory = 4,
};

// l_module_settings_init + l_module_settings_restore_from_file: drops every record, then reads the file through
// `read`; every good record goes to the head of the list.  The list is unchanged afterwards (no flush pending).
// `file_bytes` is the file size: a record longer than the bytes left in the file stops the reading as ShortData
// before anything is allocated (a damaged length can never wrap the allocation size).
RestoreResult restore(ReadFn read, void *ud, std::size_t file_bytes);

// Drops every record (no file: the CLU starts with an empty list) and clears the pending flush.
void clear();

// Writer of the file for flush(): `open` truncates the file ("wb"), `write` appends bytes, `close` ends it.
struct FileSink
{
  bool (*open)(void *ud) = nullptr;
  bool (*write)(const std::uint8_t *data, std::size_t n, void *ud) = nullptr;
  void (*close)(void *ud) = nullptr;
  void *ud = nullptr;
};

// l_module_settings_flush_to_memory: true without a change since the last flush; otherwise the change flag is
// cleared and every record is written (CRC of its data computed now) in list order.  false when the file cannot be
// opened or a write is short (the change is then pending again for the next try).
bool flush(const FileSink &sink);

// True when a change waits for the flush (set_ctx.update).
bool pending();

// Number of records in the list.
std::size_t record_count();

// Timing of l_module_settings_task: a series of up to kFlushTries flushes every kFlushPeriodMs, the tries
// kFlushRetryMs apart until one succeeds.  start() at the task start, due() tells when to try, done(ok) after a try.
class FlushTimer
{
public:
  void start(std::uint32_t now_ms);
  bool due(std::uint32_t now_ms) const;
  void done(bool ok, std::uint32_t now_ms);

private:
  std::uint32_t next_ms_ = 0;
  std::uint8_t tries_left_ = kFlushTries;
  bool started_ = false;
};

} // namespace clu_objects::object_settings
