#pragma once

// Lua-free user store of the Storage object (class 44, STO99999) of CLU 5.15.24 (store FUN_000c8920..FUN_000c9042,
// N:151048-151400), shared by the Lua engine (clu_objects storage.cpp) and the static engine (clu_static_engine): the
// typed boxes in insertion order within the byte budget of the host, the list of registered features (user variables
// the CLU keeps over a restart, StorageFeatureList) with the CLU id rule and the poll group walk, the GFS space of
// the boxes, the dirty flag of the host's snapshot file and the binary snapshot (plus the reader of the old text
// format of versions before 0.2.26 for one version).  What a box value is in each engine (a Lua value, a value of the
// static engine) and the methods with their events stay with the engine.
//
// Memory: every box and feature is one block from the allocator hook (set_allocator; malloc/free until it is set),
// taken when it is created and released when it goes.  Threads: only the task that runs the project engine
// (grenton).  Invariants: a key is any bytes up to its first NUL, at most kKeyMax; a value at most kTextMax bytes;
// the budget counts the snapshot record of every box (kRecordHead + key + value) and is never exceeded.

#include <cstddef>
#include <cstdint>

namespace grenton::runtime::storage_store
{

// Storage_AddKey (FUN_000c89a4, N:151082): strlen(key) >= 101 is refused with -3.
constexpr std::size_t kKeyMax = 100;
// STORAGE_VALUE_SIZE: a longer value is cut to 1000 bytes (FUN_000c89a4).
constexpr std::size_t kTextMax = 1000;
// Features stored per poll tick (FUN_000c8e1c: groups of 0x19).
constexpr int kPollGroup = 25;
// Snapshot record head: kind (1), key length (2), value length (2).
constexpr std::size_t kRecordHead = 5;

// Type bytes of the CLU store (lStorage_GetValue, FUN_000aa13c): 0 bool, 1 number, 2 string, 3 integer, 4 none.
constexpr std::uint8_t kKindBool = 0;
constexpr std::uint8_t kKindNumber = 1;
constexpr std::uint8_t kKindText = 2;
constexpr std::uint8_t kKindInteger = 3;
constexpr std::uint8_t kKindNone = 4;

// Results of Storage_AddKey (FUN_000c89a4): stored, GFS write failure (openClu: budget or memory), key too long.
constexpr int kAddOk = 0;
constexpr int kAddFailed = -1;
constexpr int kAddKeyTooLong = -3;

// One box: kind, key and value bytes after it (a text value with a NUL after it).
struct Box
{
  Box *next = nullptr;
  std::uint8_t kind = 0;
  std::uint16_t key_len = 0;
  std::uint16_t value_len = 0;

  // Key bytes right after the box.
  std::uint8_t *key() { return reinterpret_cast<std::uint8_t *>(this + 1); }
  const std::uint8_t *key() const { return reinterpret_cast<const std::uint8_t *>(this + 1); }
  // Value bytes after the key.
  std::uint8_t *value() { return key() + key_len; }
  const std::uint8_t *value() const { return key() + key_len; }
};

// One registered feature (StorageFeatureList entry): id and the key text after it.
struct Feature
{
  Feature *next = nullptr;
  std::uint16_t id = 0;
  std::uint16_t key_len = 0;

