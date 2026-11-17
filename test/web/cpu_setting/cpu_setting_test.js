// Tests of the CPU clock setting of the settings page (web/js/settings.js, web/index.html #g-cpu, 1.11.0): the select
// offers exactly 80/160/240/auto, the stored value is shown, a change is sent as {"cpu_clock": ...}, and the hint
// names the clock of the last status (the range under auto, the MHz of a fixed clock).
// Run from the project root: node --test test/web/cpu_setting/cpu_setting_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// The settings script with a form holding only the CPU clock select; returns the context and the select.
function page() {
  const select = { name: 'cpu_clock', type: 'select-one', value: '', dataset: {}, closest: () => null };
  const elements = [select];
  elements.wifi_pass = { value: '' };
  elements.mqtt_pass = { value: '' };
  elements.portal_token = { value: '' };
  const texts = {};
  const ctx = loadPage(['settings'], {
    $: () => ({ checked: false, hidden: false }),
    $$: () => [],
    setText: (id, v) => { texts[id] = v; },
  });
  ctx.form = () => ({ elements });
  ctx.setTag = () => {};
  ctx.fillSecretKey = () => {};
  ctx.refreshForm = () => {};
  return { ctx, select, texts };
}

// Fixture GET /api/config answer `name` with cpu_clock set to `value`.
function config(name, value) {
  const cfg = JSON.parse(fs.readFileSync(`test/web/fixtures/${name}/config.json`, 'utf8'));
  cfg.cpu_clock = value;
  return cfg;
}

test('the select offers exactly 80, 160, 240 and auto', () => {
  const html = fs.readFileSync('web/index.html', 'utf8');
  const sel = /<select id="f-cpu-clock" name="cpu_clock">([\s\S]*?)<\/select>/.exec(html)[1];
  const values = [...sel.matchAll(/<option value="([^"]*)"/g)].map(m => m[1]);
  assert.deepStrictEqual(values, ['80', '160', '240', 'auto']);
});

test('the stored value is shown in the select', () => {
  const { ctx, select } = page();
  ctx.fillForm(config('kc868-a2v3', 'auto'));
  assert.strictEqual(select.value, 'auto');
});

test('a changed value is sent as cpu_clock, an unchanged one not at all', () => {
  const { ctx, select } = page();
  ctx.configLoaded = config('ok', '240');
  select.value = '240';
  assert.deepStrictEqual({ ...ctx.changedFields() }, {});
  select.value = '80';
  assert.deepStrictEqual({ ...ctx.changedFields() }, { cpu_clock: '80' });
});

test('the hint under auto names the range', () => {
  const { ctx, texts } = page();
  ctx.refreshCpuClockHint({ cpu_mode: 'auto', cpu_mhz: 80 });
  assert.strictEqual(texts['cpu-clock-hint'], 'Teraz: auto (80–240 MHz).');
});

test('the hint of a fixed clock names its MHz', () => {
  const { ctx, texts } = page();
  ctx.refreshCpuClockHint({ cpu_mode: '160', cpu_mhz: 160 });
  assert.strictEqual(texts['cpu-clock-hint'], 'Teraz: 160 MHz.');
});

test('the hint is empty without a known clock', () => {
  const { ctx } = page();
  assert.strictEqual(ctx.cpuClockHint(undefined), '');
  assert.strictEqual(ctx.cpuClockHint({ cpu_mode: '?' }), '');
});
