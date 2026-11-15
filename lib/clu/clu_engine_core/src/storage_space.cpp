// Space accounting of the Storage object (storage_space.h).

#include "storage_space.h"

namespace grenton::runtime::storage_space
{

// The float rounding of Storage_CheckFreeSpacePercent.
std::uint32_t used_space_percent(std::size_t used, std::size_t total)
{
  if (total == 0)
  {
    return 0;
  }
  return static_cast<std::uint32_t>(static_cast<double>(static_cast<float>(used)) * 100.0 /
                                        static_cast<double>(static_cast<float>(total)) +
                                    0.5);
}

} // namespace grenton::runtime::storage_space
