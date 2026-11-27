// Tests of the openClu glue of the notifier page (web/js/notify_help.js with the espPlatform util.js, shell.js,
// notify_view.js and notify_page.js, docs/contract.md 31 "Page") and of the overview item of status.js for
// /api/status notifyWarnings: the page mounts in #notify-page and draws on show, the badge follows every status read,
// the help keys and their "i" buttons, and the attention item with its count.
// Run from the project root: node --test test/web/notify_help/notify_help_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const vm = require('node:vm');
const { makeDocument, Event } = require('../../../platform/test/web/support/fake_dom');

// The status body of a public build (no format key, no format list).
const kStatus = JSON.parse(fs.readFileSync('test/web/fixtures/ok/notify.json', 'utf8'));
const kCatalog = JSON.parse(fs.readFileSync('test/web/fixtures/ok/notify_catalog.json', 'utf8'));
// The help keys openClu fills: the text keys notify_view.js puts help placeholders for (settings fields and cards).
const kHelpKeys = ['Enabled', 'Prefix', 'Name', 'DailyCap', 'Segments', 'Recipient', 'Window', 'SeverityTitle',
  'CodesTitle', 'Answer', 'MqttFormat'];

// Lets pending promise callbacks run.
const settle = () => new Promise(resolve => setImmediate(resolve));

// The page with section #notify-page, the platform scripts and notify_help.js loaded, a fake api answering the
// fixtures and a setBadge recorder; the start handler (mount) has run.  `status` is the notifier status body.
function page(status = kStatus) {
  const doc = makeDocument();
  const section = doc.createElement('div');
  section.setAttribute('id', 'notify-page');
  doc.body.append(section);
  const starts = [];
  const ctx = vm.createContext({
    document: doc, window: { addEventListener() {} }, location: { hash: '' }, history: {}, Object, Promise, Set, Map,
    Error, setTimeout() { return 0; }, clearTimeout() {}, console,
    localStorage: { getItem: () => null, setItem() {}, removeItem() {} },
    matchMedia: () => ({ matches: false, addEventListener() {} }),
    getComputedStyle: () => ({ getPropertyValue: () => '' }),
    onPageStart: fn => starts.push(fn),
  });
  for (const name of ['util', 'shell', 'notify_texts', 'notify_view', 'notify_page']) {
    vm.runInContext(fs.readFileSync(`platform/web/js/${name}.js`, 'utf8'), ctx);
  }
  vm.runInContext(fs.readFileSync('web/js/notify_help.js', 'utf8'), ctx);
  const calls = [];
  const badges = [];
  ctx.fakeApi = async p => {
    calls.push(p);
    return p === '/api/notify' ? JSON.parse(JSON.stringify(status)) : kCatalog;
  };
  ctx.recordBadge = (id, n) => badges.push([id, n]);
  vm.runInContext('api = fakeApi; setBadge = recordBadge; toast = () => {};', ctx);
  starts.forEach(fn => fn());
  return { ctx, doc, section, calls, badges };
}

test('the page mounts at start and reads nothing before it is shown', () => {
  const p = page();
  assert.ok(p.ctx.notifyMounted);
  assert.deepStrictEqual(p.calls, []);
});

test('showing "Powiadomienia" reads the status and the catalogue and draws the form', async () => {
  const p = page();
  p.ctx.notifyOnShow('notify');
  await settle();
  assert.deepStrictEqual(p.calls, ['/api/notify', '/api/notify/catalog']);
  assert.ok(p.section.querySelector('#notify-form'));
});

test('another section hides the page: no read', async () => {
  const p = page();
  p.ctx.notifyOnShow('status');
  await settle();
  assert.deepStrictEqual(p.calls, []);
});

test('every status read sets the badge of "Powiadomienia" to the warning count', async () => {
  const p = page();
  p.ctx.notifyOnShow('notify');
  await settle();
  assert.deepStrictEqual(JSON.parse(JSON.stringify(p.badges)), [['notify', 1]]);
});

test('a status without warnings removes the badge (null)', async () => {
  const p = page(Object.assign({}, kStatus, { warnings: [] }));
  p.ctx.notifyOnShow('notify');
  await settle();
  assert.deepStrictEqual(JSON.parse(JSON.stringify(p.badges)), [['notify', null]]);
});

test('help exists exactly for the openClu keys', () => {
  const p = page();
  assert.deepStrictEqual(Object.keys(p.ctx.NOTIFY_HELP), kHelpKeys);
  for (const key of kHelpKeys) assert.ok(p.ctx.notifyHelpButton(key), key);
});

