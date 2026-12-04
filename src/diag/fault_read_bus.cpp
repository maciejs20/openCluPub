// Readers of the plugin areas of the fault evaluation (diag/fault_read.h read_bus): the inputs of the areas plugin,
// mqtt, onewire, rs485 and modbus copied from the public getters of the plugins module under `if constexpr` of their
// board features. Per-instance source texts are copied into the TextPool of the ReadHold, the RS485 counter rise and
// the pin conflict list (recomputed only when the board revision changes) live there too. App loop only.

#include <cstdint>
#include <cstring>
#include <new>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/psram.h"
#include "diag/fault_read.h"
#include "plugins/plugins.h"
#include "resource_alloc.h"
#include "web/api_rs485.h"

namespace faults
{

namespace
{

static_assert(board_model::kMaxRs485Buses <= kMaxRs485, "fault inputs hold every RS485 bus");

// Adds the "<sn>:<port>" source of each binding issue of one list to the range or the other list; issues the getter
// could not copy are counted as rest of the other list.
void read_bindings(PluginAreaInputs &a, TextPool &pool, std::size_t n,
                   bool (*at)(std::size_t, plugins::BindingIssueView &))
{
  for (std::size_t i = 0; i < n; ++i)
  {
    plugins::BindingIssueView v;
    if (!at(i, v))
    {
      a.binding_invalid.add(nullptr);
      continue;
    }
    const char *src = pool.format("%lu:%s", static_cast<unsigned long>(v.sn), v.port != nullptr ? v.port : "");
    (v.issue == plugins::BindingIssue::RangeMismatch ? a.range_mismatch : a.binding_invalid).add(src);
  }
}

// Pins claimed by two plugins ("GPIO<n>"), from the saved configurations; recomputed only after the board revision
// changed (a busy view keeps the last list and tries again next pass).
void read_pin_conflicts(PluginAreaInputs &a, TextPool &pool, ReadHold &hold)
{
  const uint16_t rev = plugins::board_rev();
  if (!hold.pins_read || hold.pins_rev != rev)
  {
    const psram::Array<plugins::ResourceView> work = psram::make_array<plugins::ResourceView>(1);
    if (work)
    {
      plugins::ResourceView &view = *new (&work[0]) plugins::ResourceView();
      if (plugins::resource_view(view))
      {
        board_model::PinConflict found[kMaxNames];
        hold.pin_count = static_cast<uint8_t>(
            board_model::find_pin_conflicts(view.claims.groups, view.claims.group_count, found, kMaxNames));
        for (uint8_t k = 0; k < hold.pin_count; ++k)
        {
          hold.pin_gpio[k] = found[k].gpio;
        }
        hold.pins_read = true;
        hold.pins_rev = rev;
      }
      view.~ResourceView();
    }
  }
  for (uint8_t k = 0; k < hold.pin_count; ++k)
  {
    a.pin_conflict.add(pool.format("GPIO%u", static_cast<unsigned>(hold.pin_gpio[k])));
  }
}

// Expanders and own I2C buses (i2c_expander feature).
void read_expanders(PluginAreaInputs &a, TextPool &pool)
{
  a.expanders = true;
  a.expander_no_memory = plugins::expander_no_memory();
  read_bindings(a, pool, plugins::expander_binding_issue_count(), plugins::expander_binding_issue_at);
  const psram::Array<plugins::ExpanderView> view = psram::make_array<plugins::ExpanderView>(1);
  for (std::size_t i = 0; view && i < plugins::expander_count(); ++i)
  {
    if (!plugins::expander_at(i, view[0]))
    {
      continue;
    }
    const plugins::PcfState st = view[0].state;
    if (st == plugins::PcfState::NoAck)
    {
      a.expander_no_ack.add(pool.copy(view[0].id));
    }
    else if (st != plugins::PcfState::Ok)
    {
      a.expander_off.add(pool.copy(view[0].id));
    }
  }
  for (std::size_t i = 0; i < plugins::own_i2c_count(); ++i)
  {
    plugins::OwnI2cView b;
    if (plugins::own_i2c_at(i, b) && b.failed)
    {
      a.i2c_failed.add(pool.copy(b.id));
    }
  }
}

// Start failures of the plugins (D9 flags).
void read_start_faults(PluginAreaInputs &a)
{
  using plugins::StartFault;
  a.esp32_no_memory = plugins::start_fault(StartFault::Esp32NoMemory);
  if (plugins::start_fault(StartFault::BoardCopyNoMemory))
  {
    a.config_copy_no_memory.add("board");
  }
  if (plugins::start_fault(StartFault::Esp32CopyNoMemory))
  {
    a.config_copy_no_memory.add("esp32");
  }
  if (plugins::start_fault(StartFault::ModbusCopyNoMemory))
  {
    a.config_copy_no_memory.add("modbus");
  }
  if (plugins::start_fault(StartFault::CluPlugTask))
  {
    a.task_failed.add("cluplug");
  }
  if (plugins::start_fault(StartFault::CluIoTask))
  {
    a.task_failed.add("cluio");
  }
}

// Area plugin.
void read_plugin_area(PluginAreaInputs &a, TextPool &pool, ReadHold &hold)
{
  a.esp32_config_failed = plugins::config_state_failed(plugins::esp32_config_state());
  for (std::size_t i = 0; i < plugins::plugin_file_issue_count(); ++i)
  {
    plugins::PluginFileIssue f;
    a.files_rejected.add(plugins::plugin_file_issue_at(i, f) ? pool.copy(f.id) : nullptr);
  }
  a.board_defaults = plugins::config_state_failed(plugins::board_config_state());
  a.channels_unavailable = static_cast<uint16_t>(plugins::unavailable_channel_count());
  a.adc_value = board::kFeatures.adc_value;
  a.adc_errors = static_cast<uint16_t>(plugins::adc_error_channel_count());
  read_bindings(a, pool, plugins::binding_issue_count(), plugins::binding_issue_at);
  a.sampler_missed = plugins::sampler_view().missed;
  read_pin_conflicts(a, pool, hold);
  if constexpr (board::kFeatures.i2c_expander)
  {
    read_expanders(a, pool);
  }
  read_start_faults(a);
}

// Channels whose last message lacks its JSON field (as the field_missing list of /api/status, without the message).
void read_mqtt_fields(MqttInputs &m, TextPool &pool)
{
  const psram::Array<plugins::MqttChannelView> view = psram::make_array<plugins::MqttChannelView>(1);
  const std::size_t n = plugins::mqtt_channel_count();
  for (std::size_t i = 0; view && i < n; ++i)
  {
    plugins::MqttChannelView &v = *new (&view[0]) plugins::MqttChannelView();
    if (plugins::mqtt_channel_at(i, v) && v.dir == mqtt_model::Dir::In && v.rejected &&
        v.last_error == mqtt_model::DecodeError::FieldMissing && v.has_msg)
    {
      m.field_missing.add(pool.copy(v.name[0] != '\0' ? v.name : v.id));
    }
  }
}

// Area mqtt (and the 1.21.0 health inputs of MQTT).
void read_mqtt(PluginInputs &p, TextPool &pool)
{
  const plugins::MqttStatus s = plugins::mqtt_status();
  p.mqtt_present = true;
  p.mqtt_err = s.level == mqtt_model::Level::Err;
  p.mqtt_settings_invalid = s.enabled && !s.settings_valid && !s.no_memory;
  MqttInputs &m = p.mqtt;
  m.present = true;
  m.enabled = s.enabled;
  m.settings_valid = s.settings_valid;
  m.connected = s.connected;
  m.flapping = s.flapping;
  m.mirror_no_memory = s.mirror_no_memory;
  m.tls_insecure = board::kFeatures.mqtt_tls && s.tls_insecure;
  m.channels_config_failed = plugins::config_state_failed(s.config);
  m.no_data = s.no_data;
  m.decode_errors_recent = s.decode_errors_recent;
  m.publish_failed_recent = s.publish_failed_recent;
  m.events_dropped = s.events_dropped;
  m.binding_issues = s.binding_issues;
  m.no_memory = s.no_memory;
  if constexpr (plugins::kMqttChannels)
  {
    read_mqtt_fields(m, pool);
  }
}

// Lost MQTT sensors by topic (cut).
void read_mqtt_lost(OnewireInputs &o, TextPool &pool)
{
  if constexpr (plugins::kMqttChannels)
  {
    const psram::Array<plugins::MqttChannelView> view = psram::make_array<plugins::MqttChannelView>(1);
    const std::size_t m = plugins::mqtt_channel_count();
    for (std::size_t i = 0; view && i < m; ++i)
    {
      plugins::MqttChannelView &v = *new (&view[0]) plugins::MqttChannelView();
      if (plugins::mqtt_channel_at(i, v) && v.sensor && v.sensor_lost)
      {
        o.sensor_lost.add(pool.copy(v.source_topic));
      }
    }
  }
}

// Lost sensors: bound bus thermometers by ROM, MQTT sensors by topic (cut), buses with lost unbound thermometers by
// bus id (as the two lost items of the page).
void read_onewire_lost(OnewireInputs &o, const plugins::OneWireStatus &s, TextPool &pool)
{
  const uint8_t buses = s.bus_count < onewire_model::kBusMax ? s.bus_count : onewire_model::kBusMax;
  uint16_t bound_lost[onewire_model::kBusMax] = {};
  const std::size_t n = plugins::onewire_sensor_count();
  for (std::size_t i = 0; i < n; ++i)
  {
    plugins::OneWireSensorView v;
    if (!plugins::onewire_sensor_at(i, v) || !v.bound || !v.lost)
    {
      continue;
    }
    o.sensor_lost.add(pool.copy(v.rom));
    for (uint8_t b = 0; b < buses; ++b)
    {
      bound_lost[b] += std::strcmp(v.bus, s.buses[b].id) == 0 ? 1 : 0;
    }
  }
  read_mqtt_lost(o, pool);
  for (uint8_t b = 0; b < buses; ++b)
  {
    if (s.buses[b].lost > bound_lost[b])
    {
      o.sensor_lost.add(pool.copy(s.buses[b].id));
    }
  }
}

// Correction on, not waiting, and not applied as saved (no memory, a broken or unreadable file).
bool cal_failed(const plugins::OneWireCalStatus &c)
{
  using plugins::BoardConfigState;
  return c.enabled && !c.pending &&
         (c.no_memory || c.file == BoardConfigState::Invalid || c.file == BoardConfigState::ReadError ||
          c.file == BoardConfigState::NoFiles);
}

// Area onewire (and the 1.21.0 health inputs of 1-Wire).
void read_onewire(PluginInputs &p, TextPool &pool)
{
  const plugins::OneWireStatus s = plugins::onewire_status();
  p.onewire_present = true;
  p.onewire_err = s.level == onewire_model::Level::Err;
  OnewireInputs &o = p.onewire;
  o.present = true;
  o.enabled = s.enabled;
  o.config_failed = plugins::config_state_failed(s.config);
  o.binding_issues = s.binding_issues;
  o.no_memory = s.no_memory;
  o.cal_failed = cal_failed(plugins::onewire_cal_status());
  read_onewire_lost(o, s, pool);
  for (uint8_t b = 0; s.enabled && b < s.bus_count && b < onewire_model::kBusMax; ++b)
  {
    const plugins::OneWireBusStatus &bus = s.buses[b];
    if (bus.state == onewire_model::BusState::Off)
    {
      continue;
    }
    const char *id = pool.copy(bus.id);
    // An empty bus of a setup that never had a sensor is information, not a dead bus.
    const bool waiting = s.awaiting_sensors && bus.state == onewire_model::BusState::NoDevices;
    if (bus.state != onewire_model::BusState::Ok && !waiting)
    {
      o.bus_dead.add(id);
    }
    if (bus.crc_errors > 0)
    {
      o.crc_errors.add(id);
    }
    if (bus.too_many)
    {
      o.too_many.add(id);
    }
    if (bus.duplicate_roms > 0)
    {
      o.duplicate_rom.add(id);
    }
  }
}

// Area rs485: every configured bus; the counter rise of its timeouts is kept per bus position.
void read_rs485(Rs485Inputs &r, TextPool &pool, ReadHold &hold, uint32_t now_ms)
{
  r.present = true;
  r.recent_s = cfg::kRs485RecentS;
  for (uint8_t i = 0; i < board_model::kMaxRs485Buses; ++i)
  {
    plugins::Rs485BusView v;
    if (!plugins::rs485_view(i, v))
    {
      continue;
    }
    Rs485Bus &b = r.bus[r.count++];
    const char *id = pool.copy(v.id);
    b.id = id != nullptr ? id : "rs485";
    b.dead = v.state == modbus_rtu::BusState::DriverError || v.state == modbus_rtu::BusState::PinConflict;
    b.slave_map_failed = v.slave_map_failed;
    b.no_reply = rose_within(hold.rs485_rise[i], v.stats.timeouts, now_ms, cfg::kRs485NoReplyWindowMs);
    b.error = v.stats.last_error != modbus_rtu::TxError::None;
    b.error_age_s = b.error ? modbus_rtu::stats_error_age_s(v.stats, now_ms) : 0;
  }
}

// Area modbus.
void read_modbus(ModbusInputs &m)
{
  const plugins::ModbusStatus s = plugins::modbus_status();
  m.present = true;
  m.config_failed = plugins::config_state_failed(s.config);
  m.no_memory = s.no_memory;
  m.no_data = s.no_data;
  m.failing = s.failing;
  m.binding_issues = s.binding_issues;
}

} // namespace

// See diag/fault_read.h.
void read_bus(PluginInputs &p, ReadHold &hold, uint32_t now_ms)
{
  TextPool &pool = hold.pool;
  pool.used = 0;
  const plugins::PluginHealth plug = plugins::health();
  p.present = true;
  p.degraded = plug.degraded;
  p.not_started = plug.not_started;
  read_plugin_area(p.plugin, pool, hold);
  if constexpr (board::kFeatures.mqtt)
  {
    read_mqtt(p, pool);
  }
  if constexpr (board::kFeatures.onewire)
  {
    read_onewire(p, pool);
  }
  p.rs485_ok = web::rs485_ready();
  if constexpr (board::kFeatures.rs485 && board::kFeatures.modbus)
  {
    read_rs485(p.rs485, pool, hold, now_ms);
  }
  if constexpr (board::kFeatures.modbus)
  {
    read_modbus(p.modbus);
  }
}

} // namespace faults
