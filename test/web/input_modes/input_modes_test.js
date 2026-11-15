// Convention test (R04-19) of web/index.html: IPv4 address fields and the signed temperature field do not ask for
// the decimal keyboard, which lacks a dot (Polish region) or a minus on iPhones.
// Run from the project root: node --test test/web/input_modes/input_modes_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');

const kHtml = fs.readFileSync('web/index.html', 'utf8');
const kFields = ['f-ip-addr', 'f-ip-mask', 'f-ip-gw', 'f-ip-dns1', 'f-ip-dns2', 'f-tfbus-temp'];

// The opening tag of input `id` (attributes may span lines).
function tag(id) {
  const at = kHtml.indexOf(`<input id="${id}"`);
  assert.notStrictEqual(at, -1, id);
  return kHtml.slice(at, kHtml.indexOf('>', at) + 1);
}

test('no IPv4 or signed field uses the decimal keyboard', () => {
  assert.deepStrictEqual(kFields.filter(id => tag(id).includes('inputmode="decimal"')), []);
});

test('IPv4 fields take text without corrections', () => {
  for (const id of kFields.slice(0, 5)) {
    const t = tag(id);
    for (const a of ['inputmode="text"', 'autocapitalize="off"', 'autocorrect="off"', 'spellcheck="false"']) {
      assert.ok(t.includes(a), `${id} ${a}`);
    }
  }
});

test('the temperature field takes text', () => {
  assert.ok(tag('f-tfbus-temp').includes('inputmode="text"'));
});
