// Deep sleep of the power module (src/power/deep_sleep): wake-cause reading, wake-source arming and the entry
// into deep sleep.  Left out of the build on boards without the deep_sleep feature.  App loop only.

#include "power/deep_sleep/deep_sleep.h"

#include <Arduino.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>

#include "app/app_config.h"
#include "bsp/board.h"
#include "bsp/display/display.h"
#include "bsp/gt911/gt911.h"
#include "core/log.h"
#include "core/supervisor.h"
#include "net/net.h"
// Exception to the dependency direction: power -> plugins. Described in plugins/plugins.h.
// The plugin must hold its output GPIOs before deep sleep (docs/clu-plugins.md 4.6).
#include "plugins/plugins.h"
// Exception to the dependency direction: power -> ui (display stop before the sleep, power/power_manager.h).
#include "ui/ui.h"

namespace deep_sleep
{

namespace
{

constexpr const char *kTag = "power";

// Logs a failed ESP-IDF call of the sleep setup or of the wake-up pin release (Z-159); the work goes on,
// the log shows which pin setting did not take.  App loop.
void check_sleep_call(esp_err_t err, const char *what)
{
  if (err != ESP_OK)
  {
    LOGE(kTag, "%s failed: %s", what, esp_err_to_name(err));
  }
}

// Arms the touch wake-up on the GT911 INT line (EXT1) when `touch` (the controller answered); nothing on a board
// without touch.  Waits up to cfg::kTouchReleaseWaitMs for the finger to lift, feeding the watchdog.  App loop only.
void arm_touch_wake(bool touch)
{
  if constexpr (board::kFeatures.touch)
  {
    if (!touch)
    {
      return;
    }
    // Wake on the edge opposite to the idle level of the INT line (depends on the GT911 factory
    // configuration).  The finger must lift first, otherwise the panel wakes at once.
    int idle = -1;
    const uint32_t start = millis();
    while ((idle = gt911::int_idle_level(cfg::kTouchIntSampleMs)) < 0 && millis() - start < cfg::kTouchReleaseWaitMs)
    {
      supervisor::feed(supervisor::Task::App);
    }
    if (idle < 0)
    {
      idle = 1; // the line keeps toggling: assume the usual configuration (idle high)
    }
    const gpio_num_t pin = static_cast<gpio_num_t>(board::kTouchInt);
    // Pull towards the idle level in case the GT911 releases the line.
    if (idle == 1)
    {
      check_sleep_call(rtc_gpio_pullup_en(pin), "rtc_gpio_pullup_en");
      check_sleep_call(rtc_gpio_pulldown_dis(pin), "rtc_gpio_pulldown_dis");
    }
    else
    {
      check_sleep_call(rtc_gpio_pulldown_en(pin), "rtc_gpio_pulldown_en");
      check_sleep_call(rtc_gpio_pullup_dis(pin), "rtc_gpio_pullup_dis");
    }
    // The RTC pull resistors stay active in deep sleep only with the RTC peripherals powered.
    check_sleep_call(esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON), "esp_sleep_pd_config");
    const esp_err_t err = esp_sleep_enable_ext1_wakeup_io(
        1ULL << board::kTouchInt, idle == 1 ? ESP_EXT1_WAKEUP_ANY_LOW : ESP_EXT1_WAKEUP_ANY_HIGH);
    if (err != ESP_OK)
    {
      LOGE(kTag, "touch wake setup failed: %s", esp_err_to_name(err));
    }
    LOGI(kTag, "touch INT idle level %d", idle);
  }
  else
  {
    (void)touch;
  }
}

} // namespace

// Maps the sleep subsystem wake-up cause to the power manager's cause.
power_manager::WakeCause read_wake_cause()
{
  switch (esp_sleep_get_wakeup_cause())
  {
  case ESP_SLEEP_WAKEUP_UNDEFINED:
    return power_manager::WakeCause::PowerOn;
  case ESP_SLEEP_WAKEUP_EXT1:
    return power_manager::WakeCause::Touch;
  case ESP_SLEEP_WAKEUP_TIMER:
    return power_manager::WakeCause::Timer;
  default:
    return power_manager::WakeCause::Other;
  }
}

// Returns the GT911 INT pin from the RTC domain to the plain GPIO driver; nothing without touch.
void release_touch_wake_pin()
{
  if constexpr (board::kFeatures.touch)
  {
    check_sleep_call(rtc_gpio_deinit(static_cast<gpio_num_t>(board::kTouchInt)), "rtc_gpio_deinit");
  }
}

// Shutdown sequence and sleep entry; each stage feeds the watchdog.  Never returns.  App loop only.
[[noreturn]] void enter(bool touch, uint32_t wake_interval_s)
{
  LOGW(kTag, "entering deep sleep (wake: %s%s)", touch ? "touch" : "",
       wake_interval_s != 0 ? (touch ? " + timer" : "timer") : "");
  // Grace time for the HTTP answer of the request that started the sleep.
  vTaskDelay(pdMS_TO_TICKS(cfg::kDeepSleepGraceMs));
  supervisor::feed(supervisor::Task::App);

  net::shutdown();
  supervisor::feed(supervisor::Task::App);
  // The ESP32 plugin outputs keep their current level over deep sleep (pad hold, docs/clu-plugins.md 4.6); only with
  // the CLU emulation, which runs the plugins.
  if constexpr (board::kFeatures.clu)
  {
    plugins::shutdown();
    supervisor::feed(supervisor::Task::App);
  }
  if constexpr (board::kFeatures.display)
  {
    // The deep-sleep entry also stalls the other core and turns the caches off: the LCD DMA and its bounce-buffer
    // interrupt are stopped first, like before a restart (Z-581).  On a timeout the sleep goes on.
    ui::stop_display(cfg::kRestartDisplayStopMs);
    display::prepare_deep_sleep();
  }

  arm_touch_wake(touch);
  if (wake_interval_s != 0)
  {
    check_sleep_call(esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(wake_interval_s) * 1000000ULL),
                     "esp_sleep_enable_timer_wakeup");
  }
  applog::flush();
  vTaskDelay(pdMS_TO_TICKS(cfg::kSleepLogDrainMs));
  esp_deep_sleep_start();
}

} // namespace deep_sleep
