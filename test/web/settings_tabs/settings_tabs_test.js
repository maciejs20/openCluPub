// Tests of the settings sub-tabs (web/js/settings_tabs.js, web/js/settings.js, web/index.html #settings-tabs, op.
// 2026-11-26): one group shown at a time, arrow keys, the address #settings/<group>, an absent feature has no tab,
// an unsaved value survives a tab switch, an invalid field in a hidden tab opens it, the changed dot sits on the tab,
// a tab asked by the address before its feature shows opens when it shows (R-12).
// Run from the project root: node --test test/web/settings_tabs/settings_tabs_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// A tab button stand-in with attributes; `hidden` models an absent feature.
function tabButton(id, hidden = false) {
  const attrs = { 'data-tab': id, 'aria-controls': `g-${id}`, 'aria-selected': 'false', tabindex: '-1' };
  const b = { hidden, focused: false, getAttribute: k => attrs[k], setAttribute: (k, v) => { attrs[k] = v; },
    toggleAttribute(k, on) { attrs[k] = on ? '' : undefined; },
    has: k => attrs[k] !== undefined, focus() { this.focused = true; }, closest: () => b };
  return b;
}

// A group fieldset stand-in; `data-tab-off` is what hides it.
function panel(id, fields = []) {
  const attrs = {};
  const p = { id: `g-${id}`, toggleAttribute(k, on) { attrs[k] = on ? '' : undefined; },
    off: () => attrs['data-tab-off'] !== undefined };
  for (const f of fields) f.closest = () => p;
  return p;
}

// The tabs script with nine tabs (mqtt and portal absent), their panels, a history stub and the bar.
function page(opts = {}) {
  const ids = ['wifi', 'power', 'cpu', 'grenton', 'mqtt', 'gate-alarm', 'tfbus', 'portal', 'access'];
  const optional = ['power', 'grenton', 'mqtt', 'gate-alarm', 'tfbus', 'portal'];
  const absent = optional.filter(i => !(opts.present || []).includes(i));
  const buttons = ids.map(i => tabButton(i, absent.includes(i)));
  const field = { name: 'mqtt_url', value: '' };
  const panels = Object.fromEntries(ids.map(i => [`g-${i}`, panel(i, i === 'mqtt' ? [field] : [])]));
  const urls = [];
  const bar = { listeners: {}, addEventListener(t, fn) { this.listeners[t] = fn; } };
  const ctx = loadPage(['settings'], {
    document: { getElementById: id => panels[id] || null },
    $: sel => (sel === '#settings-tabs' ? bar : { checked: false, hidden: false }),
    $$: sel => (sel === '#settings-tabs [role="tab"]' ? buttons : []),
    history: { replaceState: (a, b, url) => urls.push(url) },
    activeTab: 'settings',
    lastStatus: null,
    boardInfo: null,
  });
  return { ctx, buttons, panels, urls, bar, field };
}

// The ids of the groups on show (not data-tab-off) among the present tabs.
function shown(p) {
  return Object.values(p.panels).filter(x => !x.off()).map(x => x.id);
}

test('a tab click shows only its group and sets aria-selected and the roving tabindex', () => {
  const p = page();
  p.ctx.initSettingsTabs();
  assert.deepStrictEqual(shown(p), ['g-wifi']);
  p.bar.listeners.click({ target: p.buttons[2] });
  assert.deepStrictEqual(shown(p), ['g-cpu']);
  assert.deepStrictEqual(p.buttons.map(b => b.getAttribute('aria-selected')),
    ['false', 'false', 'true', 'false', 'false', 'false', 'false', 'false', 'false']);
  assert.strictEqual(p.buttons[2].getAttribute('tabindex'), '0');
  assert.strictEqual(p.buttons[0].getAttribute('tabindex'), '-1');
});

