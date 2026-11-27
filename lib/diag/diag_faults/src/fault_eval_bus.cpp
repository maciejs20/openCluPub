// Evaluation of the plugin areas (fault_eval.h evaluate_bus, O0 catalogue §1 plugin, mqtt, onewire, rs485, modbus,
// §3): every code of the five areas in catalogue order, one function per area, the former plugin, MQTT, 1-Wire,
// RS485 and Modbus rules of the overview page (D14) in firmware. Where the 1.21.0 /health/ready input and the page
// condition differ, a code is active when either holds and is emitted once. Also the copy pool of per-instance source
// texts and the counter rise of the RS485 "no reply" item. Pure: any task.

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "fault_catalog.h"
#include "fault_emit.h"
#include "fault_eval.h"

namespace faults
{

namespace
{

using detail::emit;
using detail::emit_names;

// True when `n` holds no instance (neither listed nor counted).
bool empty(const Names &n)
{
  return n.count == 0 && n.extra == 0;
}

// Area plugin: ESP32 plugin, plugin files, board functions, channels, bindings, sampler, pins, expanders, D9 flags.
// plugin.esp32Config is also the 1.21.0 health input "a plugin did not start", unless that input comes from a
// rejected plugin file alone (then plugin.fileRejected says it).
void eval_plugin_area(const PluginInputs &p, Sink &sink)
{
  const PluginAreaInputs &a = p.plugin;
  const bool health = p.not_started && empty(a.files_rejected);
  emit(sink, a.esp32_config_failed || health, code("plugin.esp32Config"), "esp32");
  emit_names(sink, a.files_rejected, code("plugin.fileRejected"));
  emit(sink, a.board_defaults, code("plugin.boardDefaults"), "board");
  emit(sink, a.channels_unavailable > 0, code("plugin.channelUnavailable"), "esp32");
  emit(sink, a.adc_value && a.adc_errors > 0, code("plugin.adcCalFailed"), "esp32");
  emit_names(sink, a.binding_invalid, code("plugin.bindingInvalid"));
  if (a.adc_value)
  {
    emit_names(sink, a.range_mismatch, code("plugin.rangeMismatch"));
  }
  emit(sink, a.sampler_missed > 0, code("plugin.samplerLate"), "cluplug");
  emit_names(sink, a.pin_conflict, code("plugin.pinConflict"));
  if (a.expanders)
  {
    emit(sink, a.expander_no_memory, code("plugin.expanderNoMemory"), "expanders");
    emit_names(sink, a.expander_no_ack, code("plugin.expanderNoAck"));
    emit_names(sink, a.expander_off, code("plugin.expanderOff"));
    emit_names(sink, a.i2c_failed, code("plugin.i2cBusFailed"));
  }
  emit(sink, a.esp32_no_memory, code("plugin.esp32NoMemory"), "esp32");
  emit_names(sink, a.config_copy_no_memory, code("plugin.configCopyNoMemory"));
  emit_names(sink, a.task_failed, code("plugin.taskFailed"));
}

// Area mqtt: the connection codes also from the 1.21.0 health inputs; every page code only while MQTT is switched on
// (as the page's MQTT rules), the channels without data only while connected.
void eval_mqtt(const PluginInputs &p, Sink &sink)
{
  const MqttInputs &m = p.mqtt;
  const bool health = p.mqtt_present && p.mqtt_err;
  const bool on = m.present && m.enabled;
  const bool invalid = on && !m.settings_valid && !m.no_memory;
  emit(sink, invalid || (health && p.mqtt_settings_invalid), code("mqtt.settingsInvalid"), "mqtt");
  const bool no_broker = on && !invalid && !m.connected;
  emit(sink, no_broker || (health && !p.mqtt_settings_invalid), code("mqtt.noBroker"), "mqtt");
  if (!on)
  {
    return;
  }
  emit(sink, m.flapping, code("mqtt.flapping"), "mqtt");
  emit(sink, m.mirror_no_memory, code("mqtt.mirrorNoMemory"), "mqtt");
  emit(sink, m.tls_insecure, code("mqtt.tlsInsecure"), "mqtt");
  emit(sink, m.channels_config_failed, code("mqtt.channelsConfig"), "mqtt");
  emit(sink, m.connected && m.no_data > 0, code("mqtt.channelsNoData"), "mqtt");
  emit_names(sink, m.field_missing, code("mqtt.fieldMissing"));
  emit(sink, m.decode_errors_recent, code("mqtt.decodeErrors"), "mqtt");
  emit(sink, m.publish_failed_recent || m.events_dropped > 0, code("mqtt.messagesLost"), "mqtt");
  emit(sink, m.binding_issues > 0, code("mqtt.bindingInvalid"), "mqtt");
  emit(sink, m.no_memory, code("mqtt.pluginNoMemory"), "mqtt");
}

// Area onewire: a dead bus per bus id, or once as "onewire" from the 1.21.0 health level alone; lost sensors and the
// correction also while the plugin is off (an MQTT source needs no bus).
void eval_onewire(const PluginInputs &p, Sink &sink)
{
  const OnewireInputs &o = p.onewire;
  const uint8_t dead = code("onewire.busDead");
  if (o.present)
  {
    emit_names(sink, o.bus_dead, dead);
  }
  emit(sink, p.onewire_present && p.onewire_err && (!o.present || empty(o.bus_dead)), dead, "onewire");
  if (!o.present)
  {
    return;
  }
  emit(sink, !o.enabled && o.config_failed, code("onewire.config"), "onewire");
  emit_names(sink, o.sensor_lost, code("onewire.sensorLost"));
  emit(sink, o.cal_failed, code("onewire.calFailed"), "onewire");
  emit_names(sink, o.crc_errors, code("onewire.crcErrors"));
  emit_names(sink, o.too_many, code("onewire.tooMany"));
  emit_names(sink, o.duplicate_rom, code("onewire.duplicateRom"));
  emit(sink, o.enabled && o.binding_issues > 0, code("onewire.bindingInvalid"), "onewire");
  emit(sink, o.no_memory, code("onewire.pluginNoMemory"), "onewire");
}

// Area rs485: per bus; a dead bus also once as "rs485" from the 1.21.0 health input alone. A recent transmission
// error is not reported on a bus that already reports no reply (the page's rule).
void eval_rs485(const PluginInputs &p, Sink &sink)
{
  const Rs485Inputs &r = p.rs485;
  const uint8_t n = r.present ? (r.count < kMaxRs485 ? r.count : kMaxRs485) : 0;
  bool any_dead = false;
  for (uint8_t i = 0; i < n; ++i)
  {
    emit(sink, r.bus[i].dead, code("rs485.busDead"), r.bus[i].id);
    any_dead = any_dead || r.bus[i].dead;
  }
  emit(sink, !p.rs485_ok && !any_dead, code("rs485.busDead"), "rs485");
  for (uint8_t i = 0; i < n; ++i)
  {
    emit(sink, r.bus[i].slave_map_failed, code("rs485.slaveMapFailed"), r.bus[i].id);
  }
  for (uint8_t i = 0; i < n; ++i)
  {
    emit(sink, r.bus[i].no_reply, code("rs485.noReply"), r.bus[i].id);
  }
  for (uint8_t i = 0; i < n; ++i)
  {
    const Rs485Bus &b = r.bus[i];
    emit(sink, b.error && b.error_age_s < r.recent_s && !b.no_reply, code("rs485.txErrors"), b.id);
  }
}

// Area modbus: the channel file, memory, channels without an answer, failing channels, bindings.
void eval_modbus(const ModbusInputs &m, Sink &sink)
{
  if (!m.present)
  {
    return;
  }
  emit(sink, m.config_failed, code("modbus.config"), "modbus");
  emit(sink, m.no_memory, code("modbus.noMemory"), "modbus");
  emit(sink, m.no_data > 0, code("modbus.noData"), "modbus");
  emit(sink, m.failing > 0, code("modbus.channelErrors"), "modbus");
  emit(sink, m.binding_issues > 0, code("modbus.bindingInvalid"), "modbus");
}

} // namespace

// See fault_eval.h.  Without the plugin host only the area mqtt, when a broker session of its own exists (the tfbus
// image's notifier connection, operator 2026-11-25).
void evaluate_bus(const PluginInputs &p, Sink &sink)
{
  if (!p.present)
  {
    if (p.mqtt.present)
    {
      eval_mqtt(p, sink);
    }
    return;
  }
  eval_plugin_area(p, sink);
  eval_mqtt(p, sink);
  eval_onewire(p, sink);
  eval_rs485(p, sink);
  eval_modbus(p.modbus, sink);
}

// See fault_inputs.h.
bool rose_within(CounterRise &r, uint32_t value, uint32_t now_ms, uint32_t window_ms)
{
  if (r.seen && value > r.last)
  {
    r.rose = true;
    r.rose_ms = now_ms;
  }
  r.seen = true;
  r.last = value;
  return r.rose && now_ms - r.rose_ms < window_ms;
}

// See fault_inputs.h.
const char *TextPool::copy(const char *s)
{
  return format("%s", s != nullptr ? s : "");
}

// See fault_inputs.h.
const char *TextPool::format(const char *fmt, ...)
{
  if (used >= kPoolTexts)
  {
    return nullptr;
  }
  char *out = text[used++];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(out, kSourceBytes, fmt, ap);
  va_end(ap);
  // A cut inside a UTF-8 sequence drops the partial character (the source is JSON text).
  std::size_t len = std::strlen(out);
  if (len == kSourceBytes - 1)
  {
    std::size_t start = len;
    while (start > 0 && (static_cast<unsigned char>(out[start - 1]) & 0xC0) == 0x80)
    {
      --start;
    }
    if (start > 0 && static_cast<unsigned char>(out[start - 1]) >= 0xC0)
    {
      const unsigned char lead = static_cast<unsigned char>(out[start - 1]);
      const std::size_t need = lead >= 0xF0 ? 4 : (lead >= 0xE0 ? 3 : 2);
      if (len - (start - 1) < need)
      {
        out[start - 1] = '\0';
      }
    }
  }
  return out;
}

} // namespace faults
