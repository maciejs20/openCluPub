// SmartPanel free draw (tfbus_smartpanel.h; SMART_PANEL_FM_4 7.0.6 `fdraw.c`): the 16-entry op queue
// (`fdraw_queue_push` 0xae96) and the execution of one op (`fdraw_exec_next` 0xaef0).  The module draws into its
// u8g2 frame buffer and sends it to the OLED with op 5; here the frame buffer is the command list draw_ and the OLED
// content the shown list shown_ (smartpanel::DrawCmdList, rendered by smartpanel_oled), its generation counter
// shown_gen_ telling the screen that it changed.
#include "tfbus_smartpanel.h"

#include <cstring>

namespace tfbus::smartpanel
{

namespace
{

// Ops (`fdraw_exec_next`): 0 clear, 1 text font 2, 2 line, 3 point, 4 icon, 5 show, 6 text with font, 7 mode, 8 box.
enum Op : uint8_t
{
  kOpClear = 0,
  kOpText = 1,
  kOpLine = 2,
  kOpPoint = 3,
  kOpIcon = 4,
  kOpShow = 5,
  kOpTextFont = 6,
  kOpMode = 7,
  kOpBox = 8,
};
// Font of op 1 (`k_font_medium`, PANEL font 2).
constexpr uint8_t kFontMedium = 2;
// Text bytes of an op: 16 (op 1 and 4 from byte 3, terminated by the template's zero; op 6 from byte 4 without a
// terminator: the module reads on into its stack after a 16-character text, the model stops there, I-38).
constexpr std::size_t kOpTextLen = 16;

// Copies at most kOpTextLen bytes of an op text into a command text (NUL-terminated).
void copy_text(char *dst, const uint8_t *src) noexcept
{
  std::size_t i = 0;
  for (; i < kOpTextLen && src[i] != 0; ++i)
  {
    dst[i] = static_cast<char>(src[i]);
  }
  dst[i] = 0;
}

// The draw command of a drawing op (op 1, 2, 3, 4, 6, 8); false for the other ops.
bool command_of(const std::array<uint8_t, detail::kFdrawOpLen> &op, ::smartpanel::DrawCommand &cmd) noexcept
{
  using ::smartpanel::DrawCmdKind;
  cmd = ::smartpanel::DrawCommand{};
  cmd.x = op[1];
  cmd.y = op[2];
  switch (op[0])
  {
  case kOpText:
    cmd.kind = DrawCmdKind::PrintText;
    cmd.p2 = kFontMedium;
    copy_text(cmd.text, op.data() + 3);
    return true;
  case kOpTextFont:
    cmd.kind = DrawCmdKind::PrintText;
    cmd.p2 = op[3];
    cmd.p3 = 1;
    copy_text(cmd.text, op.data() + 4);
    return true;
  case kOpIcon:
    cmd.kind = DrawCmdKind::DrawIcon;
    copy_text(cmd.text, op.data() + 3);
    return true;
  case kOpLine:
  case kOpBox:
    cmd.kind = op[0] == kOpLine ? DrawCmdKind::DrawLine : DrawCmdKind::DrawBox;
    cmd.xe = op[3];
    cmd.ye = op[4];
    cmd.p2 = op[5];
    return true;
  case kOpPoint:
    cmd.kind = DrawCmdKind::DrawPoint;
    cmd.p2 = op[3];
    return true;
  default:
    return false;
  }
}

}  // namespace

// `fdraw_queue_push` 0xae96: accepted when the shown page type is 4, 0 or 3 or the status screen mode is 9, and the
// ring has room; the result is the ACK value of the sub-command.
bool Model::fdraw_push(const std::array<uint8_t, detail::kFdrawOpLen> &op) noexcept
{
  const uint8_t t = cur_type();
  const bool page_ok = t == detail::kPageUnset || t == detail::kPageInactive || t == detail::kPageFreeDraw ||
                       net_state_ == detail::kNetFreeDrawAny;
  if (!page_ok || fdraw_.count >= detail::kFdrawSlots)
  {
    return false;
  }
  fdraw_.op[(fdraw_.head + fdraw_.count) % detail::kFdrawSlots] = op;
  ++fdraw_.count;
  return true;
}

// One op of the queue as `ui_task` runs it: the frame buffer is cleared first while the page state is 6, then the
// op; the result maps to the page state (0 -> 6, 2 -> 7, 1 -> 3, above 2 nothing).  Returns false when the queue
// was empty.
bool Model::fdraw_exec_next(uint32_t now_ms) noexcept
{
  if (fdraw_.count == 0)
  {
    return false;
  }
  if (page_state_ == detail::kStateShown)
  {
    draw_clear();
  }
  const std::array<uint8_t, detail::kFdrawOpLen> op = fdraw_.op[fdraw_.head];
  fdraw_.head = static_cast<uint8_t>((fdraw_.head + 1) % detail::kFdrawSlots);
  --fdraw_.count;
  uint8_t result = 1;
  fdraw_apply(op, result);
  if (result == 0)
  {
    page_set_state(6, now_ms);
  }
  else if (result == 2)
  {
    page_set_state(7, now_ms);
  }
  else if (result == 1)
  {
    page_set_state(3, now_ms);
  }
  return true;
}

// The effect of one op on the frame buffer and the OLED; `result` as `fdraw_exec_next` returns it (2 after op 5,
// the flag of op 7, else 1).
void Model::fdraw_apply(const std::array<uint8_t, detail::kFdrawOpLen> &op, uint8_t &result) noexcept
{
  ::smartpanel::DrawCommand cmd;
  if (command_of(op, cmd))
  {
    draw_append(cmd);
    return;
  }
  if (op[0] == kOpClear)
  {
    draw_clear();
  }
  else if (op[0] == kOpShow)
  {
    // u8g2_NextPage: the frame buffer goes to the OLED and stays in the buffer.
    ::smartpanel::draw_list_copy(shown_, draw_);
    ++shown_gen_;
    shown_free_draw_ = true;
    result = 2;
  }
  else if (op[0] == kOpMode)
  {
    result = op[1];
    if (op[1] == 0)
    {
      redraw_ = true;
    }
  }
}

// u8g2_FirstPage: the frame buffer is cleared.
void Model::draw_clear() noexcept
{
  draw_.count = 0;
  draw_overflow_ = false;
}

// A drawing op into the frame buffer; past the list capacity the op is dropped and the overflow flagged (the
// module's 1-bit buffer has no such limit, Z-146).
void Model::draw_append(const ::smartpanel::DrawCommand &cmd) noexcept
{
  if (!::smartpanel::draw_list_append(draw_, cmd))
  {
    draw_overflow_ = true;
  }
}

}  // namespace tfbus::smartpanel
