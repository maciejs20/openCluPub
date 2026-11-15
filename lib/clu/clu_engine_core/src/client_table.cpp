// Purpose: the Lua-free client table of the CLU client reports (see client_table.h): lookup, registration with the
// first report copy, removal, report comparison and copies, all blocks through the owner's allocator, and the poll
// pass that may span several output batches (Z-746).

#include "client_table.h"

#include <cstdio>
#include <cstring>

namespace grenton::runtime
{

// "clientReport:<id>:{" as buildReport starts the text (P-10b).
int client_report_head(std::uint32_t id, char *out, std::size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return -1;
  }
  const int printed = std::snprintf(out, cap, "clientReport:%lu:{", static_cast<unsigned long>(id));
  if (printed < 0 || static_cast<std::size_t>(printed) >= cap)
  {
    out[0] = '\0';
    return -1;
  }
  return printed;
}

// Stores the allocator; held blocks are kept.
void ClientTable::configure(BlockAlloc alloc, void *ud)
{
  alloc_ = alloc;
  ud_ = ud;
}

// Linear search over the UDP clients (the CLU list is searched the same way).
int ClientTable::find_udp(const char *ip, std::uint16_t port, std::uint32_t id) const
{
  if (clients_ == nullptr || ip == nullptr)
  {
    return -1;
  }
  for (int i = 0; i < count_; ++i)
  {
    const Client &c = clients_[i];
    if (c.kind == ClientKind::Udp && c.id == id && c.port == port && std::strcmp(c.ip, ip) == 0)
    {
      return i;
    }
  }
  return -1;
}

// Linear search over the MQTT clients by the stored UUID with its NUL.
int ClientTable::find_mqtt(const char *uuid) const
{
  if (clients_ == nullptr || uuid == nullptr)
  {
    return -1;
  }
  for (int i = 0; i < count_; ++i)
  {
    if (clients_[i].kind == ClientKind::Mqtt && std::memcmp(clients_[i].uuid, uuid, kMqttIdLen + 1) == 0)
    {
      return i;
    }
  }
  return -1;
}

// Grows the table by kChunk entries through the allocator (the entries keep their place).
bool ClientTable::grow()
{
  if (count_ < cap_)
  {
    return true;
  }
  if (alloc_ == nullptr)
  {
    return false;
  }
  const int cap = cap_ + kChunk;
  void *grown = alloc_(ud_, clients_, static_cast<std::size_t>(cap_) * sizeof(Client),
                       static_cast<std::size_t>(cap) * sizeof(Client));
  if (grown == nullptr)
  {
    return false;
  }
  clients_ = static_cast<Client *>(grown);
  for (int i = cap_; i < cap; ++i)
  {
    clients_[i] = Client{};
  }
  cap_ = cap;
  return true;
}

// Fills the next entry (FUN_000cdab0) and its first report copy; on a failed copy the entry is cleared again.
Client *ClientTable::prepare(const ClientKey &key, const char *report, std::size_t len)
{
  if (!grow())
  {
    return nullptr;
  }
  Client &slot = clients_[count_];
  slot = {};
  slot.used = true;
  slot.kind = key.kind;
  slot.id = key.id;
  slot.port = key.port;
  slot.session = key.session;
  slot.life = kClientLife;
  std::snprintf(slot.ip, sizeof slot.ip, "%s", key.ip != nullptr ? key.ip : "");
  if (key.uuid != nullptr)
  {
    std::memcpy(slot.uuid, key.uuid, kMqttIdLen);
  }
  if (!store(slot, report, len))
  {
    slot = {};
    return nullptr;
  }
  return &slot;
}

// The prepared entry becomes part of the table.
void ClientTable::commit()
{
  if (count_ < cap_)
  {
    count_ += 1;
  }
}

// Frees the copy, shifts the later entries down and clears the freed last entry.
void ClientTable::remove(int index)
{
  if (clients_ == nullptr || index < 0 || index >= count_)
  {
    return;
  }
  free_prev(clients_[index]);
  for (int i = index; i < count_ - 1; ++i)
  {
    clients_[i] = clients_[i + 1];
  }
  clients_[count_ - 1] = {};
  count_ -= 1;
  // The open poll pass stays on the client it would handle next.
  if (cursor_ > index)
  {
    cursor_ -= 1;
  }
}

// A pass opens only for pending ticks; an open one is resumed, its ticks unchanged, and newer ticks stay pending.
// Ticks without a client are spent: the CLU handler of the tick finds an empty list, so they never count against
// the life of a client registered later.
bool ClientTable::open_poll(std::uint32_t &due)
{
  if (cursor_ != kNoPoll)
  {
    return true;
  }
  if (count_ == 0)
  {
    due = 0;
  }
  if (due == 0)
  {
    return false;
  }
  poll_ticks_ = client_life_ticks(due);
  due = 0;
  cursor_ = 0;
  return true;
}

// Length first, then the bytes.
bool ClientTable::differs(const Client &client, const char *report, std::size_t len)
{
  return len != client.prev_len || std::memcmp(report, client.prev, client.prev_len) != 0;
}

// Grows the client's block only when the report is longer than it; the NUL is copied with the text.
bool ClientTable::store(Client &client, const char *report, std::size_t len)
{
  const std::size_t need = len + 1;
  if (need > client.prev_cap)
  {
    if (alloc_ == nullptr)
    {
      return false;
    }
    void *grown = alloc_(ud_, client.prev, client.prev != nullptr ? client.prev_cap : 0, need);
    if (grown == nullptr)
    {
      return false;
    }
    client.prev = static_cast<char *>(grown);
    client.prev_cap = need;
  }
  std::memcpy(client.prev, report, len);
  client.prev[len] = '\0';
  client.prev_len = len;
  return true;
}

// Returns the client's block to the allocator.
void ClientTable::free_prev(Client &client)
{
  if (client.prev != nullptr && alloc_ != nullptr)
  {
    alloc_(ud_, client.prev, client.prev_cap, 0);
  }
  client.prev = nullptr;
  client.prev_cap = 0;
  client.prev_len = 0;
}

// Every copy, then the table itself.
void ClientTable::release()
{
  cursor_ = kNoPoll;
  if (clients_ == nullptr)
  {
    return;
  }
  for (int i = 0; i < count_; ++i)
  {
    free_prev(clients_[i]);
  }
  if (alloc_ != nullptr)
  {
    alloc_(ud_, clients_, static_cast<std::size_t>(cap_) * sizeof(Client), 0);
  }
  clients_ = nullptr;
  count_ = 0;
  cap_ = 0;
}

} // namespace grenton::runtime
