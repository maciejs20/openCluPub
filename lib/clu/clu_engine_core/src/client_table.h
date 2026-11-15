#pragma once

// Purpose: the client table of the CLU client reports without Lua (clientRegister / mqttRegister, F-34, P-10b):
// who a client is (UDP address and id, or MQTT session and UUID), its life in poll ticks and the copy of the last
// report sent, plus the fixed facts of the CLU code (life 60 ticks, at most 100 clients after the garbage collector,
// report id 1 for MQTT) and the head text of a report.  The value list of a client stays with the engine that
// evaluates it: `list` is the engine's handle of it (the Lua engine: a registry reference; the static engine: its own
// index).  The table and the report copies grow on demand through the owner's BlockAlloc.
//
// Threads: the owner engine's task only.  Invariants: entries 0 .. count()-1 are in registration order (the
// garbage collector drops from the front); every entry's `prev` is a block of `prev_cap` bytes or nullptr; an open
// poll pass has its cursor in 0 .. count().

#include <cstddef>
#include <cstdint>

#include "block_alloc.h"

namespace grenton::runtime
{

// Connection kind of a client (CLU connection_def.conn_type): 1 UDP (clientRegister), 2 MQTT (mqttRegister).
enum class ClientKind : std::uint8_t
{
  Udp = 1,
  Mqtt = 2,
};

// Length of an MQTT client id (a UUID text) and its stored copy with NUL (mqttRegister, 5.15.24 N:155613).
constexpr std::size_t kMqttIdLen = 36;
// Clients kept after the garbage collector (clientGarbageCollector: the oldest go while more are registered); it runs
// every poll tick; registration itself never limits.
constexpr int kMaxClients = 100;
// Client life in poll ticks, fixed by the CLU at registration (FUN_000cdab0 `0x3c`, 5.15.24 N:155365);
// ClientsAliveTime (feature 16) is stored but not read by the CLU code.
constexpr int kClientLife = 60;
// Report id of an MQTT client (mqttRegister calls buildReport with 1, N:155613).
constexpr std::uint32_t kMqttReportId = 1;
// List handle of a client without a list (LUA_NOREF of the Lua engine).
constexpr int kNoClientList = -2;

// Who a new client is: UDP address and id, or MQTT session and UUID.
struct ClientKey
{
  ClientKind kind = ClientKind::Udp;
  const char *ip = nullptr;
  std::uint16_t port = 0;
  std::uint32_t id = 0;
  std::uint32_t session = 0;
  const char *uuid = nullptr;
};

// One registered client.
struct Client
{
  bool used = false;
  ClientKind kind = ClientKind::Udp;
  std::uint32_t id = 0;
  std::uint32_t session = 0;
  char uuid[kMqttIdLen + 1] = {};
  std::uint16_t port = 0;
  int life = 0;
  int list = kNoClientList;
  char ip[16] = {};
  // Last report sent, a block of `prev_cap` bytes from the table's allocator (Z-13).
  char *prev = nullptr;
  std::size_t prev_len = 0;
  std::size_t prev_cap = 0;
};

// Report id of a client of `key` (an MQTT client always reports as 1).
constexpr std::uint32_t client_report_id(const ClientKey &key)
{
  return key.kind == ClientKind::Mqtt ? kMqttReportId : key.id;
}

// Poll ticks taken from every client's life in one pass when `due` ticks are pending: all of them, at most a whole
// life (the reports would only differ in the first one, so one read per pass is enough; terminalClient, N:155382).
constexpr int client_life_ticks(std::uint32_t due)
{
  return due > static_cast<std::uint32_t>(kClientLife) ? kClientLife : static_cast<int>(due);
}

// Writes the head "clientReport:<id>:{" of a report (buildReport, P-10b) into `out`; returns its length, or -1 when
// it does not fit (32 bytes always do).
int client_report_head(std::uint32_t id, char *out, std::size_t cap);

class ClientTable
{
public:
  ClientTable() = default;
  ClientTable(const ClientTable &) = delete;
  ClientTable &operator=(const ClientTable &) = delete;

  // Allocator of the table and of the report copies; a held block must come from the same allocator.
  void configure(BlockAlloc alloc, void *ud);
  // Registered clients.
  int count() const { return count_; }
  // Client `index` (0 .. count()-1, not checked).
  Client &at(int index) { return clients_[index]; }
  const Client &at(int index) const { return clients_[index]; }
  // Index of the UDP client with this (ip, port, id), or -1 (findUdpClient).
  int find_udp(const char *ip, std::uint16_t port, std::uint32_t id) const;
  // Index of the MQTT client with this UUID, or -1 (findMqttClient: 37-byte compare, NUL included).
  int find_mqtt(const char *uuid) const;
  // Fills the entry after the last one for `key` (life kClientLife, no list) with `report` (`len` bytes) as its
  // first previous report, without counting it yet: the caller attaches its list and calls commit().  nullptr
  // without memory (nothing changes).  The caller has removed an earlier client with the same key.
  Client *prepare(const ClientKey &key, const char *report, std::size_t len);
  // Counts the entry prepare() filled.
  void commit();
  // Removes the client at `index` (its report copy freed) and shifts the rest down; the caller has dropped its list.
  void remove(int index);
  // True when `report` (`len` bytes) differs from the client's last sent report.
  static bool differs(const Client &client, const char *report, std::size_t len);
  // Copies `report` (`len` bytes, NUL added) into the client's own block, growing it to the length; false without
  // memory (the previous text stays).
  bool store(Client &client, const char *report, std::size_t len);
  // Frees every report copy and the table (the caller has dropped every list); an open poll pass ends.
  void release();

  // Client poll pass of one tick (lClientClass_handlePollingTickEvent: every client is handled in one pass and each
  // changed report is sent, useful-source.c:14219-14235).  The engine's poll fills the caller's output batch; when it
  // is full, the pass stays open and the next call resumes at the next client, so no changed report is held back or
  // lost (Z-746).  Ticks that come while a pass is open wait for the next pass.
  // Opens a pass for the `due` pending ticks (taken and cleared) when none is open; true while a pass is open.
  // Without a client the ticks are cleared and no pass opens.
  bool open_poll(std::uint32_t &due);
  // Index of the next client of the open pass; the engine advances it (remove() keeps it on the same client).
  int &poll_cursor() { return cursor_; }
  // Life ticks the open pass takes from each client (client_life_ticks of its due ticks).
  int poll_ticks() const { return poll_ticks_; }
  // Ends the open pass.
  void close_poll() { cursor_ = kNoPoll; }

private:
  // Room for one more entry: the table grows by kChunk entries; false without memory.
  bool grow();
  // Frees the report copy of one client.
  void free_prev(Client &client);

  // The table grows by this many entries (memory on demand, no table for 100 "in reserve").
  static constexpr int kChunk = 8;
  // Cursor value while no poll pass is open.
  static constexpr int kNoPoll = -1;

  BlockAlloc alloc_ = nullptr;
  void *ud_ = nullptr;
  Client *clients_ = nullptr;
  int count_ = 0;
  int cap_ = 0;
  int cursor_ = kNoPoll;
  int poll_ticks_ = 0;
};

} // namespace grenton::runtime
