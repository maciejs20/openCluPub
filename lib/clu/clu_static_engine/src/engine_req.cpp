// req: answers and client reports of the static engine (static_engine.h): the ReqHost of req_answer.h over the object
// calls, the counters of refused and unanswered bodies, the client table of the CLU (clu_engine_core client_table.h)
// with the value list of every client kept as its entries, and the client poll of the CLU timer (Vm::poll_clients of
// the Lua engine: life, report rebuild, the changed reports, the garbage collector).

#include "static_engine.h"

#include <cstdio>
#include <cstring>

#include "req_grammar.h"

namespace grenton::static_engine
{
namespace
{

namespace rt = grenton::runtime;

// The client lists grow by this many handles (memory on demand like the client table itself).
constexpr int kListChunk = 8;

// Engine of a ReqHost context.
Engine &engine_of(void *ctx)
{
  return *static_cast<Engine *>(ctx);
}

// The client address as the client table keeps it (Client::ip, 15 characters and the NUL).
void ip_text(std::string_view ip, char (&out)[16])
{
  const std::size_t n = ip.size() < sizeof out - 1 ? ip.size() : sizeof out - 1;
  std::memcpy(out, ip.data(), n);
  out[n] = '\0';
}

} // namespace

// lua_Alloc contract over the platform: grow keeps the old bytes, size 0 frees.
void *Engine::client_alloc(void *ud, void *ptr, std::size_t old, std::size_t n)
{
  Engine &e = engine_of(ud);
  if (n == 0)
  {
    if (ptr != nullptr)
    {
      e.pf_.release(e.pf_.ctx, ptr);
    }
    return nullptr;
  }
  void *grown = e.pf_.allocate(e.pf_.ctx, n, "static clients");
  if (grown == nullptr)
  {
    return nullptr;
  }
  if (ptr != nullptr)
  {
    std::memcpy(grown, ptr, old < n ? old : n);
    e.pf_.release(e.pf_.ctx, ptr);
  }
  return grown;
}

// The host functions of req_answer.h: every call goes to the object calls, the user variables to the engine's
// variables; the client calls to the table.
ss::ReqHost Engine::req_host()
{
  ss::ReqHost h;
  h.ctx = this;
  h.get = [](void *ctx, std::uint16_t object, std::uint8_t feature, ss::Value &out)
  { return engine_of(ctx).call_get(object, feature, out); };
  h.set = [](void *ctx, std::uint16_t object, std::uint8_t feature, const ss::Value &value, ss::Value &out)
  { return engine_of(ctx).call_set(object, feature, value, out); };
  h.execute = [](void *ctx, std::uint16_t object, std::uint8_t method, const ss::Value *args, std::uint8_t argc,
                 ss::Value &out) { return engine_of(ctx).call_execute(object, method, args, argc, out); };
  h.get_var = [](void *ctx, std::uint16_t var, ss::Value &out) { return engine_of(ctx).var_value(var, out); };
  h.set_var = [](void *ctx, std::uint16_t var, const ss::Value &value) { return engine_of(ctx).set_var(var, value); };
  h.find_global = [](void *ctx, std::string_view name) { return engine_of(ctx).find_global(name); };
  h.set_global = [](void *ctx, std::string_view name, const ss::Value &value)
  { return engine_of(ctx).set_global(name, value); };
  h.client_drop = [](void *ctx, const ss::ClientKey &key) { engine_of(ctx).drop_client(key); };
  h.client_keep = [](void *ctx, const ss::ClientKey &key, const ss::Program &, const ss::ReqList &list)
  { return engine_of(ctx).keep_client(key, list); };
  return h;
}

// Keeps the start of a refused body for the dashboard (printable bytes only).
void Engine::note_refused(const char *body, std::size_t len, ss::AnomalyKind kind)
{
  const std::size_t n = len < sizeof counters_.last_refused - 1 ? len : sizeof counters_.last_refused - 1;
  for (std::size_t i = 0; i < n; ++i)
  {
    const unsigned char c = static_cast<unsigned char>(body[i]);
    counters_.last_refused[i] = c >= 0x20 && c < 0x7F ? static_cast<char>(c) : '?';
  }
  counters_.last_refused[n] = '\0';
  counters_.last_refused_kind = kind;
  counters_.has_refused = true;
}

// Parse, answer, run the raised events, count (A-104: a refused body and a failed call get no answer, F-31).
ReqResult Engine::answer(char *body, std::size_t len, char *out)
{
  ReqResult r;
  // The refused text is kept before the parse decodes the strings in place.
  char copy[sizeof counters_.last_refused];
  const std::size_t n = len < sizeof copy ? len : sizeof copy;
  std::memcpy(copy, body, n);
  ss::ReqCall call;
  const ss::ReqParse parsed = ss::parse_req(p_, body, len, call);
  ss::count_parse(counters_.req, parsed);
  if (!parsed.ok)
  {
    note_refused(copy, n, parsed.kind);
    out[0] = '\0';
    r.refused = true;
    r.kind = parsed.kind;
    return r;
  }
  const ss::ReqAnswer a = ss::answer_req(p_, call, req_host(), sizes_.report_max, out);
  // The events the body raised run before its answer is sent, as on the Lua engine and the CLU command queue (Z-909,
  // op. 2026-11-05); bounded by the per-pass limit like every other pass.
  events_this_pass_ = 0;
  run_events();
  ss::count_answer(counters_.req, a);
  r.answered = a.answered();
  r.len = a.len;
  r.why = a.why;
  return r;
}

// A free list handle, the handle table grown by kListChunk on demand; -1 without memory.
int Engine::take_list_handle()
{
  for (int i = 0; i < list_cap_; ++i)
  {
    if (lists_[i] == nullptr)
    {
      return i;
    }
  }
  const int cap = list_cap_ + kListChunk;
  const std::size_t bytes = static_cast<std::size_t>(cap) * (sizeof(ss::ReqEntry *) + sizeof(std::uint16_t));
  auto *grown = static_cast<unsigned char *>(pf_.allocate(pf_.ctx, bytes, "static client lists"));
  if (grown == nullptr)
  {
    return -1;
  }
  auto **ptrs = reinterpret_cast<ss::ReqEntry **>(grown);
  auto *counts = reinterpret_cast<std::uint16_t *>(grown + static_cast<std::size_t>(cap) * sizeof(ss::ReqEntry *));
  for (int i = 0; i < cap; ++i)
  {
    ptrs[i] = i < list_cap_ ? lists_[i] : nullptr;
    counts[i] = i < list_cap_ ? list_counts_[i] : 0;
  }
  if (lists_ != nullptr)
  {
    pf_.release(pf_.ctx, lists_);
  }
  lists_ = ptrs;
  list_counts_ = counts;
  const int handle = list_cap_;
  list_cap_ = cap;
  return handle;
}

// The entries of `list` into a block of their own under `handle` (one entry at least, so an empty list still has a
// block); false without memory.
bool Engine::store_list(int handle, const ss::ReqList &list)
{
  const std::size_t count = list.count;
  auto *entries = static_cast<ss::ReqEntry *>(
      pf_.allocate(pf_.ctx, sizeof(ss::ReqEntry) * (count > 0 ? count : 1u), "static client list"));
  if (entries == nullptr)
  {
    return false;
  }
  std::uint16_t cursor = 0;
  std::uint16_t n = 0;
  ss::ReqEntry e;
  std::string_view name;
  while (n < count && ss::list_entry(p_, list, cursor, e, &name))
  {
    // A "name" of a global om.lua does not declare: the client reads the global, which a later setVar may create,
    // so it gets its variable now (nil until then, P-46).
    if (!name.empty())
    {
      e.var = find_global(name);
      e.var = e.var != ss::kNone ? e.var : create_global(name);
      if (e.var == ss::kNone)
      {
        pf_.release(pf_.ctx, entries);
        return false;
      }
    }
    entries[n++] = e;
  }
  lists_[handle] = entries;
  list_counts_[handle] = n;
  return true;
}

// clientRegister keeps a new client: its entries under a list handle, its first report (rebuilt in the report block:
// the answer buffer holds only what the req: answer shows) as the previous one.
bool Engine::keep_client(const ss::ClientKey &key, const ss::ReqList &list)
{
  const int handle = ensure_report_buffer() ? take_list_handle() : -1;
  if (handle < 0 || !store_list(handle, list))
  {
    return false;
  }
  const ss::ReqAnswer first =
      ss::client_report(key.id, lists_[handle], list_counts_[handle], req_host(), report_, sizes_.report_max);
  char ip[16];
  ip_text(key.ip, ip);
  rt::ClientKey k;
  k.kind = rt::ClientKind::Udp;
  k.ip = ip;
  k.port = key.port;
  k.id = key.id;
  rt::Client *c = first.answered() ? clients_.prepare(k, report_, first.len) : nullptr;
  if (c == nullptr)
  {
    pf_.release(pf_.ctx, lists_[handle]);
    lists_[handle] = nullptr;
    list_counts_[handle] = 0;
    return false;
  }
  c->list = handle;
  clients_.commit();
  return true;
}

// clientDestroy / the drop before clientRegister: the UDP client with this address, port and id.
void Engine::drop_client(const ss::ClientKey &key)
{
  char ip[16];
  ip_text(key.ip, ip);
  const int index = clients_.find_udp(ip, key.port, key.id);
  if (index >= 0)
  {
    drop_client_at(index);
  }
}

// Frees the entries of client `index` and removes it.
void Engine::drop_client_at(int index)
{
  if (index < 0 || index >= clients_.count())
  {
    return;
  }
  const int handle = clients_.at(index).list;
  if (handle >= 0 && handle < list_cap_ && lists_[handle] != nullptr)
  {
    pf_.release(pf_.ctx, lists_[handle]);
    lists_[handle] = nullptr;
    list_counts_[handle] = 0;
  }
  clients_.remove(index);
}

// Every client (a new script, forget).
void Engine::drop_all_clients()
{
  while (clients_.count() > 0)
  {
    drop_client_at(clients_.count() - 1);
  }
}

// The report block of report_max bytes, taken with the first client and kept.
bool Engine::ensure_report_buffer()
{
  if (report_ == nullptr && sizes_.report_max > 0)
  {
    report_ = static_cast<char *>(pf_.allocate(pf_.ctx, sizes_.report_max, "static client report"));
  }
  return report_ != nullptr;
}

// The report of client `client` into the report block; false (counted) when it fails or is too long.
bool Engine::build_report(int client, std::size_t &len)
{
  const rt::Client &c = clients_.at(client);
  const bool listed = c.list >= 0 && c.list < list_cap_ && lists_[c.list] != nullptr;
  const ss::ReqAnswer a =
      listed ? ss::client_report(c.id, lists_[c.list], list_counts_[c.list], req_host(), report_, sizes_.report_max)
             : ss::ReqAnswer{ss::NoAnswer::CallError, 0};
  if (!a.answered())
  {
    counters_.reports_too_long += 1;
    return false;
  }
  len = a.len;
  return true;
}

// Vm::poll_clients: a pass of the client table takes its due ticks (at most a whole life at once) from every life,
// drops a dead client and rebuilds the report of the others once, handing it out when it changed; a full `out`
// leaves the pass open for the next call (every changed report of the tick is sent, Z-746); at the end of the pass
// the oldest go while more than kMaxClients remain.
int Engine::poll_clients(ClientReport *out, int cap)
{
  // The collection of the pass that ended at the last call: run there it would free what `out` points at (Z-898).
  if (collect_due_)
  {
    collect_due_ = false;
    while (clients_.count() > rt::kMaxClients)
    {
      drop_client_at(0);
    }
  }
  if (!clients_.open_poll(polls_due_) || out == nullptr || cap <= 0 || report_ == nullptr)
  {
    return 0;
  }
  int ready = 0;
  int &i = clients_.poll_cursor();
  while (i < clients_.count())
  {
    if (ready >= cap)
    {
      return ready;
    }
    rt::Client &c = clients_.at(i);
    c.life -= clients_.poll_ticks();
    if (c.life <= 0)
    {
      drop_client_at(i);
      continue;
    }
    std::size_t len = 0;
    if (build_report(i, len) && rt::ClientTable::differs(c, report_, len) && clients_.store(c, report_, len))
    {
      std::snprintf(out[ready].ip, sizeof out[ready].ip, "%s", c.ip);
      out[ready].port = c.port;
      out[ready].text = c.prev;
      out[ready].len = c.prev_len;
      ready += 1;
    }
    ++i;
  }
  clients_.close_poll();
  collect_due_ = true;
  return ready;
}

} // namespace grenton::static_engine
