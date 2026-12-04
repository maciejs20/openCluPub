// Tests of the first-run setup navigation (web-auth.md §Model, Z-961): web/js/openclu_page.js OPENCLU_SECTIONS
// shown() hooks hide every product section while auth.js is in setup and give the board-filtered list after it;
// applyAuthMode re-reads the hooks (shell refreshSections) when setup starts or ends and passes `setup` to the shell
// setAccess, which then hides its navigation, bar and access text and button (contract 12.3).
// Run from the project root: node --test test/web/setup_sections/setup_sections_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const vm = require('node:vm');
const { loadPage } = require('../support/page_load');

// A page context with auth.js and openclu_page.js; the shell and page helpers are stand-ins; `features` is the board.
function page(features) {
  const ctx = loadPage(['auth', 'openclu_page'], {
    setRequestAuth() {}, setPageNames() {}, defineSections() {}, access: [], refreshed: 0,
    setAccess(a) { ctx.access.push(a); },
    refreshSections() { ctx.refreshed += 1; return Promise.resolve(true); },
    $: () => ({ hidden: false, addEventListener() {} }), $$: () => [],
    document: { documentElement: { dataset: {} }, addEventListener() {} }, addEventListener() {},
    clearTimeout() {}, pollStatus() {}, statusTimer: null,
    boardInfo: { features }, hasFeature: f => features.includes(f),
  });
  return ctx;
}

// Ids of the sections whose shown() is true (no hook = shown).
function shownIds(ctx) {
  return JSON.parse(JSON.stringify(vm.runInContext('OPENCLU_SECTIONS', ctx).filter(s => !s.shown || s.shown())
    .map(s => s.id)));
}

test('setup: no product section in the navigation', () => {
  const ctx = page(['clu', 'notify']);
  ctx.applyAuthMode('setup');
  assert.deepStrictEqual(shownIds(ctx), []);
});

test('after setup: the board-filtered list (no Alarm, no Ekran without the features)', () => {
  const ctx = page(['clu', 'notify']);
  ctx.applyAuthMode('setup');
  ctx.applyAuthMode('admin');
  assert.deepStrictEqual(shownIds(ctx),
    ['status', 'modules', 'plugins', 'settings', 'board', 'notify', 'memory', 'system']);
});

test('entering and leaving setup re-reads the sections, other changes do not', () => {
  const ctx = page(['clu']);
  ctx.applyAuthMode('setup');
  ctx.applyAuthMode('admin');
  ctx.applyAuthMode('viewer');
  assert.strictEqual(ctx.refreshed, 2);
});

test('setup: the shell access state carries setup true (nav, bar, access text and button hidden)', () => {
  const ctx = page(['clu']);
  ctx.applyAuthMode('setup');
  assert.deepStrictEqual(JSON.parse(JSON.stringify(ctx.access)),
    [{ passwordSet: false, loggedIn: false, setup: true }]);
});

test('after setup: the shell access state carries setup false (shell shown again)', () => {
  const ctx = page(['clu']);
  ctx.applyAuthMode('setup');
  ctx.applyAuthMode('viewer');
  ctx.applyAuthMode('admin');
  assert.deepStrictEqual(JSON.parse(JSON.stringify(ctx.access.slice(1))),
    [{ passwordSet: true, loggedIn: false, setup: false }, { passwordSet: true, loggedIn: true, setup: false }]);
});
