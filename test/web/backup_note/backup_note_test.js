// Tests of the backup note of „Serwis” (backupNote of web/js/boot.js): it names exactly the secrets the backup of
// GET /api/config/backup holds in clear text and says the admin password is only a hash (Z-915).
// Run from the project root: node --test test/web/backup_note/backup_note_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// backupNote of the page script.
function note(features) {
  return loadPage(['boot']).backupNote(features);
}

test('Wi-Fi board with CLU, 1-Wire and MQTT names every clear secret and the admin hash', () => {
  assert.strictEqual(note(['wifi', 'clu', 'onewire', 'mqtt']),
    'Kopia zawiera ustawienia, pliki wtyczek (z korektą termometrów 1-Wire); hasło Wi-Fi, Secret Key, hasło MQTT ' +
    '– jawnym tekstem; hasło administratora tylko jako skrót. Przechowuj ją bezpiecznie.');
});

test('Ethernet board with CLU and no MQTT names only the Secret Key in clear text', () => {
  assert.strictEqual(note(['clu']),
    'Kopia zawiera ustawienia, pliki wtyczek; Secret Key – jawnym tekstem; ' +
    'hasło administratora tylko jako skrót. Przechowuj ją bezpiecznie.');
});

test('image without clear secrets mentions only the admin hash', () => {
  assert.strictEqual(note([]),
    'Kopia zawiera ustawienia; hasło administratora tylko jako skrót. Przechowuj ją bezpiecznie.');
});
