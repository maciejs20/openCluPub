#!/usr/bin/env node
'use strict';

// Wejście narzędzi etapu 1 (docs/grenton.md, D-19).
// device-sim / om-sim / probe rozmawiają po UDP; reszta pracuje na plikach.
// om-sim wysyła discovery tylko na podany adres (D-21).

const nodeCrypto = require('node:crypto');
const dgram = require('node:dgram');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const { assertUnicastIpv4, parseMac, parseSn } = require('../lib/address');
const { CLU, TFTP_PORT, UDP_PORT } = require('../lib/constants');
const { createDevice } = require('../lib/device');
const { createJournal } = require('../lib/journal');
const { runExtractConstants } = require('../lib/factory-constants');
const { createOm, responseText, runAcceptance } = require('../lib/scenario');
const { probeExpressions, probePacket } = require('../lib/probe');
const { readProjectKey } = require('../lib/project');
const { decrypt } = require('../lib/crypto');
const { textFrom } = require('../lib/frames');
const { readFactoryConstants } = require('../lib/secrets');
const { syntheticUserLua } = require('../lib/user-lua');
const { writeVectors } = require('../lib/vectors');
const { writeTables } = require('../lib/xml-header');

const HELP = `grenton-sim – narzędzia integracji z Grentonem (etap 1)

  device-sim [--sn N] [--mac aa:bb:..] [--secret 8znaków] [--ip A.B.C.D]
             [--module IO_MODULE_DIN_8[:SN]]... [--cloud-crt plik.crt] [--fw-ver 5.15.12-2607]
  om-sim <ip> --secret 8znaków [--sn N] [--device-ip A.B.C.D]
  probe <ip> [--project plik.omp] [--expr "kod"] [--dout NAZWA] [--clu NAZWA] [--register]
  vectors [--out katalog]
  xml2tables <plik.xml|katalog> [--out katalog] [--om-version 1.13.1]
  user-lua --bytes N --out plik.lua
  extract-constants <jar OM> [secrets.h]

Discovery nigdy nie idzie na adres rozgłoszeniowy. Stałe fabryczne czytane są z src/app/secrets.h.
`;

function parseArgs(argv) {
  const positionals = [];
  const opts = {};
  for (let i = 0; i < argv.length; i += 1) {
    const arg = argv[i];
    if (arg === '--help' || arg === '-h') opts.help = true;
    else if (arg.startsWith('--')) {
      const key = arg.slice(2);
      const next = argv[i + 1];
      const value = !next || next.startsWith('--') ? true : argv[++i];
      if (opts[key] === undefined) opts[key] = value;
      else if (Array.isArray(opts[key])) opts[key].push(value);
      else opts[key] = [opts[key], value];
    } else positionals.push(arg);
  }
  return { positionals, opts };
}

function list(value) {
  if (value === undefined) return [];
  return Array.isArray(value) ? value : [value];
}

function localIp() {
  for (const entries of Object.values(os.networkInterfaces())) {
    for (const entry of entries || []) {
      if (entry.family === 'IPv4' && !entry.internal) return entry.address;
    }
  }
  return null;
}

