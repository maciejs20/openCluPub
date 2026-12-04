// PCF857x expander plugin, register-level chip I/O: port read of a pin sample, output writes, the configuration
// check of a TCA9554 and the chip state (no_ack / ok).  Part of the plugin split (pcf857x_internal.h).
//
// Thread safety: cluplug task only; the bus mutex only is taken inside own_i2c.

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

} // namespace

// One read of `len` bytes of the chip of `in` into `buf`, from register `reg` (a TCA9554 register) or, with
// board_model::kNoPortReg, as a plain port read; waits `lock_wait_ms` for the bus.  cluplug task.
i2c_bus::Result read_chip(const Inst &in, uint8_t reg, uint8_t *buf, size_t len, uint32_t lock_wait_ms)
{
  if (reg == board_model::kNoPortReg)
  {
    return own_i2c::read(in.bus, in.pi.addr, buf, len, lock_wait_ms);
  }
  return own_i2c::read_reg(in.bus, { in.pi.addr, reg, buf, len, lock_wait_ms });
}

// Port read of a pin sample (cluplug task): the INT-gated / retry decision of pcf_model, then at most one read with
// the bus mutex only tried (cfg::kPcfReadLockWaitMs).  A busy bus keeps the last word; a NACK or bus error marks the
// chip failed (the last word stays the sample, so the bound DIN sees no change).  Returns true with `word` when the
// instance has a word.
bool read_port(Inst &in, uint32_t now_ms, uint16_t &word)
{
  const bool has_int = in.pi.int_gpio != kPcfNoGpio;
  // A pin read only: far below the 1 ms the INT check may take.
  const bool int_low = has_int && gpio_get_level(static_cast<gpio_num_t>(in.pi.int_gpio)) == 0;
  const PcfSampleAction act =
      pcf_sample_action(has_int, int_low, in.has_word, in.read_failed, now_ms, in.last_try, cfg::kPcfRetryMs);
  if (act == PcfSampleAction::Read)
  {
    in.last_try = now_ms;
    uint8_t buf[2] = {};
    const size_t len = in.pi.count > 8 ? 2u : 1u;
    supervisor::mark(supervisor::Task::CluPlug, supervisor::Stage::CluPlugI2c);
    const i2c_bus::Result r =
        read_chip(in, board_model::port_input_reg(in.pi.reg_port), buf, len, cfg::kPcfReadLockWaitMs);
    if (r == i2c_bus::Result::Ok)
    {
      in.word = static_cast<uint16_t>(buf[0] | (len == 2 ? buf[1] << 8 : 0xFF00));
      in.has_word = true;
      in.read_failed = false;
    }
    else if (r == i2c_bus::Result::Nack || r == i2c_bus::Result::Error)
    {
      in.read_failed = true;
    }
  }
  if (act == PcfSampleAction::Skip || !in.has_word)
  {
    return false;
  }
  word = in.word;
  return true;
}

// Writes the logical levels `levels` of the output channels (inputs and unused pins high) on every call, also an
// equal word (every DOUT write reaches the chip): one port write of a PCF857x, the output register and then the
// configuration register of a TCA9554 (board_model::port_writes()), so every write cycle also restores a
// configuration the chip lost.  A NACK or bus error stops the cycle and starts the once-per-second retry.
void write_levels(Inst &in, uint16_t levels, uint32_t now_ms)
{
  in.levels = levels;
  const uint16_t word = pcf_write_word(in.pi.count, in.pi.out_mask, levels, in.pi.invert_mask);
  board_model::PortWrite writes[board_model::kMaxPortWrites] = {};
  const uint8_t n = board_model::port_writes(in.pi.reg_port, in.pi.count, word, in.pi.out_mask, writes);
  supervisor::mark(supervisor::Task::CluPlug, supervisor::Stage::CluPlugI2c);
  i2c_bus::Result r = i2c_bus::Result::Ok;
  for (uint8_t w = 0; w < n && r == i2c_bus::Result::Ok; ++w)
  {
    r = own_i2c::write(in.bus, in.pi.addr, writes[w].bytes, writes[w].len);
  }
  in.last_write_try = now_ms;
  in.write_pending = r == i2c_bus::Result::Busy;
  if (!in.write_pending)
  {
    in.write_failed = r != i2c_bus::Result::Ok;
  }
}

// Configuration check of a register port with outputs (TCA9554, op. 2026-11-29): every cfg::kPcfConfigCheckMs reads
// the configuration register; a chip that restarted after a brown-out (every line an input, outputs off) gets the
// outputs and the configuration written again at once, logged once until a check finds the register right.  A read
// that fails marks the chip failed for update_state() (an output-only chip has no other read); a busy bus waits for
// the next check.  cluplug task.
void check_config(Inst &in, uint32_t now_ms)
{
  if (!in.active || !pcf_config_check_due(in.pi, now_ms, in.last_config_check, cfg::kPcfConfigCheckMs))
  {
    return;
  }
  in.last_config_check = now_ms;
  uint8_t config = 0;
  supervisor::mark(supervisor::Task::CluPlug, supervisor::Stage::CluPlugI2c);
  const i2c_bus::Result r =
      read_chip(in, board_model::kTca9554RegConfig, &config, 1, cfg::kPcfReadLockWaitMs);
  if (r != i2c_bus::Result::Ok)
  {
    in.read_failed = r == i2c_bus::Result::Nack || r == i2c_bus::Result::Error || in.read_failed;
    return;
  }
  in.read_failed = false;
  const PcfConfigVerdict v = pcf_config_verdict(config, in.pi.out_mask, in.config_lost);
  in.config_lost = v.reported;
  if (v.log)
  {
    LOGW(kTag, "%s: configuration lost at 0x%02X (0x%02X), outputs written again", in.pi.id, in.pi.addr, config);
  }
  if (v.rewrite)
  {
    write_levels(in, in.levels, now_ms);
  }
}

// Chip state of an active instance: a failed read or write is no_ack (logged once), an answer again is ok (logged
// once) and rewrites the outputs (a chip that lost power starts with every pin high); a failed write is retried once
// per cfg::kPcfRetryMs.
void update_state(Inst &in, uint32_t now_ms)
{
  if (!in.active)
  {
    return;
  }
  if ((in.write_failed || in.write_pending) && pcf_retry_due(now_ms, in.last_write_try, cfg::kPcfRetryMs))
  {
    write_levels(in, in.levels, now_ms);
  }
  const bool failed = in.write_failed || in.read_failed;
  const PcfState next = failed ? PcfState::NoAck : PcfState::Ok;
  if (next == in.state)
  {
    return;
  }
  in.state = next;
  if (failed)
  {
    LOGW(kTag, "%s: no answer at 0x%02X, retried every %lu ms", in.pi.id, in.pi.addr,
         static_cast<unsigned long>(cfg::kPcfRetryMs));
    return;
  }
  LOGI(kTag, "%s answers again", in.pi.id);
  if (in.pi.out_mask != 0)
  {
    write_levels(in, in.levels, now_ms);
  }
}

} // namespace plugins::pcf857x::detail
