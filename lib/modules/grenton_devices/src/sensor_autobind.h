#pragma once

// Automatic binding of a new 1-Wire thermometer (A-131, op. 2026-12-02; docs/clu-plugins.md 12.1) and the check of
// bound thermometers that Object Manager does not know yet.  Part of lib/modules/grenton_devices.
//   - auto_bind_sensor(): a thermometer the bus plugin found and no module names gets a ONE_WIRE entry on the first
//     hub module (list order) with room, like fix_orphan_sensors() picks a hub,
//   - check_auto_bind(): the list with the new entries passes the same rules as a write from the web page,
//   - new_sensor(): a ONE_WIRE entry bound to a bus thermometer whose SN has no ONEW_SENSOR object in the project.
//
// Pure logic, no I/O; a List is used by one task at a time (the grenton task owns the live one).

#include <cstddef>
#include <cstdint>

#include "grenton_devices.h"

namespace grenton::devices
{

// Prefix of a port target that names a 1-Wire bus thermometer ("onewire/<rom>", lib/plugins/onewire_model kPluginId).
inline constexpr char kOneWireTargetPrefix[] = "onewire/";

// Result of auto_bind_sensor().  API texts of the refusals: autobind_reason().
enum class AutoBind : uint8_t
{
  Added = 0, // a ONE_WIRE entry was appended
  Known,     // a module already names the target, or a module has the SN: nothing changed
  NoHub,     // the list has no hub module (DIGITAL_INPUT_MINI_FM, ANALOG_DIN)
  HubFull,   // every hub module carries limits().sensors_per_hub sensors
  ListFull,  // the list holds limits().sensors 1-Wire sensors, or kMaxModules entries
  NoMemory,  // the entry could not be allocated
  SaveFailed, // added, but the list failed its check or was not saved (the grenton task sets it)
};

// The new sensor: its SN (the low 32 bits of the ROM serial, F-82), its device name ("1W <rom>") and its source
// ("onewire/<rom>").  With `create_hub`, a list without any hub module gets one DIGITAL_INPUT_MINI_FM first (op.
// 2026-12-02): SN, name and the module rules of add_module() with `clu_sn` and `allowed` (board limits, the fixed
// module set of the board).
struct SensorBind
{
  uint32_t sn = 0;
  const char *name = "";
  const char *target = "";
  bool create_hub = false;
  uint32_t clu_sn = 0;
  TypeMask allowed = kAllTypes;
};

// Type of the hub module auto_bind_sensor() creates.
inline constexpr char kAutoHubType[] = "DIGITAL_INPUT_MINI_FM";

// Appends a ONE_WIRE entry for `in` to `list` on the first hub module with room (hub_with_room()), port `temp` bound
// to `in.target`.  Known when a port of any module names `in.target` or a module has `in.sn`; then ListFull, NoHub,
// HubFull in this order.  NoHub with `in.create_hub`: a hub module is appended first (add_module()); its SN goes to
// `*hub_added` (when given; 0 when no hub was created); a refused hub gives ListFull for a full list or board module
// limit (TooMany, TooManyModules), else NoHub (a fixed module set that takes no module, no memory).  Every hub full
// stays HubFull: no hub is created then.  `list` changes only on Added.
AutoBind auto_bind_sensor(List &list, const SensorBind &in, uint32_t *hub_added = nullptr);

// Refusal of a client write that removes a 1-Wire bus thermometer which answers now (op. 2026-12-02, A-131): every
// ONE_WIRE entry of `base` with a source "onewire/<rom>" that is gone from `next` (no port of `next` names it) and for
// which `present(rom)` is true gives SensorPresent with the ROM in `type` (for describe_error) and no field: the
// entry is gone from the edited list, so no index of it names the thermometer.  A hub removed with
// such a sensor gives the same (its sensors leave the list with it).  A lost thermometer, an MQTT sensor and a null
// `present` pass.
ValidationResult check_sensor_removal(const List &base, const List &next, bool (*present)(const char *rom));

// Result of one thermometer after the save of its request: SaveFailed for Added when the list was not `saved`,
// else `r`.
AutoBind bind_outcome(AutoBind r, bool saved);
// True when a result goes into the unbound list of the dashboard (every result but Added and Known).
bool listed_unbound(AutoBind r);

// "no_hub", "hub_full", "list_full", "no_memory", "save_failed" for the refusals; "added", "known" for the rest.
const char *autobind_reason(AutoBind r);

// Rules a list with automatically added sensors passes before it is saved: validate() of `next`, then the locked
// module set rule (check_sensors_kept through module_set_hooks(): every sensor of `base` on a fixed hub stays).
ValidationResult check_auto_bind(uint32_t clu_sn, const List &base, const List &next, TypeMask allowed = kAllTypes);

// True when module `m` is a ONE_WIRE entry bound to a bus thermometer (port target "onewire/...") and `has_object`
// says the loaded project has no ONEW_SENSOR object with its SN.  `rom` gets the text after the prefix (at most
// `rom_cap` - 1 characters).  `has_object` may be null: then no project object exists.
bool new_sensor(const Module &m, bool (*has_object)(uint32_t sn), char *rom, size_t rom_cap);

} // namespace grenton::devices
