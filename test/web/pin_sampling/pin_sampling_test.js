// Tests of the pin sampling block of the CPU pane in web/js/status.js (renderPinSampling, Z-1007): period, longest
// pass, last late read with the tolerance, missed samples; hidden without a sampler.
// Run from the project root: node --test test/web/pin_sampling/pin_sampling_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// The status page with stand-ins for the DOM helpers renderPinSampling uses; returns the context and the elements.
function page() {
  const els = new Map();
  // One element per selector, recording its children.
  const el = sel => {
    if (!els.has(sel)) els.set(sel, { hidden: true, children: [], replaceChildren(...c) { this.children = c; } });
    return els.get(sel);
  };
  const ctx = loadPage(['status'], {
    $: el,
    h: (tag, attrs, ...children) => ({ tag, attrs, children }),
    nf: (v, digits) => v.toFixed(digits).replace('.', ','),
  });
  return { ctx, el };
}

// Texts of the rows as "<name> | <value>".
function rows(el) {
  return el('#pin-sampling-rows').children.map(r => `${r.children[0].attrs.text} | ${r.children[1].attrs.text}`);
}

test('measured values of a board that missed a sample', () => {
  const { ctx, el } = page();
  ctx.renderPinSampling({ period_ms: 10, missed: 1, tolerance_ms: 30, last_late_ms: 50, pass_max_us: 3543 });
  assert.strictEqual(el('#pin-sampling').hidden, false);
  assert.deepStrictEqual(rows(el), ['Okres | co 10 ms', 'Najdłuższy przebieg | 3,5 ms',
    'Ostatnie spóźnienie | 50 ms (tolerancja 30 ms)', 'Pominięte próbki | 1']);
});

test('no late read: "brak" and zero missed', () => {
  const { ctx, el } = page();
  ctx.renderPinSampling({ period_ms: 10, missed: 0, tolerance_ms: 30, last_late_ms: 0, pass_max_us: 1721 });
  assert.deepStrictEqual(rows(el), ['Okres | co 10 ms', 'Najdłuższy przebieg | 1,7 ms',
    'Ostatnie spóźnienie | brak', 'Pominięte próbki | 0']);
});

test('no sampler: the block stays hidden', () => {
  const { ctx, el } = page();
  ctx.renderPinSampling(undefined);
  assert.strictEqual(el('#pin-sampling').hidden, true);
  ctx.renderPinSampling({ period_ms: 0 });
  assert.strictEqual(el('#pin-sampling').hidden, true);
});
