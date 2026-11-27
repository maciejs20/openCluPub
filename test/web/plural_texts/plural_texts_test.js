// Tests of the counted fault texts of web/js/onewire.js and web/js/status.js (FAULT_DETAIL of onewire.sensorLost,
// onewire.bindingInvalid, onewire.duplicateRom, modbus.channelErrors, modbus.bindingInvalid, read through faultItems):
// a count takes the Polish plural form of its noun and verb, never „czujnik(i)” or „port(y)”.
// Run from the project root: node --test test/web/plural_texts/plural_texts_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// Polish plural rule of util.js (espPlatform), copied as the stand-in global the page scripts call.
function plural(n, one, few, many) {
  if (n === 1) return one;
  const d = n % 10;
  const t = n % 100;
  return d >= 2 && d <= 4 && (t < 12 || t > 14) ? few : many;
}

// The page scripts with the globals their fault texts call.
function page() {
  return loadPage(['status', 'onewire'], { plural, nf: (n) => String(n), selectTab() {}, openPluginPane() {},
    fmtDuration: (s) => `${s} s` });
}

// Explanation of fault `code` from `source` with status `s` (without the "Źródło" tail).
function textOf(code, source, s) {
  const st = { device: { uptime_s: 1 }, ...s, faults: [{ code, source, severity: 'warning', since: 1 }] };
  return page().faultItems(st)[0].text.replace(/ Źródło: .*$/, '');
}

test('one unbound lost thermometer is singular, five take the genitive plural', () => {
  const ow = (lost) => ({ onewire: { lost, lost_sensors: [], buses: [{ id: 'ow1', state: 'ok', lost }] } });
  assert.strictEqual(textOf('onewire.sensorLost', 'ow1', ow(1)),
    '1 niepodpięty czujnik nie odpowiada w kolejnych odczytach.');
  assert.strictEqual(textOf('onewire.sensorLost', 'ow1', ow(5)),
    '5 niepodpiętych czujników nie odpowiada w kolejnych odczytach.');
});

test('two wrong thermometer bindings use the plural verb', () => {
  assert.strictEqual(textOf('onewire.bindingInvalid', 'onewire', { onewire: { binding_issues: 2 } }),
    '2 porty wskazują czujnik 1-Wire błędnie (zły zapis ROM, port inny niż temperatura czujnika ONE_WIRE albo '
    + 'wyłączona wtyczka).');
});

test('one thermometer on two buses is named with a singular pronoun', () => {
  assert.strictEqual(textOf('onewire.duplicateRom', 'ow1',
    { onewire: { buses: [{ id: 'ow1', state: 'ok', duplicate_roms: 1 }] } }),
  '1-Wire ow1: 1 czujnik znaleziony też na innej magistrali – odczytuje go tamta. Sprawdź, czy jeden przewód nie '
    + 'jest podłączony do dwóch pinów.');
});

test('Modbus failing channels and error count take their plural forms', () => {
  assert.strictEqual(textOf('modbus.channelErrors', 'modbus', { modbus: { failing: 3, errors: 1 } }),
    '3 kanały z błędem ostatniego zapytania (od startu 1 błąd).');
});

test('Modbus wrong bindings: one port is singular', () => {
  assert.strictEqual(textOf('modbus.bindingInvalid', 'modbus', { modbus: { binding_issues: 1 } }),
    '1 port wskazuje kanał, którego nie ma albo który nie pasuje do portu.');
});
