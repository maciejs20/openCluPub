#pragma once

// openClu's HTTP routes and the route count of the image (Z-927); product part of web/routes.h, internal to web/.
// Each group declares its route count next to its function (k<Group>Routes); a route added to a group changes that
// number in the same change.

#include <ArduinoJson.h>
#include <esp_http_server.h>

#include <cstdint>

#include "app/app_config.h"
#include "bsp/board.h"
#include "web/routes.h"

namespace web
{

void register_status(httpd_handle_t server);   // /api/status, /health/*
constexpr std::uint8_t kStatusRoutes = 3;
void register_config(httpd_handle_t server);   // /api/config*, /api/wifi/scan (only with Wi-Fi)
constexpr std::uint8_t kConfigRoutes = board::kFeatures.wifi ? 6 : 4;
void register_power(httpd_handle_t server);    // /api/power
constexpr std::uint8_t kPowerRoutes = 1;
void register_selftest(httpd_handle_t server); // /api/selftest
constexpr std::uint8_t kSelftestRoutes = 1;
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

// Routes the server registers on this board: every group (also the five login routes of the shared web/auth.h), the
// Grenton, plugin and 1-Wire groups only with the CLU emulation (board::kFeatures.clu), the MQTT group only with it
// and the MQTT plugin, the screen group only with the display feature, the OTA group only on a variant with OTA, the
// TF-Bus module group only in the tfbus image (board::kFeatures.tfbus_slave), the WebSocket
// status push only with its feature (board::kFeatures.ws_push, platform kWsPushRoutes).  The table can drift from the
// code: http_server.cpp compares it with the successful registrations (LOGE).
constexpr bool kCluRoutes = board::kFeatures.clu;
constexpr std::uint8_t kRouteCount =
    kStatusRoutes + kAuthRoutes + kConfigRoutes + kPowerRoutes + kSystemRoutes + kSelftestRoutes + kCoredumpRoutes +
    (board::kVariant.ota ? kOtaRoutes + (board::kFeatures.assets ? kOtaAssetsRoutes : 0) : 0) +
    (kCluRoutes ? kGrentonRoutes + kPluginsRoutes + kOnewireRoutes : 0) +
    (kCluRoutes && board::kFeatures.mqtt ? kMqttRoutes : 0) + (board::kFeatures.display ? kScreenRoutes : 0) +
    kMemoryRoutes + (board::kFeatures.tfbus_slave ? kTfbusRoutes : 0) +
    (board::kFeatures.ws_push ? kWsPushRoutes : 0) + kAssetsRoutes;

} // namespace web
