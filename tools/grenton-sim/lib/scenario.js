'use strict';

// Przebieg OM na adres jednego urządzenia (D-21): discovery, Secret Key, TFTP, restart, ponowne discovery
// z ponownym set_key (jeden bieżący klucz jak CLU, panel 0.2.23), sesje z pola 3.
// Klucze zostają w pamięci procesu – raport ma same nazwy faz.

const crypto = require('node:crypto');
const { decrypt, mix, secretFromText } = require('./crypto');
const {
  buildDiscoveryRequest,
  buildReq,
  buildSetCluIp,
  buildSetKeyPlain,
  parseDiscoveryResponse,
  seal,
} = require('./frames');
const { hex8 } = require('./constants');
const { classifyProof } = require('./proof');
const { getFile, putFile } = require('./tftp');

function createOm(options) {
  const peer = options.peer;
  const factory = options.factory;
  const projectKey = Buffer.from(options.projectKey);
  const projectIv = Buffer.from(options.projectIv);
  const privateKey = mix(factory.mix, secretFromText(options.secret));
  const random = options.random || crypto.randomBytes;
  return {
    peer,
    factory,
    projectKey,
    projectIv,
    privateKey,
    random,
    sn: options.sn,
    deviceIp: options.deviceIp,
    gateway: options.gateway || '',
  };
}

function responseText(plain) {
  let end = plain.length;
  while (end > 0 && plain[end - 1] === 0) end -= 1;
  return plain.subarray(0, end).toString('latin1').replace(/\r\n$/, '');
}

function decryptText(key, iv, payload, what) {
  const opened = decrypt(key, iv, payload);
  if (opened.status !== 'ok') throw new Error(`nie można odszyfrować odpowiedzi (${what})`);
  return responseText(opened.plain);
}

/**
 * @param {ReturnType<import('./device').createDevice>} device
 * @param {ReturnType<createOm>} om
 */
