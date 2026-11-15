// Tests of the focus kept across the bus card rebuild of web/js/board.js (onBusEdit, onBusTextCommit): after a bus
// select change the control with the same id is focused again, without a scroll jump and with its text selection;
// a text commit caused by a pointer press elsewhere rebuilds only after that press ended.
// Run from the project root: node --test test/web/board_focus/board_focus_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// A control with an id that records focus calls.
function control(doc, id) {
  const el = { id, selectionStart: 2, selectionEnd: 4, range: null, focusOpts: null,
    focus(opts) { this.focusOpts = opts; doc.activeElement = this; },
    setSelectionRange(a, b) { this.range = [a, b]; } };
  doc.byId[id] = el;
  return el;
}

// A page with a fake document whose renderBuses() replaces every control by a new one with the same id.
function setup() {
  const listeners = [];
  const doc = { body: { id: '' }, byId: {}, activeElement: null,
    getElementById(id) { return this.byId[id] || null; },
    addEventListener(type, fn) { listeners.push({ type, fn }); } };
  const ctx = loadPage(['board'], { document: doc, setTimeout: (fn) => fn(), requestAnimationFrame: (fn) => fn(),
    matchMedia: () => ({ matches: false, addEventListener() {} }) });
  let renders = 0;
  ctx.renderBuses = () => { renders += 1; Object.keys(doc.byId).forEach((id) => control(doc, id)); };
  ctx.refreshBusSaveBar = () => {};
  return { ctx, doc, listeners, renders: () => renders };
}

test('a bus select change: the same id is focused after the rebuild without scrolling', () => {
  const { ctx, doc } = setup();
  const sel = control(doc, 'bus-ow1-gpio');
  doc.activeElement = sel;
  ctx.onBusEdit();
  const now = doc.getElementById('bus-ow1-gpio');
  assert.notStrictEqual(now, sel);
  assert.strictEqual(doc.activeElement, now);
  assert.deepStrictEqual(JSON.parse(JSON.stringify(now.focusOpts)), { preventScroll: true });
  assert.deepStrictEqual(now.range, [2, 4]);
});

test('nothing focused: the rebuild focuses nothing', () => {
  const { ctx, doc } = setup();
  control(doc, 'f-rs485[0].name');
  doc.activeElement = doc.body;
  ctx.onBusEdit();
  assert.strictEqual(doc.activeElement, doc.body);
});

test('a text commit from a pointer press elsewhere waits for the press to end', () => {
  const { ctx, doc, listeners, renders } = setup();
  doc.activeElement = doc.body;
  ctx.onBusTextCommit();
  assert.strictEqual(renders(), 0);
  assert.strictEqual(listeners[0].type, 'pointerup');
  listeners[0].fn();
  assert.strictEqual(renders(), 1);
});

test('a text commit with the focus on a control rebuilds at once', () => {
  const { ctx, doc, renders } = setup();
  doc.activeElement = control(doc, 'f-rs485[0].baud');
  ctx.onBusTextCommit();
  assert.strictEqual(renders(), 1);
});
