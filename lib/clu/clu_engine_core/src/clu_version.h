#pragma once

// Version texts of the CLU firmware openClu follows (5.15.24-2635): a CLU fact, one source for the identity answers
// of the grenton task (FirmwareVersion, JSON fwVer, port-24 `ver`) and for the static engine's FirmwareVersion
// fallback (clu_status.h).  Constants only; any thread.

#include <string_view>

namespace grenton::clu_version
{

// P-19b, 2026-10-08: CLU220000001->FirmwareVersion; the leading zeros stay.
inline constexpr char kFirmware[] = "05.15.24-2635";
// fwVer of the JSON files and of `diagnostic_pack`: "%u.%u.%u-%02u%02u%c" of createJsonBody without leading zeros
// (operator 2026-10-13, done in 0.5.1); real CLU 5.15.24 `diagnostic_pack` 2026-10-18.
inline constexpr char kJsonFirmware[] = "5.15.24-2635";
// Port 24 `ver` / `version` text (SW_VERSION_FULL); real CLU 5.15.24 capture 2026-10-18 (AC-8.2).
inline constexpr char kShell[] = "5.15.24-2635-0-g84d87dde";

static_assert(std::string_view(kJsonFirmware) == std::string_view(kFirmware).substr(1),
              "the JSON text is the FirmwareVersion text without its leading zero");
static_assert(std::string_view(kShell).starts_with(kJsonFirmware), "the shell text starts with the JSON text");

} // namespace grenton::clu_version