function firmwareVersion() {
  const file = path.join(__dirname, '..', '..', '..', 'CHANGELOG.md');
  if (!fs.existsSync(file)) return CLU.fwVer;
  const match = fs.readFileSync(file, 'utf8').match(/^## \[(\d+\.\d+\.\d+)\]/m);
  return match ? match[1] : CLU.fwVer;
}

function bind(socket, port, address) {
  return new Promise((resolve, reject) => {
    socket.once('error', reject);
    socket.bind(port, address, () => {
      socket.off('error', reject);
      resolve(socket.address());
    });
  });
}

function sendTo(socket, payload, port, address) {
  return new Promise((resolve, reject) => {
    socket.send(payload, port, address, (error) => (error ? reject(error) : resolve()));
  });
}

function waitMessage(socket, timeout, accept) {
  return new Promise((resolve) => {
    const timer = setTimeout(() => {
      socket.off('message', onMessage);
      resolve(null);
    }, timeout);
    function onMessage(payload, rinfo) {
      if (accept && !accept(rinfo, payload)) {
        process.stderr.write(`udp pominięty: ${rinfo.address}:${rinfo.port} ${payload.length} B\n`);
        return;
      }
      clearTimeout(timer);
      socket.off('message', onMessage);
      resolve({ payload: Buffer.from(payload), from: rinfo });
    }
    socket.on('message', onMessage);
  });
}

async function serveDevice(device, opts) {
  const address = opts.bind || '0.0.0.0';
  const udp = dgram.createSocket('udp4');
  const tftp = dgram.createSocket('udp4');
  const timers = new Map();
  const dispatch = (socket, replies) => {
    for (const reply of replies) {
      const send = () => {
        reply.commit?.();
        socket.send(reply.payload, reply.port, reply.address);
        if (reply.delayMs) {
          device.journal.add({
            dir: 'out',
            peer: `${reply.address}:${reply.port}`,
            type: reply.timer || 'opóźniona',
            note: `wysłana po ${reply.delayMs} ms`,
          });
        }
      };
      if (reply.delayMs) {
        const key = reply.timer || `delay:${reply.port}`;
        clearTimeout(timers.get(key));
        timers.set(key, setTimeout(send, reply.delayMs));
      } else send();
    }
  };
  udp.on('message', (payload, rinfo) => dispatch(udp, device.receiveUdp(payload, rinfo)));
  tftp.on('message', (payload, rinfo) => dispatch(tftp, device.receiveTftp(payload, rinfo)));
  udp.on('error', (error) => process.stderr.write(`UDP: ${error.message}\n`));
  tftp.on('error', (error) => process.stderr.write(`TFTP: ${error.message}\n`));
  await bind(udp, Number(opts['udp-port'] || UDP_PORT), address);
  await bind(tftp, Number(opts['tftp-port'] || TFTP_PORT), address);
  try {
    udp.setBroadcast(true);
  } catch {
    // Rozgłoszenie refresh_modules i tak wymaga SO_BROADCAST; brak flagi zgłosimy przy wysyłce.
  }
  const snap = device.snapshot();
  process.stdout.write(`device-sim SN ${snap.sn.toString(16).padStart(8, '0')} na ${address}, faza ${snap.phase}\n`);
  process.stdout.write(`moduły: ${snap.modules.map((mod) => `${mod.type}:${mod.sn.toString(16)}`).join(', ')}\n`);
  await new Promise(() => {});
}

function modulesFrom(opts) {
  return list(opts.module).map((item) => {
    const [type, serial] = String(item).split(':');
    return { type, sn: serial === undefined ? undefined : parseSn(serial) };
  }).filter((item) => item.type);
}

// Certyfikat podawany OM jako a:\CLOUD-PUBLIC.CRT. Odczyty z prawdziwych CLU mają końce linii
// CRLF (SNAP cloud-public.crt), więc plik PEM z LF jest do nich sprowadzany.
function readCloudCrt(file) {
  const text = fs.readFileSync(file, 'latin1');
  if (!text.includes('-----BEGIN CERTIFICATE-----')) throw new Error(`${file}: to nie jest certyfikat PEM`);
  return Buffer.from(text.replace(/\r?\n/g, '\r\n'), 'latin1');
}

async function commandDevice(opts) {
  if (!opts.secret) throw new Error('podaj --secret (8 znaków z ekranu fazy fabrycznej)');
  const sn = opts.sn ? parseSn(opts.sn) : 0x10000001;
  const mac = opts.mac ? parseMac(opts.mac) : Buffer.from([0x02, 0x00, 0x00, 0x00, (sn >>> 8) & 0xff, sn & 0xff]);
  // Dziennik na bieżąco na stdout (log procesu): czas, kierunek, nadawca, typ, [treść ramki], opis.
  const journal = createJournal({ sink: (line) => process.stdout.write(`${line}\n`) });
  const device = createDevice({
    factory: readFactoryConstants(),
    sn,
    mac,
    secret: opts.secret,
    journal,
    cloudCrt: opts['cloud-crt'] ? readCloudCrt(opts['cloud-crt']) : null,
    ip: opts.ip || '0.0.0.0',
    fwVer: opts['fw-ver'] ? String(opts['fw-ver']) : firmwareVersion(),
    modules: modulesFrom(opts),
  });
  await serveDevice(device, opts);
}

function omLink(socket, address, timeout) {
  return {
    async udp(payload) {
      const pending = waitMessage(socket, timeout, (rinfo) => rinfo.address === address || rinfo.address === '255.255.255.255');
      await sendTo(socket, payload, UDP_PORT, address);
      return pending;
    },
    async tftp(payload) {
      const pending = waitMessage(socket, timeout, (rinfo) => rinfo.address === address);
      await sendTo(socket, payload, TFTP_PORT, address);
      const got = await pending;
      return got ? got.payload : null;
    },
  };
}

// Owijka synchronicznego runAcceptance nie pasuje do sieci. Osobna pętla niżej
// korzysta z tych samych budowniczych przez urządzenie w procesie albo przez UDP w teście.
async function commandOm(positionals, opts) {
  if (!opts.secret) throw new Error('podaj --secret urządzenia (8 znaków)');
  const factory = readFactoryConstants();
  const fromProject = opts.project ? readProjectKey(opts.project) : null;
  const projectKey = fromProject ? fromProject.key : nodeCrypto.randomBytes(16);
  const projectIv = fromProject ? fromProject.iv : nodeCrypto.randomBytes(16);
  const sn = opts.sn ? parseSn(opts.sn) : 0x10000001;
  const timeout = Number(opts.timeout || 15000);

  if (opts['in-process']) {
    const mac = parseMac(opts.mac || '02:00:00:00:00:01');
    const device = createDevice({
      factory,
      sn,
      mac,
      secret: opts.secret,
      ip: '10.0.0.10',
      fwVer: firmwareVersion(),
    });
    const om = createOm({
      factory,
      projectKey,
      projectIv,
      secret: opts.secret,
      sn,
      deviceIp: opts['device-ip'] || '10.0.0.50',
      gateway: opts.gateway || '',
      peer: { address: '10.0.0.2', port: 9 },
    });
    const report = await runAcceptance(device, om);
    process.stdout.write(`${JSON.stringify(report, null, 2)}\n`);
    return;
  }

  const address = assertUnicastIpv4(positionals[0] || '');
  const mine = opts['local-ip'] || localIp();
  if (!mine) throw new Error('podaj --local-ip (adres tej maszyny wpisywany w ramkę discovery)');
  assertUnicastIpv4(mine);
  const socket = dgram.createSocket('udp4');
  await bind(socket, 0, '0.0.0.0');
  try {
    socket.setBroadcast(true);
  } catch {
    // refresh_modules jest rozgłoszeniem urządzenia; nasłuch i tak przyjmie unicast.
  }
  const link = {
    // Nasłuch przed wysyłką, żeby nie zgubić szybkiej odpowiedzi. Datagram
    // sprzed wysłania (spóźniona kopia refresh_modules) i obca treść są pomijane.
    async udp(payload, expectPrefix) {
      let armed = false;
      const result = new Promise((resolve) => {
        const timer = setTimeout(() => {
          socket.off('message', onMessage);
          resolve(null);
        }, timeout);
        function onMessage(msg, rinfo) {
          if (rinfo.address !== address) {
            process.stderr.write(`udp pominięty: ${rinfo.address}:${rinfo.port} ${msg.length} B\n`);
            return;
          }
          if (!armed) {
            process.stderr.write(`udp zaległy pominięty: ${rinfo.address}:${rinfo.port} ${msg.length} B\n`);
            return;
          }
          if (expectPrefix) {
            const opened = decrypt(projectKey, projectIv, msg);
            const text = opened.status === 'ok' ? responseText(opened.plain) : null;
            if (typeof text !== 'string' || !text.startsWith(expectPrefix)) {
              process.stderr.write(`udp pominięty, oczekiwano ${expectPrefix}: ${JSON.stringify(text)}\n`);
              return;
            }
          }
          clearTimeout(timer);
          socket.off('message', onMessage);
          resolve({ payload: Buffer.from(msg), address: rinfo.address, port: rinfo.port, delayMs: 0 });
        }
        socket.on('message', onMessage);
      });
      await sendTo(socket, payload, UDP_PORT, address);
      armed = true;
      return result;
    },
    // timeout 0: sam wysyłający ACK końca odczytu. Serwer nie odpowiada, a
    // nasłuch zdążył połknąć DATA następnego pliku (USER.LUA → CONFIG.TXT).
    async tftp(payload, timeoutOverride) {
      if (timeoutOverride === 0) {
        await sendTo(socket, payload, TFTP_PORT, address);
        return null;
      }
      const budget = timeoutOverride === undefined ? timeout : timeoutOverride;
      const deadline = Date.now() + budget;
      const isTftp = (rinfo, msg) => {
        if (rinfo.address !== address || !Buffer.isBuffer(msg) || msg.length < 4) return false;
        const op = msg.readUInt16BE(0);
        return op >= 3 && op <= 6;
      };
      while (Date.now() < deadline) {
        const slice = Math.min(1000, Math.max(1, deadline - Date.now()));
        const pending = waitMessage(socket, slice, isTftp);
        await sendTo(socket, payload, TFTP_PORT, address);
        const got = await pending;
        if (got) return got.payload;
        process.stderr.write('tftp: powtórka, brak odpowiedzi\n');
      }
      return null;
    },
  };
  const om = createOm({
    factory,
    projectKey,
    projectIv,
    secret: opts.secret,
    sn,
    deviceIp: opts['device-ip'] || address,
    gateway: opts.gateway || '',
    peer: { address: mine, port: socket.address().port },
  });
  // Ten sam PEM co firmware (CRLF, 1208 B). openClu zawsze go oddaje.
  const crtPath = path.join(__dirname, '..', 'cloud-public.crt');
  const cloudCrt = Buffer.from(fs.readFileSync(crtPath, 'latin1').replace(/\r?\n/g, '\r\n'), 'latin1');
  process.stdout.write(`om-sim → ${address} z ${mine}, bez rozgłoszenia\n`);
  try {
    const report = await runAcceptance({ reboot() {} }, om, {
      link,
      skipConfigMatch: true,
      skipBroadcastCheck: true,
      cloudCrt,
    });
    process.stdout.write(`${JSON.stringify(report, null, 2)}\n`);
  } finally {
    socket.close();
  }
}

async function commandProbe(positionals, opts) {
  const address = assertUnicastIpv4(positionals[0] || '');
  const keys = opts.project ? readProjectKey(opts.project) : null;
  if (!keys && !(opts['key-hex'] && opts['iv-hex'])) throw new Error('podaj --project plik.omp');
  const projectKey = keys ? keys.key : Buffer.from(opts['key-hex'], 'hex');
  const projectIv = keys ? keys.iv : Buffer.from(opts['iv-hex'], 'hex');
  const mine = opts['local-ip'] || localIp();
  if (!mine) throw new Error('podaj --local-ip');
  assertUnicastIpv4(mine);
  const expressions = probeExpressions({
    localIp: mine,
    dout: opts.dout,
    clu: opts.clu,
    register: Boolean(opts.register),
    extra: opts.expr ? list(opts.expr) : undefined,
  });
  const socket = dgram.createSocket('udp4');
  await bind(socket, 0, '0.0.0.0');
  const timeout = Number(opts.timeout || 3000);
  let session = 1;
  for (const expression of expressions) {
    const packet = probePacket({ projectKey, projectIv, localIp: mine, session, expression });
    const pending = waitMessage(socket, timeout, (rinfo) => rinfo.address === address);
    await sendTo(socket, packet, UDP_PORT, address);
    const got = await pending;
    session = (session + 1) & 0xffff;
    if (!got) {
      process.stdout.write(`${expression}\n  (brak odpowiedzi)\n`);
      continue;
    }
    const opened = decrypt(projectKey, projectIv, got.payload);
    if (opened.status !== 'ok') {
      process.stdout.write(`${expression}\n  (nie odszyfrowano odpowiedzi)\n`);
      continue;
    }
    process.stdout.write(`${expression}\n  ${textFrom(opened.plain, 0)}\n`);
  }
  socket.close();
}

async function main() {
  const { positionals, opts } = parseArgs(process.argv.slice(3));
  const command = process.argv[2];
  if (!command || command === '--help' || opts.help) {
    process.stdout.write(HELP);
    return 0;
  }
  if (command === 'extract-constants') return runExtractConstants(process.argv.slice(3), process.stdout, process.stderr);
  if (command === 'device-sim') {
    await commandDevice(opts);
    return 0;
  }
  if (command === 'om-sim') {
    await commandOm(positionals, opts);
    return 0;
  }
  if (command === 'probe') {
    await commandProbe(positionals, opts);
    return 0;
  }
  if (command === 'vectors') {
    const dir = opts.out || path.join(__dirname, '..', '..', '..', 'test', 'native', 'fixtures', 'grenton');
    process.stdout.write(`${writeVectors(dir)}\n`);
    return 0;
  }
  if (command === 'xml2tables') {
    const input = positionals[0];
    if (!input) throw new Error('podaj plik lub katalog XML');
    const out = opts.out || path.join(__dirname, '..', '..', '..', 'lib', 'grenton_runtime', 'gen');
    const written = writeTables(input, out, opts['om-version'] || '1.13.1');
    process.stdout.write(`${written.length} nagłówków w ${out}\n`);
    return 0;
  }
  if (command === 'user-lua') {
    if (!opts.out) throw new Error('podaj --out');
    fs.writeFileSync(opts.out, syntheticUserLua(Number(opts.bytes || 100000)));
    process.stdout.write(`${opts.out}\n`);
    return 0;
  }
  throw new Error(`nieznane polecenie ${command}`);
}

main().then((code) => {
  process.exitCode = code || 0;
}).catch((error) => {
  process.stderr.write(`błąd: ${error.message}\n`);
  process.exitCode = 1;
});
