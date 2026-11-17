// Convention test (R04-12): no page script of web/js or platform/web/js uses a regex lookbehind, which older
// Safari versions refuse with the whole script.
// Run from the project root: node --test test/web/no_lookbehind/no_lookbehind_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');

const kDirs = ['web/js', 'platform/web/js'];

// Every .js file of the page script directories.
function pageScripts() {
  return kDirs.flatMap(d => fs.readdirSync(d).filter(f => f.endsWith('.js')).map(f => `${d}/${f}`));
}

test('no page script uses a regex lookbehind', () => {
  const hits = pageScripts().filter(f => /\(\?<[=!]/.test(fs.readFileSync(f, 'utf8')));
  assert.deepStrictEqual(hits, []);
});
