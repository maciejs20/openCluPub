// Plugin buses of the board: factory configuration, files, the lists of the API and the claims of every bus.
// See bus_config.h.

#include "bus_config.h"
#include "plugin_text.h"

#include <cstdio>
#include <cstring>

namespace board_model
{
namespace
{

// Baud rates of the RS485 buses: docs/clu-plugins.md rule 10 ("one of eight speeds 1200-115200 b/s"), a rule of the
// plugin files, not the TransmissionSpeed list of the GATE Modbus object XML (gate_modbus_objects model_checks.h
// kSpeeds).  The two lists hold the same eight speeds by choice; each may change on its own.
constexpr uint32_t kBauds[] = {1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200};

// I2C clock range of an own bus.
constexpr uint32_t kI2cHzMin = 1000;
constexpr uint32_t kI2cHzMax = 1000000;

// 7-bit addresses a device may have (0x00-0x07 and 0x78-0x7F are reserved by the I2C standard).
constexpr uint8_t kI2cAddrFirst = 0x08;
constexpr uint8_t kI2cAddrLast = 0x77;

// Bus id of the board I2C bus in an expander file.
constexpr char kBoardBus[] = "board";

// File types.
constexpr char kRs485Type[] = "rs485";
constexpr char kI2cType[] = "i2c";
constexpr char kExpanderType[] = "pcf";

// API names of the parities and chips.
constexpr const char *kParityNames[] = {"none", "odd", "even"};
constexpr const char *kChipNames[] = {"", "pcf8574", "pcf8574a", "pcf8575"};

// Sets the error with a field path "<list>[<i>].<name>" (or "<list>" when name is nullptr).
BusResult error_at(BusError e, const char *list, int index, const char *name)
{
  BusResult r;
  r.error = e;
  if (index < 0)
  {
    std::snprintf(r.field, sizeof r.field, "%s", list);
  }
  else if (name == nullptr)
  {
    std::snprintf(r.field, sizeof r.field, "%s[%d]", list, index);
  }
  else
  {
    std::snprintf(r.field, sizeof r.field, "%s[%d].%s", list, index, name);
  }
  return r;
}

// Copies `text` into `out` (cap bytes); false when it is empty or does not fit (plugin_text.h copy_text).
bool copy_nonempty(const char *text, char *out, std::size_t cap)
{
  return text != nullptr && text[0] != '\0' && plugins::copy_text(out, cap, text);
}

// Reads a pin: an integer 0..254, or null (kNoGpio) when `nullable`.  Missing counts as null.
bool read_gpio(JsonVariantConst v, bool nullable, uint8_t &out)
{
  if (v.isNull())
  {
    out = kNoGpio;
    return nullable;
  }
  if (!v.is<int>() || v.as<int>() < 0 || v.as<int>() >= kNoGpio)
  {
    return false;
  }
  out = static_cast<uint8_t>(v.as<int>());
  return true;
}

// Writes a pin, null for kNoGpio.
void write_gpio(JsonObject o, const char *key, uint8_t gpio)
{
  if (gpio == kNoGpio)
  {
    o[key] = nullptr;
  }
  else
  {
    o[key] = gpio;
  }
}

// Checks type, schema and board of a bus file.
BusError check_file(JsonObjectConst o, const char *type, const char *board_id)
{
  const char *t = o["type"].is<const char *>() ? o["type"].as<const char *>() : nullptr;
  const char *board = o["board"].is<const char *>() ? o["board"].as<const char *>() : nullptr;
  if (t == nullptr || std::strcmp(t, type) != 0 || !o["schema"].is<uint16_t>() ||
      o["schema"].as<uint16_t>() != kBusFileSchema || board == nullptr)
  {
    return BusError::FileFields;
  }
  return std::strcmp(board, board_id) == 0 ? BusError::Ok : BusError::OtherBoard;
}

// Writes type, schema and board.
void write_file_fields(JsonDocument &doc, const char *type, const char *board_id)
{
  doc.clear();
  doc["type"] = type;
  doc["schema"] = kBusFileSchema;
  doc["board"] = board_id;
}

// Serialises `doc` into `out`; 0 when it does not fit.
std::size_t finish(JsonDocument &doc, char *out, std::size_t cap)
{
  if (doc.overflowed())
  {
    return 0;
  }
  return plugins::serialize_fit(doc, out, cap);
}

// "uart": 1..254 or "board".
bool read_uart(JsonVariantConst v, uint8_t &out)
{
  if (v.is<const char *>() && std::strcmp(v.as<const char *>(), kBoardBus) == 0)
  {
    out = kUartBoard;
    return true;
  }
  if (!v.is<int>() || v.as<int>() < 0 || v.as<int>() >= kUartBoard)
  {
    return false;
  }
  out = static_cast<uint8_t>(v.as<int>());
  return true;
}

// Baud rate of the list (rule 10).
bool baud_ok(JsonVariantConst v)
{
  if (!v.is<uint32_t>())
  {
    return false;
  }
  for (const uint32_t b : kBauds)
  {
    if (b == v.as<uint32_t>())
    {
      return true;
    }
  }
  return false;
}

// "parity": "none" / "odd" / "even".
bool read_parity(JsonVariantConst v, Parity &out)
{
  for (uint8_t i = 0; i < 3 && v.is<const char *>(); ++i)
  {
    if (std::strcmp(v.as<const char *>(), kParityNames[i]) == 0)
    {
      out = static_cast<Parity>(i);
      return true;
    }
  }
  return false;
}

// "stop": 1, 1.5 or 2.
bool read_stop(JsonVariantConst v, StopBits &out)
{
  if (!v.is<float>())
  {
    return false;
  }
  const float s = v.as<float>();
  out = s == 1.0f ? StopBits::One : s == 1.5f ? StopBits::OneHalf : StopBits::Two;
  return s == 1.0f || s == 1.5f || s == 2.0f;
}

// Fields of an RS485 bus (file or list entry); `index` for the field path.
BusResult read_rs485(JsonObjectConst o, int index, Rs485Bus &b)
{
  const char *list = "rs485";
  const char *name = o["name"].is<const char *>() ? o["name"].as<const char *>() : "RS485";
  if (!copy_nonempty(name, b.name, sizeof b.name))
  {
    return error_at(BusError::Name, list, index, "name");
  }
  if (!o["enabled"].is<bool>())
  {
    return error_at(BusError::Enabled, list, index, "enabled");
  }
  b.enabled = o["enabled"].as<bool>();
  if (!read_uart(o["uart"], b.uart))
  {
    return error_at(BusError::Uart, list, index, "uart");
  }
  const bool board = b.uart == kUartBoard;
  // The board UART uses the transceiver's own lines: no GPIO is given.
  if (!read_gpio(o["tx"], board, b.tx) || (board && b.tx != kNoGpio))
  {
    return error_at(BusError::Gpio, list, index, "tx");
  }
  if (!read_gpio(o["rx"], board, b.rx) || (board && b.rx != kNoGpio))
  {
    return error_at(BusError::Gpio, list, index, "rx");
  }
  if (!read_gpio(o["de"], true, b.de) || (board && b.de != kNoGpio))
  {
    return error_at(BusError::Gpio, list, index, "de");
  }
  if (!baud_ok(o["baud"]))
  {
    return error_at(BusError::Baud, list, index, "baud");
  }
  b.baud = o["baud"].as<uint32_t>();
  if (!read_parity(o["parity"], b.parity))
  {
    return error_at(BusError::Parity, list, index, "parity");
  }
  if (!read_stop(o["stop"], b.stop))
  {
    return error_at(BusError::Stop, list, index, "stop");
  }
  return BusResult{};
}

// Writes the fields of an RS485 bus.
void put_rs485(JsonObject o, const Rs485Bus &b)
{
  o["name"] = static_cast<const char *>(b.name);
  o["enabled"] = b.enabled;
  if (b.uart == kUartBoard)
  {
    o["uart"] = kBoardBus;
  }
  else
  {
    o["uart"] = b.uart;
  }
  write_gpio(o, "tx", b.tx);
  write_gpio(o, "rx", b.rx);
  write_gpio(o, "de", b.de);
  o["baud"] = b.baud;
  o["parity"] = kParityNames[static_cast<uint8_t>(b.parity)];
  if (b.stop == StopBits::OneHalf)
  {
    o["stop"] = 1.5;
  }
  else
  {
    o["stop"] = b.stop == StopBits::One ? 1 : 2;
  }
}

// Id and enabled flag of bus entry `index` of `list` ("i2c", "onewire"): the first fields of every bus entry.
BusResult read_bus_head(JsonObjectConst o, const char *list, int index, char *id, std::size_t id_cap, bool &enabled)
{
  if (!copy_nonempty(o["id"].is<const char *>() ? o["id"].as<const char *>() : nullptr, id, id_cap))
  {
    return error_at(BusError::Id, list, index, "id");
  }
  if (!o["enabled"].is<bool>())
  {
    return error_at(BusError::Enabled, list, index, "enabled");
  }
  enabled = o["enabled"].as<bool>();
  return BusResult{};
}

// Fields of an own I2C bus.
BusResult read_i2c(JsonObjectConst o, int index, I2cBus &b)
{
  const char *list = "i2c";
  const BusResult h = read_bus_head(o, list, index, b.id, sizeof b.id, b.enabled);
  if (h.error != BusError::Ok)
  {
    return h;
  }
  if (!read_gpio(o["sda"], false, b.sda))
  {
    return error_at(BusError::Gpio, list, index, "sda");
  }
  if (!read_gpio(o["scl"], false, b.scl))
  {
    return error_at(BusError::Gpio, list, index, "scl");
  }
  if (!o["hz"].is<uint32_t>() || o["hz"].as<uint32_t>() < kI2cHzMin || o["hz"].as<uint32_t>() > kI2cHzMax)
  {
    return error_at(BusError::Hz, list, index, "hz");
  }
  b.hz = o["hz"].as<uint32_t>();
  return BusResult{};
}

// Writes an own I2C bus.
void put_i2c(JsonObject o, const I2cBus &b)
{
  o["id"] = static_cast<const char *>(b.id);
  o["enabled"] = b.enabled;
  write_gpio(o, "sda", b.sda);
  write_gpio(o, "scl", b.scl);
  o["hz"] = b.hz;
}

// True when `bus` is "board" or the id of an own I2C bus of `cfg`.
bool expander_bus_ok(const char *bus, const BusesConfig &cfg)
{
  if (std::strcmp(bus, kBoardBus) == 0)
  {
    return true;
  }
  for (uint8_t i = 0; i < cfg.i2c_count; ++i)
  {
    if (std::strcmp(cfg.i2c[i].id, bus) == 0)
    {
      return true;
    }
  }
  return false;
}

// "chip": "pcf8574" / "pcf8574a" / "pcf8575".
bool read_chip(JsonVariantConst v, I2cChip &out)
{
  for (uint8_t i = 1; i < 4 && v.is<const char *>(); ++i)
  {
    if (std::strcmp(v.as<const char *>(), kChipNames[i]) == 0)
    {
      out = static_cast<I2cChip>(i);
      return true;
    }
  }
  return false;
}

// Fields of an expander; the bus is checked against the own buses of `cfg`.
BusResult read_expander(JsonObjectConst o, int index, const BusesConfig &cfg, Expander &e)
{
  const char *list = "expanders";
  const char *name = o["name"].is<const char *>() ? o["name"].as<const char *>() : nullptr;
  if (!copy_nonempty(name, e.name, sizeof e.name))
  {
    return error_at(BusError::Name, list, index, "name");
  }
  if (!read_chip(o["chip"], e.chip))
  {
    return error_at(BusError::Chip, list, index, "chip");
  }
  const char *bus = o["bus"].is<const char *>() ? o["bus"].as<const char *>() : nullptr;
  if (!copy_nonempty(bus, e.bus, sizeof e.bus) || !expander_bus_ok(e.bus, cfg))
  {
    return error_at(BusError::Bus, list, index, "bus");
  }
  const JsonVariantConst addr = o["addr"];
  if (!addr.is<int>() || addr.as<int>() < kI2cAddrFirst || addr.as<int>() > kI2cAddrLast)
  {
    return error_at(BusError::Addr, list, index, "addr");
  }
  e.addr = static_cast<uint8_t>(addr.as<int>());
  if (!read_gpio(o["int"], true, e.int_gpio))
  {
    return error_at(BusError::Gpio, list, index, "int");
  }
  return BusResult{};
}

// Writes an expander.
void put_expander(JsonObject o, const Expander &e)
{
  o["name"] = static_cast<const char *>(e.name);
  o["chip"] = kChipNames[static_cast<uint8_t>(e.chip)];
  o["bus"] = static_cast<const char *>(e.bus);
  o["addr"] = e.addr;
  write_gpio(o, "int", e.int_gpio);
}

// Fields of a 1-Wire bus entry.
BusResult read_onewire(JsonObjectConst o, int index, OneWireBus &b)
{
  const char *list = "onewire";
  const BusResult h = read_bus_head(o, list, index, b.id, sizeof b.id, b.enabled);
  if (h.error != BusError::Ok)
  {
    return h;
  }
  if (!read_gpio(o["gpio"], !b.enabled, b.gpio))
  {
    return error_at(BusError::Gpio, list, index, "gpio");
  }
  return BusResult{};
}

// Checks that the ids of `n` entries of stride `T` are unique; index of the first repeat or -1.
template <typename T> int repeated_id(const T *items, uint8_t n)
{
  for (uint8_t i = 0; i < n; ++i)
  {
    for (uint8_t k = 0; k < i; ++k)
    {
      if (std::strcmp(items[i].id, items[k].id) == 0)
      {
        return i;
      }
    }
  }
  return -1;
}

// Shape of one list of the body: an array of at most `cap` entries; `present` false when the key is missing.
BusResult list_shape(JsonVariantConst v, const char *list, uint8_t cap, bool &present)
{
  present = !v.isNull();
  if (!present)
  {
    return BusResult{};
  }
  if (!v.is<JsonArrayConst>())
  {
    return error_at(BusError::NotArray, list, -1, nullptr);
  }
  if (v.as<JsonArrayConst>().size() > cap)
  {
    return error_at(BusError::TooMany, list, -1, nullptr);
  }
  return BusResult{};
}

// Entry `i` of a list as an object, or an error.
BusResult entry_object(JsonVariantConst v, const char *list, int i, JsonObjectConst &out)
{
  if (!v.is<JsonObjectConst>())
  {
    return error_at(BusError::NotObject, list, i, nullptr);
  }
  out = v.as<JsonObjectConst>();
  return BusResult{};
}

// "onewire" list of the body.
BusResult body_onewire(JsonVariantConst v, BusesConfig &out)
{
  bool present = false;
  BusResult r = list_shape(v, "onewire", kMaxOneWireBuses, present);
  if (r.error != BusError::Ok || !present)
  {
    return r;
  }
  out.onewire_count = 0;
  for (const JsonVariantConst item : v.as<JsonArrayConst>())
  {
    JsonObjectConst o;
    OneWireBus b;
    r = entry_object(item, "onewire", out.onewire_count, o);
    if (r.error == BusError::Ok)
    {
      r = read_onewire(o, out.onewire_count, b);
    }
    if (r.error != BusError::Ok)
    {
      return r;
    }
    out.onewire[out.onewire_count++] = b;
  }
  const int rep = repeated_id(out.onewire, out.onewire_count);
  return rep < 0 ? BusResult{} : error_at(BusError::Id, "onewire", rep, "id");
}

// "rs485" list of the body; ids follow the position.
BusResult body_rs485(JsonVariantConst v, BusesConfig &out)
{
  bool present = false;
  BusResult r = list_shape(v, "rs485", kMaxRs485Buses, present);
  if (r.error != BusError::Ok || !present)
  {
    return r;
  }
  out.rs485_count = 0;
  for (const JsonVariantConst item : v.as<JsonArrayConst>())
  {
    JsonObjectConst o;
    Rs485Bus b;
    r = entry_object(item, "rs485", out.rs485_count, o);
    if (r.error == BusError::Ok)
    {
      r = read_rs485(o, out.rs485_count, b);
    }
    if (r.error != BusError::Ok)
    {
      return r;
    }
    std::snprintf(b.id, sizeof b.id, "rs485-%u", static_cast<unsigned>(out.rs485_count + 1));
    out.rs485[out.rs485_count++] = b;
  }
  return BusResult{};
}

// "i2c" list of the body.
BusResult body_i2c(JsonVariantConst v, BusesConfig &out)
{
  bool present = false;
  BusResult r = list_shape(v, "i2c", kMaxI2cBuses, present);
  if (r.error != BusError::Ok || !present)
  {
    return r;
  }
  out.i2c_count = 0;
  for (const JsonVariantConst item : v.as<JsonArrayConst>())
  {
    JsonObjectConst o;
    I2cBus b;
    r = entry_object(item, "i2c", out.i2c_count, o);
    if (r.error == BusError::Ok)
    {
      r = read_i2c(o, out.i2c_count, b);
    }
    if (r.error != BusError::Ok)
    {
      return r;
    }
    out.i2c[out.i2c_count++] = b;
  }
  const int rep = repeated_id(out.i2c, out.i2c_count);
  return rep < 0 ? BusResult{} : error_at(BusError::Id, "i2c", rep, "id");
}

// "expanders" list of the body (after "i2c": the bus names an own bus); ids follow the position.
BusResult body_expanders(JsonVariantConst v, BusesConfig &out)
{
  bool present = false;
  BusResult r = list_shape(v, "expanders", kMaxExpanders, present);
  if (r.error != BusError::Ok)
  {
    return r;
  }
  if (!present)
  {
    // The kept list must still name existing buses after an "i2c" list replaced the saved one.
    for (uint8_t i = 0; i < out.expander_count; ++i)
    {
      if (!expander_bus_ok(out.expanders[i].bus, out))
      {
        return error_at(BusError::Bus, "expanders", i, "bus");
      }
    }
    return r;
  }
  // The channels belong to the position (pcf<n>); the old list is overwritten entry by entry below.
  plugins::PcfChannels kept[kMaxExpanders];
  const uint8_t old_count = out.expander_count;
  for (uint8_t i = 0; i < old_count; ++i)
  {
    kept[i] = out.expanders[i].channels;
  }
  out.expander_count = 0;
  for (const JsonVariantConst item : v.as<JsonArrayConst>())
  {
    JsonObjectConst o;
    Expander e;
    r = entry_object(item, "expanders", out.expander_count, o);
    if (r.error == BusError::Ok)
    {
      r = read_expander(o, out.expander_count, out, e);
    }
    if (r.error != BusError::Ok)
    {
      return r;
    }
    std::snprintf(e.id, sizeof e.id, "pcf%u", static_cast<unsigned>(out.expander_count + 1));
    if (out.expander_count < old_count)
    {
      e.channels = kept[out.expander_count];
      plugins::pcf_clamp_channels(plugins::pcf_chip_channels(e.chip), e.channels);
    }
    out.expanders[out.expander_count++] = e;
  }
  return BusResult{};
}

// Starts a new group of `set`; false when full.
bool begin_group(ClaimSet &set, const char *plugin, ClaimList list, uint8_t index, bool esp32)
{
  if (set.group_count >= kMaxClaimGroups)
  {
    return false;
  }
  ResourceClaims &g = set.groups[set.group_count];
  g.plugin = plugin;
  g.claims = &set.claims[set.claim_count];
  g.count = 0;
  g.esp32 = esp32;
  set.list[set.group_count] = list;
  set.index[set.group_count] = index;
  ++set.group_count;
  return true;
}

// Adds a claim to the last group; false when full.
bool add_claim(ClaimSet &set, const Claim &c)
{
  if (set.claim_count >= kMaxClaims || set.group_count == 0)
  {
    return false;
  }
  set.claims[set.claim_count++] = c;
  ++set.groups[set.group_count - 1].count;
  return true;
}

// Pin claim helper; a pin of kNoGpio claims nothing.
bool add_pin(ClaimSet &set, uint8_t gpio, PinUse use, bool active, uint8_t bus, const char *label)
{
  if (gpio == kNoGpio)
  {
    return true;
  }
  Claim c;
  c.kind = ClaimKind::Pin;
  c.a = gpio;
  c.use = use;
  c.active = active;
  c.bus = bus;
  c.label = label;
  return add_claim(set, c);
}

// Resource claim helper (not a pin).
bool add_res(ClaimSet &set, ClaimKind kind, uint8_t a, uint8_t b, I2cChip chip, bool active)
{
  Claim c;
  c.kind = kind;
  c.a = a;
  c.b = b;
  c.chip = chip;
  c.active = active;
  return add_claim(set, c);
}

// Claims of the 1-Wire buses: the pin (labelled with the bus id) and an RMT pair each.
bool add_onewire(const BusesConfig &cfg, ClaimSet &set)
{
  for (uint8_t i = 0; i < cfg.onewire_count; ++i)
  {
    const OneWireBus &b = cfg.onewire[i];
    if (!begin_group(set, "onewire", ClaimList::OneWire, i, false) ||
        !add_pin(set, b.gpio, PinUse::OneWire, b.enabled, i, b.id) ||
        !add_res(set, ClaimKind::RmtPair, i, 0, I2cChip::Any, b.enabled))
    {
      return false;
    }
  }
  return true;
}

// Claims of the RS485 buses: UART unit, TX, RX, DE.
bool add_rs485(const BusesConfig &cfg, ClaimSet &set)
{
  for (uint8_t i = 0; i < cfg.rs485_count; ++i)
  {
    const Rs485Bus &b = cfg.rs485[i];
    if (!begin_group(set, b.id, ClaimList::Rs485, i, false) ||
        !add_res(set, ClaimKind::Uart, b.uart, 0, I2cChip::Any, b.enabled) ||
        !add_pin(set, b.tx, PinUse::UartTx, b.enabled, 0, nullptr) ||
        !add_pin(set, b.rx, PinUse::UartRx, b.enabled, 0, nullptr) ||
        !add_pin(set, b.de, PinUse::UartDe, b.enabled, 0, nullptr))
    {
      return false;
    }
  }
  return true;
}

// Claims of the own I2C buses (controller = position) and the expanders (address on their bus, interrupt pin).
bool add_i2c(const BusesConfig &cfg, ClaimSet &set)
{
  for (uint8_t i = 0; i < cfg.i2c_count; ++i)
  {
    const I2cBus &b = cfg.i2c[i];
    if (!begin_group(set, "i2c", ClaimList::I2c, i, false) ||
        !add_res(set, ClaimKind::I2cController, i, 0, I2cChip::Any, b.enabled) ||
        !add_pin(set, b.sda, PinUse::I2cSda, b.enabled, i, b.id) ||
        !add_pin(set, b.scl, PinUse::I2cScl, b.enabled, i, b.id))
    {
      return false;
    }
  }
  for (uint8_t i = 0; i < cfg.expander_count; ++i)
  {
    const Expander &e = cfg.expanders[i];
    uint8_t bus = kI2cBusBoard;
    for (uint8_t k = 0; k < cfg.i2c_count; ++k)
    {
      bus = std::strcmp(cfg.i2c[k].id, e.bus) == 0 ? k : bus;
    }
    if (!begin_group(set, e.id, ClaimList::Expander, i, false) ||
        !add_res(set, ClaimKind::I2cAddr, bus, e.addr, e.chip, true) ||
        !add_pin(set, e.int_gpio, PinUse::ExpanderInt, true, 0, nullptr))
    {
      return false;
    }
  }
  return true;
}

// Field name of a claim within its entry.
const char *claim_field_name(const Claim &c)
{
  switch (c.kind)
  {
  case ClaimKind::Uart: return "uart";
  case ClaimKind::I2cAddr: return "addr";
  case ClaimKind::I2cController: return "sda";
  case ClaimKind::RmtPair: return "gpio";
  case ClaimKind::Pin: break;
  }
  return c.use == PinUse::OneWire ? "gpio" : pin_use_name(c.use);
}

// API name of a list.
const char *list_name(ClaimList list)
{
  switch (list)
  {
  case ClaimList::Esp32: return "esp32";
  case ClaimList::OneWire: return "onewire";
  case ClaimList::Rs485: return "rs485";
  case ClaimList::I2c: return "i2c";
  case ClaimList::Expander: return "expanders";
  }
  return "";
}

} // namespace

// The default buses of the spec, with the defaults of each kind (9600 8N1, 100 kHz).
void buses_defaults(const BoardSpec &spec, BusesConfig &out)
{
  out = BusesConfig{};
  for (uint8_t i = 0; i < spec.default_bus_count; ++i)
  {
    const DefaultBus &d = spec.default_buses[i];
    if (d.kind == BusKind::OneWire && out.onewire_count < kMaxOneWireBuses)
    {
      OneWireBus &b = out.onewire[out.onewire_count++];
      std::snprintf(b.id, sizeof b.id, "%s", d.id);
      b.enabled = d.enabled;
      b.gpio = d.pin_a;
    }
    else if (d.kind == BusKind::Uart && out.rs485_count < kMaxRs485Buses)
    {
      Rs485Bus &b = out.rs485[out.rs485_count++];
      std::snprintf(b.id, sizeof b.id, "rs485-%u", static_cast<unsigned>(out.rs485_count));
      std::snprintf(b.name, sizeof b.name, "RS485");
      b.enabled = d.enabled;
      b.uart = d.unit;
      b.tx = d.pin_a;
      b.rx = d.pin_b;
      b.de = d.pin_c;
    }
    else if (d.kind == BusKind::I2c && out.i2c_count < kMaxI2cBuses)
    {
      I2cBus &b = out.i2c[out.i2c_count++];
      std::snprintf(b.id, sizeof b.id, "%s", d.id);
      b.enabled = d.enabled;
      b.sda = d.pin_a;
      b.scl = d.pin_b;
    }
  }
}

// Entry 0 present and enabled.
bool rs485_first_enabled(const BusesConfig &cfg)
{
  return cfg.rs485_count > 0 && cfg.rs485[0].enabled;
}

// Entry 0 of the defaults (or the stored entry 0 without one), enabled, in place of a missing or disabled entry 0.
bool force_first_rs485(const BusesConfig &defaults, BusesConfig &cfg)
{
  if (rs485_first_enabled(cfg) || (defaults.rs485_count == 0 && cfg.rs485_count == 0))
  {
    return false;
  }
  if (defaults.rs485_count > 0)
  {
    cfg.rs485[0] = defaults.rs485[0];
  }
  cfg.rs485[0].enabled = true;
  if (cfg.rs485_count == 0)
  {
    cfg.rs485_count = 1;
  }
  return true;
}

// One RS485 entry present in both or in none, with the same fields.
bool rs485_entry_equal(const BusesConfig &a, const BusesConfig &b, uint8_t i)
{
  const bool in_a = i < a.rs485_count;
  if (in_a != (i < b.rs485_count))
  {
    return false;
  }
  if (!in_a)
  {
    return true;
  }
  const Rs485Bus &x = a.rs485[i];
  const Rs485Bus &y = b.rs485[i];
  return std::strcmp(x.name, y.name) == 0 && x.enabled == y.enabled && x.uart == y.uart && x.tx == y.tx &&
         x.rx == y.rx && x.de == y.de && x.baud == y.baud && x.parity == y.parity && x.stop == y.stop;
}

// One expander entry present in both or in none, with the same fields.
bool expander_entry_equal(const BusesConfig &a, const BusesConfig &b, uint8_t i)
{
  const bool in_a = i < a.expander_count;
  if (in_a != (i < b.expander_count))
  {
    return false;
  }
  if (!in_a)
  {
    return true;
  }
  const Expander &x = a.expanders[i];
  const Expander &y = b.expanders[i];
  return std::strcmp(x.name, y.name) == 0 && x.chip == y.chip && std::strcmp(x.bus, y.bus) == 0 && x.addr == y.addr &&
         x.int_gpio == y.int_gpio && plugins::pcf_channels_equal(x.channels, y.channels);
}

// Same count and the same buses in order.
bool i2c_list_equal(const BusesConfig &a, const BusesConfig &b)
{
  if (a.i2c_count != b.i2c_count)
  {
    return false;
  }
  for (uint8_t i = 0; i < a.i2c_count; ++i)
  {
    const I2cBus &x = a.i2c[i];
    const I2cBus &y = b.i2c[i];
    if (std::strcmp(x.id, y.id) != 0 || x.enabled != y.enabled || x.sda != y.sda || x.scl != y.scl || x.hz != y.hz)
    {
      return false;
    }
  }
  return true;
}

// Compares the used entries only (padding and unused slots are not compared).
bool buses_equal(const BusesConfig &a, const BusesConfig &b)
{
  if (a.onewire_count != b.onewire_count || a.rs485_count != b.rs485_count || a.expander_count != b.expander_count ||
      !i2c_list_equal(a, b))
  {
    return false;
  }
  for (uint8_t i = 0; i < a.onewire_count; ++i)
  {
    const OneWireBus &x = a.onewire[i];
    const OneWireBus &y = b.onewire[i];
    if (std::strcmp(x.id, y.id) != 0 || x.enabled != y.enabled || x.gpio != y.gpio)
    {
      return false;
    }
  }
  for (uint8_t i = 0; i < kMaxRs485Buses; ++i)
  {
    if (!rs485_entry_equal(a, b, i))
    {
      return false;
    }
  }
  for (uint8_t i = 0; i < kMaxExpanders; ++i)
  {
    if (!expander_entry_equal(a, b, i))
    {
      return false;
    }
  }
  return true;
}

// Texts of the web page (Polish) in BusError order; the rule 10 texts as in docs/clu-plugins.md 4.3.
constexpr const char *kBusErrorTexts[] = {
  "ok",
  "wpis musi być obiektem JSON",
  "błędne pola pliku (typ, wersja, płytka)",
  "plik z innej płytki",
  "lista musi być tablicą",
  "za dużo wpisów",
  "brak albo powtórzony identyfikator",
  "pole „enabled” musi być true albo false",
  "błędny numer GPIO",
  "UART: numer albo „board”",
  "prędkość: 1200–115200 b/s",
  "nieznana parzystość",
  "nieznana liczba bitów stopu",
  "nazwa: 1–32 znaki",
  "częstotliwość I2C: 1000–1000000 Hz",
  "nieznany układ ekspandera",
  "nieznana magistrala I2C",
  "adres I2C: 0x08–0x77",
  "błędne kanały ekspandera",
};
static_assert(sizeof kBusErrorTexts / sizeof kBusErrorTexts[0] == static_cast<size_t>(BusError::Channels) + 1,
              "kBusErrorTexts must name every BusError");

// Table lookup; "błędna konfiguracja" outside the enum.
const char *bus_error_text(BusError error)
{
  const auto i = static_cast<size_t>(error);
  return i < sizeof kBusErrorTexts / sizeof kBusErrorTexts[0] ? kBusErrorTexts[i] : "błędna konfiguracja";
}

// Common fields first, then the bus fields.
BusResult parse_rs485_file(JsonVariantConst root, const char *board_id, const char *id, Rs485Bus &out)
{
  if (!root.is<JsonObjectConst>())
  {
    return error_at(BusError::NotObject, "rs485", -1, nullptr);
  }
  const BusError fe = check_file(root.as<JsonObjectConst>(), kRs485Type, board_id);
  if (fe != BusError::Ok)
  {
    return error_at(fe, "rs485", -1, nullptr);
  }
  out = Rs485Bus{};
  std::snprintf(out.id, sizeof out.id, "%s", id);
  return read_rs485(root.as<JsonObjectConst>(), 0, out);
}

// type, schema, board, then the bus fields.
std::size_t write_rs485_file(const Rs485Bus &bus, const char *board_id, JsonDocument &scratch, char *out,
                             std::size_t cap)
{
  write_file_fields(scratch, kRs485Type, board_id);
  put_rs485(scratch.as<JsonObject>(), bus);
  return finish(scratch, out, cap);
}

// "buses" array of the I2C file.
BusResult parse_i2c_file(JsonVariantConst root, const char *board_id, BusesConfig &out)
{
  if (!root.is<JsonObjectConst>())
  {
    return error_at(BusError::NotObject, "i2c", -1, nullptr);
  }
  const BusError fe = check_file(root.as<JsonObjectConst>(), kI2cType, board_id);
  if (fe != BusError::Ok)
  {
    return error_at(fe, "i2c", -1, nullptr);
  }
  return body_i2c(root["buses"].isNull() ? JsonVariantConst() : root["buses"], out);
}

// type, schema, board, buses.
std::size_t write_i2c_file(const BusesConfig &cfg, const char *board_id, JsonDocument &scratch, char *out,
                           std::size_t cap)
{
  write_file_fields(scratch, kI2cType, board_id);
  JsonArray buses = scratch["buses"].to<JsonArray>();
  for (uint8_t i = 0; i < cfg.i2c_count; ++i)
  {
    put_i2c(buses.add<JsonObject>(), cfg.i2c[i]);
  }
  return finish(scratch, out, cap);
}

// Common fields first, then the expander fields.
BusResult parse_expander_file(JsonVariantConst root, const char *board_id, const char *id, const BusesConfig &i2c,
                              Expander &out)
{
  if (!root.is<JsonObjectConst>())
  {
    return error_at(BusError::NotObject, "expanders", -1, nullptr);
  }
  const BusError fe = check_file(root.as<JsonObjectConst>(), kExpanderType, board_id);
  if (fe != BusError::Ok)
  {
    return error_at(fe, "expanders", -1, nullptr);
  }
  out = Expander{};
  std::snprintf(out.id, sizeof out.id, "%s", id);
  BusResult r = read_expander(root.as<JsonObjectConst>(), 0, i2c, out);
  if (r.error != BusError::Ok)
  {
    return r;
  }
  const plugins::PcfChannelsResult ch =
      plugins::pcf_parse_channels(root["channels"], plugins::pcf_chip_channels(out.chip), out.channels);
  return ch.ok ? r : error_at(BusError::Channels, "expanders", 0, "channels");
}

// type, schema, board, then the expander fields.
std::size_t write_expander_file(const Expander &e, const char *board_id, JsonDocument &scratch, char *out,
                                std::size_t cap)
{
  write_file_fields(scratch, kExpanderType, board_id);
  put_expander(scratch.as<JsonObject>(), e);
  const plugins::PcfChannels off{};
  if (!plugins::pcf_channels_equal(e.channels, off))
  {
    plugins::pcf_write_channels(scratch["channels"].to<JsonObject>(), plugins::pcf_chip_channels(e.chip), e.channels);
  }
  return finish(scratch, out, cap);
}

// The lists in the body format (RS485 and expanders with their position id).
void buses_to_json(JsonObject buses, const BusesConfig &cfg)
{
  JsonArray ow = buses["onewire"].to<JsonArray>();
  for (uint8_t i = 0; i < cfg.onewire_count; ++i)
  {
    JsonObject o = ow.add<JsonObject>();
    o["id"] = static_cast<const char *>(cfg.onewire[i].id);
    o["enabled"] = cfg.onewire[i].enabled;
    write_gpio(o, "gpio", cfg.onewire[i].gpio);
  }
  JsonArray rs = buses["rs485"].to<JsonArray>();
  for (uint8_t i = 0; i < cfg.rs485_count; ++i)
  {
    JsonObject o = rs.add<JsonObject>();
    o["id"] = static_cast<const char *>(cfg.rs485[i].id);
    put_rs485(o, cfg.rs485[i]);
  }
  JsonArray i2c = buses["i2c"].to<JsonArray>();
  for (uint8_t i = 0; i < cfg.i2c_count; ++i)
  {
    put_i2c(i2c.add<JsonObject>(), cfg.i2c[i]);
  }
  JsonArray ex = buses["expanders"].to<JsonArray>();
  for (uint8_t i = 0; i < cfg.expander_count; ++i)
  {
    JsonObject o = ex.add<JsonObject>();
    o["id"] = static_cast<const char *>(cfg.expanders[i].id);
    put_expander(o, cfg.expanders[i]);
  }
}

// Order: onewire, rs485, i2c, expanders (the expanders name the I2C buses of the result).
BusResult parse_buses_body(JsonVariantConst root, BusesConfig &out)
{
  if (!root.is<JsonObjectConst>())
  {
    return error_at(BusError::NotObject, "buses", -1, nullptr);
  }
  BusResult r = body_onewire(root["onewire"], out);
  if (r.error == BusError::Ok)
  {
    r = body_rs485(root["rs485"], out);
  }
  if (r.error == BusError::Ok)
  {
    r = body_i2c(root["i2c"], out);
  }
  if (r.error == BusError::Ok)
  {
    r = body_expanders(root["expanders"], out);
  }
  return r;
}

// One group "esp32" with every channel that is not off.
bool claims_add_esp32(const plugins::Esp32Config &esp, ClaimSet &set)
{
  if (!begin_group(set, plugins::kEsp32PluginId, ClaimList::Esp32, 0, true))
  {
    return false;
  }
  for (uint8_t i = 0; i < esp.count; ++i)
  {
    const plugins::Esp32Mode mode = plugins::esp32_mode(esp.ch[i]);
    if (mode == plugins::Esp32Mode::Off)
    {
      continue;
    }
    const PinUse use = mode == plugins::Esp32Mode::Dout ? PinUse::Dout
                       : mode == plugins::Esp32Mode::Ain ? PinUse::Ain
                                                         : PinUse::Din;
    if (!add_pin(set, esp.ch[i].gpio, use, true, 0, esp.ch[i].id))
    {
      return false;
    }
  }
  return true;
}

// 1-Wire, RS485, then I2C with its expanders.
bool claims_add_buses(const BusesConfig &cfg, ClaimSet &set)
{
  return add_onewire(cfg, set) && add_rs485(cfg, set) && add_i2c(cfg, set);
}

// "<list>[<index>].<field>"; a count error names the entry.
void claim_field(const ClaimSet &set, const AllocResult &r, char *out, std::size_t cap)
{
  if (cap == 0)
  {
    return;
  }
  out[0] = '\0';
  if (r.plugin >= set.group_count || set.list[r.plugin] == ClaimList::Esp32)
  {
    return;
  }
  const ResourceClaims &g = set.groups[r.plugin];
  const char *list = list_name(set.list[r.plugin]);
  const unsigned index = set.index[r.plugin];
  if (r.error == AllocError::TooManyBuses && r.count != BusCount::I2c && r.count != BusCount::OneWire)
  {
    std::snprintf(out, cap, "%s[%u]", list, index);
    return;
  }
  if (r.claim < g.count)
  {
    std::snprintf(out, cap, "%s[%u].%s", list, index, claim_field_name(g.claims[r.claim]));
  }
}

// Each kind: the smaller of the board's most and what the build's plugins can run.
ResourceLimits build_limits(const BoardSpec &spec, uint8_t uart_plugins, uint8_t onewire_plugins,
                            uint8_t i2c_plugins, uint8_t expander_plugins)
{
  ResourceLimits l;
  l.uart = uart_plugins < spec.bus_max.uart ? uart_plugins : spec.bus_max.uart;
  l.onewire = onewire_plugins < spec.bus_max.onewire ? onewire_plugins : spec.bus_max.onewire;
  l.i2c = i2c_plugins < spec.bus_max.i2c_own ? i2c_plugins : spec.bus_max.i2c_own;
  l.expanders = expander_plugins;
  return l;
}

// A fresh default entry with only its positional id.
void rs485_placeholder(uint8_t index, Rs485Bus &out)
{
  out = Rs485Bus{};
  std::snprintf(out.id, sizeof out.id, "rs485-%u", static_cast<unsigned>(index) + 1u);
}

// One check per round; an error naming no group ends the rounds (nothing more can be attributed).
void claim_conflicts(const BoardSpec &spec, const BoardConfig &cfg, ClaimSet &set, const ResourceLimits &limits,
                     AllocError (&group_error)[kMaxClaimGroups])
{
  for (AllocError &e : group_error)
  {
    e = AllocError::Ok;
  }
  for (uint8_t round = 0; round < set.group_count; ++round)
  {
    const AllocResult r = check_resources(spec, cfg, set.groups, set.group_count, limits);
    if (r.error == AllocError::Ok || r.plugin >= set.group_count)
    {
      return;
    }
    group_error[r.plugin] = r.error;
    set.groups[r.plugin].count = 0;
  }
}

// Rounds of check_resources(): a FunctionBusy result on an active claim (an enabled plugin) is the answer; any other
// failing group, or one whose failing claim is inactive (a disabled bus), leaves the check.
AllocResult function_change_conflict(const BoardSpec &spec, const BoardConfig &next, ClaimSet &set,
                                     const ResourceLimits &limits)
{
  for (uint8_t round = 0; round < set.group_count; ++round)
  {
    const AllocResult r = check_resources(spec, next, set.groups, set.group_count, limits);
    if (r.error == AllocError::Ok || r.plugin >= set.group_count)
    {
      break;
    }
    const ResourceClaims &g = set.groups[r.plugin];
    const bool active = r.claim < g.count && g.claims[r.claim].active;
    if (r.error == AllocError::FunctionBusy && active)
    {
      return r;
    }
    set.groups[r.plugin].count = 0;
  }
  return AllocResult{};
}

// Names the pin and the plugin group of the conflict.
void function_change_text(const AllocResult &r, const ClaimSet &set, char *out, size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return;
  }
  const bool known = r.plugin < set.group_count && r.claim < set.groups[r.plugin].count;
  const unsigned gpio = known ? set.groups[r.plugin].claims[r.claim].a : 0u;
  const char *plugin = known && set.groups[r.plugin].plugin != nullptr ? set.groups[r.plugin].plugin : "?";
  std::snprintf(out, cap,
                "GPIO%u używa „%s” – wyłącz albo przenieś tę magistralę, "
                "zanim zmienisz funkcję płytki",
                gpio, plugin);
}

} // namespace board_model
