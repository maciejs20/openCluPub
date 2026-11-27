// Purpose: pure decisions of the GATE ALARM objects (alarm_logic.h, docs/gate-alarm/alarm.md 2, 4.2, 5).  Any thread.

#include "alarm_logic.h"

#include <cstring>

namespace gate_alarm_objects
{

// Port 1-65535 (object_satel_v1.xml feature 3).
bool satel_port_accepts(std::int64_t port)
{
  return port >= 1 && port <= 65535;
}

// UpdateTime 1000-20000 (object_satel_v1.xml feature 5).
bool satel_update_accepts(std::int64_t ms)
{
  return ms >= 1000 && ms <= 20000;
}

// EncryptionEnabled is a bool feature: 0 or 1.
bool encryption_accepts(std::int64_t flag)
{
  return flag == 0 || flag == 1;
}

// Nr 1..max (feature 1 of every Satel and Jablotron element class).
bool nr_accepts(std::int64_t nr, std::int64_t max)
{
  return nr >= 1 && nr <= max;
}

// "_" or a decimal number 0-99999 written with 1-5 digits (object_satel_output_v1.xml feature 2).
bool output_password_accepts(const char *text)
{
  if (text == nullptr)
  {
    return false;
  }
  if (std::strcmp(text, kUseAdminCode) == 0)
  {
    return true;
  }
  const std::size_t n = std::strlen(text);
  if (n == 0 || n > 5)
  {
    return false;
  }
  for (std::size_t i = 0; i < n; ++i)
  {
    if (text[i] < '0' || text[i] > '9')
    {
      return false;
    }
  }
  return true;
}

// UpdatePeriod 500-25000 (object_jablotron_v1.xml feature 1).
bool jablotron_update_accepts(std::int64_t ms)
{
  return ms >= 500 && ms <= 25000;
}

// `admin` for "_", else `user` as is.
const char *effective_code(const char *user, const char *admin)
{
  return std::strcmp(user, kUseAdminCode) == 0 ? admin : user;
}

// OnChange first, then the 0 <-> 1 step event.
grenton::value_events::Plan value_change(std::int8_t prev, std::int8_t next)
{
  grenton::value_events::Plan plan;
  if (prev == next)
  {
    return plan;
  }
  plan.add(kOnChange);
  if (prev == 0 && next == 1)
  {
    plan.add(kOnRise);
  }
  else if (prev == 1 && next == 0)
  {
    plan.add(kOnFall);
  }
  return plan;
}

// Link events from the moved counters; `seen` takes the new values.
grenton::value_events::Plan link_change(LinkSeen &seen, std::int8_t state, std::uint32_t state_seq, std::uint8_t error,
                                        std::uint32_t error_seq)
{
  grenton::value_events::Plan plan;
  if (state_seq != seen.state_seq && state != seen.state)
  {
    if (seen.state == 0 && state == 1)
    {
      plan.add(kOnConnected);
    }
    else if (seen.state == 1 && state == 0)
    {
      plan.add(kOnDisconnected);
    }
    seen.state = state;
  }
  seen.state_seq = state_seq;
  if (error_seq != seen.error_seq && error != 0)
  {
    plan.add(kOnError);
  }
  seen.error_seq = error_seq;
  return plan;
}

} // namespace gate_alarm_objects
