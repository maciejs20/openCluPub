#pragma once

// Supply voltage every TF-Bus module of the panel reports (D-38, operator decision 2026-10-12): one value
// for every module type, in the diagnostic JSON (`voltage`) and as PowerSupplyVoltage->Value.  A real
// module reports its measured supply (P-19: 24.35 V on IO_MODULE_DIN_8); the CLU treats 0 V as a supply
// failure, so the value is never 0.  Header only, no dependencies; usable from any library and firmware.

namespace grenton::proto
{

// Volts reported for every module (D-38).
inline constexpr double kModuleSupplyVoltage = 24.0;

} // namespace grenton::proto
