#pragma once

// Purpose: pure decisions of the GATE CLU object without Lua: the firmware text, the accepted setter values and the
// ResetReason number.  The ranges are those of the fv578 XML (docs/gate-modbus/modbus.md 2.1); what the GATE does
// with a value outside them is not stated (Z-550), the panel then changes nothing.  No state; any thread.

#include <cstdint>

namespace gate_objects
{

// Firmware version text of the GATE MODBUS the panel reports (manual: 1.4.1-2334 or newer; exact text Z-539).
inline constexpr const char *kFirmwareVersion = "1.4.1-2334";

// ClientReportInterval range in ms and its default (fv578 XML feature 1).
inline constexpr std::uint32_t kReportIntervalMinMs = 1000;
inline constexpr std::uint32_t kReportIntervalMaxMs = 10000;
// TimeZone list of fv578: 0 Europe/Warsaw … 22 UTC, the first 23 entries of the CLU list (time_zones).
inline constexpr std::int64_t kTimeZoneMax = 22;
// TelnetLogLevel and TelnetBusLogLevel: 0 off … 4 debug.
inline constexpr std::int64_t kLogLevelMax = 4;
// ModbusMasterFrameSpace: extra characters of silence, 0-50.
inline constexpr std::int64_t kFrameSpaceMax = 50;

// True for a ClientReportInterval the panel takes (1000-10000 ms, fraction dropped).
bool report_interval_accepts(double ms);
// True for a TimeZone of the GATE list (0-22).
bool time_zone_accepts(std::int64_t zone);
// True for a telnet log level 0-4.
bool log_level_accepts(std::int64_t level);
// True for a ModbusMasterFrameSpace 0-50.
bool frame_space_accepts(std::int64_t chars);

// Why the panel starts the scripts: first start after a power-on or a plain restart, a new configuration from
// Object Manager (scripts loaded again without a restart), or the first start after a crash (panic, watchdog).
enum class StartCause : std::uint8_t
{
  PowerOn,
  ConfigReload,
  Exception,
};

// ResetReason value of `cause`: 0 power-on, 2 configuration reload, 3 exception (fv578 XML feature 26; which panel
// event the GATE counts as which is not stated, Z-539: hypothesis).
std::uint8_t reset_reason_value(StartCause cause);

} // namespace gate_objects
