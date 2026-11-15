#pragma once

// Thermostat page (PANEL_PAGE PageType 2) of the emulated SmartPanel module, as SmartPanel firmware 7.0.6
// does it (A-38: the module reports fwVer 7.0.3 / fwApi 7, the page behaves like 7.0.6).  Pure state machine:
// which thermostat of the page is shown, the values read from the CLU, the poll cycle (group get 254, the
// single-get fallback, stale data), the four buttons (press, click < 400 ms, hold at 900 ms, idle tick 500 ms
// after the release) and the pending set-point / Mode / State changes.  The caller feeds it time, button
// events and the CLU replies and executes what it returns (requests to the CLU queue, the
// OnThermXModeButtonClick event, the next page).
//
// Source: SmartPanel 7.0.6-2345 module firmware analysis, build/spec-smartpanel-thermostat-page.md
// sections 2 and 3 (thermostat page protothread 0xBED0, press 0xBD42, hold 0xBDB6, click 0xBE70,
// idle tick 0xBE8E, set-point step 0xBC60, reply handler 0xBA92).
//
// Values travel as the CLU sends them: unsigned tenths (value x 10, truncated by the CLU).
//
// Thread safety: no shared state; the caller owns the ThermPage object (grenton task in the firmware).

#include <cstdint>

