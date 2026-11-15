'use strict';

// Klucz projektu z archiwum OM (.omp / .zip), tak jak cluBridge czyta keyBytes/ivBytes.
// Wartości nie są wypisywane. Wpisy diagnostics pomijamy – to odczyty urządzeń, nie klucz bieżącego projektu.

const fs = require('node:fs');

const { listEntries, readEntry } = require('./zip');

function priority(name) {
  const base = name.replace(/\\/g, '/').split('/').pop().toLowerCase();
  if (base === '.project' || base === 'project.xml') return 100;
  if (base.includes('properties')) return 80;
  if (base === 'system.xml') return 60;
  return 10;
}

function decodeKey(text, label) {
  const bytes = Buffer.from(text.trim(), 'base64');
  if (bytes.length !== 16) throw new Error(`${label} nie ma 16 bajtów`);
  return bytes;
}

function keysFromText(text) {
  const key = text.match(/<keyBytes[^>]*>([^<]+)</) || text.match(/"keyBytes"\s*:\s*"([A-Za-z0-9+/=]+)"/);
  const iv = text.match(/<ivBytes[^>]*>([^<]+)</) || text.match(/"ivBytes"\s*:\s*"([A-Za-z0-9+/=]+)"/);
  if (!key || !iv) return null;
  return { key: decodeKey(key[1], 'keyBytes'), iv: decodeKey(iv[1], 'ivBytes') };
}

function readProjectKeyFromBuffer(zip) {
  const ranked = listEntries(zip)
    .filter((entry) => /\.(xml|json|properties)$/i.test(entry.name) || entry.name.endsWith('/.project') || entry.name === '.project')
    .filter((entry) => !/diagnostics/i.test(entry.name))
    .sort((left, right) => priority(right.name) - priority(left.name) || left.name.localeCompare(right.name));
  for (const entry of ranked) {
    const found = keysFromText(readEntry(zip, entry).toString('utf8'));
    if (found) return found;
  }
  throw new Error('brak klucza projektu (keyBytes/ivBytes) w archiwum');
}

function readProjectKey(file) {
  return readProjectKeyFromBuffer(fs.readFileSync(file));
}

module.exports = { keysFromText, readProjectKey, readProjectKeyFromBuffer };