test('arrow keys, Home and End move between the tabs on show and wrap', () => {
  const p = page();
  p.ctx.initSettingsTabs();
  const key = (target, k) => p.bar.listeners.keydown({ target, key: k, preventDefault() {} });
  key(p.buttons[0], 'ArrowRight');
  assert.strictEqual(p.ctx.currentSettingsTab(), 'cpu');
  assert.strictEqual(p.buttons[2].focused, true);
  key(p.buttons[2], 'ArrowRight');
  assert.strictEqual(p.ctx.currentSettingsTab(), 'access');
  key(p.buttons[8], 'ArrowRight');
  assert.strictEqual(p.ctx.currentSettingsTab(), 'wifi');
  key(p.buttons[0], 'ArrowLeft');
  assert.strictEqual(p.ctx.currentSettingsTab(), 'access');
  key(p.buttons[8], 'Home');
  assert.strictEqual(p.ctx.currentSettingsTab(), 'wifi');
  key(p.buttons[0], 'End');
  assert.strictEqual(p.ctx.currentSettingsTab(), 'access');
});

test('the address #settings/mqtt opens MQTT; an empty or unknown part opens the first tab', () => {
  const p = page({ present: ['mqtt'] });
  p.ctx.applySettingsAddress('mqtt');
  assert.deepStrictEqual(shown(p), ['g-mqtt']);
  p.ctx.applySettingsAddress('');
  assert.deepStrictEqual(shown(p), ['g-wifi']);
  p.ctx.applySettingsAddress('nonsense');
  assert.deepStrictEqual(shown(p), ['g-wifi']);
  p.ctx.applySettingsAddress('g-mqtt');
  assert.deepStrictEqual(shown(p), ['g-mqtt']);
});

test('a tab click writes #settings/<group> with replaceState; opening by address writes nothing', () => {
  const p = page();
  p.ctx.initSettingsTabs();
  p.bar.listeners.click({ target: p.buttons[2] });
  assert.deepStrictEqual(p.urls, ['#settings/cpu']);
  p.ctx.applySettingsAddress('access');
  assert.deepStrictEqual(p.urls, ['#settings/cpu']);
});

test('a tab of an absent feature is never shown: its address falls back to the first tab', () => {
  const p = page();
  p.ctx.applySettingsAddress('mqtt');
  assert.deepStrictEqual(shown(p), ['g-wifi']);
  p.ctx.initSettingsTabs();
  p.bar.listeners.keydown({ target: p.buttons[2], key: 'ArrowRight', preventDefault() {} });
  assert.strictEqual(p.ctx.currentSettingsTab(), 'access');
});

test('R-12: a tab asked by the address before its feature shows opens once the feature shows', () => {
  const p = page();
  p.ctx.applySettingsAddress('mqtt');
  assert.strictEqual(p.ctx.currentSettingsTab(), 'wifi');
  p.buttons[4].hidden = false;
  p.ctx.refreshSettingsTabs();
  assert.strictEqual(p.ctx.currentSettingsTab(), 'mqtt');
  assert.deepStrictEqual(p.urls, []);
});

test('R-12: a tab the user picked meanwhile wins over the tab asked by the address', () => {
  const p = page();
  p.ctx.initSettingsTabs();
  p.ctx.applySettingsAddress('mqtt');
  p.bar.listeners.click({ target: p.buttons[2] });
  p.buttons[4].hidden = false;
  p.ctx.refreshSettingsTabs();
  assert.strictEqual(p.ctx.currentSettingsTab(), 'cpu');
});

test('R-12: the asked tab opens only once; a later refresh keeps the tab on show', () => {
  const p = page();
  p.ctx.applySettingsAddress('mqtt');
  p.buttons[4].hidden = false;
  p.ctx.refreshSettingsTabs();
  p.ctx.showSettingsTab('cpu', false, false);
  p.ctx.refreshSettingsTabs();
  assert.strictEqual(p.ctx.currentSettingsTab(), 'cpu');
});

test('an active tab whose feature goes away is replaced by the first tab on show', () => {
  const p = page({ present: ['mqtt'] });
  p.ctx.showSettingsTab('mqtt');
  p.buttons[4].hidden = true;
  p.ctx.refreshSettingsTabs();
  assert.strictEqual(p.ctx.currentSettingsTab(), 'wifi');
});

