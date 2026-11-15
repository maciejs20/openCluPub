// Tests of web/style.css against docs/contract.md section 12 of espPlatform (Z-935): the product style sheet holds
// only product components on the shared tokens of platform/web/platform.css: no colour literal, no custom property
// of its own at the root, no base element rule and no rule of the page shell.
// Run from the project root: node --test test/web/style_tokens/style_tokens_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');

// The product style sheet without its comments.
function css() {
  return fs.readFileSync('web/style.css', 'utf8').replace(/\/\*[\s\S]*?\*\//g, '');
}

// Selectors of every rule (text before each '{'), trimmed, at-rules left out.
function selectors() {
  return css().split('{').slice(0, -1).map(part => part.split(/[;}]/).pop().trim())
    .filter(sel => sel && !sel.startsWith('@'));
}

// Every colour comes from a shared token.
test('style.css has no colour literal', () => {
  const found = css().match(/#[0-9a-fA-F]{3,8}\b|\b(rgba?|hsla?)\(|:\s*(white|black)\b/g);
  assert.deepStrictEqual(found, null);
});

// The tokens are espPlatform's: no :root or html block defines a custom property here.
test('style.css defines no root token', () => {
  assert.deepStrictEqual(selectors().filter(s => /^(:root|html)\b[^ ]*$/.test(s)), []);
});

// Base element rules and the shell belong to platform.css.
test('style.css has no base element or shell rule', () => {
  const base = /^(html|body|a|button|input|select|textarea|label|main|dialog|h1|h2|h3)(:[a-z-]+)?$/;
  const shell = /#shell-|\.sheet|\.side\b|\.drawer|\.scrim|\.menu-btn|\.skip\b/;
  const bad = selectors().flatMap(s => s.split(/,(?![^(]*\))/).map(x => x.trim())).filter(x => base.test(x) || shell.test(x));
  assert.deepStrictEqual(bad, []);
});

// The processor pane moved into "Zasoby" has a grid area right above the task stacks (Z-935 D6, 0.13.2).
test('style.css puts the processor pane directly above the task stacks', () => {
  const block = css().match(/\.mem-page\s*\{\s*grid-template-areas:([^;]+);/);
  assert.ok(block, 'mem-page grid areas defined');
  const rows = block[1].match(/"[^"]+"/g).map(r => r.slice(1, -1).split(/\s+/)[0]);
  assert.strictEqual(rows.indexOf('stacks') - rows.indexOf('cpu'), 1);
  assert.match(css(), /\.mem-page > #ov-cpu\s*\{\s*grid-area: cpu;\s*\}/);
});
