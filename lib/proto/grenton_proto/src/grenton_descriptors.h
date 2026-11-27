#pragma once

// Pliki, które CLU składa samo (F-03, F-05, F-08, F-09, rozdz. 6.5).
// Type identity: CLU_ZWAVE_2 (D-01: fwType 3, fwApiVer 0x203, hwType 0x13, hwVer 1) or, in GATE mode,
// CLU_GATE_MODBUS (CluIdentity::type).  The fwVer text (e.g. 5.15.12-2607) comes from the caller.
//
// Czysta funkcja: widoki w strukturach muszą żyć do końca wywołania.
// config.txt dostaje bufor wywołującego. JSON wypełnia dokument ArduinoJson
// – kolejność kluczy jak w descriptors.js. Pretty-print nie jest częścią umowy.

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "module_voltage.h"

namespace grenton::proto
{

constexpr uint32_t kCluFwType = 0x3;
constexpr uint32_t kCluFwApiVer = 0x203;
constexpr uint32_t kCluHwType = 0x13;
constexpr uint32_t kCluHwVer = 1;
constexpr size_t kMaxTfBusModules = 48;
constexpr size_t kMacBytes = 6;

// P-19b: CLU220000001->BusVoltage = 24.719. The CLU reads zero as a failure, so openClu reports this reading
// although it measures no bus.  cloudConn is the bool of mqtt_get_connected() (createJsonBody, useful-source.c:13677);
// openClu has no cloud (A-21), so false.
constexpr double kReportedBusVoltage = 24.719;
constexpr bool kCloudConnected = false;

// Nagłówek config.txt: 00000000, SN, MAC z dwukropkami, cztery pola hex8. MAC ma 17 znaków.
constexpr size_t kConfigTxtHeaderBytes = 79;
constexpr size_t kConfigTxtModuleBytes = 19;

// Bytes of config.txt with `module_count` modules: the header plus one line per module.
constexpr size_t config_txt_bytes(size_t module_count)
{
  return kConfigTxtHeaderBytes + module_count * kConfigTxtModuleBytes;
}

// Type numbers of the emulated controller in config.txt, CONFIG.JSON and the diagnostic JSON: the first line of
// config.txt and the four numbers OM matches against its interface files (fwType, fwApiVer, hwType, hwVer).
struct TypeIdentity
{
  uint32_t first_line = 0;
  uint32_t fw_type = 0;
  uint32_t fw_api_ver = 0;
  uint32_t hw_type = 0;
  uint32_t hw_ver = 0;
};

// CLU_ZWAVE_2 fv203 (D-01): first line 00000000.
inline constexpr TypeIdentity kCluType{0, kCluFwType, kCluFwApiVer, kCluHwType, kCluHwVer};
// CLU_GATE_MODBUS fv578 (docs/gate-modbus/modbus.md 1.1-1.2): fwType 1, fwApiVer 0x578, hwType 0x12, hwVer 2; first
// line 00000001 as in the GATE config.txt of the production snapshot (discovery-tfbus-wifi.md:206).
inline constexpr TypeIdentity kGateModbusType{1, 0x1, 0x578, 0x12, 2};
// CLU_GATE_ALARM fv578 (docs/gate-alarm/alarm.md 1.1): fwType 2, fwApiVer 0x578, hwType 0x12, hwVer 2; first line
// 00000001 is a hypothesis taken from GATE MODBUS (open question 1 of docs/gate-alarm/alarm.md 11, Z-593).
inline constexpr TypeIdentity kGateAlarmType{1, 0x2, 0x578, 0x12, 2};

struct CluIdentity
{
  uint32_t sn = 0;
  uint8_t mac[kMacBytes]{};
  std::string_view ip;
  std::string_view fw_ver;
  TypeIdentity type = kCluType;
  // Telnet logging flag (telnsrv_get_dbg_enabled): the diagnostic "status" is "LOGGING" while it is on, else "OK".
  bool telnet_logging = false;
};

struct TfbusModule
{
  uint32_t sn = 0;
  uint8_t hw_type = 0;
  uint8_t hw_ver = 0;
  uint8_t fw_type = 0;
  uint16_t fw_api_ver = 0;
  std::string_view fw_ver;
  bool attached = true;
  // 1-Wire sensor line (`<SN>:ff:28:03`, no bit-7 masking); left out of CONFIG.JSON and the
  // diagnostic JSON, which list TF-Bus devices only.
  bool one_wire = false;
  // The module measures no supply (SMART_PANEL_FM_4, P-3): the diagnostic JSON reports 0.0 V instead of
  // kModuleSupplyVoltage.
  bool no_supply = false;
};

// The three type bytes of a module line of config.txt (`<SN>:<hwType>:<fwType>:<fwApiVer>`, F-03): bit 7 of the
// hardware and firmware type cleared for a TF-Bus module, kept for a 1-Wire sensor; the low byte of fwApiVer.  The
// CLU reads them back as mclass, mtype and firmware (lSystem_ReadConfigTxt dump:374869); `lsmod` of the port 24
// shell prints the same bytes.
struct ConfigLineFields
{
  uint8_t hw_type = 0;
  uint8_t fw_type = 0;
  uint8_t fw_api = 0;
};

// Type bytes of the config.txt line of `mod`.
ConfigLineFields config_line_fields(const TfbusModule &mod);

// false – za dużo modułów albo za mały bufor; wtedy `out` nie jest ruszany.
// Przy true `written` jest długością, łącznie z CR LF każdej linii.
bool write_config_txt(const CluIdentity &identity, std::span<const TfbusModule> modules, std::span<uint8_t> out,
                      size_t &written);

// false – więcej niż kMaxTfBusModules, albo dokument się przepełnił (zostaje niepełny).
// Przy odmowie z powodu liczby modułów dokument nie jest ruszany.
bool write_config_json(const CluIdentity &identity, std::span<const TfbusModule> modules, JsonDocument &doc);
bool write_diagnostic_json(const CluIdentity &identity, std::span<const TfbusModule> modules, JsonDocument &doc);

} // namespace grenton::proto
