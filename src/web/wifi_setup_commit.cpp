// openClu's store of the Wi-Fi setup wizard (espPlatform 0.31.0, contract section 26): overrides the weak default of
// platform/src/web/wifi_setup_commit.cpp with the settings store.  httpd task.

#include "web/wifi_setup.h"

#include "core/config_store.h"

namespace web
{

// See web/wifi_setup.h: the network with openClu's DHCP mode, without listeners (config_store::store_wifi_setup).
bool wifi_setup_commit(const char *ssid, const char *pass)
{
  return config_store::store_wifi_setup(ssid, pass);
}

} // namespace web
