// openClu's order of the HTTP route registration (web/routes.h, Z-927), called once from the httpd start.  The order is
// the registration order /api/memory reports routes in, so a change here shows in that reply.

#include "web/auth.h"
#include "web/routes.h"
#include "web/wifi_setup.h"

namespace web
{

// Order matters: the exact API paths before the "/*" pattern.  Registers on `server` every route of this image.
void register_all_routes(httpd_handle_t server)
{
  register_status(server);
  // The shared login routes (platform web/auth.h, contract section 4.1, Z-915).
  register_auth(server);
  register_config(server);
  register_power(server);
  register_system(server);
  register_selftest(server);
  register_coredump(server);
  // OTA only on a variant with OTA slots (no route, no handler reachable otherwise); the assets upload only with the
  // assets feature (rule G3).
  if constexpr (board::kVariant.ota)
  {
    register_ota(server);
    if constexpr (board::kFeatures.assets)
    {
      register_ota_assets(server);
    }
  }
  // The Grenton and plugin routes only with the CLU emulation (their files are not built otherwise, G3); MQTT and
  // 1-Wire only with their plugins.
  if constexpr (board::kFeatures.clu)
  {
    register_grenton(server);
    register_plugins(server);
  }
  if constexpr (board::kFeatures.clu && board::kFeatures.onewire)
  {
    register_onewire(server);
  }
  if constexpr (board::kFeatures.clu && plugins::kMqttChannels)
  {
    register_mqtt(server);
  }
  // Screen routes only on a board with a display (rule G3: no link reference to api_screen.cpp otherwise).
  if constexpr (board::kFeatures.display)
  {
    register_screen(server);
  }
  register_memory(server);
  // The Wi-Fi setup wizard on the configuration AP (espPlatform 0.31.0, contract section 26) only on a board with
  // Wi-Fi (op. 2026-11-21: on, as espCluBridge).
  if constexpr (board::kFeatures.wifi)
  {
    register_wifi_setup(server);
  }
  // The TF-Bus module routes only in the tfbus image (api_tfbus.cpp is not built elsewhere).
  if constexpr (board::kFeatures.tfbus_slave)
  {
    register_tfbus(server);
  }
  // The GATE ALARM routes only in the gatealarm image (api_gate_alarm.cpp is not built elsewhere).
  if constexpr (board::kFeatures.gate_alarm)
  {
    register_gate_alarm(server);
  }
  // The WebSocket status push (platform contract section 16) before the page files, whose "/*" would take /api/ws.
  if constexpr (board::kFeatures.ws_push)
  {
    register_ws_push(server);
  }
  // The fault notifier (platform contract section 31) only with its feature (api_notify.cpp is not built elsewhere).
  if constexpr (board::kFeatures.notify)
  {
    register_notify(server);
  }
  register_assets(server);
}

} // namespace web
