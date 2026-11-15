// Lua-free core of the CLU object (class 0): model features, setter rules and replies, State seed, method effects and
// the OnInit gate (clu_object.h).  Shared by the Lua engine and the static engine; no state of its own.

#include "clu_object.h"

#include "timer_step.h"

namespace grenton::runtime::clu_object
{

using namespace clu_objects::clu;

// lLocalCluClass_Init part of the model: AnalogIn defaults, poll timer, alive time.
void construct(Model &model)
{
  construct_bus(model.bus);
  init_poll(model.poll);
  model.clients_ttl_ms = kClientsTtlDefaultMs;
}

// Clears the model for a new script, keeping the bus first_read/out_of_range flags.
void reset(Model &model)
{
  const bool first_read = model.bus.first_read;
  const bool out_of_range = model.bus.out_of_range;
  model = {};
  model.bus.first_read = first_read;
  model.bus.out_of_range = out_of_range;
}

// State (2) starts at 1, every other cell at 0.
double seed(int index)
{
  return index == kStateIndex ? 1.0 : 0.0;
}

// Argument conversion of each model setter (luaL_checknumber / checkinteger / checkstring of the CLU setter).
ArgKind model_arg(int index)
{
  switch (index)
  {
  case kClientsPollIntervalIndex:
  case kClientsAliveTimeIndex:
  case kBusSensitivityIndex:
  case kBusMaxIndex:
  case kBusMinIndex:
    return ArgKind::Number;
  case kZWaveRoutingIndex:
  case kQosIndex:
    return ArgKind::Integer;
  case kMeasurementKeyIndex:
    return ArgKind::Text;
  case kDiscoveryModeIndex:
  case kBusVoltageIndex:
  case kLastMeasurementSendTimeIndex:
    return ArgKind::None;
  default:
    return ArgKind::Unhandled;
  }
}

// Model setter of `index`; see the header for each feature.
Write write_model(Model &model, int index, const Arg &arg)
{
  Write out{};
  switch (index)
  {
  case kClientsPollIntervalIndex:
    out.reply = set_poll_interval(model.poll, arg.number) ? Reply::Nil : Reply::NumberOne;
    break;
  case kClientsAliveTimeIndex:
    out.reply = set_alive_time(model.clients_ttl_ms, arg.number) ? Reply::Nil : Reply::NumberOne;
    break;
  case kBusSensitivityIndex:
    set_bus_sensitivity(model.bus, arg.number);
    break;
  case kBusMaxIndex:
    set_bus_max(model.bus, arg.number);
    break;
  case kBusMinIndex:
    set_bus_min(model.bus, arg.number);
    break;
  case kZWaveRoutingIndex:
    out.cell = zwave_routing_accepts(arg.integer);
    out.cell_value = arg.integer;
    break;
  case kQosIndex:
    // Only the low word is compared and stored (FUN_00097488).
    if (qos_accepts(arg.integer))
    {
      model.qos = static_cast<std::uint8_t>(static_cast<std::uint64_t>(arg.integer) & 1u);
      out.cell = true;
      out.cell_value = model.qos;
    }
    break;
  case kMeasurementKeyIndex:
    store_measurement_key(model.measurement_key, arg.text);
    break;
  default:
    break;
  }
  return out;
}

// Reader of the model features; Unhandled for the rest.
Read read_model(const Model &model, int index)
{
  Read out{};
  out.kind = ReadKind::Number;
  switch (index)
  {
  case kDiscoveryModeIndex:
    out.kind = ReadKind::Bool;
    break;
  case kClientsPollIntervalIndex:
    out.number = static_cast<double>(model.poll.interval_ms);
    break;
  case kClientsAliveTimeIndex:
    out.number = static_cast<double>(model.clients_ttl_ms / 1000u);
    break;
  case kBusVoltageIndex:
    out.number = model.bus.cur_value;
    break;
  case kBusSensitivityIndex:
    out.number = model.bus.sensitivity;
    break;
  case kBusMaxIndex:
    out.number = model.bus.max;
    break;
  case kBusMinIndex:
    out.number = model.bus.min;
    break;
  case kMeasurementKeyIndex:
    out.kind = model.measurement_key[0] != '\0' ? ReadKind::Text : ReadKind::Nil;
    out.text = model.measurement_key;
    break;
  case kLastMeasurementSendTimeIndex:
    out.kind = ReadKind::Nil;
    break;
  default:
    out.kind = ReadKind::Unhandled;
    break;
  }
  return out;
}

// The model number, else the cell; 0 without cells or out of range.
double feature_number(const Model &model, const double *cells, int index)
{
  const Read read = read_model(model, index);
  if (read.kind == ReadKind::Number)
  {
    return read.number;
  }
  if (read.kind != ReadKind::Unhandled || cells == nullptr || index < 0 || index >= kFeatureCount)
  {
    return 0.0;
  }
  return cells[index];
}

// Effect of a CLU method number.
Method method(int method)
{
  switch (method)
  {
  case 0:
    return Method::AddToLog;
  case 1:
    return Method::ClearLog;
  case 2:
    return Method::SetDateTime;
  default:
    return Method::None;
  }
}

// New start: not initialised, OnInit not run.
void OnInitGate::reset()
{
  system_initialised_ = false;
  done_ = false;
}

// Stamps the start.
void OnInitGate::arm(std::uint32_t now_ms)
{
  armed_ms_ = now_ms;
}

// The start stamp.
std::uint32_t OnInitGate::armed_ms() const
{
  return armed_ms_;
}

// SYSTEM.Init; true the first time.
bool OnInitGate::note_system_init()
{
  if (system_initialised_)
  {
    return false;
  }
  system_initialised_ = true;
  return true;
}

// Whether SYSTEM.Init ran.
bool OnInitGate::system_initialised() const
{
  return system_initialised_;
}

// OnInit due once: initialised, not yet run and one timer step after the stamp.
bool OnInitGate::take_due(std::uint32_t now_ms)
{
  if (!system_initialised_ || done_ || now_ms - armed_ms_ < kLuaTimerStepMs)
  {
    return false;
  }
  done_ = true;
  return true;
}

} // namespace grenton::runtime::clu_object
