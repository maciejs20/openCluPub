#pragma once

// Internal header of the PCF857x plugin: run state of channels and instances, the plugin state variables and the
// functions shared by pcf857x_plugin.cpp (poll loop, bindings, view), pcf857x_chip.cpp (register-level chip I/O) and
// pcf857x_instances.cpp (instance start/stop, own buses).  Not included outside src/plugins/pcf857x/.
//
// Thread safety: every type, variable and function here belongs to the cluplug task.

#include <cstddef>
#include <cstdint>

#include "board_expander.h"
#include "channel_binding.h"
#include "din_channel_filter.h"
#include "edge_merge.h"
#include "bsp/i2c_bus.h"
#include "pcf_model.h"
#include "plugins/host/port_lookup.h"
#include "plugins/pcf857x/own_i2c.h"
#include "plugins/pcf857x/pcf857x_view.h"

namespace plugins::pcf857x::detail
{

using port_lookup::DinTarget;

// Run state of one channel (cluplug task).
struct Chan
{
  char id[kPcfChannelIdMax + 1] = {};
  DinChannelFilter dinf;
  EdgeMergeState edge;
  DinTarget target{};
  bool level = false;      // din: last sample level; dout: level driven
  bool has_lua = false;    // dout: a DOUT port names the channel and Lua is loaded
  bool bound = false;      // din: a DIN names it
  bool filtered = false;   // din: bound to a module with a module filter
  uint32_t sn = 0;         // module of the port that names the channel (view)
  const char *port = "";
  PortHint hint;           // place of that port in the snapshot copy (port_lookup, Z-771)
};

// Run state of one instance (PSRAM, allocated on start).
struct Inst
{
  PcfInstance pi;
  char name[kPcfNameMax + 1] = {};
  uint8_t bus = own_i2c::kBoardBus;
  PcfState state = PcfState::Off;
  bool active = false;          // I/O runs (state ok or no_ack)
  bool write_failed = false;    // the chip refused the last write (NACK, bus error, bus stopped)
  bool write_pending = false;   // the bus stayed busy: the write goes again on the retry grid, not a chip fault
  uint32_t last_write_try = 0;
  uint16_t levels = 0;          // logical output levels (bit = channel)
  // Input port: the last word read, whether one was read, whether the last read failed (NACK, bus error) and the
  // time of the last read attempt (INT-gated / retry decision of pcf_model).
  uint16_t word = 0;
  bool has_word = false;
  bool read_failed = false;
  uint32_t last_try = 0;
  // Register port (TCA9554): time of the last configuration check and whether a lost configuration was logged
  // (pcf_config_verdict(), op. 2026-11-29).
  uint32_t last_config_check = 0;
  bool config_lost = false;
  Chan ch[kPcfMaxChannels];
};

// Work memory of the plugin (PSRAM, allocated once).
struct Work
{
  board_model::BusesConfig cfg;   // bus configuration in effect
  board_model::BusesConfig next;  // scratch for a new one
  bool bus_failed[board_model::kMaxI2cBuses] = {};
  bool bus_conflict[board_model::kMaxI2cBuses] = {}; // not started for a pin conflict (Z-874 A4-03)
  Published pub;
};

extern Work *s_w;
extern Inst *s_inst[kSlots];
extern bool s_started;
// The instances started by init() follow a deep-sleep wake (wake cause set): they keep the chip's latch.
extern bool s_from_sleep;
extern uint16_t s_seen_rev;
extern uint32_t s_seen_gen;
// Binding sequence (grenton::port_targets_seq) of the last binding check (Z-771): a snapshot copy after a DOUT value
// change keeps the bindings; new bus lists force the next check.  cluplug task only.
extern uint32_t s_checked_targets;
extern bool s_lua_loaded;
extern uint32_t s_lua_loads;
extern bool s_force_apply;
// The saved bus lists could not be copied (copy_saved timeout): the next poll reads them again.
extern bool s_buses_pending;

// True for a bit of `mask`.
inline bool has_bit(uint16_t mask, uint8_t bit)
{
  return (mask & (1u << bit)) != 0;
}

// Chip I/O (pcf857x_chip.cpp).  Contracts are on the definitions.
i2c_bus::Result read_chip(const Inst &in, uint8_t reg, uint8_t *buf, size_t len, uint32_t lock_wait_ms);
bool read_port(Inst &in, uint32_t now_ms, uint16_t &word);
void write_levels(Inst &in, uint16_t levels, uint32_t now_ms);
void check_config(Inst &in, uint32_t now_ms);
void update_state(Inst &in, uint32_t now_ms);

// Instances and own buses (pcf857x_instances.cpp).  Contracts are on the definitions.
int bus_index(const board_model::BusesConfig &cfg, const char *bus);
void start_instance(uint8_t slot, const PcfInstance &pi, const char *name, int bus, PcfState conflict,
                    uint32_t now_ms);
void stop_instance(uint8_t slot, uint32_t now_ms);
void apply_buses(const board_model::BusesConfig &next, uint32_t now_ms);

} // namespace plugins::pcf857x::detail
