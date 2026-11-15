// Channel file of the Modbus plugin: parse, validation, bus check, write and comparison (modbus_config.h).  Pure
// logic, part of lib/plugins/modbus_model.

#include "modbus_config.h"

#include <cstdio>
#include <cstring>
#include <new>
#include <type_traits>

#include "mqtt_config.h"
#include "mqtt_text.h"
#include "target_parse.h"
#include "plugin_text.h"

namespace modbus_model
{
namespace
{

using modbus_rtu::DataType;
using modbus_rtu::Endianness;
using modbus_rtu::RegisterType;

// API names indexed by the OM feature index (modbus_codec.h).
constexpr const char *kRegTypeNames[] = {"coil", "discrete", "holding", "input"};
constexpr const char *kDataNames[] = {"unsigned", "signed", "float"};
constexpr const char *kEndianNames[] = {"be_be", "le_be", "be_le", "le_le"};

// The id rule of the MQTT plugin must give ids that fit this file's bound.
static_assert(kIdMax == mqtt_model::kIdMax, "both plugins make ids of one length");

using plugins::copy_text;
using plugins::has_nul;

// Index of `text` in `names` (`n` entries), or -1.
int name_index(const char *text, const char *const *names, std::size_t n)
{
  for (std::size_t i = 0; i < n; ++i)
  {
    if (std::strcmp(text, names[i]) == 0)
    {
      return static_cast<int>(i);
    }
  }
  return -1;
}

// True when `id` is 1..kIdMax characters of [a-z0-9-] (one part of a binding target).
bool id_valid(const char *id)
{
  const std::size_t len = std::strlen(id);
  if (len == 0 || len > kIdMax)
  {
    return false;
  }
  for (std::size_t i = 0; i < len; ++i)
  {
    if (!plugins::target_char_ok(id[i]))
    {
      return false;
    }
  }
  return true;
}

// Reads the optional display name: absent = empty; false for a value that is not text, with an embedded NUL, longer
// than kNameMax bytes, not well-formed UTF-8 or with a control character (C0, DEL, C1), like the MQTT channel name
// (mqtt_model::display_name_valid).
bool read_name(JsonVariantConst v, char *dst)
{
  if (v.isNull())
  {
    dst[0] = '\0';
    return true;
  }
  if (!v.is<const char *>() || has_nul(v) || !mqtt_model::display_name_valid(v.as<const char *>(), kNameMax))
  {
    return false;
  }
  copy_text(dst, kNameMax + 1, v.as<const char *>());
  return true;
}

// True when `bus` is "rs485-<n>" with n 1..kMaxRs485Buses.
bool bus_id_valid(const char *bus)
{
  for (uint8_t i = 0; i < board_model::kMaxRs485Buses; ++i)
  {
    char id[kBusIdMax + 1] = {};
    std::snprintf(id, sizeof id, "rs485-%u", static_cast<unsigned>(i + 1));
    if (std::strcmp(bus, id) == 0)
    {
      return true;
    }
  }
  return false;
}

// Reads an optional unsigned integer `v` within lo..hi (absent = `def`).  false for another type or range.
bool read_uint(JsonVariantConst v, uint32_t lo, uint32_t hi, uint32_t def, uint32_t &out)
{
  if (v.isNull())
  {
    out = def;
    return true;
  }
  if (!v.is<uint32_t>() || v.is<bool>())
  {
    return false;
  }
  out = v.as<uint32_t>();
  return out >= lo && out <= hi;
}

// Reads an optional name of `names` (absent = index `def`).  false for anything else.
bool read_enum(JsonVariantConst v, const char *const *names, std::size_t n, int def, int &out)
{
  if (v.isNull())
  {
    out = def;
    return true;
  }
  out = v.is<const char *>() ? name_index(v.as<const char *>(), names, n) : -1;
  return out >= 0;
}

// Identity fields: id (optional, generated later), name, bus, device.
ConfigError read_identity(JsonObjectConst o, Channel &ch)
{
  const JsonVariantConst id = o["id"];
  if (!id.isNull())
  {
    if (!id.is<const char *>() || !id_valid(id.as<const char *>()))
    {
      return ConfigError::IdInvalid;
    }
    copy_text(ch.id, sizeof ch.id, id.as<const char *>());
  }
  if (!read_name(o["name"], ch.name))
  {
    return ConfigError::NameInvalid;
  }
  if (!o["bus"].is<const char *>() || !bus_id_valid(o["bus"].as<const char *>()))
  {
    return ConfigError::BusInvalid;
  }
  copy_text(ch.bus, sizeof ch.bus, o["bus"].as<const char *>());
  uint32_t dev = 0;
  if (o["dev"].isNull() || !read_uint(o["dev"], kDevMin, kDevMax, kDevMin, dev))
  {
    return ConfigError::DevInvalid;
  }
  ch.dev = static_cast<uint8_t>(dev);
  return ConfigError::Ok;
}

// Register fields: type (required) and address (required).
ConfigError read_register(JsonObjectConst o, Channel &ch)
{
  int t = -1;
  if (o["reg_type"].isNull() || !read_enum(o["reg_type"], kRegTypeNames, 4, 0, t))
  {
    return ConfigError::RegTypeInvalid;
  }
  ch.reg_type = static_cast<RegisterType>(t);
  uint32_t reg = 0;
  if (o["reg"].isNull() || !read_uint(o["reg"], 0, 0xFFFF, 0, reg))
  {
    return ConfigError::RegInvalid;
  }
  ch.reg = static_cast<uint16_t>(reg);
  return ConfigError::Ok;
}

// Value format: data type, width, endianness, bit field, divisor, then the codec's own check.
ConfigError read_format(JsonObjectConst o, Channel &ch)
{
  modbus_rtu::ValueFormat &f = ch.format;
  int idx = 0;
  if (!read_enum(o["data"], kDataNames, 3, 0, idx))
  {
    return ConfigError::DataInvalid;
  }
  f.type = static_cast<DataType>(idx);
  uint32_t width = 0;
  if (!read_uint(o["width"], 16, 64, 16, width) || width % 16 != 0)
  {
    return ConfigError::WidthInvalid;
  }
  f.width_bits = static_cast<uint8_t>(width);
  if (!read_enum(o["endian"], kEndianNames, 4, static_cast<int>(Endianness::WordsLeBytesBe), idx))
  {
    return ConfigError::EndianInvalid;
  }
  f.endian = static_cast<Endianness>(idx);
  uint32_t n = 0;
  if (!read_uint(o["bit_width"], 0, 64, 0, n))
  {
    return ConfigError::BitWidthInvalid;
  }
  f.field_width = static_cast<uint8_t>(n);
  if (!read_uint(o["bit_pos"], 0, 63, 0, n))
  {
    return ConfigError::BitPosInvalid;
  }
  f.field_pos = static_cast<uint8_t>(n);
  const JsonVariantConst d = o["divisor"];
  const char *text = d.isNull() ? "1" : (d.is<const char *>() && !has_nul(d) ? d.as<const char *>() : nullptr);
  if (text == nullptr || std::strlen(text) > modbus_rtu::kDivisorTextMax ||
      !modbus_rtu::parse_divisor(text, f.divisor))
  {
    return ConfigError::DivisorInvalid;
  }
  copy_text(ch.divisor, sizeof ch.divisor, text);
  return modbus_rtu::format_valid(f) ? ConfigError::Ok : ConfigError::FormatInvalid;
}

// True when the registers (or the bit) of the channel's value stay within address 65535.
bool address_fits(const Channel &ch)
{
  const bool bits = ch.reg_type == RegisterType::Coils || ch.reg_type == RegisterType::DiscreteInputs;
  const uint32_t count = bits ? 1u : modbus_rtu::register_count(ch.format.width_bits);
  return static_cast<uint32_t>(ch.reg) + count <= 0x10000u;
}

// Period and pause.
ConfigError read_timing(JsonObjectConst o, Channel &ch)
{
  uint32_t period = 0;
  if (!read_uint(o["period_ms"], 0, kPeriodMaxMs, kPeriodDefaultMs, period) ||
      (period != 0 && period < kPeriodMinMs))
  {
    return ConfigError::PeriodInvalid;
  }
  ch.period_ms = period;
  const JsonVariantConst p = o["paused"];
  if (!p.isNull() && !p.is<bool>())
  {
    return ConfigError::PausedInvalid;
  }
  ch.paused = p.is<bool>() && p.as<bool>();
  return ConfigError::Ok;
}

// Reads one channel object into `ch` (reset first).
ConfigError read_channel(JsonVariantConst v, Channel &ch)
{
  ch = Channel{};
  if (!v.is<JsonObjectConst>())
  {
    return ConfigError::ChannelNotObject;
  }
  const JsonObjectConst o = v.as<JsonObjectConst>();
  ConfigError e = read_identity(o, ch);
  if (e == ConfigError::Ok)
  {
    e = read_register(o, ch);
  }
  if (e == ConfigError::Ok)
  {
    e = read_format(o, ch);
  }
  if (e == ConfigError::Ok && !address_fits(ch))
  {
    e = ConfigError::RegInvalid;
  }
  return e == ConfigError::Ok ? read_timing(o, ch) : e;
}

// Checks the common file fields with lib/plugins/plugins_model.
plugins::InstanceFileError check_file_fields(JsonObjectConst o, const char *board_id)
{
  const char *type = o["type"].is<const char *>() ? o["type"].as<const char *>() : nullptr;
  const char *name = o["name"].is<const char *>() ? o["name"].as<const char *>() : nullptr;
  const uint16_t schema = o["schema"].is<uint16_t>() ? o["schema"].as<uint16_t>() : 0;
  const char *board = o["board"].is<const char *>() ? o["board"].as<const char *>() : nullptr;
  return plugins::validate_instance_file(type, name, schema, board, board_id);
}

// Gives every channel read without an id one made from its name; runs after the whole list is read, so a
// generated id never takes an id written later in the list.
void generate_ids(Config &cfg)
{
  for (uint8_t i = 0; i < cfg.count; ++i)
  {
    if (cfg.ch[i].id[0] == '\0')
    {
      char id[kIdMax + 1] = {};
      make_channel_id(cfg.ch[i].name, cfg, id);
      copy_text(cfg.ch[i].id, sizeof cfg.ch[i].id, id);
    }
  }
}

// File-level checks before the channels: object, common fields, schema, type, array, count.
ConfigError check_head(JsonVariantConst root, const char *board_id, const Limits &limits, ConfigResult &r)
{
  if (!root.is<JsonObjectConst>())
  {
    return ConfigError::NotObject;
  }
  const JsonObjectConst o = root.as<JsonObjectConst>();
  r.file = check_file_fields(o, board_id);
  if (r.file == plugins::InstanceFileError::Ok && o["schema"].as<uint16_t>() != kSchema)
  {
    r.file = plugins::InstanceFileError::UnknownSchema;
  }
  if (r.file != plugins::InstanceFileError::Ok)
  {
    return ConfigError::File;
  }
  if (std::strcmp(o["type"].as<const char *>(), kPluginId) != 0)
  {
    return ConfigError::WrongType;
  }
  if (!o["channels"].is<JsonArrayConst>())
  {
    return ConfigError::ChannelsNotArray;
  }
  const std::size_t n = o["channels"].as<JsonArrayConst>().size();
  return n > limits.max_channels || n > kChannelCap ? ConfigError::TooMany : ConfigError::Ok;
}

} // namespace

// Reset in place: a temporary Config would take 4 KB of the caller's stack.
void config_defaults(Config &out)
{
  static_assert(std::is_trivially_destructible_v<Config>, "reset in place assumes no destructor");
  out.~Config();
  ::new (&out) Config();
  copy_text(out.name, sizeof out.name, kDefaultName);
}

// Order: head, every channel, duplicate ids, generated ids.
ConfigResult parse_config(JsonVariantConst root, const char *board_id, const Limits &limits, Config &out)
{
  ConfigResult r;
  r.error = check_head(root, board_id, limits, r);
  if (r.error != ConfigError::Ok)
  {
    return r;
  }
  const JsonObjectConst o = root.as<JsonObjectConst>();
  out.count = 0;
  copy_text(out.name, sizeof out.name, o["name"].as<const char *>());
  for (JsonVariantConst v : o["channels"].as<JsonArrayConst>())
  {
    r.channel = out.count;
    r.error = read_channel(v, out.ch[out.count]);
    const char *id = out.ch[out.count].id;
    if (r.error == ConfigError::Ok && id[0] != '\0' && find_channel(out, id) >= 0)
    {
      r.error = ConfigError::IdDuplicate;
    }
    if (r.error != ConfigError::Ok)
    {
      return r;
    }
    ++out.count;
  }
  generate_ids(out);
  r.channel = 0xFF;
  return r;
}

// First channel whose bus is not in the list or is switched off.
ConfigResult check_buses(const Config &cfg, const board_model::Rs485Bus *buses, uint8_t count)
{
  ConfigResult r;
  for (uint8_t i = 0; i < cfg.count; ++i)
  {
    const board_model::Rs485Bus *found = nullptr;
    for (uint8_t b = 0; b < count && buses != nullptr; ++b)
    {
      if (std::strcmp(buses[b].id, cfg.ch[i].bus) == 0)
      {
        found = &buses[b];
        break;
      }
    }
    if (found == nullptr || !found->enabled)
    {
      r.error = found == nullptr ? ConfigError::BusUnknown : ConfigError::BusOff;
      r.channel = i;
      return r;
    }
  }
  return r;
}

// Parse first: a file that does not parse has no buses to check.
ConfigResult restore_check(JsonVariantConst root, const char *board_id, const Limits &limits,
                           const board_model::Rs485Bus *buses, uint8_t count, Config &out)
{
  const ConfigResult r = parse_config(root, board_id, limits, out);
  return r.error != ConfigError::Ok ? r : check_buses(out, buses, count);
}

// Every field of every channel, in the file order.
void write_channels(const Config &cfg, JsonArray out)
{
  for (uint8_t i = 0; i < cfg.count; ++i)
  {
    const Channel &ch = cfg.ch[i];
    JsonObject o = out.add<JsonObject>();
    o["id"] = static_cast<const char *>(ch.id);
    o["name"] = static_cast<const char *>(ch.name);
    o["bus"] = static_cast<const char *>(ch.bus);
    o["dev"] = ch.dev;
    o["reg_type"] = reg_type_name(ch.reg_type);
    o["reg"] = ch.reg;
    o["data"] = data_name(ch.format.type);
    o["width"] = ch.format.width_bits;
    o["endian"] = endian_name(ch.format.endian);
    o["bit_width"] = ch.format.field_width;
    o["bit_pos"] = ch.format.field_pos;
    o["divisor"] = static_cast<const char *>(ch.divisor);
    o["period_ms"] = ch.period_ms;
    o["paused"] = ch.paused;
  }
}

// Common fields, then the channel array.
bool fill_config(const Config &cfg, const char *board_id, JsonDocument &scratch)
{
  scratch.clear();
  scratch["type"] = kPluginId;
  scratch["name"] = static_cast<const char *>(cfg.name);
  scratch["schema"] = kSchema;
  scratch["board"] = board_id;
  write_channels(cfg, scratch["channels"].to<JsonArray>());
  return !scratch.overflowed();
}

// The filled document serialised into `out` when it fits.
std::size_t write_config(const Config &cfg, const char *board_id, JsonDocument &scratch, char *out, std::size_t cap)
{
  if (!fill_config(cfg, board_id, scratch) || cap == 0 || measureJson(scratch) + 1 > cap)
  {
    return 0;
  }
  return serializeJson(scratch, out, cap);
}

// Bus, device, register and every format field (the parsed divisor follows its text).
bool work_equal(const Channel &a, const Channel &b)
{
  return std::strcmp(a.bus, b.bus) == 0 && a.dev == b.dev && a.reg_type == b.reg_type && a.reg == b.reg &&
         a.format.type == b.format.type && a.format.width_bits == b.format.width_bits &&
         a.format.endian == b.format.endian && a.format.field_width == b.format.field_width &&
         a.format.field_pos == b.format.field_pos && std::strcmp(a.divisor, b.divisor) == 0 &&
         a.period_ms == b.period_ms;
}

// Field by field (the structures have padding, so no memcmp).
bool config_equal(const Config &a, const Config &b)
{
  if (a.count != b.count || std::strcmp(a.name, b.name) != 0)
  {
    return false;
  }
  for (uint8_t i = 0; i < a.count; ++i)
  {
    const Channel &x = a.ch[i];
    const Channel &y = b.ch[i];
    if (std::strcmp(x.id, y.id) != 0 || std::strcmp(x.name, y.name) != 0 || x.paused != y.paused ||
        !work_equal(x, y))
    {
      return false;
    }
  }
  return true;
}

// Linear search of the `count` channels.
int find_channel(const Config &cfg, const char *id)
{
  for (uint8_t i = 0; i < cfg.count; ++i)
  {
    if (std::strcmp(cfg.ch[i].id, id) == 0)
    {
      return i;
    }
  }
  return -1;
}

// The MQTT id rule over these channels; kChannelCap + 1 suffixes always find a free id.
void make_channel_id(const char *name, const Config &cfg, char *out)
{
  const mqtt_model::IdTaken taken = [](const void *ctx, const char *id)
  { return find_channel(*static_cast<const Config *>(ctx), id) >= 0; };
  mqtt_model::make_unique_id(name, taken, &cfg, kChannelCap + 1, out);
}

// Table lookups; an index outside the table gives "".
const char *reg_type_name(RegisterType t)
{
  const auto i = static_cast<std::size_t>(t);
  return i < 4 ? kRegTypeNames[i] : "";
}

// See reg_type_name.
const char *data_name(DataType t)
{
  const auto i = static_cast<std::size_t>(t);
  return i < 3 ? kDataNames[i] : "";
}

// See reg_type_name.
const char *endian_name(Endianness e)
{
  const auto i = static_cast<std::size_t>(e);
  return i < 4 ? kEndianNames[i] : "";
}

// The bus names the build accepts (bus_id_valid; at most two, static_assert in bus_config.h).
constexpr const char *kBusInvalidText = board_model::kMaxRs485Buses == 1 ? "magistrala musi być rs485-1"
                                                                         : "magistrala musi być rs485-1 albo rs485-2";

// Polish texts (the page shows them next to the channel number), indexed by ConfigError.
constexpr const char *kErrorTexts[] = {
    "ok", // Ok
    "plik kanałów musi być obiektem JSON", // NotObject
    "błędne pola wspólne pliku (typ, nazwa, schemat, płytka)", // File
    "to nie jest plik wtyczki Modbus", // WrongType
    "brak listy kanałów", // ChannelsNotArray
    "za dużo kanałów Modbus", // TooMany
    "kanał musi być obiektem JSON", // ChannelNotObject
    "identyfikator kanału: 1–16 znaków a-z, 0-9, -", // IdInvalid
    "dwa kanały mają ten sam identyfikator", // IdDuplicate
    "nazwa kanału: najwyżej 32 bajty UTF-8, bez znaków sterujących", // NameInvalid
    kBusInvalidText,                                                 // BusInvalid
    "nie ma takiej magistrali RS485 – dodaj ją na stronie „Płytka”", // BusUnknown
    "magistrala RS485 jest wyłączona – włącz ją na stronie „Płytka”", // BusOff
    "adres urządzenia: 1–247", // DevInvalid
    "typ rejestru: coil, discrete, holding albo input", // RegTypeInvalid
    "adres rejestru: 0–65535 (wartość nie może wyjść poza 65535)", // RegInvalid
    "typ danych: unsigned, signed albo float", // DataInvalid
    "szerokość: 16, 32, 48 albo 64 bity", // WidthInvalid
    "kolejność bajtów: be_be, be_le, le_be albo le_le", // EndianInvalid
    "szerokość pola bitowego: 0–64", // BitWidthInvalid
    "pozycja pola bitowego: 0–63", // BitPosInvalid
    "dzielnik: liczba dziesiętna różna od zera", // DivisorInvalid
    "ten format wartości nie jest obsługiwany (float tylko 32/64 bity bez pola bitowego)", // FormatInvalid
    "okres: 0 albo 100–3600000 ms", // PeriodInvalid
    "wstrzymanie musi być wartością logiczną", // PausedInvalid
};
static_assert(sizeof kErrorTexts / sizeof kErrorTexts[0] == static_cast<std::size_t>(ConfigError::PausedInvalid) + 1,
              "one text per ConfigError");

// Table lookup; a value outside the table gives the general text.
const char *config_error_text(ConfigError error)
{
  const auto i = static_cast<std::size_t>(error);
  return i < sizeof kErrorTexts / sizeof kErrorTexts[0] ? kErrorTexts[i] : "błędna konfiguracja";
}

// TooMany names the board limit; the other errors have fixed texts.
const char *config_result_text(const ConfigResult &r, std::size_t max_channels, char *buf, std::size_t cap)
{
  if (r.error != ConfigError::TooMany || buf == nullptr || cap == 0)
  {
    return config_error_text(r.error);
  }
  std::snprintf(buf, cap, "za dużo kanałów Modbus: najwyżej %u na tej płytce",
                static_cast<unsigned>(max_channels));
  return buf;
}

} // namespace modbus_model
