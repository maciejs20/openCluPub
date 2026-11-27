#pragma once

// The supervised task that owns the MQTT broker session and its watchdog stages: cluio in an image with the CLU
// emulation (the MQTT plugin or the alarm gateway), mqttio in an image without it (the tfbus image, whose session
// serves only the fault notifier, operator 2026-11-25).  The session code (mqtt_session.cpp) and the notifier pass
// (notify/notify_port.cpp) mark and feed through these, never a fixed task.  Constants only: any task.

#include "app/app_config.h"
#include "core/supervisor.h"

namespace plugins::mqtt_owner
{

// The task that runs the session.
inline constexpr supervisor::Task kTask = cfg::kTaskMqttIoBuilt ? supervisor::Task::MqttIo : supervisor::Task::CluIo;
// Stage of one session step.
inline constexpr supervisor::Stage kStep =
    cfg::kTaskMqttIoBuilt ? supervisor::Stage::MqttIo : supervisor::Stage::CluIoMqtt;
// Stage of a client start or stop (may wait for the client lock, Z-574); the mqttio task has one stage for both.
inline constexpr supervisor::Stage kClient =
    cfg::kTaskMqttIoBuilt ? supervisor::Stage::MqttIo : supervisor::Stage::CluIoMqttClient;

} // namespace plugins::mqtt_owner
