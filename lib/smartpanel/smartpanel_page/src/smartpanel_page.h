#pragma once

// PANEL_PAGE range validation, thermostat Object_X_Id helpers and the CLU request text builder
// (make_request_from_panel).  Pure helpers with no hardware, no Lua, no OS dependencies.
// The thermostat page state machine is in therm_page.h, the CLU request ring in panel_req_queue.h.
//
// Used by lib/smartpanel/smartpanel_objects/src/page.cpp (write_page callback),
// src/grenton/smartpanel/ (thermostat page requests) and native tests.
//
// Source: XML kFw0Obj4Features range= attributes, module_SMART_PANEL_FM_4_fv07_03.xml.
// Thermostat features: module_SMART_PANEL_FM_4_fv07_03.h kObjects[] class 18 (THE…).
// Original make_request_from_panel: docs/non-free/clu-firmware/code/objects/smartpanel.c l. 511-600.
//
// Thread safety: all functions are pure or operate on passed-in state (no shared state).

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace smartpanel
{

// Maximum string lengths for PANEL_PAGE features (not including the NUL terminator).
// Source: XML kFw0Obj4Features range= attributes.
constexpr std::size_t kPageStrMaxPageName  = 15u; // PageName  "0-15"
constexpr std::size_t kPageStrMaxObjId     = 23u; // Object_X_Id "0-23"
constexpr std::size_t kPageStrMaxObjName   = 15u; // Object_X_Name "0-15"
constexpr std::size_t kPageStrMaxObjIcon   = 9u;  // Object_X_CustomIcon "0-9"

// DistributedLogicGroup_X numeric range (XML range "0-10000").
constexpr std::int64_t kPageDLGMin = 0;
constexpr std::int64_t kPageDLGMax = 10000;

// Maximum object ID length accepted by make_request_from_panel: OBJECT_ID_SIZE 24 - 1 = 23 (5.13.02
// `cmp len, #24; blt ok`, 5.15.24 `if (0x17 < len) error`).  The CLU debug text "max size of objectID is
// 20" (docs/non-free/clu-firmware/code/objects/smartpanel.c l. 519) is wrong; the code accepts 23.
constexpr std::size_t kMaxPanelRequestIdLen = 23u;

// Returns the max string length for a PANEL_PAGE feature `index`, or 0 when
// the feature is not a string feature with an explicit length limit.
// Used by write_page() and the native tests.
inline std::size_t page_str_max_len(int index)
{
  if (index == 1) // PageName
  {
    return kPageStrMaxPageName;
  }
  // Object_X_Id: 3, 5, 7, 9
  if (index == 3 || index == 5 || index == 7 || index == 9)
  {
    return kPageStrMaxObjId;
  }
  // Object_X_Name: 4, 6, 8, 10
  if (index == 4 || index == 6 || index == 8 || index == 10)
  {
    return kPageStrMaxObjName;
  }
  // Object_X_CustomIcon: 15, 16, 17, 18
  if (index == 15 || index == 16 || index == 17 || index == 18)
  {
    return kPageStrMaxObjIcon;
  }
  return 0u; // not a string feature with a limit
}

// Returns true when `index` is a DistributedLogicGroup_X feature (11–14).
inline bool page_is_dlg_feature(int index)
{
  return index >= 11 && index <= 14;
}

// Returns true when `value` is within the DistributedLogicGroup_X range [0, 10000].
inline bool page_dlg_in_range(std::int64_t value)
{
  return value >= kPageDLGMin && value <= kPageDLGMax;
}

// ---------------------------------------------------------------------------
// Thermostat Object_X_Id helpers (PANEL_PAGE, PageType == 2)

// Returns true when an Object_X_Id string names an object of another CLU: the CLU tests
// strstr(id, "CLU") (make_request_from_panel) and then splits the id at "->"
// (e.g. "CLU100000003->THE123456").  An empty id or one without "CLU" returns false.
// Tested by test_smartpanel_page (test_therm_id_*).
inline bool therm_id_is_remote(const char *obj_id)
{
  if (obj_id == nullptr || *obj_id == '\0')
  {
    return false;
  }
  return std::strstr(obj_id, "CLU") != nullptr;
}

// Returns true when an Object_X_Id is a valid local or remote thermostat id.
// A valid id is non-empty and fits within kPageStrMaxObjId (23 chars).
// Empty string or an id longer than kPageStrMaxObjId is invalid.
inline bool therm_id_is_valid(const char *obj_id)
{
  if (obj_id == nullptr || *obj_id == '\0')
  {
    return false;
  }
  return std::strlen(obj_id) <= kPageStrMaxObjId;
}

// CLU 5.15.24 method_set_object_id on a thermostat page (PageType 2): a non-empty Object_X_Id without "CLU"
// must name a local Thermostat object (the CLU looks the id up as a Lua global and checks that it is one of the
// 64 thermostat items); otherwise the set is refused - nothing is stored and the call returns no value.
// `names_thermostat`: the id is the symbol of a Thermostat object of the loaded script.
inline bool page_obj_id_refused(std::int64_t page_type, const char *id, bool names_thermostat)
{
  if (page_type != 2 || id == nullptr || *id == '\0' || std::strstr(id, "CLU") != nullptr)
  {
    return false;
  }
  return !names_thermostat;
}

// Why make_request_from_panel builds no call from an Object_X_Id (the CLU then runs an empty call).
enum class PanelIdIssue : std::uint8_t
{
  None    = 0, // a call can be built
  Empty   = 1, // Object_X_Id is empty
  TooLong = 2, // longer than kMaxPanelRequestIdLen (23) characters
  Remote  = 3, // contains "CLU" but no "->", or "->" at position 0
};

// Reason why `obj_id` gives no call (None = the id itself is fine); nullptr counts as empty.
inline PanelIdIssue panel_id_issue(const char *obj_id)
{
  if (obj_id == nullptr || *obj_id == '\0')
  {
    return PanelIdIssue::Empty;
  }
  if (std::strlen(obj_id) > kMaxPanelRequestIdLen)
  {
    return PanelIdIssue::TooLong;
  }
  if (std::strstr(obj_id, "CLU") != nullptr)
  {
    const char *arrow = std::strstr(obj_id, "->");
    if (arrow == nullptr || arrow == obj_id)
    {
      return PanelIdIssue::Remote;
    }
  }
  return PanelIdIssue::None;
}

// How the CLU runs a slot whose id build_panel_request refuses (Z-831, make_request_from_panel dump 320792-320984,
// 5.15.24 ann at 0x000af364; handle_page_req 377189-377255).  true: the CLU refuses the id itself (longer than 23
// characters, kept as the empty call answered 0; a "CLU" id without "->", which is strlen(NULL) on the CLU, undefined,
// is answered the same way: I-39, Z-852).  false: the CLU builds a call that cannot load and frees the
// slot without a reply: an empty id (":get(<f>)") and a "CLU" id with "->" at position 0 (":execute(0,\"...\")").
inline bool refused_id_answers(const char *obj_id)
{
  if (obj_id == nullptr || *obj_id == '\0')
  {
    return false;
  }
  if (std::strlen(obj_id) > kMaxPanelRequestIdLen)
  {
    return true;
  }
  return !(std::strstr(obj_id, "CLU") != nullptr && std::strncmp(obj_id, "->", 2) == 0);
}

// ---------------------------------------------------------------------------
// Panel request builder (Z-134, F-80)

// Request kind built by make_request_from_panel.
enum class PanelRequest : std::uint8_t
{
  Get = 0,
  Set = 1,
  Execute = 2,
};

// Builds the Lua call of make_request_from_panel from an Object_X_Id, request kind, feature ID and the
// frame value in tenths (only Set uses it: "%.2f" of (float)value / 10, as the CLU).
// Formats:
//   Local:  "THE1325:get(14)", "THE1325:set(3,21.50)", "THE1325:execute(2)"
//   Remote: "CLU220000001:execute(0,\"THE4321:get(14)\")",
//           "CLU220000001:execute(0,\"THE4321:set(3,21.50)\")",
//           "CLU220000001:execute(0,\"THE4321:execute(2)\")"
// Remote = the id contains "CLU" (therm_id_is_remote); it must then contain "->" after at least one character.  An id
// with nothing after "->" builds "CLU220000001:execute(0,\":get(14)\")" like the CLU (smartpanel.c l. 527-534 copy
// an empty object name; Z-852): the remote CLU decides the answer.
// Source: docs/non-free/clu-firmware/code/objects/smartpanel.c l. 511-545 (make_request_from_panel).
// Returns the number of characters written (excluding NUL), or 0 on error / overflow / ID longer than
// kMaxPanelRequestIdLen.
inline std::size_t build_panel_request(const char *obj_id, PanelRequest kind, int prop_id,
                                       std::uint32_t value_tenths, char *out, std::size_t cap)
{
  if (obj_id == nullptr || out == nullptr || cap == 0)
  {
    return 0u;
  }
  out[0] = '\0';
  const std::size_t obj_id_len = std::strlen(obj_id);
  if (obj_id_len == 0 || obj_id_len > kMaxPanelRequestIdLen)
  {
    return 0u;
  }
  // The CLU prints the value as a float divided by 10.
  const double value = static_cast<double>(static_cast<float>(value_tenths) / 10.0f);

  int ret = -1;
  if (therm_id_is_remote(obj_id))
  {
    const char *arrow = std::strstr(obj_id, "->");
    if (arrow == nullptr || arrow == obj_id)
    {
      return 0u;
    }
    const int clu_len = static_cast<int>(arrow - obj_id);
    const char *the_name = arrow + 2;
    switch (kind)
    {
      case PanelRequest::Get:
        ret = std::snprintf(out, cap, "%.*s:execute(0,\"%s:get(%d)\")", clu_len, obj_id, the_name, prop_id);
        break;
      case PanelRequest::Set:
        ret = std::snprintf(out, cap, "%.*s:execute(0,\"%s:set(%d,%.2f)\")", clu_len, obj_id, the_name, prop_id,
                            value);
        break;
      case PanelRequest::Execute:
        ret = std::snprintf(out, cap, "%.*s:execute(0,\"%s:execute(%d)\")", clu_len, obj_id, the_name, prop_id);
        break;
    }
  }
  else
  {
    switch (kind)
    {
      case PanelRequest::Get:
        ret = std::snprintf(out, cap, "%s:get(%d)", obj_id, prop_id);
        break;
      case PanelRequest::Set:
        ret = std::snprintf(out, cap, "%s:set(%d,%.2f)", obj_id, prop_id, value);
        break;
      case PanelRequest::Execute:
        ret = std::snprintf(out, cap, "%s:execute(%d)", obj_id, prop_id);
        break;
    }
  }

  if (ret < 0 || static_cast<std::size_t>(ret) >= cap)
  {
    out[0] = '\0';
    return 0u;
  }
  return static_cast<std::size_t>(ret);
}

} // namespace smartpanel
