'use strict';

// Urządzenie CLU_ZWAVE_2 bez Lua (etap 1, device-sim).
// Faza i klucze: D-13, D-14. Na `req:` zapisuje treść i odpowiada `nil` – to pomiar, nie semantyka.
// Wyjątek: `checkAlive()` zwraca SN `%08x` jak funkcja z main.lua CLU (F-39) – OM woła ją co ok. 10 s
// i na jej podstawie uznaje, że CLU żyje.
// Wyjątek: `SYSTEM:clientRegister(ip, port, id, {…})` zwraca `clientReport:<id>:{0,…}` – po jednej
// wartości 0 na każdą pozycję listy (format z OMJ ClientReport, F-34). Wartości nie są prawdziwe:
// symulator nie ma obiektów; chodzi o to, czy OM przyjmie raport. Raportów zmian nie wysyła.
// Tak samo `SYSTEM:fetchValues({…})` → `values:{0,…}` (OMJ FetchValues: tekst po `:values:`).
// `CLU<SN>:get(17)` (cecha FirmwareVersion) → `options.fwVer`. OM czyta ją przed wysyłką konfiguracji
// (OMJ transferconfig.r): wersja w postaci samych liczb niższa niż 4.05.30 blokuje wysyłkę, a postać
// z przyrostkiem (np. 5.15.12-2607 jak w prawdziwym CLU) nie przechodzi wzorca i sprawdzenie jest pomijane.
// Certyfikat chmury: CLU samo tworzy a:\CLOUD-PRIVATE.PEM i a:\CLOUD-PUBLIC.CSR (DUMP
// regenerate_certificates), a OM przy wysyłce konfiguracji czyta CLOUD-PUBLIC.CRT, a gdy go nie ma –
// CSR do podpisania w chmurze. Symulator CSR nie ma (nie rejestrujemy fałszywego CLU w chmurze);
// CRT podaje tylko z `options.cloudCrt`.
// Dziennik: każda odebrana ramka (także odrzucona) z treścią i kluczem, którym ją odszyfrowano,
// każda wysłana ramka i każdy krok TFTP – to jest materiał pomiarów etapu 1.

const crypto = require('node:crypto');

const { decrypt, encrypt, mangle, mix, secretFromText } = require('./crypto');
const {
  CLU,
  FILE_MAX_BYTES,
  IGNORED_TYPES,
  MAX_TF_BUS_MODULES,
  MODULE_TYPES,
  STORE_MAX_BYTES,
  discoveryDelayMs,
  hex8,
} = require('./constants');
const { formatMacPlain } = require('./address');
const { configJson, configTxt, diagnosticJson } = require('./descriptors');
const {
  buildDiscoveryResponse,
  buildResp,
  identifyFrame,
  parseCheckAlive,
  parseDiagnosticRefresh,
  parseDiscoveryRequest,
  parseReq,
  parseReset,
  parseSetCluIp,
  parseSetKey,
  seal,
} = require('./frames');
const { createJournal, describePlain } = require('./journal');
const { createTftpServer } = require('./tftp');

const FACTORY_TYPES = new Set(['req_discovery_clu', 'req_set_clu_ip', 'req_set_key']);

// Pozycje listy z clientRegister: `{OBIEKT,indeks}`, `"cecha_uzytkownika"` albo `nil`
// (OMJ OMLCommand.getTableFromOMLCommand) – podział po przecinkach poza cudzysłowem i nawiasami.
function splitTopLevel(text) {
  const items = [];
  let depth = 0;
  let quoted = false;
  let start = 0;
  for (let i = 0; i < text.length; i += 1) {
    const ch = text[i];
    if (ch === '"' && text[i - 1] !== '\\') quoted = !quoted;
    else if (!quoted && ch === '{') depth += 1;
    else if (!quoted && ch === '}') depth -= 1;
    else if (!quoted && depth === 0 && ch === ',') {
      items.push(text.slice(start, i));
      start = i + 1;
    }
  }
  if (text.slice(start).trim()) items.push(text.slice(start));
  return items.map((item) => item.trim()).filter(Boolean);
}

/**
 * @returns {{ip: string, port: number, id: number, items: string[]}|null}
 */
