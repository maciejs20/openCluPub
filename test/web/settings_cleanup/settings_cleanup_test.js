// Tests of the settings page changes of 1.29.0 in web/js/settings.js (op. 2026-11-26): the CLU serial number and Secret
// Key checks before sending, no TLS on the page (a stored mqtts:// address
// is shown as mqtt:// and saving turns TLS off) and one unit in the duration hints.
// Run from the project root: node --test test/web/settings_cleanup/settings_cleanup_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const vm = require('node:vm');
const { loadPage } = require('../support/page_load');

// fmtDuration() of the shared util.js (espPlatform), taken alone.
const kFmtDuration = /^function fmtDuration\(s\) \{[\s\S]*?^\}/m.exec(
  fs.readFileSync('platform/web/js/util.js', 'utf8'))[0];

// A form control stand-in named `name` with `value`; `number` marks a data-number field.
function field(name, value, number = false) {
  return { name, type: 'text', value, disabled: false, dataset: number ? { number: '' } : {}, closest: () => null,
    checkValidity: () => true };
}

// The settings script with a form holding the CLU serial number, the Secret Key, the broker address and one duration
// field, the CLU serial number mode radios and the TLS notice; returns the context and the stand-ins.
function page() {
  const sn = field('clu_sn', '', true);
  const pass = field('clu_pass', '');
  const url = field('mqtt_url', '');
  const period = field('mqtt_temps_period_s', '', true);
  const elements = [sn, pass, url, period];
  Object.assign(elements, { clu_sn: sn, clu_pass: pass, mqtt_url: url, mqtt_temps_period_s: period,
    mqtt_enabled: { checked: true }, wifi_pass: { value: '' }, mqtt_pass: { value: '' },
    portal_token: { value: '' } });
  const mac = { name: 'clu_sn_mode', type: 'radio', value: 'mac', checked: false };
  const own = { name: 'clu_sn_mode', type: 'radio', value: 'own', checked: false };
  const modes = [mac, own];
  elements.push(...modes);
  elements.clu_sn_mode = modes;
  const macText = { textContent: '', hidden: false };
  const macBox = { hidden: false };
  const note = { hidden: true };
  const hint = { dataset: { dur: 'mqtt_temps_period_s' }, textContent: '10–3600 s.' };
  const byId = { 'f-sn-mac-num': macText, 'f-sn-mac': macBox, 'mqtt-tls-off': note };
  const ctx = loadPage(['settings'], {
    document: { getElementById: id => byId[id] || null },
    $: sel => byId[sel.slice(1)] || { checked: false, hidden: false },
    $$: sel => (sel === '[data-dur]' ? [hint] : []),
    setText() {},
  });
  vm.runInContext(kFmtDuration, ctx);
  ctx.form = () => ({ elements });
  ctx.setTag = () => {};
  ctx.fillSecretKey = () => {};
  ctx.refreshForm = () => {};
  ctx.refreshMqttPublish = () => {};
  return { ctx, sn, pass, url, period, mac, own, note, hint };
}

// Loads `cfg` as GET /api/config into the page.
function load(p, cfg) {
  p.ctx.configLoaded = cfg;
  p.ctx.fillForm(cfg);
}

// The changed fields as a plain object.
function changed(p) {
  return { ...p.ctx.changedFields() };
}

// Message of the page check of setting `name` for value `v`.
function check(p, name, v) {
  return vm.runInContext('FIELD_CHECKS', p.ctx)[name](v, p.ctx.form());
}

const kBase = { clu_sn: 123456, clu_pass_set: true, mqtt_url: 'mqtt://broker:1883', mqtt_temps_period_s: 60 };

test('a typed serial number: 1 and 2147483647 pass, 0 and 2147483648 are refused', () => {
  const p = page();
  assert.strictEqual(check(p, 'clu_sn', 1), '');
  assert.strictEqual(check(p, 'clu_sn', 2147483647), '');
  const refused = 'Dozwolone 1–2 147 483 647 albo wybierz „Z adresu MAC”.';
  assert.strictEqual(check(p, 'clu_sn', 0).replace(/\s/g, ' '), refused);
  assert.strictEqual(check(p, 'clu_sn', 2147483648).replace(/\s/g, ' '), refused);
});