test('a key without help gets no button (null)', () => {
  const p = page();
  assert.strictEqual(p.ctx.notifyHelpButton('LogTitle'), null);
  assert.strictEqual(p.ctx.notifyHelpButton(''), null);
});

// The help keys with a drawn "i" button after the page of `status` is shown.
async function drawnHelp(status) {
  const p = page(status);
  p.ctx.notifyOnShow('notify');
  await settle();
  const ids = p.section.querySelectorAll('.notify-info button.info').map(b => b.getAttribute('aria-controls'));
  assert.strictEqual(new Set(ids).size, ids.length);
  return { p, keys: [...new Set(p.section.querySelectorAll('[data-notify-help]').filter(s => s.firstChild)
    .map(s => s.getAttribute('data-notify-help')))].sort() };
}

// The status body of a private build: the format key and the format options of the image (Z-983).
function privateStatus() {
  const status = JSON.parse(JSON.stringify(kStatus));
  status.page.keys.mqttFormat = 'notifyMqttFormat';
  status.page.mqttFormats = [['generic', 'Ogólny (<prefix>/notify)'], ['zte', 'zteBridge (<prefix>/sms/send)']];
  status.settings.notifyMqttFormat = 'generic';
  return status;
}

test('the drawn page has one "i" button per help key on show (private build)', async () => {
  const { p, keys } = await drawnHelp(privateStatus());
  assert.deepStrictEqual(keys, [...kHelpKeys].sort());
  assert.notStrictEqual(p.section.querySelector('#notify-mqttFormat'), null);
});

test('a public page has no format field, no format help and no zteBridge text (Z-983)', async () => {
  const { p, keys } = await drawnHelp(kStatus);
  assert.deepStrictEqual(keys, kHelpKeys.filter(k => k !== 'MqttFormat').sort());
  assert.strictEqual(p.section.querySelector('#notify-mqttFormat'), null);
  const help = fs.readFileSync('web/js/notify_help.js', 'utf8');
  for (const marker of ['zteBridge', 'sms/send', 'sms/sent']) assert.ok(!help.includes(marker), marker);
});

test('the "i" button toggles its text and aria-expanded, and twice hides it again', () => {
  const p = page();
  const el = p.ctx.notifyHelpButton('Prefix');
  const button = el.querySelector('button');
  const more = el.querySelector('.notify-more');
  assert.strictEqual(more.hidden, true);
  button.dispatchEvent(new Event('click', { bubbles: true }));
  assert.strictEqual(more.hidden, false);
  assert.strictEqual(button.getAttribute('aria-expanded'), 'true');
  button.dispatchEvent(new Event('click', { bubbles: true }));
  assert.strictEqual(more.hidden, true);
  assert.strictEqual(button.getAttribute('aria-expanded'), 'false');
  assert.strictEqual(button.getAttribute('aria-label'), 'Więcej: Prefiks tematów MQTT');
});

// The overview: status.js after the espPlatform util.js (plural, addRules).
function overview() {
  const ctx = vm.createContext({ onPageStart() {}, console, document: makeDocument(), window: { addEventListener() {} },
    matchMedia: () => ({ matches: false, addEventListener() {} }), nf: v => String(v),
    fmtDuration: s => `${s} s`, TextEncoder });
  vm.runInContext(fs.readFileSync('platform/web/js/util.js', 'utf8'), ctx);
  vm.runInContext(fs.readFileSync('web/js/status.js', 'utf8'), ctx);
  ctx.faultCatalog = {};
  return ctx;
}

// "level:title:text" of the notifier item of status `s`, or null without one.
function notifyItem(s) {
  const item = overview().attentionItems(Object.assign({ device: { uptime_s: 3 }, faults: [] }, s))
    .find(i => i.title.startsWith('Powiadomienia'));
  return item ? `${item.level}:${item.title}:${item.text}:${item.action.label}` : null;
}

test('notifier warnings give one attention item, a warning, not a fault', () => {
  assert.strictEqual(notifyItem({ notifyWarnings: 1 }), 'warn:Powiadomienia o usterkach mogą nie dochodzić:'
    + '1 ostrzeżenie na stronie Powiadomienia.:Otwórz Powiadomienia');
});

test('the item counts in Polish plural forms (2 and 5)', () => {
  assert.match(notifyItem({ notifyWarnings: 2 }), /:2 ostrzeżenia na stronie/);
  assert.match(notifyItem({ notifyWarnings: 5 }), /:5 ostrzeżeń na stronie/);
});

test('no item at 0 warnings and none without the field (LITE)', () => {
  assert.strictEqual(notifyItem({ notifyWarnings: 0 }), null);
  assert.strictEqual(notifyItem({}), null);
});
