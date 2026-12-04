// Tests of the core dump row of the service section in web/js/status.js (renderCoredump, Z-997): a dump of the own
// image keeps its title, a dump of another image is named „Zrzut z innego oprogramowania”, no dump hides the row.
// Run from the project root: node --test test/web/coredump_row/coredump_row_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// Draws `cd` and returns the row state: hidden, title text, foreign note hidden.
function drawn(cd) {
  const els = {};
  const $ = sel => (els[sel] = els[sel] || { hidden: false, textContent: '' });
  loadPage(['status'], { $ }).renderCoredump(cd);
  return { row: els['#coredump-row'].hidden, title: els['#coredump-title'].textContent,
    note: els['#coredump-foreign'].hidden };
}

test('own dump: row shown as a crash dump, no foreign note', () => {
  assert.deepStrictEqual(drawn({ present: true, size: 100, foreign: false }),
    { row: false, title: 'Zrzut pamięci z awarii', note: true });
});

test('foreign dump: row shown as a dump of other software with its note', () => {
  assert.deepStrictEqual(drawn({ present: true, size: 100, foreign: true }),
    { row: false, title: 'Zrzut z innego oprogramowania', note: false });
});

test('no dump: row hidden', () => {
  assert.deepStrictEqual(drawn({ present: false, foreign: false }),
    { row: true, title: 'Zrzut pamięci z awarii', note: true });
});

test('missing coredump section (older status): row hidden', () => {
  assert.deepStrictEqual(drawn({}), { row: true, title: 'Zrzut pamięci z awarii', note: true });
});
