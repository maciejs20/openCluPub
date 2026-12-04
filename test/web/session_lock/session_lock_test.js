// Tests of the openClu sections in the espPlatform page shell (Z-935, docs/contract.md 12.3/12.4 of espPlatform,
// tabs and one-mode session lock op. 2026-11-07): the section table of web/js/openclu_page.js, the tab bar of a full
// and of a tfbus board, and the login flow of web/js/auth.js behind the shell lock (a settings save tapped without
// a session runs after the login; an everyday control never asks).  Runs the real util.js, shell.js,
// openclu_page.js and auth.js on the fake DOM of platform/test/web/support/fake_dom.js.
// Run from the project root: node --test test/web/session_lock/session_lock_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const vm = require('node:vm');
const { makeDocument } = require('../../../platform/test/web/support/fake_dom');
require('../support/fake_dom_extra');

const kIds = ['status', 'modules', 'plugins', 'settings', 'board', 'screen', 'memory', 'system'];

// Text of page script `name` of the shared or the product's page directory.
function script(name) {
  const shared = `platform/web/js/${name}.js`;
  return fs.readFileSync(fs.existsSync(shared) ? shared : `web/js/${name}.js`, 'utf8');
}

// Waits for pending promise callbacks.
function tick() {
  return new Promise(resolve => setImmediate(resolve));
}

// A page with the shell header, one section per openClu section (settings holds the settings form with a save
// button and the everyday Wi-Fi scan), the setup form and the toasts; `features` are the board features (null: no
// status yet).  Every fetch answers 200 {}; the page loaders of the other scripts are stubs counting nothing.
function page(features) {
  const doc = makeDocument();
  const win = { listeners: {} };
  win.addEventListener = (type, fn) => { (win.listeners[type] = win.listeners[type] || []).push(fn); };
  win.scrollTo = () => {};
  const location = { hash: '#settings' };
  const history = { replaceState(_s, _t, url) { location.hash = url; } };
  const head = doc.createElement('header');
  head.id = 'shell-head';
  const main = doc.createElement('main');
  for (const id of kIds) {
    const sec = doc.createElement('section');
    sec.setAttribute('data-section', id);
    sec.append(doc.createElement('h1'));
    main.append(sec);
  }
  const form = doc.createElement('form');
  form.className = 'needs-auth';
  const save = doc.createElement('button');
  const scan = doc.createElement('button');
  scan.className = 'everyday';
  form.append(save, scan);
  main.querySelector('section[data-section="settings"]').append(form);
  const setup = doc.createElement('section');
  setup.id = 'auth-setup';
  const toasts = doc.createElement('div');
  toasts.id = 'toasts';
  doc.body.append(head, main, setup, toasts);
  const calls = [];
  const ctx = vm.createContext({
    document: doc, window: win, location, history, Object, Promise, Set, Map, Error, setTimeout, clearTimeout,
    AbortController, TextEncoder, console: { error() {}, log() {}, warn() {} },
    localStorage: { getItem: () => null, setItem() {}, removeItem() {} },
    matchMedia: () => ({ matches: false, addEventListener() {} }),
    getComputedStyle: () => ({ getPropertyValue: () => '' }),
    fetch: async (path, opts) => {
      calls.push(path);
      return { status: 200, ok: true, text: async () => '{}' };
    },
    boardInfo: features && { features },
    hasFeature: name => features.includes(name),
    loadConfig: () => Promise.resolve(), settingsUnsaved: () => false, pollLogs() {}, lastStatus: null,
    configLoaded: null,
  });
  for (const name of ['util', 'shell', 'auth', 'openclu_page', 'settings_tabs']) vm.runInContext(script(name), ctx);
  return { ctx, doc, save, scan, calls };
}

// Starts the sections with the login hooks of auth.js in the "viewer" state (password set, no session).
async function startViewer(p) {
  vm.runInContext("startSections({ login: authLogin, logout }); applyAuthMode('viewer');", p.ctx);
  await tick();
}

// Labels of the tab bar links.
function tabBar(p) {
  return p.doc.querySelectorAll('#shell-bar .nav-link').map(a => a.textContent);
}

// Decided tabs: four sections and "Więcej" on a board with the CLU emulation and a display.
test('a full board shows Przegląd, Moduły, Źródła, Ustawienia and Więcej', async () => {
  const p = page(['clu', 'display']);
  await startViewer(p);
  assert.deepStrictEqual(tabBar(p), ['Przegląd', 'Moduły', 'Źródła', 'Ustawienia', 'Więcej']);
});

// The gatealarm image (CLU emulation without modules and plugin channels) has no Moduły and Źródła tabs.
test('a gatealarm board shows Przegląd, Ustawienia and Więcej', async () => {
  const p = page(['clu', 'gate_alarm']);
  await startViewer(p);
  assert.deepStrictEqual(tabBar(p), ['Przegląd', 'Ustawienia', 'Więcej']);
});

// A class without the CLU emulation (tfbus) keeps Przegląd, Ustawienia and "Więcej".
test('a tfbus board shows Przegląd, Ustawienia and Więcej', async () => {
  const p = page(['wifi']);
  await startViewer(p);
  assert.deepStrictEqual(tabBar(p), ['Przegląd', 'Ustawienia', 'Więcej']);
});

// The section table: ten sections, four tabs, the change pages marked as session pages.
test('the section table holds the decided sections', () => {
  const p = page(null);
  const rows = JSON.parse(vm.runInContext(
    'JSON.stringify(OPENCLU_SECTIONS.map(s => [s.id, s.label, s.place, !!s.session].join(":")))', p.ctx));
  assert.deepStrictEqual(rows, ['status:Przegląd:tab:false', 'modules:Moduły:tab:true', 'plugins:Źródła:tab:true',
    'settings:Ustawienia:tab:true', 'board:Płytka:more:true', 'alarm:Alarm:more:true', 'notify:Powiadomienia:more:true',
    'screen:Ekran:more:true',
    'memory:Pamięć:more:false', 'system:Serwis:more:true']);
});