test('revealing a field of a hidden tab opens that tab', () => {
  const p = page({ present: ['mqtt'] });
  p.ctx.showSettingsTab('wifi');
  p.ctx.revealSettingsField(p.field);
  assert.deepStrictEqual(shown(p), ['g-mqtt']);
});

test('markup: tabs are buttons with aria-controls onto role=tabpanel fieldsets; no anchor chips remain', () => {
  const html = fs.readFileSync('web/index.html', 'utf8');
  const tabRe = /<button type="button" class="[^"]*" role="tab" id="stab-([a-z-]+)"\s+aria-controls="g-([a-z-]+)"/g;
  const tabs = [...html.matchAll(tabRe)];
  assert.deepStrictEqual(tabs.map(m => m[1]),
    ['wifi', 'power', 'cpu', 'grenton', 'mqtt', 'gate-alarm', 'tfbus', 'portal', 'access']);
  for (const [, id, target] of tabs) {
    assert.strictEqual(id, target);
    assert.match(html, new RegExp(`<fieldset class="pane group[^"]*" tabindex="-1" id="g-${id}" role="tabpanel" ` +
      `aria-labelledby="stab-${id}"`));
  }
  assert.ok(html.includes('role="tablist" aria-label="Grupy ustawień"'));
  assert.ok(!html.includes('class="toc"'));
});

// Wires a form with one MQTT field (inside the MQTT group) to the page; returns the field.
function wireMqttForm(p) {
  const url = { name: 'mqtt_url', value: 'mqtt://a:1883', type: 'text', dataset: {}, disabled: false,
    checkValidity: () => true,
    closest: sel => (sel === 'fieldset' || sel === 'fieldset.group' ? p.panels['g-mqtt'] : null) };
  const elements = [url];
  Object.assign(elements, { mqtt_url: url, wifi_pass: { value: '' }, mqtt_pass: { value: '' },
    portal_token: { value: '' }, mqtt_enabled: { checked: true } });
  p.ctx.form = () => ({ elements, querySelector: () => url });
  p.ctx.CSS = { escape: x => x };
  p.ctx.configLoaded = { mqtt_url: 'mqtt://a:1883' };
  return url;
}

test('a group with changes shows its dot on the tab (data-changed), none without', () => {
  const p = page({ present: ['mqtt'] });
  const url = wireMqttForm(p);
  p.ctx.refreshSaveBar({});
  assert.strictEqual(p.buttons[4].has('data-changed'), false);
  url.value = 'mqtt://b:1883';
  p.ctx.refreshSaveBar(p.ctx.changedFields());
  assert.strictEqual(p.buttons[4].has('data-changed'), true);
  assert.strictEqual(p.buttons[0].has('data-changed'), false);
  url.value = 'mqtt://a:1883';
  p.ctx.refreshSaveBar(p.ctx.changedFields());
  assert.strictEqual(p.buttons[4].has('data-changed'), false);
});

test('a typed value survives a tab switch and is still a change to save', () => {
  const p = page({ present: ['mqtt'] });
  const url = wireMqttForm(p);
  p.ctx.showSettingsTab('mqtt');
  url.value = 'mqtt://b:1883';
  p.ctx.showSettingsTab('cpu');
  p.ctx.showSettingsTab('wifi');
  assert.strictEqual(url.value, 'mqtt://b:1883');
  assert.deepStrictEqual({ ...p.ctx.changedFields() }, { mqtt_url: 'mqtt://b:1883' });
});

test('a failed check in a hidden tab opens that tab and focuses the field', () => {
  const p = page({ present: ['mqtt'] });
  const url = wireMqttForm(p);
  url.value = 'not a url';
  url.focus = () => { url.focused = true; };
  p.ctx.showSettingsTab('wifi');
  p.ctx.editableFields = () => [url];
  p.ctx.fieldMessage = () => 'Zły adres.';
  p.ctx.setFieldError = () => {};
  assert.strictEqual(p.ctx.validateForm(), false);
  assert.deepStrictEqual(shown(p), ['g-mqtt']);
  assert.strictEqual(url.focused, true);
});
