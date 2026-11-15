'use strict';

// Stałe fabryczne z jara OM: klasa com.grenton.om.m, pola cP/cQ/cR (byte[16]).
// Wartości wypisywane są wyłącznie jako skróty SHA-256 (porównanie po aktualizacji OM).

const fs = require('node:fs');
const path = require('node:path');

const { parseClass, extractStaticByteArrays } = require('./java-class');
const { DEFAULT_SECRETS_PATH, FACTORY_FIELDS, KEY_BYTES, fingerprint, writeFactoryBlock } = require('./secrets');
const { readEntry } = require('./zip');

const CLASS_ENTRY = 'com/grenton/om/m.class';
const CLASS_OWNER = 'com/grenton/om/m';

/**
 * @param {string} jarPath
 * @returns {{key: Buffer, iv: Buffer, mix: Buffer}}
 */
function readFactoryConstantsFromJar(jarPath) {
  const classInfo = parseClass(readEntry(fs.readFileSync(jarPath), CLASS_ENTRY));
  const arrays = extractStaticByteArrays(classInfo, CLASS_OWNER, FACTORY_FIELDS.map((f) => f.field));
  const values = {};
  for (const f of FACTORY_FIELDS) {
    const v = arrays.get(f.field);
    if (!v || v.length !== KEY_BYTES) throw new Error(`${f.field}: expected ${KEY_BYTES} bytes in ${CLASS_ENTRY}`);
    values[f.name] = v;
  }
  return values;
}

/**
 * Polecenie CLI. Zwraca kod wyjścia.
 * @param {string[]} args [jar, secrets.h?]
 */
function runExtractConstants(args, out, err) {
  const [jarPath, secretsArg] = args;
  if (!jarPath || jarPath === '--help') {
    err.write('Użycie: extract-constants <OM>/plugins/com.grenton.om_<wersja>.jar [src/app/grenton_secrets.h]\n');
    return 2;
  }
  const secretsPath = secretsArg || DEFAULT_SECRETS_PATH;
  try {
    if (!fs.existsSync(secretsPath)) {
      throw new Error(`${secretsPath} does not exist - copy grenton_secrets.h.example first`);
    }
    const values = readFactoryConstantsFromJar(jarPath);
    for (const f of FACTORY_FIELDS) {
      out.write(`${f.macro}: ${values[f.name].length} B, sha256 ${fingerprint(values[f.name])}…\n`);
    }
    writeFactoryBlock(secretsPath, values, path.basename(jarPath));
    out.write(`zapisano w ${secretsPath}\n`);
    return 0;
  } catch (e) {
    err.write(`błąd: ${e.message}\n`);
    return 1;
  }
}

module.exports = { readFactoryConstantsFromJar, runExtractConstants };
