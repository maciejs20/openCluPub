#pragma once

// PCF857x expander plugin model (docs/clu-plugins.md 14): the channels of one expander instance, the mapping
// between the port word of the chip and the channel levels with the polarity (active_low of a board device, the
// per-channel "invert" of an operator instance), the word written to the chip (quasi-bidirectional port: every bit
// that is not a driven output is written high, so the chip can read it), the decision of a pin sample whether it
// needs an I2C read (INT-gated, retry after a NACK), the instance built from a board device or from an
// operator expander, the periodic configuration check of a register-addressed expander (TCA9554, board_expander.h)
// and the "channels" part of /plugins/pcf<n>.json.
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>
#include <string>

#include "board_expander.h"
#include "board_types.h"
#include "resource_alloc.h"

namespace board_model
{
struct Expander;
}

namespace plugins
{

// Most channels of one expander (PCF8575: 16).
constexpr uint8_t kPcfMaxChannels = 16;
// Longest channel id ("p15", "di8", "k8"; a board device prefix is at most 5 characters).
constexpr uint8_t kPcfChannelIdMax = 7;
// Longest instance id ("pcf8", a board device id).
constexpr uint8_t kPcfInstanceIdMax = 11;
// Longest instance name: room for the longest built-in device title (36 B UTF-8 on the KC868-A8, Z-761); at least
// the operator expander name limit board_model::kBusNameMax (static_assert in bus_config.h, which includes this file).
constexpr uint8_t kPcfNameMax = 48;
// "No interrupt pin".
constexpr uint8_t kPcfNoGpio = 0xFF;

// Mode of one channel of an operator expander.
enum class PcfMode : uint8_t
{
  Off = 0,
  Din,
  Dout,
};

struct PcfChannelCfg
{
  PcfMode mode = PcfMode::Off;
  bool invert = false;
};

// Channels part of an operator expander (/plugins/pcf<n>.json "channels"); entries past the chip's count are off.
struct PcfChannels
{
  PcfChannelCfg ch[kPcfMaxChannels] = {};
};

// Run state of an instance (API texts: pcf_state_name()).
enum class PcfState : uint8_t
{
  Ok = 0,
  NoAck,        // the chip does not answer (retried once per second)
  PinConflict,  // the interrupt pin is taken by another claim
  AddrConflict, // the address is taken on its bus (a board chip or another expander)
  Off,          // not started: its own I2C bus is off or could not start
};

// "ok", "no_ack", "pin_conflict", "addr_conflict", "off".
const char *pcf_state_name(PcfState state);

// Everything the plugin needs of one instance: masks with bit n = channel n.
struct PcfInstance
{
  char id[kPcfInstanceIdMax + 1] = {};
  bool builtin = false;        // a board device (not removable, no bus fields)
  uint8_t count = 0;           // channels (8 or 16)
  uint8_t addr = 0;
  uint8_t int_gpio = kPcfNoGpio;
  char bus[kPcfInstanceIdMax + 1] = {}; // "board" or an own bus id
  char prefix[kPcfChannelIdMax + 1] = {}; // channel id prefix ("p" from 0, a board device prefix from 1)
  bool number_from_one = false;
  uint16_t in_mask = 0;        // din channels
  uint16_t out_mask = 0;       // dout channels
  uint16_t invert_mask = 0;    // channels whose logical level is the inverted pin level
  bool reg_port = false;       // register-addressed port (TCA9554, board_model::register_port()), else a plain port
};

// Channels of a chip: 8 (PCF8574, PCF8574A), 16 (PCF8575); 0 for Any.
uint8_t pcf_chip_channels(board_model::I2cChip chip);

// Builds the instance of a board device: id, channels prefix + number from 1, all inputs or all outputs, inverted
// when active low, the address and the INT pin, bus "board", register addressing for a TCA9554.  false for a device
// kind the plugin does not drive (MCP23017), a channel count above kPcfMaxChannels or a TCA9554 above 8 channels.
bool pcf_builtin_instance(const board_model::BoardDevice &dev, PcfInstance &out);

// True when every board device that pcf_builtin_instance() may take (every kind but MCP23017) has a title of at most
// `max` bytes; a null title is false.  Compile-time check of a board spec (Z-761), so the copy never cuts the title.
constexpr bool pcf_titles_fit(const board_model::BoardDevice *devs, uint8_t n, std::size_t max)
{
  for (uint8_t i = 0; i < n; ++i)
  {
    if (devs[i].kind == board_model::DeviceKind::Mcp23017)
    {
      continue;
    }
    if (devs[i].title == nullptr || std::char_traits<char>::length(devs[i].title) > max)
    {
      return false;
    }
  }
  return true;
}

// Builds the instance of an operator expander: id "pcf<n>", channels p0..p7 (p0..p15 for PCF8575), modes and invert
// of its channels part, its bus, address and INT pin.
void pcf_operator_instance(const board_model::Expander &e, PcfInstance &out);

// Writes the id of channel `bit` of `inst` into `out` ("p3", "di4").
void pcf_channel_id(const PcfInstance &inst, uint8_t bit, char *out, std::size_t cap);

// Channel number of `id` in `inst`, or -1 when the instance has no such channel.
int pcf_channel_of(const PcfInstance &inst, const char *id);

// Logical level of channel `bit` in the port word `word` (the pin level, inverted when `inverted`).
bool pcf_level(uint16_t word, uint8_t bit, bool inverted);

// Word written to the chip: every bit of `out_mask` gets its logical level from `levels` (inverted by
// `invert_mask`), every other bit of the chip's `count` channels is high (inputs and unused pins); bits above
// `count` are 0.
uint16_t pcf_write_word(uint8_t count, uint16_t out_mask, uint16_t levels, uint16_t invert_mask);

// Output start of an instance (operator decision 2026-10-09, docs/clu-plugins.md 4.6: outputs hold their state over
// deep sleep; the PCF857x stays powered and keeps its latch).
struct PcfOutputStart
{
  bool write = true;   // write `levels` to the chip
  uint16_t levels = 0; // logical output levels taken as the current state
};

// After a deep-sleep wake with the latch read (`latch_ok`): the logical levels of the output channels in `latch`, and
// nothing is written.  Otherwise (power-on, reset, a later start, or the latch not read): every output off, written.
PcfOutputStart pcf_output_start(bool from_sleep, bool latch_ok, uint16_t latch, uint16_t out_mask,
                                uint16_t invert_mask);

// What one pin sample does for an input expander.
enum class PcfSampleAction : uint8_t
{
  Read,  // read the chip (one I2C transaction)
  Reuse, // the last word is the sample (INT high, or a failed chip before its retry time)
  Skip,  // no sample (no word read yet and no read due)
};

// Decision of one pin sample.  A chip that failed is read again only `retry_ms` after the last try (the word
// read before stays the sample); otherwise without a word yet: read; with an INT pin high (no change): reuse;
// else read.
PcfSampleAction pcf_sample_action(bool has_int, bool int_low, bool has_word, bool failed, uint32_t now_ms,
                                  uint32_t last_try_ms, uint32_t retry_ms);

// True when a failed write is due again (`retry_ms` after the last try).
bool pcf_retry_due(uint32_t now_ms, uint32_t last_try_ms, uint32_t retry_ms);

// True when the configuration register of `inst` is due for its check: a register-addressed port with outputs, at
// least `period_ms` after the last check (`last_ms`).  A TCA9554 that lost power for a moment (brown-out) restarts
// with every line an input and the output register 0xFF (TI SCPS233E table 3), so its outputs would stay off without
// a write; the check finds it (op. 2026-11-29).  A plain port is never checked.
bool pcf_config_check_due(const PcfInstance &inst, uint32_t now_ms, uint32_t last_ms, uint32_t period_ms);

// Outcome of one configuration check.
struct PcfConfigVerdict
{
  bool rewrite = false;  // the register differs: write the outputs and the configuration again
  bool log = false;      // log the lost configuration (the first check that finds it)
  bool reported = false; // new "already reported" state: set while the register differs, cleared when it matches
};

// Verdict of a configuration register `config_read` read from a TCA9554 whose output lines are `out_mask`, with the
// "already reported" state `reported` of the previous check: the expected value is board_model::tca9554_config().
PcfConfigVerdict pcf_config_verdict(uint8_t config_read, uint16_t out_mask, bool reported);

// Error of the channels part.
struct PcfChannelsResult
{
  bool ok = true;
  char field[24] = {};          // "channels.p3.mode"
  const char *text = nullptr;   // Polish text for the web page
};

// Parses the "channels" object (`v`, may be null = every channel off) for a chip with `count` channels into `out`:
// keys p0..p<count-1>, each {"mode": "off"|"din"|"dout", "invert"?: bool}; a channel left out is off.
PcfChannelsResult pcf_parse_channels(JsonVariantConst v, uint8_t count, PcfChannels &out);

// Writes the channels of the chip's `count` that are not off or are inverted into `out` as {"p<n>": {"mode","invert"}}
// (an omitted channel is off when read back).
void pcf_write_channels(JsonObject out, uint8_t count, const PcfChannels &ch);

// Sets the channels past `count` off (a chip changed to one with fewer channels).
void pcf_clamp_channels(uint8_t count, PcfChannels &ch);

// Field by field over the chip's channels.
bool pcf_channels_equal(const PcfChannels &a, const PcfChannels &b);

// API text of a mode ("off", "din", "dout").
const char *pcf_mode_name(PcfMode mode);

} // namespace plugins
