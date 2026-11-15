// Port mirror and kc868-compatible temperatures of the MQTT plugin (mqtt_mirror.h, docs/clu-plugins.md 12.7).
//
// Each step publishes what is left of the loop's send budget (cfg::kMqttSendPerLoop messages within
// cfg::kMqttSendLoopMs, shared with the output channels): first the running temperature round (the sensors of the
// 1-Wire plugin view on <prefix>/temp/<rom>, retained), then the mirrored ports on <prefix>/in|out/<port> from a
// cursor that continues where the last step stopped, so a connect or a Lua load spreads the whole list over loops and
// a refused message is offered again in the next loop.  One prefix for everything (operator 2026-10-19).  Decisions,
// names and topics come from lib/plugins/mqtt_model mirror.h.
//
// Thread safety: s_state belongs to the cluio task; the counts for /api/status are std::atomic copies.

#include "plugins/mqtt/mqtt_mirror.h"

#include <Arduino.h>

#include <atomic>
#include <cstring>
#include <new>

#include "app/app_config.h"
#include "core/config_store.h"
#include "core/log.h"
#include "core/psram.h"
#include "mirror.h"
#include "module_voltage.h"
#include "mqtt_runtime.h"
#include "plugins/mqtt/mqtt_client.h"
#include "plugins/plugins.h"

