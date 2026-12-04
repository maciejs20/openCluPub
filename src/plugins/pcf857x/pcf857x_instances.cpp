// PCF857x expander plugin, instances and own buses: start and stop of an instance, claim conflicts of the saved
// configuration and the application of a new bus configuration.  Part of the plugin split (pcf857x_internal.h).
//
// Thread safety: cluplug task only; lock order of a transfer as in pcf857x_plugin.cpp.

#include "plugins/pcf857x/pcf857x_internal.h"

#include <Arduino.h>
#include <driver/gpio.h>
#include <esp_sleep.h>

#include <cstdio>
#include <cstring>
#include <new>

#include "app/app_config.h"
#include "board_expander.h"
#include "bsp/board.h"
#include "channel_binding.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "din_channel_filter.h"
#include "edge_merge.h"
#include "grenton/grenton.h"
#include "grenton_devices.h"
#include "output_policy.h"
#include "pcf_model.h"
#include "pin_clock.h"
#include "plugins/host/long_work.h"
#include "plugins/host/port_lookup.h"
#include "plugins/pcf857x/own_i2c.h"
#include "plugins/pcf857x/pcf857x_view.h"
#include "plugins/registry.h"
#include "target_parse.h"

namespace plugins::pcf857x::detail
{
namespace
{

constexpr const char *kTag = "pcf857x";

// Logs a failed GPIO driver call `what` on `gpio` with the IDF error name; returns true when it succeeded.  The pin
// stays as the driver left it (the channel shows its last state).  Caller's task.
bool check_gpio(esp_err_t err, const char *what, int gpio)
{
  if (err != ESP_OK)
  {
    LOGW(kTag, "%s(GPIO%d) failed: %s", what, gpio, esp_err_to_name(err));
    return false;
  }
  return true;
}

// Output start of the started instance `in` (cluplug task): power-up, every output off (output_policy PowerUp);
// after a deep-sleep wake the chip kept its latch, which is the current state (decision 2026-10-09, 4.6): read it
// (the output register of a TCA9554) and write nothing (pcf_model pcf_output_start).  The configuration check of a
// TCA9554 counts from here.
void start_outputs(Inst &in, uint32_t now_ms)
{
  const PcfInstance &pi = in.pi;
  uint8_t latch[2] = {0xFF, 0xFF};
  bool latch_ok = false;
  if constexpr (board::kFeatures.deep_sleep)
  {
    latch_ok = s_from_sleep && pi.out_mask != 0 &&
               read_chip(in, board_model::port_latch_reg(pi.reg_port), latch, pi.count > 8 ? 2u : 1u,
                         cfg::kOwnI2cLockWaitMs) == i2c_bus::Result::Ok;
  }
  const PcfOutputStart st = pcf_output_start(s_from_sleep, latch_ok, static_cast<uint16_t>(latch[0] | latch[1] << 8),
                                             pi.out_mask, pi.invert_mask);
  if (st.write)
  {
    write_levels(in, st.levels, now_ms);
  }
  else
  {
    in.levels = st.levels;
    LOGI(kTag, "%s outputs kept over deep sleep (0x%04X)", pi.id, st.levels);
  }
  in.last_config_check = now_ms;
}

} // namespace

// Bus index of bus id `bus` in `cfg` (own_i2c::kBoardBus for "board"), or -1 when the bus is not configured.
int bus_index(const board_model::BusesConfig &cfg, const char *bus)
{
  if (std::strcmp(bus, "board") == 0)
  {
    return board::kHasBoardI2c ? own_i2c::kBoardBus : -1;
  }
  for (uint8_t i = 0; i < cfg.i2c_count; ++i)
  {
    if (std::strcmp(cfg.i2c[i].id, bus) == 0)
    {
      return i;
    }
  }
  return -1;
}

// Starts slot `slot` with instance `pi`: conflict states stay without I/O; otherwise the outputs go off (inactive
// level by polarity, inputs high) and the inputs are read from the next pin sample pass on.
void start_instance(uint8_t slot, const PcfInstance &pi, const char *name, int bus, PcfState conflict,
                    uint32_t now_ms)
{
  void *mem = psram::allocate(sizeof(Inst), "pcf857x instance", kTag);
  note_no_memory(slot, mem == nullptr);
  if (mem == nullptr)
  {
    LOGE(kTag, "%s: alloc failed, not started", pi.id);
    return;
  }
  Inst *in = new (mem) Inst();
  s_inst[slot] = in;
  in->pi = pi;
  std::snprintf(in->name, sizeof in->name, "%s", name);
  for (uint8_t b = 0; b < pi.count; ++b)
  {
    pcf_channel_id(pi, b, in->ch[b].id, sizeof in->ch[b].id);
  }
  const bool bus_up = bus == own_i2c::kBoardBus || (bus >= 0 && own_i2c::running(static_cast<uint8_t>(bus)));
  in->bus = bus >= 0 ? static_cast<uint8_t>(bus) : own_i2c::kBoardBus;
  in->state = conflict != PcfState::Ok ? conflict : (bus_up ? PcfState::Ok : PcfState::Off);
  if (in->state != PcfState::Ok)
  {
    LOGW(kTag, "%s not started: %s", pi.id, pcf_state_name(in->state));
    return;
  }
  in->active = true;
  start_outputs(*in, now_ms);
  if (pi.int_gpio != kPcfNoGpio)
  {
    // The PCF857x INT output is open drain: the pull-up keeps it high between changes.
    const auto int_pin = static_cast<gpio_num_t>(pi.int_gpio);
    check_gpio(gpio_set_direction(int_pin, GPIO_MODE_INPUT), "gpio_set_direction", pi.int_gpio);
    check_gpio(gpio_set_pull_mode(int_pin, GPIO_PULLUP_ONLY), "gpio_set_pull_mode", pi.int_gpio);
  }
  LOGI(kTag, "%s started at 0x%02X (%u channels, in 0x%04X, out 0x%04X)", pi.id, pi.addr,
       static_cast<unsigned>(pi.count), pi.in_mask, pi.out_mask);
}

// Stops slot `slot`: outputs off first (removed or changed expander, output policy), then the INT pin and the run
// state.
void stop_instance(uint8_t slot, uint32_t now_ms)
{
  Inst *in = s_inst[slot];
  if (in == nullptr)
  {
    return;
  }
  if (in->active && in->pi.out_mask != 0)
  {
    write_levels(*in, 0, now_ms);
  }
  if (in->active && in->pi.int_gpio != kPcfNoGpio)
  {
    check_gpio(gpio_reset_pin(static_cast<gpio_num_t>(in->pi.int_gpio)), "gpio_reset_pin", in->pi.int_gpio);
  }
  LOGI(kTag, "%s stopped", in->pi.id);
  in->~Inst();
  psram::release(in);
  s_inst[slot] = nullptr;
}

namespace
{

// Conflict state of every operator expander and own I2C bus of the saved configuration: check_resources() over
// every claim (ESP32 channels, 1-Wire, RS485, I2C) round by round (board_model::claim_conflicts); an error on an
// expander's group gives that expander addr_conflict (rule 9) or pin_conflict (its INT pin), an error on an own I2C
// bus's group marks that bus in `bus_out` (not started, Z-863 A4-03).  The claim view (about 1.4 KB) exists only for
// this call, like the RS485 plugin's; without memory or without the saved lists everything stays ok (the same as
// before a check).
void find_conflicts(PcfState (&out)[board_model::kMaxExpanders], bool (&bus_out)[board_model::kMaxI2cBuses])
{
  for (PcfState &s : out)
  {
    s = PcfState::Ok;
  }
  for (bool &b : bus_out)
  {
    b = false;
  }
  const psram::Array<ResourceView> work = psram::make_array<ResourceView>(1);
  if (!work)
  {
    return;
  }
  ResourceView &v = *new (&work[0]) ResourceView();
  if (!resource_view(v))
  {
    return;
  }
  board_model::ClaimSet &set = v.claims;
  board_model::AllocError err[board_model::kMaxClaimGroups];
  board_model::claim_conflicts(board::kSpec, board_config_active(), set, build_limits(), err);
  for (uint8_t g = 0; g < set.group_count; ++g)
  {
    const board_model::AllocError e = err[g];
    if (e == board_model::AllocError::Ok)
    {
      continue;
    }
    if (set.list[g] == board_model::ClaimList::Expander && set.index[g] < board_model::kMaxExpanders)
    {
      const bool addr = e == board_model::AllocError::I2cAddrBoard || e == board_model::AllocError::I2cAddrTaken ||
                        e == board_model::AllocError::I2cAddrRange;
      out[set.index[g]] = addr ? PcfState::AddrConflict : PcfState::PinConflict;
    }
    else if (set.list[g] == board_model::ClaimList::I2c && set.index[g] < board_model::kMaxI2cBuses)
    {
      bus_out[set.index[g]] = true;
    }
  }
}

// True when an own I2C bus that runs is now in conflict (`bus_conflict`, find_conflicts); cluplug task.
bool running_conflict(const bool (&bus_conflict)[board_model::kMaxI2cBuses])
{
  for (uint8_t i = 0; i < board_model::kMaxI2cBuses; ++i)
  {
    if (bus_conflict[i] && own_i2c::running(i))
    {
      return true;
    }
  }
  return false;
}

// Stops every expander on an own bus and restarts the own buses of `next`; a bus in conflict is not started
// (Z-863 A4-03).  cluplug task.
void restart_buses(const board_model::BusesConfig &next, const bool (&bus_conflict)[board_model::kMaxI2cBuses],
                   uint32_t now_ms)
{
  const uint8_t base = board::kSpec.device_count;
  for (uint8_t i = 0; i < kBuildExpanderPlugins; ++i)
  {
    if (s_inst[base + i] != nullptr && s_inst[base + i]->bus != own_i2c::kBoardBus)
    {
      stop_instance(static_cast<uint8_t>(base + i), now_ms);
    }
  }
  supervisor::mark(supervisor::Task::CluPlug, supervisor::Stage::CluPlugI2c);
  for (uint8_t i = 0; i < board_model::kMaxI2cBuses; ++i)
  {
    own_i2c::stop(i);
    const bool wanted = i < next.i2c_count && next.i2c[i].enabled;
    if (wanted && bus_conflict[i])
    {
      LOGE(kTag, "%s: pins in conflict with the board or another plugin, not started", next.i2c[i].id);
    }
    s_w->bus_conflict[i] = wanted && bus_conflict[i];
    s_w->bus_failed[i] = wanted && (bus_conflict[i] || !own_i2c::start(i, next.i2c[i]));
  }
}

} // namespace

// Applies the bus configuration `next`: a changed own bus list stops every expander on an own bus and restarts the
// buses; then every changed or removed expander stops (outputs off) and the new ones start.  cluplug task.
void apply_buses(const board_model::BusesConfig &next, uint32_t now_ms)
{
  const uint8_t base = board::kSpec.device_count;
  // Claims first: an own bus whose pins break a board rule or another plugin's claim is not started, and a running
  // one that came into conflict (board function mode changed) restarts the buses so it stops (Z-863 A4-03).
  PcfState conflict[board_model::kMaxExpanders];
  bool bus_conflict[board_model::kMaxI2cBuses];
  find_conflicts(conflict, bus_conflict);
  const bool buses_changed =
      !s_started || !board_model::i2c_list_equal(s_w->cfg, next) || running_conflict(bus_conflict);
  if (buses_changed)
  {
    restart_buses(next, bus_conflict, now_ms);
  }
  // Operator expanders only as far as the board has instance slots for them (kBuildExpanderPlugins).
  for (uint8_t i = 0; i < kBuildExpanderPlugins; ++i)
  {
    const auto slot = static_cast<uint8_t>(base + i);
    const bool changed = !s_started || !board_model::expander_entry_equal(s_w->cfg, next, i) ||
                         (s_inst[slot] == nullptr && i < next.expander_count) ||
                         (s_inst[slot] != nullptr && conflict[i] != PcfState::Ok);
    if (!changed)
    {
      continue;
    }
    stop_instance(slot, now_ms);
    // A removed entry no longer misses memory; a kept one sets the bit again when its start fails.
    note_no_memory(slot, false);
    if (i < next.expander_count)
    {
      PcfInstance pi;
      pcf_operator_instance(next.expanders[i], pi);
      start_instance(slot, pi, next.expanders[i].name, bus_index(next, next.expanders[i].bus), conflict[i], now_ms);
    }
  }
  s_w->cfg = next;
  s_force_apply = true;
  s_seen_gen = 0xFFFFFFFFu;
  s_checked_targets = 0xFFFFFFFFu;
}

} // namespace plugins::pcf857x::detail