async function runAcceptance(device, om, hooks = {}) {
  const peer = om.peer;
  const report = {};

  const link = hooks.link || {
    udp(payload) {
      const replies = device.receiveUdp(payload, peer);
      if (!replies.length) return null;
      const reply = replies[replies.length - 1];
      reply.commit?.();
      return reply;
    },
    tftp(payload) {
      const replies = device.receiveTftp(payload, peer);
      return replies.length ? replies[0].payload : null;
    },
  };

  function udp(payload, expectPrefix) {
    return link.udp(payload, expectPrefix);
  }

  function tftp(payload, timeoutOverride) {
    return link.tftp(payload, timeoutOverride);
  }

  async function discovery() {
    const rand = Buffer.from(om.random(30));
    const plain = buildDiscoveryRequest({
      projectKey: om.projectKey,
      projectIv: om.projectIv,
      rand,
      omIp: peer.address,
    });
    const reply = await udp(seal(om.factory.key, om.factory.iv, plain));
    if (!reply) throw new Error('brak odpowiedzi discovery');
    const opened = decrypt(om.factory.key, om.projectIv, reply.payload);
    if (opened.status !== 'ok') throw new Error('nie można odszyfrować odpowiedzi discovery');
    const parsed = parseDiscoveryResponse(opened.plain);
    if (!parsed) throw new Error('zła odpowiedź discovery');
    return {
      delayMs: reply.delayMs,
      sn: parsed.sn,
      mac: parsed.mac,
      deviceIv: parsed.deviceIv,
      kind: classifyProof({
        proof: parsed.proof,
        deviceIv: parsed.deviceIv,
        rand,
        privateKey: om.privateKey,
        factoryKey: om.factory.key,
      }),
    };
  }

  const first = await discovery();
  if (first.sn !== om.sn) throw new Error('odpowiedź discovery ma inny SN');
  report.firstDiscovery = first.kind;
  report.discoveryDelayMs = first.delayMs;

  const setIp = await udp(seal(om.privateKey, first.deviceIv, buildSetCluIp(om.sn, om.deviceIp, om.gateway)));
  if (!setIp) throw new Error('brak odpowiedzi set_clu_ip');
  const setIpText = decryptText(om.privateKey, first.deviceIv, setIp.payload, 'set_clu_ip');
  if (setIpText !== `resp_set_clu_ip:${om.sn.toString(16).padStart(8, '0')}:${om.deviceIp}`) {
    throw new Error('zła odpowiedź set_clu_ip');
  }
  report.setIp = true;

  // set_key zaszyfrowany kluczem prywatnym i IV urządzenia z odpowiedzi discovery; odpowiedź już kluczem projektu.
  async function setKey(deviceIv) {
    const setKeyPlain = buildSetKeyPlain({
      random32: Buffer.from(om.random(32)),
      projectIv: om.projectIv,
      projectKey: om.projectKey,
    });
    const reply = await udp(seal(om.privateKey, deviceIv, setKeyPlain));
    if (!reply) throw new Error('brak odpowiedzi set_key');
    if (decryptText(om.projectKey, om.projectIv, reply.payload, 'set_key') !== 'resp:OK') {
      throw new Error('set_key nie zakończył się resp:OK');
    }
  }
  await setKey(first.deviceIv);
  report.setKey = true;

  async function startFtp() {
    const reply = await udp(seal(om.projectKey, om.projectIv, 'req_start_ftp\r\n'), 'resp:OK');
    if (!reply || decryptText(om.projectKey, om.projectIv, reply.payload, 'start_ftp') !== 'resp:OK') {
      throw new Error('start_ftp nie zakończył się resp:OK');
    }
  }
  await startFtp();
  report.ftp = true;

  const script = Buffer.from('print("pomiar")\n', 'ascii');
  await putFile(tftp, 'a:\\USER.LUA', script);
  const readBack = await getFile(tftp, 'a:\\USER.LUA');
  if (!readBack.equals(script)) throw new Error('odczyt USER.LUA różni się od zapisu');
  const config = await getFile(tftp, 'a:\\CONFIG.TXT');
  if (!hooks.skipConfigMatch && !config.equals(Buffer.from(device.configTxt(), 'ascii'))) {
    throw new Error('config.txt różni się od generatora');
  }
  report.configMatch = true;

  const reset = await udp(seal(om.projectKey, om.projectIv, `req_reset:${peer.address}\r\n`), 'resp_reset:');
  if (!reset) throw new Error('brak odpowiedzi reset');
  const resetText = decryptText(om.projectKey, om.projectIv, reset.payload, 'reset');
  if (resetText !== `resp_reset:${om.deviceIp}`) {
    throw new Error(`zła odpowiedź reset: ${JSON.stringify(resetText)}`);
  }
  if (typeof device.reboot === 'function') device.reboot();
  report.reset = true;

  const second = await discovery();
  report.secondDiscovery = second.kind;
  if (second.kind !== 'PROJECT_KEY') throw new Error('ponowne discovery nie jest PROJECT_KEY');
  // Po discovery CLU (i panel od 0.2.23) otwiera ramki tylko kluczem prywatnym: OM wysyła znów set_key.
  await setKey(second.deviceIv);

  await startFtp();
  const refresh = await udp(seal(om.projectKey, om.projectIv, 'req_refresh_modules\r\n'), 'resp_refresh_modules:');
  if (!refresh) throw new Error('brak odpowiedzi refresh_modules');
  if (!hooks.skipBroadcastCheck && refresh.address !== '255.255.255.255') {
    throw new Error('refresh_modules nie jest rozgłoszeniem');
  }
  const refreshText = decryptText(om.projectKey, om.projectIv, refresh.payload, 'refresh_modules');
  if (refreshText !== `resp_refresh_modules:${om.deviceIp}:00000000`) throw new Error('zła odpowiedź refresh_modules');
  report.refreshModules = true;

  const configReply = await udp(seal(om.projectKey, om.projectIv, 'req_refresh_config\r\n'), 'resp_refresh_config:');
  const configText = configReply && decryptText(om.projectKey, om.projectIv, configReply.payload, 'refresh_config');
  if (configText !== `resp_refresh_config:${om.deviceIp}:00000000`) {
    throw new Error(`zła odpowiedź refresh_config: ${JSON.stringify(configText)}`);
  }
  report.refreshConfig = true;
  await getFile(tftp, 'a:\\CONFIG.JSON');

  // Postać jak OMJ GetTFTPDiagnosticDtoRequest: adres OM i sesja 8 hex, bez \r\n.
  const diagnostic = await udp(
      seal(om.projectKey, om.projectIv, `req_diagnostic_refresh:${peer.address}:000001b3`),
      'resp_diagnostic_refresh:');
  report.diagnostic = diagnostic && decryptText(om.projectKey, om.projectIv, diagnostic.payload, 'diagnostic');
  if (report.diagnostic !== 'resp_diagnostic_refresh:000001b3:SUCCESS') throw new Error('diagnostyka nie zwróciła SUCCESS');
  await getFile(tftp, 'm:\\DIAGNOSTIC_PACK.JSON');
  const debug = await getFile(tftp, 'a:\\DEBUG.BIN');
  if (debug.length !== 0) throw new Error('DEBUG.BIN nie jest pusty');
  // Bez certyfikatu urządzenie odpowiada błędem 1 na CRT i na CSR; z certyfikatem (hooks.cloudCrt)
  // OM dostaje dokładnie ten plik.
  if (hooks.cloudCrt) {
    const crt = await getFile(tftp, 'a:\\CLOUD-PUBLIC.CRT');
    if (!crt.equals(hooks.cloudCrt)) throw new Error('CLOUD-PUBLIC.CRT różni się od podanego');
    report.cloudCrt = crt.length;
  }
  for (const name of hooks.cloudCrt ? ['CLOUD-PUBLIC.CSR'] : ['CLOUD-PUBLIC.CRT', 'CLOUD-PUBLIC.CSR']) {
    let missingCode = 0;
    try {
      await getFile(tftp, `a:\\${name}`);
    } catch (error) {
      missingCode = error.code || 0;
    }
    if (missingCode !== 1) throw new Error(`${name} nie kończy się błędem TFTP 1`);
  }

  // Sesja w polu 3 jak u CLU (0.2.23: goła ramka przepada).
  const alive = await udp(
      seal(om.projectKey, om.projectIv, `req_check_alive:${peer.address}:000001b4`), 'resp_check_alive:');
  if (!alive || decryptText(om.projectKey, om.projectIv, alive.payload, 'check_alive') !== 'resp_check_alive:000001b4') {
    throw new Error('zła odpowiedź check_alive');
  }

  const call = await udp(seal(om.projectKey, om.projectIv, buildReq(peer.address, 0xab12, 'checkAlive()')), 'resp:');
  const callText = call && decryptText(om.projectKey, om.projectIv, call.payload, 'req');
  if (callText !== `resp:${om.deviceIp}:0000ab12:${hex8(om.sn)}`) throw new Error('checkAlive() nie zwrócił SN');
  report.checkAlive = true;

  const other = await udp(seal(om.projectKey, om.projectIv, buildReq(peer.address, 0xab13, 'CLU:get(0)')), 'resp:');
  const otherText = other && decryptText(om.projectKey, om.projectIv, other.payload, 'req');
  if (otherText !== `resp:${om.deviceIp}:0000ab13:nil`) throw new Error('req: nie zwrócił nil');
  report.reqNil = true;
  return report;
}

module.exports = { createOm, responseText, runAcceptance };
