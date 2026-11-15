'use strict';

// Dziennik ramek i transferów TFTP device-sim (D-19) – materiał do pomiarów P-xx.
// Każdy wpis idzie od razu do `sink` (w CLI: stdout), więc nic nie ginie przy przerwaniu procesu.
// Wpis ma czas z dokładnością do ms (odstępy: P-03, P-07, P-11) i treść ramki po odszyfrowaniu
// (postać ramki: P-04, P-06), bo pomiar dotyczy właśnie bajtów, które przysłał OM.
// Klucze, IV i proof nie trafiają do dziennika – zastępuje je opis długości (describePlain).

const MAX_TEXT = 2000;
const KEEP_ENTRIES = 1000;

// Bajty spoza ASCII drukowalnego jako sekwencje – \r\n i zera na końcu ramki są częścią pomiaru.
function escapeBytes(buf) {
  let out = '';
  for (const byte of buf) {
    if (byte === 0x5c) out += '\\\\';
    else if (byte === 0x0d) out += '\\r';
    else if (byte === 0x0a) out += '\\n';
    else if (byte >= 0x20 && byte <= 0x7e) out += String.fromCharCode(byte);
    else out += `\\x${byte.toString(16).padStart(2, '0')}`;
  }
  return out;
}

function limit(text) {
  if (text.length <= MAX_TEXT) return text;
  return `${text.slice(0, MAX_TEXT)}…(+${text.length - MAX_TEXT} znaków)`;
}

/**
 * Treść ramki do dziennika. Ramki z układem 32 B : 16 B : tekst (discovery, set_key, odpowiedź
 * discovery – F-12) mają w części binarnej losowe dane albo proof i IV, a set_key dodatkowo
 * klucz projektu po nazwie typu – te pola zastępuje opis.
 * @param {Buffer} plain odszyfrowana ramka
 * @param {{type: string, offset: number}|null} frame wynik identifyFrame
 */
function describePlain(plain, frame) {
  if (!frame || frame.offset !== 50) return limit(escapeBytes(plain));
  let text = '<32 B>:<IV 16 B>:';
  const tail = plain.subarray(50);
  const keyPrefix = Buffer.from('req_set_key:');
  if (tail.subarray(0, keyPrefix.length).equals(keyPrefix)) {
    const keyEnd = Math.min(tail.length, keyPrefix.length + 16);
    text += `req_set_key:<klucz ${keyEnd - keyPrefix.length} B>`;
    text += escapeBytes(tail.subarray(keyEnd));
  } else {
    text += escapeBytes(tail);
  }
  return limit(text);
}

function timeOfDay(ms) {
  const d = new Date(ms);
  const pad = (value, size = 2) => String(value).padStart(size, '0');
  return `${pad(d.getHours())}:${pad(d.getMinutes())}:${pad(d.getSeconds())}.${pad(d.getMilliseconds(), 3)}`;
}

function formatEntry(entry) {
  const parts = [timeOfDay(entry.t), `+${entry.dt}ms`, entry.dir, entry.peer, entry.type];
  if (entry.frame) parts.push(`[${entry.frame}]`);
  if (entry.note) parts.push(entry.note);
  return parts.join(' ');
}

/**
 * @param {{now?: () => number, sink?: (line: string, entry: object) => void}} [options]
 */
function createJournal(options = {}) {
  const now = options.now || Date.now;
  const sink = options.sink || null;
  const entries = [];
  let previous = null;
  return {
    add(entry) {
      const t = now();
      const record = {
        t,
        dt: previous === null ? 0 : t - previous,
        dir: entry.dir,
        peer: entry.peer,
        type: entry.type,
        frame: entry.frame || '',
        note: limit(String(entry.note || '')),
      };
      previous = t;
      entries.push(record);
      if (entries.length > KEEP_ENTRIES) entries.shift();
      if (sink) sink(formatEntry(record), record);
    },
    entries() {
      return entries.map((entry) => ({ ...entry }));
    },
    text() {
      return entries.map(formatEntry).join('\n');
    },
  };
}

module.exports = { createJournal, describePlain, escapeBytes, formatEntry };
