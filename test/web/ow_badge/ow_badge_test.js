// Tests of the 1-Wire bus badge words of web/js/onewire.js (OW_BUS_BADGE, shown in the „Płytka” card head by
// busBadge of board.js): one short word per bus state of OW_BUS, each at most 20 characters so the head fits a phone.
// Run from the project root: node --test test/web/ow_badge/ow_badge_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// OW_BUS and OW_BUS_BADGE of the page script.
function words() {
  return loadPage(['onewire']);
}

test('every bus state of OW_BUS has a badge word', () => {
  const ctx = words();
  assert.deepStrictEqual(Object.keys(ctx.OW_BUS_BADGE).sort(), Object.keys(ctx.OW_BUS).sort());
});

test('every badge word is at most 20 characters', () => {
  const ctx = words();
  for (const [state, word] of Object.entries(ctx.OW_BUS_BADGE)) {
    assert.ok([...word].length <= 20, `${state}: ${word}`);
  }
});
