// Module list for openClu (docs/grenton.md 8.3). Pure logic only: validation, JSON serialisation and
// deserialisation for /grenton/devices.json, the output state of the ports and the memory of both (module arrays
// grown on demand, port rows sized by the type, through the allocator hook).  A list or an output state is used by
// one thread at a time.

#include "grenton_devices.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <utility>

namespace grenton::devices
{
namespace
{

// Board limits (set_limits() once at start, read-only afterwards).
Limits s_limits{};

// Internal port descriptor: id, direction and, for a numeric port, its value channel.
struct PortDef
{
  const char *id = nullptr;
  PortKind kind = PortKind::In;
  ValueKind value = ValueKind::None;
  const char *unit = "";
  double min = 0;
  double max = 0;
  // Element class when it does not follow from kind and value (the SmartPanel sensors); empty =
  // derived by class_of_port().
  bool own_class = false;
  ObjectClass object = ObjectClass::Dout;
};

// Internal type descriptor.  fw_ver points to a string literal.
struct TypeDef
{
  const char *name;
  uint8_t hw_type;
  uint8_t hw_ver;
  uint8_t fw_type;
  uint16_t fw_api_ver;
  const char *fw_ver;
  const PortDef *ports;
  uint8_t port_count;
  bool one_wire = false;
  bool hub = false;
  uint32_t sn_max = kSnMax;
  // The module measures no supply: its diagnostic entry reports 0.0 V (SMART_PANEL_FM_4, P-3, op. 2026-10-13).
  bool no_supply = false;
};

// Port order matches module_2_0_IO_MODULE_DIN_8_fv02_02.xml (OM 1.13.1):
// 8× DOUT (output), 8× DIN (input), 1× PowerSupplyVoltage (read-only value).
// Numbers match MODULE_TYPES in tools/grenton-sim/lib/constants.js.
constexpr PortDef kDin8Ports[] = {
    {"dout0", PortKind::Out}, {"dout1", PortKind::Out}, {"dout2", PortKind::Out}, {"dout3", PortKind::Out},
    {"dout4", PortKind::Out}, {"dout5", PortKind::Out}, {"dout6", PortKind::Out}, {"dout7", PortKind::Out},
    {"din0", PortKind::In},   {"din1", PortKind::In},   {"din2", PortKind::In},   {"din3", PortKind::In},
    {"din4", PortKind::In},   {"din5", PortKind::In},   {"din6", PortKind::In},   {"din7", PortKind::In},
    {"voltage", PortKind::Value, ValueKind::Voltage, "V", 0, 24},
};

// ANALOG_DIN (hwType 0x19, fwType 02, fwApiVer 01; module_2_0_ANALOG_DIN_fv01_02.h): 7 AnalogIN and
// 4 AnalogOUT, no supply voltage object (catalogue line of discovery-tfbus-wifi.md chapter 5.1).
// Ranges: RawValue 0-10 V of AnalogIN and Value 0-10 V of AnalogOUT in the generated table.
constexpr PortDef kAnalogDinPorts[] = {
    {"ain0", PortKind::Value, ValueKind::AnalogIn, "V", 0, 10},
    {"ain1", PortKind::Value, ValueKind::AnalogIn, "V", 0, 10},
    {"ain2", PortKind::Value, ValueKind::AnalogIn, "V", 0, 10},
    {"ain3", PortKind::Value, ValueKind::AnalogIn, "V", 0, 10},
    {"ain4", PortKind::Value, ValueKind::AnalogIn, "V", 0, 10},
    {"ain5", PortKind::Value, ValueKind::AnalogIn, "V", 0, 10},
    {"ain6", PortKind::Value, ValueKind::AnalogIn, "V", 0, 10},
    {"aout0", PortKind::ValueOut, ValueKind::AnalogOut, "V", 0, 10},
    {"aout1", PortKind::ValueOut, ValueKind::AnalogOut, "V", 0, 10},
    {"aout2", PortKind::ValueOut, ValueKind::AnalogOut, "V", 0, 10},
    {"aout3", PortKind::ValueOut, ValueKind::AnalogOut, "V", 0, 10},
};

// DIGITAL_INPUT_MINI_FM (hwType 0x37, fwType 02, fwApiVer 01; module_2_0_DIGITAL_INPUT_MINI_FM_fv01_02.h):
// 2 DIN and the supply voltage (range 0-24 V of the generated table).
constexpr PortDef kMiniPorts[] = {
    {"din0", PortKind::In},
    {"din1", PortKind::In},
    {"voltage", PortKind::Value, ValueKind::Voltage, "V", 0, 24},
};

// 1-Wire sensor (hwType 0xff, fwType 0x28, fwApiVer 03; module_one_wire_fv03_28.h): one ONEW_SENSOR.
// Range -55..125 °C: MinValue / MaxValue defaults of module_one_wire_fv03_28.xml (clu-api-full.csv).
constexpr PortDef kOneWirePorts[] = {
    {"temp", PortKind::Value, ValueKind::Temperature, "°C", -55, 125},
};

// SMART_PANEL_FM_4 (hwType 0x03, fwType 03, config.txt line <SN>:03:03:07).
// The panel itself IS this SmartPanel module.  Buttons and pages are internal objects of the Lua VM;
// the two sensors PANELSENSTEMP (class 20) and PANELSENSLIGHT (class 21) are value ports, so a data
// source (the MQTT plugin) can feed them.  Ranges: the Value feature of the XML object table
// (module_SMART_PANEL_FM_4_fv07_03.h: temperature "0-45" °C, light "0-100" %).
// Identity like the house module (P-3): hwVer 1 and diagnostic voltage 0.0 V (op. 2026-10-13), fwVer "7.0.3" and
// fwApiVer 7 (op. 2026-11-06: the house SmartPanel runs 7.0.x, matching the fv07_03 object tables) in config.txt,
// CONFIG.JSON and DIAGNOSTIC_PACK; the page itself follows firmware 7.0.6 (A-38).
constexpr PortDef kSmartPanelPorts[] = {
    {"temp", PortKind::Value, ValueKind::Temperature, "°C", 0, 45, true, ObjectClass::PanelSensTemp},
    {"light", PortKind::Value, ValueKind::Light, "%", 0, 100, true, ObjectClass::PanelSensLight},
};
constexpr TypeDef kSmartPanelType = {"SMART_PANEL_FM_4", 0x03, 1, 0x03, 0x07, "7.0.3", kSmartPanelPorts,
                                     static_cast<uint8_t>(sizeof kSmartPanelPorts / sizeof kSmartPanelPorts[0]),
                                     false, false, kSnMax, true};

// Name used to detect SmartPanel type in duplicate-check and port queries.
constexpr const char *kSmartPanelTypeName = "SMART_PANEL_FM_4";

// hwVer and fwVer of ANALOG_DIN and DIGITAL_INPUT_MINI_FM: CONFIG.JSON of CLU220000001 in
// a real installation (diagnostics, 2026-10-04): 100000005 hwVer 2 "1.2.13", 100000006 hwVer 2 "1.1.10".
// A 1-Wire sensor is in no JSON file of the CLU (CONFIG.JSON lists 24 TF-Bus devices, config.txt
// has 3 more `ff:28:03` lines), so it has no hwVer or fwVer text.
constexpr TypeDef kTypes[] = {
    {"IO_MODULE_DIN_8", 0x1e, 1, 0x02, 0x02, "2.0.2", kDin8Ports,
     static_cast<uint8_t>(sizeof kDin8Ports / sizeof kDin8Ports[0])},
    kSmartPanelType,
    {"ANALOG_DIN", 0x19, 2, 0x02, 0x01, "1.2.13", kAnalogDinPorts,
     static_cast<uint8_t>(sizeof kAnalogDinPorts / sizeof kAnalogDinPorts[0]), false, true},
    {"DIGITAL_INPUT_MINI_FM", 0x37, 2, 0x02, 0x01, "1.1.10", kMiniPorts,
     static_cast<uint8_t>(sizeof kMiniPorts / sizeof kMiniPorts[0]), false, true},
    {"ONE_WIRE", 0xff, 0, 0x28, 0x03, "", kOneWirePorts,
     static_cast<uint8_t>(sizeof kOneWirePorts / sizeof kOneWirePorts[0]), true, false, kSnMaxOneWire},
};

static_assert(sizeof kDin8Ports / sizeof kDin8Ports[0] <= kMaxPortsPerModule);
static_assert(sizeof kAnalogDinPorts / sizeof kAnalogDinPorts[0] <= kMaxPortsPerModule);
static_assert(sizeof kTypes / sizeof kTypes[0] >= 1);
static_assert(sizeof kTypes / sizeof kTypes[0] <= 32, "TypeMask has one bit per catalogue type");
// Index of SMART_PANEL_FM_4 in kTypes (its bit in a TypeMask).
constexpr size_t kSmartPanelIndex = 1;
static_assert(kTypes[kSmartPanelIndex].hw_type == kSmartPanelType.hw_type, "kSmartPanelIndex points at the panel");

// Returns true when `type_name` is the SmartPanel type (at most one allowed per controller).
bool is_smart_panel(const char *type_name)
{
  return type_name != nullptr && std::strcmp(type_name, kSmartPanelTypeName) == 0;
}

// Returns the type descriptor for `name`, or nullptr if not found.
const TypeDef *lookup(const char *name)
{
  if (name == nullptr)
  {
    return nullptr;
  }
  for (const TypeDef &type : kTypes)
  {
    if (std::strcmp(type.name, name) == 0)
    {
      return &type;
    }
  }
  return nullptr;
}

// Copies the field name into `result.field` (truncated to fit).
void set_field(ValidationResult &result, const char *field)
{
  if (field == nullptr)
  {
    result.field[0] = '\0';
    return;
  }
  std::snprintf(result.field, sizeof result.field, "%s", field);
}

// Returns a ValidationResult with the given error and field name.
ValidationResult fail(Error error, const char *field)
{
  ValidationResult result;
  result.error = error;
  set_field(result, field);
  return result;
}

// Returns a successful ValidationResult.
ValidationResult ok_result()
{
  return {};
}

// Copies `src` into `dst[0..cap-1]` (with NUL terminator).
// Returns false if `src` is too long or any pointer is null.
bool copy_fit(char *dst, size_t cap, const char *src)
{
  if (dst == nullptr || src == nullptr || cap == 0)
  {
    return false;
  }
  size_t n = 0;
  while (src[n] != '\0')
  {
    if (n + 1 >= cap)
    {
      return false;
    }
    ++n;
  }
  if (n > 0)
  {
    std::memcpy(dst, src, n);
  }
  dst[n] = '\0';
  return true;
}

// Returns true if `name` is a valid non-empty module name (no control characters,
// length 1..kNameMax).
bool name_ok(const char *name)
{
  if (name == nullptr || name[0] == '\0')
  {
    return false;
  }
  size_t n = 0;
  for (const char *p = name; *p != '\0'; ++p)
  {
    const auto c = static_cast<unsigned char>(*p);
    if (c < 0x20 || c == 0x7f)
    {
      return false;
    }
    ++n;
    if (n > kNameMax)
    {
      return false;
    }
  }
  return true;
}

// Returns true if `target` is a valid port target string: empty or up to
// kTargetMax alphanumeric/-/_/./slash characters (plugin/channel format,
// docs/clu-plugins.md 4.4).
bool target_ok(const char *target)
{
  if (target == nullptr)
  {
    return false;
  }
  size_t n = 0;
  for (const char *p = target; *p != '\0'; ++p)
  {
    const auto c = static_cast<unsigned char>(*p);
    const bool word = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    if (!word && c != '_' && c != '-' && c != '.' && c != '/')
    {
      return false;
    }
    ++n;
    if (n > kTargetMax)
    {
      return false;
    }
  }
  return true;
}

// Returns the index of port `id` within `type`, or -1 if not found.
int port_index(const TypeDef &type, const char *id)
{
  for (uint8_t i = 0; i < type.port_count; ++i)
  {
    if (std::strcmp(type.ports[i].id, id) == 0)
    {
      return static_cast<int>(i);
    }
  }
  return -1;
}

// Zeroes all target strings in `module`.
void clear_targets(Module &module)
{
  for (uint8_t p = 0; p < module.port_count; ++p)
  {
    module.target[p][0] = '\0';
  }
}

// Reads a serial-number value from a JSON variant.
// Returns false if the value is not a positive integer within [1, max].
bool read_sn(JsonVariantConst value, uint32_t max, uint32_t &sn)
{
  if (!value.is<int64_t>())
  {
    return false;
  }
  const int64_t raw = value.as<int64_t>();
  if (raw < 1 || raw > static_cast<int64_t>(max))
  {
    return false;
  }
  sn = static_cast<uint32_t>(raw);
  return true;
}

// Reads `type` of `item` and appends a module of that type to `list` (its port rows sized by the type); `module` and
// `type` get it.  `index` builds the error field paths.
ValidationResult read_type(JsonObjectConst item, size_t index, List &list, Module *&module, const TypeDef *&type)
{
  char path[sizeof ValidationResult::field];
  std::snprintf(path, sizeof path, "modules[%u].type", static_cast<unsigned>(index));
  if (!item["type"].is<const char *>())
  {
    return fail(item["type"].isNull() || item["type"].isUnbound() ? Error::FieldMissing : Error::TypeMismatch, path);
  }
  const char *type_name = item["type"].as<const char *>();
  type = lookup(type_name);
  if (type == nullptr || std::strlen(type_name) > kTypeMax)
  {
    return fail(Error::TypeUnknown, path);
  }
  module = append_module(list, type_name);
  return module == nullptr ? fail(Error::NoMemory, "modules") : ok_result();
}

// Reads `sn`, `hub` and `name` of `item` into `module` of `type`.  `index` builds the error field paths.
ValidationResult read_identity(JsonObjectConst item, size_t index, const TypeDef &type, Module &module)
{
  char path[sizeof ValidationResult::field];
  std::snprintf(path, sizeof path, "modules[%u].sn", static_cast<unsigned>(index));
  if (item["sn"].isNull() || item["sn"].isUnbound())
  {
    return fail(Error::FieldMissing, path);
  }
  if (!read_sn(item["sn"], type.sn_max, module.sn))
  {
    ValidationResult result = fail(item["sn"].is<int64_t>() ? Error::SnInvalid : Error::TypeMismatch, path);
    // The SN range depends on the type (1-Wire up to 0xffffffff): describe_error() names it from `type`.
    std::snprintf(result.type, sizeof result.type, "%s", type.name);
    return result;
  }
  // `hub`: the SN of the hub module of a 1-Wire sensor; checked against the list in validate().
  module.hub = 0;
  if (!item["hub"].isNull() && !item["hub"].isUnbound())
  {
    std::snprintf(path, sizeof path, "modules[%u].hub", static_cast<unsigned>(index));
    if (!read_sn(item["hub"], kSnMaxOneWire, module.hub))
    {
      return fail(item["hub"].is<int64_t>() ? Error::HubInvalid : Error::TypeMismatch, path);
    }
  }
  std::snprintf(path, sizeof path, "modules[%u].name", static_cast<unsigned>(index));
  if (item["name"].isNull() || item["name"].isUnbound())
  {
    return fail(Error::FieldMissing, path);
  }
  if (!item["name"].is<const char *>())
  {
    return fail(Error::TypeMismatch, path);
  }
  const char *name = item["name"].as<const char *>();
  if (!name_ok(name) || !copy_fit(module.name, sizeof module.name, name))
  {
    return fail(Error::NameInvalid, path);
  }
  return ok_result();
}

// Reads the optional `ports` object of `item` into the targets of `module` of `type`.  `index` builds the error
// field paths.
ValidationResult read_ports(JsonObjectConst item, size_t index, const TypeDef &type, Module &module)
{
  clear_targets(module);
  if (item["ports"].isNull() || item["ports"].isUnbound())
  {
    return ok_result();
  }
  char path[sizeof ValidationResult::field];
  if (!item["ports"].is<JsonObjectConst>())
  {
    std::snprintf(path, sizeof path, "modules[%u].ports", static_cast<unsigned>(index));
    return fail(Error::TypeMismatch, path);
  }
  for (JsonPairConst pair : item["ports"].as<JsonObjectConst>())
  {
    const int slot = port_index(type, pair.key().c_str());
    std::snprintf(path, sizeof path, "modules[%u].ports.%s", static_cast<unsigned>(index), pair.key().c_str());
    if (slot < 0)
    {
      return fail(Error::PortUnknown, path);
    }
    if (!pair.value().is<const char *>())
    {
      return fail(Error::TypeMismatch, path);
    }
    const char *target = pair.value().as<const char *>();
    if (!target_ok(target) || !copy_fit(module.target[slot], kTargetMax + 1, target))
    {
      return fail(Error::TargetInvalid, path);
    }
  }
  return ok_result();
}

// Reads a single module from a JSON object and appends it to `list`: type, identity, then the port targets.
// `index` is used to build error field paths.
ValidationResult read_module(JsonObjectConst item, size_t index, List &list)
{
  Module *module = nullptr;
  const TypeDef *type = nullptr;
  ValidationResult result = read_type(item, index, list, module, type);
  if (result.ok())
  {
    result = read_identity(item, index, *type, *module);
  }
  if (result.ok())
  {
    result = read_ports(item, index, *type, *module);
  }
  return result;
}

// Hub rule of module `index`: a 1-Wire sensor names a hub module of the list (a type with `hub`) that
// carries at most limits().sensors_per_hub sensors; every other module has no hub.
Error check_hub(const List &list, uint8_t index, const TypeDef &type)
{
  const Module &module = list.modules[index];
  if (!type.one_wire)
  {
    return module.hub == 0 ? Error::None : Error::HubNotAllowed;
  }
  if (module.hub == 0)
  {
    return Error::HubMissing;
  }
  bool found = false;
  size_t sensors = 0;
  for (uint8_t j = 0; j < list.count; ++j)
  {
    const TypeDef *other = lookup(list.modules[j].type);
    if (other == nullptr)
    {
      continue;
    }
    if (other->hub && list.modules[j].sn == module.hub)
    {
      found = true;
    }
    if (other->one_wire && list.modules[j].hub == module.hub && j <= index)
    {
      ++sensors;
    }
  }
  if (!found)
  {
    return Error::HubInvalid;
  }
  return sensors > s_limits.sensors_per_hub ? Error::HubFull : Error::None;
}

} // namespace

namespace
{

// Allocator of the lists and output states (set_allocator).
AllocFn s_alloc = &std::malloc;
FreeFn s_free = &std::free;

// Modules added to a list array at a time (the array grows by this step, never past kMaxModules).
constexpr uint8_t kGrowStep = 8;

// Grows `array` of `cap` entries of `T` to hold at least `need`; false without memory (array unchanged).
template <typename T> bool grow_array(T *&array, uint8_t &cap, uint8_t count, size_t need)
{
  if (need <= cap)
  {
    return true;
  }
  size_t next = static_cast<size_t>(cap) + kGrowStep;
  next = next < need ? need : next;
  next = next > kMaxModules ? kMaxModules : next;
  if (next < need)
  {
    return false;
  }
  T *bigger = static_cast<T *>(s_alloc(next * sizeof(T)));
  if (bigger == nullptr)
  {
    return false;
  }
  for (size_t i = 0; i < next; ++i)
  {
    new (&bigger[i]) T{};
  }
  for (uint8_t i = 0; i < count; ++i)
  {
    bigger[i] = array[i];
  }
  if (array != nullptr)
  {
    s_free(array);
  }
  array = bigger;
  cap = static_cast<uint8_t>(next);
  return true;
}

// Port rows of `module` for `ports` ports, zeroed; false without memory.
bool allocate_targets(Module &module, uint8_t ports)
{
  module.port_count = ports;
  module.target = nullptr;
  if (ports == 0)
  {
    return true;
  }
  module.target = static_cast<Target *>(s_alloc(ports * sizeof(Target)));
  if (module.target == nullptr)
  {
    module.port_count = 0;
    return false;
  }
  std::memset(module.target, 0, ports * sizeof(Target));
  return true;
}

// Frees the port rows of `module`.
void free_targets(Module &module)
{
  if (module.target != nullptr)
  {
    s_free(module.target);
  }
  module.target = nullptr;
  module.port_count = 0;
}

// Bytes of the port block of an output module with `ports` ports (level, value, target, reported, paused,
// inertia, inertia_seq in that order, so every array is aligned).
size_t port_block_bytes(uint8_t ports)
{
  return ports * (sizeof(double) + sizeof(int32_t) + sizeof(Target) + 2 * sizeof(bool) + 2 * sizeof(uint8_t));
}

// Points the arrays of `mod` into its block for `ports` ports.
void carve_ports(OutputModule &mod, void *block, uint8_t ports)
{
  auto *bytes = static_cast<unsigned char *>(block);
  mod.port_count = ports;
  mod.level = reinterpret_cast<double *>(bytes);
  bytes += ports * sizeof(double);
  mod.value = reinterpret_cast<int32_t *>(bytes);
  bytes += ports * sizeof(int32_t);
  mod.target = reinterpret_cast<Target *>(bytes);
  bytes += ports * sizeof(Target);
  mod.reported = reinterpret_cast<bool *>(bytes);
  bytes += ports;
  mod.paused = reinterpret_cast<bool *>(bytes);
  bytes += ports;
  mod.inertia = bytes;
  bytes += ports;
  mod.inertia_seq = bytes;
}

// Frees the port block of `mod` and clears it.
void free_ports(OutputModule &mod)
{
  if (mod.level != nullptr)
  {
    s_free(mod.level);
  }
  mod = OutputModule{};
}

// Gives `mod` a zeroed port block for `ports` ports, reusing its block when the count matches; false without
// memory (`mod` is then empty).
bool ensure_ports(OutputModule &mod, uint8_t ports)
{
  if (mod.level != nullptr && mod.port_count == ports)
  {
    std::memset(mod.level, 0, port_block_bytes(ports));
    return true;
  }
  free_ports(mod);
  if (ports == 0)
  {
    return true;
  }
  void *block = s_alloc(port_block_bytes(ports));
  if (block == nullptr)
  {
    return false;
  }
  std::memset(block, 0, port_block_bytes(ports));
  carve_ports(mod, block, ports);
  return true;
}

} // namespace

// Installs the allocator hook (nullptr: malloc / free).
void set_allocator(AllocFn alloc, FreeFn release)
{
  s_alloc = alloc != nullptr ? alloc : &std::malloc;
  s_free = release != nullptr ? release : &std::free;
}

// Frees the modules and the array.
List::~List()
{
  clear_list(*this);
  if (modules != nullptr)
  {
    s_free(modules);
  }
}

// Takes the modules of `other`, which becomes empty.
List::List(List &&other) noexcept
    : modules(std::exchange(other.modules, nullptr)), count(std::exchange(other.count, 0)),
      cap(std::exchange(other.cap, 0)), rev(other.rev)
{
}

// Frees this list and takes the modules of `other`, which becomes empty.
List &List::operator=(List &&other) noexcept
{
  if (this != &other)
  {
    clear_list(*this);
    if (modules != nullptr)
    {
      s_free(modules);
    }
    modules = std::exchange(other.modules, nullptr);
    count = std::exchange(other.count, 0);
    cap = std::exchange(other.cap, 0);
    rev = other.rev;
  }
  return *this;
}

// Everything on for the CLU, everything off for the GATE (the file stays as it is).
ListPolicy list_policy(bool gate)
{
  return gate ? ListPolicy{false, false, false} : ListPolicy{};
}

// Frees the port rows of every module; the array stays for reuse.
void clear_list(List &list)
{
  for (uint8_t i = 0; i < list.count; ++i)
  {
    free_targets(list.modules[i]);
    list.modules[i] = Module{};
  }
  list.count = 0;
}

// Deep copy module by module.
bool copy_list(const List &src, List &dst)
{
  if (&src == &dst)
  {
    return true;
  }
  clear_list(dst);
  dst.rev = src.rev;
  if (!grow_array(dst.modules, dst.cap, 0, src.count))
  {
    return false;
  }
  for (uint8_t i = 0; i < src.count; ++i)
  {
    Module &to = dst.modules[i];
    const Module &from = src.modules[i];
    to = from;
    if (!allocate_targets(to, from.port_count))
    {
      to = Module{};
      clear_list(dst);
      return false;
    }
    if (from.port_count != 0)
    {
      std::memcpy(to.target, from.target, from.port_count * sizeof(Target));
    }
    dst.count = static_cast<uint8_t>(i + 1);
  }
  return true;
}

// New module of a known type at the end of the list.
Module *append_module(List &list, const char *type_name)
{
  const TypeDef *type = lookup(type_name);
  if (type == nullptr || list.count >= kMaxModules ||
      !grow_array(list.modules, list.cap, list.count, static_cast<size_t>(list.count) + 1u))
  {
    return nullptr;
  }
  Module &module = list.modules[list.count];
  module = Module{};
  if (!copy_fit(module.type, sizeof module.type, type->name) || !allocate_targets(module, type->port_count))
  {
    module = Module{};
    return nullptr;
  }
  ++list.count;
  return &module;
}

// Frees the modules and the array.
Outputs::~Outputs()
{
  clear_outputs(*this);
  if (modules != nullptr)
  {
    s_free(modules);
  }
}

// Takes the modules of `other`, which becomes empty.
Outputs::Outputs(Outputs &&other) noexcept
    : modules(std::exchange(other.modules, nullptr)), count(std::exchange(other.count, 0)),
      cap(std::exchange(other.cap, 0))
{
}

// Frees this state and takes the modules of `other`, which becomes empty.
Outputs &Outputs::operator=(Outputs &&other) noexcept
{
  if (this != &other)
  {
    clear_outputs(*this);
    if (modules != nullptr)
    {
      s_free(modules);
    }
    modules = std::exchange(other.modules, nullptr);
    count = std::exchange(other.count, 0);
    cap = std::exchange(other.cap, 0);
  }
  return *this;
}

// Frees every port block (every slot of the array, also past `count`).
void clear_outputs(Outputs &outputs)
{
  for (uint8_t i = 0; i < outputs.cap; ++i)
  {
    free_ports(outputs.modules[i]);
  }
  outputs.count = 0;
}

// Copy with block reuse: a slot keeps its block when the port count matches; slots past the new count are freed.
bool copy_outputs(const Outputs &src, Outputs &dst)
{
  if (&src == &dst)
  {
    return true;
  }
  if (!grow_array(dst.modules, dst.cap, dst.cap, src.count))
  {
    clear_outputs(dst);
    return false;
  }
  for (uint8_t i = src.count; i < dst.cap; ++i)
  {
    free_ports(dst.modules[i]);
  }
  dst.count = 0;
  for (uint8_t i = 0; i < src.count; ++i)
  {
    const OutputModule &from = src.modules[i];
    OutputModule &to = dst.modules[i];
    if (!ensure_ports(to, from.port_count))
    {
      clear_outputs(dst);
      return false;
    }
    to.sn = from.sn;
    to.hub = from.hub;
    std::memcpy(to.type, from.type, sizeof to.type);
    if (from.port_count != 0)
    {
      std::memcpy(to.level, from.level, port_block_bytes(from.port_count));
    }
    dst.count = static_cast<uint8_t>(i + 1);
  }
  return true;
}

namespace
{

// Polish user-facing texts of Error, indexed by its value (None first, SensorPresent last).
constexpr const char *kErrorMessages[] = {
    "ok",
    "nieobsługiwana wersja listy urządzeń",
    "za dużo pozycji: najwyżej 48 modułów TF-Bus i 160 czujników 1-Wire",
    "nieznany typ modułu",
    "nieprawidłowy typ wartości",
    "brak wymaganego pola",
    "numer seryjny: liczba od 1 do 2147483647",
    "numer seryjny modułu się powtarza",
    "numer seryjny modułu nie może być numerem openClu",
    "nazwa: 1-32 znaki, bez znaków sterujących",
    "nieznany port modułu",
    "cel portu: pusty albo do 33 znaków A-Z, a-z, 0-9, _ - . / (format wtyczka/kanał)",
    "brak pamięci na listę urządzeń",
    "Lista modułów zmieniła się – odśwież",
    "Panel dotykowy: dozwolony tylko jeden moduł SMART_PANEL_FM_4",
    "czujnik 1-Wire: wybierz moduł, do którego jest podłączony",
    "czujnik 1-Wire: moduł nadrzędny musi być na liście (DIGITAL_INPUT_MINI_FM albo ANALOG_DIN)",
    "czujnik 1-Wire: najwyżej 25 czujników na jednym module",
    "moduł nadrzędny podaje się tylko dla czujnika 1-Wire",
    "typu urządzenia nie można zmienić – usuń je i dodaj nowe",
    "typ modułu jest niedostępny na tej płytce",
    "Limit tej płytki: za dużo modułów TF-Bus",
    "zestaw modułów tej płytki jest stały – nie można dodać, usunąć ani zmienić modułu",
    "moduł wbudowany ma stałe podłączenia do wejść i wyjść płytki – nie można ich zmienić",
    "czujnik 1-Wire tej płytki nie może zostać odpięty ani przeniesiony",
    "termometr 1-Wire odpowiada: odłącz go przed usunięciem",
};
static_assert(sizeof kErrorMessages / sizeof kErrorMessages[0] == static_cast<size_t>(Error::SensorPresent) + 1,
              "one text per Error value");

} // namespace

// Stores the board limits, each clamped to its CLU bound.  Start only (see the header).
void set_limits(const Limits &limits)
{
  s_limits.bus_modules = static_cast<uint8_t>(std::min<size_t>(limits.bus_modules, kMaxBusModules));
  s_limits.sensors = static_cast<uint8_t>(std::min<size_t>(limits.sensors, kMaxSensors));
  s_limits.sensors_per_hub = static_cast<uint8_t>(std::min<size_t>(limits.sensors_per_hub, kMaxSensorsPerHub));
}

// Returns the board limits in force.
const Limits &limits()
{
  return s_limits;
}

// Returns a Polish user-facing error message for the given Error code ("ok" for a value out of range).
const char *error_message(Error error)
{
  const auto index = static_cast<size_t>(error);
  return index < sizeof kErrorMessages / sizeof kErrorMessages[0] ? kErrorMessages[index] : kErrorMessages[0];
}

// Writes the message of `result`; ModuleTypeNotOnBoard names the refused type, the count errors name the board
// limits (on a board with the CLU limits the same text as error_message()).
void describe_error(const ValidationResult &result, char *out, size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return;
  }
  const Limits &lim = limits();
  switch (result.error)
  {
  case Error::ModuleTypeNotOnBoard:
    std::snprintf(out, cap, "Typ modułu %s jest niedostępny na tej płytce", result.type);
    return;
  case Error::SnInvalid:
  {
    // The range of the module type (TF-Bus 1..2147483647, 1-Wire 1..4294967295); without a type the TF-Bus text.
    const TypeDef *type = lookup(result.type);
    if (type == nullptr)
    {
      break;
    }
    std::snprintf(out, cap, "numer seryjny: liczba od 1 do %lu", static_cast<unsigned long>(type->sn_max));
    return;
  }
  case Error::SensorPresent:
    // The ROM of the answering thermometer (check_sensor_removal); it fits the 80-byte PUT message.
    std::snprintf(out, cap, "termometr 1-Wire %s odpowiada: odłącz go przed usunięciem", result.type);
    return;
  case Error::TooManyModules:
    std::snprintf(out, cap, "Limit tej płytki: %u moduły TF-Bus", static_cast<unsigned>(lim.bus_modules));
    return;
  case Error::TooMany:
    std::snprintf(out, cap, "za dużo pozycji: najwyżej %u modułów TF-Bus i %u czujników 1-Wire",
                  static_cast<unsigned>(lim.bus_modules), static_cast<unsigned>(lim.sensors));
    return;
  case Error::HubFull:
    std::snprintf(out, cap, "czujnik 1-Wire: najwyżej %u czujników na jednym module",
                  static_cast<unsigned>(lim.sensors_per_hub));
    return;
  default:
    break;
  }
  std::snprintf(out, cap, "%s", error_message(result.error));
}

