'use strict';

// Tożsamość CLU_ZWAVE_2 i stałe protokołu, które docs/grenton.md uznaje za potwierdzone
// (F-01, F-02, F-08, F-13, D-01, D-05). Wartości zależne od pomiarów (fwVer oglądane przez OM,
// napięcie magistrali) są nazwane wprost – symulator nie udaje, że pomiar już wykonano.

const UDP_PORT = 1234;
const TFTP_PORT = 69;
const CLIENT_REPORT_PORT = 4344;

const CLU = Object.freeze({
  typeName: 'CLU_ZWAVE_2',
  fwType: 0x3,
  fwApiVer: 0x203,
  hwType: 0x13,
  hwVer: 1,
  // D-01: format x.y.z. Skutek porównania w OM ustala P-20; do tego czasu wersja panelu.
  fwVer: '0.1.17',
});

// Jedyny moduł potrzebny symulatorowi etapu 1 (8.4). Para fwType/fwApiVer z XML fv02_02.
const MODULE_TYPES = Object.freeze({
  IO_MODULE_DIN_8: Object.freeze({
    name: 'IO_MODULE_DIN_8',
    hwType: 0x1e,
    fwType: 0x02,
    fwApiVer: 0x02,
    hwVer: 1,
    fwVer: '2.0.2',
  }),
  // SmartPanel touch panel module (module_SMART_PANEL_FM_4_fv07_03.h, kTypeId "03").
  // config.txt line: <SN>:03:03:07 (hwType, fwType, fwApiVer; test_grenton_devices.cpp:607).
  SMART_PANEL_FM_4: Object.freeze({
    name: 'SMART_PANEL_FM_4',
    hwType: 0x03,
    fwType: 0x03,
    fwApiVer: 0x07,
    hwVer: 1,
    fwVer: '7.0.3',
  }),
  // Plan step 4.2 (lib/modules/grenton_devices catalogue): identity from CONFIG.JSON / config.txt of the
  // production CLU220000001 (diagnostics of a real installation): `05f5e105:19:02:01` hwVer 2 "1.2.13",
  // `05f5e106:37:02:01` hwVer 2 "1.1.10".
  ANALOG_DIN: Object.freeze({
    name: 'ANALOG_DIN',
    hwType: 0x19,
    fwType: 0x02,
    fwApiVer: 0x01,
    hwVer: 2,
    fwVer: '1.2.13',
  }),
  DIGITAL_INPUT_MINI_FM: Object.freeze({
    name: 'DIGITAL_INPUT_MINI_FM',
    hwType: 0x37,
    fwType: 0x02,
    fwApiVer: 0x01,
    hwVer: 2,
    fwVer: '1.1.10',
  }),
  // 1-Wire sensor: config.txt line `<SN>:ff:28:03` after the TF-Bus lines, absent from the JSON files.
  ONE_WIRE: Object.freeze({
    name: 'ONE_WIRE',
    hwType: 0xff,
    fwType: 0x28,
    fwApiVer: 0x03,
    hwVer: 0,
    fwVer: '',
    oneWire: true,
  }),
});

const MAX_TF_BUS_MODULES = 48;
const FILE_MAX_BYTES = 512 * 1024;
const STORE_MAX_BYTES = 2 * 1024 * 1024;
const TFTP_BLOCK = 512;

// F-13: 100 × (ms % 100) + 1, od 1 do 9901 ms.
function discoveryDelayMs(millisecond) {
  return (100 * (millisecond % 100)) + 1;
}

function hex8(value) {
  return (value >>> 0).toString(16).padStart(8, '0');
}

function hexByte(value) {
  return (value & 0xff).toString(16).padStart(2, '0');
}

// Bit 7 hwType/fwType OM i tak ignoruje (F-03) – zerujemy go przy zapisie linii modułu.
// A 1-Wire sensor line keeps the bytes (`035f8451:ff:28:03` in the production config.txt).
function moduleLine(mod) {
  const mask = mod.oneWire ? 0xff : 0x7f;
  const hw = (mod.hwType & mask).toString(16).padStart(2, '0');
  const fw = (mod.fwType & mask).toString(16).padStart(2, '0');
  const api = (mod.fwApiVer & 0xff).toString(16).padStart(2, '0');
  return `${hex8(mod.sn)}:${hw}:${fw}:${api}`;
}

const HANDLED_TYPES = Object.freeze([
  'req',
  'resp',
  'req_discovery_clu',
  'resp_discovery_clu',
  'req_set_clu_ip',
  'resp_set_clu_ip',
  'req_set_key',
  'req_start_ftp',
  'req_tftp_stop',
  'req_reset',
  'resp_reset',
  'req_check_alive',
  'resp_check_alive',
  'req_refresh_modules',
  'resp_refresh_modules',
  'req_refresh_config',
  'resp_refresh_config',
  'req_diagnostic_refresh',
]);

// D-11: rozpoznajemy, żeby je zignorować i nie pomylić z nieznanym śmieciem.
const IGNORED_TYPES = Object.freeze([
  'req_cert_gen',
  'monitor_req_control',
  'req_start_fw_upgrade',
  'req_fw_upgrade',
  'req_fw_upgrade_status',
  'req_diagnostic_pack',
  'req_gen_measurements',
  // OM: commands.clu.v wysyła go zamiast req_reset, gdy ma ustawioną flagę (pomiary P-13).
  'req_reload_scripts',
]);

const KNOWN_TYPES = new Set([...HANDLED_TYPES, ...IGNORED_TYPES]);

// Wyrażenia z P-10, które nie wołają metod obiektów. Odczyty konkretnych DOUT/CLU
// sonda dokłada dopiero, gdy podano ich nazwy – domyślny przebieg nie dotyka wyjść.
const PROBE_READS = Object.freeze([
  '1',
  '1.5',
  '-0.004',
  '2^53',
  'math.maxinteger',
  '0x7fffffff+1',
  '7//2',
  '3/2',
  '"a:b"',
  'true',
  'nil',
  '{}',
  '1,2',
  ')',
  'error("x")',
  'checkAlive()',
]);

module.exports = {
  CLU,
  CLIENT_REPORT_PORT,
  FILE_MAX_BYTES,
  HANDLED_TYPES,
  IGNORED_TYPES,
  KNOWN_TYPES,
  MAX_TF_BUS_MODULES,
  MODULE_TYPES,
  PROBE_READS,
  STORE_MAX_BYTES,
  TFTP_BLOCK,
  TFTP_PORT,
  UDP_PORT,
  discoveryDelayMs,
  hex8,
  hexByte,
  moduleLine,
};
