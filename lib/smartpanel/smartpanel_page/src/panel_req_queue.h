#pragma once

// CLU side of the SmartPanel module's object requests (thermostat page), as CLU 5.15.24 does it: the request
// ring of page_object_command(), the run order of l_page_class_command_isr(), the result handling of
// page_call_complete() (re-run on an "error" result, value = (uint32)(atof(result) x 10)) and the 5.15.x
// group get 254 (7 gets, one reply when all 7 arrived).  Pure logic: the caller builds the Lua call text
// (build_panel_request), runs it and passes the result back.
//
// Source: docs/non-free/clu-firmware/code/objects/smartpanel.c l. 511-605 (make_request_from_panel,
// panel_calling_thread_complete/error, page_object_command), docs/non-free/clu-firmware/code/useful-source.c
// l. 9377-9390 (l_page_class_command_isr) and l. 13112-13160 (page_call_complete, handle_page_req);
// CLU 5.15.24 values (ring size, one re-run, group order) from build/spec-smartpanel-thermostat-page.md 2.5.
//
// Thread safety: no shared state; the caller owns the PanelReqQueue object (grenton task in the firmware).

#include <cstdint>

#include "therm_page.h"

namespace smartpanel
{

// THREAD_BUFFER_SIZE of the CLU: ring of 15 request slots.
constexpr int kPanelReqQueueLen = 15;
// MAX_RECALL_NR of CLU 5.15.24: a call whose result contains "error" runs once more, then it is dropped.
constexpr std::uint8_t kPanelReqMaxRecall = 1u;
// PANEL_PAGE objects of one panel (group collectors, one per page).
constexpr int kPanelReqPages = 4;

// State of one ring slot (CLU thread_status: free, BUSY = queued, CORUTINE = running).
enum class PanelSlotState : std::uint8_t
{
  Free    = 0,
  Queued  = 1,
  Running = 2,
};

// One ring slot: the request of the module, the page it came from and the run bookkeeping.
struct PanelReqSlot
{
  PanelSlotState state     = PanelSlotState::Free;
  std::uint8_t   page_idx  = 0;
  ThermRequest   req;
  std::uint8_t   recalls   = 0;  // re-runs done after an "error" result
  std::int8_t    group_pos = -1; // position in kThermGroupFeatures for a get queued by a group request
  // Key of the Lua call while it runs: the host stores the Vm job id (Z-874 A3-09); 0 = finished at once.
  std::uint32_t  session   = 0;
};

// Values of a group get collected for one page until all 7 arrived (int16 tenths, as the CLU keeps them).
struct PanelGroupCollect
{
  bool         active   = false;
  std::uint8_t obj_nr   = 0;
  std::uint8_t got_mask = 0;
  std::int16_t values[kThermGroupCount] = {};
};

// The CLU request ring.  Value-initialise ({}); panel_queue_reset() after a script reload.
struct PanelReqQueue
{
  PanelReqSlot      slot[kPanelReqQueueLen] = {};
  std::uint8_t      add_p = 0; // next slot a request goes to
  std::uint8_t      l_p   = 0; // next slot the Lua side runs
  PanelGroupCollect group[kPanelReqPages] = {};
};

// What a finished call asks the caller to send back to the module.
struct PanelReply
{
  bool          send     = false; // a reply frame goes to the module
  bool          group    = false; // group reply (feature 254, `values`) instead of a single value
  std::uint8_t  page_idx = 0;
  std::uint8_t  obj_nr   = 0;
  std::uint16_t feature  = 0;
  std::uint32_t value    = 0;
  std::int16_t  values[kThermGroupCount] = {};
};

// End of one call run.
enum class PanelCallEnd : std::uint8_t
{
  Freed  = 0, // slot free again (with or without a reply in PanelReply)
  Recall = 1, // the same call runs once more (the slot stays running)
};

// Result value of a call as the CLU computes it: (uint32_t)(atof(result) * 10) - truncation, a negative
// value (or NaN) gives 0, a value above the range saturates; "nil" or text without a number gives 0.
std::uint32_t panel_result_tenths(const char *result);

// True when a call result counts as failed for the CLU (the text contains "error", page_call_complete).
bool panel_result_is_error(const char *result);

// Queues the module's request `req` of page `page_idx`.  A group get (feature 254) queues the 7 gets of
// kThermGroupFeatures and starts the page's collector.  Returns the number of requests dropped because the
// next ring slot was not free ("BUFFER IS OVERFLOWING"); 0 = everything queued.
int panel_queue_add(PanelReqQueue &q, std::uint8_t page_idx, const ThermRequest &req);

// Next queued slot to run (the slot at l_p, only when it is queued): marks it running, advances l_p and
// returns its index; -1 when the slot at l_p is not queued.
int panel_queue_next(PanelReqQueue &q);

// Index of the running slot whose call waits under key `session` (the Vm job id, != 0), or -1.
int panel_queue_find_session(const PanelReqQueue &q, std::uint32_t session);

// End of the run of slot `idx`.  `lua_ok` false: the call did not finish with a result (load error, no
// coroutine, runtime error) - the slot is freed without a reply.  Otherwise `result` is the readable result:
// "error" in it -> one re-run (Recall) and then the slot is dropped; else a get gives a reply (single, or the
// group reply once all 7 values of the page's collector arrived) and set/execute give none.
PanelCallEnd panel_queue_complete(PanelReqQueue &q, int idx, bool lua_ok, const char *result, PanelReply &reply);

// Frees every slot and collector (script reload: the calls of the old VM never answer).
void panel_queue_reset(PanelReqQueue &q);

// Records that the Object_X_Id of page `page_idx` (0..3), object `obj_nr` (1..4) was refused; returns true
// only the first time for that object since `mask` was cleared (the warning is logged once per object).
bool panel_note_id_refused(std::uint16_t &mask, std::uint8_t page_idx, std::uint8_t obj_nr);

} // namespace smartpanel
