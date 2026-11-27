#pragma once

// The notifier link of an image without the CLU emulation (the tfbus image, operator 2026-11-25, Q3): a broker
// session (mqtt_session.cpp) without channels or gateway, run by its own mqttio task (cfg::kTaskMqttIo), used only by
// the fault notifier (notify_port pass).  Thin header (declarations only, scripts/build/features.py entry
// "notify_link"): the definitions exist only where cfg::kTaskMqttIoBuilt is true, so every call sits under
// `if constexpr (cfg::kTaskMqttIoBuilt)`.  plugins::mqtt_status() (plugins.h) is defined there too.

#include <ArduinoJson.h>

namespace plugins::notify_link
{

// Creates the mqttio task (cfg::kTaskMqttIo); a failure is logged.  App setup, once, after notify_glue::start().
void start();

// The "mqtt" section of /api/status in this image: the broker session fields of plugins::mqtt_status() (docs/api.md,
// no channel, mirror or temperature fields).  httpd task.
void fill_status(JsonObject out);

} // namespace plugins::notify_link
