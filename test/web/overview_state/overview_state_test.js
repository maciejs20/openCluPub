// Tests of the overview state block of web/js/status.js: the headline from the attention items (heroItemsState,
// a single fault named in the headline) and the information item of a new openClu that waits for its first project
// from Object Manager (cluInfoItems, /api/status clu.awaiting_project, A-130) and the 1-Wire item „brak czujników”
// (OPENCLU_STATE_RULES, /api/status onewire.awaiting_sensors).
// Run from the project root: node --test test/web/overview_state/overview_state_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const vm = require('node:vm');
const { loadPage } = require('../support/page_load');

// A page context with status.js and the shared helpers it calls at load.
function page() {
  return loadPage(['status'], {
    addRules: (out, rules, ...args) => {
      for (const rule of rules) if (rule.on(...args)) out.push(rule.item(...args));
      return out;
    },
  });
}

test('one fault: the headline names it', () => {
  const s = page().heroItemsState([{ level: 'err', title: 'CLU w trybie awaryjnym' }, { level: 'info', title: 'x' }]);
  assert.deepStrictEqual(JSON.parse(JSON.stringify(s)),
    { level: 'err', title: 'openClu ma usterkę: CLU w trybie awaryjnym.', sub: '' });
});

test('two faults: the headline gives the count', () => {
  const s = page().heroItemsState([{ level: 'err', title: 'a' }, { level: 'err', title: 'b' }]);
  assert.deepStrictEqual(JSON.parse(JSON.stringify(s)), { level: 'err', title: 'openClu ma usterki (2).', sub: '' });
});

test('only information items: everything works', () => {
  const s = page().heroItemsState([{ level: 'info', title: 'CLU czeka na konfigurację z Object Managera' }]);
  assert.deepStrictEqual(JSON.parse(JSON.stringify(s)), { level: 'ok', title: 'Wszystko działa.', sub: '' });
});

test('awaiting a project: one information item with the neutral title', () => {
  const items = page().cluInfoItems({ awaiting_project: true });
  assert.strictEqual(items.length, 1);
  assert.strictEqual(items[0].level, 'info');
  assert.strictEqual(items[0].title, 'CLU czeka na konfigurację z Object Managera');
  assert.strictEqual(items[0].text, 'openClu nie ma jeszcze projektu. Dodaj go w Object Managerze i wyślij projekt. '
    + 'Do tego czasu CLU odpowiada OM jak bez projektu (checkAlive = "emergency").');
});

test('a configured CLU has no waiting item', () => {
  assert.strictEqual(page().cluInfoItems({ awaiting_project: false }).length, 0);
  assert.strictEqual(page().cluInfoItems({}).length, 0);
});

test('1-Wire awaiting sensors: one information item', () => {
  const ctx = page();
  const items = ctx.addRules([], vm.runInContext('OPENCLU_STATE_RULES', ctx), { onewire: { awaiting_sensors: true } });
  assert.strictEqual(items.length, 1);
  assert.strictEqual(items[0].level, 'info');
  assert.strictEqual(items[0].title, '1-Wire: brak czujników');
});

test('1-Wire with sensors: no information item', () => {
  const ctx = page();
  const rules = vm.runInContext('OPENCLU_STATE_RULES', ctx);
  assert.strictEqual(ctx.addRules([], rules, { onewire: { awaiting_sensors: false } }).length, 0);
});