namespace plugins::mqtt_mirror
{
namespace
{

namespace devices = grenton::devices;
using mqtt_model::MirrorKind;
using mqtt_model::MirrorSlot;

constexpr const char *kTag = "mqtt";
// Payload buffer: the longest mirror payload ("-21474836.48") and {"temp":-3276.8} fit.
constexpr std::size_t kPayloadMax = 24;
// The longest prefix with "/out/" and the longest port name, and with "/temp/" and a ROM, fit a topic buffer.
static_assert(settings::kMqttPrefixMax + 5 + mqtt_model::kMirrorNameMax <= cfg::kMqttTopicMax, "mirror topic");
static_assert(settings::kMqttPrefixMax + 6 + 16 <= cfg::kMqttTopicMax, "temperature topic");

// Mirror and temperature state (cluio task).
struct State
{
  mqtt_model::MirrorSwitches sw;
  bool temps_on = false;
  uint32_t period_s = 0;
  MirrorSlot *slots = nullptr;   // one per mirrored port (PSRAM), nullptr while both switches are off
  uint16_t slot_count = 0;
  uint32_t layout = 0;           // mirror_layout of the snapshot the slots belong to
  bool layout_set = false;
  bool no_memory_logged = false; // the failed slot allocation was logged; cleared by the next success
  uint8_t cur_m = 0;             // mirror cursor: module, port and slot index of the next port to look at
  uint8_t cur_p = 0;
  uint16_t cur_slot = 0;
  mqtt_model::TempsTimer timer;
  bool round = false;            // a temperature round is running
  uint16_t temps_cursor = 0;     // next sensor index of the 1-Wire view
  uint16_t temps_valid = 0;      // valid sensors published in the running round
};

// Allocated (PSRAM first) by the first configure() of a running plugin, freed by release() (operator 2026-10-13:
// plugin state only while the plugin is on).
State *s_state = nullptr;
std::atomic<uint16_t> s_ports{0};
std::atomic<uint16_t> s_temps{0};
std::atomic<uint16_t> s_period{0};
std::atomic<bool> s_no_memory{false};

// Frees the slots and forgets their layout.
void free_slots()
{
  psram::release(s_state->slots);
  s_state->slots = nullptr;
  s_state->slot_count = 0;
  s_state->layout_set = false;
  s_state->cur_m = 0;
  s_state->cur_p = 0;
  s_state->cur_slot = 0;
  s_ports.store(0, std::memory_order_relaxed);
}

// Brings the slots in line with the snapshot copy and the switches: rebuilt (all unsent) when the layout changed,
// freed while both switches are off.  Returns false without slots (off, or no memory: logged once, dashboard).
bool ensure_slots(const grenton::PortOutputsSnapshot &snap)
{
  if (!s_state->sw.outputs && !s_state->sw.inputs)
  {
    free_slots();
    s_no_memory.store(false, std::memory_order_relaxed);
    return false;
  }
  const uint32_t layout = mqtt_model::mirror_layout(snap.modules, snap.count, s_state->sw);
  if (s_state->layout_set && layout == s_state->layout)
  {
    return s_state->slots != nullptr || s_state->slot_count == 0;
  }
  free_slots();
  const std::size_t n = mqtt_model::mirror_count(snap.modules, snap.count, s_state->sw);
  if (n != 0)
  {
    s_state->slots = static_cast<MirrorSlot *>(psram::allocate(n * sizeof(MirrorSlot), "mqtt mirror", kTag));
    if (s_state->slots == nullptr)
    {
      s_no_memory.store(true, std::memory_order_relaxed);
      if (!s_state->no_memory_logged)
      {
        LOGE(kTag, "mirror: no memory for %u ports", static_cast<unsigned>(n));
        s_state->no_memory_logged = true;
      }
      return false;
    }
    for (std::size_t i = 0; i < n; ++i)
    {
      new (&s_state->slots[i]) MirrorSlot{};
    }
  }
  s_state->no_memory_logged = false;
  s_no_memory.store(false, std::memory_order_relaxed);
  s_state->slot_count = static_cast<uint16_t>(n);
  s_state->layout = layout;
  s_state->layout_set = true;
  s_ports.store(s_state->slot_count, std::memory_order_relaxed);
  return true;
}

// Moves the mirror cursor to the next port (wrapping to the first module and slot 0).
void advance(const grenton::PortOutputsSnapshot &snap, bool mirrored)
{
  if (mirrored)
  {
    ++s_state->cur_slot;
  }
  if (++s_state->cur_p >= snap.modules[s_state->cur_m].port_count)
  {
    s_state->cur_p = 0;
    if (++s_state->cur_m >= snap.count)
    {
      s_state->cur_m = 0;
      s_state->cur_slot = 0;
    }
  }
}

// Offers port `p` of module `m` of `snap` with its slot: handled (sent, unchanged, no value, owned) = true; false =
// the client refused the message (the port stays the next one).  A publish uses one message of `budget`.  Counts
// into `r`.
bool offer_port(const grenton::PortOutputsSnapshot &snap, uint8_t m, uint8_t p, MirrorKind kind, MirrorSlot &slot,
                const char *prefix, OwnedFn owned, mqtt_model::SendBudget &budget, StepResult &r)
{
  const devices::OutputModule &mod = snap.modules[m];
  int32_t scaled = 0;
  if (!mqtt_model::mirror_value(mod, p, kind, grenton::proto::kModuleSupplyVoltage, scaled) ||
      !mqtt_model::mirror_due(slot, scaled, false))
  {
    return true;
  }
  char name[mqtt_model::kMirrorNameMax + 1];
  char topic[cfg::kMqttTopicMax + 1];
  char payload[kPayloadMax];
  if (!mqtt_model::mirror_port_name(snap.modules, snap.count, m, p, name, sizeof name) ||
      !mqtt_model::mirror_topic(topic, sizeof topic, prefix, mqtt_model::mirror_output(mod, p), name) ||
      !mqtt_model::mirror_payload(kind, scaled, payload, sizeof payload))
  {
    return true;
  }
  // The output channel on the same topic publishes this port; the mirror marks it handled (no second message).
  if (!mqtt_model::mirror_due(slot, scaled, owned != nullptr && owned(mod.sn, p, topic)))
  {
    mqtt_model::mirror_sent(slot, scaled);
    return true;
  }
  // QoS 0, never retained (operator 2026-10-14).
  mqtt_model::send_used(budget);
  if (!mqtt::publish(topic, payload, mqtt_model::kQos, false))
  {
    ++r.failed;
    return false;
  }
  mqtt_model::mirror_sent(slot, scaled);
  ++r.sent;
  return true;
}

// Walks the mirrored ports from the cursor, at most once round the list, while `budget` allows another message
// (count and time) and until the client refused one.
void mirror_pass(const grenton::PortOutputsSnapshot &snap, const char *prefix, OwnedFn owned,
                 mqtt_model::SendBudget &budget, StepResult &r)
{
  if (snap.count == 0 || !ensure_slots(snap) || s_state->slot_count == 0)
  {
    return;
  }
  if (s_state->cur_m >= snap.count)
  {
    s_state->cur_m = 0;
    s_state->cur_p = 0;
    s_state->cur_slot = 0;
  }
  std::size_t total = 0;
  for (uint8_t m = 0; m < snap.count; ++m)
  {
    total += snap.modules[m].port_count;
  }
  for (std::size_t visited = 0; visited < total && mqtt_model::send_allowed(budget, millis()); ++visited)
  {
    const devices::OutputModule &mod = snap.modules[s_state->cur_m];
    const MirrorKind kind =
        s_state->cur_p < mod.port_count ? mqtt_model::mirror_kind(mod, s_state->cur_p, s_state->sw) : MirrorKind::None;
    const bool mirrored = kind != MirrorKind::None && s_state->cur_slot < s_state->slot_count;
    if (mirrored &&
        !offer_port(snap, s_state->cur_m, s_state->cur_p, kind, s_state->slots[s_state->cur_slot], prefix, owned,
                    budget, r))
    {
      return;
    }
    advance(snap, mirrored);
  }
}

// Publishes sensor `index` of the 1-Wire view on <prefix>/temp/<rom> when it is valid, using one message of `budget`.
// false = the view was busy or the client refused the message (the sensor is offered again in the next loop).
bool offer_sensor(uint16_t index, const char *prefix, mqtt_model::SendBudget &budget, StepResult &r)
{
  OneWireSensorView v;
  if (!onewire_sensor_at(index, v))
  {
    return false;
  }
  if (!mqtt_model::temps_sensor_valid(v.has_value, v.present, v.lost))
  {
    return true;
  }
  char topic[cfg::kMqttTopicMax + 1];
  char payload[kPayloadMax];
  if (!mqtt_model::temps_topic(topic, sizeof topic, prefix, v.rom) ||
      !mqtt_model::temps_payload(v.tenths, payload, sizeof payload))
  {
    return true;
  }
  // QoS 0, retained, as kc868-v3 (mqtt_manager.cpp:707).
  mqtt_model::send_used(budget);
  if (!mqtt::publish(topic, payload, mqtt_model::kQos, true))
  {
    ++r.failed;
    return false;
  }
  ++r.sent;
  ++s_state->temps_valid;
  return true;
}

// Starts a round when due and publishes its sensors under `prefix` while `budget` allows; the count of the finished
// round goes to the status.
void temps_pass(uint32_t now_ms, const char *prefix, mqtt_model::SendBudget &budget, StepResult &r)
{
  if (!s_state->round && mqtt_model::temps_round_due(s_state->timer, now_ms, s_state->period_s))
  {
    mqtt_model::temps_round_started(s_state->timer, now_ms);
    s_state->round = true;
    s_state->temps_cursor = 0;
    s_state->temps_valid = 0;
  }
  if (!s_state->round)
  {
    return;
  }
  const std::size_t n = onewire_sensor_count();
  while (s_state->temps_cursor < n && mqtt_model::send_allowed(budget, millis()))
  {
    if (!offer_sensor(s_state->temps_cursor, prefix, budget, r))
    {
      return;
    }
    ++s_state->temps_cursor;
  }
  if (s_state->temps_cursor >= n)
  {
    s_state->round = false;
    s_temps.store(s_state->temps_valid, std::memory_order_relaxed);
  }
}

} // namespace

// Copies the four fields; a change of the switches rebuilds the slots in the next step (layout), a period change
// applies to the next round.  Logged here (called only on a settings change).
void configure(const settings::Settings &s)
{
  if (s_state == nullptr)
  {
    void *mem = psram::allocate(sizeof(State), "mqtt mirror state", kTag);
    if (mem == nullptr)
    {
      s_no_memory.store(s.mqtt_mirror_outputs || s.mqtt_mirror_inputs, std::memory_order_relaxed);
      LOGE(kTag, "mirror: no memory for its state");
      return;
    }
    s_state = new (mem) State{};
  }
  s_state->sw.outputs = s.mqtt_mirror_outputs;
  s_state->sw.inputs = s.mqtt_mirror_inputs;
  if (s_state->temps_on != s.mqtt_temps_enabled)
  {
    s_state->round = false;
    s_state->timer = mqtt_model::TempsTimer{};
  }
  s_state->temps_on = s.mqtt_temps_enabled;
  s_state->period_s = s.mqtt_temps_period_s;
  s_period.store(s_state->temps_on ? static_cast<uint16_t>(s_state->period_s) : 0, std::memory_order_relaxed);
  if (!s_state->temps_on)
  {
    s_temps.store(0, std::memory_order_relaxed);
  }
  LOGI(kTag, "mirror: outputs %s, inputs %s; temperatures %s", s_state->sw.outputs ? "on" : "off",
       s_state->sw.inputs ? "on" : "off", s_state->temps_on ? "on" : "off");
}

// The input switch.
bool wants_inputs()
{
  return s_state != nullptr && s_state->sw.inputs;
}

// All ports unsent; the next temperature check starts a round.
void on_connected()
{
  if (s_state == nullptr)
  {
    return;
  }
  mqtt_model::mirror_reset(s_state->slots, s_state->slot_count);
  mqtt_model::temps_connected(s_state->timer);
  s_state->round = false;
}

// All ports unsent.
void on_lua_loaded()
{
  if (s_state == nullptr)
  {
    return;
  }
  mqtt_model::mirror_reset(s_state->slots, s_state->slot_count);
}

// Temperatures first (a round is short), then the mirror with what is left of the budget.
StepResult step(const grenton::PortOutputsSnapshot *snap, const char *prefix, bool connected, bool lua_loaded,
                uint32_t now_ms, OwnedFn owned, mqtt_model::SendBudget &budget)
{
  StepResult r;
  if (s_state == nullptr)
  {
    return r;
  }
  if (connected && s_state->temps_on)
  {
    temps_pass(now_ms, prefix, budget, r);
  }
  // The slots follow the list and the switches also while disconnected (the status counts the mirrored ports).
  if (snap != nullptr)
  {
    ensure_slots(*snap);
  }
  if (connected && lua_loaded && snap != nullptr && r.failed == 0)
  {
    mirror_pass(*snap, prefix, owned, budget, r);
  }
  return r;
}

// Frees the slots and the state and clears the counts.
void release()
{
  if (s_state != nullptr)
  {
    free_slots();
    s_state->~State();
    psram::release(s_state);
    s_state = nullptr;
  }
  s_temps.store(0, std::memory_order_relaxed);
  s_period.store(0, std::memory_order_relaxed);
  s_no_memory.store(false, std::memory_order_relaxed);
}

// Copies of the atomics.
Status status()
{
  Status st;
  st.mirror_ports = s_ports.load(std::memory_order_relaxed);
  st.temps_sensors = s_temps.load(std::memory_order_relaxed);
  st.temps_period_s = s_period.load(std::memory_order_relaxed);
  st.mirror_no_memory = s_no_memory.load(std::memory_order_relaxed);
  return st;
}

} // namespace plugins::mqtt_mirror
