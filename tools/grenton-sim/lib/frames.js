'use strict';

// Ramki UDP 1234 (docs/grenton.md rozdz. 6, DISCOVERY 3.3–3.10, F-12, F-16, D-08).
// Składanie trzyma się tego, co CLU wysyła. Odczyt jest tolerancyjny: sesja 1–8 znaków hex,
// opcjonalne \r\n i końcowy średnik. Przesunięcie o 50 B tylko przy układzie discovery/set_key.

const { encrypt } = require('./crypto');
const { KNOWN_TYPES, hex8 } = require('./constants');
const { parseIpv4 } = require('./address');

const TYPE_LIMIT = 40;

function identifyFrame(plain) {
  if (!Buffer.isBuffer(plain) || plain.length === 0) return null;
  let offset = 0;
  if (plain.length > 50 && plain[32] === 0x3a && plain[49] === 0x3a && plain[50] === 0x72) offset = 50;
  const slice = plain.subarray(offset);
  let end = 0;
  for (; end < slice.length; end++) {
    const byte = slice[end];
    if (byte === 0x3a || byte === 0x0d || byte === 0x0a) break;
    if (byte < 32 || byte > 126) return null;
  }
  if (end === 0 || end >= TYPE_LIMIT) return null;
  // Firmware bierze segment do ':' / CR / LF, a gdy separatora nie ma – do końca bufora
  // (Prot_MessageIsEncrypted przy czystej nazwie typu). Dzięki temu przyjmujemy req_start_ftp
  // zarówno z \r\n, jak i bez niego (P-04 jeszcze nie rozstrzygnął postaci).
  if (end < slice.length && slice[end] !== 0x3a && slice[end] !== 0x0d && slice[end] !== 0x0a) return null;
  const type = slice.subarray(0, end).toString('ascii');
  if (!KNOWN_TYPES.has(type)) return null;
  return { type, offset };
}

function textFrom(plain, offset) {
  let end = plain.length;
  while (end > offset && (plain[end - 1] === 0 || plain[end - 1] === 0x0a || plain[end - 1] === 0x0d)) end -= 1;
  let text = plain.subarray(offset, end).toString('latin1');
  if (text.endsWith(';')) text = text.slice(0, -1);
  return text;
}

function splitRest(plain, type) {
  const found = identifyFrame(plain);
  if (!found || found.type !== type) return null;
  const text = textFrom(plain, found.offset);
  const prefix = `${type}:`;
  if (!text.startsWith(prefix)) return null;
  return { offset: found.offset, rest: text.slice(prefix.length), plain };
}

function parseSession(text) {
  if (!/^[0-9A-Fa-f]{1,8}$/.test(text)) return null;
  return Number.parseInt(text, 16);
}

function parseDiscoveryRequest(plain) {
  if (!Buffer.isBuffer(plain) || plain.length < 51) return null;
  if (plain[32] !== 0x3a || plain[49] !== 0x3a || plain[50] !== 0x72) return null;
  const tail = textFrom(plain, 50);
  if (!tail.startsWith('req_discovery_clu:')) return null;
  const omIp = tail.slice('req_discovery_clu:'.length);
  if (!parseIpv4(omIp)) return null;
  return {
    inner: Buffer.from(plain.subarray(0, 32)),
    projectIv: Buffer.from(plain.subarray(33, 49)),
    omIp,
  };
}

function parseDiscoveryResponse(plain) {
  if (!Buffer.isBuffer(plain) || plain.length < 50) return null;
  if (plain[32] !== 0x3a || plain[49] !== 0x3a || plain[50] !== 0x72) return null;
  const tail = textFrom(plain, 50);
  const match = /^resp_discovery_clu:([0-9a-fA-F]{8}):([0-9a-fA-F]{12})$/.exec(tail);
  if (!match) return null;
  return {
    proof: Buffer.from(plain.subarray(0, 32)),
    deviceIv: Buffer.from(plain.subarray(33, 49)),
    sn: Number.parseInt(match[1], 16),
    mac: Buffer.from(match[2], 'hex'),
  };
}

function parseSetKey(plain) {
  if (!Buffer.isBuffer(plain) || plain.length < 78) return null;
  if (plain[32] !== 0x3a || plain[49] !== 0x3a) return null;
  if (!plain.subarray(50, 62).equals(Buffer.from('req_set_key:'))) return null;
  return {
    projectIv: Buffer.from(plain.subarray(33, 49)),
    projectKey: Buffer.from(plain.subarray(62, 78)),
  };
}

