// Configuration of the built-in ESP32 plugin (docs/clu-plugins.md 4.1-4.3, 4.6, 4.7): channel option
// description, defaults from the board table, parsing and writing of /plugins/esp32.json.  Part of
// lib/plugins/plugins_model; pure logic.

#include "esp32_config.h"

#include "board_config.h"
#include "plugin_text.h"

#include <cstdio>
#include <cstring>
#include <new>
#include <type_traits>

namespace plugins
{
namespace
{

// JSON values and Polish labels of the "mode" option (order = Esp32Mode).
const char *const kModeValues[] = {"off", "din", "dout", "ain", nullptr};
const char *const kModeLabels[] = {"wyłączony", "wejście cyfrowe", "wyjście cyfrowe",
                                   "wejście analogowe – próg", nullptr};

// Name of the plugin when the file has none (no file at all).
constexpr char kDefaultName[] = "ESP32";

// True when `gpio` is listed by a board function.
bool function_pin(uint8_t gpio, const board_model::BoardFunction *fns, uint8_t fn_count)
{
  for (uint8_t f = 0; f < fn_count; ++f)
  {
    for (uint8_t k = 0; k < fns[f].pin_count; ++k)
    {
      if (fns[f].pins[k] == gpio)
      {
        return true;
      }
    }
  }
  return false;
}

// Fills `modes` with the index of mode "gpio" of every function (0 when a function has none, which
// leaves its pins busy).
void all_gpio_modes(const board_model::BoardFunction *fns, uint8_t fn_count, uint8_t *modes)
{
  for (uint8_t f = 0; f < fn_count; ++f)
  {
    modes[f] = 0;
    for (uint8_t m = 0; m < fns[f].mode_count; ++m)
    {
      if (board_model::function_mode_is_gpio(fns[f], m))
      {
        modes[f] = m;
        break;
      }
    }
  }
}

// Option "safe" of the files before 0.2.37 (the output fail-safe value, removed: outputs behave like
// IO_MODULE_DIN_8, docs/clu-plugins.md 4.6).  A file that still has it is read without it; the next save drops it.
constexpr char kLegacySafeKey[] = "safe";

// Parses the options of one channel object onto `values`.  A legacy "safe" key is left out through a copy of the
// object without it (the other keys are validated as usual).
FieldParseResult parse_channel(JsonObjectConst obj, int32_t *values)
{
  if (!obj[kLegacySafeKey].isUnbound())
  {
    JsonDocument copy;
    for (JsonPairConst kv : obj)
    {
      if (std::strcmp(kv.key().c_str(), kLegacySafeKey) != 0)
      {
        copy[kv.key()] = kv.value();
      }
    }
    return parse_fields(copy.as<JsonObjectConst>(), kEsp32ChannelFields, kEspFieldCount, values);
  }
  return parse_fields(obj, kEsp32ChannelFields, kEspFieldCount, values);
}

// Applies the "channels" object onto `out`.  Returns the result of the first error.
Esp32ConfigResult apply_channels(JsonVariantConst channels, Esp32Config &out)
{
  Esp32ConfigResult r;
  if (channels.isNull())
  {
    return r;
  }
  if (!channels.is<JsonObjectConst>())
  {
    r.error = Esp32ConfigError::ChannelsNotObject;
    return r;
  }
  for (JsonPairConst kv : channels.as<JsonObjectConst>())
  {
    const int idx = esp32_find_channel(out, kv.key().c_str());
    if (idx < 0)
    {
      r.error = Esp32ConfigError::UnknownChannel;
      return r;
    }
    r.channel = static_cast<uint8_t>(idx);
    if (!kv.value().is<JsonObjectConst>())
    {
      r.error = Esp32ConfigError::ChannelNotObject;
      return r;
    }
    const FieldParseResult fr = parse_channel(kv.value().as<JsonObjectConst>(), out.ch[idx].v);
    if (fr.error != FieldValidError::Ok)
    {
      r.error = Esp32ConfigError::Field;
      r.field_error = fr.error;
      r.field = fr.field;
      return r;
    }
  }
  r.channel = kNoField;
  return r;
}

// Checks every channel that is not off against its pin and its thresholds.
Esp32ConfigResult check_channels(const Esp32Config &cfg, const board_model::BoardPin *pins, uint8_t pin_count,
                                 const board_model::BoardFunction *fns, uint8_t fn_count, const uint8_t *fn_modes)
{
  Esp32ConfigResult r;
  uint8_t gpio_modes[board_model::kMaxBoardFunctions] = {};
  if (fn_modes == nullptr)
  {
    all_gpio_modes(fns, fn_count, gpio_modes);
    fn_modes = gpio_modes;
  }
  for (uint8_t i = 0; i < cfg.count; ++i)
  {
    const Esp32Channel &ch = cfg.ch[i];
    const Esp32Mode mode = esp32_mode(ch);
    if (mode == Esp32Mode::Off)
    {
      continue;
    }
    const board_model::PinAllocError pe =
        board_model::check_pin_alloc(ch.gpio, esp32_pin_mode(mode), pins, pin_count, fns, fn_count, fn_modes);
    if (pe != board_model::PinAllocError::Ok)
    {
      r.error = Esp32ConfigError::Pin;
      r.pin = pe;
      r.channel = i;
      return r;
    }
    if (mode == Esp32Mode::Ain && !esp32_value_channel(ch) && ch.v[kEspFieldLow] >= ch.v[kEspFieldHigh])
    {
      r.error = Esp32ConfigError::Threshold;
      r.channel = i;
      r.field = kEspFieldLow;
      return r;
    }
  }
  return r;
}

} // namespace

// Option description; visibility follows the mode (index of kModeValues).
const FieldSpec kEsp32ChannelFields[kEspFieldCount] = {
    {"mode", "Tryb", FieldType::Enum, 0, 0, 0, kModeValues, {}, kModeLabels},
    {"invert", "Odwrócenie (aktywne niskim)", FieldType::Bool, 0, 1, 0, nullptr,
     {"mode", static_cast<int32_t>(Esp32Mode::Din)}, nullptr},
    {"pullup", "Podciąganie do 3,3 V", FieldType::Bool, 0, 1, 1, nullptr,
     {"mode", static_cast<int32_t>(Esp32Mode::Din)}, nullptr},
    {"debounce_ms", "Czas odbić styku [ms]", FieldType::Int, 0, 1000, 0, nullptr,
     {"mode", static_cast<int32_t>(Esp32Mode::Din)}, nullptr},
    {"low", "Próg dolny (0–4095)", FieldType::Int, 0, kEsp32AdcMax, 1000, nullptr, {"value", 0}, nullptr},
    {"high", "Próg górny (0–4095)", FieldType::Int, 0, kEsp32AdcMax, 3000, nullptr, {"value", 0}, nullptr},
    {"value", "Napięcie do wejścia AnalogIN", FieldType::Bool, 0, 1, 0, nullptr,
     {"mode", static_cast<int32_t>(Esp32Mode::Ain)}, nullptr},
    {"scale_mv", "Pełna skala [mV]", FieldType::Int, 0, kEsp32ScaleMaxMv, 0, nullptr, {"value", 1}, nullptr},
};

// The mode field holds an index already validated against kModeValues.
Esp32Mode esp32_mode(const Esp32Channel &ch)
{
  const int32_t m = ch.v[kEspFieldMode];
  return (m >= 0 && m <= static_cast<int32_t>(Esp32Mode::Ain)) ? static_cast<Esp32Mode>(m) : Esp32Mode::Off;
}

// First Ain channel, only when the board lacks analog inputs.
int first_analog_channel(const Esp32Config &cfg, bool has_adc)
{
  if (has_adc)
  {
    return -1;
  }
  for (uint8_t i = 0; i < cfg.count; ++i)
  {
    if (esp32_mode(cfg.ch[i]) == Esp32Mode::Ain)
    {
      return i;
    }
  }
  return -1;
}

// Din -> DigitalIn, Dout -> DigitalOut, Ain -> ValueIn (threshold) or AnalogValue (voltage).
ChannelKind esp32_channel_kind(Esp32Mode mode, bool value)
{
  switch (mode)
  {
  case Esp32Mode::Dout: return ChannelKind::DigitalOut;
  case Esp32Mode::Ain: return value ? ChannelKind::AnalogValue : ChannelKind::ValueIn;
  default: return ChannelKind::DigitalIn;
  }
}

// The option is only meaningful (visible) in mode ain.
bool esp32_value_channel(const Esp32Channel &ch)
{
  return esp32_mode(ch) == Esp32Mode::Ain && ch.v[kEspFieldValue] != 0;
}

// Plugin mode -> pin allocation mode.
board_model::ChannelMode esp32_pin_mode(Esp32Mode mode)
{
  switch (mode)
  {
  case Esp32Mode::Din: return board_model::ChannelMode::DigitalIn;
  case Esp32Mode::Dout: return board_model::ChannelMode::DigitalOut;
  case Esp32Mode::Ain: return board_model::ChannelMode::AnalogIn;
  case Esp32Mode::Off: break;
  }
  return board_model::ChannelMode::Disabled;
}

// Channels in table order; a pin with a role counts only when a board function lists it.
void esp32_config_defaults(const board_model::BoardPin *pins, uint8_t pin_count, const board_model::BoardFunction *fns,
                           uint8_t fn_count, Esp32Config &out)
{
  // Reset in place: `out = T{}` builds a temporary of the whole struct on the caller's stack (8.7 KB for the
  // MQTT Config on the 6 KB cluio stack: boot loop of 0.1.264, Z-189); placement new constructs in `out` itself.
  static_assert(std::is_trivially_destructible_v<Esp32Config>, "reset in place assumes no destructor");
  out.~Esp32Config();
  ::new (&out) Esp32Config();
  std::snprintf(out.name, sizeof out.name, "%s", kDefaultName);
  for (uint8_t i = 0; i < pin_count && out.count < kEsp32MaxChannels; ++i)
  {
    const board_model::BoardPin &p = pins[i];
    const bool free_pin = p.role == board_model::Role::None && p.caps != board_model::kCapNone;
    if (!free_pin && !function_pin(p.gpio, fns, fn_count))
    {
      continue;
    }
    Esp32Channel &ch = out.ch[out.count++];
    ch.gpio = p.gpio;
    std::snprintf(ch.id, sizeof ch.id, "gpio%u", static_cast<unsigned>(p.gpio));
    field_defaults(kEsp32ChannelFields, kEspFieldCount, ch.v);
    // A divider on the board gives the terminal full scale; a plain pin has none (0 = direct).
    ch.v[kEspFieldScale] = p.ain_full_scale_mv;
  }
}

namespace
{

// True when the pin `gpio` of `pins` reads low when active (kCapActiveLow); false for a pin the table lacks.
bool pin_active_low(const board_model::BoardPin *pins, uint8_t pin_count, uint8_t gpio)
{
  for (uint8_t i = 0; pins != nullptr && i < pin_count; ++i)
  {
    if (pins[i].gpio == gpio)
    {
      return (pins[i].caps & board_model::kCapActiveLow) != 0;
    }
  }
  return false;
}

} // namespace

// Every input binding of the fixed modules that names an ESP32 channel: that channel in mode "din", inverted on an
// active-low pin.
uint8_t esp32_enable_fixed_inputs(Esp32Config &cfg, const board_model::ModuleSet &set, FixedPortIsInput is_input,
                                  const board_model::BoardPin *pins, uint8_t pin_count)
{
  if (!set.factory_inputs || is_input == nullptr || set.modules == nullptr)
  {
    return 0;
  }
  constexpr std::size_t kPrefixLen = sizeof kEsp32PluginId - 1;
  uint8_t enabled = 0;
  for (uint8_t m = 0; m < set.count; ++m)
  {
    const board_model::FixedModule &mod = set.modules[m];
    for (uint8_t b = 0; b < mod.binding_count; ++b)
    {
      const board_model::FixedBinding &bind = mod.bindings[b];
      // "<plugin>/<channel>": only the ESP32 plugin's channels, only input ports.
      if (bind.target == nullptr || std::strncmp(bind.target, kEsp32PluginId, kPrefixLen) != 0 ||
          bind.target[kPrefixLen] != '/' || !is_input(mod.type, bind.port))
      {
        continue;
      }
      const int ch = esp32_find_channel(cfg, bind.target + kPrefixLen + 1);
      if (ch < 0)
      {
        continue;
      }
      cfg.ch[ch].v[kEspFieldMode] = static_cast<int32_t>(Esp32Mode::Din);
      if (pin_active_low(pins, pin_count, cfg.ch[ch].gpio))
      {
        cfg.ch[ch].v[kEspFieldInvert] = 1;
      }
      ++enabled;
    }
  }
  return enabled;
}

// Walks the locked bindings (board_model::binding_locked) of every fixed module for the first that names
// "esp32/<channel>".
bool esp32_locked_channel(const board_model::ModuleSet &set, FixedPortIsInput is_input,
                          const board_model::BoardPin *pins, uint8_t pin_count, const Esp32Channel &channel,
                          Esp32Mode &mode, bool &invert)
{
  constexpr std::size_t kPrefixLen = sizeof kEsp32PluginId - 1;
  for (uint8_t m = 0; is_input != nullptr && set.modules != nullptr && m < set.count; ++m)
  {
    const board_model::FixedModule &mod = set.modules[m];
    for (uint8_t b = 0; b < mod.binding_count; ++b)
    {
      const board_model::FixedBinding &bind = mod.bindings[b];
      if (!board_model::binding_locked(set, bind) || bind.target == nullptr ||
          std::strncmp(bind.target, kEsp32PluginId, kPrefixLen) != 0 ||
          bind.target[kPrefixLen] != '/' || std::strcmp(bind.target + kPrefixLen + 1, channel.id) != 0)
      {
        continue;
      }
      const bool input = is_input(mod.type, bind.port);
      mode = input ? Esp32Mode::Din : Esp32Mode::Dout;
      // The pin flag decides the factory invert of an input.
      invert = input && pin_active_low(pins, pin_count, channel.gpio);
      return true;
    }
  }
  return false;
}

namespace
{

// Fields a locked channel keeps at fixed values, in check order (the whole configuration is locked, CLAUDE.md §7,
// op. 2026-11-10).
constexpr uint8_t kLockedFields[] = {kEspFieldMode, kEspFieldInvert, kEspFieldPullup, kEspFieldDebounce};

// Fills `want` (indexed like kLockedFields) with the locked values: mode and invert of the binding, pull-up and
// debounce at their factory defaults.
void locked_values(Esp32Mode mode, bool invert, int32_t (&want)[sizeof kLockedFields])
{
  want[0] = static_cast<int32_t>(mode);
  want[1] = invert ? 1 : 0;
  want[2] = kEsp32ChannelFields[kEspFieldPullup].default_val;
  want[3] = kEsp32ChannelFields[kEspFieldDebounce].default_val;
}

} // namespace

// One pass over the channels: the locked mode, invert, pull-up and debounce where they differ.
uint8_t esp32_apply_locked(Esp32Config &cfg, const board_model::ModuleSet &set, FixedPortIsInput is_input,
                           const board_model::BoardPin *pins, uint8_t pin_count)
{
  uint8_t changed = 0;
  for (uint8_t i = 0; i < cfg.count; ++i)
  {
    Esp32Mode mode = Esp32Mode::Off;
    bool invert = false;
    Esp32Channel &ch = cfg.ch[i];
    if (!esp32_locked_channel(set, is_input, pins, pin_count, ch, mode, invert))
    {
      continue;
    }
    int32_t want[sizeof kLockedFields] = {};
    locked_values(mode, invert, want);
    bool differs = false;
    for (uint8_t k = 0; k < sizeof kLockedFields; ++k)
    {
      differs = differs || ch.v[kLockedFields[k]] != want[k];
      ch.v[kLockedFields[k]] = want[k];
    }
    changed += differs ? 1 : 0;
  }
  return changed;
}

// Factory configuration on every result but Ok (esp32_config_parse leaves the channels off there).
bool esp32_load_result(const Esp32ConfigResult &r, const board_model::BoardPin *pins, uint8_t pin_count,
                       const board_model::BoardFunction *fns, uint8_t fn_count, const board_model::ModuleSet &set,
                       FixedPortIsInput is_input, Esp32Config &cfg)
{
  if (r.error == Esp32ConfigError::Ok)
  {
    return false;
  }
  esp32_config_defaults(pins, pin_count, fns, fn_count, cfg);
  esp32_enable_fixed_inputs(cfg, set, is_input, pins, pin_count);
  esp32_apply_locked(cfg, set, is_input, pins, pin_count);
  return true;
}

// The first channel whose mode, invert, pull-up or debounce (in that order) differs from its locked values.
Esp32ConfigResult esp32_check_locked(const Esp32Config &cfg, const board_model::ModuleSet &set,
                                     FixedPortIsInput is_input, const board_model::BoardPin *pins, uint8_t pin_count)
{
  Esp32ConfigResult r;
  for (uint8_t i = 0; i < cfg.count; ++i)
  {
    Esp32Mode mode = Esp32Mode::Off;
    bool invert = false;
    const Esp32Channel &ch = cfg.ch[i];
    if (!esp32_locked_channel(set, is_input, pins, pin_count, ch, mode, invert))
    {
      continue;
    }
    int32_t want[sizeof kLockedFields] = {};
    locked_values(mode, invert, want);
    for (uint8_t k = 0; k < sizeof kLockedFields; ++k)
    {
      if (ch.v[kLockedFields[k]] != want[k])
      {
        r.error = Esp32ConfigError::Locked;
        r.channel = i;
        r.field = kLockedFields[k];
        return r;
      }
    }
  }
  return r;
}

// Linear search by channel id.
int esp32_find_channel(const Esp32Config &cfg, const char *id)
{
  if (id == nullptr)
  {
    return -1;
  }
  for (uint8_t i = 0; i < cfg.count; ++i)
  {
    if (std::strcmp(cfg.ch[i].id, id) == 0)
    {
      return i;
    }
  }
  return -1;
}

// Parses straight into `out` (no second copy on the caller's stack); on error `out` is reset to
// the defaults.
Esp32ConfigResult esp32_config_parse(JsonVariantConst root, const char *board_id, const board_model::BoardPin *pins,
                                     uint8_t pin_count, const board_model::BoardFunction *fns, uint8_t fn_count,
                                     const uint8_t *fn_modes, Esp32Config &out)
{
  esp32_config_defaults(pins, pin_count, fns, fn_count, out);
  Esp32ConfigResult r;
  if (!root.is<JsonObjectConst>())
  {
    r.error = Esp32ConfigError::NotObject;
    return r;
  }
  // Common fields of the instance file.
  const char *type = root["type"].is<const char *>() ? root["type"].as<const char *>() : nullptr;
  const char *name = root["name"].is<const char *>() ? root["name"].as<const char *>() : nullptr;
  const char *board = root["board"].is<const char *>() ? root["board"].as<const char *>() : nullptr;
  const uint16_t schema = root["schema"].is<uint16_t>() ? root["schema"].as<uint16_t>() : 0;
  r.file = validate_instance_file(type, name, schema, board, board_id);
  if (r.file != InstanceFileError::Ok)
  {
    r.error = Esp32ConfigError::File;
    return r;
  }
  if (std::strcmp(type, kEsp32PluginId) != 0)
  {
    r.error = Esp32ConfigError::NotEsp32;
    return r;
  }
  std::snprintf(out.name, sizeof out.name, "%s", name);
  const bool legacy = root["debounce_default_ms"].isNull();

  r = apply_channels(root["channels"], out);
  if (r.error == Esp32ConfigError::Ok)
  {
    r = check_channels(out, pins, pin_count, fns, fn_count, fn_modes);
  }
  r.legacy_debounce = legacy;
  if (r.error != Esp32ConfigError::Ok)
  {
    esp32_config_defaults(pins, pin_count, fns, fn_count, out);
  }
  return r;
}

// Channels with exactly the old default 20 ms get 0.
uint8_t esp32_migrate_debounce(Esp32Config &cfg)
{
  uint8_t changed = 0;
  for (uint8_t i = 0; i < cfg.count; ++i)
  {
    if (cfg.ch[i].v[kEspFieldDebounce] == kEsp32LegacyDebounceMs)
    {
      cfg.ch[i].v[kEspFieldDebounce] = 0;
      ++changed;
    }
  }
  return changed;
}

// Type, name, schema, board, the 0 debounce default and the channels.
void esp32_config_fill(const Esp32Config &cfg, const char *board_id, JsonDocument &scratch)
{
  write_file_header(scratch, kEsp32PluginId, cfg.name, kEsp32Schema, board_id);
  scratch["debounce_default_ms"] = 0;
  esp32_channels_to_json(cfg, scratch["channels"].to<JsonObject>());
}

// Same pattern as board_config_write(): measure before writing.
std::size_t esp32_config_write(const Esp32Config &cfg, const char *board_id, JsonDocument &scratch, char *out,
                               std::size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return 0;
  }
  esp32_config_fill(cfg, board_id, scratch);
  return serialize_fit(scratch, out, cap);
}

