// Tests of the startupPortal parts of the page (web/js/status.js hasPortal/showPortal, web/index.html [data-portal]):
// a firmware without the registration (no PLATFORM_STARTUP_PORTAL, public image, Z-932) sends no portal keys in
// /api/status, so the network-pane row, the settings link and the settings group stay hidden; with the keys they are
// shown.  Runs the two functions alone, taken from status.js, with a stub $$.
// Run from the project root: node --test test/web/portal_switch/portal_switch_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const vm = require('node:vm');

const kStatus = fs.readFileSync('web/js/status.js', 'utf8');
const kIndex = fs.readFileSync('web/index.html', 'utf8');

// Source of top-level function `name` of status.js.
function fn(name) {
  return new RegExp(`^function ${name}\\([^)]*\\) \\{[\\s\\S]*?^\\}`, 'm').exec(kStatus)[0];
}

// A context with hasPortal, showPortal and three stub portal elements (all hidden at start, as in index.html).
function page() {
  const els = [{ hidden: true }, { hidden: true }, { hidden: true }];
  const ctx = vm.createContext({ $$: sel => (sel === '[data-portal]' ? els : []) });
  vm.runInContext(`${fn('hasPortal')}\n${fn('showPortal')}`, ctx);
  return { ctx, els };
}
// Fixture status answer `name` (tfbus keeps the portal keys of a private build; the screenshot scenarios have none).
// Fixture status answer `name`.
function status(name) {
  return JSON.parse(fs.readFileSync(`test/web/fixtures/${name}/status.json`, 'utf8'));
}

test('a status without portal keys means no portal', () => {
  const { ctx } = page();
  const s = status('tfbus');
  for (const k of Object.keys(s)) if (k.startsWith('portal')) delete s[k];
  assert.strictEqual(ctx.hasPortal(s), false);
  assert.strictEqual(ctx.hasPortal(null), false);
});

test('a status with portalState means the portal is built in', () => {
  const { ctx } = page();
  assert.strictEqual(ctx.hasPortal(status('tfbus')), true);
});

test('no portal keeps every portal part hidden; portal shows them all', () => {
  const { ctx, els } = page();
  ctx.showPortal(false);
  assert.deepStrictEqual(els.map(e => e.hidden), [true, true, true]);
  ctx.showPortal(true);
  assert.deepStrictEqual(els.map(e => e.hidden), [false, false, false]);
  ctx.showPortal(false);
  assert.deepStrictEqual(els.map(e => e.hidden), [true, true, true]);
});

test('every portal part of index.html starts hidden (row label, value, settings link, settings group)', () => {
  const tags = kIndex.match(/<[^>]*\bdata-portal\b[^>]*>/g) || [];
  assert.strictEqual(tags.length, 4);
  for (const t of tags) assert.match(t, /\bhidden\b/, t);
  assert.ok(tags.some(t => t.includes('id="g-portal"')));
  assert.ok(tags.some(t => t.includes('id="stab-portal"')));
  assert.ok(tags.some(t => t.includes('id="s-portal"')));
});
