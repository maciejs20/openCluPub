// Tests of the CLU serial number choice (web/js/clu_sn.js with web/js/settings.js, op. 2026-11-26): „Z adresu MAC”
// | „Własny”, initial state per clu_sn_auto, mode switches, prefill, validation, the save body, changed state.
// Run from the project root: node --test test/web/clu_sn/clu_sn_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// A form control stand-in named `name`.
function control(name, value, extra = {}) {
  return { name, type: 'text', value, disabled: false, hidden: false, dataset: {}, closest: () => null,
    checkValidity: () => true, ...extra };
}

// The settings scripts with a form holding the serial number input and the two mode radios.
function page() {
  const sn = control('clu_sn', '', { dataset: { number: '' } });
  const mac = control('clu_sn_mode', 'mac', { type: 'radio', checked: false });
  const own = control('clu_sn_mode', 'own', { type: 'radio', checked: false });
  const elements = [mac, own, sn];
  Object.assign(elements, { clu_sn: sn, clu_sn_mode: [mac, own], wifi_pass: { value: '' }, mqtt_pass: { value: '' },
    portal_token: { value: '' }, mqtt_enabled: { checked: true } });
  const text = { textContent: '' };
  const box = { hidden: true };
  const byId = { 'f-sn-mac-num': text, 'f-sn-mac': box };
  const ctx = loadPage(['settings'], {
    document: { getElementById: id => byId[id] || null },
    $: () => ({ checked: false, hidden: false }),
    $$: () => [],
    setText() {},
  });
  ctx.form = () => ({ elements });
  ctx.setTag = () => {};
  ctx.fillSecretKey = () => {};
  ctx.refreshForm = () => {};
  return { ctx, sn, mac, own, text, box };
}

// Loads `cfg` as GET /api/config.
function load(p, cfg) {
  p.ctx.configLoaded = cfg;
  p.ctx.fillForm(cfg);
}

// Picks `radio` as the user does: checked, then the page's change handling.
function pick(p, radio) {
  p.mac.checked = radio === p.mac;
  p.own.checked = radio === p.own;
  p.ctx.cluSnModeChanged();
}

// The save body for the serial number: the changed fields as a plain object.
function body(p) {
  return { ...p.ctx.changedFields() };
}

const kMacCfg = { clu_sn: 1164473660, clu_sn_auto: true, clu_sn_mac: 1164473660 };
const kOwnCfg = { clu_sn: 4242, clu_sn_auto: false, clu_sn_mac: 1164473660 };

test('clu_sn_auto true: „Z adresu MAC”, the number as text, the input locked, no change', () => {
  const p = page();
  load(p, kMacCfg);
  assert.strictEqual(p.mac.checked, true);
  assert.strictEqual(p.own.checked, false);
  assert.strictEqual(p.text.textContent, '1164473660');
  assert.strictEqual(p.box.hidden, false);
  assert.strictEqual(p.sn.disabled, true);
  assert.strictEqual(p.sn.hidden, true);
  assert.deepStrictEqual(body(p), {});
});

test('clu_sn_auto false: „Własny” is chosen with the stored number in the input, no change', () => {
  const p = page();
  load(p, kOwnCfg);
  assert.strictEqual(p.own.checked, true);
  assert.strictEqual(p.sn.value, '4242');
  assert.strictEqual(p.sn.disabled, false);
  assert.strictEqual(p.sn.hidden, false);
  assert.strictEqual(p.box.hidden, true);
  assert.deepStrictEqual(body(p), {});
});

test('MAC to own pre-fills the MAC number and a typed number is sent, not 0 (the lost-number bug)', () => {
  const p = page();
  load(p, kMacCfg);
  pick(p, p.own);
  assert.strictEqual(p.sn.value, '1164473660');
  assert.strictEqual(p.sn.disabled, false);
  assert.deepStrictEqual(body(p), { clu_sn: 1164473660 });
  p.sn.value = '777';
  assert.deepStrictEqual(body(p), { clu_sn: 777 });
});

test('own to MAC and back keeps the typed own number; MAC mode sends 0', () => {
  const p = page();
  load(p, kMacCfg);
  pick(p, p.own);
  p.sn.value = '777';
  pick(p, p.mac);
  assert.strictEqual(p.sn.disabled, true);
  assert.deepStrictEqual(body(p), {});
  pick(p, p.own);
  assert.strictEqual(p.sn.value, '777');
  assert.deepStrictEqual(body(p), { clu_sn: 777 });
});

test('stored own number: MAC mode sends 0, back to own clears the change', () => {
  const p = page();
  load(p, kOwnCfg);
  pick(p, p.mac);
  assert.deepStrictEqual(body(p), { clu_sn: 0 });
  assert.strictEqual(p.text.textContent, '1164473660');
  pick(p, p.own);
  assert.strictEqual(p.sn.value, '4242');
  assert.deepStrictEqual(body(p), {});
});

test('a firmware without clu_sn_mac shows a dash in MAC mode and pre-fills nothing', () => {
  const p = page();
  load(p, { clu_sn: 0, clu_sn_auto: true });
  assert.strictEqual(p.text.textContent, '–');
  pick(p, p.own);
  assert.strictEqual(p.sn.value, '');
});

test('editing the own number marks a change; typing the loaded number back clears it', () => {
  const p = page();
  load(p, kOwnCfg);
  p.sn.value = '4243';
  assert.deepStrictEqual(body(p), { clu_sn: 4243 });
  p.sn.value = '4242';
  assert.deepStrictEqual(body(p), {});
});

test('own number validation: 1 and 2147483647 pass; 0, 2147483648, empty and non-digits are refused', () => {
  const p = page();
  load(p, kOwnCfg);
  const message = text => {
    p.sn.value = text;
    return p.ctx.fieldMessage(p.sn);
  };
  assert.strictEqual(message('1'), '');
  assert.strictEqual(message('2147483647'), '');
  for (const bad of ['0', '2147483648', '', '12a', '1e3', '-5', '4 2']) {
    assert.notStrictEqual(message(bad), '', `"${bad}" must be refused`);
  }
});

test('the MAC mode input is not validated even when empty', () => {
  const p = page();
  load(p, kMacCfg);
  assert.strictEqual(p.ctx.fieldMessage(p.sn), '');
});

test('the page marks the markup: radios, hidden input and the exact hint', () => {
  const html = fs.readFileSync('web/index.html', 'utf8');
  assert.ok(html.includes('<span>Z adresu MAC</span>') && html.includes('<span>Własny</span>'));
  assert.ok(html.includes('wyliczony z adresu MAC tej płytki'));
  assert.ok(html.replace(/\s+/g, ' ').includes('Numer musi być taki sam jak w projekcie Object Manager. ' +
    'Po zmianie wyszukaj sterownik ponownie w Object Manager.'));
  assert.ok(!html.includes('Ustaw sam z MAC'));
});