// Every catalogue type, without the SmartPanel bit on a board without the SmartPanel feature.
TypeMask type_mask(bool smartpanel)
{
  return smartpanel ? kAllTypes : (kAllTypes & ~(TypeMask{1} << kSmartPanelIndex));
}

// True when bit `index` of `allowed` is set and `index` is a catalogue type.
bool type_allowed(TypeMask allowed, size_t index)
{
  return index < type_count() && (allowed & (TypeMask{1} << index)) != 0;
}

// Returns the number of known module types in the catalogue.
size_t type_count()
{
  return sizeof kTypes / sizeof kTypes[0];
}

// Fills `out` with the type at `index`.  Returns false if index is out of range.
bool type_at(size_t index, TypeView &out)
{
  if (index >= type_count())
  {
    return false;
  }
  const TypeDef &type = kTypes[index];
  out.name = type.name;
  out.hw_type = type.hw_type;
  out.hw_ver = type.hw_ver;
  out.fw_type = type.fw_type;
  out.fw_api_ver = type.fw_api_ver;
  out.fw_ver = type.fw_ver;
  out.port_count = type.port_count;
  out.one_wire = type.one_wire;
  out.hub = type.hub;
  return true;
}

// Looks up a type by name and fills `out`.  Returns false if not found.
bool find_type(const char *name, TypeView &out)
{
  const TypeDef *type = lookup(name);
  if (type == nullptr)
  {
    return false;
  }
  const size_t index = static_cast<size_t>(type - kTypes);
  return type_at(index, out);
}

