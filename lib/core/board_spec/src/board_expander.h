#pragma once

// Port access frames of the I2C expanders (board devices and operator expanders): the I2C writes that put one output
// word on a chip and the register a read starts at.  A PCF8574/PCF8575 is a plain port: the bytes written are the
// port, a read returns it.  A TCA9554 addresses registers (TI SCPS233E table 4, command byte): the output word goes to
// the output port register first and the direction to the configuration register second (bit 1 = input), because a
// line turned into an output drives the output register at once (8.3.1), so the order never shows an old level; a
// read of the pins starts at the input port register.  Used by the boot "outputs off" of src/bsp/bsp.cpp (every
// class, also without the expander plugin) and by the expander plugin (src/plugins/pcf857x/).
//
// Only constexpr functions: call from any task.

#include "board_lookup.h"
#include "board_types.h"

#include <cstdint>

namespace board_model
{

// TCA9554 registers (TI SCPS233E table 4): input port, output port and configuration (1 = input, 0 = output).
inline constexpr uint8_t kTca9554RegInput = 0x00;
inline constexpr uint8_t kTca9554RegOutput = 0x01;
inline constexpr uint8_t kTca9554RegConfig = 0x03;
// Register value of a plain port: a read sends no register byte.
inline constexpr uint8_t kNoPortReg = 0xFF;

// One I2C write of a port access: `len` bytes of `bytes` (a register and its value, or one or two port bytes).
struct PortWrite
{
  uint8_t bytes[2];
  uint8_t len;
};

// Most writes of one port access (a TCA9554: output register, then configuration).
inline constexpr uint8_t kMaxPortWrites = 2;

// True for an expander kind that addresses registers (TCA9554), false for a plain port.
constexpr bool register_port(DeviceKind kind)
{
  return kind == DeviceKind::Tca9554;
}

// Configuration register of a TCA9554 whose output lines are `out_mask` (bit n = line Pn): 0 for an output line, 1 for
// every other line (inputs and unused lines stay inputs).
constexpr uint8_t tca9554_config(uint16_t out_mask)
{
  return static_cast<uint8_t>(~out_mask & 0xFFu);
}

// Writes that put port word `word` on an expander with `count` channels and output lines `out_mask` into `out`;
// returns how many.  Plain port: one write of the low byte (and the high byte above 8 channels).  Register port: the
// output register with the low byte, then the configuration register (tca9554_config()), two writes.
constexpr uint8_t port_writes(bool reg_port, uint8_t count, uint16_t word, uint16_t out_mask,
                              PortWrite (&out)[kMaxPortWrites])
{
  const auto low = static_cast<uint8_t>(word & 0xFFu);
  if (reg_port)
  {
    out[0] = PortWrite{ { kTca9554RegOutput, low }, 2 };
    out[1] = PortWrite{ { kTca9554RegConfig, tca9554_config(out_mask) }, 2 };
    return 2;
  }
  out[0] = PortWrite{ { low, static_cast<uint8_t>(word >> 8) }, static_cast<uint8_t>(count > 8 ? 2 : 1) };
  return 1;
}

// Register a read of the pin levels starts at: the input port register of a register port, kNoPortReg for a plain
// port (its read returns the pins).
constexpr uint8_t port_input_reg(bool reg_port)
{
  return reg_port ? kTca9554RegInput : kNoPortReg;
}

// Register that holds the output latch: the output port register of a register port, kNoPortReg for a plain port
// (its read returns the pins, which follow the latch of a quasi-bidirectional output).
constexpr uint8_t port_latch_reg(bool reg_port)
{
  return reg_port ? kTca9554RegOutput : kNoPortReg;
}

// Writes that switch every channel of output device `d` off at boot (bsp, before the plugins start), into `out`;
// returns how many.  A plain port gets output_off_frame(); a TCA9554 the off level (1 when active low, 0 otherwise)
// in the output register, then every channel an output in the configuration register.  0 for an input device and
// an MCP23017 (no driver).
constexpr uint8_t output_off_writes(const BoardDevice &d, PortWrite (&out)[kMaxPortWrites])
{
  if (register_port(d.kind))
  {
    if (d.input || d.channels == 0 || d.channels > 8)
    {
      return 0;
    }
    const auto mask = static_cast<uint16_t>((1u << d.channels) - 1u);
    return port_writes(true, d.channels, d.active_low ? mask : 0u, mask, out);
  }
  uint8_t frame[2] = {};
  const uint8_t len = output_off_frame(d, frame);
  if (len == 0)
  {
    return 0;
  }
  out[0] = PortWrite{ { frame[0], frame[1] }, len };
  return 1;
}

} // namespace board_model
