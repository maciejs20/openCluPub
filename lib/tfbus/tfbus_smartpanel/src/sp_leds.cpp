// SmartPanel key LEDs (tfbus_smartpanel.h; SMART_PANEL_FM_4 7.0.6 `led.c`): the LED mode bits of each quarter
// (`led_apply_cmd` 0xb12e, `led_set_mode` 0xb0b2), the press feedback (`led_set_if_idle` 0xb098), the pin state with
// the ButtonsLEDMode dim rule (`led_button_set` 0xe216), the TESTKEYBOARD mask (`btn_set_led_mask` 0x7260) and the
// ShowOK / ShowError blink thread (`led_blink_thread` 0xb014).
#include "tfbus_smartpanel.h"

namespace tfbus::smartpanel
{

namespace
{

// LED mode bits.
constexpr uint8_t kBlinkOk = 0x01;
constexpr uint8_t kSteady3 = 0x02;
constexpr uint8_t kSteady2 = 0x04;
constexpr uint8_t kBlinkError = 0x08;
constexpr uint8_t kBlinkBits = kBlinkOk | kBlinkError;
// Pin states (`led_pin_set_state` 0xe1cc).
constexpr uint8_t kOff = 0;
constexpr uint8_t kDim = 1;
constexpr uint8_t kColour2 = 2;
constexpr uint8_t kColour3 = 3;

}  // namespace

// `led_apply_cmd` 0xb12e: 0 clears every bit; 1 ShowOK (drops ShowError), 2 colour 3 (drops colour 2), 4 colour 2
// (drops colour 3), 8 ShowError (drops ShowOK); another command keeps the bits.
void Model::led_apply_cmd(uint8_t q, uint8_t cmd) noexcept
{
  uint8_t m = leds_[q % detail::kQuarters].mode;
  switch (cmd)
  {
  case 0:
    m = 0;
    break;
  case kBlinkOk:
    m = static_cast<uint8_t>((m & ~kBlinkError) | kBlinkOk);
    break;
  case kSteady3:
    m = static_cast<uint8_t>((m & ~kSteady2) | kSteady3);
    break;
  case kSteady2:
    m = static_cast<uint8_t>((m & ~kSteady3) | kSteady2);
    break;
  case kBlinkError:
    m = static_cast<uint8_t>((m & ~kBlinkOk) | kBlinkError);
    break;
  default:
    break;
  }
  led_set_mode(q, m);
}

// `led_set_mode` 0xb0b2: the bits are stored; without a blink bit the steady colour (colour 3, else colour 2, else
// off) is set at once.
void Model::led_set_mode(uint8_t q, uint8_t mode) noexcept
{
  if (q >= detail::kQuarters)
  {
    return;
  }
  leds_[q].mode = mode;
  if ((mode & kBlinkBits) != 0)
  {
    return;
  }
  led_button_set(q, (mode & kSteady3) != 0 ? kColour3 : ((mode & kSteady2) != 0 ? kColour2 : kOff));
}

// `led_set_if_idle` 0xb098: the press feedback colour only while the LED has no mode bit.
void Model::led_set_if_idle(uint8_t q, uint8_t colour) noexcept
{
  if (q < detail::kQuarters && leds_[q].mode == 0)
  {
    led_button_set(q, colour);
  }
}

// `led_button_set` 0xe216: "off" is shown dim with ButtonsLEDMode 1, and with 2 for a key that is not locked.
void Model::led_button_set(uint8_t q, uint8_t colour) noexcept
{
  if (q >= detail::kQuarters)
  {
    return;
  }
  const uint8_t blm = cfg_.buttons_led_mode;
  if (colour == kOff && (blm == 1 || (blm == 2 && keys_[q].mode != 2)))
  {
    colour = kDim;
  }
  leds_[q].out = colour;
}

// `btn_set_led_mask` 0x7260: every button of the mask stores the command (ShowOK / ShowError as 0) and every quarter
// of the shown page that holds it applies it.
void Model::led_set_mask(uint16_t mask, uint8_t cmd) noexcept
{
  for (uint8_t b = 1; b <= detail::kButtons; ++b)
  {
    if (((mask >> (b - 1)) & 1U) == 0)
    {
      continue;
    }
    buttons_[b - 1].led_code = (cmd == kBlinkOk || cmd == kBlinkError) ? 0 : cmd;
    for (uint8_t q = 0; q < detail::kQuarters; ++q)
    {
      if (quarter_button(static_cast<uint8_t>(q + 1)) == b)
      {
        led_apply_cmd(q, cmd);
      }
    }
  }
}

// `led_blink_thread` 0xb014 for quarter q: a blink bit starts phase 0 (off) at once; a phase follows when more than
// 80 ms passed since the last one (the time of the previous blink, so the first wait may be short); odd phases lit
// in colour 3 (ShowOK) or 2 (ShowError); after phase 14 the blink bits are cleared and the steady colour returns.
// A new blink command during a blink does not restart the count.
void Model::led_thread(uint8_t q, uint32_t now_ms) noexcept
{
  detail::QuarterLed &l = leds_[q];
  if (!l.blinking)
  {
    if ((l.mode & kBlinkBits) == 0)
    {
      return;
    }
    l.blink_cnt = 0;
  }
  else
  {
    if (now_ms - l.blink_ms <= detail::kBlinkPhaseMs)
    {
      return;
    }
    l.blink_ms = now_ms;
    ++l.blink_cnt;
    if (l.blink_cnt > detail::kBlinkLastPhase)
    {
      l.blinking = false;
      led_set_mode(q, static_cast<uint8_t>(l.mode & 0xF6));
      return;
    }
  }
  const uint8_t colour = (l.mode & kBlinkError) != 0 ? kColour2 : kColour3;
  led_button_set(q, (l.blink_cnt & 1U) != 0 ? colour : kOff);
  l.blinking = true;
}

}  // namespace tfbus::smartpanel
