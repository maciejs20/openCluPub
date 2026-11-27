// Purpose: registration of the Grenton object classes the caller passes (CLU: clu_builtin with the board's extras;
// GATE: the GATE list) into the runtime catalogue, each function at most once.

#include "clu_registry.h"

#include "clu/clu.h"

namespace clu_registry
{
namespace
{

// Registrations already done (grenton task or native test thread): the CLU built-ins and the SmartPanel classes (CLU
// identity) or a GATE list (GATE MODBUS: 7 functions; GATE ALARM: 10, docs/gate-alarm/alarm.md 9.1).
constexpr std::size_t kMaxExtra = 12;
Registration s_extra_done[kMaxExtra] = {};
std::size_t s_extra_count = 0;

// True when `fn` was already registered by an earlier call.
bool extra_done(Registration fn)
{
  for (std::size_t i = 0; i < s_extra_count; ++i)
  {
    if (s_extra_done[i] == fn)
    {
      return true;
    }
  }
  return false;
}

// Registers the extras not registered before; false when one fails or the record of done extras is full.
bool register_extras(const Registration *extra, std::size_t n)
{
  for (std::size_t i = 0; i < n; ++i)
  {
    if (extra[i] == nullptr || extra_done(extra[i]))
    {
      continue;
    }
    if (s_extra_count >= kMaxExtra || !extra[i]())
    {
      return false;
    }
    s_extra_done[s_extra_count++] = extra[i];
  }
  return true;
}

} // namespace

// Registers the extras of either identity; the identity is kept for the call sites and selects nothing: the CLU
// built-in classes come as an extra from clu_builtin.  A null list with n > 0 registers nothing.
bool register_all(Identity identity, const Registration *extra, std::size_t n)
{
  static_cast<void>(identity);
  if (extra == nullptr && n > 0)
  {
    return false;
  }
  return register_extras(extra, n);
}

// Returns the IP address declared in the CLU constructor during script loading.
std::uint32_t declared_clu_ip_u32()
{
  return clu_objects::clu::get_declared_ip_u32();
}

// Clears the stored declared CLU IP address.
void reset_declared_clu_ip()
{
  clu_objects::clu::reset_declared_ip();
}

} // namespace clu_registry
