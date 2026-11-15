// MFS long file name character rule (MFS_is_valid_lfn), see mfs_name.h.

#include "mfs_name.h"

#include <cstring>

namespace mfs
{

// No control character, not DEL and none of "*/:<>?\| (MFS_is_valid_lfn); the 0x20 check also keeps NUL out of
// strchr, which would match the terminator.
bool lfn_char(char c)
{
  const auto u = static_cast<unsigned char>(c);
  return u >= 0x20 && u != 0x7f && std::strchr("\"*/:<>?\\|", c) == nullptr;
}

} // namespace mfs
