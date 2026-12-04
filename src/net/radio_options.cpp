// Run-time radio options of openClu (radio_options.h): the settings listener raises a flag, the app loop reads the two
// settings without a Settings copy (config_store::flag()) and calls the platform switches.  Roaming and 802.11r
// follow wifi_roaming together, so 802.11r is used only while the station roams; light sleep follows light_sleep and
// a refusal is kept for the status.

#include "net/radio_options.h"

#include <atomic>
#include <cstdint>

#include "core/config_store.h"
#include "core/cpu_clock.h"
#include "core/log.h"
#include "net/net.h"
#include "radio_plan.h"

namespace radio_options
{

namespace
{

constexpr const char *kTag = "radio";

// Set by the listener (saving task) and by init(), cleared by tick() (app task); starts set so the first tick applies
// the stored values.
std::atomic<bool> s_dirty{true};
// Written by tick() (app task), read by the status (httpd task).
std::atomic<bool> s_light_sleep_refused{false};

// Settings listener: only raises the flag for the next tick() (CLAUDE.md §8).
void on_config_changed(uint32_t changed)
{
  if ((changed & config_store::kChangedRadio) != 0)
  {
    s_dirty.store(true);
  }
}

// Roaming and 802.11r from wifi_roaming; the decision (802.11r only when the platform accepted roaming) is
// power_radio::plan_roaming().  App task.
void apply_roaming()
{
  const bool on = config_store::flag(&settings::Settings::wifi_roaming);
  const power_radio::RoamingPlan plan = power_radio::plan_roaming(on, net::set_roaming(on));
  net::set_fast_transition(plan.fast_transition);
  if (plan.note == power_radio::RoamingNote::Refused)
  {
    LOGW(kTag, "roaming refused by the platform");
  }
  else
  {
    LOGI(kTag, "roaming %s", plan.note == power_radio::RoamingNote::On ? "on (802.11r where offered)" : "off");
  }
}

// Light sleep from light_sleep when it differs from the platform state; a refusal is kept for the status
// (power_radio::light_sleep_needs_switch(), light_sleep_refused()).  App task.
void apply_light_sleep()
{
  const bool on = config_store::flag(&settings::Settings::light_sleep);
  const bool switched = power_radio::light_sleep_needs_switch(on, cpu_clock::light_sleep());
  // cpu_clock logs the refusal itself.
  const bool ok = switched ? cpu_clock::set_light_sleep(on) : true;
  s_light_sleep_refused.store(power_radio::light_sleep_refused(on, switched, ok));
}

} // namespace

// See radio_options.h.
void init()
{
  if (!config_store::add_listener(on_config_changed))
  {
    // Fault sys.listenerMissing: roaming and light sleep changes apply only after a restart.
    config_store::note_listener_missing(kTag);
  }
}

// See radio_options.h.
void tick()
{
  if (!s_dirty.exchange(false))
  {
    return;
  }
  if constexpr (config_store::kFields.wifi_roaming)
  {
    apply_roaming();
  }
  if constexpr (config_store::kFields.light_sleep)
  {
    apply_light_sleep();
  }
}

// See radio_options.h.
bool light_sleep_refused()
{
  return s_light_sleep_refused.load();
}

} // namespace radio_options
