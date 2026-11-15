// Typed feature cells of the TF-Bus element classes (typed_cells.h, Z-844): which Lua argument each setter reads and
// the conversion the CLU applies before it stores the value.  CLU sources in typed_cells.h.

#include "typed_cells.h"

#include "clu_number.h"

namespace module_logic::typed_cells
{

// HoldDelay, HoldInterval and Load read luaL_checknumber; DistributedLogicGroup and StatisticState luaL_checkinteger.
Arg arg_kind(const Layout &layout, int feature)
{
  if (feature < 0)
  {
    return Arg::None;
  }
  if (feature == layout.hold_delay || feature == layout.hold_interval || feature == layout.load)
  {
    return Arg::Number;
  }
  if (feature == layout.dl_group || feature == layout.statistic_state)
  {
    return Arg::Integer;
  }
  return Arg::None;
}

// Load is the only float cell among the typed cells (lmeasure_load pushes a float).
bool float_cell(const Layout &layout, int feature)
{
  return feature >= 0 && feature == layout.load;
}

// Converts and stores like the CLU setter of the feature (see typed_cells.h).
void store(FeatureHost &host, const Layout &layout, int slot, int feature, double number, std::int64_t integer)
{
  if (feature < 0)
  {
    return;
  }
  if (feature == layout.hold_delay || feature == layout.hold_interval)
  {
    host.write_int(slot, feature, grenton::runtime::clu_d2iz(number));
  }
  else if (feature == layout.dl_group)
  {
    host.write_int(slot, feature, static_cast<std::uint32_t>(integer));
  }
  else if (feature == layout.statistic_state)
  {
    host.write_int(slot, feature, integer);
  }
  else if (feature == layout.load)
  {
    host.write_number(slot, feature, static_cast<double>(static_cast<float>(number)));
  }
}

} // namespace module_logic::typed_cells
