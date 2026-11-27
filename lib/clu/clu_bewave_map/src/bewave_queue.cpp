// Implementation of the GATE ALARM command queue (bewave_queue.h).
#include "bewave_queue.h"

#include <algorithm>

namespace bewave_map
{
namespace
{

// Same target (kind and number).
template <typename A, typename B> bool same_target(const A &a, const B &b)
{
  return a.kind == b.kind && a.nr == b.nr;
}

} // namespace

// A pending command of the same target is replaced, so only a new target needs a free place.
bool Queue::full_for(const Command &c) const
{
  const bool pending =
      std::any_of(pending_.begin(), pending_.end(), [&](const Command &p) { return same_target(p, c); });
  return !pending && pending_.size() >= depth_;
}

// Replaces in place (keeps the queue position of the first pending command of that target).
PushResult Queue::push(const Command &c)
{
  for (Command &p : pending_)
  {
    if (same_target(p, c))
    {
      p = c;
      ++counters_.coalesced;
      return PushResult::Coalesced;
    }
  }
  if (pending_.size() >= depth_)
  {
    return PushResult::Full;
  }
  pending_.push_back(c);
  return PushResult::Queued;
}

// Drops releases older than the window, then counts the target's releases inside it.
bool Queue::under_rate(const Command &c, std::uint32_t now_ms)
{
  history_.erase(std::remove_if(history_.begin(), history_.end(),
                                [&](const Sent &s) { return now_ms - s.at_ms >= kRateWindowMs; }),
                 history_.end());
  const auto n = std::count_if(history_.begin(), history_.end(), [&](const Sent &s) { return same_target(s, c); });
  return n < per_s_;
}

// Oldest pending command under its rate limit leaves the queue.
bool Queue::take_ready(std::uint32_t now_ms, Command &out)
{
  for (auto it = pending_.begin(); it != pending_.end(); ++it)
  {
    if (under_rate(*it, now_ms))
    {
      out = *it;
      pending_.erase(it);
      return true;
    }
  }
  return false;
}

// Head of the queue unless the target already has a newer pending command.
void Queue::restore(const Command &c)
{
  if (std::any_of(pending_.begin(), pending_.end(), [&](const Command &p) { return same_target(p, c); }))
  {
    return;
  }
  pending_.insert(pending_.begin(), c);
}

// Rate history, sent counter and watch entry (it replaces an older one of the same target).
void Queue::mark_sent(const Command &c, std::uint32_t now_ms)
{
  history_.push_back({c.kind, c.nr, now_ms});
  ++counters_.sent;
  watched_.erase(std::remove_if(watched_.begin(), watched_.end(),
                                [&](const Watched &w) { return same_target(w.cmd, c); }),
                 watched_.end());
  if (c.kind != TargetKind::Scene)
  {
    watched_.push_back({c, now_ms});
  }
}

// Confirmed entries leave silently; timed-out ones are counted once and leave.
void Queue::watch(std::uint32_t now_ms, const std::function<std::int8_t(const Command &)> &value_of)
{
  watched_.erase(std::remove_if(watched_.begin(), watched_.end(),
                                [&](const Watched &w)
                                {
                                  if (value_of(w.cmd) == expected(w.cmd.action))
                                  {
                                    return true;
                                  }
                                  if (now_ms - w.at_ms >= unconfirmed_ms_)
                                  {
                                    ++counters_.unconfirmed;
                                    return true;
                                  }
                                  return false;
                                }),
                 watched_.end());
}

} // namespace bewave_map
