// Implementation of the latest-state MQTT receive slots (mqtt_slots.h).
#include "mqtt_slots.h"

#include <cstring>
#include <new>

namespace mqtt_slots
{

// The caller's allocator, or operator new (std::nothrow).
void *SlotStore::allocate(std::size_t bytes) const
{
  return allocator_.alloc != nullptr ? allocator_.alloc(bytes) : ::operator new(bytes, std::nothrow);
}

// The caller's release, or operator delete.
void SlotStore::release(void *block) const
{
  if (block == nullptr)
  {
    return;
  }
  if (allocator_.release != nullptr)
  {
    allocator_.release(block);
  }
  else
  {
    ::operator delete(block);
  }
}

// Every slot block, then the table.
SlotStore::~SlotStore()
{
  for (std::size_t i = 0; i < count_; ++i)
  {
    slots_[i]->~Slot();
    release(slots_[i]);
  }
  release(slots_);
}

// Slot of `topic`; nullptr when none.
SlotStore::Slot *SlotStore::find(std::string_view topic)
{
  for (std::size_t i = 0; i < count_; ++i)
  {
    Slot *s = slots_[i];
    if (std::string_view(s->topic, s->topic_len) == topic)
    {
      return s;
    }
  }
  return nullptr;
}

// New slot in one block (slot, topic, payload buffer); the table with the first slot; nullptr when full or out of
// memory.
SlotStore::Slot *SlotStore::add(std::string_view topic)
{
  if (count_ >= capacity_)
  {
    return nullptr;
  }
  if (slots_ == nullptr)
  {
    slots_ = static_cast<Slot **>(allocate(capacity_ * sizeof(Slot *)));
    if (slots_ == nullptr)
    {
      return nullptr;
    }
  }
  void *block = allocate(sizeof(Slot) + topic_max_ + (payload_max_ > 0 ? payload_max_ : 1));
  if (block == nullptr)
  {
    return nullptr;
  }
  Slot *s = new (block) Slot;
  s->topic = static_cast<char *>(block) + sizeof(Slot);
  s->payload = s->topic + topic_max_;
  if (!topic.empty())
  {
    std::memcpy(s->topic, topic.data(), topic.size());
  }
  s->topic_len = topic.size();
  slots_[count_++] = s;
  return s;
}

// Size checks first, so a refused message never touches a stored one.
PutResult SlotStore::put(std::string_view topic, const char *payload, std::size_t len, bool retained, bool fragmented)
{
  if (fragmented || len > payload_max_ || topic.size() > topic_max_)
  {
    ++counters_.oversize;
    return PutResult::Oversize;
  }
  Slot *s = find(topic);
  if (s == nullptr)
  {
    s = add(topic);
    if (s == nullptr)
    {
      ++counters_.full;
      return PutResult::Full;
    }
  }
  const bool coalesced = s->dirty;
  if (len > 0)
  {
    std::memcpy(s->payload, payload, len);
  }
  s->len = len;
  s->retained = retained;
  if (!coalesced)
  {
    s->dirty = true;
    s->order = next_order_++;
    return PutResult::Stored;
  }
  ++counters_.coalesced;
  return PutResult::Coalesced;
}

// Oldest unread copy first (wrap-safe order difference); nullptr when none is dirty.
SlotStore::Slot *SlotStore::oldest_dirty() const
{
  Slot *best = nullptr;
  for (std::size_t i = 0; i < count_; ++i)
  {
    Slot *s = slots_[i];
    if (s->dirty && (best == nullptr || static_cast<std::int32_t>(s->order - best->order) < 0))
    {
      best = s;
    }
  }
  return best;
}

// Copies the oldest dirty slot into strings and marks it read.
bool SlotStore::take(SlotCopy &out)
{
  Slot *best = oldest_dirty();
  if (best == nullptr)
  {
    return false;
  }
  out.topic.assign(best->topic, best->topic_len);
  out.payload.assign(best->payload, best->len);
  out.retained = best->retained;
  best->dirty = false;
  return true;
}

// Copies the oldest dirty slot into the caller's buffers and marks it read; a slot that does not fit stays dirty.
bool SlotStore::take_into(SlotBuffer &out)
{
  Slot *best = oldest_dirty();
  if (best == nullptr || out.topic == nullptr || best->topic_len + 1 > out.topic_cap ||
      (best->len > 0 && (out.payload == nullptr || best->len > out.payload_cap)))
  {
    return false;
  }
  if (best->topic_len > 0)
  {
    std::memcpy(out.topic, best->topic, best->topic_len);
  }
  out.topic[best->topic_len] = '\0';
  if (best->len > 0)
  {
    std::memcpy(out.payload, best->payload, best->len);
  }
  out.len = best->len;
  out.retained = best->retained;
  best->dirty = false;
  return true;
}

} // namespace mqtt_slots
