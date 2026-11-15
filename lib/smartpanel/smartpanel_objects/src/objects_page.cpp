// PANEL_PAGE (class 19) plugin like CLU 5.15.24 (build/spec-smartpanel-objects.md G1-G6): setters, getters and
// methods, and the events OnPageOpen / OnPageClose / OnDraw / OnTherm1..4ModeButtonClick.
//
// CLU memory of a page object (init IMG 0xaeb1c, 250 B zeroed) is reproduced where Lua can see it, in a PageState
// created at OBJECT:new (on-demand rule, operator 2026-10-13) and freed on script reload:
//   - Object_k_Id area (24 B): on a page that is not a thermostat page only byte 0 is written ((uint8)atoi, 17 and
//     more -> 0); on a thermostat page (PageType 2) the whole text.  The getter answers by the current PageType:
//     0 -> nil, 2 -> the text, other -> the integer of byte 0.
//   - Object_k_Name (15 characters + NUL) directly followed by Object_k_CustomIcon (9 + NUL): a 15-character name
//     puts its NUL on the first icon byte and a later icon extends the name read back (CLU overlap, operator
//     2026-10-14: reproduced).
// The feature cells of Name and CustomIcon keep what the module received (the snapshot and the thermostat page
// read them); the Lua getters read the CLU memory.
//
// Setters: PageType / DLG numeric through luaL_checknumber with the CLU casts; PageName / Name longer than 15 ->
// 0 results; CustomIcon longer than 9 -> nil, nothing stored; texts through luaL_checklstring (Lua error for a
// non-string).  Object_k_Id on a thermostat page: an id without "CLU" naming no Thermostat is refused (0 results,
// the host hook is told); an id longer than 23 is refused with nil (A-48, the CLU overflows its heap).
// Methods 0, 1, 3-10 are the same code as set(index); 2 and 11+ answer nil.
//
// Called from the grenton task only.

#include "objects_page.h"

// <climits> before lua.hpp: ESP limits.h lacks LLONG_MAX which Lua 5.3 requires.
#include <climits>
#include <cstdio>
#include <cstring>

#include "lua.hpp"

#include "class_catalog.h"
#include "clu_convert.h"
#include "object_table.h"
#include "smartpanel_page.h"

