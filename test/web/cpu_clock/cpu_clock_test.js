// Tests of the "Taktowanie od startu" section of the CPU card in web/js/status.js (renderCpu, cpuClockRows): rows
// per clock in MHz with modes of the same clock merged, hidden without cpu.clock (esp32 image), last values kept on
// a busy result without clock.  Uses the captured status fixtures of the devkit (esp32s3) and kc868-a8 (esp32).
// Run from the project root: node --test test/web/cpu_clock/cpu_clock_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// The cpu object of a captured /api/status fixture.
function cpuOf(board) {
  return JSON.parse(fs.readFileSync(`test/web/fixtures/${board}/status.json`, 'utf8')).cpu;
}

// The status page with stand-ins for the DOM helpers renderCpu uses; returns the context and its elements.
function page() {
  const els = new Map();
  // One element per selector, recording its children and inline style.
  const el = sel => {
    if (!els.has(sel)) {
      els.set(sel, { hidden: false, style: {}, children: [], replaceChildren(...c) { this.children = c; } });
    }
    return els.get(sel);
  };
  const ctx = loadPage(['status'], {
    $: el,
    setText() {},
    h: (tag, attrs, ...children) => ({ tag, attrs, children }),
    nf: (v, digits) => v.toFixed(digits).replace('.', ','),
    fmtDuration: s => `${s} s`,
  });
  return { ctx, el };
}

// Texts of the clock rows as "<label> | <detail>".
function rows(el) {
  return el('#cpu-clock-rows').children.map(r => `${r.children[0].attrs.text} | ${r.children[1].attrs.text}`);
}

test('clock modes with the same MHz are merged into one row, sorted by clock', () => {
  const { ctx, el } = page();
  ctx.renderCpu(cpuOf('devkit'));
  assert.strictEqual(el('#cpu-clock').hidden, false);
  assert.deepStrictEqual(rows(el), ['80 MHz | 74,4% · 1333 s', '240 MHz | 25,5% · 456 s']);
});

test('the section is hidden when cpu.clock is absent (esp32 image)', () => {
  const { ctx, el } = page();
  ctx.renderCpu(cpuOf('devkit'));
  ctx.renderCpu(cpuOf('kc868-a8'));
  assert.strictEqual(el('#cpu-clock').hidden, true);
});

test('a busy result without clock keeps the last rows', () => {
  const { ctx, el } = page();
  ctx.renderCpu(cpuOf('devkit'));
  ctx.renderCpu({ busy: true });
  assert.strictEqual(el('#cpu-clock').hidden, false);
  assert.deepStrictEqual(rows(el), ['80 MHz | 74,4% · 1333 s', '240 MHz | 25,5% · 456 s']);
});

test('a busy result with clock updates the rows', () => {
  const { ctx, el } = page();
  ctx.renderCpu(cpuOf('devkit'));
  ctx.renderCpu({ busy: true, clock: { since_ms: 1000, modes: [{ mode: 'CPU_MAX', mhz: 240, ms: 0, permille: 0 }] } });
  assert.deepStrictEqual(rows(el), ['240 MHz | 0,0% · 0 s']);
});

test('an empty cpu object with clock shows the rows', () => {
  const { ctx, el } = page();
  ctx.renderCpu({ clock: cpuOf('devkit').clock });
  assert.strictEqual(el('#cpu-clock').hidden, false);
  assert.strictEqual(rows(el).length, 2);
});
