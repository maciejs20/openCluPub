// Convention test (R04-12): no page script of web/js or platform/web/js uses a regex lookbehind, which older
// Safari versions refuse with the whole script; plus firstSentence() of web/js/status.js against the former
// lookbehind version on sample texts.
// Run from the project root: node --test test/web/no_lookbehind/no_lookbehind_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const vm = require('node:vm');

const kDirs = ['web/js', 'platform/web/js'];

// Every .js file of the page script directories.
function pageScripts() {
  return kDirs.flatMap(d => fs.readdirSync(d).filter(f => f.endsWith('.js')).map(f => `${d}/${f}`));
}

// firstSentence() of status.js, cut out with its abbreviation list (status.js as a whole needs the page).
function newFirstSentence() {
  const src = fs.readFileSync('web/js/status.js', 'utf8');
  const start = src.indexOf('const SENTENCE_ABBREVIATIONS');
  const end = src.indexOf('\n}\n', src.indexOf('function firstSentence', start)) + 3;
  const ctx = vm.createContext({});
  vm.runInContext(src.slice(start, end) + 'this.firstSentence = firstSentence;', ctx);
  return ctx.firstSentence;
}

// The former lookbehind version (0.14.8), the reference of equal results.
function oldFirstSentence(text) {
  const t = text || '';
  const m = t.match(new RegExp('^.*?(?<!\\b(?:np|tj|tzw|m\\.in))[.!?](?=\\s|$)'));
  return m ? m[0] : t;
}

test('no page script uses a regex lookbehind', () => {
  const hits = pageScripts().filter(f => /\(\?<[=!]/.test(fs.readFileSync(f, 'utf8')));
  assert.deepStrictEqual(hits, []);
});

test('firstSentence gives the same results as the lookbehind version', () => {
  const fs1 = newFirstSentence();
  const samples = ['', 'Jedno zdanie bez kropki', 'Jedno zdanie.', 'Pierwsze. Drugie.', 'Czy działa? Tak.',
    'Uwaga! Dalej.', 'Np. tak, np. tak. Koniec.', 'Moduł m.in. IO8 nie odpowiada. Sprawdź.',
    'To tj. tamto. Dalej.', 'Tzw. tryb tzw. awaryjny. Reszta.', 'Wersja 1.2.3 działa. Dalej.', 'Kropka.Bez spacji.',
    'Linp. słowo. Dalej.', 'Koniec na pytajnik?'];
  for (const s of samples) assert.strictEqual(fs1(s), oldFirstSentence(s), s);
  assert.strictEqual(fs1(undefined), '');
});