function parseSetCluIp(plain) {
  const found = splitRest(plain, 'req_set_clu_ip');
  if (!found) return null;
  const parts = found.rest.split(':');
  if (parts.length < 2 || parts.length > 3) return null;
  if (!/^[0-9a-fA-F]{8}$/.test(parts[0]) || !parseIpv4(parts[1])) return null;
  if (parts[2] !== undefined && parts[2] !== '' && !parseIpv4(parts[2])) return null;
  return {
    sn: Number.parseInt(parts[0], 16),
    ip: parts[1],
    gateway: parts[2] || '',
  };
}

function parseReset(plain) {
  const found = splitRest(plain, 'req_reset');
  if (!found || !parseIpv4(found.rest)) return null;
  return { ip: found.rest };
}

// `req_diagnostic_refresh:<IP OM>:<sesja>` (OMJ GetTFTPDiagnosticDtoRequest, bez \r\n).
function parseDiagnosticRefresh(plain) {
  const found = identifyFrame(plain);
  if (!found || found.type !== 'req_diagnostic_refresh') return null;
  const text = textFrom(plain, found.offset);
  if (text === 'req_diagnostic_refresh') return { session: 0 };
  const parts = text.split(':');
  const session = parseSession(parts[parts.length - 1]);
  if (parts.length < 2 || session === null) return null;
  return { session };
}

// Jak CLU 5.15.24 (FUN_0008e622, panel 0.2.23): sesja `%8x` z pola 3 (po drugim `:`); bez niego ramka przepada.
function parseCheckAlive(plain) {
  const found = identifyFrame(plain);
  if (!found || found.type !== 'req_check_alive') return null;
  const text = textFrom(plain, found.offset);
  const parts = text.split(':');
  if (parts.length < 3) return null;
  const session = parseSession(parts[2]);
  if (session === null) return null;
  return { session };
}

function parseReq(plain) {
  const found = splitRest(plain, 'req');
  if (!found) return null;
  const first = found.rest.indexOf(':');
  const second = first < 0 ? -1 : found.rest.indexOf(':', first + 1);
  if (first < 1 || second < 0) return null;
  const ip = found.rest.slice(0, first);
  const sessionText = found.rest.slice(first + 1, second);
  const body = found.rest.slice(second + 1);
  const session = parseSession(sessionText);
  // Pole adresu nie jest sprawdzane: odpowiedź idzie na adres źródłowy pakietu, a OM w
  // CheckAliveLuaRequest wpisuje tu InetAddress.toString() – "/10.0.0.2" albo "host/10.0.0.2".
  if (!ip || session === null) return null;
  return { ip, session, body };
}

function seal(key, iv, plain) {
  return encrypt(key, iv, Buffer.isBuffer(plain) ? plain : Buffer.from(plain, 'latin1'));
}

function buildDiscoveryRequest({ projectKey, projectIv, rand, omIp }) {
  if (rand.length !== 30) throw new Error('discovery rand must be 30 bytes');
  if (projectIv.length !== 16) throw new Error('project IV must be 16 bytes');
  const inner = encrypt(projectKey, projectIv, rand);
  const tail = Buffer.from(`req_discovery_clu:${omIp}\r\n`, 'ascii');
  return Buffer.concat([inner, Buffer.from(':'), projectIv, Buffer.from(':'), tail]);
}

function buildDiscoveryResponse({ proof, deviceIv, sn, macPlain }) {
  const tail = Buffer.from(`resp_discovery_clu:${hex8(sn)}:${macPlain}`, 'ascii');
  return Buffer.concat([proof, Buffer.from(':'), deviceIv, Buffer.from(':'), tail]);
}

function buildSetKeyPlain({ random32, projectIv, projectKey }) {
  if (random32.length !== 32 || projectIv.length !== 16 || projectKey.length !== 16) {
    throw new Error('set_key fields must be 32/16/16 bytes');
  }
  return Buffer.concat([
    random32,
    Buffer.from(':'),
    projectIv,
    Buffer.from(':'),
    Buffer.from('req_set_key:'),
    projectKey,
    Buffer.from('\r\n'),
  ]);
}

function buildSetCluIp(sn, ip, gateway) {
  const gate = gateway ? `:${gateway}` : '';
  return `req_set_clu_ip:${hex8(sn)}:${ip}${gate}\r\n`;
}

function buildReq(ip, session, body) {
  return `req:${ip}:${session.toString(16).padStart(6, '0')}:${body}\r\n`;
}

function buildResp(ip, session, body) {
  return `resp:${ip}:${hex8(session)}:${body}`;
}

module.exports = {
  buildDiscoveryRequest,
  buildDiscoveryResponse,
  buildReq,
  buildResp,
  buildSetCluIp,
  buildSetKeyPlain,
  identifyFrame,
  parseCheckAlive,
  parseDiagnosticRefresh,
  parseDiscoveryRequest,
  parseDiscoveryResponse,
  parseReq,
  parseReset,
  parseSession,
  parseSetCluIp,
  parseSetKey,
  seal,
  textFrom,
};
