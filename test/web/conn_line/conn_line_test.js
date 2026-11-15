// Tests of the header connection line of web/js/status.js (connLine): the setup state of a new device says
// connected although its /api/status answers 401, and the other states keep their texts.
// Run from the project root: node --test test/web/conn_line/conn_line_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// connLine of the page script; fmtDuration of the shared util stands in as "<n> s".
function line(c) {
  return loadPage(['status'], { fmtDuration: (s) => s + ' s' }).connLine(c);
}

test('setup state with a refused status poll is connected, not "no answer"', () => {
  assert.deepStrictEqual([...line({ setup: true, lastOkAt: 0, fails: 1 })], ['ok', 'Połączono']);
});

test('before the first answer the line waits', () => {
  assert.deepStrictEqual([...line({ setup: false, lastOkAt: 0, fails: 0 })], ['wait', 'Łączenie…']);
});

test('failures without an earlier answer say no answer', () => {
  assert.deepStrictEqual([...line({ setup: false, lastOkAt: 0, fails: 1 })], ['err', 'Brak odpowiedzi']);
});

test('failures after an answer count the time since it', () => {
  assert.deepStrictEqual([...line({ setup: false, lastOkAt: 1000, fails: 2, now: 31000 })],
    ['err', 'Brak odpowiedzi od 30 s']);
});

test('failures after an uplink change name the old address', () => {
  assert.deepStrictEqual([...line({ setup: false, lastOkAt: 1000, fails: 1, moved: { ip: '192.168.1.50' } })],
    ['err', 'Brak odpowiedzi od 192.168.1.50 – openClu może mieć nowy adres (sprawdź listę DHCP routera).']);
});

test('a working connection shows the address, else "Połączono"', () => {
  assert.deepStrictEqual([...line({ setup: false, lastOkAt: 1000, fails: 0, ip: '192.168.1.50' })],
    ['ok', '192.168.1.50']);
  assert.deepStrictEqual([...line({ setup: false, lastOkAt: 1000, fails: 0 })], ['ok', 'Połączono']);
});
