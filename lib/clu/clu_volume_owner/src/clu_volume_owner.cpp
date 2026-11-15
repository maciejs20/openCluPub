// Swap plan of the Grenton volumes per identity (see clu_volume_owner.h).

#include "clu_volume_owner.h"

#include <cstdio>
#include <cstring>

namespace clu_volume_owner
{

// Compares the marker text without its line end with the current identity.
Plan plan(const char *stored, const char *current)
{
  if (stored == nullptr || stored[0] == '\0' || stored[0] == '\n' || stored[0] == '\r')
  {
    return Plan::Claim;
  }
  std::size_t n = std::strlen(stored);
  while (n > 0 && (stored[n - 1] == '\n' || stored[n - 1] == '\r'))
  {
    --n;
  }
  const char *cur = current != nullptr ? current : "";
  return std::strlen(cur) == n && std::strncmp(stored, cur, n) == 0 ? Plan::Keep : Plan::Swap;
}

// snprintf into the caller's buffer; a cut path is refused.
bool stash_path(char *dst, std::size_t cap, const char *identity, const char *entry)
{
  if (dst == nullptr || cap == 0 || identity == nullptr || identity[0] == '\0' || entry == nullptr ||
      entry[0] == '\0')
  {
    return false;
  }
  const int n = std::snprintf(dst, cap, "%s/%s%s", kStashRoot, identity, entry);
  return n > 0 && static_cast<std::size_t>(n) < cap;
}

// Rules 1-3 of the header, on the state after each earlier rule.
EntryActions entry_actions(const EntryState &state)
{
  EntryActions a;
  bool live = state.live_exists;
  if (live && state.live_empty_dir)
  {
    a.remove_live = true;
    live = false;
  }
  if (live && !state.old_stash_exists)
  {
    a.live_to_old = true;
    live = false;
  }
  a.new_to_live = !live && state.new_stash_exists;
  return a;
}

} // namespace clu_volume_owner
