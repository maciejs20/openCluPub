// Tests of the browser tab icon of the page shell (web/index.html): the tab shows the same green icon as the page
// header (web/clu.ico), served by the asset route as image/x-icon; the old amber web/favicon.svg is gone.
// Run from the project root: node --test test/web/tab_icon/tab_icon_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');

// The <link rel="icon"> tags of web/index.html.
function iconLinks() {
  return fs.readFileSync('web/index.html', 'utf8').match(/<link rel="icon"[^>]*>/g) || [];
}

test('the tab icon is the header icon /clu.ico as image/x-icon', () => {
  assert.deepStrictEqual(iconLinks(), ['<link rel="icon" href="/clu.ico" type="image/x-icon">']);
});

test('the header logo and the tab icon are the same file', () => {
  const html = fs.readFileSync('web/index.html', 'utf8');
  assert.ok(html.includes('<img class="brand-logo" src="/clu.ico"'));
  assert.ok(fs.existsSync('web/clu.ico'));
});

test('the old amber icon file is not shipped', () => {
  assert.strictEqual(fs.existsSync('web/favicon.svg'), false);
});
