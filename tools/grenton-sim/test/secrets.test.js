'use strict';

// Tests of lib/secrets.js (factory-constant block of src/app/grenton_secrets.h, Z-933).
// Run: cd tools/grenton-sim && npm test

const test = require('node:test');
const assert = require('node:assert');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { readFactoryConstants, writeFactoryBlock } = require('../lib/secrets');

// Writes a block of known bytes into a fresh temp header and returns its path and the values.
function writeSample() {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'secrets-test-'));
  const file = path.join(dir, 'grenton_secrets.h');
  fs.writeFileSync(file, '#pragma once\n');
  const values = {
    key: Buffer.from([...Array(16).keys()]),
    iv: Buffer.from([...Array(16).keys()].map((i) => 255 - i)),
    mix: Buffer.alloc(16, 0xab),
  };
  writeFactoryBlock(file, values, 'sample.jar');
  return { dir, file, values };
}

test('written block reads back the same bytes', () => {
  const { dir, file, values } = writeSample();
  assert.deepStrictEqual(readFactoryConstants(file), values);
  fs.rmSync(dir, { recursive: true });
});

test('written block keeps every line within 120 columns', () => {
  const { dir, file } = writeSample();
  const long = fs.readFileSync(file, 'utf8').split('\n').filter((l) => l.length > 120);
  assert.deepStrictEqual(long, []);
  fs.rmSync(dir, { recursive: true });
});

test('a one-line define is still read', () => {
  const { dir, file, values } = writeSample();
  const text = fs.readFileSync(file, 'utf8').replace(/ \\\n {4}/g, ' ');
  fs.writeFileSync(file, text);
  assert.deepStrictEqual(readFactoryConstants(file), values);
  fs.rmSync(dir, { recursive: true });
});
