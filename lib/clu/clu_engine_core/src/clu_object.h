#pragma once

// Lua-free core of the CLU object (class 0) shared by the Lua engine (clu_objects clu.cpp) and the static engine
// (src/grenton/lite/): the model features of lLocalCluClass_Properties (poll interval, alive time, bus voltage
// AnalogIn, ZWaveRouting, QoS, MeasurementKey) with the setter rules and the reply of each setter, the State seed, the
// effect of each method and the OnInit timing (OnInitGate).  The clock, log, telnet, NTP and time zone features need
// the engine's host (clock hooks, openClu settings, log file) and stay in the engine.  The decisions of the single
// setters are in clu_model.h.  Plain data, no allocation; the engine keeps one Model per running script and calls
// these functions from the grenton task.

#include "clu_model.h"

#include <cstdint>

namespace grenton::runtime::clu_object
{

// Class id of the local CLU object (CLU XML, lLocalCluClass).
constexpr int kClass = 0;
// Feature indices of lLocalCluClass_Properties (5.15.24 table img:0x21348, 36 entries).
constexpr int kFeatureCount = 36;
constexpr int kStateIndex = 2;
constexpr int kDiscoveryModeIndex = 14;
constexpr int kClientsPollIntervalIndex = 15;
constexpr int kClientsAliveTimeIndex = 16;
// QoS: feature 24 (setter FUN_00097488, N:112217).
constexpr int kQosIndex = 24;
constexpr int kBusVoltageIndex = 27;
constexpr int kBusSensitivityIndex = 28;
constexpr int kBusMaxIndex = 29;
constexpr int kBusMinIndex = 30;
constexpr int kZWaveRoutingIndex = 33;
constexpr int kMeasurementKeyIndex = 34;
constexpr int kLastMeasurementSendTimeIndex = 35;
// OnInit is event 0 of the local CLU (dump:374844), raised with the argument 3456 (on_lua_timer_init,
// US:12846-12853).
constexpr int kOnInitEvent = 0;
constexpr std::int64_t kOnInitArg = 3456;

// State of the model features of one CLU object.  `bus.first_read` and `bus.out_of_range` survive reset(), like the
// CLU, whose voltage task measured once before the first Init.
struct Model
{
  clu_objects::clu::BusVoltage bus;
  clu_objects::clu::PollTimer poll;
  std::uint32_t clients_ttl_ms = 0;
  char measurement_key[clu_objects::clu::kMeasurementKeyMax + 1] = {};
  // QoS (feature 24): 0 or 1, RAM only like the CLU global; 0 after every script load.
  std::uint8_t qos = 0;
};

// lLocalCluClass_Init part of the model (useful-source.c:4614-4648): AnalogIn 0.5/23/25, poll interval 1000 ms with
// the countdown at 0, alive time 60 s.  QoS and MeasurementKey are left as they are (reset() clears them).
void construct(Model &model);
// Script load: the model of the old CLU object is gone; only the bus first_read/out_of_range flags stay.
void reset(Model &model);

// Starting value of the feature cell `index` of a new CLU object: State (2) is 1 (system OK per the XML), others 0.
double seed(int index);

// How a model setter reads its argument, like the luaL_check* call of the CLU setter: None = the argument is not read,
// Unhandled = not a model feature (the engine's own setter or the feature cell).
enum class ArgKind : std::uint8_t
{
  Unhandled,
  None,
  Number,
  Integer,
  Text,
};

// Argument of a model setter, converted by the engine as model_arg() says.
struct Arg
{
  double number = 0;
  std::int64_t integer = 0;
  const char *text = nullptr;
};

// Reply of a model setter: nil, or the number 1 (poll interval / alive time too small, img:0x970e0, img:0x97144).
enum class Reply : std::uint8_t
{
  Nil,
  NumberOne,
};

// Result of write_model(): the reply and, for ZWaveRouting and QoS, the integer to store in the feature cell.
struct Write
{
  Reply reply = Reply::Nil;
  bool cell = false;
  std::int64_t cell_value = 0;
};

// Argument kind of the setter of `index`.
ArgKind model_arg(int index);
// Setter of model feature `index` (model_arg() not Unhandled) with `arg`: DiscoveryMode (14), BusVoltage (27) and
// LastMeasurementSendTime (35) change nothing; ClientsPollInterval (15) and ClientsAliveTime (16) reply 1 when too
// small; bus sensitivity/max/min (28-30) through the AnalogIn setters; ZWaveRouting (33) stores only 0/1; QoS (24) the
// low word 0 or 1; MeasurementKey (34) at most 32 characters.  Any other index replies nil and changes nothing.
Write write_model(Model &model, int index, const Arg &arg);

// Value kind of a model feature read.
enum class ReadKind : std::uint8_t
{
  Unhandled,
  Nil,
  Bool,
  Number,
  Text,
};

// Result of read_model(); `text` points into the model (valid until it changes).
struct Read
{
  ReadKind kind = ReadKind::Unhandled;
  bool flag = false;
  double number = 0;
  const char *text = nullptr;
};

// Reads model feature `index`: DiscoveryMode false (no Z-Wave inclusion, N:112144), the poll interval (15) and alive
// time in seconds (16) as numbers, the bus AnalogIn (27-30), MeasurementKey (34, nil when empty) and
// LastMeasurementSendTime (35, nil); Unhandled for other indices (the engine's feature cell or own reader).
Read read_model(const Model &model, int index);
// Feature `index` as a number for a FeatureHost::clu_feature(): the model number when read_model() gives one, else
// `cells[index]` (`cells` holds kFeatureCount values; nullptr or an index out of range gives 0).
double feature_number(const Model &model, const double *cells, int index);

// Effect of CLU method `method` (execute): AddToLog (0), ClearLog (1), SetDateTime (2); the Z-Wave methods and any
// other number have none (D-22).  Every method replies nil.
enum class Method : std::uint8_t
{
  None,
  AddToLog,
  ClearLog,
  SetDateTime,
};
Method method(int method);

// OnInit timing of the CLU timer (lua_timer_process): the start is stamped (arm), SYSTEM.Init marks the state
// initialised, and OnInit of every CLU object (kOnInitEvent, argument kOnInitArg) becomes due once, when the state is
// initialised and at least kLuaTimerStepMs passed since the stamp (process_init_delay, dump:358605-358622).  Then the
// engine raises it and the init confirmation that unblocks the timers.
class OnInitGate
{
public:
  // New script start: not initialised, OnInit not run; the stamp is kept until arm().
  void reset();
  // Stamps the start at host time `now_ms`.
  void arm(std::uint32_t now_ms);
  // Host time of the start stamp.
  std::uint32_t armed_ms() const;
  // SYSTEM.Init: marks the state initialised; true on the first call since reset().
  bool note_system_init();
  // True after note_system_init().
  bool system_initialised() const;
  // True once, at the first call when OnInit is due at `now_ms` (unsigned difference: safe over the wrap).
  bool take_due(std::uint32_t now_ms);

private:
  std::uint32_t armed_ms_ = 0;
  bool system_initialised_ = false;
  bool done_ = false;
};

} // namespace grenton::runtime::clu_object