namespace smartpanel
{

// Thermostat features the page reads and sets (lib/clu/clu_xml_tables/src/object_thermostat_v2.h).
constexpr std::uint16_t kThermFeatPointValue       = 3;
constexpr std::uint16_t kThermFeatState            = 6;
constexpr std::uint16_t kThermFeatControlDirection = 7;
constexpr std::uint16_t kThermFeatMode             = 8;
constexpr std::uint16_t kThermFeatTargetTemp       = 12;
constexpr std::uint16_t kThermFeatControlOutValue  = 13;
constexpr std::uint16_t kThermFeatCurrentTemp      = 14;
// Group get of the 7.0.6 module; the CLU (5.15.x) answers with the 7 features below in this order.
constexpr std::uint16_t kThermFeatGroup = 254;
constexpr int kThermGroupCount = 7;
constexpr std::uint16_t kThermGroupFeatures[kThermGroupCount] = {
    kThermFeatMode, kThermFeatState, kThermFeatCurrentTemp, kThermFeatTargetTemp,
    kThermFeatPointValue, kThermFeatControlOutValue, kThermFeatControlDirection};

// Set-point range and step of the 7.0.6 module (0..0x259-1 tenths, step 5 tenths on a 0.5 grid).
constexpr std::uint32_t kThermSetPointMaxTenths  = 600u;
constexpr std::uint32_t kThermSetPointStepTenths = 5u;
// Heat/cool code in the ControlOutValue slot of the group reply: 10 = heating active, 20 = cooling (the
// CLU replaces 1.0 by 20 when ControlDirection is 1.0).
constexpr std::int16_t kThermOutCodeHeat = 10;
constexpr std::int16_t kThermOutCodeCool = 20;
// Mode values (feature 8) the buttons use: Manual and Auto; Mode 1..6 counts as "not Manual" for -/+.
constexpr std::uint8_t kThermModeManual = 0u;
constexpr std::uint8_t kThermModeAuto   = 2u;
constexpr std::uint8_t kThermModeLastSchedule = 6u;
// Object slots of one page (Object_1..Object_4).
constexpr int kThermSlots = 4;
// Most requests one call can return (3 sets, the set-point re-read and the 4 single gets).
constexpr int kThermMaxRequests = 8;

// Request byte 0 of the module's object command frame (tfbus_panel_cmd_cmd_mode).
enum class PanelReqKind : std::uint8_t
{
  Get     = 1,
  Set     = 2,
  Execute = 3,
};

// One request the module sends to the CLU: object slot 1..4 of the shown page, feature, value in tenths
// (only for Set).
struct ThermRequest
{
  PanelReqKind  kind    = PanelReqKind::Get;
  std::uint8_t  obj_nr  = 0;
  std::uint16_t feature = 0;
  std::uint32_t value   = 0;
};

// Timing of the page (cfg::kSmartPanelTherm* in the firmware, values of 7.0.6).
struct ThermTiming
{
  std::uint32_t cycle_ms      = 3000u; // next poll cycle after the requests of a cycle were sent
  std::uint32_t group_wait_ms = 300u;  // wait for the group reply before the single gets
  std::uint32_t click_ms      = 400u;  // release before this = click
  std::uint32_t hold_ms       = 900u;  // hold handler after this
  std::uint32_t idle_ms       = 500u;  // idle tick after the release
  // The group wait starts when the caller reports the group get as sent (therm_page_request_sent), as the module
  // starts it when block C was taken by the CLU (therm_thread 0xbed0 state 0x421); false: at the request (the full
  // image's CLU-side emulation, whose requests have no transport).
  bool          wait_from_send = false;
};

// Change flag of a value the module made (7.0.6 bytes g_therm_dirty_*): 0 idle, 1 to send, 2 sent,
// 3 changed while 1/2/3/4 (sent at the idle tick), 4 send now.  therm_dirty_mark / therm_dirty_advance
// of the module (0xBA7E / 0xBA62).
enum class ThermPending : std::uint8_t
{
  Idle             = 0,
  ToSend           = 1,
  Sent             = 2,
  ChangedWhileSent = 3,
  SendNow          = 4,
};

// The four touch fields of the page: 1 top-left (mode), 2 top-right (next), 3 bottom-left (-), 4 bottom-right (+).
enum class ThermButton : std::uint8_t
{
  Mode  = 0,
  Next  = 1,
  Minus = 2,
  Plus  = 3,
};

// Sentinels of the 7.0.6 module for CurrentTemp and the set point (int16 tenths).
constexpr std::int16_t kThermValueUnknown = -1001; // not received (". . ." / no set point)
constexpr std::int16_t kThermValueHidden  = -1000; // set point hidden (Off, or a re-read in flight)
// Mode value the module keeps while Mode is not known (no mode text).
constexpr std::uint8_t kThermModeUnknown = 13u;
// Mode values from this one on (CoolMaster, unknown) are not changed by the mode hold.
constexpr std::uint8_t kThermModeFirstOther = 7u;

// Values of the shown thermostat as the module keeps them (therm.c g_therm_*).  State has no "unknown":
// it keeps its last value (false after start) until a reply; the heat/cool byte survives an object switch.
struct ThermValues
{
  std::uint8_t mode     = kThermModeUnknown; // Mode value (tenths / 10)
  bool         state_on = false;             // State != 0
  std::int16_t curr     = kThermValueUnknown; // CurrentTemp, tenths
  std::int16_t setpoint = kThermValueUnknown; // PointValue in Manual / TargetTemp otherwise, tenths
  std::uint8_t ac_icon  = 0;                  // low byte of the ControlOutValue slot of the group reply
};

// State of the thermostat page of the module.  Value-initialise it ({}); reset by therm_page_hide().
struct ThermPage
{
  bool          shown      = false; // a thermostat page is the shown page
  std::uint8_t  page_idx   = 0;     // 0..3, page shown
  std::uint8_t  slot       = 0;     // 0..3, Object slot of the shown thermostat
  std::uint8_t  named_mask = 0;     // bit i: Object_{i+1}_Name not empty
  ThermValues   v;
  bool          complete   = false; // Mode, CurrentTemp and the set point received since entering the object
  // Poll cycle.
  bool          poll_was_allowed = false;
  bool          cycle_armed   = false;
  std::uint32_t cycle_at      = 0;
  bool          group_armed   = false;
  std::uint32_t group_since   = 0;
  bool          group_sent    = false; // the group get was sent (the wait runs; with wait_from_send)
  bool          group_failed  = false; // a group reply without the 7 came (g_therm_bulk_result 1)
  bool          reply_seen    = false; // any reply since the current cycle started
  // Change flags.
  ThermPending  pend_point = ThermPending::Idle;
  ThermPending  pend_mode  = ThermPending::Idle;
  ThermPending  pend_state = ThermPending::Idle;
  // Button held (one at a time).
  bool          btn_down     = false;
  ThermButton   btn          = ThermButton::Mode;
  bool          btn_big_icon = false;
  bool          btn_hold_done = false;
  std::uint32_t btn_press_ms = 0;
  bool          idle_armed   = false;
  std::uint32_t idle_at      = 0;
  bool          next_page_req = false;
};

// What the caller has to do after a call: requests to the CLU queue in this order, the
// OnThermXModeButtonClick event (X = Object slot number 1..4) and a change to the next page.
struct ThermOutput
{
  ThermRequest req[kThermMaxRequests] = {};
  std::uint8_t req_count     = 0;
  bool         mode_click    = false;
  std::uint8_t mode_click_nr = 0;
  bool         next_page     = false;
  // The press was refused (therm_key_press 0xbd42 returns 0: next field or -/+ while a set-point change is pending
  // or the set point is not known); the module then lights the key LED in colour 2 and gives no click feedback.
  bool         refused       = false;
};

// Number of named Object slots in `named_mask` (bits 0..3).
int therm_named_count(std::uint8_t named_mask);

// Lowest named slot (0..3), or -1 when no slot is named.
int therm_first_named(std::uint8_t named_mask);

// Next named slot after `slot` with wrap-around (Object_4 -> Object_1), or -1 when no slot is named.
int therm_next_named(std::uint8_t named_mask, int slot);

// True when `v` is neither unknown nor hidden.
bool therm_value_known(std::int16_t v);

// New set point after a -/+ press (7.0.6 0xBC60): a set point of 0 starts from the current temperature;
// truncated to the 0.5 grid (C division), one step down (`up` false, below 0 -> 0) or up (above 60.0 -> 60.0).
std::int16_t therm_step_setpoint(std::int16_t setpoint, std::int16_t current, bool up);

// The page `page_idx` is the shown page and is a thermostat page with the named slots `named_mask`.  On a new
// page (or the first call) the page state is reset, the first named object is shown and a read starts at once.
// A shown slot that lost its name is left at the end of the next poll cycle (as the module).  `now` in ms.
void therm_page_show(ThermPage &p, std::uint8_t page_idx, std::uint8_t named_mask, std::uint32_t now);

// No thermostat page is shown: every state is dropped (the next show starts from the first named object).
void therm_page_hide(ThermPage &p);

// Time step: hold of the pressed button, idle tick after a release (change flags, next page), the sends of
// changed values, the set-point re-read and, when `poll_allowed` (screen on, A-37), the poll cycle (group get,
// single-get fallback, stale data); a change of `poll_allowed` to true polls at once.  Requests go to `out`.
void therm_page_tick(ThermPage &p, std::uint32_t now, bool poll_allowed, const ThermTiming &t, ThermOutput &out);

// Touch on field `b` at `now`.  `big_icon`: the custom icon of the shown object is wider than 64 px (the page
// shows only that icon and every click raises OnThermXModeButtonClick).
void therm_page_press(ThermPage &p, ThermButton b, bool big_icon, std::uint32_t now, ThermOutput &out);

// Release of field `b` at `now` (click when before t.click_ms and no hold yet).
void therm_page_release(ThermPage &p, ThermButton b, std::uint32_t now, const ThermTiming &t, ThermOutput &out);

// Reply of the CLU to a single get: page `page_idx`, object slot `obj_nr` (1..4), feature, value in tenths.
// Ignored when it is not for the shown thermostat or the feature's change is not sent yet.
void therm_page_reply(ThermPage &p, std::uint8_t page_idx, std::uint8_t obj_nr, std::uint16_t feature,
                      std::uint32_t value);

// The request `r` left the module (block C taken by the CLU) at `now`: for the group get of the running cycle the
// group wait starts now (with ThermTiming::wait_from_send).
void therm_page_request_sent(ThermPage &p, const ThermRequest &r, std::uint32_t now);

// A group reply (feature 254) that does not start with 7 (therm_on_value 0xba92, g_therm_bulk_result 1): the wait
// of the running cycle ends at the next tick with the single gets; it counts as a reply.
void therm_page_group_failed(ThermPage &p);

// Group reply (feature 254) with the 7 values in kThermGroupFeatures order (ControlOutValue slot = heat/cool
// code).  The next cycle starts t.cycle_ms after it when it came while the module still waited for it.
void therm_page_group_reply(ThermPage &p, std::uint8_t page_idx, std::uint8_t obj_nr,
                            const std::int16_t (&values)[kThermGroupCount], std::uint32_t now,
                            const ThermTiming &t);

} // namespace smartpanel
