#pragma once

// Count of the HTTP routes an openClu image registers (src/web/routes_product.h, Z-927, R-3): the route count of
// every group and the board features that gate it, combined with the same conditions as the registration in
// src/web/routes_product.cpp.  http_server.cpp compares the count with the successful registrations at start and
// asserts the URI handler slots at compile time.
//
// Header only, constexpr, no state: any task.

#include <cstdint>

namespace route_count
{

// Routes of each group (web::k<Group>Routes).
struct Groups
{
  std::uint8_t status = 0;
  std::uint8_t auth = 0;
  std::uint8_t config = 0;
  std::uint8_t power = 0;
  std::uint8_t system = 0;
  std::uint8_t selftest = 0;
  std::uint8_t coredump = 0;
  std::uint8_t ota = 0;
  std::uint8_t ota_assets = 0;
  std::uint8_t grenton = 0;
  std::uint8_t plugins = 0;
  std::uint8_t onewire = 0;
  std::uint8_t mqtt = 0;
  std::uint8_t screen = 0;
  std::uint8_t memory = 0;
  std::uint8_t tfbus = 0;
  std::uint8_t gate_alarm = 0;
  std::uint8_t wifi_setup = 0;
  std::uint8_t ws_push = 0;
  std::uint8_t notify = 0;
  std::uint8_t assets = 0;
};

// Board features and variant switches that gate a group.
struct Gates
{
  bool ota = false;         // board::kVariant.ota
  bool assets = false;      // board::kFeatures.assets (with ota)
  bool clu = false;         // board::kFeatures.clu: Grenton and plugin groups
  bool onewire = false;     // board::kFeatures.onewire (with clu)
  bool mqtt = false;        // plugins::kMqttChannels != 0 (with clu)
  bool display = false;     // board::kFeatures.display
  bool tfbus_slave = false; // board::kFeatures.tfbus_slave
  bool gate_alarm = false;  // board::kFeatures.gate_alarm
  bool wifi = false;        // board::kFeatures.wifi
  bool ws_push = false;     // board::kFeatures.ws_push
  bool notify = false;      // board::kFeatures.notify
};

// Routes registered with `g` per group and the gates `on`.
constexpr unsigned total(const Groups &g, const Gates &on)
{
  unsigned n = g.status + g.auth + g.config + g.power + g.system + g.selftest + g.coredump + g.memory + g.assets;
  n += on.ota ? g.ota + (on.assets ? g.ota_assets : 0u) : 0u;
  n += on.clu ? g.grenton + g.plugins : 0u;
  n += on.clu && on.onewire ? g.onewire : 0u;
  n += on.clu && on.mqtt ? g.mqtt : 0u;
  n += on.display ? g.screen : 0u;
  n += on.tfbus_slave ? g.tfbus : 0u;
  n += on.gate_alarm ? g.gate_alarm : 0u;
  n += on.wifi ? g.wifi_setup : 0u;
  n += on.ws_push ? g.ws_push : 0u;
  n += on.notify ? g.notify : 0u;
  return n;
}

} // namespace route_count