function parseClientRegister(body) {
  const match = /^SYSTEM:clientRegister\("([^"]*)",(\d+),(\d+),\{(.*)\}\)$/.exec(body.trim());
  if (!match) return null;
  return { ip: match[1], port: Number(match[2]), id: Number(match[3]), items: splitTopLevel(match[4]) };
}

function parseFetchValues(body) {
  const match = /^SYSTEM:fetchValues\(\{(.*)\}\)$/.exec(body.trim());
  return match ? { items: splitTopLevel(match[1]) } : null;
}

function moduleSerial(panelSn, slot) {
  let value = (panelSn + slot) & 0x7fffffff;
  if (value === 0 || value === panelSn) value = (value + 1) & 0x7fffffff;
  if (value === 0) value = 1;
  return value;
}

function buildModules(panelSn, specs) {
  const list = specs && specs.length ? specs : [{ type: 'IO_MODULE_DIN_8' }];
  if (list.length > MAX_TF_BUS_MODULES) throw new Error(`za dużo modułów (max ${MAX_TF_BUS_MODULES})`);
  const used = new Set([panelSn]);
  return list.map((spec, index) => {
    const kind = MODULE_TYPES[spec.type];
    if (!kind) throw new Error(`nieznany typ modułu ${spec.type}`);
    const serial = spec.sn === undefined ? moduleSerial(panelSn, index + 1) : spec.sn;
    // A 1-Wire sensor SN is the low 32 bits of its ROM serial (may exceed 0x7fffffff).
    const snMax = kind.oneWire ? 0xffffffff : 0x7fffffff;
    if (!Number.isInteger(serial) || serial < 1 || serial > snMax) throw new Error('zły SN modułu');
    if (used.has(serial)) throw new Error(`SN modułu ${hex8(serial)} się powtarza`);
    used.add(serial);
    return { ...kind, sn: serial, status: 'OK' };
  });
}

