// Purpose: SmartPanel thermostat page of the emulated module (7.0.6 page, A-38) and the CLU request ring that
// serves it (CLU 5.15.24).  Reads which page the PANEL shows, feeds time and touches into the page state
// machine (lib/smartpanel/smartpanel_page therm_page.h), queues its requests in the ring (panel_req_queue.h), runs
// each as the Lua call of make_request_from_panel and passes the replies back.  The decisions are in lib/;
// this file reads the Lua features, runs the calls and raises the events.
//
// Thread safety: all functions must be called from the grenton task only.
// Memory: ThermModule (page state + ring) lives in PSRAM; no globals shared with other units.

#include "smartpanel_therm.h"

#include <atomic>
#include <cstring>
#include <new>

#include "app/app_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "grenton/grenton.h"
#include "grenton/script/script.h"
#include "panel_req_queue.h"
#include "objects_page.h"
#include "objects_panel.h"
#include "smartpanel_page.h"
#include "smartpanel_panel.h"
#include "smartpanel_snap.h"
#include "smartpanel_ui.h"
#include "therm_page.h"

namespace grenton::internal
{

namespace
{

constexpr const char *kTag = "clu";

namespace sp = smartpanel;

// The thermostat page state got no memory (written by the grenton task, read by the fault pass).  SRAM.
std::atomic<bool> s_no_memory{false};

// Lua call buffer: the longest call of a 23-character id ("CLU...:execute(0,\"THE...:set(n,600.00)\")") fits.
constexpr std::size_t kCallBufLen = 96;

// Module state: the thermostat page of the module and the CLU request ring.
struct ThermModule
{
  sp::ThermPage     page;
  sp::PanelReqQueue queue;
  std::uint16_t     refused_mask = 0;  // objects whose id gives no call when a request runs (warned once each)
  std::uint16_t     set_refused_mask = 0; // objects whose Object_X_Id set was refused (warned once each)
  std::uint32_t     dropped = 0;       // requests dropped by a full ring since the last load
  bool              overflow_logged = false;
};

ThermModule *s_mod = nullptr;

// Where the shown page lives: PANEL slot, PANEL_PAGE slot and page index 0..3.
struct ShownPage
{
  int panel_slot = -1;
  int page_slot = -1;
  int page_idx = -1;
  bool thermostats = false; // PageType 2
};

// Clock helper for the Lua run budget.
std::uint32_t now_ms()
{
  return static_cast<std::uint32_t>(millis());
}

// The 7.0.6 page timing from the configuration.
sp::ThermTiming timing()
{
  sp::ThermTiming t;
  t.cycle_ms = cfg::kSmartPanelThermCycleMs;
  t.group_wait_ms = cfg::kSmartPanelThermGroupWaitMs;
  t.click_ms = cfg::kSmartPanelThermClickMs;
  t.hold_ms = cfg::kSmartPanelThermHoldMs;
  t.idle_ms = cfg::kSmartPanelThermIdleMs;
  return t;
}

// Reads which page the PANEL shows (PageNr) and whether it is a thermostat page.
ShownPage find_shown_page(lua_State *state)
{
  ShownPage s;
  int panel_slots[1];
  if (runtime::collect_class_slots(state, sp::kClassPanel, panel_slots, 1) == 0)
  {
    return s;
  }
  std::int64_t page_nr = 0;
  if (!runtime::read_int_feature(state, panel_slots[0], sp::kPanelFeatPageNr, page_nr) || page_nr < 1 ||
      page_nr > sp::kPanelReqPages)
  {
    return s;
  }
  int page_slots[sp::kPanelReqPages];
  const int count = runtime::collect_class_slots(state, sp::kClassPanelPage, page_slots, sp::kPanelReqPages);
  if (count < page_nr)
  {
    return s;
  }
  s.panel_slot = panel_slots[0];
  s.page_idx = static_cast<int>(page_nr - 1);
  s.page_slot = page_slots[s.page_idx];
  std::int64_t page_type = 0;
  s.thermostats = runtime::read_int_feature(state, s.page_slot, sp::kPageFeatPageType, page_type) &&
                  page_type == sp::kPageTypeThermostats;
  return s;
}

// Slot of PANEL_PAGE `page_idx`, or -1.
int page_slot_of(lua_State *state, int page_idx)
{
  int page_slots[sp::kPanelReqPages];
  const int count = runtime::collect_class_slots(state, sp::kClassPanelPage, page_slots, sp::kPanelReqPages);
  return (page_idx >= 0 && page_idx < count) ? page_slots[page_idx] : -1;
}

// Bit i set when Object_{i+1}_Name of the page is not empty (the module needs only the name, B3).
std::uint8_t named_mask_of(lua_State *state, int page_slot)
{
  std::uint8_t mask = 0;
  for (int i = 0; i < sp::kThermSlots; ++i)
  {
    char name[smartpanel::kPageObjectNameLen] = {};
    runtime::read_str_feature(state, page_slot, sp::kPageFeatObjectName[i], name, sizeof(name));
    if (name[0] != '\0')
    {
      mask = static_cast<std::uint8_t>(mask | (1u << i));
    }
  }
  return mask;
}

// Queues the requests of `out` in the ring; a full ring drops them (logged once until a request fits again).
void queue_requests(const sp::ThermOutput &out, std::uint8_t page_idx)
{
  for (int i = 0; i < out.req_count; ++i)
  {
    const int dropped = sp::panel_queue_add(s_mod->queue, page_idx, out.req[i]);
    if (dropped == 0)
    {
      s_mod->overflow_logged = false;
      continue;
    }
    s_mod->dropped += static_cast<std::uint32_t>(dropped);
    if (!s_mod->overflow_logged)
    {
      s_mod->overflow_logged = true;
      LOGW(kTag, "smartpanel request ring full, %d request(s) dropped", dropped);
    }
  }
}

// Executes what the page asked for: requests to the ring, OnThermXModeButtonClick, next page.
void dispatch(lua_State *state, const ShownPage &shown, const sp::ThermOutput &out)
{
  if (shown.page_idx < 0)
  {
    return;
  }
  queue_requests(out, static_cast<std::uint8_t>(shown.page_idx));
  if (out.mode_click)
  {
    smartpanel::raise_therm_mode_click(state, shown.page_slot, out.mode_click_nr);
  }
  if (out.next_page && shown.panel_slot >= 0)
  {
    smartpanel::panel_set_next_page(state, shown.panel_slot);
  }
}

// Logs why the Object_X_Id of page `page_idx` (0..3), object `obj_nr` gives no call (once per object, by the
// caller): empty, too long, or a remote id without "CLU...->...".
void log_id_issue(std::uint8_t page_idx, std::uint8_t obj_nr, const char *obj_id)
{
  const unsigned page = static_cast<unsigned>(page_idx + 1u);
  const unsigned obj = static_cast<unsigned>(obj_nr);
  switch (sp::panel_id_issue(obj_id))
  {
    case sp::PanelIdIssue::Empty:
      LOGW(kTag, "smartpanel page %u: Object_%u_Id is empty, no reply", page, obj);
      break;
    case sp::PanelIdIssue::TooLong:
      LOGW(kTag, "smartpanel page %u object %u: id \"%s\" too long (max 23 chars), empty call", page, obj, obj_id);
      break;
    case sp::PanelIdIssue::Remote:
      LOGW(kTag, "smartpanel page %u object %u: id \"%s\" not CLU...->..., refused", page, obj, obj_id);
      break;
    case sp::PanelIdIssue::None:
      LOGW(kTag, "smartpanel page %u object %u: call of id \"%s\" does not fit, empty call", page, obj, obj_id);
      break;
  }
}

// Builds the Lua call of ring slot `idx` from the page's Object_X_Id; 0 when the CLU code refuses the id
// (warned once per object).  `answered` tells how the CLU runs a refused id (sp::refused_id_answers): the empty
// call answered 0, or a call that cannot load and frees the slot without a reply.
std::size_t build_call(lua_State *state, const sp::PanelReqSlot &slot, char *call, std::size_t cap, bool &answered)
{
  const int page_slot = page_slot_of(state, slot.page_idx);
  char obj_id[smartpanel::kPageObjectIdLen] = {};
  if (page_slot >= 0)
  {
    smartpanel::page_object_id_text(state, page_slot, slot.req.obj_nr - 1, obj_id, sizeof(obj_id));
  }
  const sp::PanelRequest kind = slot.req.kind == sp::PanelReqKind::Set       ? sp::PanelRequest::Set
                                : slot.req.kind == sp::PanelReqKind::Execute ? sp::PanelRequest::Execute
                                                                             : sp::PanelRequest::Get;
  const std::size_t len = sp::build_panel_request(obj_id, kind, slot.req.feature, slot.req.value, call, cap);
  answered = len != 0u || sp::refused_id_answers(obj_id);
  if (len == 0u && sp::panel_note_id_refused(s_mod->refused_mask, slot.page_idx, slot.req.obj_nr))
  {
    log_id_issue(slot.page_idx, slot.req.obj_nr, obj_id);
  }
  return len;
}

// Passes a reply of the ring to the page.
void deliver_reply(const sp::PanelReply &reply, std::uint32_t now)
{
  if (!reply.send)
  {
    return;
  }
  if (reply.group)
  {
    sp::therm_page_group_reply(s_mod->page, reply.page_idx, reply.obj_nr, reply.values, now, timing());
    return;
  }
  sp::therm_page_reply(s_mod->page, reply.page_idx, reply.obj_nr, reply.feature, reply.value);
}

// Runs the call of ring slot `idx` (again for a re-run).  A call that finished at once is completed now; a
// pending one (remote CLU) waits for its Vm job id in handle_therm_query_reply (Z-874 A3-09).
void run_slot(lua_State *state, int idx)
{
  sp::PanelReqSlot &slot = s_mod->queue.slot[idx];
  for (;;)
  {
    char call[kCallBufLen] = {};
    bool answered = true;
    const std::size_t len = build_call(state, slot, call, sizeof(call), answered);
    runtime::Vm *vm = script().lua;
    sp::PanelReply reply;
    if (vm == nullptr || !vm->opened())
    {
      sp::panel_queue_complete(s_mod->queue, idx, false, "", reply);
      return;
    }
    if (len == 0u)
    {
      // make_request_from_panel refused the id: the CLU still runs the slot with its empty call ("return "),
      // which ends with no value, read as "nil" -> a get answers 0 (Z-198 hypothesis for 5.15.24).  An empty id
      // or "->" at position 0 is a load error there instead: the slot is freed without a reply (Z-831).
      if (sp::panel_queue_complete(s_mod->queue, idx, answered, answered ? "nil" : "", reply) ==
          sp::PanelCallEnd::Recall)
      {
        continue;
      }
      deliver_reply(reply, now_ms());
      return;
    }
    const std::uint32_t session = runtime::issue_remote_session(state);
    char out_buf[48] = {};
    // "return <call>" in a coroutine, as handle_page_req of the CLU.
    const runtime::ReqReply r =
        vm->eval(std::string_view(call, len), out_buf, sizeof(out_buf), now_ms, cfg::kGrentonLuaSliceMs, session);
    if (r.kind == runtime::ReqKind::Pending)
    {
      // Keyed by the Vm job, not the session: a req: of Object Manager may carry the same number (Z-874 A3-09).
      slot.session = r.job;
      return;
    }
    const bool ok = r.kind == runtime::ReqKind::Value;
    if (sp::panel_queue_complete(s_mod->queue, idx, ok, out_buf, reply) == sp::PanelCallEnd::Recall)
    {
      continue;
    }
    deliver_reply(reply, now_ms());
    return;
  }
}

// Runs the queued slots in ring order (each queued request once, at most one ring length per pass).
void run_queue(lua_State *state)
{
  for (int n = 0; n < sp::kPanelReqQueueLen; ++n)
  {
    const int idx = sp::panel_queue_next(s_mod->queue);
    if (idx < 0)
    {
      return;
    }
    run_slot(state, idx);
  }
}

} // namespace

// Allocates the module state in PSRAM if not yet allocated.
void init_therm_state()
{
  if (s_mod != nullptr)
  {
    return;
  }
  void *mem = psram::allocate(sizeof(ThermModule), "therm_page", kTag);
  if (mem == nullptr)
  {
    LOGE(kTag, "therm_page allocation failed; SmartPanel thermostat page disabled");
    s_no_memory.store(true, std::memory_order_relaxed);
    return;
  }
  s_mod = new (mem) ThermModule{};
}

// Script reload: page, ring and warnings start again.
void reset_therm_state()
{
  if (s_mod != nullptr)
  {
    *s_mod = ThermModule{};
  }
}

// Fills the thermostat snapshot from the page state.
void fill_therm_snap_from_state(lua_State *state, int page_idx, smartpanel::ThermostatSnap &snap)
{
  snap = {};
  const int page_slot = page_slot_of(state, page_idx);
  if (s_mod == nullptr || page_slot < 0 || !s_mod->page.shown || s_mod->page.page_idx != page_idx)
  {
    return;
  }
  const sp::ThermPage &p = s_mod->page;
  snap.valid = true;
  if (p.named_mask != 0u)
  {
    runtime::read_str_feature(state, page_slot, sp::kPageFeatObjectName[p.slot], snap.name, sizeof(snap.name));
    runtime::read_str_feature(state, page_slot, sp::kPageFeatObjectIcon[p.slot], snap.custom_icon,
                              sizeof(snap.custom_icon));
    snap.slot_nr = static_cast<std::uint8_t>(p.slot + 1u);
    snap.show_dots = sp::therm_named_count(p.named_mask) >= 2;
  }
  snap.complete = p.complete;
  snap.state_on = p.v.state_on;
  snap.mode = p.v.mode;
  snap.curr = p.v.curr;
  snap.setpoint = p.v.setpoint;
  snap.ac_icon = p.v.ac_icon;
}

// Touch event of a thermostat field.
void handle_therm_button_input(lua_State *state, int button_nr, bool pressed, bool big_icon, std::uint32_t now)
{
  if (s_mod == nullptr || button_nr < smartpanel_ui::kThermostatButtonMode ||
      button_nr > smartpanel_ui::kThermostatButtonPlus)
  {
    return;
  }
  const ShownPage shown = find_shown_page(state);
  if (!shown.thermostats)
  {
    return;
  }
  const auto b = static_cast<sp::ThermButton>(button_nr - smartpanel_ui::kThermostatButtonBase);
  sp::ThermOutput out;
  if (pressed)
  {
    sp::therm_page_press(s_mod->page, b, big_icon, now, out);
  }
  else
  {
    sp::therm_page_release(s_mod->page, b, now, timing(), out);
  }
  dispatch(state, shown, out);
  run_queue(state);
}

// One step of the page and the ring.
void step_therm_page(lua_State *state, std::uint32_t now, bool screen_on)
{
  if (s_mod == nullptr)
  {
    return;
  }
  const ShownPage shown = find_shown_page(state);
  if (!shown.thermostats)
  {
    if (s_mod->page.shown)
    {
      sp::therm_page_hide(s_mod->page);
    }
  }
  else
  {
    sp::therm_page_show(s_mod->page, static_cast<std::uint8_t>(shown.page_idx),
                        named_mask_of(state, shown.page_slot), now);
    sp::ThermOutput out;
    sp::therm_page_tick(s_mod->page, now, screen_on, timing(), out);
    dispatch(state, shown, out);
  }
  // Calls queued before a page change still run, as the CLU ring does not know the shown page.
  run_queue(state);
}

// A finished deferred Lua call of a ring slot, found by its Vm job id (`job`, runtime::ReqReply::job).
bool handle_therm_query_reply(std::uint32_t job, const char *req_text, runtime::ReqKind reply_kind)
{
  if (s_mod == nullptr)
  {
    return false;
  }
  const int idx = sp::panel_queue_find_session(s_mod->queue, job);
  if (idx < 0)
  {
    return false;
  }
  const bool ok = reply_kind == runtime::ReqKind::Value;
  sp::PanelReply reply;
  if (sp::panel_queue_complete(s_mod->queue, idx, ok, req_text, reply) == sp::PanelCallEnd::Recall)
  {
    runtime::Vm *vm = script().lua;
    if (vm != nullptr && vm->opened())
    {
      run_slot(vm->state(), idx);
    }
    else
    {
      sp::panel_queue_complete(s_mod->queue, idx, false, "", reply);
    }
    return true;
  }
  deliver_reply(reply, now_ms());
  return true;
}

// A refused Object_X_Id set (PANEL_PAGE hook): logged once per object and counted for the dashboard.
void note_therm_id_set_refused(lua_State *state, int page_slot, int obj_nr, const char *id)
{
  if (s_mod == nullptr)
  {
    return;
  }
  int page_slots[sp::kPanelReqPages];
  const int count = runtime::collect_class_slots(state, sp::kClassPanelPage, page_slots, sp::kPanelReqPages);
  for (int i = 0; i < count; ++i)
  {
    if (page_slots[i] == page_slot && sp::panel_note_id_refused(s_mod->set_refused_mask, static_cast<std::uint8_t>(i),
                                                                  static_cast<std::uint8_t>(obj_nr)))
    {
      LOGW(kTag, "smartpanel page %d: Object_%d_Id = \"%s\" refused, no Thermostat of that name", i + 1, obj_nr, id);
    }
  }
}

// Objects whose id was refused (when a request ran, or when it was set) since the last load.
std::uint8_t therm_ids_refused()
{
  if (s_mod == nullptr)
  {
    return 0u;
  }
  const std::uint16_t mask = static_cast<std::uint16_t>(s_mod->refused_mask | s_mod->set_refused_mask);
  std::uint8_t n = 0;
  for (int i = 0; i < sp::kPanelReqPages * sp::kThermSlots; ++i)
  {
    n = static_cast<std::uint8_t>(n + ((mask >> i) & 1u));
  }
  return n;
}

// Requests dropped by a full ring since the last load.
std::uint32_t therm_requests_dropped()
{
  return s_mod != nullptr ? s_mod->dropped : 0u;
}

} // namespace grenton::internal

namespace grenton
{

// See grenton.h.
bool smartpanel_therm_no_memory()
{
  return internal::s_no_memory.load(std::memory_order_relaxed);
}

} // namespace grenton
