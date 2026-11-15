// SmartPanel request 0x31 PANEL_SET_CMD (tfbus_smartpanel.h; `proto_req31_panel_cmd` 0xd7a4): sub-command [0], its
// arguments [1..21] little endian.  Settings subs store their byte (or u32), the free-draw subs queue an op and reply
// with the queue result, the page subs go to sp_pages.cpp, 0x13 to the thermostat glue; every other sub (0x0B Vibra,
// above 0x1E) only ACKs.
#include "tfbus_smartpanel.h"

#include <cstring>

namespace tfbus::smartpanel
{

namespace
{

// Sub-commands (`send_panel_cmd` of the CLU, docs/smartpanel-firmware/reference/tfbus-protocol.md §2.2).
enum Sub : uint8_t
{
  kWake = 0x00,
  kProximitySens = 0x01,
  kProximityTimeout = 0x02,
  kFreeDrawMode = 0x03,
  kClearScreen = 0x04,
  kPrintText = 0x05,
  kDrawLine = 0x06,
  kDrawPoint = 0x07,
  kDrawIcon = 0x08,
  kDisplayContent = 0x09,
  kPrintTextFont = 0x0A,
  kBuzzerValue = 0x0C,
  kGestureMode = 0x0D,
  kGestureSens = 0x0E,
  kSetBeep = 0x0F,
  kPageNr = 0x10,
  kPageDisplayMode = 0x11,
  kPageField = 0x12,
  kObjectReply = 0x13,
  kButtonsLedMode = 0x14,
  kPageControlMode = 0x15,
  kGestureDisplayMode = 0x16,
  kNextPage = 0x17,
  kPrevPage = 0x18,
  kDraw = 0x19,
  kDlGroup = 0x1A,
  kDrawBox = 0x1B,
  kCalibration = 0x1C,
  kStatusScreen = 0x1D,
  kCleaning = 0x1E,
};

// Free-draw op of each free-draw sub and the number of argument bytes copied behind it (op templates at 0xdadc ..
// 0xdb54 are the op byte and zeros; copy lengths of `proto_req31_panel_cmd`).
struct FdrawSpec
{
  uint8_t sub;
  uint8_t op;
  uint8_t copy;
};
constexpr FdrawSpec kFdraw[] = {
    {kClearScreen, 0, 0},   {kPrintText, 1, 18}, {kDrawLine, 2, 5},       {kDrawPoint, 3, 3},
    {kDrawIcon, 4, 18},     {kDisplayContent, 5, 0}, {kPrintTextFont, 6, 19}, {kDrawBox, 8, 5},
};
// Op 7 of sub 0x03 (free draw mode flag, `k_fdraw_cmd_templates`).
constexpr uint8_t kOpMode = 7;
// Cleaning counter steps per second (`panel_start_cleaning` 0x839a: s x 10 at 100 ms steps).
constexpr uint16_t kCleaningStepsPerS = 10;
// Beep limit (`buzz_request` 0x88ec: duration at most 20000 ms; volume 0 ignored).
constexpr uint16_t kBeepMaxMs = 20000;

// LE16 at p.
uint16_t le16(const uint8_t *p) noexcept
{
  return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

}  // namespace

// Sub-command dispatch; returns the ACK value (false only for a refused free-draw op).
bool Model::panel_cmd(const uint8_t *p, uint32_t now_ms) noexcept
{
  for (const FdrawSpec &f : kFdraw)
  {
    if (f.sub == p[0])
    {
      std::array<uint8_t, detail::kFdrawOpLen> op{};
      op[0] = f.op;
      std::memcpy(op.data() + 1, p + 1, f.copy);
      return fdraw_push(op);
    }
  }
  if (p[0] == kFreeDrawMode)
  {
    std::array<uint8_t, detail::kFdrawOpLen> op{};
    op[0] = kOpMode;
    op[1] = p[1] != 0 ? 1 : 0;
    return fdraw_push(op);
  }
  if (!panel_cmd_setting(p, now_ms))
  {
    panel_cmd_page(p, now_ms);
  }
  return true;
}

// The setting subs; returns false when `p[0]` is none of them.
bool Model::panel_cmd_setting(const uint8_t *p, uint32_t now_ms) noexcept
{
  switch (p[0])
  {
  case kWake:
    disp_wake(now_ms);
    return true;
  case kProximitySens:
    cfg_.proximity_sens = p[1];
    return true;
  case kProximityTimeout:
    cfg_.proximity_timeout_ms = static_cast<uint32_t>(le16(p + 1)) | (static_cast<uint32_t>(le16(p + 3)) << 16);
    return true;
  case kBuzzerValue:
    cfg_.buzzer_value = p[1];
    return true;
  case kGestureMode:
    cfg_.gesture_mode = p[1];
    return true;
  case kGestureSens:
    cfg_.gesture_sens = p[1];
    return true;
  case kPageDisplayMode:
    cfg_.page_display_mode = p[1];
    return true;
  case kPageControlMode:
    cfg_.page_control_mode = p[1];
    return true;
  case kGestureDisplayMode:
    cfg_.gesture_display_mode = p[1];
    return true;
  case kCalibration:
    cfg_.calibration = static_cast<int8_t>(p[1]);
    return true;
  case kButtonsLedMode:
    // `cfg_buttons_led_mode` + `btn_refresh_all` 0x81f4.
    cfg_.buttons_led_mode = p[1];
    refresh_quarters(false);
    return true;
  case kSetBeep:
    set_beep(p, now_ms);
    return true;
  default:
    return false;
  }
}

// SetBeep (`buzz_request` 0x88ec): stored (no buzzer, A-116); a beep with a volume plays its duration (at most
// 20000 ms; the soft timer ends it 2 ms later).
void Model::set_beep(const uint8_t *p, uint32_t now_ms) noexcept
{
  beep_.freq = le16(p + 1);
  beep_.duration = le16(p + 3);
  beep_.volume = le16(p + 5);
  ++beep_.count;
  if (beep_.volume != 0)
  {
    beep_end_ms_ = now_ms + (beep_.duration > kBeepMaxMs ? kBeepMaxMs : beep_.duration) + 2;
    beep_running_ = true;
  }
}

// The page, thermostat, status screen and cleaning subs (other subs: nothing).
void Model::panel_cmd_page(const uint8_t *p, uint32_t now_ms) noexcept
{
  switch (p[0])
  {
  case kPageNr:
    page_set_nr(p[1], now_ms);
    return;
  case kPageField:
    page_set_obj(p[1], p[2], p[3], p + 4, now_ms);
    return;
  case kDlGroup:
    // `page_set_obj((p1 >> 2) + 1, 5, (p1 & 3) + 1, LE16 at [3])`: p1 = page x 4 + object.
    page_set_obj(static_cast<uint8_t>((p[1] >> 2) + 1), 5, static_cast<uint8_t>((p[1] & 3) + 1), p + 3, now_ms);
    return;
  case kObjectReply:
    therm_on_value(p, now_ms);
    return;
  case kNextPage:
  case kPrevPage:
    page_change_by_cmd(p[0] == kNextPage, now_ms);
    return;
  case kDraw:
    page_cmd_draw();
    return;
  case kStatusScreen:
    // `disp_set_status_screen` 0x8180: a new mode redraws and wakes; the 20 text bytes and a terminator are kept.
    if (net_state_ != p[1])
    {
      redraw_ = true;
      disp_wake(now_ms);
    }
    net_state_ = p[1];
    std::memcpy(net_text_.data(), p + 2, detail::kNetTextLen);
    net_text_[detail::kNetTextLen] = 0;
    return;
  case kCleaning:
    // `panel_start_cleaning` 0x839a: counter s x 10, all four LEDs colour 2 when idle.
    clean_cnt_ = static_cast<uint16_t>(p[1] * kCleaningStepsPerS);
    for (uint8_t q = 0; q < detail::kQuarters; ++q)
    {
      led_set_if_idle(q, 2);
    }
    return;
  default:
    return;
  }
}

}  // namespace tfbus::smartpanel
