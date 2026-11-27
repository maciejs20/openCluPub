// The fault catalogue of this image (diag/faults.h): the constant of diag/board_catalog.h as a span, and whether a
// full-catalogue code belongs to it. Constant data: any task.

#include "diag/faults.h"

#include "diag/board_catalog.h"

namespace faults
{

// See diag/faults.h.
std::span<const CatalogEntry> board_catalog()
{
  return kBoardCatalog;
}

// See diag/faults.h.
bool in_board_catalog(uint8_t full_index)
{
  return full_index < kFullCount && needed(need_of(full_index), kImageFeatures, build_switch::kStartupPortal);
}

} // namespace faults
