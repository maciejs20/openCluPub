#pragma once

// Purpose: the FeatureHost of lib/modules/module_logic on the Lua engine: object slots, feature cells and events of
// the Vm reached through grenton_runtime (class_catalog.h).  Used by the module object adapters of modules_objects
// (io_din8, value_io), so both engines run one implementation of the module behaviour.
// Threads: the grenton task only, while the Lua state is valid; a host is a short-lived object on the stack of one
// plugin callback.

#include "feature_host.h"
#include "typed_cells.h"

#include <cstdint>

struct lua_State;

namespace grenton::runtime
{
struct FeatureCell;
}

namespace modules_objects
{

// FeatureHost over the Vm of `state`.
class LuaFeatureHost final : public module_logic::FeatureHost
{
public:
  // Binds the host to the running Lua state.
  explicit LuaFeatureHost(lua_State *state) : state_(state) {}

  // FeatureHost overrides: the contracts are in feature_host.h.
  bool read_int(int slot, int feature, std::int64_t &value) override;
  bool write_int(int slot, int feature, std::int64_t value) override;
  bool write_number(int slot, int feature, double value) override;
  void raise(int slot, int event) override;
  void raise_int(int slot, int event, std::int64_t arg) override;
  void raise_number(int slot, int event, double arg) override;
  std::uint32_t now_ms() override;
  std::uint32_t module_sn(int slot) override;
  std::uint8_t element_number(int slot) override;
  int find_element(int class_id, std::uint32_t sn, std::uint8_t number) override;
  double clu_feature(int feature) override;

private:
  lua_State *state_;
};

// obj:set(index, v) of a typed cell of `layout` (module_logic typed_cells.h, Z-844): reads argument 3 with
// luaL_checknumber or luaL_checkinteger (a wrong type raises the CLU Lua error) and stores it converted on the slot of
// self.  false when `index` is not a typed cell (the caller or the host writes the generic cell).
bool write_typed_cell(lua_State *state, const module_logic::typed_cells::Layout &layout, int index);

// Seeds a typed float cell (Load) of `layout` as the float 0.0; other cells unchanged.
void seed_typed_cell(grenton::runtime::FeatureCell &cell, const module_logic::typed_cells::Layout &layout, int index);

} // namespace modules_objects