test('the Secret Key needs exactly 8 printable characters; empty means no change', () => {
  const p = page();
  const refused = 'Dokładnie 8 znaków drukowalnych ASCII, bez spacji.';
  assert.strictEqual(check(p, 'clu_pass', 'Abcdefg8'), '');
  assert.strictEqual(check(p, 'clu_pass', ''), '');
  assert.strictEqual(check(p, 'clu_pass', 'Abcdef7'), refused);
  assert.strictEqual(check(p, 'clu_pass', 'Abcdefgh9'), refused);
  assert.strictEqual(check(p, 'clu_pass', 'Abc defg'), refused);
});

test('mqttPlainUrl turns only a leading mqtts:// into mqtt://', () => {
  const p = page();
  assert.strictEqual(p.ctx.mqttPlainUrl('mqtts://broker:8883'), 'mqtt://broker:8883');
  assert.strictEqual(p.ctx.mqttPlainUrl('mqtt://broker:1883'), 'mqtt://broker:1883');
  assert.strictEqual(p.ctx.mqttPlainUrl(''), '');
});

test('a stored mqtts:// address shows as mqtt:// with the notice, and saving sends mqtt://', () => {
  const p = page();
  load(p, { ...kBase, mqtt_url: 'mqtts://broker:8883' });
  p.ctx.refreshMqttGroup();
  assert.strictEqual(p.url.value, 'mqtt://broker:8883');
  assert.strictEqual(p.note.hidden, false);
  assert.deepStrictEqual(changed(p), { mqtt_url: 'mqtt://broker:8883' });
});

test('a plain mqtt:// address shows no notice; the page refuses a typed mqtts:// address', () => {
  const p = page();
  load(p, kBase);
  p.ctx.refreshMqttGroup();
  assert.strictEqual(p.note.hidden, true);
  assert.strictEqual(check(p, 'mqtt_url', 'mqtt://broker:1883'), '');
  assert.strictEqual(check(p, 'mqtt_url', 'mqtts://broker:8883'), 'mqtt://host:port, port 1–65 535 (bez TLS).');
});

test('the page has no TLS controls: no certificate choice and no CA upload', () => {
  const html = fs.readFileSync('web/index.html', 'utf8');
  for (const id of ['f-mqtt-tls', 'f-mqtt-ca', 'mqtt_tls_verify']) assert.strictEqual(html.includes(id), false, id);
});

test('a duration hint shows one unit only, never seconds and minutes together', () => {
  const p = page();
  load(p, kBase);
  for (const [v, text] of [['45', '45 s'], ['60', '1 min'], ['90', '1 min 30 s'], ['3600', '1 h 0 min']]) {
    p.period.value = v;
    p.ctx.updateDurations();
    assert.strictEqual(p.hint.textContent, text);
  }
});

test('the settings page hint names only the admin password as saved separately, no CA certificate', () => {
  const html = fs.readFileSync('web/index.html', 'utf8');
  const hint = /<h1 id="settings-title">Ustawienia<\/h1>\s*<p class="hint">([^<]*)<\/p>/.exec(html);
  assert.strictEqual(hint[1], 'Hasło administratora zapisujesz osobno, przy jego polu.');
  assert.strictEqual(/certyfikat CA/i.test(html), false);
});

test('the missing CA error points to saving an mqtt:// address, not to a CA upload on the page', () => {
  const src = fs.readFileSync('web/js/mqtt.js', 'utf8');
  const text = /^ {2}ca_missing: '([^']*)',$/m.exec(src)[1];
  assert.strictEqual(text,
    'brak certyfikatu CA dla adresu mqtts:// – zapisz adres mqtt:// w „Ustawienia” › „MQTT”');
});
