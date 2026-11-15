#pragma once

// Purpose: Timer logic shared by the CLU Timer (object_timer_v1.xml, class 6 of CLU_ZWAVE_2) and the GATE Timer
// (object_gate_timer_v2.xml, class 6 of CLU_GATE_MODBUS): Time/Mode setters, Start/Stop/Pause and the 100 ms
// countdown.  Each class gives its indices from its own generated table; an element the class does not have
// (Pause, OnPause on the GATE) has index -1 and is never served.  Where the time left is kept is the class's
// choice (the CLU cell Value, a hidden per-object block on the GATE, which has no Value feature).
// Call only from the grenton task while Lua is active.

#include <cstdint>

struct lua_State;

namespace clu_objects::timer
{

// Indices of one Timer class and the store of its time left.
struct TimerSpec
{
  int class_id = 6;
  int time = -1;     // feature Time (ms)
  int mode = -1;     // feature Mode (0 count-down, 1 interval)
  int state = -1;    // feature State
  int start = -1;    // execute Start
  int stop = -1;     // execute Stop
  int pause = -1;    // execute Pause, -1 = the class has none
  int on_timer = -1; // event OnTimer
  int on_start = -1; // event OnStart
  int on_stop = -1;  // event OnStop
  int on_pause = -1; // event OnPause, -1 = the class has none
  int change = -1;   // internal change vector L_TIMER_EVENT_VECTOR_CR with an int argument, -1 = not raised
  // Reads the time left of `slot` in ms; false when the object has no store.
  bool (*read_left)(lua_State *state, int slot, std::int64_t &left) = nullptr;
  // Writes the time left of `slot` in ms.
  void (*write_left)(lua_State *state, int slot, std::int64_t left) = nullptr;
};

// ClassPlugin::write body: Time or Mode from a Lua number as uint32 (true); false for any other index.
bool write_time_or_mode(const TimerSpec &spec, lua_State *state, int index);

// ClassPlugin::execute body: Start, Stop and (when the class has it) Pause; pushes nil, returns 1.
int execute(const TimerSpec &spec, lua_State *state);

// Tick body: counts down every counting Timer of the class by one 100 ms step in creation order, fires OnTimer
// and re-arms Interval timers.
void tick(const TimerSpec &spec, lua_State *state);

} // namespace clu_objects::timer
