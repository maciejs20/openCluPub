// Tests of the page password rule passwordRuleError() of web/js/auth.js (web-auth.md, Z-933): the same boundaries as
// the firmware check web_session::password_problem (platform test_web_session), with the exact Polish reasons.
// Run from the project root: node --test test/web/password_rule/password_rule_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const vm = require('node:vm');

// passwordRuleError() alone, taken from auth.js and run in a fresh context (the rest of the file needs a page).
function rule() {
  const text = fs.readFileSync('web/js/auth.js', 'utf8');
  const m = /\nfunction passwordRuleError\(v\) \{\n[\s\S]*?\n\}\n/.exec(text);
  assert.ok(m, 'passwordRuleError not found in web/js/auth.js');
  const ctx = vm.createContext({});
  vm.runInContext(m[0], ctx);
  return ctx.passwordRuleError;
}

test('7 characters are refused, 8 accepted', () => {
  const f = rule();
  assert.strictEqual(f('abcde1!'), 'Hasło musi mieć co najmniej 8 znaków.');
  assert.strictEqual(f('abcdef1!'), '');
});

test('a password without a digit is refused', () => {
  assert.strictEqual(rule()('abcdefg!'), 'Hasło musi zawierać cyfrę.');
});

test('a password without a special character is refused', () => {
  assert.strictEqual(rule()('abcdefg1'), 'Hasło musi zawierać znak specjalny (nie literę i nie cyfrę).');
});

test('a space counts as special, a Polish letter neither as special nor refused', () => {
  const f = rule();
  assert.strictEqual(f('abcdef1 '), '');
  assert.strictEqual(f('abcdef1ą'), 'Hasło musi zawierać znak specjalny (nie literę i nie cyfrę).');
  assert.strictEqual(f('zażółć1!'), '');
});

test('both forms show the same hint', () => {
  const html = fs.readFileSync('web/index.html', 'utf8');
  const hint = '<p class="hint">Co najmniej 8 znaków, w tym cyfra i znak specjalny</p>';
  assert.strictEqual(html.split(hint).length - 1, 2);
});
