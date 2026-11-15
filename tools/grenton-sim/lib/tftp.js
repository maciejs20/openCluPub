'use strict';

// TFTP (RFC 1350) bez AES, woluminy a: i m: (D-05, rozdz. 6.3).
// netascii jest traktowany jak octet: CLU nie przerabia końców linii (F-19; P-08 jeszcze otwarty).
// Opcja blksize (RFC 2348) jest odbierana, bo commons-net OM może ją dołożyć – bez niej transfer staje.

const { FILE_MAX_BYTES, TFTP_BLOCK } = require('./constants');

const OP_RRQ = 1;
const OP_WRQ = 2;
const OP_DATA = 3;
const OP_ACK = 4;
const OP_ERROR = 5;
const OP_OACK = 6;

const ERR_NOT_FOUND = 1;
const ERR_ACCESS = 2;
const ERR_DISK_FULL = 3;
const ERR_ILLEGAL = 4;

function cstring(buf, offset) {
  const end = buf.indexOf(0, offset);
  if (end < 0) return null;
  return { text: buf.toString('ascii', offset, end), next: end + 1 };
}

function parseRequest(buf) {
  const file = cstring(buf, 2);
  if (!file) return null;
  const mode = cstring(buf, file.next);
  if (!mode) return null;
  const options = {};
  let cursor = mode.next;
  while (cursor < buf.length) {
    const key = cstring(buf, cursor);
    if (!key || !key.text) break;
    const value = cstring(buf, key.next);
    if (!value) return null;
    options[key.text.toLowerCase()] = value.text;
    cursor = value.next;
  }
  return { filename: file.text, mode: mode.text.toLowerCase(), options };
}

function parsePacket(buf) {
  if (!Buffer.isBuffer(buf) || buf.length < 4) return null;
  const op = buf.readUInt16BE(0);
  if (op === OP_RRQ || op === OP_WRQ) {
    const request = parseRequest(buf);
    if (!request) return null;
    return { op, ...request };
  }
  if (op === OP_DATA) {
    return { op, block: buf.readUInt16BE(2), data: Buffer.from(buf.subarray(4)) };
  }
  if (op === OP_ACK || op === OP_OACK) {
    if (op === OP_ACK) return { op, block: buf.readUInt16BE(2) };
    const request = parseRequest(Buffer.concat([Buffer.from([0, 0]), buf.subarray(2)]));
    return { op, options: request ? request.options : {} };
  }
  if (op === OP_ERROR) {
    const message = cstring(buf, 4);
    return { op, code: buf.readUInt16BE(2), message: message ? message.text : '' };
  }
  return null;
}

function ackPacket(block) {
  const buf = Buffer.alloc(4);
  buf.writeUInt16BE(OP_ACK, 0);
  buf.writeUInt16BE(block & 0xffff, 2);
  return buf;
}

function dataPacket(block, chunk) {
  const buf = Buffer.alloc(4 + chunk.length);
  buf.writeUInt16BE(OP_DATA, 0);
  buf.writeUInt16BE(block & 0xffff, 2);
  chunk.copy(buf, 4);
  return buf;
}

function errorPacket(code, message) {
  const text = Buffer.from(`${message}\0`, 'ascii');
  const buf = Buffer.alloc(4 + text.length);
  buf.writeUInt16BE(OP_ERROR, 0);
  buf.writeUInt16BE(code, 2);
  text.copy(buf, 4);
  return buf;
}

function rrqPacket(filename, mode = 'octet') {
  return Buffer.concat([
    Buffer.from([0, OP_RRQ]),
    Buffer.from(`${filename}\0${mode}\0`, 'ascii'),
  ]);
}

function wrqPacket(filename, mode = 'octet') {
  return Buffer.concat([
    Buffer.from([0, OP_WRQ]),
    Buffer.from(`${filename}\0${mode}\0`, 'ascii'),
  ]);
}

function oackPacket(options) {
  const parts = [Buffer.from([0, OP_OACK])];
  for (const [key, value] of Object.entries(options)) {
    parts.push(Buffer.from(`${key}\0${value}\0`, 'ascii'));
  }
  return Buffer.concat(parts);
}

/**
 * Ścieżka Grentona: `a:\NAZWA` albo `m:\NAZWA`. Wielkość liter nazwy nie ma znaczenia.
 * @returns {{volume: 'a'|'m', name: string}|null}
 */
function parseVolumePath(filename) {
  const match = /^([am]):\\([^\\]+)$/i.exec(filename);
  if (!match) return null;
  const name = match[2];
  if (!/^[A-Za-z0-9._-]+$/.test(name)) return null;
  return { volume: match[1].toLowerCase(), name: name.toUpperCase() };
}

