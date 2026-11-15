// Channel file of the MQTT plugin: parse, validation, write and comparison (mqtt_config.h).  Pure
// logic, part of lib/plugins/mqtt_model.

#include "mqtt_config.h"

#include <cstdio>
#include <cstring>
#include <new>
#include <type_traits>

#include "mqtt_text.h"
#include "target_parse.h"
#include "plugin_text.h"

namespace mqtt_model
{
namespace
{

using plugins::copy_text;
using plugins::has_nul;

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

// Reads the optional text `key` of `o` into `dst`: absent = empty.  Returns false for a value that is
// not text or longer than `cap` - 1.
bool read_text(JsonObjectConst o, const char *key, char *dst, std::size_t cap)
{
  const JsonVariantConst v = o[key];
  if (v.isNull())
  {
    dst[0] = '\0';
    return true;
  }
  if (!v.is<const char *>() || std::strlen(v.as<const char *>()) > cap - 1)
  {
    return false;
  }
  copy_text(dst, cap, v.as<const char *>());
  return true;
}

// API names of the types, indexed by ChanType.
constexpr const char *kTypeNames[] = {"auto", "binary", "temperature", "light", "analog", "number"};

// Reads the type `v` (absent = auto) into `out`.  Returns false for a value that is not one of the names.
bool read_type(JsonVariantConst v, ChanType &out)
{
  if (v.isNull())
  {
    out = ChanType::Auto;
    return true;
  }
  if (!v.is<const char *>())
  {
    return false;
  }
  for (std::size_t i = 0; i < sizeof kTypeNames / sizeof kTypeNames[0]; ++i)
  {
    if (std::strcmp(v.as<const char *>(), kTypeNames[i]) == 0)
    {
      out = static_cast<ChanType>(i);
      return true;
    }
  }
  return false;
}

// Reads the id: absent = empty (generated from the name after the whole list is read); present it must
// be a valid id.  Returns the first error.
ConfigError read_id(JsonObjectConst o, Channel &ch)
{
  const JsonVariantConst v = o["id"];
  if (v.isNull())
  {
    ch.id[0] = '\0';
    return ConfigError::Ok;
  }
  if (!v.is<const char *>() || !id_valid(v.as<const char *>()))
  {
    return ConfigError::IdInvalid;
  }
  copy_text(ch.id, sizeof ch.id, v.as<const char *>());
  return ConfigError::Ok;
}

// Reads the display name, the type (checked against the direction already read) and the pause flag.
// Returns the first error.
ConfigError read_meta(JsonObjectConst o, const Limits &limits, Channel &ch)
{
  if (has_nul(o["name"]) || !read_text(o, "name", ch.name, sizeof ch.name) ||
      !display_name_valid(ch.name, limits.name_max))
  {
    return ConfigError::NameInvalid;
  }
  if (!read_type(o["type"], ch.type) || !type_allowed(ch.dir, ch.type))
  {
    return ConfigError::TypeInvalid;
  }
  const JsonVariantConst p = o["paused"];
  if (!p.isNull() && !p.is<bool>())
  {
    return ConfigError::PausedInvalid;
  }
  ch.paused = p.isNull() ? false : p.as<bool>();
  return ConfigError::Ok;
}

// Reads the id, direction, display name, type, pause flag and topic common to both directions.  A "qos" of
// an older file is not read (D-41).
// Returns the first error.
ConfigError read_common(JsonObjectConst o, const Limits &limits, Channel &ch)
{
  const ConfigError id_error = read_id(o, ch);
  if (id_error != ConfigError::Ok)
  {
    return id_error;
  }
  const char *dir = o["dir"].is<const char *>() ? o["dir"].as<const char *>() : "";
  if (std::strcmp(dir, "in") == 0)
  {
    ch.dir = Dir::In;
  }
  else if (std::strcmp(dir, "out") == 0)
  {
    ch.dir = Dir::Out;
  }
  else
  {
    return ConfigError::DirInvalid;
  }
  const ConfigError meta_error = read_meta(o, limits, ch);
  if (meta_error != ConfigError::Ok)
  {
    return meta_error;
  }
  if (has_nul(o["topic"]) || !read_text(o, "topic", ch.topic, sizeof ch.topic) ||
      (ch.topic[0] != '\0' && !topic_valid(ch.topic, limits.topic_max)))
  {
    return ConfigError::TopicInvalid;
  }
  return ConfigError::Ok;
}

// Reads the JSON field path of either direction.  Returns false for an invalid or too long one.
bool read_field(JsonObjectConst o, const Limits &limits, Channel &ch)
{
  return !has_nul(o["field"]) && read_text(o, "field", ch.field, sizeof ch.field) &&
         field_path_valid(ch.field, limits.field_max);
}

// Reads one channel object.  Returns the first error.  "timeout_s" and "retain" of an older file are not
// read (D-41).
ConfigError read_channel(JsonVariantConst v, const Limits &limits, Channel &ch)
{
  if (!v.is<JsonObjectConst>())
  {
    return ConfigError::ChannelNotObject;
  }
  const JsonObjectConst o = v.as<JsonObjectConst>();
  ch = Channel{};
  ConfigError e = read_common(o, limits, ch);
  if (e != ConfigError::Ok)
  {
    return e;
  }
  return read_field(o, limits, ch) ? ConfigError::Ok : ConfigError::FieldInvalid;
}

// Checks the common file fields with lib/plugins/plugins_model.  Returns Ok or the file error.
plugins::InstanceFileError check_file_fields(JsonObjectConst o, const char *board_id)
{
  const char *type = o["type"].is<const char *>() ? o["type"].as<const char *>() : nullptr;
  const char *name = o["name"].is<const char *>() ? o["name"].as<const char *>() : nullptr;
  const uint16_t schema = o["schema"].is<uint16_t>() ? o["schema"].as<uint16_t>() : 0;
  const char *board = o["board"].is<const char *>() ? o["board"].as<const char *>() : nullptr;
  return plugins::validate_instance_file(type, name, schema, board, board_id);
}

// True when `id` is not empty and one of the channels already read (`cfg.count`) has it; an empty id is
// generated later (generate_ids) and never taken.
bool id_taken(const Config &cfg, const char *id)
{
  return id[0] != '\0' && find_channel(cfg, id) >= 0;
}

// Gives every channel read without an id one made from its name (make_channel_id); runs after the whole
// list is read, so a generated id never takes an id written later in the list.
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

// True when the fields that change the work of a channel are equal (everything except the display name
// and the pause flag).
bool work_equal(const Channel &x, const Channel &y)
{
  return x.dir == y.dir && x.type == y.type && std::strcmp(x.topic, y.topic) == 0 &&
         std::strcmp(x.field, y.field) == 0;
}

// One Polish letter (two UTF-8 bytes) and its base letter for an id.
struct Translit
{
  unsigned char lead;
  unsigned char tail;
  char base;
};

// ą ć ę ł ń ó ś ź ż and the capitals (U+0104..U+017C).
constexpr Translit kPolish[] = {
    {0xC4, 0x85, 'a'}, {0xC4, 0x84, 'a'}, {0xC4, 0x87, 'c'}, {0xC4, 0x86, 'c'}, {0xC4, 0x99, 'e'},
    {0xC4, 0x98, 'e'}, {0xC5, 0x82, 'l'}, {0xC5, 0x81, 'l'}, {0xC5, 0x84, 'n'}, {0xC5, 0x83, 'n'},
    {0xC3, 0xB3, 'o'}, {0xC3, 0x93, 'o'}, {0xC5, 0x9B, 's'}, {0xC5, 0x9A, 's'}, {0xC5, 0xBA, 'z'},
    {0xC5, 0xB9, 'z'}, {0xC5, 0xBC, 'z'}, {0xC5, 0xBB, 'z'},
};

// Character of an id for the name bytes at `p`: a letter or digit (lower case), the base letter of a
// Polish letter, or '-' for anything else.  `used` is the number of bytes taken (a whole UTF-8
// sequence for a non-ASCII character, so it gives one '-').
char slug_char(const unsigned char *p, std::size_t &used)
{
  used = 1;
  if ((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9'))
  {
    return static_cast<char>(*p);
  }
  if (*p >= 'A' && *p <= 'Z')
  {
    return static_cast<char>(*p - 'A' + 'a');
  }
  if (*p < 0x80)
  {
    return '-';
  }
  for (const Translit &t : kPolish)
  {
    if (p[0] == t.lead && p[1] == t.tail)
    {
      used = 2;
      return t.base;
    }
  }
  // Skip the continuation bytes of any other sequence.
  while ((p[used] & 0xC0) == 0x80)
  {
    ++used;
  }
  return '-';
}

// Writes the slug of `name` into `out` (`cap` bytes): slug characters, runs of '-' as one, no '-' at
// either end, at most cap - 1 characters.
void slug(const char *name, char *out, std::size_t cap)
{
  std::size_t n = 0;
  const auto *p = reinterpret_cast<const unsigned char *>(name != nullptr ? name : "");
  while (*p != 0 && n + 1 < cap)
  {
    std::size_t used = 1;
    const char c = slug_char(p, used);
    p += used;
    if (c != '-' || (n > 0 && out[n - 1] != '-'))
    {
      out[n++] = c;
    }
  }
  while (n > 0 && out[n - 1] == '-')
  {
    --n;
  }
  out[n] = '\0';
}

} // namespace

// Default name, no channels.
void config_defaults(Config &out)
{
  // Reset in place: `out = T{}` builds a temporary of the whole struct on the caller's stack (8.7 KB for the
  // MQTT Config on the 6 KB cluio stack: boot loop of 0.1.264, Z-189); placement new constructs in `out` itself.
  static_assert(std::is_trivially_destructible_v<Config>, "reset in place assumes no destructor");
  out.~Config();
  ::new (&out) Config();
  copy_text(out.name, sizeof out.name, kDefaultName);
}

// Order: object, common fields, type and schema, channel array, every channel, duplicate ids.
ConfigResult parse_config(JsonVariantConst root, const char *board_id, const Limits &limits, Config &out)
{
  ConfigResult r;
  if (!root.is<JsonObjectConst>())
  {
    r.error = ConfigError::NotObject;
    return r;
  }
  const JsonObjectConst o = root.as<JsonObjectConst>();
  r.file = check_file_fields(o, board_id);
  if (r.file == plugins::InstanceFileError::Ok && o["schema"].as<uint16_t>() != kSchema)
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
  const JsonArrayConst list = o["channels"].as<JsonArrayConst>();
  if (!o["channels"].is<JsonArrayConst>())
  {
    r.error = ConfigError::ChannelsNotArray;
    return r;
  }
  if (list.size() > limits.max_channels || list.size() > kChannelCap)
  {
    r.error = ConfigError::TooMany;
    return r;
  }
  // Parsed in place: a Config is about 7 KB, too large for a task stack (the caller's copy is in PSRAM).
  Config &next = out;
  next.count = 0;
  copy_text(next.name, sizeof next.name, o["name"].as<const char *>());
  for (JsonVariantConst v : list)
  {
    r.channel = next.count;
    r.error = read_channel(v, limits, next.ch[next.count]);
    if (r.error == ConfigError::TopicInvalid)
    {
      // The reason is taken from the JSON text, which may be longer than the channel buffer; a topic that
      // is not a string has no reason (TopicError::Ok) and gets the general text.
      const char *topic = v["topic"].is<const char *>() ? v["topic"].as<const char *>() : nullptr;
      r.topic = topic != nullptr ? topic_check(topic, limits.topic_max) : TopicError::Ok;
      if (r.topic == TopicError::Ok && has_nul(v["topic"]))
      {
        r.topic = TopicError::Control;
      }
    }
    if (r.error != ConfigError::Ok)
    {
      return r;
    }
    if (id_taken(next, next.ch[next.count].id))
    {
      r.error = ConfigError::IdDuplicate;
      return r;
    }
    ++next.count;
  }
  generate_ids(next);
  r.channel = 0xFF;
  return r;
}

// One object per channel; the optional fields only when not default (D-41: no qos, retain or timeout_s).
void write_channels(const Config &cfg, JsonArray out)
{
  for (uint8_t i = 0; i < cfg.count; ++i)
  {
    const Channel &ch = cfg.ch[i];
    JsonObject o = out.add<JsonObject>();
    o["id"] = static_cast<const char *>(ch.id);
    if (ch.name[0] != '\0')
    {
      o["name"] = static_cast<const char *>(ch.name);
    }
    o["dir"] = dir_name(ch.dir);
    if (ch.type != ChanType::Auto)
    {
      o["type"] = type_name(ch.type);
    }
    o["topic"] = static_cast<const char *>(ch.topic);
    // An input always writes its field path (as before 0.1.255); an output only a non-empty one.
    if (ch.dir == Dir::In || ch.field[0] != '\0')
    {
      o["field"] = static_cast<const char *>(ch.field);
    }
    if (ch.paused)
    {
      o["paused"] = true;
    }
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

// The filled document serialised into `out`.
std::size_t write_config(const Config &cfg, const char *board_id, JsonDocument &scratch, char *out, std::size_t cap)
{
  if (!fill_config(cfg, board_id, scratch) || cap == 0)
  {
    return 0;
  }
  const std::size_t need = measureJson(scratch);
  if (need + 1 > cap)
  {
    return 0;
  }
  return serializeJson(scratch, out, cap);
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
    if (std::strcmp(x.id, y.id) != 0 || !work_equal(x, y) || std::strcmp(x.name, y.name) != 0 ||
        x.paused != y.paused)
    {
      return false;
    }
  }
  return true;
}

// Slug of the name, then the first free suffix; the loop ends after `max_suffix` tries.
void make_unique_id(const char *name, IdTaken taken, const void *ctx, unsigned max_suffix, char *out)
{
  char base[kIdMax + 1] = {};
  slug(name, base, sizeof base);
  if (base[0] == '\0')
  {
    copy_text(base, sizeof base, "kanal");
  }
  copy_text(out, kIdMax + 1, base);
  for (unsigned n = 2; taken(ctx, out) && n <= max_suffix; ++n)
  {
    char suffix[8] = {};
    std::snprintf(suffix, sizeof suffix, "-%u", n);
    std::size_t keep = std::strlen(base);
    if (keep + std::strlen(suffix) > kIdMax)
    {
      keep = kIdMax - std::strlen(suffix);
    }
    while (keep > 0 && base[keep - 1] == '-')
    {
      --keep;
    }
    std::snprintf(out, kIdMax + 1, "%.*s%s", static_cast<int>(keep), base, suffix);
  }
}

// make_unique_id over the MQTT channels; a configuration has at most kChannelCap ids, so kChannelCap + 1 suffixes
// always find a free one.
void make_channel_id(const char *name, const Config &cfg, char *out)
{
  const IdTaken taken = [](const void *ctx, const char *id)
  { return find_channel(*static_cast<const Config *>(ctx), id) >= 0; };
  make_unique_id(name, taken, &cfg, kChannelCap + 1, out);
}

// Each new channel looks for its id among the old ones; an old channel not taken over is removed.
void config_diff(const Config &cur, const Config &next, ConfigDiff &out)
{
  out = ConfigDiff{};
  for (uint8_t i = 0; i < next.count; ++i)
  {
    ChannelPlan &plan = out.plan[i];
    const int from = find_channel(cur, next.ch[i].id);
    if (from < 0)
    {
      plan.change = ChannelChange::Added;
      continue;
    }
    const Channel &was = cur.ch[from];
    const Channel &now = next.ch[i];
    if (!work_equal(was, now))
    {
      plan.change = ChannelChange::Changed;
      continue;
    }
    const bool meta = std::strcmp(was.name, now.name) != 0 || was.paused != now.paused;
    plan.change = meta ? ChannelChange::Meta : ChannelChange::Same;
    plan.from = static_cast<uint8_t>(from);
    plan.resumed = was.paused && !now.paused;
    plan.paused = !was.paused && now.paused;
    out.kept[from] = true;
    ++out.kept_count;
  }
  out.removed = static_cast<uint8_t>(cur.count - out.kept_count);
}

// Linear search by id.
int find_channel(const Config &cfg, const char *id)
{
  for (uint8_t i = 0; i < cfg.count; ++i)
  {
    if (id != nullptr && std::strcmp(cfg.ch[i].id, id) == 0)
    {
      return i;
    }
  }
  return -1;
}

// Fixed text per direction.
const char *dir_name(Dir dir)
{
  return dir == Dir::Out ? "out" : "in";
}

// Name from the table; an out-of-range value gets "?".
const char *type_name(ChanType type)
{
  const auto i = static_cast<std::size_t>(type);
  return i < sizeof kTypeNames / sizeof kTypeNames[0] ? kTypeNames[i] : "?";
}

// Auto and binary in both directions; the measured kinds only for an input, number only for an output.
bool type_allowed(Dir dir, ChanType type)
{
  switch (type)
  {
  case ChanType::Auto:
  case ChanType::Binary: return true;
  case ChanType::Temperature:
  case ChanType::Light:
  case ChanType::Analog: return dir == Dir::In;
  case ChanType::Number: return dir == Dir::Out;
  }
  return false;
}

// Fixed Polish text per error, from a table indexed by the error (in enum order).
const char *config_error_text(ConfigError error)
{
  static constexpr const char *kTexts[] = {
      "ok",
      "konfiguracja musi być obiektem JSON",
      "nieprawidłowe pola pliku wtyczki (type, name, schema, board)",
      "plik nie jest konfiguracją wtyczki MQTT",
      "brak listy kanałów",
      "za dużo kanałów",
      "kanał musi być obiektem JSON",
      "identyfikator kanału: 1-16 znaków a-z, 0-9, '-'",
      "identyfikator kanału powtórzony",
      "kierunek kanału: wejście albo wyjście",
      "temat musi być tekstem",
      "pole JSON: nazwy z liter, cyfr, '-', '_' rozdzielone kropką",
      "nazwa kanału za długa albo ze znakiem sterującym",
      "typ kanału nie pasuje do kierunku",
      "wstrzymanie: tak albo nie",
  };
  static_assert(sizeof kTexts / sizeof kTexts[0] == static_cast<std::size_t>(ConfigError::PausedInvalid) + 1,
                "one text per ConfigError");
  const auto i = static_cast<std::size_t>(error);
  return i < sizeof kTexts / sizeof kTexts[0] ? kTexts[i] : "?";
}

// A topic error with a reason gets the text of that reason; everything else the fixed text.
const char *config_result_text(const ConfigResult &r, std::size_t topic_max, char *buf, std::size_t cap)
{
  if (r.error == ConfigError::TopicInvalid && r.topic != TopicError::Ok)
  {
    return topic_error_text(r.topic, topic_max, buf, cap);
  }
  return config_error_text(r.error);
}

} // namespace mqtt_model