// Fills `out` with the port at `index` within `type_name`.
// Returns false if the type is unknown or index is out of range.
bool port_at(const char *type_name, uint8_t index, PortView &out)
{
  const TypeDef *type = lookup(type_name);
  if (type == nullptr || index >= type->port_count)
  {
    return false;
  }
  out.id = type->ports[index].id;
  out.kind = type->ports[index].kind;
  return true;
}

// Linear search of the catalogue by hardware type (each type has its own, kTypes).
const char *type_name_of_hw(uint8_t hw)
{
  for (size_t i = 0; i < type_count(); ++i)
  {
    TypeView v{};
    if (type_at(i, v) && v.hw_type == hw)
    {
      return v.name;
    }
  }
  return nullptr;
}

// Linear search of the type's port list by id.
bool port_is_input(const char *type_name, const char *port_id)
{
  const TypeDef *type = lookup(type_name);
  if (type == nullptr || port_id == nullptr)
  {
    return false;
  }
  for (uint8_t i = 0; i < type->port_count; ++i)
  {
    if (std::strcmp(type->ports[i].id, port_id) == 0)
    {
      return type->ports[i].kind == PortKind::In;
    }
  }
  return false;
}

namespace
{

// Object class of a port: the port's own class (SmartPanel sensors), DIN / DOUT by direction,
// AnalogIN / AnalogOUT / ONEW_SENSOR by the value
// kind.  false for the supply voltage (and any port without an element class).
bool class_of_port(const PortDef &port, ObjectClass &object_class)
{
  if (port.own_class)
  {
    object_class = port.object;
    return true;
  }
  if (port.kind == PortKind::In || port.kind == PortKind::Out)
  {
    object_class = port.kind == PortKind::In ? ObjectClass::Din : ObjectClass::Dout;
    return true;
  }
  switch (port.value)
  {
  case ValueKind::AnalogIn: object_class = ObjectClass::AnalogIn; return true;
  case ValueKind::AnalogOut: object_class = ObjectClass::AnalogOut; return true;
  case ValueKind::Temperature: object_class = ObjectClass::OneWire; return true;
  case ValueKind::None:
  case ValueKind::Voltage:
  case ValueKind::Light:
    break;
  }
  return false;
}

} // namespace

