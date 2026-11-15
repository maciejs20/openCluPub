// Purpose: persisted record of the Thermostat in a:\SETTINGS.USR (type TERMOSTAT 0x12 of CLU 5.15.24, base table
// IMG 0x21838, set_size 28): NORMAL (int32 at data +16), HOLIDAY (+20) and the flags (+24), all three hashed
// (hash_thermostat N:147761), keyed by the thermostat pool index; save_or_restore_termostat_data (N:147830) is the
// first-update rule of l_module_store_or_restore_data and store_only_when_was_updated (N:120825) the later stores.
// Like the CLU only these three fields survive a restart (operator NEW-11, 2026-10-14); the hidden Scheduler keeps
// its own HARM record.  For one version a line of the old text file (0.2.20-0.2.25) is migrated (NEW-13).

#include "thermostat/thermostat.h"

#include "thermostat/thermostat_internal.h"

#include "object_settings/object_settings.h"
#include "object_settings/settings_usr.h"

#include <cstdio>
#include <cstdlib>

namespace clu_objects::thermostat
{
namespace detail
{
namespace
{

namespace os = object_settings;

// Data offsets of the record (struct l_set_thermostat after the 16-byte hash) and the hashed field count.
constexpr std::uint16_t kNormalOffset = 16;
constexpr std::uint16_t kHolidayOffset = 20;
constexpr std::uint16_t kFlagsOffset = 24;
constexpr int kFieldCount = 3;

// The three record fields of `th`.
void fields_of(Thermostat &th, os::Field (&fields)[kFieldCount])
{
  fields[0] = os::Field{&th.normal, kNormalOffset, sizeof th.normal};
  fields[1] = os::Field{&th.holiday, kHolidayOffset, sizeof th.holiday};
  fields[2] = os::Field{&th.flags, kFlagsOffset, sizeof th.flags};
}

// Old (0.2.20-0.2.25) hash of the three fields in the text file.
std::uint32_t legacy_hash(std::int32_t normal, std::int32_t holiday, std::uint8_t flags)
{
  char text[32];
  std::snprintf(text, sizeof text, "%ld|%ld", static_cast<long>(normal), static_cast<long>(holiday));
  return os::compute_baseline_hash(text, flags);
}

// Values of the old line of `th` when its hash matches the om.lua values now (the rule of the old file).
bool legacy_values(const Thermostat &th, std::int32_t &normal, std::int32_t &holiday, std::uint8_t &flags)
{
  char key[8];
  std::snprintf(key, sizeof key, "%u", static_cast<unsigned>(th.pool_index));
  std::uint32_t hash = 0;
  int state = 0;
  char payload[48] = {};
  if (!os::legacy_find(kClassId, key, hash, state, payload, sizeof payload) ||
      hash != legacy_hash(th.normal, th.holiday, th.flags))
  {
    return false;
  }
  char *end = nullptr;
  normal = static_cast<std::int32_t>(std::strtol(payload, &end, 10));
  holiday = static_cast<std::int32_t>(std::strtol(end, nullptr, 10));
  flags = static_cast<std::uint8_t>(state);
  return true;
}

} // namespace

// save_or_restore_termostat_data: true = stored (first update without a matching record, and every later one).
bool save_or_restore(Thermostat &th)
{
  os::Field fields[kFieldCount];
  fields_of(th, fields);
  if (th.was_updated)
  {
    return os::store_or_restore(os::kTypeThermostat, th.pool_index, fields, kFieldCount, kFieldCount, th.was_updated);
  }
  std::int32_t normal = 0;
  std::int32_t holiday = 0;
  std::uint8_t flags = 0;
  const bool from_old = legacy_values(th, normal, holiday, flags);
  const bool stored =
      os::store_or_restore(os::kTypeThermostat, th.pool_index, fields, kFieldCount, kFieldCount, th.was_updated);
  if (!stored || !from_old)
  {
    return stored;
  }
  // Migration: the record now has the hash of the om.lua values; the old runtime values follow as a later store.
  th.normal = normal;
  th.holiday = holiday;
  th.flags = flags;
  os::store_or_restore(os::kTypeThermostat, th.pool_index, fields, kFieldCount, kFieldCount, th.was_updated);
  return false;
}

// store_only_when_was_updated.
void store_if_updated(Thermostat &th)
{
  if (th.was_updated)
  {
    save_or_restore(th);
  }
}

} // namespace detail
} // namespace clu_objects::thermostat
