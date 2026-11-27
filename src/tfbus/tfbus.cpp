// The TF-Bus module of the tfbus firmware class (tfbus.h): the receive-only hold of the board's TF-Bus transceiver
// (the first step of the module, spec R-L6), the restart on a change of the TF-Bus settings, the start of the
// tfbus task (task.cpp) with the settings taken at start and the app-loop step of the flash copy store.  The pins
// come from the board spec (board::kSpec.tfbus).

#include "tfbus/tfbus.h"

#include <esp_err.h>

#include <atomic>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/config_store.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "diag/tfbus_rx/tfbus_hold.h"
#include "tfbus/internal.h"
#include "tfbus/store/copy_store.h"

namespace tfbus
{

namespace
{

constexpr const char *kTag = "tfbus";
// A change of the SmartPanel sensor values waits for the tfbus task (the listener sets it, the task takes it; SRAM).
std::atomic<bool> s_sensor_change{false};
// TF-Bus facts of the board (UART, TX, RX, DE).
constexpr const board_model::TfbusSpec &kBus = board::kSpec.tfbus;
static_assert(kBus.tx != board_model::kNoTfbusPin && kBus.rx != board_model::kNoTfbusPin,
              "a tfbus image needs the TF-Bus TX and RX pins (validate_board rule 26)");

// The receive-only hold of the board's TF-Bus lines (espPlatform diag::tfbus_rx::hold_receive(); a transceiver with
// automatic direction has no DE).  ESP_OK or the first failed call.
esp_err_t hold_line()
{
  return diag::tfbus_rx::hold_receive(diag::tfbus_rx::Pins{kBus.uart, kBus.rx, kBus.de, kBus.tx});
}

// Settings listener (runs in the task that saved the settings): the module type, its serial number and the line rate
// are taken at start, so a change of the TF-Bus group restarts openClu after the answer; a change of the sensor
// values is posted to the tfbus task, which applies it live (only atomics are set).
void on_config(uint32_t changed)
{
  if ((changed & config_store::kChangedTfbus) != 0)
  {
    supervisor::restart_later(supervisor::RestartReason::Settings, cfg::kRestartDelayAfterResponseMs);
  }
  if ((changed & config_store::kChangedTfbusSensors) != 0)
  {
    s_sensor_change.store(true);
  }
}

// The start parameters from the settings (a copy in PSRAM, not on the setup() stack); false without memory.
bool read_params(internal::Params &p)
{
  psram::Array<settings::Settings> s = psram::make_array<settings::Settings>(1);
  if (!s)
  {
    return false;
  }
  config_store::get_into(s[0]);
  p.module = s[0].tfbus_module;
  p.serial = s[0].tfbus_sn;
  p.baud = s[0].tfbus_baud;
  p.temp_c = s[0].tfbus_temp_c;
  p.light = s[0].tfbus_light;
  return true;
}

// Logs the line state of the hold: DE held low, or automatic direction.
void log_line()
{
  if constexpr (kBus.de != board_model::kNoTfbusPin)
  {
    LOGI(kTag, "UART%u TX %u RX %u: receive only, DE GPIO%u held low", static_cast<unsigned>(kBus.uart),
         static_cast<unsigned>(kBus.tx), static_cast<unsigned>(kBus.rx), static_cast<unsigned>(kBus.de));
  }
  else
  {
    LOGI(kTag, "UART%u TX %u RX %u: receive only, automatic direction", static_cast<unsigned>(kBus.uart),
         static_cast<unsigned>(kBus.tx), static_cast<unsigned>(kBus.rx));
  }
}

} // namespace

namespace internal
{

// One change at most per call.
bool take_sensor_change()
{
  return s_sensor_change.exchange(false);
}

} // namespace internal

// The store's write step, only where the SmartPanel model exists.
void store_step()
{
  if constexpr (internal::kModels.smartpanel)
  {
    supervisor::mark(supervisor::Task::App, supervisor::Stage::TfbusStore);
    store::write_step();
  }
}

// The hold without logging (the result is checked again, with a log, by start()).
void hold_line_early()
{
  (void)hold_line();
}

// The settings listener, the hold again with its log, then the tfbus task.  A failed hold starts no task: the line
// state is unknown, so the module stays off; the crash escalation can leave the task out too.  Every early return is
// logged and recorded for /api/status and /health/ready (Z-864, audit A6-02).
void start()
{
  if (!config_store::add_listener(on_config))
  {
    LOGE(kTag, "settings listener not registered: a TF-Bus settings change needs a manual restart");
    config_store::note_listener_missing(kTag);
  }
  const esp_err_t err = hold_line();
  if (err != ESP_OK)
  {
    LOGE(kTag, "TF-Bus line not held receive-only: %s", esp_err_to_name(err));
    internal::note_start_error(status::StartError::HoldFailed);
    return;
  }
  log_line();
  // Repeated crashes of the tfbus task leave the module out (crash escalation, the Grenton subsystem): the line
  // stays held receive-only and the web stays up.
  if (supervisor::disabled(supervisor::Subsystem::Grenton))
  {
    LOGW(kTag, "crash escalation: tfbus task not started");
    internal::note_start_error(status::StartError::Disabled);
    return;
  }
  internal::Params params;
  if (!read_params(params))
  {
    LOGE(kTag, "settings copy alloc failed: tfbus task not started");
    internal::note_start_error(status::StartError::NoMemory);
    return;
  }
  if (!internal::task_start(params))
  {
    LOGE(kTag, "tfbus task not started");
    internal::note_start_error(status::StartError::TaskFailed);
  }
}

} // namespace tfbus
