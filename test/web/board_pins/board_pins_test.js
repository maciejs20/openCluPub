// Tests of the pin strip states of the board page script web/js/board.js (Z-887): a pin the board wires to its own
// output counts as used with its owner and shows under the filter "usable"; a pin without owner held by the board
// stays reserved.  Run from the project root: node --test test/web/board_pins/board_pins_test.js
'use strict';

const test = require('node:test');
const assert = require('node:assert');
const fs = require('node:fs');
const vm = require('node:vm');

// Runs web/js/board.js in a fresh page without a DOM; returns the context.
function page() {
  const ctx = vm.createContext({ matchMedia: () => ({ matches: false, addEventListener() {} }) });
  vm.runInContext(fs.readFileSync('web/js/board.js', 'utf8'), ctx);
  return ctx;
}

// Pin `gpio` of the KC868-A2v3 fixture answer of GET /api/board/pins.
function a2v3Pin(gpio) {
  const pins = JSON.parse(fs.readFileSync('test/web/fixtures/kc868-a2v3/board_pins.json', 'utf8')).pins;
  return pins.find(p => p.gpio === gpio);
}

test('a relay pin wired by the board is used and passes the usable filter', () => {
  const ctx = page();
  for (const gpio of [39, 40]) {
    assert.strictEqual(ctx.pinBase(a2v3Pin(gpio)), 'used', `GPIO${gpio}`);
    assert.strictEqual(ctx.pinInFilter(a2v3Pin(gpio), 'usable'), true, `GPIO${gpio}`);
  }
});

test('an unavailable pin without owner stays reserved and is hidden by the usable filter', () => {
  const ctx = page();
  assert.strictEqual(ctx.pinBase(a2v3Pin(11)), 'reserved');
  assert.strictEqual(ctx.pinInFilter(a2v3Pin(11), 'usable'), false);
});
