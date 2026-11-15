'use strict';

// Wektory testowe na kluczach syntetycznych (etap 1). Stałe fabryczne Grentona tu nie wchodzą –
// test natywny firmware ma porównywać algorytm, a nie przenosić sekret z OM.

const fs = require('node:fs');
const path = require('node:path');

const { mangle, mix } = require('./crypto');
const { encrypt } = require('./crypto');
const { buildDiscoveryRequest, buildSetKeyPlain } = require('./frames');

function hex(buf) {
  return Buffer.from(buf).toString('hex');
}

function buildVectors() {
  const base = Buffer.alloc(16, 0x11);
  const secret = Buffer.from('ABCDEFGH', 'ascii');
  const mangledInput = Buffer.from('ff05', 'hex');
  const key = Buffer.from('00112233445566778899aabbccddeeff', 'hex');
  const iv = Buffer.from('ffeeddccbbaa99887766554433221100', 'hex');
  const plain = Buffer.from('abc', 'ascii');
  const projectKey = Buffer.from('11223344556677889900aabbccddeeff', 'hex');
  const projectIv = Buffer.from('0102030405060708090a0b0c0d0e0f10', 'hex');
  const rand = Buffer.alloc(30, 0x5a);
  const discovery = buildDiscoveryRequest({
    projectKey,
    projectIv,
    rand,
    omIp: '10.0.0.2',
  });
  const setKey = buildSetKeyPlain({
    random32: Buffer.alloc(32, 0x44),
    projectIv,
    projectKey,
  });
  return {
    note: 'Klucze syntetyczne. To nie są stałe fabryczne Grentona.',
    mix: { base: hex(base), secret: 'ABCDEFGH', out: hex(mix(base, secret)) },
    mangle: { input: hex(mangledInput), output: hex(mangle(mangledInput)) },
    pkcs7: { key: hex(key), iv: hex(iv), plain: hex(plain), cipher: hex(encrypt(key, iv, plain)) },
    discoveryPlain: { rand: hex(rand), projectKey: hex(projectKey), projectIv: hex(projectIv), omIp: '10.0.0.2', plain: hex(discovery) },
    setKeyPlain: hex(setKey),
  };
}

function writeVectors(dir) {
  fs.mkdirSync(dir, { recursive: true });
  const file = path.join(dir, 'vectors.json');
  fs.writeFileSync(file, `${JSON.stringify(buildVectors(), null, 2)}\n`);
  return file;
}

module.exports = { buildVectors, writeVectors };