namespace smartpanel
{
namespace
{

// PANEL_PAGE event indices (kFw0Obj4Events[]).
constexpr int kEvtPageOpen    = 0;
constexpr int kEvtPageClose   = 1;
constexpr int kEvtOnDraw      = 2;
constexpr int kEvtThermBase   = 4; // events 4-7: OnTherm1..4ModeButtonClick
// PANEL_PAGE properties (IMG 0x21af0).
constexpr int kFeatPageType   = 0;
constexpr int kFeatPageName   = 1;
constexpr int kFeatFirstId    = 3;  // 3, 5, 7, 9
constexpr int kFeatLastName   = 10; // names 4, 6, 8, 10
constexpr int kFeatFirstDlg   = 11; // 11-14
constexpr int kFeatLastDlg    = 14;
constexpr int kFeatFirstIcon  = 15; // 15-18
constexpr int kFeatLastIcon   = 18;
// Last method index of the class (IMG 0x21ac4: 0-10; 2 is nil).
constexpr int kLastMethod     = 10;
constexpr int kNilMethod      = 2;
// Thermostat page type and the Thermostat class (module_SMART_PANEL_FM_4_fv07_03.h, object_thermostat_v2).
constexpr std::int64_t kPageTypeThermostats = 2;
constexpr int kClassThermostat = 18;
// MultiFanACThermostat: a device of the same thermostat pool (FUN_000a4a84 / FUN_000a5f1c).
constexpr int kClassMultiFan   = 46;
constexpr int kMaxThermostats  = 64; // thermostat pool of the CLU (5.15.24 FUN_000a4aca: 0x40 items)
// Byte layout of one page object (offsets relative to the Name start +0x2A): Name 15 + NUL, icon at +15.
constexpr std::size_t kIdArea = 24;
constexpr std::size_t kIconOffset = 15;
constexpr std::size_t kNameIconArea = kIconOffset + kPageStrMaxObjIcon + 1; // 25: icon NUL at most at [24]
// Object_k_Id on another page type: a value of 17 or more is stored as 0 (method_set_object_id).
constexpr std::uint8_t kMaxButtonId = 16;
constexpr int kObjects = 4;

// CLU memory of one PANEL_PAGE that Lua reads back.
struct PageState
{
  char id[kObjects][kIdArea];
  char name_icon[kObjects][kNameIconArea];
};

// Page states, keyed by the Vm slot; created at OBJECT:new, freed on reload.
object_table::ObjectTable<PageState> s_pages{"panel_page", static_cast<std::size_t>(grenton::runtime::kVmSlotCap)};

// Host hook for a refused Object_X_Id set (register_page_id_refused_hook); written once at start.
PageIdRefusedHook s_id_refused_hook = nullptr;

// Page state of `slot`, or nullptr (out of range or no memory at OBJECT:new).  Never allocates.
PageState *page_at(int slot)
{
  if (slot < 0 || slot >= grenton::runtime::kVmSlotCap)
  {
    return nullptr;
  }
  return s_pages.find(slot);
}

// Current PageType of the page at `slot` (0 when unknown).
std::int64_t page_type_of(lua_State *state, int slot)
{
  std::int64_t page_type = 0;
  grenton::runtime::read_int_feature(state, slot, kFeatPageType, page_type);
  return page_type;
}

// True when `id` is the symbol of an object of class `class_id` of the loaded script.
bool names_object_of(lua_State *state, int class_id, const char *id)
{
  int slots[kMaxThermostats];
  const int count = grenton::runtime::collect_class_slots(state, class_id, slots, kMaxThermostats);
  for (int i = 0; i < count; ++i)
  {
    if (std::strcmp(grenton::runtime::slot_name(state, slots[i]), id) == 0)
    {
      return true;
    }
  }
  return false;
}

// True when `id` is the symbol of a device of the thermostat pool (FUN_000a4aca walks the 64 pool items, shared by
// Thermostat 18 and MultiFanACThermostat 46).
bool names_thermostat(lua_State *state, const char *id)
{
  return names_object_of(state, kClassThermostat, id) || names_object_of(state, kClassMultiFan, id);
}

// OBJECT:new of PANEL_PAGE: creates the zeroed CLU memory of the page (no memory: the getters fall back to the
// feature cells).
void construct_page(lua_State * /*state*/, int slot)
{
  s_pages.find_or_create(slot);
}

// Object_k_Id set (method_set_object_id, N:129124).  Returns the result count.
int set_object_id(lua_State *state, int slot, int k)
{
  const char *id = luaL_checklstring(state, 3, nullptr);
  PageState *ps = page_at(slot);
  if (page_type_of(state, slot) != kPageTypeThermostats)
  {
    const std::uint8_t b = clu_atoi_u8(id);
    if (ps != nullptr)
    {
      ps->id[k][0] = static_cast<char>(b > kMaxButtonId ? 0u : b);
    }
    lua_pushnil(state);
    return 1;
  }
  if (std::strlen(id) > kPageStrMaxObjId)
  {
    // A-48: the CLU copies up to 208 characters past its 24-byte area; the panel refuses with nil.
    lua_pushnil(state);
    return 1;
  }
  if (page_obj_id_refused(kPageTypeThermostats, id, names_thermostat(state, id)))
  {
    if (s_id_refused_hook != nullptr)
    {
      s_id_refused_hook(state, slot, k + 1, id);
    }
    return 0;
  }
  if (ps != nullptr)
  {
    std::strcpy(ps->id[k], id);
  }
  lua_pushnil(state);
  return 1;
}

// PageName / Object_k_Name set (method_set_page_name N:129103, method_set_object_name N:129186): 16 characters or
// more -> 0 results; else stored (cell = what the module got; a name also goes into the CLU memory with its NUL).
int set_name(lua_State *state, int slot, int index)
{
  const char *txt = luaL_checklstring(state, 3, nullptr);
  if (std::strlen(txt) > page_str_max_len(index))
  {
    return 0;
  }
  grenton::runtime::write_str_feature(state, slot, index, txt);
  PageState *ps = page_at(slot);
  if (index != kFeatPageName && ps != nullptr)
  {
    std::strcpy(ps->name_icon[(index - kFeatFirstId - 1) / 2], txt);
  }
  lua_pushnil(state);
  return 1;
}

// Object_k_CustomIcon set (set_custom_icon N:128894): empty clears the 9 icon bytes, up to 9 characters stored,
// longer -> nil without storing.
void set_custom_icon(lua_State *state, int slot, int index)
{
  const char *txt = luaL_checklstring(state, 3, nullptr);
  const std::size_t len = std::strlen(txt);
  if (len > kPageStrMaxObjIcon)
  {
    return;
  }
  grenton::runtime::write_str_feature(state, slot, index, txt);
  PageState *ps = page_at(slot);
  if (ps == nullptr)
  {
    return;
  }
  char *icon = ps->name_icon[index - kFeatFirstIcon] + kIconOffset;
  if (len == 0)
  {
    std::memset(icon, 0, kPageStrMaxObjIcon);
  }
  else
  {
    std::strcpy(icon, txt);
  }
}

// PANEL_PAGE obj:set(index, v) / execute(index, v): the CLU setter of `index`.  Returns the result count, -1 for
// an index without a setter (2 and outside the table: the host answers nil).
int write_page_results(lua_State *state, int index)
{
  const int slot = grenton::runtime::self_slot(state);
  if (index == kFeatPageType)
  {
    grenton::runtime::write_int_feature(state, slot, kFeatPageType,
                                        static_cast<std::uint8_t>(clu_d2iz(luaL_checknumber(state, 3))));
  }
  else if (index == kFeatPageName || (index > kFeatFirstId && index <= kFeatLastName && index % 2 == 0))
  {
    return set_name(state, slot, index);
  }
  else if (index >= kFeatFirstId && index < kFeatLastName && index % 2 == 1)
  {
    return set_object_id(state, slot, (index - kFeatFirstId) / 2);
  }
  else if (index >= kFeatFirstDlg && index <= kFeatLastDlg)
  {
    // (int16)d2iz stored, read back as u16 (method_set_object_sm_group N:129224); no range check.
    grenton::runtime::write_int_feature(state, slot, index,
                                        static_cast<std::uint16_t>(clu_d2iz(luaL_checknumber(state, 3))));
  }
  else if (index >= kFeatFirstIcon && index <= kFeatLastIcon)
  {
    set_custom_icon(state, slot, index);
  }
  else
  {
    return -1;
  }
  lua_pushnil(state);
  return 1;
}

// PANEL_PAGE obj:get(index) for the values kept in the CLU memory: Object_k_Id by the current PageType, Name and
// CustomIcon from the overlapping area.  -1 = the host cell answers (other indexes, or no page memory).
int read_page_results(lua_State *state, int index)
{
  const int slot = grenton::runtime::self_slot(state);
  const PageState *ps = page_at(slot);
  if (ps == nullptr)
  {
    return -1;
  }
  if (index >= kFeatFirstId && index < kFeatLastName && index % 2 == 1)
  {
    const char *id = ps->id[(index - kFeatFirstId) / 2];
    const std::int64_t type = page_type_of(state, slot);
    if (type == 0)
    {
      lua_pushnil(state);
    }
    else if (type == kPageTypeThermostats)
    {
      lua_pushstring(state, id);
    }
    else
    {
      lua_pushinteger(state, static_cast<std::uint8_t>(id[0]));
    }
    return 1;
  }
  if (index > kFeatFirstId && index <= kFeatLastName && index % 2 == 0)
  {
    lua_pushstring(state, ps->name_icon[(index - kFeatFirstId - 1) / 2]);
    return 1;
  }
  if (index >= kFeatFirstIcon && index <= kFeatLastIcon)
  {
    lua_pushstring(state, ps->name_icon[index - kFeatFirstIcon] + kIconOffset);
    return 1;
  }
  return -1;
}

// PANEL_PAGE obj:execute(method, v): methods 0, 1, 3-10 are the setters of the same index; 2 and 11+ answer nil.
int execute_page(lua_State *state)
{
  const auto method = static_cast<std::uint8_t>(luaL_checkinteger(state, 2));
  if (method <= kLastMethod && method != kNilMethod)
  {
    const int results = write_page_results(state, method);
    if (results >= 0)
    {
      return results;
    }
  }
  lua_pushnil(state);
  return 1;
}

} // namespace

// ---------------------------------------------------------------------------
// Raises OnPageOpen (event 0) for the PANEL_PAGE at Vm slot `slot`.
void raise_page_open(lua_State *state, int slot)
{
  grenton::runtime::raise_event(state, slot, kEvtPageOpen);
}

// ---------------------------------------------------------------------------
// Raises OnPageClose (event 1) for the PANEL_PAGE at Vm slot `slot`.
void raise_page_close(lua_State *state, int slot)
{
  grenton::runtime::raise_event(state, slot, kEvtPageClose);
}

// ---------------------------------------------------------------------------
// Raises OnDraw (event 2) for the PANEL_PAGE at Vm slot `slot`.
void raise_page_draw(lua_State *state, int slot)
{
  grenton::runtime::raise_event(state, slot, kEvtOnDraw);
}

// ---------------------------------------------------------------------------
// Raises OnThermNModeButtonClick (event 4–7) for thermostat index 1–4.
void raise_therm_mode_click(lua_State *state, int slot, int therm_index)
{
  if (therm_index >= 1 && therm_index <= 4)
  {
    grenton::runtime::raise_event(state, slot, kEvtThermBase + (therm_index - 1));
  }
}

// Object_k_Id (k 0..3) as the module received it: the text on a thermostat page, else the decimal value of byte 0
// ("" without page memory or for k out of range).
bool page_object_id_text(lua_State *state, int slot, int k, char *out, std::size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return false;
  }
  out[0] = '\0';
  const PageState *ps = page_at(slot);
  if (ps == nullptr || k < 0 || k >= kObjects)
  {
    return false;
  }
  if (page_type_of(state, slot) == kPageTypeThermostats)
  {
    std::snprintf(out, cap, "%s", ps->id[k]);
  }
  else
  {
    std::snprintf(out, cap, "%u", static_cast<unsigned>(static_cast<std::uint8_t>(ps->id[k][0])));
  }
  return true;
}

// Frees every page state (new script).
void reset_page_state()
{
  s_pages.clear();
}

// ---------------------------------------------------------------------------
// Wires construct, write_results, push_results and execute in `plugin` for PANEL_PAGE.
void configure_page_plugin(grenton::runtime::ClassPlugin &plugin)
{
  plugin.construct = &construct_page;
  plugin.write_results = &write_page_results;
  plugin.push_results = &read_page_results;
  plugin.execute = &execute_page;
}

// Stores the host hook for refused Object_X_Id sets.
void register_page_id_refused_hook(PageIdRefusedHook hook)
{
  s_id_refused_hook = hook;
}

} // namespace smartpanel
