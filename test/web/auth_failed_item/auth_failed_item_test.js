// Tests of the "Błędne hasła administratora" item of the overview in web/js/status.js (Z-1002): hidden below
// AUTH_FAILED_INFO_MIN attempts, hidden while the login is locked, Polish plural forms of the count.
// Run from the project root: node --test test/web/auth_failed_item/auth_failed_item_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const vm = require('node:vm');
const fs = require('node:fs');
const { loadPage } = require('../support/page_load');

// The item entry of OPENCLU_STATE_RULES (a const of the page context) found by its title; `plural` comes from the
// platform util.js the page normally loads first.
function entry(ctx) {
  vm.runInContext(fs.readFileSync('platform/web/js/util.js', 'utf8').match(/function plural[\s\S]*?\n}\n/)[0], ctx);
  return vm.runInContext('OPENCLU_STATE_RULES.find(e => { try { return e.item({ web: { auth_failed: 3 } }).title '
    + '=== "Błędne hasła administratora"; } catch (x) { return false; } })', ctx);
}

test('one or two wrong passwords are not shown, three are', () => {
  const ctx = loadPage(['status'], {});
  const e = entry(ctx);
  assert.ok(e, 'item found');
  assert.strictEqual(!!e.on({ web: { auth_failed: 1 } }), false);
  assert.strictEqual(!!e.on({ web: { auth_failed: 2 } }), false);
  assert.strictEqual(!!e.on({ web: { auth_failed: 3 } }), true);
  assert.strictEqual(!!e.on({ web: { auth_failed: 5, auth_locked: 1 } }), false);
});

test('plural forms of the count', () => {
  const ctx = loadPage(['status'], {});
  const e = entry(ctx);
  assert.strictEqual(e.item({ web: { auth_failed: 3 } }).text, '3 błędne próby logowania od startu.');
  assert.strictEqual(e.item({ web: { auth_failed: 5 } }).text, '5 błędnych prób logowania od startu.');
  assert.strictEqual(e.item({ web: { auth_failed: 22 } }).text, '22 błędne próby logowania od startu.');
});