function createDevice(options) {
  const factory = options.factory;
  const sn = options.sn;
  const mac = options.mac;
  const secret = secretFromText(options.secret);
  const privateKey = mix(factory.mix, secret);
  const random = options.random || crypto.randomBytes;
  const now = options.now || Date.now;
  const journal = options.journal || createJournal({ now });
  const modules = buildModules(sn, options.modules);
  const cloudCrt = options.cloudCrt ? Buffer.from(options.cloudCrt) : null;
  // Nazwa obiektu CLU w om.lua: `CLU` + SN dziesiętnie (pomiary, przebieg 4).
  const cluName = `CLU${sn}`;
  const fwVer = options.fwVer || CLU.fwVer;

  let phase = 'factory';
  let project = null;
  let persisted = null;
  let session = null;
  let discoveryGen = 0;
  let ip = options.ip || '10.0.0.10';
  let gateway = options.gateway || '';
  let tftpActive = false;
  let resetCount = 0;
  const requests = [];
  const stored = new Map();
  let storeSize = 0;

  function view() {
    return { sn, mac, modules, ip, fwVer: options.fwVer };
  }

  function peer(from) {
    return `${from.address}:${from.port}`;
  }

  // Ramka, którą właśnie obsługujemy – wpis 'in' dostaje jej treść i nazwę klucza.
  let incoming = null;

  function log(dir, from, type, note, frame) {
    let text = frame || '';
    let detail = note;
    if (dir === 'in' && incoming) {
      text = text || incoming.frame;
      detail = [`klucz ${incoming.via}`, note].filter(Boolean).join(', ');
      incoming.logged = true;
    }
    journal.add({ dir, peer: peer(from), type, note: detail, frame: text });
  }

  function immediate(from, payload) {
    return {
      payload,
      address: from.address,
      port: from.port,
      delayMs: 0,
      timer: null,
      commit() {},
    };
  }

  // Odpowiedź od razu, z treścią w dzienniku (porównanie z tym, co wysyła CLU – F-16).
  function reply(from, key, iv, text, note) {
    const type = text.split(':')[0];
    log('out', from, type, note || '', describePlain(Buffer.from(text, 'latin1'), null));
    return immediate(from, seal(key, iv, text));
  }

  function generated(volume, name) {
    if (volume === 'a' && name === 'CONFIG.TXT') return Buffer.from(configTxt(view()), 'ascii');
    if (volume === 'a' && name === 'CONFIG.JSON') return Buffer.from(configJson(view()), 'utf8');
    if (volume === 'm' && name === 'DIAGNOSTIC_PACK.JSON') return Buffer.from(diagnosticJson(view()), 'utf8');
    if (volume === 'a' && name === 'DEBUG.BIN') return Buffer.alloc(0);
    if (volume === 'a' && name === 'CLOUD-PUBLIC.CRT' && cloudCrt) return cloudCrt;
    return null;
  }

  let tftpPeer = null;
  const tftp = createTftpServer({
    active: () => tftpActive,
    log(event, note) {
      journal.add({ dir: 'tftp', peer: tftpPeer ? peer(tftpPeer) : '-', type: event, note });
    },
    read(volume, name) {
      const fresh = generated(volume, name);
      if (fresh) return { data: fresh };
      const hit = stored.get(`${volume}:${name}`);
      if (!hit) return { error: 1, message: 'File not found' };
      return { data: hit };
    },
    write(volume, name, data) {
      if (volume !== 'a' || generated(volume, name)) return { error: 2, message: 'Access violation' };
      const id = `${volume}:${name}`;
      const previous = stored.get(id);
      const nextTotal = storeSize - (previous ? previous.length : 0) + data.length;
      if (data.length > FILE_MAX_BYTES || nextTotal > STORE_MAX_BYTES) return { error: 3, message: 'Disk full' };
      stored.set(id, Buffer.from(data));
      storeSize = nextTotal;
      return null;
    },
  });

  // Ramka odszyfrowana poprawnie (PKCS7), ale bez znanego typu – do dziennika, nie do obsługi.
  let unknownPlain = null;

  function openPacket(payload) {
    unknownPlain = null;
    const attempts = [];
    if (session) attempts.push({ name: 'session', key: session.key, iv: session.iv, discoveryOnly: false });
    if (project) attempts.push({ name: 'project', key: project.key, iv: project.iv, discoveryOnly: false });
    attempts.push({ name: 'factory', key: factory.key, iv: factory.iv, discoveryOnly: true });
    for (const attempt of attempts) {
      const opened = decrypt(attempt.key, attempt.iv, payload);
      if (opened.status !== 'ok') continue;
      const frame = identifyFrame(opened.plain);
      if (!frame) {
        if (!unknownPlain) unknownPlain = { via: attempt.name, plain: opened.plain };
        continue;
      }
      if (attempt.discoveryOnly && frame.type !== 'req_discovery_clu') continue;
      return { via: attempt.name, plain: opened.plain, frame, key: attempt.key, iv: attempt.iv };
    }
    return null;
  }

  function handleDiscovery(plain, from) {
    const request = parseDiscoveryRequest(plain);
    if (!request) return [];
    const key = project ? project.key : Buffer.alloc(16);
    const inner = decrypt(key, request.projectIv, request.inner);
    if (inner.status === 'length') return [];
    const material = inner.status === 'ok' ? inner.plain : inner.plain.subarray(0, 31);
    const deviceIv = Buffer.from(random(16));
    const proof = encrypt(privateKey, deviceIv, mangle(Buffer.from(material)));
    const body = buildDiscoveryResponse({
      proof,
      deviceIv,
      sn,
      macPlain: formatMacPlain(mac),
    });
    const generation = ++discoveryGen;
    const armed = { key: Buffer.from(privateKey), iv: Buffer.from(deviceIv) };
    const delayMs = discoveryDelayMs(new Date(now()).getMilliseconds());
    log('in', from, 'req_discovery_clu', project ? 'znany klucz projektu' : 'faza bez klucza projektu');
    log('out', from, 'resp_discovery_clu', `wysyłka za ${delayMs} ms`, describePlain(body, { offset: 50 }));
    return [{
      payload: seal(factory.key, request.projectIv, body),
      address: from.address,
      port: from.port,
      delayMs,
      timer: 'discovery',
      commit() {
        if (generation === discoveryGen) session = armed;
      },
    }];
  }

  function handleSetIp(plain, from, opened) {
    const parsed = parseSetCluIp(plain);
    if (!parsed || parsed.sn !== sn) return [];
    ip = parsed.ip;
    if (parsed.gateway) gateway = parsed.gateway;
    log('in', from, 'req_set_clu_ip', `SN zgodny, adres ${ip}`);
    return [reply(from, opened.key, opened.iv, `resp_set_clu_ip:${hex8(sn)}:${ip}`)];
  }

  function handleSetKey(plain, from, opened) {
    const parsed = parseSetKey(plain);
    if (!parsed) {
      log('in', from, 'req_set_key', 'odrzucone, układ ramki');
      return [reply(from, opened.key, opened.iv, 'resp:ERROR')];
    }
    project = { key: Buffer.from(parsed.projectKey), iv: Buffer.from(parsed.projectIv) };
    session = null;
    phase = 'project';
    log('in', from, 'req_set_key', 'przyjęte');
    return [reply(from, project.key, project.iv, 'resp:OK', 'kluczem projektu')];
  }

  function handleStartFtp(from) {
    if (!project) {
      log('in', from, 'req_start_ftp', 'brak klucza projektu, bez odpowiedzi');
      return [];
    }
    persisted = { key: Buffer.from(project.key), iv: Buffer.from(project.iv) };
    tftpActive = true;
    log('in', from, 'req_start_ftp', 'para zapisana, TFTP włączone');
    return [reply(from, project.key, project.iv, 'resp:OK')];
  }

  function handleStopFtp(from) {
    tftpActive = false;
    log('in', from, 'req_tftp_stop', 'TFTP wyłączone');
    return [reply(from, project.key, project.iv, 'resp:OK')];
  }

  function handleReset(plain, from) {
    const parsed = parseReset(plain);
    if (!parsed) return [];
    tftpActive = false;
    resetCount += 1;
    session = null;
    if (persisted) {
      project = { key: Buffer.from(persisted.key), iv: Buffer.from(persisted.iv) };
      phase = 'project';
    }
    log('in', from, 'req_reset', `zwrot ${parsed.ip}`);
    return [reply(from, project.key, project.iv, `resp_reset:${ip}`)];
  }

  function handleRefreshModules(from) {
    const text = `resp_refresh_modules:${ip}:00000000`;
    const delayMs = discoveryDelayMs(new Date(now()).getMilliseconds());
    log('in', from, 'req_refresh_modules', 'config.txt z listy modułów');
    log('out', { address: '255.255.255.255', port: from.port }, 'resp_refresh_modules',
      `rozgłoszenie za ${delayMs} ms`, describePlain(Buffer.from(text, 'latin1'), null));
    return [{
      payload: seal(project.key, project.iv, text),
      address: '255.255.255.255',
      port: from.port,
      delayMs,
      timer: 'refresh',
      commit() {},
    }];
  }

  function handleRefreshConfig(from) {
    log('in', from, 'req_refresh_config', '');
    return [reply(from, project.key, project.iv, `resp_refresh_config:${ip}:00000000`)];
  }

  // Odpowiedź jak diagnosticPackRefresh w DUMP: typ odpowiedzi, sesja z żądania, bez IP.
  // OM czeka na `resp_diagnostic_refresh:<sesja>:` i traktuje jako błąd tylko ERROR:1 / ERROR:2.
  function handleDiagnostic(plain, from) {
    const parsed = parseDiagnosticRefresh(plain);
    if (!parsed) return [];
    log('in', from, 'req_diagnostic_refresh', 'm:\\DIAGNOSTIC_PACK.JSON generowany przy odczycie');
    return [reply(from, project.key, project.iv, `resp_diagnostic_refresh:${hex8(parsed.session)}:SUCCESS`)];
  }

  function handleCheckAlive(plain, from) {
    const parsed = parseCheckAlive(plain);
    if (!parsed) return [];
    log('in', from, 'req_check_alive', '');
    return [reply(from, project.key, project.iv, `resp_check_alive:${hex8(parsed.session)}`)];
  }

  function handleReq(plain, from) {
    const parsed = parseReq(plain);
    if (!parsed) return [];
    requests.push(parsed.body);
    if (requests.length > 100) requests.shift();
    const alive = parsed.body.trim() === 'checkAlive()';
    const firmware = parsed.body.trim() === `${cluName}:get(17)`;
    const client = alive ? null : parseClientRegister(parsed.body);
    const fetch = alive || client ? null : parseFetchValues(parsed.body);
    log('in', from, 'req', `sesja ${hex8(parsed.session)}`);
    let result = 'nil';
    let note = '';
    if (alive) {
      result = hex8(sn);
      note = 'checkAlive → SN (F-39)';
    } else if (firmware) {
      result = fwVer;
      note = 'FirmwareVersion (cecha 17 CLU)';
    } else if (client) {
      result = `clientReport:${client.id}:{${client.items.map(() => '0').join(',')}}`;
      note = `clientRegister: ${client.items.length} pozycji, wartości 0 (nie prawdziwe)`;
    } else if (fetch) {
      result = `values:{${fetch.items.map(() => '0').join(',')}}`;
      note = `fetchValues: ${fetch.items.length} pozycji, wartości 0 (nie prawdziwe)`;
    }
    return [reply(from, project.key, project.iv, buildResp(ip, parsed.session, result), note)];
  }

  function receiveUdp(payload, from) {
    const opened = openPacket(payload);
    if (!opened) {
      incoming = null;
      if (unknownPlain) {
        // Dopełnienie poprawne, ale typ nieznany: zwykle nowy typ ramki OM (albo trafiony przypadkiem
        // klucz – treść pokaże, które z dwóch).
        log('in', from, '?', `nieznany typ, klucz ${unknownPlain.via}, ${payload.length} B`,
          describePlain(unknownPlain.plain, null));
      } else {
        log('in', from, '?', `nieodszyfrowane żadnym kluczem, ${payload.length} B`);
      }
      return [];
    }
    incoming = { via: opened.via, frame: describePlain(opened.plain, opened.frame), logged: false };
    try {
      const replies = dispatchUdp(opened, from);
      if (!incoming.logged) {
        log('in', from, opened.frame.type, `odrzucone (układ, SN albo faza), ${replies.length ? 'z' : 'bez'} odpowiedzi`);
      }
      return replies;
    } finally {
      incoming = null;
    }
  }

  function dispatchUdp(opened, from) {
    const type = opened.frame.type;
    if (phase === 'factory' && !FACTORY_TYPES.has(type)) {
      log('in', from, type, 'pominięte w fazie fabrycznej');
      return [];
    }
    if (IGNORED_TYPES.includes(type)) {
      log('in', from, type, 'nieobsługiwane');
      return [];
    }
    switch (type) {
      case 'req_discovery_clu': return handleDiscovery(opened.plain, from);
      case 'req_set_clu_ip': return handleSetIp(opened.plain, from, opened);
      case 'req_set_key': return handleSetKey(opened.plain, from, opened);
      case 'req_start_ftp': return handleStartFtp(from);
      case 'req_tftp_stop': return handleStopFtp(from);
      case 'req_reset': return handleReset(opened.plain, from);
      case 'req_refresh_modules': return handleRefreshModules(from);
      case 'req_refresh_config': return handleRefreshConfig(from);
      case 'req_diagnostic_refresh': return handleDiagnostic(opened.plain, from);
      case 'req_check_alive': return handleCheckAlive(opened.plain, from);
      case 'req': return handleReq(opened.plain, from);
      case 'resp':
        log('in', from, 'resp', 'bez odpowiedzi');
        return [];
      default:
        log('in', from, type, 'bez odpowiedzi');
        return [];
    }
  }

  function receiveTftp(payload, from) {
    tftpPeer = from;
    if (!tftpActive) {
      journal.add({ dir: 'tftp', peer: peer(from), type: 'pominięte', note: `TFTP wyłączone, ${payload.length} B` });
      return [];
    }
    return tftp.onPacket(payload).map((buf) => immediate(from, buf));
  }

  function reboot() {
    session = null;
    tftpActive = false;
    discoveryGen += 1;
    if (persisted) {
      project = { key: Buffer.from(persisted.key), iv: Buffer.from(persisted.iv) };
      phase = 'project';
    } else {
      project = null;
      phase = 'factory';
    }
  }

  return {
    journal,
    receiveTftp,
    receiveUdp,
    reboot,
    requests,
    snapshot() {
      return {
        phase,
        sn,
        ip,
        gateway,
        projectKeySet: Boolean(project),
        persisted: Boolean(persisted),
        session: Boolean(session),
        tftp: tftpActive,
        resetCount,
        modules: modules.map((mod) => ({ type: mod.name, sn: mod.sn })),
        requests: [...requests],
      };
    },
    configTxt: () => configTxt(view()),
  };
}

module.exports = { buildModules, createDevice, moduleSerial, parseClientRegister, parseFetchValues };
