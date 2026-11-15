#pragma once

// The panel's part of the WebSocket status push of espPlatform (platform/src/web/ws_push.h, contract section 16;
// operator 2026-11-02): the push exists on every board of class full and tfbus (board feature ws_push) and never in a
// lite image, which leaves platform/src/web/ws_push.cpp out (scripts/build/features.py).  The constants are the
// cfg:: values of app_config.h; the panel has no setting for the push, so its run-time switch is always on.  The
// pushed document is the one of GET /api/status (web::ws_push_status() in api_status.cpp).
//
// Threads: compile-time constants; ws_push_enabled() runs in the httpd task.

#include "app/app_config.h"
#include "bsp/board.h"
#include "web/ws_push_config.h"

namespace web
{

inline constexpr WsPushConfig kWsPush{board::kFeatures.ws_push, cfg::kWsPushIntervalMs, cfg::kWsMaxClients,
                                      cfg::kStatusCacheBytes,    cfg::kWsPingMs,          cfg::kWsClientTimeoutMs};

// Run-time switch of the push: always on (no panel setting, operator 2026-11-02).
inline bool ws_push_enabled()
{
  return true;
}

} // namespace web
