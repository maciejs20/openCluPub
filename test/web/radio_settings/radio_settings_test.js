// Tests of the radio options of the settings page (web/js/settings.js, web/index.html „Sieć”, 2.0.0, Z-1023,
// Z-1018): the rows „Przechodzenie między punktami dostępu” (wifi_roaming) and „Uśpienie przy bezczynności”
// (light_sleep) show only when GET /api/config has their key (the firmware writes wifi_roaming on boards with Wi-Fi
// and light_sleep on boards with Wi-Fi and without Ethernet), a change is sent as a bool, and the refusal note follows
// power.light_sleep_refused of the status.
// Run from the project root: node --test test/web/radio_settings/radio_settings_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// A checkbox control named `name` inside its own setting row.
function checkbox(name) {
  const row = { hidden: false };
  return { name, type: 'checkbox', checked: false, dataset: {}, row, closest: sel => (sel === '.srow' ? row : null) };
}

// The settings script with a form holding the two switches; returns the context, the controls and the note.
function page() {
  const roam = checkbox('wifi_roaming');
  const sleep = checkbox('light_sleep');
  const elements = [roam, sleep];
  elements.wifi_pass = { value: '' };
  elements.mqtt_pass = { value: '' };
  elements.portal_token = { value: '' };
  const note = { hidden: true };
  const ctx = loadPage(['settings'], {
    document: { getElementById: () => null },
    $: sel => (sel === '#light-sleep-refused' ? note : { checked: false, hidden: false }),
    $$: () => [],
    setText: () => {},
  });
  ctx.form = () => ({ elements });
  ctx.setTag = () => {};
  ctx.fillSecretKey = () => {};
  ctx.refreshForm = () => {};
  return { ctx, roam, sleep, note };
}

// Fixture GET /api/config answer `name` with the radio keys a board of `wifi` / `ethernet` gets from the firmware
// (config_store::kFields).
function config(name, wifi, ethernet) {
  const cfg = JSON.parse(fs.readFileSync(`test/web/fixtures/${name}/config.json`, 'utf8'));
  delete cfg.wifi_roaming;
  delete cfg.light_sleep;
  if (wifi) cfg.wifi_roaming = true;
  if (wifi && !ethernet) cfg.light_sleep = false;
  return cfg;
}

test('a Wi-Fi board without Ethernet shows both rows with the stored values', () => {
  const { ctx, roam, sleep } = page();
  ctx.fillForm(config('ok', true, false));
  assert.strictEqual(roam.row.hidden, false);
  assert.strictEqual(sleep.row.hidden, false);
  assert.strictEqual(roam.checked, true);
  assert.strictEqual(sleep.checked, false);
});

test('a board with Wi-Fi and Ethernet (KC868-A2v3) shows roaming only', () => {
  const { ctx, roam, sleep } = page();
  ctx.fillForm(config('kc868-a2v3', true, true));
  assert.strictEqual(roam.row.hidden, false);
  assert.strictEqual(sleep.row.hidden, true);
});

test('a board without Wi-Fi shows neither row', () => {
  const { ctx, roam, sleep } = page();
  ctx.fillForm(config('kc868-a2v3', false, true));
  assert.strictEqual(roam.row.hidden, true);
  assert.strictEqual(sleep.row.hidden, true);
});

test('a changed switch is sent as a bool, an unchanged one not at all', () => {
  const { ctx, roam, sleep } = page();
  ctx.configLoaded = config('ok', true, false);
  ctx.fillForm(ctx.configLoaded);
  assert.deepStrictEqual({ ...ctx.changedFields() }, {});
  roam.checked = false;
  sleep.checked = true;
  assert.deepStrictEqual({ ...ctx.changedFields() }, { wifi_roaming: false, light_sleep: true });
});

test('the refusal note follows power.light_sleep_refused', () => {
  const { ctx, note } = page();
  ctx.refreshLightSleepNote({ power: { light_sleep_refused: true } });
  assert.strictEqual(note.hidden, false);
  ctx.refreshLightSleepNote({ power: { light_sleep_refused: false } });
  assert.strictEqual(note.hidden, true);
  ctx.refreshLightSleepNote(null);
  assert.strictEqual(note.hidden, true);
});

test('the page has both switches with their names and the note', () => {
  const html = fs.readFileSync('web/index.html', 'utf8');
  assert.ok(html.includes('<input name="wifi_roaming" id="f-wifi-roaming" type="checkbox"'));
  assert.ok(html.includes('<input name="light_sleep" id="f-light-sleep" type="checkbox"'));
  const note = /id="light-sleep-refused" hidden>Płytka odmówiła uśpienia – ustawienie nie\s+działa\.<\/p>/;
  assert.ok(note.test(html));
});
