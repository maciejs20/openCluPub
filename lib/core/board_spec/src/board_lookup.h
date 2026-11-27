#pragma once

// Compile-time lookups in the pin table of a BoardSpec (board_types.h): the count of pins with a role, the first free
// pin with a capability (the GPIO of a role, pin_of(), the log console, console_of(), and the network choices,
// net_offer(), are in lib/core/board_base).  Used by src/bsp/board.h to derive the bsp constants and by
// board_validate.h.  Also the compiled module family of a catalogue type (module_type_compiled()), the in-order port
// bindings of a fixed module
// (in_order_bindings()), whether a module set has a locked binding (has_locked_binding()) and the status entry of
// the board RTC chip (rtc_chip_id(), rtc_chip_title()) and the name of a firmware class (firmware_name()).
//
// Only constexpr functions: call from any task.

#include "board_types.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace board_model
{

// Name of the firmware class `fw` in /api/status board.firmware and the image directory bin/<name>/ ("full", "lite",
// "tfbus", "gatealarm"); "" for a value outside the enum.
constexpr const char *firmware_name(Firmware fw)
{
  switch (fw)
  {
  case Firmware::Full: return "full";
  case Firmware::Lite: return "lite";
  case Firmware::Tfbus: return "tfbus";
  case Firmware::GateAlarm: return "gatealarm";
  }
  return "";
}

// Id of the board RTC chip `chip` in /api/status hw.devices[] ("pcf85063", "ds3231"); "" for None.
constexpr const char *rtc_chip_id(RtcChip chip)
{
  switch (chip)
  {
  case RtcChip::Pcf85063: return "pcf85063";
  case RtcChip::Ds3231: return "ds3231";
  case RtcChip::None: return "";
  }
  return "";
}

// Polish title of the board RTC chip `chip` in /api/status hw.devices[]; "" for None.
constexpr const char *rtc_chip_title(RtcChip chip)
{
  switch (chip)
  {
  case RtcChip::Pcf85063: return "Zegar RTC PCF85063";
  case RtcChip::Ds3231: return "Zegar RTC DS3231";
  case RtcChip::None: return "";
  }
  return "";
}

// Returns how many pins have `role` and `line`.
constexpr uint8_t pin_count_of(const BoardSpec &spec, Role role, uint8_t line)
{
  uint8_t n = 0;
  for (uint8_t i = 0; i < spec.pin_count; ++i)
  {
    if (spec.pins[i].role == role && spec.pins[i].line == line)
    {
      ++n;
    }
  }
  return n;
}

// Returns the GPIO of the first free pin (role None) with capability `cap` (0xFF when none).
constexpr uint8_t free_pin_with_cap(const BoardSpec &spec, PinCap cap)
{
  for (uint8_t i = 0; i < spec.pin_count; ++i)
  {
    if (spec.pins[i].role == Role::None && (spec.pins[i].caps & cap) != 0)
    {
      return spec.pins[i].gpio;
    }
  }
  return 0xFF;
}

// Returns how many free pins have capability `cap`.
constexpr uint8_t free_pin_count_with_cap(const BoardSpec &spec, PinCap cap)
{
  uint8_t n = 0;
  for (uint8_t i = 0; i < spec.pin_count; ++i)
  {
    if (spec.pins[i].role == Role::None && (spec.pins[i].caps & cap) != 0)
    {
      ++n;
    }
  }
  return n;
}

// Bindings of the ports `ports` of a fixed module to the board inputs `inputs` ("<plugin>/<channel>"), in list
// order: port i takes input i, so the inputs of a module go onto the free inputs a board spec lists without a table
// per port (DIGITAL_INPUT_MINI_FM on the KC868-A8, operator 2026-10-18, Z-703).  The table is as long as the shorter
// list: a port beyond the inputs gets no binding, an input beyond the ports stays free.
template <std::size_t P, std::size_t I>
constexpr std::array<FixedBinding, (P < I ? P : I)> in_order_bindings(const char *const (&ports)[P],
                                                                      const char *const (&inputs)[I])
{
  std::array<FixedBinding, (P < I ? P : I)> out{};
  for (std::size_t i = 0; i < out.size(); ++i)
  {
    out[i] = FixedBinding{ ports[i], inputs[i] };
  }
  return out;
}

// True when a fixed module of `set` has a locked binding (binding_locked()): the board-wiring code of the
// ESP32 plugin and of the module list (lock check, apply, /api/grenton/modules "locked_bindings") is called only
// then, so a board without one links none of it (op. 2026-10-23).
constexpr bool has_locked_binding(const ModuleSet &set)
{
  for (uint8_t m = 0; m < set.count; ++m)
  {
    for (uint8_t b = 0; b < set.modules[m].binding_count; ++b)
    {
      if (binding_locked(set, set.modules[m].bindings[b]))
      {
        return true;
      }
    }
  }
  return false;
}

// Port write that switches every channel of output device `d` off at boot (bsp, before the plugins start): an
// output PCF8574 gets one byte, a PCF8575 two, each bit at its off level (1 when active low, 0 otherwise).  Returns
// the byte count written to `out`; 0 for an input device or an expander without plain port writes (MCP23017).
constexpr uint8_t output_off_frame(const BoardDevice &d, uint8_t (&out)[2])
{
  if (d.input || d.kind == DeviceKind::Mcp23017)
  {
    return 0;
  }
  const uint8_t off = d.active_low ? 0xFF : 0x00;
  out[0] = off;
  out[1] = off;
  return d.kind == DeviceKind::Pcf8575 ? 2 : 1;
}

namespace detail
{

// True when the C strings `a` and `b` are equal (constexpr strcmp); false when either is nullptr.
constexpr bool same_text(const char *a, const char *b)
{
  if (a == nullptr || b == nullptr)
  {
    return false;
  }
  for (; *a != '\0' && *a == *b; ++a, ++b)
  {
  }
  return *a == *b;
}

// One module family: the catalogue type name of grenton_devices and its ModuleTypes switch.
struct ModuleFamily
{
  const char *type;
  bool ModuleTypes::*compiled;
};

// Every catalogue type (lib/modules/grenton_devices kTypes) with its family; test_board_spec checks that the
// catalogue has no type without a row.
inline constexpr ModuleFamily kModuleFamilies[] = {
  { "IO_MODULE_DIN_8", &ModuleTypes::io_din8 },
  { "DIGITAL_INPUT_MINI_FM", &ModuleTypes::din_mini },
  { "ANALOG_DIN", &ModuleTypes::analog_din },
  { "ONE_WIRE", &ModuleTypes::one_wire },
  { "SMART_PANEL_FM_4", &ModuleTypes::smartpanel },
};

} // namespace detail

// True when catalogue type `type` belongs to a family `types` compiles; false for a type of a family left out, an
// unknown type and nullptr.
constexpr bool module_type_compiled(const ModuleTypes &types, const char *type)
{
  for (const detail::ModuleFamily &family : detail::kModuleFamilies)
  {
    if (detail::same_text(family.type, type))
    {
      return types.*(family.compiled);
    }
  }
  return false;
}

} // namespace board_model