  // Key text right after the feature (NUL-terminated).
  char *key() { return reinterpret_cast<char *>(this + 1); }
  const char *key() const { return reinterpret_cast<const char *>(this + 1); }
};

// Allocator of the boxes and features: a block of `bytes` named `name` for the memory page, nullptr without memory;
// the release gets the size and name of the block back.
using Allocate = void *(*)(std::size_t bytes, const char *name);
using Release = void (*)(void *block, std::size_t bytes, const char *name);
// Sets the allocator (nullptr, nullptr: malloc/free).  Call before the first box is made.
void set_allocator(Allocate allocate, Release release);

// Storage_AddKey: `key` up to its NUL (strlen > kKeyMax: kAddKeyTooLong), the value cut to kTextMax; stores or
// replaces the box within the budget (kAddFailed when it does not fit or there is no memory).  An equal value is a
// success without a change.
int add_key(const char *key, std::uint8_t kind, const void *data, std::size_t len);
// The box with `key` (`key_len` bytes), nullptr when there is none.
const Box *find_box(const char *key, std::size_t key_len);
// Removes the box with `key`; true when there was one (the store is dirty then).
bool remove_box(const char *key, std::size_t key_len);
// Frees every box (dirty afterwards).
void erase_boxes();

// Appends one piece of text to the caller's builder.
using TextSink = void (*)(void *ud, const char *text, std::size_t n);
// Property 0 Keys (__lStorage_PushKeysToStack, Storage_GetKeyList 5.15.24 IMG 0xc8a9c-0xc8d08): "{" + one entry per
// box `{"key",<value>}` joined by "," + "}" (bool true/false, NUMBER with %.20g, STRING in quotes as stored, an
// INTEGER box without a value text: the CLU switch has no branch for type 3); an empty store gives "{}".
void key_list(TextSink sink, void *ud);

// CLU telnet texts of the poll overflow (IMG 0x35198, 0x35164).
constexpr const char *kOverflowLine =
    "[CLU] Storage memory overflow! Suggested action: Reduce the number of persistent user features\n";
constexpr const char *kOverflowGoneLine = "[SYS_DEBUG] Storage memory overflow status removed\n";

// Feature `key` is registered.
bool feature_known(const char *key);
// FUN_000c8d10 for a global `key` that holds a boolean, number or string: the feature is added unless one with the
// same key is registered (operator NEW-5 2026-10-14, the CLU adds a second entry); returns the stored box of `key`
// (nullptr: none), whose value the engine writes back into the global (lStorage_SetLuaValue).
const Box *register_key(const char *key);
// Appends a feature with the next free id (FUN_000c8fa4: the smallest id from 1 not in use); false without memory.
bool add_feature(const char *key);
// Registered features.
std::uint16_t feature_count();
// The first feature of the next poll group (groups of kPollGroup in registration order; the group index wraps to the
// first group after the last, operator NEW-3 2026-10-14) and advances the group; nullptr without features.
const Feature *poll_group_start();

// The value of a registered feature's global as the store keeps it; kind kKindNone (any other type, or no global)
// is skipped.  `data` must stay valid until the next call of the reader.
struct FeatureValue
{
  std::uint8_t kind = kKindNone;
  const void *data = nullptr;
  std::size_t len = 0;
};
using ValueOf = void (*)(void *ud, const char *key, FeatureValue &out);
// lStorage_handlePollingTickEvent / FUN_000c8e1c: the next group stores up to kPollGroup features with a plain value
// (the others skipped, not counted); true when a store failed (the overflow of this round).
bool poll_round(ValueOf value_of, void *ud);
// The telnet lines of a poll round (FUN_000c9042 and the end of FUN_000c8e1c): the CLU line once per overflow episode
// while telnet logging is on (the episode flag ctx + 0x24 is cleared while it is off), the developer line when a
// round stores again after an episode.
struct OverflowLines
{
  bool clu = false;  // kOverflowLine (TelnetKind Clu, level -1)
  bool gone = false; // kOverflowGoneLine (TelnetKind Developer, level 4)
};
OverflowLines overflow_step(bool overflow, bool logging);

// Byte budget of the store (snapshot records of every box); 0 = no limit (tests without a host).
void set_budget(std::size_t bytes);
std::size_t budget();
// Bytes the boxes take now (snapshot records).
std::size_t used_bytes();
// GFS usedSpace the boxes would take on the CLU (4 + per box 8 + key + 1 + value; dump:404288-405023).
std::size_t gfs_used_bytes();
// Empties the boxes and the registered features and frees them (forget, tests); the budget stays.
void clear();

// True when the boxes changed since the last saved snapshot.
bool is_dirty();
// Marks the last snapshot as written to flash.
void note_snapshot_saved();

// Sink of the snapshot writer: appends `n` bytes; false on a short write.
using WriteFn = bool (*)(const std::uint8_t *data, std::size_t n, void *ud);
// Writes the binary snapshot: every box as kind (CLU type byte), key length and value length (u16 little endian),
// key and value, then the CRC-32 of all those bytes (u32 little endian).  false when a write fails.
bool write_snapshot(WriteFn write, void *ud);

// Reader of the snapshot loader: copies up to `n` bytes and returns how many (0 at the end).
using ReadFn = std::size_t (*)(std::uint8_t *dst, std::size_t n, void *ud);
// Outcome of a snapshot load.
enum class LoadResult : std::uint8_t
{
  Loaded,  // records read and the CRC matches
  Empty,   // no bytes: an empty store
  Corrupt, // short record, bad length or CRC: the store stays empty
  NoMemory,
};
// Replaces the boxes with those of a binary snapshot of `size` bytes read through `read`.  Not dirty afterwards.
LoadResult load_snapshot(ReadFn read, void *ud, std::size_t size);
// True when the first byte of a snapshot file belongs to the old text format of versions before 0.2.26 (a type
// letter "b", "i", "n", "s" or "t"); the binary format starts with a kind 0..3.
bool is_text_snapshot(std::uint8_t first);
// Migration of the old text snapshot (one version, NEW-13): replaces the boxes with the lines of `text`
// ("<type> <key> <value>"); unreadable lines are skipped.  Dirty afterwards, so the next save writes the binary
// format.  false without memory.
bool load_text_snapshot(const char *text, std::size_t size);

} // namespace grenton::runtime::storage_store
