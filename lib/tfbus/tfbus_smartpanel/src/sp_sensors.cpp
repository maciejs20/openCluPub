// SmartPanel I/O thread (tfbus_smartpanel.h; SMART_PANEL_FM_4 7.0.6 `sys.c` `io_task` 0x8454, `sensor.c`
// `sens_threshold_hit` 0x8434, `gesture.c` `gest_on_event` 0x8004, `prox_isr` 0x9fa2): outputs, the ADC step every
// 100 ms with the temperature and light averaging and report rule, the cleaning countdown, the proximity measurement
// pacing and the key scan.  The ADC results are the operator values (A-116): temperature in 0.1 degC, light in 0.1 %.
#include "tfbus_smartpanel.h"

namespace tfbus::smartpanel
{

namespace
{

// GestureMode bits of `gest_classify` 0xc658: 1 or 3 allow UP/DOWN, 2 or 3 LEFT/RIGHT.
constexpr uint8_t kGestVertical = 1;
constexpr uint8_t kGestHorizontal = 2;
constexpr uint8_t kGestBoth = 3;
// Gesture code bits of `gest_on_event`.
constexpr uint8_t kCodeProximity = 0x01;
constexpr uint8_t kCodeVertical = 0x06;
constexpr uint8_t kCodeReported = 0x1E;
constexpr uint8_t kCodeLeft = 0x08;
constexpr uint8_t kCodeRight = 0x10;

}  // namespace

// One pass of `io_task`: the output change is taken (no outputs, I-35), the ADC step runs when due (sensors, then the
// cleaning countdown), and the keys are scanned unless the cleaning runs.
void Model::io_thread(uint32_t now_ms) noexcept
{
  out_chg_ = 0;
  if (adc_timer_.expired(now_ms))
  {
    sensor_step(temp_, op_temp_, true);
    sensor_step(light_, op_light_, false);
    adc_timer_.start_ms(now_ms, detail::kAdcStepMs);
    cleaning_step(now_ms);
  }
  if (clean_cnt_ == 0)
  {
    for (uint8_t q = 0; q < detail::kQuarters; ++q)
    {
      scan_key(q, now_ms);
    }
  }
}

// One ADC step of a sensor: while the accumulated time is within the period a sample is added (time + 100 ms); the
// next step averages, restarts the period and reports when |average - last report| >= threshold.  The temperature
// gets Calibration and a negative result reports 0.
void Model::sensor_step(detail::Sensor &s, int32_t sample, bool temperature) noexcept
{
  if (s.acc_ms <= s.period_ms)
  {
    s.sum += sample;
    ++s.count;
    s.acc_ms += detail::kAdcStepMs;
    return;
  }
  int32_t avg = s.count == 0 ? 0 : s.sum / s.count;
  s.acc_ms = 0;
  s.sum = 0;
  s.count = 0;
  if (temperature)
  {
    avg += cfg_.calibration;
    if (static_cast<int16_t>(avg) < 0)
    {
      avg = 0;
    }
  }
  const auto v = static_cast<int16_t>(avg);
  const int delta = s.last - v;
  if ((delta < 0 ? -delta : delta) < s.threshold)
  {
    return;
  }
  s.last = v;
  if (temperature)
  {
    queue_temperature(v);
  }
  else
  {
    queue_light(v);
  }
}

// The cleaning countdown of the ADC step: at its end every key is handled again with the events suppressed, then
// the keys are scanned on the next pass.
void Model::cleaning_step(uint32_t now_ms) noexcept
{
  if (clean_cnt_ == 0)
  {
    return;
  }
  --clean_cnt_;
  if (clean_cnt_ == 0)
  {
    suppress_ = true;
    process_all_quarters(now_ms);
    suppress_ = false;
  }
}

// Input: some key touched; the next proximity measurement waits 500 ms (`io_task` after `touch_process`).
void Model::touch(uint32_t now_ms) noexcept
{
  prox_timer_.start_ms(now_ms, detail::kProxAfterTouchMs);
}

// `prox_invalidate` 0xa21c.
void Model::on_rx_activity() noexcept
{
  prox_invalid_ = true;
}

// A measurement starts when its timer expired and no cleaning runs; its first phase clears the invalid flag.
bool Model::proximity_measure_start(uint32_t now_ms) noexcept
{
  if (clean_cnt_ != 0 || prox_measuring_ || !prox_timer_.expired(now_ms))
  {
    return false;
  }
  prox_measuring_ = true;
  prox_invalid_ = false;
  return true;
}

// The end of a measurement: the next one 6 ms later; a sample taken while a frame arrived is dropped; else a
// ProximityValue that moved by 11 or more is reported.
void Model::proximity_sample(uint16_t value, uint32_t now_ms) noexcept
{
  if (!prox_measuring_)
  {
    return;
  }
  prox_measuring_ = false;
  prox_timer_.start_ms(now_ms, detail::kProxNextMs);
  if (prox_invalid_)
  {
    return;
  }
  const int delta = prox_last_ - static_cast<int>(value);
  if ((delta < 0 ? -delta : delta) < detail::kProxReportDelta)
  {
    return;
  }
  prox_last_ = value;
  queue_proximity(value);
}

// Input: a gesture or the proximity detection.  None while cleaning (no measurement); gestures pass the GestureMode
// filter of `gest_classify`; the proximity detection also wakes the display (`gest_sample` 0xce2c).
void Model::gesture(Gesture g, uint32_t now_ms) noexcept
{
  if (clean_cnt_ != 0)
  {
    return;
  }
  const auto code = static_cast<uint8_t>(g);
  const uint8_t mode = cfg_.gesture_mode;
  if (code == kCodeProximity)
  {
    if (!prox_reported_)
    {
      queue_gesture(kCodeProximity, true);
      prox_reported_ = true;
    }
    disp_wake(now_ms);
    return;
  }
  const bool vertical = (code & kCodeVertical) != 0;
  const bool allowed = vertical ? (mode == kGestVertical || mode == kGestBoth)
                                : (mode == kGestHorizontal || mode == kGestBoth);
  if (allowed)
  {
    gest_on_event(code, now_ms);
  }
}

// `gest_on_event` for a gesture: LEFT / RIGHT change the page (prev / next) unless PageControlMode is 0 with a CLU;
// a reported gesture sets its bit in block A and is shown for 500 ms with GestureDisplayMode 1.
void Model::gest_on_event(uint8_t code, uint32_t now_ms) noexcept
{
  gesture_flags_ = code;
  if (page_nr_ != 0 && net_state_ != detail::kNetFreeDrawAny)
  {
    const uint8_t reported =
        (cfg_.page_control_mode == 0 && !clu_lost_) ? static_cast<uint8_t>(code & kCodeReported)
                                                    : static_cast<uint8_t>(code & kCodeVertical);
    if (reported == 0)
    {
      if ((code & (kCodeLeft | kCodeRight)) == 0)
      {
        return;
      }
      if (page_change_by_cmd((code & kCodeRight) != 0 && (code & kCodeLeft) == 0, now_ms))
      {
        gesture_flags_ = 0;
      }
      return;
    }
  }
  queue_gesture(code, true);
  if (cfg_.gesture_display_mode == 1 && gesture_flags_ != 0)
  {
    redraw_ = true;
    ui_timer_.start_ms(now_ms, detail::kHintMs);
    return;
  }
  gesture_flags_ = 0;
}

}  // namespace tfbus::smartpanel
