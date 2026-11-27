// Implementation of the beWave hub connection state (bewave_link.h).
#include "bewave_link.h"

namespace bewave_map
{

// Changes State; state_seq grows on every change.
void Link::set_state(std::uint8_t s)
{
  if (s != state_)
  {
    state_ = s;
    ++state_seq_;
  }
}

// Sets LastError; OnError (error_seq) only on a change to a non-zero value.
void Link::set_error(LinkError e)
{
  if (e == error_)
  {
    return;
  }
  error_ = e;
  if (e != LinkError::None)
  {
    ++error_seq_;
  }
}

// Clears LastError when the current code is `e`; another code stays.
void Link::clear(LinkError e)
{
  if (error_ == e)
  {
    error_ = LinkError::None;
  }
}

// D11: the first hub is stored; a live message of the stored hub sets State 1 and clears 3; another MAC stops
// mapping (State 0, LastError 3) whether retained or live.
SystemResult Link::system_message(std::string_view mac, bool retained, std::uint32_t now_ms)
{
  SystemResult r;
  if (mac.empty())
  {
    return r;
  }
  seen_ = mac;
  if (hub_.empty())
  {
    hub_ = mac;
    r.hub_stored = true;
  }
  if (mac != hub_)
  {
    other_ = true;
    set_state(0);
    set_error(LinkError::NoLive);
    return r;
  }
  other_ = false;
  r.take_state = true;
  if (!retained)
  {
    last_live_ms_ = now_ms;
    live_seen_ = true;
    clear(LinkError::NoLive);
    set_state(1);
  }
  return r;
}

// Only the MAC now seen may be confirmed.
ConfirmResult Link::confirm_hub(std::string_view mac)
{
  if (mac.empty() || mac != seen_)
  {
    return ConfirmResult::NotSeen;
  }
  hub_ = mac;
  other_ = false;
  return ConfirmResult::Ok;
}

// State 1 → 0 when the last live message is `timeout_ms_` or more old (wrap-safe unsigned difference).
void Link::tick(std::uint32_t now_ms)
{
  if (state_ == 1 && now_ms - last_live_ms_ >= timeout_ms_)
  {
    set_state(0);
    set_error(LinkError::NoLive);
  }
}

} // namespace bewave_map
