// Tests of web/js/onewire_bind.js owBusCell (Z-1000, Z-1001): the state cell of a 1-Wire bus pin on "Źródła" shows
// the short badge word with the full sentence in the title, and an empty bus that waits for its first sensor is
// „brak czujników” with the LED off instead of a yellow warning.
// Run from the project root: node --test test/web/ow_bus_cell/ow_bus_cell_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// owBusCell of the page script as plain data.
function cell(bus, awaiting) {
  const ctx = loadPage(['onewire', 'onewire_bind']);
  return JSON.parse(JSON.stringify(ctx.owBusCell(bus, awaiting)));
}

test('no_devices while awaiting sensors: LED off, „brak czujników”', () => {
  assert.deepStrictEqual(cell({ state: 'no_devices' }, true), { led: 'off', text: 'brak czujników',
    title: 'Brak czujników: podłącz termometr, openClu znajdzie go sam.' });
});

test('no_devices without awaiting: warning, short word, full sentence in the title', () => {
  assert.deepStrictEqual(cell({ state: 'no_devices' }, false), { led: 'warn', text: 'brak czujników',
    title: 'brak odpowiedzi czujników (brak urządzeń albo rezystora 4,7 kΩ)' });
});

test('ok and off buses', () => {
  assert.deepStrictEqual(cell({ state: 'ok' }, false), { led: 'ok', text: 'działa', title: 'działa' });
  assert.deepStrictEqual(cell({ state: 'off' }, true), { led: 'off', text: 'wyłączona', title: 'wyłączona' });
});

test('a fault state stays a warning also while awaiting', () => {
  assert.deepStrictEqual(cell({ state: 'bus_error' }, true), { led: 'warn', text: 'błąd magistrali',
    title: 'magistrala nie odpowiada poprawnie (zakłócenia, zwarcie)' });
});

test('every short word fits the cell (at most 20 characters)', () => {
  for (const state of ['off', 'no_pin', 'pin_conflict', 'driver_error', 'no_devices', 'bus_error', 'ok']) {
    assert.ok([...cell({ state }, false).text].length <= 20, state);
  }
});

test('no bus for the pin: warning with the generic name', () => {
  assert.deepStrictEqual(cell(null, false), { led: 'warn', text: 'magistrala 1-Wire', title: 'magistrala 1-Wire' });
});
