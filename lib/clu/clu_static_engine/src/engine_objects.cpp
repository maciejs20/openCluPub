// Object calls of the static engine (static_engine.h): the feature cells, the FeatureHost the module logic drives,
// and get / set / execute of the element and module objects as the Lua engine's class plugins answer them
// (modules_objects io_din8 / value_io, clu_objects module_obj; the generic cell rules of grenton_runtime
// Vm::stub_get / stub_set / stub_execute).  The CLU object is engine_clu.cpp, the Storage object engine_vars.cpp.

#include "static_engine.h"

#include "engine_cells.h"

#include <cstring>

#include "analog_in.h"
#include "event_plan.h"
#include "feature_tables.h"
#include "io8.h"
#include "lua_args.h"
#include "storage_space.h"
#include "typed_cells.h"

namespace grenton::static_engine
{
namespace
{

namespace io8 = module_logic::io8;
namespace ain = module_logic::analog_in;
namespace ow = module_logic::one_wire;
namespace tc = module_logic::typed_cells;
namespace space = grenton::runtime::storage_space;

// Flags of a feature cell: engine_cells.h.
using namespace cells;

// Argument `i` of a call or nil (a missing argument reads as none, lua_isnoneornil).
const ss::Value &arg_at(const ss::Value *args, std::uint8_t argc, std::uint8_t i)
{
  static const ss::Value kNil{};
  return i < argc ? args[i] : kNil;
}

} // namespace

// --- cells ---

// The cell of `feature` of `slot` when the object has one in use.
bool Engine::cell(int slot, int feature, std::size_t &at) const
{
  const Slot *s = this->slot(slot);
  if (s == nullptr || feature < 0 || feature >= s->cells)
  {
    return false;
  }
  at = static_cast<std::size_t>(s->first) + static_cast<std::size_t>(feature);
  return (flags_[at] & kUsed) != 0;
}

// A cell as the Lua engine pushes it (push_feature): text, boolean, integer or float.
ss::Value Engine::cell_value(std::size_t at) const
{
  const std::uint8_t f = flags_[at];
  if ((f & kText) != 0)
  {
    return text_value(text_index_[at] != kNoText ? std::string_view(texts_[text_index_[at]]) : std::string_view());
  }
  if ((f & kBool) != 0)
  {
    return bool_value(values_[at] != 0);
  }
  if ((f & kInt) != 0)
  {
    return int_value(static_cast<std::int64_t>(values_[at]));
  }
  return float_value(values_[at]);
}

// Writes `value` into a writable cell by its type like write_feature_cell: a text from a string or number, a flag
// from a boolean or number (non-zero = on), a number (an integer kept as such); any other type changes nothing.
void Engine::write_cell(std::size_t at, const ss::Value &value)
{
  const std::uint8_t f = flags_[at];
  if ((f & kText) != 0)
  {
    char buf[kNumberTextMax];
    std::string_view text;
    if (text_index_[at] != kNoText && check_string(value, buf, text))
    {
      const std::size_t n = text.size() < kTextCap - 1 ? text.size() : kTextCap - 1;
      std::memcpy(texts_[text_index_[at]], text.data(), n);
      texts_[text_index_[at]][n] = '\0';
    }
    return;
  }
  double number = 0;
  if ((f & kBool) != 0)
  {
    if (value.kind == ss::ArgKind::Boolean)
    {
      values_[at] = value.integer != 0 ? 1 : 0;
    }
    else if (check_number(value, number))
    {
      values_[at] = number != 0 ? 1 : 0;
    }
    return;
  }
  if (!check_number(value, number))
  {
    return;
  }
  flags_[at] = static_cast<std::uint8_t>(is_integer(value) ? (f | kInt) : (f & ~kInt));
  values_[at] = is_integer(value) ? static_cast<double>(value.integer) : number;
}

// --- FeatureHost ---

// An integer read of a numeric cell (read_int_feature).
bool Engine::read_int(int slot, int feature, std::int64_t &value)
{
  std::size_t at = 0;
  if (!cell(slot, feature, at) || (flags_[at] & kText) != 0)
  {
    return false;
  }
  value = static_cast<std::int64_t>(values_[at]);
  return true;
}

// An integer write of a numeric cell (write_int_feature: the cell becomes an integer, not a flag).
bool Engine::write_int(int slot, int feature, std::int64_t value)
{
  std::size_t at = 0;
  if (!cell(slot, feature, at) || (flags_[at] & kText) != 0)
  {
    return false;
  }
  flags_[at] = static_cast<std::uint8_t>((flags_[at] | kInt) & ~kBool);
  values_[at] = static_cast<double>(value);
  return true;
}

// A float write of a numeric cell (write_float_feature).
bool Engine::write_number(int slot, int feature, double value)
{
  std::size_t at = 0;
  if (!cell(slot, feature, at) || (flags_[at] & kText) != 0)
  {
    return false;
  }
  flags_[at] = static_cast<std::uint8_t>(flags_[at] & ~(kInt | kBool));
  values_[at] = value;
  return true;
}

// Events of the module logic go to the queue; the static grammar has no access to the event arguments, so the
// argument is not kept (the handlers are action lists).
void Engine::raise(int slot, int event)
{
  queue(slot, event, false);
}

// See raise().
void Engine::raise_int(int slot, int event, std::int64_t)
{
  queue(slot, event, false);
}

// See raise().
void Engine::raise_number(int slot, int event, double)
{
  queue(slot, event, false);
}

// The platform clock.
std::uint32_t Engine::now_ms()
{
  return pf_.now_ms(pf_.ctx);
}

// Module SN of an element (0 for any other object or a stub: never reported to the bridge).
std::uint32_t Engine::module_sn(int slot)
{
  const Slot *s = this->slot(slot);
  return s != nullptr && p_.t.objects[slot].kind == ss::ObjectKind::Element ? s->sn : 0;
}

// Number of an element within its class.
std::uint8_t Engine::element_number(int slot)
{
  const Slot *s = this->slot(slot);
  return s != nullptr ? s->number : 0;
}

// The first element of class `class_id` of module `sn` with number `number` (find_module_element).
int Engine::find_element(int class_id, std::uint32_t sn, std::uint8_t number)
{
  for (std::uint16_t i = 0; slots_ != nullptr && i < p_.objects; ++i)
  {
    const ss::Object &o = p_.t.objects[i];
    if (o.kind == ss::ObjectKind::Element && slots_[i].kind != Kind::None && o.cls == class_id &&
        slots_[i].sn == sn && slots_[i].number == number)
    {
      return i;
    }
  }
  return -1;
}

// The CLU object's feature as a number (the model, else its cells).
double Engine::clu_feature(int feature)
{
  const Slot *s = slot(clu_slot_);
  const double *cells = s != nullptr && s->cells == grenton::runtime::clu_object::kFeatureCount ? values_ + s->first
                                                                                                 : nullptr;
  return grenton::runtime::clu_object::feature_number(clu_, cells, feature);
}

// --- calls ---

// Dispatch by kind.  A RemoteClu, a virtual object or a stub has no features: nil (the stub of the Lua engine).
bool Engine::call_get(int slot, std::uint8_t feature, ss::Value &out)
{
  Slot *s = slots_ != nullptr && slot >= 0 && slot < p_.objects ? &slots_[slot] : nullptr;
  out = nil_value();
  if (s == nullptr)
  {
    return true;
  }
  switch (s->kind)
  {
  case Kind::Clu:
    return get_clu(slot, feature, out);
  case Kind::Storage:
    return get_storage(feature, out);
  case Kind::Module:
  {
    // lModuleClass_Connected: the cell as a boolean.
    std::size_t at = 0;
    if (feature == module_logic::tables::kModuleConnected && cell(slot, feature, at))
    {
      out = bool_value(values_[at] != 0);
    }
    return true;
  }
  default:
    return get_element(*s, slot, feature, out);
  }
}

// Dispatch by kind; objects without a setter of their own take a writable cell; the reply is nil unless said.
bool Engine::call_set(int slot, std::uint8_t feature, const ss::Value &value, ss::Value &out)
{
  Slot *s = slots_ != nullptr && slot >= 0 && slot < p_.objects ? &slots_[slot] : nullptr;
  out = nil_value();
  if (s == nullptr)
  {
    return true;
  }
  switch (s->kind)
  {
  case Kind::Clu:
    return set_clu(slot, feature, value, out);
  case Kind::Storage:
    // Both properties are read only: a set of Keys answers the key list (lStorage_Keys ignores the direction,
    // dump 311609, Z-846), a set of UsedSpace nil.
    return feature == space::kPropKeys ? get_storage(feature, out) : true;
  case Kind::Dout:
  case Kind::Din:
  case Kind::Supply:
  case Kind::OneWire:
    return set_element(*s, slot, feature, value, out);
  default:
  {
    std::size_t at = 0;
    if (cell(slot, feature, at) && (flags_[at] & kWritable) != 0)
    {
      write_cell(at, value);
    }
    return true;
  }
  }
}

// Dispatch by kind; every method replies nil (a class without methods too).
bool Engine::call_execute(int slot, std::uint8_t method, const ss::Value *args, std::uint8_t argc, ss::Value &out)
{
  Slot *s = slots_ != nullptr && slot >= 0 && slot < p_.objects ? &slots_[slot] : nullptr;
  out = nil_value();
  if (s == nullptr)
  {
    return true;
  }
  switch (s->kind)
  {
  case Kind::Clu:
    return execute_clu(method, args, argc);
  case Kind::Storage:
    return execute_storage(slot, method, args, argc, out);
  case Kind::Dout:
  case Kind::Supply:
    return execute_element(*s, slot, method, args, argc);
  default:
    return true;
  }
}

// Reads of the element classes: DOUT Frequency from the CLU, AnalogIN and ONEW_SENSOR fields, else the cell.
bool Engine::get_element(const Slot &s, int slot, std::uint8_t feature, ss::Value &out)
{
  if (s.kind == Kind::Dout && feature == io8::kFeatFrequency)
  {
    out = int_value(io8::dout_frequency(*this));
    return true;
  }
  if (s.kind == Kind::Supply)
  {
    double v = 0;
    if (ain::get_feature(supply_[s.extra], feature, v))
    {
      out = float_value(v);
      return true;
    }
  }
  if (s.kind == Kind::OneWire)
  {
    const ow::Value v = ow::get_feature(sensors_[s.extra].fields, feature);
    switch (v.type)
    {
    case ow::ValueType::Nil:
      return true;
    case ow::ValueType::Number:
      out = float_value(v.number);
      return true;
    case ow::ValueType::Integer:
      out = int_value(v.integer);
      return true;
    case ow::ValueType::None:
      break;
    }
  }
  std::size_t at = 0;
  if (cell(slot, feature, at))
  {
    out = cell_value(at);
  }
  return true;
}

// DOUT setters with the argument checks of the CLU (write_dout): Value (checknumber), VoltageType (checkinteger as
// uint32), VoltageValue (checknumber as float), Overload (checknumber); Power and Frequency read only; the typed
// cells StatisticState, Load and DistributedLogicGroup (set_typed).  `handled` false for the other features (the
// cell).
bool Engine::set_dout(int slot, std::uint8_t feature, const ss::Value &value, bool &handled)
{
  double number = 0;
  std::int64_t integer = 0;
  handled = true;
  switch (feature)
  {
  case io8::kValue:
    if (!check_number(value, number)) return false;
    io8::dout_write_value(*this, slot, number);
    return true;
  case io8::kFeatVoltageType:
    if (!check_integer(value, integer)) return false;
    io8::dout_set_voltage_type(*this, slot, static_cast<std::uint32_t>(integer));
    return true;
  case io8::kFeatVoltageValue:
    if (!check_number(value, number)) return false;
    io8::dout_set_voltage_value(*this, slot, static_cast<float>(number));
    return true;
  case io8::kFeatOverload:
    if (!check_number(value, number)) return false;
    io8::dout_set_overload(*this, slot, number);
    return true;
  case io8::kFeatPower:
  case io8::kFeatFrequency:
    return true;
  default:
    return set_typed(slot, tc::kDout, feature, value, handled);
  }
}

// DIN setters (write_din): Inertion (checknumber), InputType (checkinteger) and the typed cells HoldDelay,
// HoldInterval, StatisticState, Load, DistributedLogicGroup (set_typed); `handled` false for the cells.
bool Engine::set_din(int slot, std::uint8_t feature, const ss::Value &value, bool &handled)
{
  if (feature != io8::kFeatInertion && feature != io8::kFeatInputType)
  {
    return set_typed(slot, tc::kDin, feature, value, handled);
  }
  handled = true;
  double number = 0;
  std::int64_t integer = 0;
  if (feature == io8::kFeatInertion)
  {
    if (!check_number(value, number)) return false;
    io8::din_set_inertion(*this, slot, number);
  }
  else if (feature == io8::kFeatInputType)
  {
    if (!check_integer(value, integer)) return false;
    io8::din_set_input_type(*this, slot, integer);
  }
  return true;
}

// Typed cells of `layout` (module_logic typed_cells, Z-844, like modules_objects write_typed_cell): checknumber or
// checkinteger by the feature (false = the Lua error of a wrong argument), then the CLU conversion.  `handled` false
// when `feature` is not a typed cell.
bool Engine::set_typed(int slot, const tc::Layout &layout, std::uint8_t feature, const ss::Value &value, bool &handled)
{
  const tc::Arg arg = tc::arg_kind(layout, feature);
  handled = arg != tc::Arg::None;
  double number = 0;
  std::int64_t integer = 0;
  if ((arg == tc::Arg::Number && !check_number(value, number)) ||
      (arg == tc::Arg::Integer && !check_integer(value, integer)))
  {
    return false;
  }
  tc::store(*this, layout, slot, feature, number, integer);
  return true;
}

// AnalogIN and ONEW_SENSOR fields: a read-only field takes nothing (the CLU pushes nil, no argument check), a
// writable one checknumber; `handled` false for a feature without a field (the cell).
bool Engine::set_field(const Slot &s, std::uint8_t feature, const ss::Value &value, bool &handled)
{
  const bool supply = s.kind == Kind::Supply;
  const bool read_only = supply ? ain::feature_access(feature) == ain::Access::ReadOnly
                                : ow::feature_access(feature) == ow::Access::ReadOnly;
  const bool writable = supply ? ain::feature_access(feature) == ain::Access::Writable
                               : ow::feature_access(feature) == ow::Access::Writable;
  handled = read_only || writable;
  double number = 0;
  if (!writable)
  {
    return true;
  }
  if (!check_number(value, number))
  {
    return false;
  }
  if (supply)
  {
    ain::set_feature(supply_[s.extra], feature, number);
  }
  else
  {
    ow::set_feature(sensors_[s.extra].fields, feature, number);
  }
  return true;
}

// Setters of the element classes by kind; a feature none of them takes goes to its writable cell.
bool Engine::set_element(Slot &s, int slot, std::uint8_t feature, const ss::Value &value, ss::Value &)
{
  bool handled = false;
  bool ok = true;
  if (s.kind == Kind::Dout)
  {
    ok = set_dout(slot, feature, value, handled);
  }
  else if (s.kind == Kind::Din)
  {
    ok = set_din(slot, feature, value, handled);
  }
  else if (s.kind == Kind::Supply)
  {
    ok = set_typed(slot, tc::kAnalogIn, feature, value, handled);
    if (!handled)
    {
      ok = set_field(s, feature, value, handled);
    }
  }
  else if (s.kind == Kind::OneWire)
  {
    ok = set_field(s, feature, value, handled);
  }
  if (handled)
  {
    return ok;
  }
  std::size_t at = 0;
  if (cell(slot, feature, at) && (flags_[at] & kWritable) != 0)
  {
    write_cell(at, value);
  }
  return true;
}

// Methods: DOUT 0 Switch / 1 SwitchOn / 2 SwitchOff with the time as (uint32)luaL_checkinteger (missing = error, like
// lDoutClass_Switch ann:119932; other DOUT methods read no argument),
// 3 SetVoltageType / 4 SetVoltageValue like their setters; AnalogIN the methods of lAnalogINClass_Methods (the
// feature each one sets, SetInertia without effect).  Other methods change nothing.
bool Engine::execute_element(Slot &s, int slot, std::uint8_t method, const ss::Value *args, std::uint8_t argc)
{
  ss::Value ignored;
  const ss::Value &a0 = arg_at(args, argc, 0);
  if (s.kind == Kind::Supply)
  {
    const int feature = ain::method_feature(method);
    return feature < 0 || set_element(s, slot, static_cast<std::uint8_t>(feature), a0, ignored);
  }
  if (method == io8::kMethodSetVoltageType || method == io8::kMethodSetVoltageValue)
  {
    const auto feature = static_cast<std::uint8_t>(method == io8::kMethodSetVoltageType ? io8::kFeatVoltageType
                                                                                          : io8::kFeatVoltageValue);
    return set_element(s, slot, feature, a0, ignored);
  }
  std::int64_t time = 0;
  const bool timed = method == io8::kMethodSwitch || method == io8::kMethodSwitchOn || method == io8::kMethodSwitchOff;
  if (timed && !check_integer(a0, time))
  {
    return false;
  }
  io8::dout_execute(*this, slot, method, static_cast<std::uint32_t>(time));
  return true;
}

// --- module inputs ---

// The supply report to every PowerSupplyVoltage (report_supply_voltages of value_io).
void Engine::report_supply(std::uint32_t hundredths)
{
  for (std::uint16_t i = 0; slots_ != nullptr && i < p_.objects; ++i)
  {
    if (slots_[i].kind == Kind::Supply)
    {
      ain::report(*this, i, supply_[slots_[i].extra], hundredths);
    }
  }
}

// An AnalogIN report (apply_analog_input of value_io): the element of class 12 with that number on the module.
void Engine::apply_analog(std::uint32_t sn, std::uint8_t number, std::uint32_t hundredths)
{
  const int slot = find_element(ain::kClass, sn, number);
  if (slot >= 0 && slots_[slot].kind == Kind::Supply)
  {
    ain::report(*this, slot, supply_[slots_[slot].extra], hundredths);
  }
}

// A DIN level through the module logic (the TF-Bus gate, InputType, press timing); nothing without a project.
void Engine::apply_din_input(std::uint32_t sn, std::uint8_t number, bool level)
{
  if (slots_ != nullptr)
  {
    io8::apply_din_input(*this, sn, number, level);
  }
}

// The sensor's object (number 0 on its own module), the hub limit for a sensor new on its hub, then the report path
// of the module logic.
void Engine::apply_one_wire(std::uint32_t sn, const ow::Report &report, std::uint8_t hub_limit)
{
  const int slot = find_element(ow::kClass, sn, 0);
  if (slot < 0 || slots_[slot].kind != Kind::OneWire)
  {
    return;
  }
  SensorState &state = sensors_[slots_[slot].extra];
  if (report.has_ident && report.hub_sn != 0 && state.fields.hub_sn != report.hub_sn)
  {
    std::uint8_t on_hub = 0;
    for (std::uint16_t i = 0; i < sensor_count_; ++i)
    {
      on_hub = static_cast<std::uint8_t>(on_hub + (sensors_[i].fields.hub_sn == report.hub_sn));
    }
    if (!ow::hub_accepts(on_hub, hub_limit))
    {
      return;
    }
  }
  ow::apply_report(*this, slot, state.fields, state.hub, report);
}

// The module deadlines of Switch / SwitchOff.
void Engine::poll_outputs(std::uint32_t now_ms)
{
  if (slots_ != nullptr)
  {
    io8::poll_outputs(*this, now_ms);
  }
}

// Time to the next module deadline.
std::uint32_t Engine::outputs_left_ms(std::uint32_t now_ms) const
{
  return slots_ != nullptr ? io8::outputs_left_ms(now_ms) : UINT32_MAX;
}

} // namespace grenton::static_engine