// DIN 3, DOUT 4, AnalogIN 12, AnalogOUT 13, ONEW_SENSOR 23, PANELSENSTEMP 20, PANELSENSLIGHT 21.
uint8_t lua_class_of(ObjectClass object_class)
{
  switch (object_class)
  {
  case ObjectClass::Din: return kLuaClassDin;
  case ObjectClass::Dout: return kLuaClassDout;
  case ObjectClass::AnalogIn: return kLuaClassAnalogIn;
  case ObjectClass::AnalogOut: return kLuaClassAnalogOut;
  case ObjectClass::OneWire: return kLuaClassOneWire;
  case ObjectClass::PanelSensTemp: return kLuaClassPanelSensTemp;
  case ObjectClass::PanelSensLight: return kLuaClassPanelSensLight;
  }
  return kLuaClassDout;
}

// Maps a position in the port list to (class, number in class) by counting the ports of
// the same class that precede it.
bool object_of_port(const char *type_name, uint8_t position, ObjectClass &object_class, uint8_t &number)
{
  const TypeDef *type = lookup(type_name);
  ObjectClass found = ObjectClass::Dout;
  if (type == nullptr || position >= type->port_count || !class_of_port(type->ports[position], found))
  {
    return false;
  }
  uint8_t before = 0;
  for (uint8_t i = 0; i < position; ++i)
  {
    ObjectClass other = ObjectClass::Dout;
    if (class_of_port(type->ports[i], other) && other == found)
    {
      ++before;
    }
  }
  object_class = found;
  number = before;
  return true;
}