// One object per channel with its visible options.
void esp32_channels_to_json(const Esp32Config &cfg, JsonObject out)
{
  for (uint8_t i = 0; i < cfg.count; ++i)
  {
    write_fields(out[static_cast<const char *>(cfg.ch[i].id)].to<JsonObject>(), kEsp32ChannelFields, kEspFieldCount,
                 cfg.ch[i].v);
  }
}

// Texts of FieldValidError for one option.
const char *field_error_text(FieldValidError e)
{
  switch (e)
  {
  case FieldValidError::OutOfRange: return "wartość poza zakresem";
  case FieldValidError::BadEnum: return "nieznana wartość";
  case FieldValidError::NotGpio: return "zły numer GPIO";
  case FieldValidError::BadType: return "zły typ wartości";
  case FieldValidError::Unknown: return "nieznane pole";
  case FieldValidError::Ok: break;
  }
  return "błędna wartość";
}

// Texts of PinAllocError for a channel mode.
const char *pin_error_text(board_model::PinAllocError e)
{
  switch (e)
  {
  case board_model::PinAllocError::CapsMismatch: return "pin nie obsługuje tego trybu";
  case board_model::PinAllocError::Strapping: return "pin rozruchowy nie może być wyjściem";
  case board_model::PinAllocError::FunctionBusy: return "pin zajęty przez funkcję płytki";
  default: return "pin niedostępny";
  }
}

