// Tests of fmtBytesWhole (web/js/openclu_page.js): the whole-unit size text of the memory alerts of status.js.
// Run from the project root: node --test test/web/bytes_whole/bytes_whole_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const vm = require('node:vm');

// fmtBytesWhole of the product page script, loaded after the shared util.js it needs.
function whole(b, unit) {
  const ctx = vm.createContext({ matchMedia: () => ({ matches: false, addEventListener() {} }) });
  vm.runInContext(fs.readFileSync('platform/web/js/util.js', 'utf8'), ctx);
  vm.runInContext(fs.readFileSync('web/js/openclu_page.js', 'utf8'), ctx);
  return ctx.fmtBytesWhole(b, unit);
}

test('kilobytes round to whole units around the half', () => {
  assert.strictEqual(whole(1535, 'KB'), '1 KB');
  assert.strictEqual(whole(1536, 'KB'), '2 KB');
  assert.strictEqual(whole(1024, 'KB'), '1 KB');
});

test('megabytes divide by 1048576', () => {
  assert.strictEqual(whole(2097152, 'MB'), '2 MB');
  assert.strictEqual(whole(524287, 'MB'), '0 MB');
});

test('a missing value counts as zero', () => {
  assert.strictEqual(whole(undefined, 'KB'), '0 KB');
  assert.strictEqual(whole(null, 'MB'), '0 MB');
  assert.strictEqual(whole(false, 'KB'), '0 KB');
});
