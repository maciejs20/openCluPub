#pragma once

// Purpose: the typed feature cells of the TF-Bus element classes that the CLU writes through its own setter instead of
// a generic cell (Z-844): DIN HoldDelay / HoldInterval (`(int32)luaL_checknumber`, lDinClass_HoldDelay /
// HoldInterval dump 0x99488-0x994e4), DistributedLogicGroup (`(uint32)luaL_checkinteger`, zero-extended getter,
// lDinClass_SM_group dump 0x993c8, lDoutClass_SM_group dump 0x99ba6), StatisticState (luaL_checkinteger, integer)
// and Load (`(float)luaL_checknumber`, float getter, lmeasure_load ann:160280).  Both engines read the Lua argument
// of the kind arg_kind() names and pass it to store().
//
// Threads: the grenton task only (and a native test).  Invariant: stateless; the values stay in the engine cells.

#include "feature_host.h"

#include <cstdint>

namespace module_logic::typed_cells
{

// Feature indexes of the typed cells of one class; -1 = the class has no such feature.
struct Layout
{
  int hold_delay;
  int hold_interval;
  int dl_group;
  int statistic_state;
  int load;
};

// DOUT (class 4): 6 DistributedLogicGroup, 1 StatisticState, 2 Load (module_2_0_IO_MODULE_DIN_8 XML).
constexpr Layout kDout{-1, -1, 6, 1, 2};
// DIN (class 3): 2 HoldDelay, 3 HoldInterval, 6 DistributedLogicGroup, 4 StatisticState, 5 Load.
constexpr Layout kDin{2, 3, 6, 4, 5};
// AnalogIN / PowerSupplyVoltage (class 12): 7 StatisticState, 8 Load (lAnalogINClass_Properties dump 0x1f950).
constexpr Layout kAnalogIn{-1, -1, -1, 7, 8};
// AnalogOUT (class 13): 6 StatisticState, 7 Load (lAnalogOUTClass_Properties dump 0x1f9a4-0x1f9c4).
constexpr Layout kAnalogOut{-1, -1, -1, 6, 7};

// Lua argument a typed setter reads: None = not a typed cell (generic cell write).
enum class Arg : std::uint8_t
{
  None,
  Number,  // luaL_checknumber
  Integer, // luaL_checkinteger
};

// Argument kind of feature `feature` of a class with `layout`.
Arg arg_kind(const Layout &layout, int feature);

// True when feature `feature` is a float cell (Load): seeded as 0.0, read back as a float.
bool float_cell(const Layout &layout, int feature);

// Stores the setter argument of typed feature `feature` of object `slot`: `number` for an Arg::Number feature,
// `integer` for an Arg::Integer one.  HoldDelay / HoldInterval: int32 of the number (__aeabi_d2iz); DL group: the
// uint32 of the integer; StatisticState: the integer; Load: the float of the number.  Not a typed cell: no change.
void store(FeatureHost &host, const Layout &layout, int slot, int feature, double number, std::int64_t integer);

} // namespace module_logic::typed_cells