namespace
{

// Which field path an error reports.
enum class ErrorPath : uint8_t
{
  None,    // field stays empty
  File,    // decided by InstanceFileError (file_error_text)
  Type,    // "type"
  Channel, // "channels[.<channel>]"
  Option,  // "channels.<channel>.<option>"
  Mode,    // "channels.<channel>.mode"
  Low,     // "channels.<channel>.low"
  Locked,  // "channels.<channel>.<option>" with the row text (a locked board binding)
};

// One row of the error table; text nullptr = the text comes from a nested error code.
struct ErrorEntry
{
  Esp32ConfigError error;
  ErrorPath path;
  const char *text;
};

constexpr ErrorEntry kErrorTable[] = {
    {Esp32ConfigError::Ok, ErrorPath::None, ""},
    {Esp32ConfigError::NotObject, ErrorPath::None, "konfiguracja musi być obiektem JSON"},
    {Esp32ConfigError::File, ErrorPath::File, nullptr},
    {Esp32ConfigError::NotEsp32, ErrorPath::Type, "to nie jest konfiguracja wtyczki ESP32"},
    {Esp32ConfigError::ChannelsNotObject, ErrorPath::Channel, "kanały muszą być obiektem"},
    {Esp32ConfigError::UnknownChannel, ErrorPath::Channel, "nieznany kanał"},
    {Esp32ConfigError::ChannelNotObject, ErrorPath::Channel, "kanał musi być obiektem"},
    {Esp32ConfigError::Field, ErrorPath::Option, nullptr},
    {Esp32ConfigError::Pin, ErrorPath::Mode, nullptr},
    {Esp32ConfigError::Threshold, ErrorPath::Low, "próg dolny musi być mniejszy od górnego"},
    {Esp32ConfigError::Locked, ErrorPath::Locked,
     "kanał jest na stałe podpięty do modułu płytki – nie można zmienić jego ustawień"},
};

// Writes "channels[.<channel>[.<opt>]]" into `field` (capacity `cap`, never 0).
void write_channel_path(char *field, std::size_t cap, const char *channel, const char *opt)
{
  if (channel == nullptr)
  {
    std::snprintf(field, cap, "channels");
  }
  else if (opt == nullptr)
  {
    std::snprintf(field, cap, "channels.%s", channel);
  }
  else
  {
    std::snprintf(field, cap, "channels.%s.%s", channel, opt);
  }
}

// Text and field name of a common-file error (Esp32ConfigError::File).
const char *file_error_text(InstanceFileError e, char *field, std::size_t cap)
{
  switch (e)
  {
  case InstanceFileError::WrongBoard:
  case InstanceFileError::MissingBoard:
    std::snprintf(field, cap, "board");
    return "konfiguracja z innej płytki";
  case InstanceFileError::MissingName:
  case InstanceFileError::NameTooLong:
    std::snprintf(field, cap, "name");
    return "nazwa wtyczki: od 1 do 32 znaków";
  case InstanceFileError::MissingType:
    std::snprintf(field, cap, "type");
    return "brak typu wtyczki";
  default:
    std::snprintf(field, cap, "schema");
    return "nieznana wersja pliku konfiguracji";
  }
}

// Fills `field` for a table row and returns the row's text (nested texts for File, Field and Pin).
const char *entry_text(const ErrorEntry &entry, const Esp32ConfigResult &r, const char *channel, const char *option,
                       char *field, std::size_t cap)
{
  switch (entry.path)
  {
  case ErrorPath::None: return entry.text;
  case ErrorPath::File: return file_error_text(r.file, field, cap);
  case ErrorPath::Type: std::snprintf(field, cap, "type"); return entry.text;
  case ErrorPath::Channel: write_channel_path(field, cap, channel, nullptr); return entry.text;
  case ErrorPath::Option: write_channel_path(field, cap, channel, option); return field_error_text(r.field_error);
  case ErrorPath::Mode: write_channel_path(field, cap, channel, "mode"); return pin_error_text(r.pin);
  case ErrorPath::Low: write_channel_path(field, cap, channel, "low"); return entry.text;
  case ErrorPath::Locked: write_channel_path(field, cap, channel, option); return entry.text;
  }
  return entry.text;
}

} // namespace