// Maps (class, number in class) back to the position: the `number`-th port of that class.
bool port_of_object(const char *type_name, ObjectClass object_class, uint8_t number, uint8_t &position)
{
  const TypeDef *type = lookup(type_name);
  if (type == nullptr)
  {
    return false;
  }
  uint8_t seen = 0;
  for (uint8_t i = 0; i < type->port_count; ++i)
  {
    ObjectClass other = ObjectClass::Dout;
    if (!class_of_port(type->ports[i], other) || other != object_class)
    {
      continue;
    }
    if (seen == number)
    {
      position = i;
      return true;
    }
    ++seen;
  }
  return false;
}

// Fills the value channel of a numeric port.
bool value_info(const char *type_name, uint8_t position, ValueInfo &out)
{
  const TypeDef *type = lookup(type_name);
  if (type == nullptr || position >= type->port_count || type->ports[position].value == ValueKind::None)
  {
    return false;
  }
  const PortDef &port = type->ports[position];
  out.kind = port.value;
  out.unit = port.unit;
  out.min = port.min;
  out.max = port.max;
  return true;
}

// API names of the value kinds (docs/api.md).
const char *value_kind_name(ValueKind kind)
{
  switch (kind)
  {
  case ValueKind::Voltage: return "voltage";
  case ValueKind::AnalogIn: return "analog_in";
  case ValueKind::AnalogOut: return "analog_out";
  case ValueKind::Temperature: return "temperature";
  case ValueKind::Light: return "light";
  case ValueKind::None: break;
  }
  return "";
}

// Writes the AnalogOUT value into the port of the module with `sn`.
bool set_output_level(Outputs &outputs, uint32_t sn, uint8_t number, double volts)
{
  for (uint8_t m = 0; m < outputs.count; ++m)
  {
    if (outputs.modules[m].sn != sn)
    {
      continue;
    }
    uint8_t position = 0;
    if (!port_of_object(outputs.modules[m].type, ObjectClass::AnalogOut, number, position))
    {
      return false;
    }
    if (position >= outputs.modules[m].port_count)
    {
      return false;
    }
    outputs.modules[m].level[position] = volts;
    return true;
  }
  return false;
}

// Writes the DIN state into the port of the module with `sn`.
bool set_din_value(Outputs &outputs, uint32_t sn, uint8_t din_number, bool on)
{
  for (uint8_t m = 0; m < outputs.count; ++m)
  {
    if (outputs.modules[m].sn != sn)
    {
      continue;
    }
    uint8_t position = 0;
    if (!port_of_object(outputs.modules[m].type, ObjectClass::Din, din_number, position) ||
        position >= outputs.modules[m].port_count)
    {
      return false;
    }
    outputs.modules[m].value[position] = on ? 1 : 0;
    return true;
  }
  return false;
}

namespace
{

// Finds the module by SN and checks that the position is a value input with a source (not the supply
// voltage); nullptr otherwise.
OutputModule *value_input_module(Outputs &outputs, uint32_t sn, uint8_t position)
{
  for (uint8_t m = 0; m < outputs.count && m < kMaxModules; ++m)
  {
    if (outputs.modules[m].sn != sn)
    {
      continue;
    }
    const TypeDef *type = lookup(outputs.modules[m].type);
    if (type == nullptr || position >= type->port_count || position >= outputs.modules[m].port_count ||
        type->ports[position].kind != PortKind::Value || type->ports[position].value == ValueKind::Voltage)
    {
      return nullptr;
    }
    return &outputs.modules[m];
  }
  return nullptr;
}

} // namespace

// Stores the reported flag of a value input port.
bool set_value_reported(Outputs &outputs, uint32_t sn, uint8_t position, bool reported)
{
  OutputModule *mod = value_input_module(outputs, sn, position);
  if (mod == nullptr)
  {
    return false;
  }
  mod->reported[position] = reported;
  return true;
}

// Stores the last value of a value input port.
bool set_value_level(Outputs &outputs, uint32_t sn, uint8_t position, double value)
{
  OutputModule *mod = value_input_module(outputs, sn, position);
  if (mod == nullptr)
  {
    return false;
  }
  mod->level[position] = value;
  return true;
}

// Stores the paused flag of a value input port.
bool set_value_paused(Outputs &outputs, uint32_t sn, uint8_t position, bool paused)
{
  OutputModule *mod = value_input_module(outputs, sn, position);
  if (mod == nullptr)
  {
    return false;
  }
  mod->paused[position] = paused;
  return true;
}

// Object class of the port decides the sink; the scale follows the CLU report units (value_io.h:
// AnalogIN in 1/100 V, ONEW_SENSOR in 1/10 degree).
bool value_report(const char *type_name, uint8_t position, double value, ValueReport &out)
{
  const TypeDef *type = lookup(type_name);
  if (type == nullptr || position >= type->port_count || type->ports[position].kind != PortKind::Value)
  {
    return false;
  }
  ObjectClass cls = ObjectClass::Dout;
  uint8_t number = 0;
  if (!object_of_port(type_name, position, cls, number))
  {
    return false;
  }
  ValueReport r;
  r.number = number;
  r.value = value;
  switch (cls)
  {
  case ObjectClass::AnalogIn:
    r.sink = ValueSink::AnalogIn;
    r.scaled = static_cast<int32_t>(std::lround(value * 100.0));
    break;
  case ObjectClass::OneWire:
    // Hundredths: the hub works on them (value_events hub_report.h); lround removes the binary error of a
    // decimal value, the hub then truncates to tenths.
    r.sink = ValueSink::OneWire;
    r.scaled = static_cast<int32_t>(std::lround(value * 100.0));
    break;
  case ObjectClass::PanelSensTemp: r.sink = ValueSink::PanelTemp; break;
  case ObjectClass::PanelSensLight: r.sink = ValueSink::PanelLight; break;
  case ObjectClass::Din:
  case ObjectClass::Dout:
  case ObjectClass::AnalogOut:
    return false;
  }
  out = r;
  return true;
}

// Numeric input ports with a binding source that no source reported yet (the supply voltage and the unbound
// ANALOG_DIN supply AnalogIN are constant readings, never "no data").
size_t value_port_issues(const Outputs &outputs, ValueIssue *out, size_t cap, size_t &total)
{
  total = 0;
  size_t written = 0;
  for (uint8_t m = 0; m < outputs.count && m < kMaxModules; ++m)
  {
    const TypeDef *type = lookup(outputs.modules[m].type);
    if (type == nullptr)
    {
      continue;
    }
    for (uint8_t p = 0; p < type->port_count && p < outputs.modules[m].port_count; ++p)
    {
      const PortDef &port = type->ports[p];
      if (port.kind != PortKind::Value || port.value == ValueKind::Voltage || outputs.modules[m].reported[p] ||
          outputs.modules[m].paused[p] || unbound_supply_port(outputs.modules[m], p))
      {
        continue;
      }
      ++total;
      if (out != nullptr && written < cap)
      {
        out[written] = ValueIssue{outputs.modules[m].sn, m, p};
        ++written;
      }
    }
  }
  return written;
}

namespace
{

// Keeps what survives a list change of port `p` of the new module `dst` from the old module `old`: a DOUT value,
// an AnalogOUT level and a DIN Inertion byte with its send counter, matched by object class and number.
void keep_port(OutputModule &dst, const OutputModule &old, uint8_t p)
{
  ObjectClass object_class = ObjectClass::Dout;
  uint8_t number = 0;
  uint8_t old_position = 0;
  if (!object_of_port(dst.type, p, object_class, number) ||
      !port_of_object(old.type, object_class, number, old_position) || old_position >= old.port_count)
  {
    return;
  }
  switch (object_class)
  {
  case ObjectClass::Dout: dst.value[p] = old.value[old_position]; break;
  // AnalogOUT values survive the same way (the value channel of the port, plan step 4.2).
  case ObjectClass::AnalogOut: dst.level[p] = old.level[old_position]; break;
  case ObjectClass::Din:
    dst.inertia[p] = old.inertia[old_position];
    dst.inertia_seq[p] = old.inertia_seq[old_position];
    break;
  default: break;
  }
}

// The old module with `sn` in `outputs`, or nullptr.
const OutputModule *find_output(const Outputs &outputs, uint32_t sn)
{
  for (uint8_t i = 0; i < outputs.count; ++i)
  {
    if (outputs.modules[i].sn == sn)
    {
      return &outputs.modules[i];
    }
  }
  return nullptr;
}

} // namespace

