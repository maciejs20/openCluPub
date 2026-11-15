#pragma once

// Port mirror and kc868-compatible temperatures of the MQTT plugin (docs/clu-plugins.md 12.7): which module ports
// are mirrored, their value, name and payload, when a port is published again, and the topic, payload and period of
// the 1-Wire temperatures in the kc868-v3 format.
//
// One prefix for everything (operator 2026-10-19): inputs on `<prefix>/in/<port>`, outputs on `<prefix>/out/<port>`,
// temperatures on `<prefix>/temp/<rom>`, availability on `<prefix>/status` (mqtt_text status_topic).
//
// Mirror (operator 2026-10-14): QoS 0, no retain.  Switch "outputs" mirrors DOUT and AnalogOUT, switch "inputs" DIN,
// AnalogIN and the supply voltage.  1-Wire sensors (ONEW_SENSOR) are never mirrored as ports: they appear only in the
// temperature family, so a reading is never published twice.  Payload: "0" / "1"; volts with 2 decimals.  A port is
// published when its shown value changed, and every port once after a connect, after a Lua load and after a change
// of the module list or a binding (mirror_reset, mirror_layout); a port whose output channel publishes on the same
// topic is left to the channel.
//
// Port name (mirror_port_name): the channel the port is bound to, upper-case ("rel/k1" -> "K1", "din/di3" -> "DI3",
// "esp32/gpio13" -> "GPIO13": the board label of the built-in relays and inputs, board_spec.h), else
// "<SN>_<PORT ID>" upper-case ("1215045469_VOLTAGE").  The second form is also taken by every port of one family
// whose channel name another port of that family shares, so a name is unique within its family.
//
// Temperatures (kc868-v3 mqtt_manager.cpp:690-707): `<prefix>/temp/<rom>`, payload {"temp":21.7}, QoS 0, retained,
// every period and once right after each connect.
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <cstddef>
#include <cstdint>

#include "grenton_devices.h"

namespace mqtt_model
{

// Longest port name of a mirror topic: a channel id (16) or "<SN>_<port id>" (10 + 1 + 12) fits; with the longest
// prefix (64) and "/out/" a mirror topic stays within a channel topic (96).
constexpr std::size_t kMirrorNameMax = 24;

// How a mirrored port shows its value; None = the port is not mirrored.
enum class MirrorKind : uint8_t
{
  None = 0,
  Binary, // DIN, DOUT: "0" / "1"
  Volts,  // AnalogIN, AnalogOUT, supply voltage: 2 decimals
};

// The two switches of the settings (mqtt_mirror_outputs, mqtt_mirror_inputs).
struct MirrorSwitches
{
  bool outputs = false;
  bool inputs = false;
};

// Last value handed to the client for one mirrored port (8 B, one per mirrored port while the mirror is on).
struct MirrorSlot
{
  int32_t scaled = 0; // the value as mirror_scale() gives it
  bool sent = false;  // `scaled` was handed to the client since the last mirror_reset()
};

// Kind of the port at `position` of `mod` under the switches `sw`; None when the port is not mirrored (switch off,
// 1-Wire and SmartPanel sensors, a position out of range).
MirrorKind mirror_kind(const grenton::devices::OutputModule &mod, uint8_t position, MirrorSwitches sw);

// The value `value` as the integer the payload shows: Binary 0 / 1 (non-zero = 1), Volts hundredths rounded half
// away from zero.
int32_t mirror_scale(MirrorKind kind, double value);

// Current value of the mirrored port at `position` of `mod` (kind from mirror_kind) as mirror_scale() gives it.
// DOUT / DIN: value[]; AnalogOUT: level[]; AnalogIN: level[] only while a source reported it
// (reported[]); the supply voltage and the supply AnalogIN of an ANALOG_DIN without a binding: `supply_volts`
// (the fixed reading the objects get, A-4 / N-8).  false = no value to publish (not reported, not finite).
bool mirror_value(const grenton::devices::OutputModule &mod, uint8_t position, MirrorKind kind, double supply_volts,
                  int32_t &scaled);

// Payload of `scaled` (mirror_scale) for `kind` into `out` (`cap` bytes with the NUL): "1", "7.50", "-0.25".
// false (and `out` empty) for None or when it does not fit.
bool mirror_payload(MirrorKind kind, int32_t scaled, char *out, std::size_t cap);

// True when the port with slot `slot` and current value `scaled` must be published now: never when an output
// channel publishes on the same topic (`owned`), otherwise when it was not sent since the last reset or its value
// changed.
bool mirror_due(const MirrorSlot &slot, int32_t scaled, bool owned);

// Records that `scaled` was handed to the client.
void mirror_sent(MirrorSlot &slot, int32_t scaled);

// Every port once more (after a connect or a Lua load): clears the sent flag of `count` slots.
void mirror_reset(MirrorSlot *slots, std::size_t count);

// Number of mirrored ports of `count` modules under `sw` (the slot count and /api/status mirror_ports).
std::size_t mirror_count(const grenton::devices::OutputModule *modules, uint8_t count, MirrorSwitches sw);

// Signature of the mirrored port layout (module SNs, types, port counts, bindings, switches): a different value means
// the slots belong to other ports or other names and must be rebuilt (every port published again).
uint32_t mirror_layout(const grenton::devices::OutputModule *modules, uint8_t count, MirrorSwitches sw);

// True when the port at `position` of `mod` belongs to the output family (DOUT, AnalogOUT), false for the input one.
bool mirror_output(const grenton::devices::OutputModule &mod, uint8_t position);

// Writes the name of port `position` of module `m` of `modules` (`count` modules) by the rule of the file comment
// into `out` (`cap` bytes with the NUL).  false (and `out` empty) for a position out of range or when it does not
// fit.
bool mirror_port_name(const grenton::devices::OutputModule *modules, uint8_t count, uint8_t m, uint8_t position,
                      char *out, std::size_t cap);

// Writes "<prefix>/out/<name>" (`output`) or "<prefix>/in/<name>".  false (and `out` empty) when it does not fit.
bool mirror_topic(char *out, std::size_t cap, const char *prefix, bool output, const char *name);

// Writes "<prefix>/temp/<rom>" (the kc868-v3 "<x>/temps/<rom>" under the one prefix, operator 2026-10-19).  `rom`
// must be 16 lower-case hex digits (family byte first, kc868-v3 Thermo::getStringAddr).  false (and `out` empty) for
// another ROM text or when it does not fit `cap`.
bool temps_topic(char *out, std::size_t cap, const char *prefix, const char *rom);

// Writes {"temp":<t>} with one decimal of `tenths` (kc868-v3 String(temp, 1)): 217 -> {"temp":21.7}, -5 ->
// {"temp":-0.5}.  false (and `out` empty) when it does not fit `cap`.
bool temps_payload(int16_t tenths, char *out, std::size_t cap);

// A sensor is published only with a reading (has_value) while it answers (present) and is not lost.
bool temps_sensor_valid(bool has_value, bool present, bool lost);

// Period of the temperature rounds.
struct TempsTimer
{
  bool started = false;  // a round started since the last connect
  uint32_t last_ms = 0;  // start of the last round
};

// After each connect: the next check starts a round at once (kc868-v3 publishes right after connecting).
void temps_connected(TempsTimer &t);

// True when a round is due at `now_ms`: none since the connect, or `period_s` seconds since the last one
// (wrap-safe).
bool temps_round_due(const TempsTimer &t, uint32_t now_ms, uint32_t period_s);

// Records the start of a round at `now_ms`.
void temps_round_started(TempsTimer &t, uint32_t now_ms);

} // namespace mqtt_model
