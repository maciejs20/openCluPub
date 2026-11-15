'use strict';

// Pliki, które CLU generuje samo (F-03, F-05, F-08, F-09, rozdz. 6.5).
// Bajty bez konwersji końców linii poza jawnym \r\n w config.txt.

const { CLU, hex8, moduleLine } = require('./constants');
const { formatMac } = require('./address');

// P-19b jeszcze nie ustalił, co CLU wpisuje w napięcie. Pole jest w schemacie,
// więc zostaje 0 – nie jest to pomiar magistrali.
const VOLTAGE_PENDING_P19B = 0;

function configTxt(device) {
  const lines = [
    '00000000',
    hex8(device.sn),
    formatMac(device.mac),
    hex8(CLU.fwType),
    hex8(CLU.fwApiVer),
    hex8(CLU.hwType),
    hex8(CLU.hwVer),
    // TF-Bus modules first, then the 1-Wire sensors (order of the production config.txt, F-03).
    ...device.modules.filter((mod) => !mod.oneWire).map((mod) => moduleLine(mod)),
    ...device.modules.filter((mod) => mod.oneWire).map((mod) => moduleLine(mod)),
  ];
  return `${lines.join('\r\n')}\r\n`;
}

function deviceStatus(mod) {
  return mod.status === 'DETACHED' ? 'DETACHED' : 'OK';
}

function configObject(device) {
  return {
    sn: device.sn,
    mac: formatMac(device.mac),
    hwType: CLU.hwType,
    hwVer: CLU.hwVer,
    fwType: CLU.fwType,
    fwApiVer: CLU.fwApiVer,
    fwVer: device.fwVer || CLU.fwVer,
    status: 'OK',
    // 1-Wire sensors are not TF-Bus devices (CONFIG.JSON of CLU220000001 has none of them).
    tfbusDevices: device.modules.filter((mod) => !mod.oneWire).map((mod) => ({
      sn: mod.sn,
      hwType: mod.hwType & 0x7f,
      hwVer: mod.hwVer,
      fwType: mod.fwType & 0x7f,
      fwApiVer: mod.fwApiVer,
      fwVer: mod.fwVer,
      status: deviceStatus(mod),
    })),
    zwaveDevices: [],
  };
}

function configJson(device) {
  return `${JSON.stringify(configObject(device), null, 2)}\n`;
}

function diagnosticObject(device) {
  return {
    sn: device.sn,
    status: 'OK',
    ipAddress: device.ip,
    cloudConn: false, // bool like createJsonBody (P-5, 0.5.1)
    voltage: VOLTAGE_PENDING_P19B,
    hwType: CLU.hwType,
    hwVer: CLU.hwVer,
    fwType: CLU.fwType,
    fwApiVer: CLU.fwApiVer,
    fwVer: device.fwVer || CLU.fwVer,
    tfbusDiagnostic: device.modules.filter((mod) => !mod.oneWire).map((mod) => ({
      sn: mod.sn,
      status: deviceStatus(mod),
      voltage: VOLTAGE_PENDING_P19B,
      fails: 0,
      banned: false, // bool like createJsonTfbusDiagnostic (P-5, 0.5.1)
      hwType: mod.hwType & 0x7f,
      hwVer: mod.hwVer,
      fwType: mod.fwType & 0x7f,
      fwApiVer: mod.fwApiVer,
      fwVer: mod.fwVer,
    })),
    zwaveDiagnostic: [],
  };
}

function diagnosticJson(device) {
  return `${JSON.stringify(diagnosticObject(device), null, 2)}\n`;
}

module.exports = {
  VOLTAGE_PENDING_P19B,
  configJson,
  configObject,
  configTxt,
  diagnosticJson,
  diagnosticObject,
};