// Builds the new state beside the old one (the kept values are read from it), then replaces the old one.  A new
// list starts without reports and pauses: the data sources report again.
bool refresh_outputs(const List &list, Outputs &outputs)
{
  Outputs next;
  if (!grow_array(next.modules, next.cap, 0, list.count))
  {
    return false;
  }
  for (uint8_t m = 0; m < list.count; ++m)
  {
    const Module &from = list.modules[m];
    OutputModule &dst = next.modules[m];
    if (!ensure_ports(dst, from.port_count))
    {
      return false;
    }
    next.count = static_cast<uint8_t>(m + 1);
    dst.sn = from.sn;
    dst.hub = from.hub;
    std::memcpy(dst.type, from.type, sizeof dst.type);
    if (from.port_count != 0)
    {
      std::memcpy(dst.target, from.target, from.port_count * sizeof(Target));
    }
    const OutputModule *old = find_output(outputs, from.sn);
    for (uint8_t p = 0; old != nullptr && p < dst.port_count; ++p)
    {
      keep_port(dst, *old, p);
    }
  }
  outputs = std::move(next);
  return true;
}

// Byte and send counter of the DIN port; the counter skips 0 (0 = nothing sent since the last load).
bool set_din_inertia(Outputs &outputs, uint32_t sn, uint8_t din_number, uint8_t byte)
{
  for (uint8_t m = 0; m < outputs.count && m < kMaxModules; ++m)
  {
    OutputModule &mod = outputs.modules[m];
    if (mod.sn != sn)
    {
      continue;
    }
    uint8_t position = 0;
    if (!port_of_object(mod.type, ObjectClass::Din, din_number, position) || position >= mod.port_count)
    {
      return false;
    }
    mod.inertia[position] = byte;
    const auto next = static_cast<uint8_t>(mod.inertia_seq[position] + 1u);
    mod.inertia_seq[position] = next == 0 ? 1u : next;
    return true;
  }
  return false;
}

// Zeroes the bytes and counters of every module.
void clear_din_inertia(Outputs &outputs)
{
  for (uint8_t m = 0; m < outputs.count; ++m)
  {
    OutputModule &mod = outputs.modules[m];
    if (mod.port_count != 0)
    {
      std::memset(mod.inertia, 0, mod.port_count);
      std::memset(mod.inertia_seq, 0, mod.port_count);
    }
  }
}

// The sensor's `hub` SN names a module of the list; its type gives the rules.
HubType sensor_hub_type(const Outputs &outputs, uint32_t sensor_sn)
{
  uint32_t hub = 0;
  for (uint8_t m = 0; m < outputs.count && m < kMaxModules; ++m)
  {
    if (outputs.modules[m].sn == sensor_sn)
    {
      hub = outputs.modules[m].hub;
      break;
    }
  }
  if (hub == 0)
  {
    return HubType::None;
  }
  for (uint8_t m = 0; m < outputs.count && m < kMaxModules; ++m)
  {
    if (outputs.modules[m].sn != hub)
    {
      continue;
    }
    if (std::strcmp(outputs.modules[m].type, "ANALOG_DIN") == 0)
    {
      return HubType::AnalogDin;
    }
    return std::strcmp(outputs.modules[m].type, "DIGITAL_INPUT_MINI_FM") == 0 ? HubType::DigitalInputMini
                                                                               : HubType::None;
  }
  return HubType::None;
}

// True for the supply AnalogIN position of an ANALOG_DIN whose target is empty.
bool unbound_supply_port(const OutputModule &mod, uint8_t position)
{
  uint8_t supply = 0;
  return std::strcmp(mod.type, "ANALOG_DIN") == 0 &&
         port_of_object(mod.type, ObjectClass::AnalogIn, kAnalogDinSupplyInput, supply) && supply == position &&
         position < mod.port_count && mod.target[position][0] == '\0';
}

// Load outcome from the three steps, the first failing one wins.
FileLoad classify_file_load(bool read, bool parsed, const ValidationResult &result)
{
  if (!read)
  {
    return FileLoad::NoFile;
  }
  if (!parsed)
  {
    return FileLoad::ParseError;
  }
  return result.ok() ? FileLoad::Loaded : FileLoad::Rejected;
}

// A failed read wins over the other three steps.
FileLoad classify_file_load(bool read, bool read_failed, bool parsed, const ValidationResult &result)
{
  return read_failed ? FileLoad::ReadError : classify_file_load(read, parsed, result);
}

// See grenton_devices.h.
bool file_save_allowed(FileLoad load)
{
  return load != FileLoad::ReadError;
}

// ANALOG_DIN modules whose ain6 port target is empty.
size_t unbound_supply_inputs(const Outputs &outputs, uint32_t *sn_out, size_t cap)
{
  size_t written = 0;
  for (uint8_t m = 0; m < outputs.count && m < kMaxModules; ++m)
  {
    const OutputModule &mod = outputs.modules[m];
    uint8_t position = 0;
    if (!port_of_object(mod.type, ObjectClass::AnalogIn, kAnalogDinSupplyInput, position) ||
        !unbound_supply_port(mod, position))
    {
      continue;
    }
    if (written < cap && sn_out != nullptr)
    {
      sn_out[written] = mod.sn;
      ++written;
    }
  }
  return written;
}

// Reported, unpaused value ports with a non-OneWire sink, in module and port order.
size_t held_value_reports(const Outputs &outputs, HeldValueReport *out, size_t cap)
{
  size_t total = 0;
  for (uint8_t m = 0; m < outputs.count && m < kMaxModules; ++m)
  {
    const OutputModule &mod = outputs.modules[m];
    for (uint8_t p = 0; p < mod.port_count; ++p)
    {
      ValueReport report;
      if (!mod.reported[p] || mod.paused[p] || !value_report(mod.type, p, mod.level[p], report) ||
          report.sink == ValueSink::OneWire || report.sink == ValueSink::None)
      {
        continue;
      }
      if (out != nullptr && total < cap)
      {
        out[total] = HeldValueReport{mod.sn, report};
      }
      ++total;
    }
  }
  return total;
}

// First slot from 1 whose default SN no module of `list` has (at most kMaxModules + 1 slots looked at).
uint32_t free_default_sn(uint32_t clu_sn, const List &list)
{
  for (uint32_t slot = 1; slot <= kMaxModules + 1u; ++slot)
  {
    const uint32_t sn = default_sn(clu_sn, slot);
    bool used = false;
    for (uint8_t i = 0; i < list.count && !used; ++i)
    {
      used = list.modules[i].sn == sn;
    }
    if (!used)
    {
      return sn;
    }
  }
  return default_sn(clu_sn, kMaxModules + 1u);
}

// Computes the default serial number for slot `slot` (1-based) relative to
// `clu_sn`, matching the algorithm in tools/grenton-sim/lib/device.js.
uint32_t default_sn(uint32_t clu_sn, uint32_t slot)
{
  uint32_t value = (clu_sn + slot) & kSnMax;
  if (value == 0 || value == clu_sn)
  {
    value = (value + 1u) & kSnMax;
  }
  if (value == 0)
  {
    value = 1;
  }
  return value;
}

// Returns an empty module list (no memory taken).
List make_empty()
{
  return List{};
}

// TF-Bus modules and 1-Wire sensors of `list` (the limits modules / sensors).
void count_kinds(const List &list, size_t &bus, size_t &sensors)
{
  bus = 0;
  sensors = 0;
  for (uint8_t i = 0; i < list.count; ++i)
  {
    const TypeDef *type = lookup(list.modules[i].type);
    if (type != nullptr && type->one_wire)
    {
      ++sensors;
    }
    else
    {
      ++bus;
    }
  }
}

namespace
{

// Removes the last module of `list` (a rolled-back add).
void remove_last(List &list)
{
  if (list.count == 0)
  {
    return;
  }
  --list.count;
  free_targets(list.modules[list.count]);
  list.modules[list.count] = Module{};
}

// Index in `list` of the TF-Bus module (not a 1-Wire sensor) number `nth` (0-based), or list.count without one.
uint8_t nth_bus_module(const List &list, size_t nth)
{
  size_t seen = 0;
  for (uint8_t i = 0; i < list.count; ++i)
  {
    const TypeDef *type = lookup(list.modules[i].type);
    if (type != nullptr && type->one_wire)
    {
      continue;
    }
    if (seen == nth)
    {
      return i;
    }
    ++seen;
  }
  return list.count;
}

// TooMany when `list` has more TF-Bus modules than kMaxBusModules (the CLU bound, "modules"); TooManyModules when it
// has more than the board limit (field "modules[i]" = the first extra module); TooMany ("sensors") with more 1-Wire
// sensors than the board limit; ok otherwise.
ValidationResult check_counts(const List &list)
{
  size_t bus = 0;
  size_t sensors = 0;
  count_kinds(list, bus, sensors);
  if (bus > kMaxBusModules)
  {
    return fail(Error::TooMany, "modules");
  }
  if (bus > s_limits.bus_modules)
  {
    char path[sizeof ValidationResult::field];
    std::snprintf(path, sizeof path, "modules[%u]",
                  static_cast<unsigned>(nth_bus_module(list, s_limits.bus_modules)));
    return fail(Error::TooManyModules, path);
  }
  return sensors > s_limits.sensors ? fail(Error::TooMany, "sensors") : ok_result();
}

// First module of `list` whose known type is not in `allowed`: ModuleTypeNotOnBoard with field "modules[i]" and the
// type; unknown types are left to validate() (TypeUnknown).
ValidationResult check_types_offered(const List &list, TypeMask allowed)
{
  for (uint8_t i = 0; i < list.count; ++i)
  {
    const TypeDef *type = lookup(list.modules[i].type);
    if (type == nullptr || type_allowed(allowed, static_cast<size_t>(type - kTypes)))
    {
      continue;
    }
    char path[sizeof ValidationResult::field];
    std::snprintf(path, sizeof path, "modules[%u]", static_cast<unsigned>(i));
    ValidationResult result = fail(Error::ModuleTypeNotOnBoard, path);
    std::snprintf(result.type, sizeof result.type, "%s", type->name);
    return result;
  }
  return ok_result();
}

// At most one SMART_PANEL_FM_4 per controller (D-26): SmartPanelDuplicate with field "modules" otherwise.
ValidationResult check_single_panel(const List &list)
{
  uint8_t smart_panel_count = 0;
  for (uint8_t i = 0; i < list.count; ++i)
  {
    if (is_smart_panel(list.modules[i].type))
    {
      ++smart_panel_count;
    }
  }
  return smart_panel_count > 1 ? fail(Error::SmartPanelDuplicate, "modules") : ok_result();
}

} // namespace