// One text per error; the field path names the channel and option when the result has them.
const char *esp32_config_error_text(const Esp32ConfigResult &r, const Esp32Config &cfg, char *field,
                                    std::size_t field_cap)
{
  const char *channel = r.channel < cfg.count ? cfg.ch[r.channel].id : nullptr;
  const char *option = r.field < kEspFieldCount ? kEsp32ChannelFields[r.field].id : nullptr;
  char none[1] = {};
  if (field == nullptr || field_cap == 0)
  {
    field = none;
    field_cap = sizeof none;
  }
  field[0] = '\0';
  for (const ErrorEntry &entry : kErrorTable)
  {
    if (entry.error == r.error)
    {
      return entry_text(entry, r, channel, option, field, field_cap);
    }
  }
  return "błędna konfiguracja";
}

// Asks check_pin_alloc() for each mode.
uint8_t esp32_allowed_modes(uint8_t gpio, const board_model::BoardPin *pins, uint8_t pin_count,
                            const board_model::BoardFunction *fns, uint8_t fn_count, const uint8_t *fn_modes)
{
  uint8_t mask = 1u << static_cast<uint8_t>(Esp32Mode::Off);
  for (uint8_t m = static_cast<uint8_t>(Esp32Mode::Din); m <= static_cast<uint8_t>(Esp32Mode::Ain); ++m)
  {
    if (board_model::check_pin_alloc(gpio, esp32_pin_mode(static_cast<Esp32Mode>(m)), pins, pin_count, fns, fn_count,
                                     fn_modes) == board_model::PinAllocError::Ok)
    {
      mask = static_cast<uint8_t>(mask | (1u << m));
    }
  }
  return mask;
}

// Field by field: the struct has padding, so memcmp is not used.
bool esp32_config_equal(const Esp32Config &a, const Esp32Config &b)
{
  if (a.count != b.count || std::strcmp(a.name, b.name) != 0)
  {
    return false;
  }
  for (uint8_t i = 0; i < a.count; ++i)
  {
    if (a.ch[i].gpio != b.ch[i].gpio || std::strcmp(a.ch[i].id, b.ch[i].id) != 0)
    {
      return false;
    }
    for (uint8_t f = 0; f < kEspFieldCount; ++f)
    {
      if (a.ch[i].v[f] != b.ch[i].v[f])
      {
        return false;
      }
    }
  }
  return true;
}

} // namespace plugins
