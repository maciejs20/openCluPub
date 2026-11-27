// Tests of the signal text of web/js/status.js (fmtDbm): every Wi-Fi signal on the page reads „−50 dBm” with the
// minus sign and a non-breaking space before the unit.
// Run from the project root: node --test test/web/numbers/numbers_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// fmtDbm of the page script.
function dbm(rssi) {
  return loadPage(['status']).fmtDbm(rssi);
}

test('a negative signal gets the minus sign and a non-breaking space', () => {
  assert.strictEqual(dbm(-50), '−50 dBm');
});

test('zero and a positive value keep their digits', () => {
  assert.strictEqual(dbm(0), '0 dBm');
  assert.strictEqual(dbm(3), '3 dBm');
});

test('the header pill of a station uses the same text', () => {
  const ctx = loadPage(['status'], { signalBars: () => 4, configLoaded: null });
  assert.deepStrictEqual([...ctx.netPill({ mode: 'sta', rssi: -67 })], ['ok', 'Wi-Fi −67 dBm']);
});