// Drops the last module of `list` (remove_last).
void remove_last_module(List &list)
{
  remove_last(list);
}

// Appends a new module of `type_name` with a default SN to `list`.
// Rolls back and returns the error if validation fails after insertion.
ValidationResult add_module(List &list, uint32_t clu_sn, const char *type_name, TypeMask allowed)
{
  const TypeDef *type = lookup(type_name);
  if (type == nullptr)
  {
    return fail(Error::TypeUnknown, "type");
  }
  const uint32_t sn = free_default_sn(clu_sn, list);
  Module *module = append_module(list, type->name);
  if (module == nullptr)
  {
    return list.count >= kMaxModules ? fail(Error::TooMany, type->one_wire ? "sensors" : "modules")
                                     : fail(Error::NoMemory, "modules");
  }
  if (!copy_fit(module->name, sizeof module->name, type->name))
  {
    remove_last(list);
    return fail(Error::TypeUnknown, "type");
  }
  module->sn = sn;
  const ValidationResult checked = validate(clu_sn, list, allowed);
  if (!checked.ok())
  {
    remove_last(list);
  }
  return checked;
}

namespace
{
// Checks module `i` of `list`: type known, SN in the type range and not openClu's, no earlier duplicate, name,
// hub of a 1-Wire sensor and the port targets.  The first error with its field path, else ok.
ValidationResult check_module(uint32_t clu_sn, const List &list, uint8_t i)
{
  const Module &module = list.modules[i];
  char path[sizeof ValidationResult::field];
  const TypeDef *type = lookup(module.type);
  std::snprintf(path, sizeof path, "modules[%u].type", static_cast<unsigned>(i));
  if (type == nullptr)
  {
    return fail(Error::TypeUnknown, path);
  }
  std::snprintf(path, sizeof path, "modules[%u].sn", static_cast<unsigned>(i));
  if (module.sn < 1 || module.sn > type->sn_max)
  {
    ValidationResult result = fail(Error::SnInvalid, path);
    std::snprintf(result.type, sizeof result.type, "%s", type->name);
    return result;
  }
  if (module.sn == clu_sn)
  {
    return fail(Error::SnIsPanel, path);
  }
  for (uint8_t j = 0; j < i; ++j)
  {
    if (list.modules[j].sn == module.sn)
    {
      return fail(Error::SnDuplicate, path);
    }
  }
  std::snprintf(path, sizeof path, "modules[%u].name", static_cast<unsigned>(i));
  if (!name_ok(module.name))
  {
    return fail(Error::NameInvalid, path);
  }
  std::snprintf(path, sizeof path, "modules[%u].hub", static_cast<unsigned>(i));
  const Error hub = check_hub(list, i, *type);
  if (hub != Error::None)
  {
    return fail(hub, path);
  }
  for (uint8_t p = 0; p < type->port_count && p < module.port_count; ++p)
  {
    if (module.target[p][0] == '\0')
    {
      continue;
    }
    std::snprintf(path, sizeof path, "modules[%u].ports.%s", static_cast<unsigned>(i), type->ports[p].id);
    if (!target_ok(module.target[p]))
    {
      return fail(Error::TargetInvalid, path);
    }
  }
  return {};
}
} // namespace

// Validates all modules in `list`: type known, SN in range, no duplicates,
// name non-empty, targets well-formed, at most one SmartPanel, every type offered by the board (`allowed`).
// Returns the first error found.
ValidationResult validate(uint32_t clu_sn, const List &list, TypeMask allowed)
{
  const ValidationResult counts = check_counts(list);
  if (!counts.ok())
  {
    return counts;
  }
  const ValidationResult offered = check_types_offered(list, allowed);
  if (!offered.ok())
  {
    return offered;
  }
  const ValidationResult single_panel = check_single_panel(list);
  if (!single_panel.ok())
  {
    return single_panel;
  }
  for (uint8_t i = 0; i < list.count; ++i)
  {
    const ValidationResult one = check_module(clu_sn, list, i);
    if (!one.ok())
    {
      return one;
    }
  }
  // The set rule through its hook (Z-802); without one (no set) nothing to check, like check_module_set() of an
  // empty set.
  const ModuleSetHooks &hooks = module_set_hooks();
  return hooks.check != nullptr ? hooks.check(clu_sn, list) : ValidationResult{};
}

namespace
{

// True when `sn` is the serial number of a hub module of `list`.
bool is_hub_sn(const List &list, uint32_t sn)
{
  for (uint8_t j = 0; j < list.count; ++j)
  {
    const TypeDef *type = lookup(list.modules[j].type);
    if (type != nullptr && type->hub && list.modules[j].sn == sn)
    {
      return true;
    }
  }
  return false;
}

// TypeChanged on the first module of `next` whose SN is on `base` with another type.
ValidationResult check_types_kept(const List &base, const List &next)
{
  for (uint8_t i = 0; i < next.count; ++i)
  {
    for (uint8_t j = 0; j < base.count; ++j)
    {
      if (base.modules[j].sn == next.modules[i].sn && std::strcmp(base.modules[j].type, next.modules[i].type) != 0)
      {
        char path[sizeof ValidationResult::field];
        std::snprintf(path, sizeof path, "modules[%u].type", static_cast<unsigned>(i));
        return fail(Error::TypeChanged, path);
      }
    }
  }
  return ok_result();
}

} // namespace

// First hub module of `list` (list order) that carries fewer than limits().sensors_per_hub sensors, or 0.
uint32_t hub_with_room(const List &list)
{
  for (uint8_t j = 0; j < list.count; ++j)
  {
    const TypeDef *type = lookup(list.modules[j].type);
    if (type == nullptr || !type->hub)
    {
      continue;
    }
    size_t sensors = 0;
    for (uint8_t k = 0; k < list.count; ++k)
    {
      const TypeDef *other = lookup(list.modules[k].type);
      sensors += other != nullptr && other->one_wire && list.modules[k].hub == list.modules[j].sn ? 1 : 0;
    }
    if (sensors < s_limits.sensors_per_hub)
    {
      return list.modules[j].sn;
    }
  }
  return 0;
}

// Two passes: first every orphan gets a hub with room (counting the sensors already placed), then the list is
// compacted over the orphans that found none.
void fix_orphan_sensors(List &list, OrphanFix &fix)
{
  fix = OrphanFix{};
  bool drop[kMaxModules] = {};
  for (uint8_t i = 0; i < list.count; ++i)
  {
    Module &module = list.modules[i];
    const TypeDef *type = lookup(module.type);
    if (type == nullptr || !type->one_wire || (module.hub != 0 && is_hub_sn(list, module.hub)))
    {
      continue;
    }
    // Not counted on any hub while it looks for one.
    module.hub = 0;
    const uint32_t hub = hub_with_room(list);
    if (hub == 0)
    {
      drop[i] = true;
      if (fix.dropped < OrphanFix::kCap)
      {
        fix.dropped_sn[fix.dropped] = module.sn;
      }
      ++fix.dropped;
      continue;
    }
    module.hub = hub;
    if (fix.moved < OrphanFix::kCap)
    {
      fix.moved_sn[fix.moved] = module.sn;
      fix.moved_hub[fix.moved] = hub;
    }
    ++fix.moved;
  }
  uint8_t keep = 0;
  for (uint8_t i = 0; i < list.count; ++i)
  {
    if (drop[i])
    {
      free_targets(list.modules[i]);
      continue;
    }
    if (keep != i)
    {
      list.modules[keep] = list.modules[i];
    }
    ++keep;
  }
  for (uint8_t i = keep; i < list.count; ++i)
  {
    list.modules[i] = Module{};
  }
  list.count = keep;
}

