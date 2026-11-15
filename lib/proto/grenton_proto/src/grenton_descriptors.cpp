// Files the CLU builds itself (F-03, F-05, F-08, F-09, chapter 6.5 of docs/grenton.md): config.txt, CONFIG.JSON and the
// diagnostic JSON of the TF-Bus modules (see grenton_descriptors.h). Pure logic, tested natively.

#include "grenton_descriptors.h"

#include <cstring>

namespace grenton::proto
{
namespace
{

constexpr char kHex[] = "0123456789abcdef";

// Appends `value` as 8 upper-case hex digits at `dest + used`; the caller has checked the room.
void append_hex8(uint8_t *dest, size_t &used, uint32_t value)
{
  for (int shift = 28; shift >= 0; shift -= 4)
  {
    dest[used++] = static_cast<uint8_t>(kHex[(value >> shift) & 0x0f]);
  }
}

// Appends `value` as 2 upper-case hex digits at `dest + used`.
void append_byte_hex(uint8_t *dest, size_t &used, uint8_t value)
{
  dest[used++] = static_cast<uint8_t>(kHex[value >> 4]);
  dest[used++] = static_cast<uint8_t>(kHex[value & 0x0f]);
}

// Appends "\r\n" at `dest + used`.
void append_crlf(uint8_t *dest, size_t &used)
{
  dest[used++] = '\r';
  dest[used++] = '\n';
}

// Appends the 6-byte MAC as hex pairs separated by colons (17 characters).
void append_mac(uint8_t *dest, size_t &used, const uint8_t mac[kMacBytes])
{
  for (size_t i = 0; i < kMacBytes; ++i)
  {
    if (i != 0)
    {
      dest[used++] = ':';
    }
    append_byte_hex(dest, used, mac[i]);
  }
}

// 17 znaków i NUL. ArduinoJson kopiuje string_view do dokumentu – bufor może zginąć po przypisaniu.
void format_mac_text(const uint8_t mac[kMacBytes], char out[18])
{
  uint8_t raw[17];
  size_t used = 0;
  append_mac(raw, used, mac);
  std::memcpy(out, raw, sizeof(raw));
  out[sizeof(raw)] = '\0';
}

// Appends one device line `<SN>:<hwType>:<fwType>:<fwApiVer>` with CR LF.  OM ignores bit 7 of
// hwType / fwType of a TF-Bus module, so it is cleared (F-03); a 1-Wire line keeps the bytes as the
// CLU writes them (`035f8451:ff:28:03` in config.txt of CLU220000001, F-03).
void append_module_line(uint8_t *dest, size_t &used, const TfbusModule &mod)
{
  const ConfigLineFields f = config_line_fields(mod);
  append_hex8(dest, used, mod.sn);
  dest[used++] = ':';
  append_byte_hex(dest, used, f.hw_type);
  dest[used++] = ':';
  append_byte_hex(dest, used, f.fw_type);
  dest[used++] = ':';
  append_byte_hex(dest, used, f.fw_api);
  append_crlf(dest, used);
}

// Module status text of the diagnostic file: "OK" when attached, "DETACHED" otherwise.
const char *module_status(const TfbusModule &mod)
{
  return mod.attached ? "OK" : "DETACHED";
}

// Adds the CONFIG.JSON entry of one TF-Bus module (serial number, hardware and firmware type and version) to `list`.
void add_module_config(JsonArray &list, const TfbusModule &mod)
{
  JsonObject item = list.add<JsonObject>();
  item["sn"] = mod.sn;
  item["hwType"] = static_cast<unsigned>(mod.hw_type & 0x7f);
  item["hwVer"] = static_cast<unsigned>(mod.hw_ver);
  item["fwType"] = static_cast<unsigned>(mod.fw_type & 0x7f);
  item["fwApiVer"] = static_cast<unsigned>(mod.fw_api_ver);
  item["fwVer"] = mod.fw_ver;
  item["status"] = module_status(mod);
}

// Adds the diagnostic entry of one TF-Bus module (status, reported voltage, error counters) to `list`, like
// createJsonTfbusDiagnostic (useful-source.c:13616): "banned" is a bool; voltage and fails are the panel's fixed values
// (no TF-Bus to measure, I-31); a module without a supply measurement (SMART_PANEL_FM_4, P-3) reports 0.0 V.
void add_module_diagnostic(JsonArray &list, const TfbusModule &mod)
{
  JsonObject item = list.add<JsonObject>();
  item["sn"] = mod.sn;
  item["status"] = module_status(mod);
  item["voltage"] = mod.no_supply ? 0.0 : kModuleSupplyVoltage;
  item["fails"] = 0;
  item["banned"] = false;
  item["hwType"] = static_cast<unsigned>(mod.hw_type & 0x7f);
  item["hwVer"] = static_cast<unsigned>(mod.hw_ver);
  item["fwType"] = static_cast<unsigned>(mod.fw_type & 0x7f);
  item["fwApiVer"] = static_cast<unsigned>(mod.fw_api_ver);
  item["fwVer"] = mod.fw_ver;
}

} // namespace

// Bit 7 of the types cleared for TF-Bus modules, kept for 1-Wire sensors; the low byte of fwApiVer.
ConfigLineFields config_line_fields(const TfbusModule &mod)
{
  const uint8_t mask = mod.one_wire ? 0xff : 0x7f;
  ConfigLineFields f;
  f.hw_type = static_cast<uint8_t>(mod.hw_type & mask);
  f.fw_type = static_cast<uint8_t>(mod.fw_type & mask);
  f.fw_api = static_cast<uint8_t>(mod.fw_api_ver & 0xff);
  return f;
}

// Writes config.txt (header with SN and MAC, one line per module) into `out`; `written` = bytes.  false for too many
// modules or a buffer below config_txt_bytes().
bool write_config_txt(const CluIdentity &identity, std::span<const TfbusModule> modules, std::span<uint8_t> out,
                      size_t &written)
{
  written = 0;
  if (modules.size() > kMaxTfBusModules)
  {
    return false;
  }
  const size_t need = config_txt_bytes(modules.size());
  if (out.size() < need)
  {
    return false;
  }

  size_t used = 0;
  append_hex8(out.data(), used, identity.type.first_line);
  append_crlf(out.data(), used);
  append_hex8(out.data(), used, identity.sn);
  append_crlf(out.data(), used);
  append_mac(out.data(), used, identity.mac);
  append_crlf(out.data(), used);
  append_hex8(out.data(), used, identity.type.fw_type);
  append_crlf(out.data(), used);
  append_hex8(out.data(), used, identity.type.fw_api_ver);
  append_crlf(out.data(), used);
  append_hex8(out.data(), used, identity.type.hw_type);
  append_crlf(out.data(), used);
  append_hex8(out.data(), used, identity.type.hw_ver);
  append_crlf(out.data(), used);
  for (const TfbusModule &mod : modules)
  {
    append_module_line(out.data(), used, mod);
  }
  written = used;
  return used == need;
}

// Fills `doc` with CONFIG.JSON of the CLU and its modules; false for too many modules.
bool write_config_json(const CluIdentity &identity, std::span<const TfbusModule> modules, JsonDocument &doc)
{
  if (modules.size() > kMaxTfBusModules)
  {
    return false;
  }
  char mac[18];
  format_mac_text(identity.mac, mac);
  JsonObject root = doc.to<JsonObject>();
  root["sn"] = identity.sn;
  root["mac"] = std::string_view(mac, 17);
  root["hwType"] = identity.type.hw_type;
  root["hwVer"] = identity.type.hw_ver;
  root["fwType"] = identity.type.fw_type;
  root["fwApiVer"] = identity.type.fw_api_ver;
  root["fwVer"] = identity.fw_ver;
  root["status"] = "OK";
  JsonArray list = root["tfbusDevices"].to<JsonArray>();
  for (const TfbusModule &mod : modules)
  {
    // 1-Wire sensors are not TF-Bus devices: CONFIG.JSON of CLU220000001 lists 24 devices while its
    // config.txt has 3 more `ff:28:03` lines.
    if (!mod.one_wire)
    {
      add_module_config(list, mod);
    }
  }
  root["zwaveDevices"].to<JsonArray>();
  return !doc.overflowed();
}

// Fills `doc` with the diagnostic JSON of the CLU and its modules (non-zero bus voltage, P-19); false for too many
// modules.
bool write_diagnostic_json(const CluIdentity &identity, std::span<const TfbusModule> modules, JsonDocument &doc)
{
  if (modules.size() > kMaxTfBusModules)
  {
    return false;
  }
  JsonObject root = doc.to<JsonObject>();
  root["sn"] = identity.sn;
  // createJsonBody: "LOGGING" while telnet logging is on (telnsrv_get_dbg_enabled), else "OK".
  root["status"] = identity.telnet_logging ? "LOGGING" : "OK";
  root["ipAddress"] = identity.ip;
  root["cloudConn"] = kCloudConnected;
  root["voltage"] = kReportedBusVoltage;
  root["hwType"] = identity.type.hw_type;
  root["hwVer"] = identity.type.hw_ver;
  root["fwType"] = identity.type.fw_type;
  root["fwApiVer"] = identity.type.fw_api_ver;
  root["fwVer"] = identity.fw_ver;
  JsonArray list = root["tfbusDiagnostic"].to<JsonArray>();
  for (const TfbusModule &mod : modules)
  {
    // Only TF-Bus devices, as in CONFIG.JSON.
    if (!mod.one_wire)
    {
      add_module_diagnostic(list, mod);
    }
  }
  root["zwaveDiagnostic"].to<JsonArray>();
  return !doc.overflowed();
}

} // namespace grenton::proto