// Końce linii w zapisanym pliku – F-19 (LF w kopiach OM, CRLF w odczytach z CLU), P-08.
function countCrlf(data) {
  let count = 0;
  for (let i = 1; i < data.length; i += 1) if (data[i] === 0x0a && data[i - 1] === 0x0d) count += 1;
  return count;
}

function countLoneLf(data) {
  let count = 0;
  for (let i = 0; i < data.length; i += 1) if (data[i] === 0x0a && (i === 0 || data[i - 1] !== 0x0d)) count += 1;
  return count;
}

function blockSizeOf(options) {
  if (!options || options.blksize === undefined) return TFTP_BLOCK;
  const size = Number(options.blksize);
  if (!Number.isInteger(size) || size < 8 || size > 1024) return null;
  return size;
}

const OP_NAMES = { [OP_RRQ]: 'RRQ', [OP_WRQ]: 'WRQ', [OP_DATA]: 'DATA', [OP_ACK]: 'ACK', [OP_ERROR]: 'ERROR', [OP_OACK]: 'OACK' };

function describeOptions(options) {
  const entries = Object.entries(options || {});
  return entries.length ? entries.map(([key, value]) => `${key}=${value}`).join(',') : 'brak';
}

/**
 * Serwer jednego transferu naraz. `files.read/write` decydują o treści woluminów.
 * `files.log(zdarzenie, opis)` (opcjonalne) dostaje przebieg transferów – pomiar P-08:
 * tryb, opcje, rozmiar bloku, kolejność plików, powtórzenia i błędy.
 * @param {{read: Function, write: Function, active: () => boolean, log?: Function}} files
 */
function createTftpServer(files) {
  let transfer = null;
  const log = files.log || (() => {});

  function where() {
    return transfer ? `${transfer.path.volume}:\\${transfer.path.name}` : '';
  }

  function fail(code, message) {
    log('błąd', `wysłany ERROR ${code} ${message}${transfer ? ` (${where()})` : ''}`);
    transfer = null;
    return [errorPacket(code, message)];
  }

  function begin(packet, writing) {
    if (!files.active()) return [];
    log(writing ? 'WRQ' : 'RRQ', `${packet.filename} tryb ${packet.mode} opcje ${describeOptions(packet.options)}`
      + (transfer ? `; przerywa ${transfer.writing ? 'zapis' : 'odczyt'} ${where()}` : ''));
    transfer = null;
    const mode = packet.mode;
    if (mode !== 'octet' && mode !== 'netascii') return fail(ERR_ILLEGAL, 'Illegal mode');
    const path = parseVolumePath(packet.filename);
    if (!path) return fail(ERR_NOT_FOUND, 'File not found');
    const blockSize = blockSizeOf(packet.options);
    if (blockSize === null) return fail(ERR_ILLEGAL, 'Illegal blksize');
    const negotiated = packet.options && packet.options.blksize !== undefined;
    transfer = {
      writing,
      path,
      blockSize,
      block: writing ? 0 : 1,
      buffer: writing ? [] : null,
      size: 0,
      file: null,
      offset: 0,
      last: null,
      done: false,
    };
    if (!writing) {
      const found = files.read(path.volume, path.name);
      if (!found) return fail(ERR_NOT_FOUND, 'File not found');
      if (found.error) return fail(found.error, found.message);
      transfer.file = found.data;
      transfer.started = Date.now();
    }
    if (writing) transfer.started = Date.now();
    if (negotiated) {
      log('OACK', `blksize=${blockSize}`);
      transfer.block = 0;
      transfer.last = oackPacket({ blksize: String(blockSize) });
      return [transfer.last];
    }
    if (writing) {
      transfer.last = ackPacket(0);
      return [transfer.last];
    }
    return sendData();
  }

  function sendData() {
    const chunk = transfer.file.subarray(transfer.offset, transfer.offset + transfer.blockSize);
    transfer.offset += chunk.length;
    transfer.last = dataPacket(transfer.block, chunk);
    transfer.done = chunk.length < transfer.blockSize;
    return [transfer.last];
  }

  function onPacket(buf) {
    const packet = parsePacket(buf);
    if (!packet) return fail(ERR_ILLEGAL, 'Illegal packet');
    if (packet.op === OP_RRQ) return begin(packet, false);
    if (packet.op === OP_WRQ) return begin(packet, true);
    if (!transfer) {
      log('pominięte', `${OP_NAMES[packet.op] || packet.op} bez transferu`);
      return [];
    }
    if (packet.op === OP_ERROR) {
      log('przerwane', `klient wysłał ERROR ${packet.code} ${packet.message} (${where()})`);
      transfer = null;
      return [];
    }
    if (packet.op === OP_ACK) {
      if (packet.block !== (transfer.block & 0xffff)) {
        log('powtórka', `ACK ${packet.block}, oczekiwany ${transfer.block & 0xffff} (${where()})`);
        return transfer.last ? [transfer.last] : [];
      }
      if (transfer.writing) return [];
      if (transfer.done) {
        log('odczytany', `${where()} ${transfer.file.length} B, bloki ${transfer.block} × ${transfer.blockSize} B, `
          + `${Date.now() - transfer.started} ms`);
        transfer = null;
        return [];
      }
      transfer.block += 1;
      return sendData();
    }
    if (packet.op === OP_DATA && transfer.writing) {
      if (packet.block !== ((transfer.block + 1) & 0xffff)) {
        log('powtórka', `DATA ${packet.block}, oczekiwany ${(transfer.block + 1) & 0xffff} (${where()})`);
        return transfer.last ? [transfer.last] : [];
      }
      const next = transfer.size + packet.data.length;
      if (next > FILE_MAX_BYTES) return fail(ERR_DISK_FULL, 'Disk full');
      transfer.buffer.push(packet.data);
      transfer.size = next;
      transfer.block = packet.block;
      const finished = packet.data.length < transfer.blockSize;
      if (finished) {
        const data = Buffer.concat(transfer.buffer);
        const path = transfer.path;
        log('zapisany', `${where()} ${data.length} B, bloki ${packet.block} × ${transfer.blockSize} B, `
          + `${Date.now() - transfer.started} ms, CRLF ${countCrlf(data)}, samotne LF ${countLoneLf(data)}`);
        const stored = files.write(path.volume, path.name, data);
        transfer = null;
        if (stored && stored.error) {
          log('błąd', `wysłany ERROR ${stored.error} ${stored.message} (${path.volume}:\\${path.name})`);
          return [errorPacket(stored.error, stored.message)];
        }
      }
      transfer = finished ? null : transfer;
      const ack = ackPacket(packet.block);
      if (transfer) transfer.last = ack;
      return [ack];
    }
    return fail(ERR_ILLEGAL, 'Illegal packet');
  }

  return { onPacket };
}