// Exports bus-module identity rows from `list` into `out[0..cap-1]`.
// Returns false if cap < list.count or any module type is unknown.
bool export_bus(const List &list, BusModule *out, size_t cap, size_t &count)
{
  count = 0;
  if (out == nullptr && list.count > 0)
  {
    return false;
  }
  if (cap < list.count)
  {
    return false;
  }
  for (uint8_t i = 0; i < list.count; ++i)
  {
    if (lookup(list.modules[i].type) == nullptr)
    {
      return false;
    }
  }
  // Two passes: TF-Bus modules first, 1-Wire sensors after them (config.txt of CLU220000001, F-03).
  size_t row_index = 0;
  for (int pass = 0; pass < 2; ++pass)
  {
    const bool want_one_wire = pass == 1;
    for (uint8_t i = 0; i < list.count; ++i)
    {
      const TypeDef *type = lookup(list.modules[i].type);
      if (type->one_wire != want_one_wire)
      {
        continue;
      }
      BusModule &row = out[row_index];
      ++row_index;
      row.sn = list.modules[i].sn;
      row.hw_type = type->hw_type;
      row.hw_ver = type->hw_ver;
      row.fw_type = type->fw_type;
      row.fw_api_ver = type->fw_api_ver;
      row.fw_ver = type->fw_ver;
      row.one_wire = type->one_wire;
      row.no_supply = type->no_supply;
    }
  }
  count = row_index;
  return true;
}

// Serialises `list` to a JSON object with keys schema, rev and modules.
// Ports with empty targets are omitted.
void to_json(const List &list, JsonObject out)
{
  out["schema"] = kSchemaVersion;
  out["rev"] = list.rev;
  JsonArray modules = out["modules"].to<JsonArray>();
  const uint8_t n = list.count <= kMaxModules ? list.count : static_cast<uint8_t>(kMaxModules);
  for (uint8_t i = 0; i < n; ++i)
  {
    const Module &module = list.modules[i];
    JsonObject item = modules.add<JsonObject>();
    item["type"] = static_cast<const char *>(module.type);
    item["sn"] = module.sn;
    item["name"] = static_cast<const char *>(module.name);
    if (module.hub != 0)
    {
      item["hub"] = module.hub;
    }
    const TypeDef *type = lookup(module.type);
    if (type == nullptr)
    {
      continue;
    }
    JsonObject ports;
    bool opened = false;
    for (uint8_t p = 0; p < type->port_count && p < module.port_count; ++p)
    {
      if (module.target[p][0] == '\0')
      {
        continue;
      }
      if (!opened)
      {
        ports = item["ports"].to<JsonObject>();
        opened = true;
      }
      ports[type->ports[p].id] = static_cast<const char *>(module.target[p]);
    }
  }
}

namespace
{

// `schema` (when given) must be kSchemaVersion; with `check_rev` a given `rev` must equal `base.rev` (the client
// request path; a file load is not compared against an empty base, a startup regression in 0.1.90-0.1.92).
ValidationResult check_header(const List &base, JsonObjectConst in, bool check_rev)
{
  if (!in["schema"].isNull() && !in["schema"].isUnbound() &&
      (!in["schema"].is<int64_t>() || in["schema"].as<int64_t>() != static_cast<int64_t>(kSchemaVersion)))
  {
    return fail(in["schema"].is<int64_t>() ? Error::Schema : Error::TypeMismatch, "schema");
  }
  if (!check_rev || in["rev"].isNull() || in["rev"].isUnbound())
  {
    return ok_result();
  }
  if (!in["rev"].is<int64_t>())
  {
    return fail(Error::TypeMismatch, "rev");
  }
  const int64_t client_rev = in["rev"].as<int64_t>();
  return client_rev < 0 || static_cast<uint32_t>(client_rev) != base.rev ? fail(Error::RevMismatch, "rev")
                                                                         : ok_result();
}

// The modules of `in` into `next`: a copy of `base` when `modules` is missing, else every entry of the array.
ValidationResult read_modules(const List &base, JsonObjectConst in, List &next)
{
  if (in["modules"].isNull() || in["modules"].isUnbound())
  {
    return copy_list(base, next) ? ok_result() : fail(Error::NoMemory, "modules");
  }
  if (!in["modules"].is<JsonArrayConst>())
  {
    return fail(Error::TypeMismatch, "modules");
  }
  const JsonArrayConst modules = in["modules"].as<JsonArrayConst>();
  if (modules.size() > kMaxModules)
  {
    return fail(Error::TooMany, "modules");
  }
  uint8_t index = 0;
  for (JsonVariantConst item : modules)
  {
    if (!item.is<JsonObjectConst>())
    {
      char path[sizeof ValidationResult::field];
      std::snprintf(path, sizeof path, "modules[%u]", static_cast<unsigned>(index));
      return fail(Error::TypeMismatch, path);
    }
    const ValidationResult read = read_module(item.as<JsonObjectConst>(), index, next);
    if (!read.ok())
    {
      return read;
    }
    ++index;
  }
  return ok_result();
}

} // namespace

// Applies the JSON `in` onto a copy of `base` and writes the result to `out`.
// `check_rev` controls whether a `rev` field in `in` is validated against `base.rev`.
// Pass check_rev=false when loading from file so the counter does not reset on restart
// (a startup regression in 0.1.90-0.1.92, fixed in 0.1.93).
ValidationResult apply_json(uint32_t clu_sn, const List &base, JsonObjectConst in, List &out,
                            bool check_rev, OrphanFix *orphans, TypeMask allowed, FixedMigration *migration)
{
  const ValidationResult header = check_header(base, in, check_rev);
  if (!header.ok())
  {
    return header;
  }
  // The working list holds only pointers; its modules come from the allocator hook as they are read.
  List next;
  const ValidationResult read = read_modules(base, in, next);
  if (!read.ok())
  {
    return read;
  }
  const ModuleSetHooks &hooks = module_set_hooks();
  if (orphans != nullptr && module_set().count > 0 && hooks.build != nullptr)
  {
    // A file of a board with a fixed module set is brought to the set (other modules dropped, sensors re-hung); the
    // rule through its hook (Z-802).
    List built;
    const ValidationResult fixed = hooks.build(clu_sn, next, built, *orphans, allowed, migration);
    if (!fixed.ok())
    {
      return fixed;
    }
    next = std::move(built);
  }
  else if (orphans != nullptr)
  {
    fix_orphan_sensors(next, *orphans);
  }
  // A client write keeps the type of every module already on the list (same SN) and, with a locked module set,
  // every sensor; loading a file has no base.
  ValidationResult checked = check_rev ? check_types_kept(base, next) : ok_result();
  if (checked.ok() && check_rev && hooks.sensors_kept != nullptr)
  {
    checked = hooks.sensors_kept(base, next);
  }
  if (!checked.ok())
  {
    return checked;
  }
  const ValidationResult valid = validate(clu_sn, next, allowed);
  if (!valid.ok())
  {
    return valid;
  }
  // Carry the rev from the file when loading (check_rev=false), otherwise
  // increment it so every client write gets a fresh counter value.
  next.rev = check_rev ? (base.rev + 1u) : (in["rev"].is<int64_t>()
                                               ? static_cast<uint32_t>(in["rev"].as<int64_t>())
                                               : 0u);
  out = std::move(next);
  return valid;
}

// Only IO_MODULE_DIN_8 forces its voltage record.
BusRequestEffect force_status_effect(const char *type)
{
  BusRequestEffect e;
  e.supply_report = type != nullptr && std::strcmp(type, "IO_MODULE_DIN_8") == 0;
  return e;
}

// The module side of a reset per type (see the header).
BusRequestEffect reset_effect(const char *type)
{
  BusRequestEffect e;
  if (type == nullptr)
  {
    return e;
  }
  const bool io8 = std::strcmp(type, "IO_MODULE_DIN_8") == 0;
  e.io8_reset = io8;
  e.supply_report = io8 || std::strcmp(type, "DIGITAL_INPUT_MINI_FM") == 0;
  e.analog_out_reset = std::strcmp(type, "ANALOG_DIN") == 0;
  return e;
}

// Root members and module members apply_json() reads; everything else is dropped while parsing.
void put_filter(JsonDocument &filter)
{
  filter.clear();
  filter["schema"] = true;
  filter["rev"] = true;
  JsonObject module = filter["modules"].add<JsonObject>();
  for (const char *key : {"type", "sn", "hub", "name", "ports"})
  {
    module[key] = true;
  }
}

// A raw value other than an array ('[') or null ('n') was dropped to null by the filter: a number stands in for it.
void restore_modules_kind(JsonObject in, char modules_first)
{
  if (modules_first != '\0' && modules_first != '[' && modules_first != 'n')
  {
    in["modules"] = 0;
  }
}

// Schema exactly the supported version and rev plain digits (no sign, no leading zero, at most uint32) other than
// `list_rev`.
bool stale_rev_early(const char *schema_raw, const char *rev_raw, uint32_t list_rev)
{
  char schema_text[8];
  std::snprintf(schema_text, sizeof schema_text, "%u", static_cast<unsigned>(kSchemaVersion));
  if (schema_raw == nullptr || rev_raw == nullptr || std::strcmp(schema_raw, schema_text) != 0)
  {
    return false;
  }
  const std::size_t len = std::strlen(rev_raw);
  constexpr std::size_t kUint32Digits = 10;
  if (len == 0 || len > kUint32Digits || (len > 1 && rev_raw[0] == '0'))
  {
    return false;
  }
  uint64_t rev = 0;
  for (std::size_t i = 0; i < len; ++i)
  {
    if (rev_raw[i] < '0' || rev_raw[i] > '9')
    {
      return false;
    }
    rev = rev * 10u + static_cast<uint64_t>(rev_raw[i] - '0');
  }
  return rev != list_rev;
}

} // namespace grenton::devices
