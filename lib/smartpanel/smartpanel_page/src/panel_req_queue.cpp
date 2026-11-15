// CLU request ring for the SmartPanel module's object requests (CLU 5.15.24 behaviour): implementation of
// panel_req_queue.h.  Pure logic, no Lua; the caller runs the calls.

#include "panel_req_queue.h"

#include "clu_number.h"

#include <cstdlib>
#include <cstring>

namespace smartpanel
{

namespace
{

// All 7 group positions received.
constexpr std::uint8_t kGroupAllMask = (1u << kThermGroupCount) - 1u;

// Next ring position after `p`.
std::uint8_t ring_next(std::uint8_t p)
{
  return static_cast<std::uint8_t>(p + 1u < kPanelReqQueueLen ? p + 1u : 0u);
}

// Puts one request into the slot at add_p when it is free; false = overflow (request dropped).
bool add_one(PanelReqQueue &q, std::uint8_t page_idx, const ThermRequest &req, std::int8_t group_pos)
{
  PanelReqSlot &s = q.slot[q.add_p];
  if (s.state != PanelSlotState::Free)
  {
    return false;
  }
  s = PanelReqSlot{};
  s.state = PanelSlotState::Queued;
  s.page_idx = page_idx;
  s.req = req;
  s.group_pos = group_pos;
  q.add_p = ring_next(q.add_p);
  return true;
}

// Position of `feature` in kThermGroupFeatures, or -1.
int group_index_of(std::uint16_t feature)
{
  for (int i = 0; i < kThermGroupCount; ++i)
  {
    if (kThermGroupFeatures[i] == feature)
    {
      return i;
    }
  }
  return -1;
}

// Group reply of a complete collector: the ControlOutValue slot carries 20 when ControlDirection and
// ControlOutValue are both 1.0 (cooling active), otherwise its own value.
void fill_group_reply(const PanelGroupCollect &g, std::uint8_t page_idx, PanelReply &reply)
{
  reply.send = true;
  reply.group = true;
  reply.page_idx = page_idx;
  reply.obj_nr = g.obj_nr;
  reply.feature = kThermFeatGroup;
  for (int i = 0; i < kThermGroupCount; ++i)
  {
    reply.values[i] = g.values[i];
  }
  const int out = group_index_of(kThermFeatControlOutValue);
  const int dir = group_index_of(kThermFeatControlDirection);
  if (g.values[dir] == 10 && g.values[out] == 10)
  {
    reply.values[out] = kThermOutCodeCool;
  }
}

// Stores the value of a group member get; fills the group reply once all 7 arrived.
void store_group_value(PanelReqQueue &q, const PanelReqSlot &s, std::uint32_t value, PanelReply &reply)
{
  if (s.page_idx >= kPanelReqPages)
  {
    return;
  }
  PanelGroupCollect &g = q.group[s.page_idx];
  if (!g.active || g.obj_nr != s.req.obj_nr)
  {
    return;
  }
  g.values[s.group_pos] = static_cast<std::int16_t>(value);
  g.got_mask = static_cast<std::uint8_t>(g.got_mask | (1u << s.group_pos));
  if (g.got_mask == kGroupAllMask)
  {
    fill_group_reply(g, s.page_idx, reply);
    g.active = false;
  }
}

// Reply of a successful get: single value, or the value goes to the page's group collector.
void reply_get(PanelReqQueue &q, const PanelReqSlot &s, std::uint32_t value, PanelReply &reply)
{
  if (s.group_pos >= 0)
  {
    store_group_value(q, s, value, reply);
    return;
  }
  reply.send = true;
  reply.page_idx = s.page_idx;
  reply.obj_nr = s.req.obj_nr;
  reply.feature = s.req.feature;
  reply.value = value;
}

} // namespace

// (uint32)(atof(result) * 10) as the CLU computes it.
std::uint32_t panel_result_tenths(const char *result)
{
  if (result == nullptr)
  {
    return 0u;
  }
  // A negative value and NaN become 0, above 2^32 it saturates, as __aeabi_d2uiz does.
  return grenton::runtime::clu_d2uiz(std::atof(result) * 10.0);
}

// "error" anywhere in the result text.
bool panel_result_is_error(const char *result)
{
  return result != nullptr && std::strstr(result, "error") != nullptr;
}

// Queues a request; a group get becomes the 7 member gets.
int panel_queue_add(PanelReqQueue &q, std::uint8_t page_idx, const ThermRequest &req)
{
  if (req.kind != PanelReqKind::Get || req.feature != kThermFeatGroup)
  {
    return add_one(q, page_idx, req, -1) ? 0 : 1;
  }
  if (page_idx < kPanelReqPages)
  {
    PanelGroupCollect &g = q.group[page_idx];
    g = PanelGroupCollect{};
    g.active = true;
    g.obj_nr = req.obj_nr;
  }
  int dropped = 0;
  for (int i = 0; i < kThermGroupCount; ++i)
  {
    ThermRequest member = req;
    member.feature = kThermGroupFeatures[i];
    if (!add_one(q, page_idx, member, static_cast<std::int8_t>(i)))
    {
      ++dropped;
    }
  }
  return dropped;
}

// The slot at l_p when it is queued.
int panel_queue_next(PanelReqQueue &q)
{
  PanelReqSlot &s = q.slot[q.l_p];
  if (s.state != PanelSlotState::Queued)
  {
    return -1;
  }
  s.state = PanelSlotState::Running;
  const int idx = q.l_p;
  q.l_p = ring_next(q.l_p);
  return idx;
}

// Running slot waiting for `session`.
int panel_queue_find_session(const PanelReqQueue &q, std::uint32_t session)
{
  if (session == 0u)
  {
    return -1;
  }
  for (int i = 0; i < kPanelReqQueueLen; ++i)
  {
    if (q.slot[i].state == PanelSlotState::Running && q.slot[i].session == session)
    {
      return i;
    }
  }
  return -1;
}

// End of the run of slot `idx`.
PanelCallEnd panel_queue_complete(PanelReqQueue &q, int idx, bool lua_ok, const char *result, PanelReply &reply)
{
  reply = PanelReply{};
  if (idx < 0 || idx >= kPanelReqQueueLen || q.slot[idx].state != PanelSlotState::Running)
  {
    return PanelCallEnd::Freed;
  }
  PanelReqSlot &s = q.slot[idx];
  s.session = 0u;
  if (lua_ok && panel_result_is_error(result) && s.recalls < kPanelReqMaxRecall)
  {
    s.recalls = static_cast<std::uint8_t>(s.recalls + 1u);
    return PanelCallEnd::Recall;
  }
  if (lua_ok && !panel_result_is_error(result) && s.req.kind == PanelReqKind::Get)
  {
    reply_get(q, s, panel_result_tenths(result), reply);
  }
  s = PanelReqSlot{};
  return PanelCallEnd::Freed;
}

// Frees every slot and collector.
void panel_queue_reset(PanelReqQueue &q)
{
  q = PanelReqQueue{};
}

// First refusal of one object's id since `mask` was cleared.
bool panel_note_id_refused(std::uint16_t &mask, std::uint8_t page_idx, std::uint8_t obj_nr)
{
  if (page_idx >= kPanelReqPages || obj_nr < 1u || obj_nr > kThermSlots)
  {
    return false;
  }
  const std::uint16_t bit = static_cast<std::uint16_t>(1u << (page_idx * kThermSlots + (obj_nr - 1u)));
  if ((mask & bit) != 0u)
  {
    return false;
  }
  mask = static_cast<std::uint16_t>(mask | bit);
  return true;
}

} // namespace smartpanel
