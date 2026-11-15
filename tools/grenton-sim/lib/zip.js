'use strict';

// Odczyt archiwów ZIP (jar OM, projekt .omp) bez zależności zewnętrznych.
// Obsługiwane są wyłącznie metody 0 (stored) i 8 (deflate) – innych OM nie używa;
// nieznana metoda kończy się błędem zamiast zgadywania treści.

const zlib = require('node:zlib');

const EOCD_SIGNATURE = 0x06054b50;
const CENTRAL_SIGNATURE = 0x02014b50;
const LOCAL_SIGNATURE = 0x04034b50;
const EOCD_MIN_SIZE = 22;
const MAX_COMMENT = 0xffff;

function findEndOfCentralDirectory(zip) {
  const stop = Math.max(0, zip.length - EOCD_MIN_SIZE - MAX_COMMENT);
  for (let i = zip.length - EOCD_MIN_SIZE; i >= stop; i--) {
    if (zip.readUInt32LE(i) === EOCD_SIGNATURE) return i;
  }
  throw new Error('not a ZIP archive (no end of central directory)');
}

/**
 * Lista wpisów archiwum.
 * @param {Buffer} zip
 * @returns {{name: string, method: number, compressedSize: number, size: number, localOffset: number}[]}
 */
function listEntries(zip) {
  const eocd = findEndOfCentralDirectory(zip);
  const count = zip.readUInt16LE(eocd + 10);
  let p = zip.readUInt32LE(eocd + 16);
  const entries = [];
  for (let n = 0; n < count; n++) {
    if (zip.readUInt32LE(p) !== CENTRAL_SIGNATURE) throw new Error('corrupted ZIP central directory');
    const nameLength = zip.readUInt16LE(p + 28);
    const extraLength = zip.readUInt16LE(p + 30);
    const commentLength = zip.readUInt16LE(p + 32);
    entries.push({
      name: zip.toString('utf8', p + 46, p + 46 + nameLength),
      method: zip.readUInt16LE(p + 10),
      compressedSize: zip.readUInt32LE(p + 20),
      size: zip.readUInt32LE(p + 24),
      localOffset: zip.readUInt32LE(p + 42),
    });
    p += 46 + nameLength + extraLength + commentLength;
  }
  return entries;
}

/**
 * Treść wpisu (po rozpakowaniu).
 * @param {Buffer} zip
 * @param {string|object} entryOrName nazwa wpisu albo element z listEntries()
 */
function readEntry(zip, entryOrName) {
  const entry = typeof entryOrName === 'string'
    ? listEntries(zip).find((e) => e.name === entryOrName)
    : entryOrName;
  if (!entry) throw new Error(`${entryOrName} not found in ZIP archive`);
  const local = entry.localOffset;
  if (zip.readUInt32LE(local) !== LOCAL_SIGNATURE) throw new Error(`corrupted local header of ${entry.name}`);
  const dataStart = local + 30 + zip.readUInt16LE(local + 26) + zip.readUInt16LE(local + 28);
  const data = zip.subarray(dataStart, dataStart + entry.compressedSize);
  let content;
  if (entry.method === 0) content = Buffer.from(data);
  else if (entry.method === 8) content = zlib.inflateRawSync(data);
  else throw new Error(`unsupported ZIP method ${entry.method} for ${entry.name}`);
  if (content.length !== entry.size) throw new Error(`size mismatch for ${entry.name}`);
  return content;
}

function crc32(buf) {
  let crc = 0xffffffff;
  for (let i = 0; i < buf.length; i++) {
    crc ^= buf[i];
    for (let bit = 0; bit < 8; bit++) {
      const mask = -(crc & 1);
      crc = (crc >>> 1) ^ (0xedb88320 & mask);
    }
  }
  return (crc ^ 0xffffffff) >>> 0;
}

/**
 * Archiwum ZIP, metoda stored. Do testów i do składania małych fikstur – OM-a nie zapisujemy.
 * @param {{name: string, data: Buffer|string}[]} entries
 */
function writeZip(entries) {
  const parts = [];
  const centrals = [];
  let offset = 0;
  for (const entry of entries) {
    const name = Buffer.from(entry.name, 'utf8');
    const data = Buffer.isBuffer(entry.data) ? entry.data : Buffer.from(entry.data);
    const crc = crc32(data);
    const local = Buffer.alloc(30 + name.length);
    local.writeUInt32LE(LOCAL_SIGNATURE, 0);
    local.writeUInt16LE(20, 4);
    local.writeUInt16LE(0, 8);
    local.writeUInt32LE(crc, 14);
    local.writeUInt32LE(data.length, 18);
    local.writeUInt32LE(data.length, 22);
    local.writeUInt16LE(name.length, 26);
    name.copy(local, 30);
    parts.push(local, data);

    const central = Buffer.alloc(46 + name.length);
    central.writeUInt32LE(CENTRAL_SIGNATURE, 0);
    central.writeUInt16LE(20, 4);
    central.writeUInt16LE(20, 6);
    central.writeUInt32LE(crc, 16);
    central.writeUInt32LE(data.length, 20);
    central.writeUInt32LE(data.length, 24);
    central.writeUInt16LE(name.length, 28);
    central.writeUInt32LE(offset, 42);
    name.copy(central, 46);
    centrals.push(central);
    offset += local.length + data.length;
  }
  const centralDir = Buffer.concat(centrals);
  const eocd = Buffer.alloc(EOCD_MIN_SIZE);
  eocd.writeUInt32LE(EOCD_SIGNATURE, 0);
  eocd.writeUInt16LE(entries.length, 8);
  eocd.writeUInt16LE(entries.length, 10);
  eocd.writeUInt32LE(centralDir.length, 12);
  eocd.writeUInt32LE(offset, 16);
  return Buffer.concat([...parts, centralDir, eocd]);
}

module.exports = { listEntries, readEntry, writeZip };
