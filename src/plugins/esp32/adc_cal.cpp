// ADC1 calibration of the ESP32 value channels (adc_cal.h): one ESP-IDF calibration handle, created on the first
// conversion with the scheme the chip has, and the raw -> mV conversion.  Every IDF result is checked; a failure is
// logged once (the scheme creation is not retried, a conversion error is logged again only after a success).

#include "plugins/esp32/adc_cal.h"

#include <esp_adc/adc_cali.h>
#include <esp_adc/adc_cali_scheme.h>
#include <esp_err.h>
#include <sdkconfig.h>

#include "core/log.h"

namespace plugins::adc_cal
{
namespace
{

constexpr const char *kTag = "adc_cal";

// State of the calibration handle (cluplug task only).
enum class CalState : uint8_t
{
  NotTried = 0,
  Ready,
  Failed,
};

adc_cali_handle_t s_handle = nullptr;
CalState s_state = CalState::NotTried;
// A conversion error was logged; cleared by the next successful conversion.
bool s_convert_error_logged = false;

// Creates the handle for ADC1 with the attenuation and width analogRead() uses (Arduino defaults: 12 dB, 12 bit).
// Returns the IDF result.
esp_err_t create_scheme()
{
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
  adc_cali_curve_fitting_config_t c = {};
  c.unit_id = ADC_UNIT_1;
  c.chan = ADC_CHANNEL_0; // the scheme is per unit and attenuation; the channel field is not used for ADC1
  c.atten = ADC_ATTEN_DB_12;
  c.bitwidth = ADC_BITWIDTH_12;
  return adc_cali_create_scheme_curve_fitting(&c, &s_handle);
#elif ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
  adc_cali_line_fitting_config_t c = {};
  c.unit_id = ADC_UNIT_1;
  c.atten = ADC_ATTEN_DB_12;
  c.bitwidth = ADC_BITWIDTH_12;
  return adc_cali_create_scheme_line_fitting(&c, &s_handle);
#else
  return ESP_ERR_NOT_SUPPORTED;
#endif
}

} // namespace

// Stages: the handle once (a failure stays, logged once), then the conversion.
bool raw_to_mv(int raw, uint32_t &mv)
{
  if (s_state == CalState::NotTried)
  {
    const esp_err_t err = create_scheme();
    s_state = err == ESP_OK ? CalState::Ready : CalState::Failed;
    if (err != ESP_OK)
    {
      LOGE(kTag, "ADC1 calibration scheme: %s (value channels deliver nothing)", esp_err_to_name(err));
    }
  }
  if (s_state != CalState::Ready)
  {
    return false;
  }
  int out = 0;
  const esp_err_t err = adc_cali_raw_to_voltage(s_handle, raw, &out);
  if (err != ESP_OK || out < 0)
  {
    if (!s_convert_error_logged)
    {
      LOGW(kTag, "ADC1 raw %d to mV: %s", raw, esp_err_to_name(err));
      s_convert_error_logged = true;
    }
    return false;
  }
  s_convert_error_logged = false;
  mv = static_cast<uint32_t>(out);
  return true;
}

} // namespace plugins::adc_cal
