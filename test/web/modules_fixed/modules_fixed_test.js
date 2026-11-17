// Tests of the built-in module cards of a locked module set (web/js/modules_fixed.js, op. 2026-11-09,
// Z-936) and of the „Podłącz” items of web/js/connect_logic.js: unbound ports hidden and counted, the
// note texts of an open and a closed set, „Dodaj moduł” only on an open set, the user's module of an
// open set editable, built-in ports never offered.  Runs the real util.js, connect_logic.js, modules.js,
// modules_fixed.js and modvalues.js on the fake DOM of platform/test/web/support/fake_dom.js with the
// mock fixtures kc868-a2v3 and kc868-n4.
// Run from the project root: node --test test/web/modules_fixed/modules_fixed_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const vm = require('node:vm');
const { makeDocument } = require('../../../platform/test/web/support/fake_dom');
require('../support/fake_dom_extra');

const kNoteText = 'Porty tego modułu są na stałe połączone z wejściami i wyjściami płytki. '
  + 'Tej konfiguracji nie można zmienić ani podłączyć do niej innych źródeł. '
  + 'Nieużywane porty zawsze wskazują 0.';

// Text of page script `name` of the shared or the product's page directory.
function script(name) {
  const shared = `platform/web/js/${name}.js`;
  return fs.readFileSync(fs.existsSync(shared) ? shared : `web/js/${name}.js`, 'utf8');
}

// Answer `name` of mock fixture `fixture`.
function fixture(fixtureName, name) {
  return JSON.parse(fs.readFileSync(`test/web/fixtures/${fixtureName}/${name}.json`, 'utf8'));
}

// A page with the module scripts loaded and the module list and status of `fixtureName`; returns the context.
function page(fixtureName) {
  const doc = makeDocument();
  const add = doc.createElement('button');
  add.id = 'mod-add';
  doc.body.append(add);
  const ctx = vm.createContext({
    document: doc, window: { addEventListener() {} }, location: { hash: '' }, Object, Promise, Set, Map, Error,
    setTimeout, clearTimeout, console: { error() {}, log() {}, warn() {} },
    matchMedia: () => ({ matches: false, addEventListener() {} }), onPageStart() {},
  });
  for (const name of ['util', 'connect_logic', 'modules', 'modules_fixed', 'modvalues']) {
    vm.runInContext(script(name), ctx);
  }
  // moduleSetLocked() of openclu_page.js, taken alone (the rest of that file builds the shell).
  vm.runInContext(/^function moduleSetLocked\(\) \{[\s\S]*?^\}/m.exec(script('openclu_page'))[0], ctx);
  ctx.lastStatus = fixture(fixtureName, 'status');
  ctx.modulesState = fixture(fixtureName, 'clu_devices');
  return ctx;
}

// TF-Bus module `n` (sensors not counted) of the page's list.
function own(ctx, n) {
  return ctx.modulesState.modules.filter(m => m.type !== 'ONE_WIRE')[n];
}

// Texts of the elements of `root` matching `selector`.
function texts(root, selector) {
  return root.querySelectorAll(selector).map(el => el.textContent);
}

test('open set: the built-in card shows the bound ports only and counts the rest', () => {
  const ctx = page('kc868-a2v3');
  const card = ctx.fixedModuleCard(own(ctx, 0), 0);
  assert.strictEqual(card.querySelectorAll('.ptbl tbody tr').length, 4);
  assert.deepStrictEqual(texts(card, '.mfixed-rest'), ['Pozostałe porty (12) nie są podłączone i wskazują 0.']);
  assert.deepStrictEqual(texts(card, 'summary .badge'), ['4 porty płytki']);
  const tag = card.querySelector('.mfixed-tag');
  assert.strictEqual(tag.children[0].getAttribute('class'), 'lock');
  // The fake DOM joins the tag word and the lock's title text; the word alone is left without the title.
  assert.strictEqual(tag.textContent.replace(ctx.CONN_LOCKED_WHY, ''), 'wbudowany');
});

test('the bound ports are a table with the column heads of the operator', () => {
  const ctx = page('kc868-a2v3');
  const card = ctx.fixedModuleCard(own(ctx, 0), 0);
  assert.deepStrictEqual(texts(card, '.ptbl thead th'),
    ['Element CLU', 'Stan', 'Nazwa w projekcie', 'Źródło', 'Pin płytki']);
  assert.strictEqual(card.querySelectorAll('.ptbl thead th .sr-only').length, 1);
  assert.strictEqual(card.querySelectorAll('.ptbl tbody tr')[0].children.length, 5);
});

test('open set: the note has the exact texts and „Dodaj moduł”', () => {
  const ctx = page('kc868-a2v3');
  const card = ctx.fixedModuleCard(own(ctx, 0), 0);
  assert.deepStrictEqual(texts(card, '.mfixed p'), ['Moduł wbudowany płytki', kNoteText,
    'Aby podłączyć MQTT, Modbus lub inne źródło, dodaj nowy moduł.']);
  const buttons = card.querySelectorAll('.mfixed button');
  assert.strictEqual(buttons.length, 1);
  assert.strictEqual(buttons[0].textContent, 'Dodaj moduł');
  assert.strictEqual(buttons[0].classList.contains('needs-auth'), true);
});

test('closed set: the note has the exact texts and no button, every port bound', () => {
  const ctx = page('kc868-n4');
  const card = ctx.fixedModuleCard(own(ctx, 1), 1);
  assert.deepStrictEqual(texts(card, '.mfixed p'), ['Moduł wbudowany płytki', kNoteText,
    'Ta płytka ma stały zestaw modułów – innych źródeł nie można podłączyć.']);
  assert.strictEqual(card.querySelectorAll('.mfixed button').length, 0);
  assert.strictEqual(card.querySelectorAll('.mfixed-rest').length, 0);
  assert.deepStrictEqual(texts(card, 'summary .badge'), ['2 porty płytki']);
});

test('the user module of an open set stays editable, the built-in one is locked', () => {
  const ctx = page('kc868-a2v3');
  assert.strictEqual(ctx.fixedLocked(own(ctx, 0)), true);
  assert.strictEqual(ctx.fixedLocked(own(ctx, 1)), false);
  assert.strictEqual(ctx.modulesLocked(), false);
  const closed = page('kc868-n4');
  assert.strictEqual(closed.fixedLocked(own(closed, 1)), true);
  assert.strictEqual(closed.modulesLocked(), true);
});

test('the connect items never offer a port of a built-in module', () => {
  const ctx = page('kc868-a2v3');
  const devices = ctx.modulesState;
  const sensor = type => type === 'ONE_WIRE';
  const skip = ctx.connFixedLockedSns(devices, sensor);
  assert.deepStrictEqual([...skip], [own(ctx, 0).sn]);
  const typePortsOf = type => (devices.types.find(t => t.name === type) || {}).ports || [];
  const items = ctx.connPortItems({ pin: { target: 'mqtt/t', kind: 'din' }, modules: devices.modules, typePortsOf,
    isSensorType: sensor, boundOf: () => '', lockedKeys: new Set(), labelOf: t => t, skipSns: skip });
  assert.ok(items.length > 0);
  assert.strictEqual(items.filter(i => i.module.sn === own(ctx, 0).sn).length, 0);
  assert.strictEqual(ctx.connFixedLockedSns({ fixed: true, locked: false, modules: devices.modules }, sensor).size, 0);
});
