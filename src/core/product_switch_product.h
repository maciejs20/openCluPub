#pragma once

// Product data of the cross-product switch (platform/docs/contract.md section 19, op. 2026-11-02): this product's id
// and every NVS namespace and LittleFS path of the other products (espCluBridge, the garage e-paper display), erased
// by platform/src/core/product_switch at the first boot after an OTA from one of them.  openClu's own namespaces and
// paths are listed in the other products' headers.  Constants only, any task.

#include "product_switch_decide.h"

namespace product_switch
{

// Id of this product, stored by the shared code in its NVS namespace; stable forever.  "panel" is a stable internal
// id from before the openClu rename (Z-934, op. 2026-11-06, D4); never shown to users; never renamed.
inline constexpr const char *kOwnId = "panel";

// NVS namespaces of espCluBridge (its own settings, HomeKit pairing data and its Wi-Fi and OTA records).
inline constexpr const char *kBridgeNamespaces[] = {"ecb_auth", "ecb_clu", "ecb_hk", "ecb_sec", "ecb_boot", "HAP",
                                                    "SRP",      "CHAR",    "WIFI",   "OTA",     "POINT"};
// LittleFS paths of espCluBridge, removed recursively.
inline constexpr const char *kBridgePaths[] = {"/cfg"};

// NVS namespaces of the garage e-paper display (its settings, admin password and boot marker).
inline constexpr const char *kGarageNamespaces[] = {"gd_cfg", "gd_auth", "gd_boot"};
// LittleFS paths of the garage display, removed recursively.
inline constexpr const char *kGaragePaths[] = {"/gd"};

// Every other product whose data a switch from it erases.
inline constexpr Product kOthers[] = {{"espclubridge", kBridgeNamespaces, kBridgePaths},
                                     {"garage_display", kGarageNamespaces, kGaragePaths}};

} // namespace product_switch
