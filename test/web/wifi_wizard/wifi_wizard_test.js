// Tests of the Wi-Fi setup wizard card of web/js/wifi_wizard.js (espPlatform contract section 26): the field checks
// that mirror the device (wizardSsidError, wizardPassError) and the text of every trial state (wizardView).
// Run from the project root: node --test test/web/wifi_wizard/wifi_wizard_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const vm = require('node:vm');

// Runs web/js/wifi_wizard.js in a fresh context and returns it.
function load() {
  const ctx = vm.createContext({ onPageStart() {}, TextEncoder });
  vm.runInContext(fs.readFileSync('web/js/wifi_wizard.js', 'utf8'), ctx);
  return ctx;
}

const SSID_ERR = 'Podaj nazwę sieci (1–32 znaki).';
const PASS_ERR = 'Hasło sieci: puste albo 8–63 znaki lub 64 cyfry szesnastkowe.';

test('network name: empty refused, 1 and 32 bytes accepted, 33 bytes refused', () => {
  const w = load();
  assert.strictEqual(w.wizardSsidError(''), SSID_ERR);
  assert.strictEqual(w.wizardSsidError('a'), '');
  assert.strictEqual(w.wizardSsidError('a'.repeat(32)), '');
  assert.strictEqual(w.wizardSsidError('a'.repeat(33)), SSID_ERR);
});

test('network name: counted in bytes, a control byte refused', () => {
  const w = load();
  assert.strictEqual(w.wizardSsidError('ą'.repeat(16)), '');
  assert.strictEqual(w.wizardSsidError('ą'.repeat(17)), SSID_ERR);
  assert.strictEqual(w.wizardSsidError('a\tb'), SSID_ERR);
});

test('network password: empty, 8 and 63 accepted; 7 and 64 non-hex refused; 64 hex accepted', () => {
  const w = load();
  assert.strictEqual(w.wizardPassError(''), '');
  assert.strictEqual(w.wizardPassError('1234567'), PASS_ERR);
  assert.strictEqual(w.wizardPassError('12345678'), '');
  assert.strictEqual(w.wizardPassError('x'.repeat(63)), '');
  assert.strictEqual(w.wizardPassError('x'.repeat(64)), PASS_ERR);
  assert.strictEqual(w.wizardPassError('aF'.repeat(32)), '');
});

test('idle: no text, form free', () => {
  assert.deepStrictEqual({ ...load().wizardView({ state: 'idle' }) }, { text: '', kind: '', busy: false });
});

test('connecting, join stage: network, channel and seconds left', () => {
  const v = load().wizardView({ state: 'connecting', stage: 'join', ssid: 'Dom', channel: 11, remainingMs: 4100 });
  assert.deepStrictEqual({ ...v }, { text: 'Łączenie z „Dom”, kanał 11 (5 s)…', kind: '', busy: true });
});

test('connecting, join stage without a known channel', () => {
  const v = load().wizardView({ state: 'connecting', stage: 'join', ssid: 'Dom', channel: 0, remainingMs: 0 });
  assert.strictEqual(v.text, 'Łączenie z „Dom” (0 s)…');
});

test('connecting, address stage', () => {
  const v = load().wizardView({ state: 'connecting', stage: 'address', ssid: 'Dom', remainingMs: 15000 });
  assert.deepStrictEqual({ ...v }, { text: 'Połączono z „Dom”, czekam na adres IP (15 s)…', kind: '', busy: true });
});

test('saving', () => {
  const v = load().wizardView({ state: 'saving', ssid: 'Dom', ip: '192.0.2.5' });
  assert.deepStrictEqual({ ...v },
    { text: 'Połączono z „Dom” (adres 192.0.2.5). Zapisywanie ustawień…', kind: '', busy: true });
});

test('restarting: countdown, host name, address and the AP that goes away', () => {
  const v = load().wizardView({ state: 'restarting', ssid: 'Dom', ip: '192.0.2.5', hostname: 'openclu-1',
    apSsid: 'openClu-ABCD', restartInMs: 9500 });
  assert.deepStrictEqual({ ...v }, { text: 'Połączono z „Dom”. openClu uruchomi się ponownie za 10 s. Potem połącz ' +
    'się z siecią „Dom” i otwórz http://openclu-1.local lub http://192.0.2.5; sieć konfiguracyjna „openClu-ABCD” ' +
    'zniknie.', kind: 'ok', busy: true });
});

test('failed: every reason has its text, the form is free', () => {
  const w = load();
  const texts = { wrongPassword: 'złe hasło sieci', notFound: 'sieci nie ma w zasięgu',
    noAddress: 'sieć nie przydzieliła adresu IP', timeout: 'upłynął czas łączenia',
    saveFailed: 'nie udało się zapisać ustawień' };
  for (const [reason, text] of Object.entries(texts)) {
    assert.deepStrictEqual({ ...w.wizardView({ state: 'failed', reason, ssid: 'Dom' }) },
      { text: `Nie połączono z „Dom”: ${text}. Poprzednie ustawienia zostają.`, kind: 'err', busy: false });
  }
});
