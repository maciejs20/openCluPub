// Test of retryStyle of web/index.html: a style sheet that failed to load is asked for again under its own address,
// with a longer pause each time and at most LOAD_TRIES tries; platform.css and style.css load in that order.
// Run from the project root: node test/web/retry_style/retry_style_test.js
'use strict';

const assert = require('assert');
const fs = require('fs');
const vm = require('vm');

const html = fs.readFileSync('web/index.html', 'utf8');
const script = html.match(/var LOAD_TRIES[\s\S]*?function retryStyle[\s\S]*?\n {4}\}/)[0];

// A link element as the browser keeps it: `getAttribute` gives the address as last set.
function link(href) {
  const el = { dataset: {}, attrs: { href } };
  el.getAttribute = name => el.attrs[name];
  Object.defineProperty(el, 'href', { get: () => `http://x${el.attrs.href}`, set: v => { el.attrs.href = v; } });
  return el;
}

// Runs retryStyle `times` times on `el`, running each timer at once; returns the pauses asked for.
function retry(el, times) {
  const pauses = [];
  const ctx = vm.createContext({ setTimeout: (f, ms) => { pauses.push(ms); f(); } });
  vm.runInContext(script, ctx);
  for (let i = 0; i < times; i += 1) ctx.retryStyle(el);
  return pauses;
}

// Each sheet comes back under its own name.
for (const name of ['/platform.css', '/style.css']) {
  const el = link(name);
  retry(el, 1);
  assert.strictEqual(el.attrs.href, `${name}?try=1`);
  retry(el, 1);
  assert.strictEqual(el.attrs.href, `${name}?try=2`);
}

// Pauses grow, and the sixth failure asks for nothing more.
const el = link('/platform.css');
assert.deepStrictEqual(retry(el, 7), [500, 1000, 1500, 2000, 2500]);
assert.strictEqual(el.attrs.href, '/platform.css?try=5');

// The shared sheet loads first, both with the retry.
const links = [...html.matchAll(/<link rel="stylesheet" href="([^"]+)"( onerror="retryStyle\(this\)")?>/g)];
assert.deepStrictEqual(links.map(m => [m[1], !!m[2]]), [['/platform.css', true], ['/style.css', true]]);
console.log('retry_style: OK');
