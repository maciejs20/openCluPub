#pragma once

// The fault catalogue of this image as a constant (lib/diag/diag_faults join() of the groups the board features and
// the startupPortal switch need; D11: portal codes only with PLATFORM_STARTUP_PORTAL): one source for the fault model
// (diag/fault_catalog.cpp) and the notifier's product header (notify/notify_product.h). Constant data: any task.

#include "bsp/board.h"
#include "core/build_switch.h"
#include "fault_catalog.h"

namespace faults
{

// The board features as an object of its own (a template argument cannot name the class-spec subobject).
inline constexpr board_model::Features kImageFeatures = board::kFeatures;

// The catalogue of this image, in catalogue order.
inline constexpr auto kBoardCatalog = join<kImageFeatures, build_switch::kStartupPortal>();

static_assert(valid(kBoardCatalog.data(), kBoardCatalog.size()), "board fault catalogue invalid");
static_assert(!kBoardCatalog.empty() && kBoardCatalog.size() <= kFullCount, "board fault catalogue size");

} // namespace faults
