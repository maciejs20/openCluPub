// SmartPanel type-only requests (tfbus_smartpanel.h; SMART_PANEL_FM_4 7.0.6 `proto.c`): 0x11 SETOUT, 0x12 CLROUT,
// 0x16 SETSENSITIVITY, 0x17 SETKEYBOARDMODE, 0x18 TESTKEYBOARD, 0x30 set icon / text; 0x31 goes to
// sp_panel_cmd.cpp.  Each handler replies ACK `AA 00 01 AB` or "ACK 0" `AA 00 00 AA` (`tfb_send_ack` 0x68ac).
#include "tfbus_smartpanel.h"

#include "tfbus_reply.h"

namespace tfbus::smartpanel
{

namespace
{

// Request codes of the model (`tfb_rx_byte` 0x64d8 table).
constexpr uint8_t kSetOut = 0x11;
constexpr uint8_t kClrOut = 0x12;
constexpr uint8_t kSetSensitivity = 0x16;
constexpr uint8_t kSetKeyboardMode = 0x17;
constexpr uint8_t kTestKeyboard = 0x18;
constexpr uint8_t kIconText = 0x30;
constexpr uint8_t kPanelCmd = 0x31;
// 0x30 ids (`proto_req30_set_icon_text` 0xd9a0): 0 IconA, 1 IconB, 2..5 gesture icons LEFT/RIGHT/UP/DOWN, 10 Label.
constexpr uint8_t kIdIconA = 0;
constexpr uint8_t kIdIconB = 1;
constexpr uint8_t kIdGestureFirst = 2;
constexpr uint8_t kIdGestureLast = 5;
constexpr uint8_t kIdLabel = 10;
constexpr uint8_t kLastButton = 15;
// 0x30 text offset in the payload.
constexpr std::size_t kTextAt = 2;

// Writes ACK (true) or "ACK 0" (false).
void build_result(bool ok, link::Frame &reply) noexcept
{
  if (ok)
  {
    link::build_ack(reply);
  }
  else
  {
    link::build_nack(reply);
  }
}

// LED command of a 0x18 code (`proto_req18_testkeyboard` 0xd9ec: 0 ShowOK -> 1, 1 ShowError -> 8, 2 -> 2, 4 -> 0,
// 0x10 -> 4); -1 for a code without a command.
int led_command(uint8_t code) noexcept
{
  switch (code)
  {
  case 0x00:
    return 1;
  case 0x01:
    return 8;
  case 0x02:
    return 2;
  case 0x04:
    return 0;
  case 0x10:
    return 4;
  default:
    return -1;
  }
}

}  // namespace

// Request dispatch; every handled code replies.
bool Model::on_request(uint8_t code, const uint8_t *payload, uint8_t, uint32_t now_ms, link::Frame &reply) noexcept
{
  bool ok = true;
  switch (code)
  {
  case kSetOut:
    // `out_set_bits` 0x83ee: mask |= p0, changed = p0 (applied by io_task; I-35: no outputs).
    out_mask_ = static_cast<uint8_t>(out_mask_ | payload[0]);
    out_chg_ = payload[0];
    break;
  case kClrOut:
    // `out_clr_bits` 0x8404.
    out_mask_ = static_cast<uint8_t>(out_mask_ & ~payload[0]);
    out_chg_ = payload[0];
    break;
  case kSetSensitivity:
    ok = req_setsensitivity(payload);
    break;
  case kSetKeyboardMode:
    req_keyboard_mode(payload, now_ms);
    break;
  case kTestKeyboard:
    req_testkeyboard(payload);
    break;
  case kIconText:
    req_icon_text(payload, now_ms);
    break;
  case kPanelCmd:
    ok = panel_cmd(payload, now_ms);
    break;
  default:
    return false;
  }
  build_result(ok, reply);
  return true;
}

// `proto_req16_setsensitivity` 0xd73c: [0] 0 temperature / 1 light, [1] period in 100 ms, [2..3] LE16 threshold;
// another type is refused (ACK 0).  Only the period and the threshold change (`sens_temp_config` 0x88c0,
// `sens_light_config` 0x88d6); the running average continues.
bool Model::req_setsensitivity(const uint8_t *p) noexcept
{
  detail::Sensor *s = p[0] == 0 ? &temp_ : (p[0] == 1 ? &light_ : nullptr);
  if (s == nullptr)
  {
    return false;
  }
  s->period_ms = static_cast<uint32_t>(p[1]) * detail::kAdcStepMs;
  s->threshold = static_cast<uint16_t>(p[2] | (p[3] << 8));
  return true;
}

// `proto_req17_setkeyboardmode` 0xd770: LE16 button mask, mode 0 momentary (with a redraw, `btn_set_mode_mono`),
// 1 bistable, 2 locked; another mode changes nothing.
void Model::req_keyboard_mode(const uint8_t *p, uint32_t now_ms) noexcept
{
  const auto mask = static_cast<uint16_t>(p[0] | (p[1] << 8));
  if (p[2] > 2)
  {
    return;
  }
  set_mode_mask(mask, p[2], now_ms);
  if (p[2] == 0)
  {
    redraw_ = true;
  }
}

// `proto_req18_testkeyboard` 0xd9ec: LE16 button mask and the LED code (`btn_set_led_mask` 0x7260).
void Model::req_testkeyboard(const uint8_t *p) noexcept
{
  const int cmd = led_command(p[2]);
  if (cmd >= 0)
  {
    led_set_mask(static_cast<uint16_t>(p[0] | (p[1] << 8)), static_cast<uint8_t>(cmd));
  }
}

// `proto_req30_set_icon_text` 0xd9a0: [0] button 0..15, [1] id, [2..21] text.  Label 15 characters, icons 9
// (`btn_set_label` 0x80ca, `btn_set_icon_a` 0x80dc, `btn_set_icon_b` 0x80f4, `gest_set_icon` 0x810c); a button above
// 15 or another id changes nothing.
void Model::req_icon_text(const uint8_t *p, uint32_t now_ms) noexcept
{
  const uint8_t id = p[1];
  const uint8_t *text = p + kTextAt;
  if (id >= kIdGestureFirst && id <= kIdGestureLast)
  {
    set_string(gest_icons_[id - kIdGestureFirst].data(), text, detail::kIconCopy, now_ms);
    return;
  }
  if (p[0] > kLastButton)
  {
    return;
  }
  detail::Button &b = buttons_[p[0]];
  if (id == kIdIconA)
  {
    set_string(b.icon_a.data(), text, detail::kIconCopy, now_ms);
  }
  else if (id == kIdIconB)
  {
    set_string(b.icon_b.data(), text, detail::kIconCopy, now_ms);
  }
  else if (id == kIdLabel)
  {
    set_string(b.label.data(), text, detail::kLabelCopy, now_ms);
  }
}

// `cfg_set_string` 0x80a0: strncpy of n bytes (stops at the source's NUL and pads with zeros; no terminator is
// written at index n, the field's next byte stays), a redraw request and a display wake.
void Model::set_string(char *dst, const uint8_t *src, std::size_t n, uint32_t now_ms) noexcept
{
  std::size_t i = 0;
  for (; i < n && src[i] != 0; ++i)
  {
    dst[i] = static_cast<char>(src[i]);
  }
  for (; i < n; ++i)
  {
    dst[i] = 0;
  }
  redraw_ = true;
  disp_wake(now_ms);
}

}  // namespace tfbus::smartpanel
