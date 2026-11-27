// Tests of the overview state groups of web/js/status.js (stateGroupPlan, op. 2026-11-21): ok items fold into one
// summary line with Polish plural forms, warn and bad items stay visible and lead (bad first), nothing is hidden.
// Run from the project root: node --test test/web/state_groups/state_groups_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// Polish plural rule of util.js (espPlatform), the stand-in global the page script calls.
function plural(n, one, few, many) {
  if (n === 1) return one;
  const d = n % 10;
  const t = n % 100;
  return d >= 2 && d <= 4 && (t < 12 || t > 14) ? few : many;
}

const page = loadPage(['status'], { plural });

// The plan of `levels` with the noun of `group` as a plain object (arrays from the vm context compared by value).
function plan(levels, group = 'sources') {
  const p = page.stateGroupPlan(levels, page.STATE_GROUP_NOUNS[group]);
  return { faults: [...p.faults], rest: [...p.rest], text: p.text };
}

// `n` items of level `level`.
function many(n, level = 'ok') {
  return Array.from({ length: n }, () => level);
}

test('all ok: one summary line with „Wszystkie” and the genitive plural', () => {
  assert.deepStrictEqual(plan(many(15)),
    { faults: [], rest: [...Array(15).keys()], text: 'Wszystkie 15 źródeł działa' });
});

test('all ok, 2 to 4 items: nominative plural and „działają”', () => {
  assert.strictEqual(plan(many(3)).text, 'Wszystkie 3 źródła działają');
  assert.strictEqual(plan(many(22), 'clu').text, 'Wszystkie 22 elementy CLU działają');
});

test('all ok, 12 to 14 items take the genitive plural', () => {
  assert.strictEqual(plan(many(12), 'clu').text, 'Wszystkie 12 elementów CLU działa');
});

test('a single ok item is singular, without „Wszystkie”', () => {
  assert.deepStrictEqual(plan(['ok'], 'clu'), { faults: [], rest: [0], text: '1 element CLU działa' });
});

test('one fault stays visible, the rest is counted without „Wszystkie”', () => {
  assert.deepStrictEqual(plan(['ok', 'ok', 'bad', 'ok', 'ok', 'ok']),
    { faults: [2], rest: [0, 1, 3, 4, 5], text: '5 źródeł działa' });
});

test('faults lead in order: bad items first, then warn items', () => {
  assert.deepStrictEqual(plan(['warn', 'ok', 'bad', 'warn', 'bad']).faults, [2, 4, 0, 3]);
});

test('all faults: every item visible, no summary line', () => {
  assert.deepStrictEqual(plan(['bad', 'warn', 'bad']), { faults: [0, 2, 1], rest: [], text: '' });
});

test('empty area: nothing to show', () => {
  assert.deepStrictEqual(plan([]), { faults: [], rest: [], text: '' });
});

test('switched-off items are counted apart, never as working', () => {
  assert.strictEqual(plan(['ok', 'off', 'ok'], 'clu').text, '2 elementy CLU działają, wyłączone: 1');
  assert.strictEqual(plan(['off', 'off']).text, 'Wyłączone: 2');
});

test('an off item next to a fault: the fault leads, the off item is summarised', () => {
  assert.deepStrictEqual(plan(['off', 'warn']), { faults: [1], rest: [0], text: 'Wyłączone: 1' });
});

test('always-open list (Sprzęt i zadania): every item shown, bad first, then warn, then the rest in order', () => {
  assert.deepStrictEqual([...page.stateListOrder(['ok', 'warn', 'off', 'bad', 'ok'])], [3, 1, 0, 2, 4]);
  assert.deepStrictEqual([...page.stateListOrder([])], []);
});

test('the hardware card has no summary noun any more (op. 2026-11-26)', () => {
  assert.strictEqual('hw' in page.STATE_GROUP_NOUNS, false);
});
