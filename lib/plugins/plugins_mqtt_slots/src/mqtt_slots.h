// Latest-state MQTT receive slots (docs/gate-alarm/alarm.md 6.2). The MQTT event handler puts each message into the
// slot of its topic; the owning task takes dirty slots oldest first. Only the newest state of a topic matters, so a
// message for a topic whose slot is still unread overwrites it and is counted as coalesced, not lost. Slots are
// allocated on demand up to `capacity`, each slot (topic and payload buffer) one block from the caller's allocator
// (PSRAM in firmware; operator new without one). No locking inside: the caller locks around put and take.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace mqtt_slots
{

// Result of SlotStore::put.
enum class PutResult : std::uint8_t
{
  Stored,    // new slot or a slot already read
  Coalesced, // overwrote an unread copy
  Oversize,  // payload or topic too long, or fragmented: nothing stored
  Full,      // new topic and no free slot (or allocation failed): nothing stored
};

// Copy of one taken slot.
struct SlotCopy
{
  std::string topic;
  std::string payload; // may be empty (MQTT removal of a retained message)
  bool retained = false;
};

// Caller-owned buffers for SlotStore::take_into (no heap use while copying): the topic is NUL-terminated.
struct SlotBuffer
{
  char *topic = nullptr;
  std::size_t topic_cap = 0;   // bytes with the NUL
  char *payload = nullptr;
  std::size_t payload_cap = 0;
  std::size_t len = 0;         // payload bytes copied
  bool retained = false;
};

// Counters for the dashboard.
struct SlotCounters
{
  std::uint32_t coalesced = 0;
  std::uint32_t oversize = 0;
  std::uint32_t full = 0;
};

// Memory of the slots: `alloc` returns a block of the given bytes or nullptr, `release` frees it; both null = operator
// new (std::nothrow) / delete.
struct Allocator
{
  void *(*alloc)(std::size_t bytes) = nullptr;
  void (*release)(void *block) = nullptr;
};

class SlotStore
{
public:
  // `capacity`: slots at most; `payload_max`: longest payload in bytes; `topic_max`: longest topic in bytes;
  // `allocator`: where the slot table and the slots live.
  SlotStore(std::size_t capacity, std::size_t payload_max, std::size_t topic_max, Allocator allocator = {})
      : capacity_(capacity), payload_max_(payload_max), topic_max_(topic_max), allocator_(allocator)
  {
  }
  // Frees every slot and the slot table.
  ~SlotStore();
  SlotStore(const SlotStore &) = delete;
  SlotStore &operator=(const SlotStore &) = delete;

  // Stores one message (`fragmented`: delivered in parts by the client).
  PutResult put(std::string_view topic, const char *payload, std::size_t len, bool retained, bool fragmented);

  // Copies the oldest dirty slot into `out` and clears its dirty flag; false when none is dirty.
  bool take(SlotCopy &out);

  // Like take() into fixed buffers; false when none is dirty or the oldest one does not fit the buffers (it then
  // stays dirty).
  bool take_into(SlotBuffer &out);

  std::size_t slots() const { return count_; }
  const SlotCounters &counters() const { return counters_; }

private:
  // One slot, followed in its block by the topic (topic_max bytes) and the payload buffer (payload_max bytes).
  struct Slot
  {
    char *topic = nullptr;
    std::size_t topic_len = 0;
    char *payload = nullptr;
    std::size_t len = 0;
    bool retained = false;
    bool dirty = false;
    std::uint32_t order = 0; // put sequence of the oldest unread copy
  };

  Slot *find(std::string_view topic);
  Slot *add(std::string_view topic);
  Slot *oldest_dirty() const;
  void *allocate(std::size_t bytes) const;
  void release(void *block) const;

  std::size_t capacity_;
  std::size_t payload_max_;
  std::size_t topic_max_;
  Allocator allocator_;
  Slot **slots_ = nullptr; // table of `capacity_` slot pointers, allocated with the first slot
  std::size_t count_ = 0;
  std::uint32_t next_order_ = 0;
  SlotCounters counters_;
};

} // namespace mqtt_slots
