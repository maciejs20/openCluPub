// Tests of board page limits read from the firmware: the expander cap of web/js/board.js (expMax, from
// buses.max.expanders of GET /api/board/pins) and the calibration ranges and texts of web/js/onewire.js
// (owCalCheck, from a_min..b_max of the API).  Run from the project root:
// node --test test/web/page_limits/page_limits_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

test('expander cap follows buses.max.expanders', () => {
  const ctx = loadPage(['board']);
  ctx.boardView.data = { buses: { max: { expanders: 1 } } };
  assert.strictEqual(ctx.expMax(), 1);
  ctx.boardView.data = { buses: { max: { expanders: 8 } } };
  assert.strictEqual(ctx.expMax(), 8);
});

test('expander cap is 0 before the pins answer is loaded', () => {
  const ctx = loadPage(['board']);
  ctx.boardView.data = null;
  assert.strictEqual(ctx.expMax(), 0);
});

test('calibration check uses the API ranges and writes them with a decimal comma', () => {
  const ctx = loadPage(['onewire']);
  ctx.owCal.cfg = { a_min: 0.5, a_max: 1.5, b_min: -10, b_max: 10 };
  assert.strictEqual(ctx.owCalCheck('a', 1.5), '');
  assert.strictEqual(ctx.owCalCheck('a', 1.51), 'a musi być liczbą od 0,5 do 1,5');
  assert.strictEqual(ctx.owCalCheck('b', -10), '');
  assert.strictEqual(ctx.owCalCheck('b', -10.5), 'b musi być liczbą od -10 do 10 °C');
});

test('calibration check follows other API ranges', () => {
  const ctx = loadPage(['onewire']);
  ctx.owCal.cfg = { a_min: 0.8, a_max: 1.25, b_min: -5, b_max: 5 };
  assert.strictEqual(ctx.owCalCheck('a', 0.7), 'a musi być liczbą od 0,8 do 1,25');
  assert.strictEqual(ctx.owCalCheck('b', 5), '');
});