/**
 * Klient synchroniczny: `exchange(pakiet)` zwraca jeden pakiet odpowiedzi albo null.
 */
async function putFile(exchange, filename, data, blockSize = TFTP_BLOCK) {
  let reply = await exchange(wrqPacket(filename));
  let packet = reply && parsePacket(reply);
  if (!packet || packet.op !== OP_ACK || packet.block !== 0) {
    throw tftpError(packet, 'brak ACK 0 po WRQ');
  }
  let offset = 0;
  let block = 1;
  while (true) {
    const chunk = data.subarray(offset, offset + blockSize);
    reply = await exchange(dataPacket(block, chunk));
    packet = reply && parsePacket(reply);
    if (!packet || packet.op !== OP_ACK || packet.block !== (block & 0xffff)) {
      throw tftpError(packet, `brak ACK ${block}`);
    }
    offset += chunk.length;
    if (chunk.length < blockSize) return;
    block = (block + 1) & 0xffff;
  }
}

async function getFile(exchange, filename, blockSize = TFTP_BLOCK) {
  let reply = await exchange(rrqPacket(filename));
  const parts = [];
  let block = 1;
  while (true) {
    const packet = reply && parsePacket(reply);
    if (!packet || packet.op !== OP_DATA || packet.block !== (block & 0xffff)) {
      throw tftpError(packet, `brak DATA ${block}`);
    }
    parts.push(packet.data);
    const last = packet.data.length < blockSize;
    // Ostatni ACK zamyka odczyt. Serwer na niego nie odpowiada (RFC 1350);
    // czekanie pełnym limitem dodawało 15 s po każdym pliku (USER.LUA 33,8 s → CONFIG.TXT 48,8 s).
    if (last) {
      await exchange(ackPacket(block), 0);
      return Buffer.concat(parts);
    }
    reply = await exchange(ackPacket(block));
    block = (block + 1) & 0xffff;
  }
}

function tftpError(packet, fallback) {
  if (packet && packet.op === OP_ERROR) {
    const error = new Error(`TFTP ${packet.code}: ${packet.message}`);
    error.code = packet.code;
    return error;
  }
  return new Error(packet ? fallback : 'brak odpowiedzi TFTP');
}

module.exports = {
  ERR_ACCESS,
  ERR_DISK_FULL,
  ERR_ILLEGAL,
  ERR_NOT_FOUND,
  ackPacket,
  createTftpServer,
  dataPacket,
  errorPacket,
  getFile,
  parsePacket,
  parseVolumePath,
  putFile,
  rrqPacket,
  wrqPacket,
};
