#pragma once

// Senders of deferred req: answers, one entry per Lua job (Z-874 A3-09).  The CLU keeps the sender (address, port,
// session, connection) on the coroutine of each req: (handle_udp_call pushes them, udp_call_complete reads them back
// and answers through UDPs_SendResp; no lookup by session: docs/non-free/clu-firmware/code/topics/
// protocol-transport.c:1322-1392).  Here each entry carries the job id the Vm gave (runtime::ReqReply::job), so two
// req: of one frame session from two senders each get their own answer on their own route.
//
// Header-only templates over the host's entry type `E` (fields `used`, `job`, `session`, `route`); no state of
// their own: the caller's task (the grenton task).

#include <cstdint>
#include <span>

namespace grenton::proto
{

// First unused entry of `table`, or nullptr when every entry is used.
template <typename E> E *deferred_free(std::span<E> table)
{
  for (E &e : table)
  {
    if (!e.used)
    {
      return &e;
    }
  }
  return nullptr;
}

// Entry of job `job`, or nullptr (no entry, or job 0 which no Vm job has).
template <typename E> E *deferred_find(std::span<E> table, std::uint32_t job)
{
  if (job == 0)
  {
    return nullptr;
  }
  for (E &e : table)
  {
    if (e.used && e.job == job)
    {
      return &e;
    }
  }
  return nullptr;
}

// Frees every used entry whose job `pending(job)` no longer knows (dropped by a reload); returns how many.
template <typename E, typename Pending> int deferred_sweep(std::span<E> table, Pending pending)
{
  int freed = 0;
  for (E &e : table)
  {
    if (e.used && !pending(e.job))
    {
      e = E{};
      ++freed;
    }
  }
  return freed;
}

} // namespace grenton::proto
