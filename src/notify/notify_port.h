#pragma once

// The MQTT owner side of the fault notifier (platform/docs/contract.md §31): the port over the MQTT plugin client and
// the pass the session users (mqtt_plugin.cpp, mqtt_gate.cpp, notify_link.cpp in the tfbus image) call every loop.
// Thin header (declarations only, scripts/build/features.py entry "notify"): the definition in notify_port.cpp exists
// only with board::kFeatures.notify, so every call sits under `if constexpr`.

namespace notify_port
{

// One notifier pass of the MQTT owner task (cluio), every loop, with or without a broker session: takes a waiting
// answer (notify::on_answer), keeps the answer subscription in step after a connect or a settings change (QoS 1, before
// any notifier message), then notify::pass(). `mqtt_enabled` = the session user runs an enabled broker. Session owner
// task (plugins/mqtt/mqtt_owner.h: cluio, or mqttio in the tfbus image).
void pass(bool mqtt_enabled);

} // namespace notify_port