// One mode (op. 2026-11-07): the save tapped without a session opens the login sheet, runs after the login.
test('a settings save tapped without a session runs after login', async () => {
  const p = page(['clu']);
  await startViewer(p);
  let saves = 0;
  p.save.addEventListener('click', () => { saves += 1; });
  p.save.click();
  assert.strictEqual(saves, 0);
  assert.ok(p.doc.querySelector('#sheet').open);
  p.doc.querySelector('#sheet-password').value = 'tajne-1!';
  p.doc.querySelector('button[data-action="login"]').click();
  await tick();
  await tick();
  assert.ok(p.calls.includes('/api/login'));
  assert.strictEqual(vm.runInContext('authMode', p.ctx), 'admin');
  assert.strictEqual(saves, 1);
});

// A refused login runs nothing and keeps the viewer state.
test('a cancelled login runs nothing', async () => {
  const p = page(['clu']);
  await startViewer(p);
  let saves = 0;
  p.save.addEventListener('click', () => { saves += 1; });
  p.save.click();
  p.doc.querySelector('button[data-action="cancel"]').click();
  await tick();
  assert.strictEqual(saves, 0);
  assert.strictEqual(vm.runInContext('authMode', p.ctx), 'viewer');
});

// An everyday control inside the settings form is never stopped.
test('an everyday control runs without a session', async () => {
  const p = page(['clu']);
  await startViewer(p);
  let scans = 0;
  p.scan.addEventListener('click', () => { scans += 1; });
  p.scan.click();
  assert.strictEqual(scans, 1);
  assert.ok(!p.doc.querySelector('#sheet') || !p.doc.querySelector('#sheet').open);
});

// Opening tag of the element with `id` in web/index.html.
function openTag(html, id) {
  const m = new RegExp(`<[a-z]+[^>]*\\bid="${id}"[^>]*>`).exec(html);
  assert.ok(m, id);
  return m[0];
}

// The dynamic change areas of Źródła and Płytka are locked (a viewer tap opens the login), stage 6 open item.
test('Źródła and Płytka change areas are in needs-auth', () => {
  const html = fs.readFileSync('web/index.html', 'utf8');
  for (const id of ['plug-channels', 'term-free-rows', 'ow-sensors', 'mqtt-in-rows', 'mqtt-out-rows', 'mb-rows',
    'bus-form']) {
    assert.match(openTag(html, id), /class="[^"]*\bneeds-auth\b/, id);
  }
});

// Help buttons change nothing: data-no-lock (espPlatform 0.10.1), never .everyday (household operation only).
test('help buttons carry data-no-lock, not everyday', () => {
  const html = fs.readFileSync('web/index.html', 'utf8');
  const infos = html.match(/<button type="button" class="info[^>]*>/g);
  assert.strictEqual(infos.length, 14);
  for (const tag of infos) {
    assert.match(tag, /\bdata-no-lock\b/);
    assert.doesNotMatch(tag, /everyday/);
  }
});

// espPlatform 0.10.2 labelWide: from 960 px the memory section is "Zasoby", the phone keeps "Pamięć" (Z-935 D6).
test('the memory section is Zasoby on the wide view only', () => {
  const p = page(null);
  const row = JSON.parse(vm.runInContext(
    'JSON.stringify(OPENCLU_SECTIONS.filter(s => s.id === "memory").map(s => [s.label, s.labelWide]))', p.ctx));
  assert.deepStrictEqual(row, [['Pamięć', 'Zasoby']]);
});

// A product save bar takes the place of its placeholder: same id, locked behind the login, with its own lines.
test('a product save bar replaces its placeholder and follows setDirty', () => {
  const p = page(['clu']);
  const slot = p.doc.createElement('div');
  slot.id = 'mod-savebar';
  p.doc.querySelector('main').append(slot);
  p.ctx.extra = p.doc.createElement('span');
  const bar = vm.runInContext("productSaveBar('mod-savebar', { onSave: async () => false }, [extra])", p.ctx);
  const el = p.doc.querySelector('#mod-savebar');
  assert.strictEqual(el, bar.el);
  assert.strictEqual(el.classList.contains('needs-auth'), true);
  assert.strictEqual(el.classList.contains('savebar'), true);
  assert.strictEqual(p.ctx.extra.parentElement.className, 'savebar-text');
  assert.strictEqual(el.hidden, true);
  bar.setDirty(true);
  assert.strictEqual(el.hidden, false);
  bar.setDirty(false);
  assert.strictEqual(el.hidden, true);
});

// The "Procesor" pane sits in "Zasoby" before "Stosy zadań" on the wide view and back on the overview below it.
test('the processor pane moves to Zasoby on the wide view and back', () => {
  const p = page(['clu']);
  const home = p.doc.createElement('div');
  const cpu = p.doc.createElement('section');
  cpu.id = 'ov-cpu';
  home.append(cpu);
  const panes = p.doc.createElement('div');
  const stacks = p.doc.createElement('section');
  stacks.id = 'mem-stacks';
  panes.append(stacks);
  p.doc.querySelector('main').append(home, panes);
  p.ctx.home = home;
  let wide = true;
  p.ctx.matchMedia = () => ({ matches: wide, addEventListener() {} });
  vm.runInContext('placeCpuPane(home)', p.ctx);
  assert.strictEqual(cpu.parentElement === panes && cpu.nextElementSibling === stacks, true);
  wide = false;
  vm.runInContext('placeCpuPane(home)', p.ctx);
  assert.strictEqual(cpu.parentElement === home, true);
});
