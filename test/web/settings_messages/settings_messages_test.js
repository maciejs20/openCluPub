// Tests of the range messages of the settings form (web/js/settings.js FIELD_CHECKS): the limits come from named
// constants that mirror lib/core/settings_model, and the Polish texts keep their exact wording and digit grouping.
// Run from the project root: node --test test/web/settings_messages/settings_messages_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

const checks = () => loadPage(['settings']).FIELD_CHECKS;

test('power time messages keep their wording', () => {
  const c = checks();
  assert.strictEqual(c.screen_off_s(9), 'Dozwolone 0 (nigdy) albo 10–86 400 s.');
  assert.strictEqual(c.screen_off_s(86400), '');
  assert.strictEqual(c.screen_off_s(86401), 'Dozwolone 0 (nigdy) albo 10–86 400 s.');
  assert.strictEqual(c.deep_sleep_s(29), 'Dozwolone 0 (nigdy) albo 30–604 800 s.');
  assert.strictEqual(c.wake_interval_s(604801), 'Dozwolone 0 (tylko dotyk) albo 60–604 800 s.');
});

test('serial number messages keep their wording', () => {
  const c = checks();
  assert.strictEqual(c.clu_sn(2147483647), '');
  assert.strictEqual(c.clu_sn(2147483648), 'Dozwolone 1–2 147 483 647 albo wybierz „Z adresu MAC”.');
  assert.strictEqual(c.tfbus_sn(4294967294), '');
  assert.strictEqual(c.tfbus_sn(4294967295), 'Dozwolone 1–4 294 967 294.');
});

test('TF-Bus line and sensor messages keep their wording', () => {
  const c = checks();
  assert.strictEqual(c.tfbus_baud(9599), 'Dozwolone 9600–250 000 bit/s.');
  assert.strictEqual(c.tfbus_baud(250000), '');
  assert.strictEqual(c.tfbus_temp_c(-201), 'Dozwolone −20,0–50,0 °C, jedno miejsce po przecinku.');
  assert.strictEqual(c.tfbus_light(1001), 'Dozwolone 0,0–100,0%, jedno miejsce po przecinku.');
});

test('MQTT time messages keep their wording', () => {
  const c = checks();
  assert.strictEqual(c.mqtt_keepalive_s(9), 'Dozwolone 10–3600 s.');
  assert.strictEqual(c.mqtt_keepalive_s(3600), '');
  assert.strictEqual(c.mqtt_timeout_s(86401), 'Dozwolone 0–86 400 s.');
  assert.strictEqual(c.mqtt_temps_period_s(3601), 'Dozwolone 10–3600 s.');
});
