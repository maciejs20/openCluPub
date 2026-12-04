#pragma once

// openClu's HTTP routes and the route count of the image (Z-927); product part of web/routes.h, internal to web/.
// Each group declares its route count next to its function (k<Group>Routes); a route added to a group changes that
// number in the same change.

#include <ArduinoJson.h>
#include <esp_http_server.h>

#include <cstdint>

#include "app/app_config.h"
#include "bsp/board.h"
#include "plugins/plugins.h"
#include "route_count.h"
#include "web/routes.h"
#include "web/wifi_setup.h"

namespace web
{

void register_status(httpd_handle_t server);   // /api/status, /health/*, /api/faults/catalog
constexpr std::uint8_t kStatusRoutes = 4;
void register_config(httpd_handle_t server);   // /api/config*, /api/wifi/scan (only with Wi-Fi)
constexpr std::uint8_t kConfigRoutes = board::kFeatures.wifi ? 6 : 4;
void register_power(httpd_handle_t server);    // /api/power
constexpr std::uint8_t kPowerRoutes = 1;
void register_selftest(httpd_handle_t server); // /api/selftest, /api/hwtest (POST, GET)
constexpr std::uint8_t kSelftestRoutes = 3;
// /api/ota/assets, on a variant with OTA and a board with board::kFeatures.assets (defined in ota_assets.cpp, built
// only with that feature).
void register_ota_assets(httpd_handle_t server);
constexpr std::uint8_t kOtaAssetsRoutes = 1;
void register_grenton(httpd_handle_t server);  // /api/clu/devices, ports, restart, forget, storage/release
constexpr std::uint8_t kGrentonRoutes = 6;
void register_plugins(httpd_handle_t server);  // /api/board/*, /api/plugins, /api/plugins/config, /api/plugins/state
constexpr std::uint8_t kPluginsRoutes = 9;
void register_mqtt(httpd_handle_t server);     // /api/plugins/mqtt/listen; /api/plugins/mqtt/ca only with mqtt_tls
constexpr std::uint8_t kMqttRoutes = 1 + (board::kFeatures.mqtt_tls ? 1 : 0);
void register_onewire(httpd_handle_t server);  // /api/plugins/onewire/scan (web/api_onewire.h)
constexpr std::uint8_t kOnewireRoutes = 5;
void register_screen(httpd_handle_t server);   // /api/screen, /api/screen/wake, /api/screen/touch
constexpr std::uint8_t kScreenRoutes = 3;
void register_tfbus(httpd_handle_t server);    // /api/tfbus (GET), /api/tfbus/reset_guard (POST) – tfbus image only
constexpr std::uint8_t kTfbusRoutes = 2;
void register_gate_alarm(httpd_handle_t server); // /api/gate-alarm, /forget, /hub – gatealarm image only
constexpr std::uint8_t kGateAlarmRoutes = 3;

// Routes the server registers on this board (lib/core/core_route_count, the same conditions as register_all_routes):
// every group (also the five login routes of the shared web/auth.h), the Grenton and plugin groups only with the CLU
// emulation (board::kFeatures.clu), the 1-Wire group only with it and the 1-Wire plugin, the MQTT group only with it
// and the MQTT plugin, the screen group only with the display feature, the OTA group only on a variant with OTA, the
// TF-Bus module group only in the tfbus image (board::kFeatures.tfbus_slave), the GATE ALARM group only in the
// gatealarm image (board::kFeatures.gate_alarm), the WebSocket status push only with its feature
// (board::kFeatures.ws_push, platform kWsPushRoutes), the Wi-Fi setup wizard only with Wi-Fi (platform
// kWifiSetupRoutes), the fault notifier only with its feature (platform kNotifyRoutes).  The table can drift from the
// code: http_server.cpp compares it with the successful registrations (LOGE).
constexpr route_count::Groups kRouteGroups{.status = kStatusRoutes,
                                            .auth = kAuthRoutes,
                                            .config = kConfigRoutes,
                                            .power = kPowerRoutes,
                                            .system = kSystemRoutes,
                                            .selftest = kSelftestRoutes,
                                            .coredump = kCoredumpRoutes,
                                            .ota = kOtaRoutes,
                                            .ota_assets = kOtaAssetsRoutes,
                                            .grenton = kGrentonRoutes,
                                            .plugins = kPluginsRoutes,
                                            .onewire = kOnewireRoutes,
                                            .mqtt = kMqttRoutes,
                                            .screen = kScreenRoutes,
                                            .memory = kMemoryRoutes,
                                            .tfbus = kTfbusRoutes,
                                            .gate_alarm = kGateAlarmRoutes,
                                            .wifi_setup = kWifiSetupRoutes,
                                            .ws_push = kWsPushRoutes,
                                            .notify = kNotifyRoutes,
                                            .assets = kAssetsRoutes};
constexpr route_count::Gates kRouteGates{.ota = board::kVariant.ota,
                                         .assets = board::kFeatures.assets,
                                         .clu = board::kFeatures.clu,
                                         .onewire = board::kFeatures.onewire,
                                         .mqtt = plugins::kMqttChannels,
                                         .display = board::kFeatures.display,
                                         .tfbus_slave = board::kFeatures.tfbus_slave,
                                         .gate_alarm = board::kFeatures.gate_alarm,
                                         .wifi = board::kFeatures.wifi,
                                         .ws_push = board::kFeatures.ws_push,
                                         .notify = board::kFeatures.notify};
constexpr std::uint8_t kRouteCount = static_cast<std::uint8_t>(route_count::total(kRouteGroups, kRouteGates));
static_assert(route_count::total(kRouteGroups, kRouteGates) <= 0xFFu, "kRouteCount fits its uint8_t");
// cfg::kHttpMaxUriHandlers reserves 4 slots for the notifier (app_config.h cannot include this header).
static_assert(!board::kFeatures.notify || kNotifyRoutes == 4, "cfg::kHttpMaxUriHandlers counts 4 notifier routes");

} // namespace web
