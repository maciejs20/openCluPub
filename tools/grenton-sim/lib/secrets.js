'use strict';

// Stałe fabryczne Grentona w src/app/grenton_secrets.h (docs/grenton.md, D-12, F-07).
// Plik jest w repozytorium (decyzja operatora 2026-10-13); tutaj tylko odczyt i zapis bloku generowanego przez
// extract-constants. Wartości nigdy nie są wypisywane – na zewnątrz wychodzą tylko skróty.

const crypto = require('node:crypto');
const fs = require('node:fs');
const path = require('node:path');

const KEY_BYTES = 16;
const BLOCK_BEGIN = '// >>> grenton-factory (generowane: tools/grenton-sim/extract-constants.js)';
const BLOCK_END = '// <<< grenton-factory';

// pole w OM -> makro w secrets.h; rola: DISCOVERY_TFBUS_WIFI.md 3.2
const FACTORY_FIELDS = Object.freeze([
  { field: 'cP', name: 'key', macro: 'SECRET_GRENTON_FACTORY_KEY', role: 'klucz AES discovery (aes_key_Grenton)' },
  { field: 'cQ', name: 'iv', macro: 'SECRET_GRENTON_FACTORY_IV', role: 'IV AES discovery (aes_iv_Grenton)' },
  { field: 'cR', name: 'mix', macro: 'SECRET_GRENTON_FACTORY_MIX', role: 'baza klucza prywatnego (key_init, mix z Secret Key)' },
]);

// src/app/grenton_secrets.h since 2026-10-13 (in the repository, operator decision); secrets.h keeps Wi-Fi only.
const DEFAULT_SECRETS_PATH = path.join(__dirname, '..', '..', '..', 'src', 'app', 'grenton_secrets.h');

/** Skrót do porównań (12 znaków SHA-256) – bezpieczny do wypisania. */
function fingerprint(buf) {
  return crypto.createHash('sha256').update(buf).digest('hex').slice(0, 12);
}

// Parses the 16 hex byte literals of one macro body; a body wrapped with backslash line continuations is accepted.
function parseByteList(text, macro) {
  const bytes = text.replace(/\\\r?\n/g, ' ').split(',').map((s) => s.trim()).filter(Boolean).map((s) => {
    if (!/^0x[0-9a-fA-F]{1,2}$/.test(s)) throw new Error(`${macro}: invalid byte literal`);
    return parseInt(s, 16);
  });
  if (bytes.length !== KEY_BYTES) throw new Error(`${macro}: expected ${KEY_BYTES} bytes, got ${bytes.length}`);
  return Buffer.from(bytes);
}

/**
 * Odczyt stałych fabrycznych.
 * @param {string} [file] ścieżka secrets.h
 * @returns {{key: Buffer, iv: Buffer, mix: Buffer}}
 */
function readFactoryConstants(file = DEFAULT_SECRETS_PATH) {
  if (!fs.existsSync(file)) {
    throw new Error(`${file} does not exist - run extract-constants first (docs/grenton.md D-12)`);
  }
  const text = fs.readFileSync(file, 'utf8');
  const result = {};
  for (const f of FACTORY_FIELDS) {
    const m = text.match(new RegExp(`^\\s*#define\\s+${f.macro}\\s+\\{([^}]*)\\}`, 'm'));
    if (!m) throw new Error(`${f.macro} missing in ${file} - run extract-constants`);
    result[f.name] = parseByteList(m[1], f.macro);
  }
  return result;
}

// C array initialiser of `buf`, wrapped after 8 bytes with a line continuation so the define stays within the
// 120-column limit (Z-933); `nl` is the line ending of the target file.
function cArray(buf, nl) {
  const hex = [...buf].map((v) => `0x${v.toString(16).padStart(2, '0')}`);
  return `{${hex.slice(0, 8).join(', ')}, \\${nl}    ${hex.slice(8).join(', ')}}`;
}

/**
 * Zapis (albo podmiana) bloku stałych w secrets.h – atomowo, przez plik tymczasowy.
 * @param {string} file
 * @param {{key: Buffer, iv: Buffer, mix: Buffer}} values
 * @param {string} sourceName nazwa jara OM (do komentarza)
 */
function writeFactoryBlock(file, values, sourceName) {
  const original = fs.readFileSync(file, 'utf8');
  const nl = original.includes('\r\n') ? '\r\n' : '\n';
  const lines = [
    BLOCK_BEGIN,
    `// Source: ${sourceName}, class com.grenton.om.m. Never copy into code, docs or logs.`,
  ];
  for (const f of FACTORY_FIELDS) {
    const v = values[f.name];
    if (!Buffer.isBuffer(v) || v.length !== KEY_BYTES) throw new Error(`${f.field}: expected ${KEY_BYTES} bytes`);
    lines.push(`// ${f.field}: ${f.role}`);
    lines.push(`#define ${f.macro} ${cArray(v, nl)}`);
  }
  lines.push(BLOCK_END);
  const block = lines.join(nl);

  const begin = original.indexOf(BLOCK_BEGIN);
  const end = original.indexOf(BLOCK_END);
  let updated;
  if (begin >= 0 && end > begin) {
    updated = original.slice(0, begin) + block + original.slice(end + BLOCK_END.length);
  } else {
    if (FACTORY_FIELDS.some((f) => original.includes(f.macro))) {
      throw new Error('secrets.h defines Grenton macros outside the generated block');
    }
    updated = original.replace(/\s*$/, '') + nl + nl + block + nl;
  }
  const tmp = `${file}.tmp`;
  fs.writeFileSync(tmp, updated);
  fs.renameSync(tmp, file);
}

module.exports = {
  DEFAULT_SECRETS_PATH,
  FACTORY_FIELDS,
  KEY_BYTES,
  fingerprint,
  readFactoryConstants,
  writeFactoryBlock,
};
