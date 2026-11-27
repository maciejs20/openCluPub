// File of the 1-Wire plugin: parse, validate, write, compare, pin conflict.  See onewire_config.h.

#include "onewire_config.h"

#include <cstdio>
#include <cstring>
#include <new>
#include <type_traits>

#include "bus_runtime.h"
#include "plugin_text.h"

namespace onewire_model
{
namespace
{

// The common fields with their JSON types (a wrong type counts as missing).  validate_instance_file() knows
// only schema 1, so schema 2 of this file is checked as 1 there and told apart by the caller.
plugins::InstanceFileError check_file_fields(JsonObjectConst o, const char *board_id)
{
  const char *type = o["type"].is<const char *>() ? o["type"].as<const char *>() : nullptr;
  const char *name = o["name"].is<const char *>() ? o["name"].as<const char *>() : nullptr;
  uint16_t schema = o["schema"].is<uint16_t>() ? o["schema"].as<uint16_t>() : 0;
  schema = schema == kSchema ? kSchemaV1 : schema;
  const char *board = o["board"].is<const char *>() ? o["board"].as<const char *>() : nullptr;
  return plugins::validate_instance_file(type, name, schema, board, board_id);
}

// Fields of one bus object (the schema 1 root or a schema 2 list entry): switch and pin, the pin checked against the
// board.  `r.bus` is set by the caller.
void read_bus(JsonObjectConst o, const BoardView &board, BusConfig &b, ConfigResult &r)
{
  if (!o["enabled"].is<bool>())
  {
    r.error = ConfigError::EnabledInvalid;
    return;
  }
  b.enabled = o["enabled"].as<bool>();
  b.gpio = kNoPin;
  const JsonVariantConst gpio = o["gpio"];
  if (gpio.isNull())
  {
    r.error = b.enabled ? ConfigError::GpioInvalid : ConfigError::Ok;
    return;
  }
  if (!gpio.is<int>() || gpio.as<int>() < 0 || gpio.as<int>() >= kNoPin)
  {
    r.error = ConfigError::GpioInvalid;
    return;
  }
  b.gpio = static_cast<uint8_t>(gpio.as<int>());
  r.pin = board_model::check_pin_alloc(b.gpio, board_model::ChannelMode::OneWire, board.pins, board.pin_count,
                                       board.fns, board.fn_count, board.fn_modes);
  if (r.pin != board_model::PinAllocError::Ok)
  {
    r.error = ConfigError::PinNotAllowed;
  }
}

// True when an earlier bus of `out` (before `index`) has the same id or the same pin; sets the error.
bool repeated(const Config &out, uint8_t index, ConfigResult &r)
{
  const BusConfig &b = out.buses[index];
  for (uint8_t k = 0; k < index; ++k)
  {
    if (std::strcmp(out.buses[k].id, b.id) == 0)
    {
      r.error = ConfigError::BusId;
      return true;
    }
    if (b.gpio != kNoPin && out.buses[k].gpio == b.gpio)
    {
      r.error = ConfigError::PinRepeated;
      return true;
    }
  }
  return false;
}

// The bus list of a schema 2 file into `out`; a missing list is no bus.  Off without a pin is dropped (the file
// never lists it).
void read_bus_list(JsonObjectConst o, const BoardView &board, Config &out, ConfigResult &r)
{
  const JsonVariantConst buses = o["buses"];
  if (buses.isNull())
  {
    return;
  }
  const uint8_t max = board.bus_max < kBusMax ? board.bus_max : kBusMax;
  if (!buses.is<JsonArrayConst>() || buses.size() > max)
  {
    r.error = ConfigError::TooManyBuses;
    return;
  }
  for (JsonVariantConst item : buses.as<JsonArrayConst>())
  {
    r.bus = out.bus_count;
    if (!item.is<JsonObjectConst>())
    {
      r.error = ConfigError::TooManyBuses;
      return;
    }
    const char *id = item["id"].is<const char *>() ? item["id"].as<const char *>() : "";
    if (id[0] == '\0' || std::strlen(id) > kBusIdMax)
    {
      r.error = ConfigError::BusId;
      return;
    }
    BusConfig &b = out.buses[out.bus_count];
    std::snprintf(b.id, sizeof b.id, "%s", id);
    read_bus(item.as<JsonObjectConst>(), board, b, r);
    if (r.error != ConfigError::Ok || repeated(out, out.bus_count, r))
    {
      return;
    }
    if (b.enabled || b.gpio != kNoPin)
    {
      ++out.bus_count;
    }
  }
}

} // namespace

// Default name, off, no pin.
void config_defaults(Config &out)
{
  // Reset in place: `out = T{}` builds a temporary of the whole struct on the caller's stack (8.7 KB for the
  // MQTT Config on the 6 KB cluio stack: boot loop of 0.1.264, Z-189); placement new constructs in `out` itself.
  static_assert(std::is_trivially_destructible_v<Config>, "reset in place assumes no destructor");
  out.~Config();
  ::new (&out) Config();
  std::snprintf(out.name, sizeof out.name, "%s", kDefaultName);
}

// Every 1-Wire default bus of the spec, in its order.
void config_from_spec(const board_model::BoardSpec &spec, Config &out)
{
  config_defaults(out);
  for (uint8_t i = 0; i < spec.default_bus_count && out.bus_count < kBusMax; ++i)
  {
    const board_model::DefaultBus &d = spec.default_buses[i];
    if (d.kind == board_model::BusKind::OneWire)
    {
      BusConfig &b = out.buses[out.bus_count++];
      std::snprintf(b.id, sizeof b.id, "%s", d.id);
      b.enabled = d.enabled;
      b.gpio = d.pin_a;
    }
  }
}

// Order: object, common fields, schema and type, then the buses (schema 2 list, or the schema 1 top level).
ConfigResult parse_config(JsonVariantConst root, const BoardView &board, Config &out)
{
  ConfigResult r;
  if (!root.is<JsonObjectConst>())
  {
    r.error = ConfigError::NotObject;
    return r;
  }
  JsonObjectConst o = root.as<JsonObjectConst>();
  r.file = check_file_fields(o, board.board_id);
  const uint16_t schema = o["schema"].as<uint16_t>();
  if (r.file == plugins::InstanceFileError::Ok && schema != kSchema && schema != kSchemaV1)
  {
    r.file = plugins::InstanceFileError::UnknownSchema;
  }
  if (r.file != plugins::InstanceFileError::Ok)
  {
    r.error = ConfigError::File;
    return r;
  }
  if (std::strcmp(o["type"].as<const char *>(), kPluginId) != 0)
  {
    r.error = ConfigError::WrongType;
    return r;
  }
  const char *name = o["name"].as<const char *>();
  // Reset in place: `out = T{}` builds a temporary of the whole struct on the caller's stack (8.7 KB for the
  // MQTT Config on the 6 KB cluio stack: boot loop of 0.1.264, Z-189); placement new constructs in `out` itself.
  static_assert(std::is_trivially_destructible_v<Config>, "reset in place assumes no destructor");
  out.~Config();
  ::new (&out) Config();
  std::snprintf(out.name, sizeof out.name, "%s", name);
  if (schema == kSchema)
  {
    read_bus_list(o, board, out, r);
    return r;
  }
  // Schema 1: the switch and the pin at the top level are bus "ow1"; off without a pin is no bus.
  BusConfig &b = out.buses[0];
  std::snprintf(b.id, sizeof b.id, "%s", kDefaultBusId);
  read_bus(o, board, b, r);
  if (r.error == ConfigError::Ok && (b.enabled || b.gpio != kNoPin))
  {
    out.bus_count = 1;
  }
  return r;
}

// Schema 2; every bus of the list, "gpio" only when a pin is chosen.
bool fill_config(const Config &cfg, const char *board_id, JsonDocument &scratch)
{
  plugins::write_file_header(scratch, kPluginId, cfg.name, kSchema, board_id);
  JsonArray buses = scratch["buses"].to<JsonArray>();
  for (uint8_t i = 0; i < cfg.bus_count && i < kBusMax; ++i)
  {
    const BusConfig &b = cfg.buses[i];
    JsonObject bus = buses.add<JsonObject>();
    bus["id"] = static_cast<const char *>(b.id);
    bus["enabled"] = b.enabled;
    if (b.gpio != kNoPin)
    {
      bus["gpio"] = b.gpio;
    }
  }
  return !scratch.overflowed();
}

// The filled document serialised into `out` when it fits.
std::size_t write_config(const Config &cfg, const char *board_id, JsonDocument &scratch, char *out, std::size_t cap)
{
  if (!fill_config(cfg, board_id, scratch))
  {
    return 0;
  }
  return plugins::serialize_fit(scratch, out, cap);
}

// Every bus of the configuration (it holds no bus off without a pin).
void config_to_buses(const Config &cfg, board_model::BusesConfig &out)
{
  out.onewire_count = 0;
  for (uint8_t i = 0; i < cfg.bus_count && i < kBusMax && i < board_model::kMaxOneWireBuses; ++i)
  {
    out.onewire[out.onewire_count++] = cfg.buses[i];
  }
}

// Every listed bus except one off without a pin (the same rule as the file).
void config_from_buses(const board_model::BusesConfig &buses, Config &cfg)
{
  cfg.bus_count = 0;
  for (uint8_t i = 0; i < buses.onewire_count && cfg.bus_count < kBusMax; ++i)
  {
    const board_model::OneWireBus &b = buses.onewire[i];
    if (b.enabled || b.gpio != kNoPin)
    {
      cfg.buses[cfg.bus_count++] = b;
    }
  }
}

// No memcmp: the structures have padding and unused ids.
bool bus_equal(const BusConfig &a, const BusConfig &b)
{
  return a.enabled == b.enabled && a.gpio == b.gpio && std::strcmp(a.id, b.id) == 0;
}

// Name and every bus in order.
bool config_equal(const Config &a, const Config &b)
{
  if (a.bus_count != b.bus_count || std::strcmp(a.name, b.name) != 0)
  {
    return false;
  }
  for (uint8_t i = 0; i < a.bus_count && i < kBusMax; ++i)
  {
    if (!bus_equal(a.buses[i], b.buses[i]))
    {
      return false;
    }
  }
  return true;
}

// Off: the bus takes nothing.
uint8_t active_pin(const BusConfig &b)
{
  return b.enabled ? b.gpio : kNoPin;
}

// The body's bus first (with the saved first id), then the saved buses after the first.
void merge_first_bus(const Config &saved, Config &next)
{
  const bool has = next.bus_count > 0;
  BusConfig first = next.buses[0];
  if (has && saved.bus_count > 0)
  {
    std::snprintf(first.id, sizeof first.id, "%s", saved.buses[0].id);
  }
  next.bus_count = 0;
  if (has)
  {
    next.buses[next.bus_count++] = first;
  }
  for (uint8_t i = 1; i < saved.bus_count && i < kBusMax; ++i)
  {
    next.buses[next.bus_count++] = saved.buses[i];
  }
}

// Pairs of buses with a pin.
int repeated_pin(const Config &cfg)
{
  for (uint8_t i = 1; i < cfg.bus_count && i < kBusMax; ++i)
  {
    for (uint8_t k = 0; k < i && cfg.buses[i].gpio != kNoPin; ++k)
    {
      if (cfg.buses[k].gpio == cfg.buses[i].gpio)
      {
        return i;
      }
    }
  }
  return -1;
}

// Linear search by id.
int find_bus(const Config &cfg, const char *id)
{
  for (uint8_t i = 0; i < cfg.bus_count && i < kBusMax; ++i)
  {
    if (std::strcmp(cfg.buses[i].id, id) == 0)
    {
      return i;
    }
  }
  return -1;
}

// Every ESP32 channel on the pin whose mode is not "off".
bool pin_conflict(const plugins::Esp32Config &esp, uint8_t gpio)
{
  if (gpio == kNoPin)
  {
    return false;
  }
  for (uint8_t i = 0; i < esp.count; ++i)
  {
    if (esp.ch[i].gpio == gpio && plugins::esp32_mode(esp.ch[i]) != plugins::Esp32Mode::Off)
    {
      return true;
    }
  }
  return false;
}

// Scans every channel; a later conflict replaces an earlier one.
int last_bus_pin_conflict(const plugins::Esp32Config &esp, bool (*pin_in_use)(uint8_t gpio))
{
  int found = -1;
  for (uint8_t i = 0; i < esp.count; ++i)
  {
    if (pin_in_use(esp.ch[i].gpio) && pin_conflict(esp, esp.ch[i].gpio))
    {
      found = i;
    }
  }
  return found;
}

// pin_conflict() for the pin of every enabled bus.
int conflict_bus(const plugins::Esp32Config &esp, const Config &cfg)
{
  for (uint8_t i = 0; i < cfg.bus_count && i < kBusMax; ++i)
  {
    if (pin_conflict(esp, active_pin(cfg.buses[i])))
    {
      return i;
    }
  }
  return -1;
}

// Texts of the web page (Polish).
const char *config_error_text(ConfigError error)
{
  switch (error)
  {
  case ConfigError::Ok: return "ok";
  case ConfigError::NotObject: return "konfiguracja musi być obiektem JSON";
  case ConfigError::File: return "błędne pola pliku wtyczki (typ, nazwa, wersja, płytka)";
  case ConfigError::WrongType: return "to nie jest plik wtyczki 1-Wire";
  case ConfigError::EnabledInvalid: return "pole „enabled” musi być true albo false";
  case ConfigError::GpioInvalid: return "wybierz pin magistrali 1-Wire";
  case ConfigError::PinNotAllowed: return "ten pin nie może być magistralą 1-Wire";
  case ConfigError::TooManyBuses: return "za dużo magistral 1-Wire na tej płytce albo błędna lista magistral";
  case ConfigError::BusId: return "brak, za długi albo powtórzony identyfikator magistrali 1-Wire";
  case ConfigError::PinRepeated: return "ten pin ma już inna magistrala 1-Wire";
  }
  return "błędna konfiguracja";
}

} // namespace onewire_model
