// Tests of the „Źródła” state poll of web/js/plugins.js (startPluginsPoll / stopPluginsPoll): the next read
// starts only after the previous answer, no read while the device is unreachable, and none after stop.
// Run from the project root: node --test test/web/plugins_poll/plugins_poll_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// A page context with a manual timer list and an api() whose answers the test releases one by one.
function setup() {
  const timers = [];
  const pending = [];
  let calls = 0;
  const ctx = loadPage(['plugins'], {
    document: { hidden: false },
    setTimeout(fn) { timers.push(fn); return timers.length; },
    clearTimeout() { timers.length = 0; },
    api() { calls += 1; return new Promise((resolve) => pending.push(resolve)); },
  });
  ctx.updateStateCells = () => {};
  ctx.updateExpanderCells = () => {};
  return {
    ctx, timers, pending,
    calls: () => calls,
    // Runs the oldest armed timer.
    fire() { const fn = timers.shift(); return fn && fn(); },
  };
}

// Lets the promise callbacks of an answer run.
const flush = () => new Promise((r) => setImmediate(r));

test('a slow answer: no second request until it returns', async () => {
  const t = setup();
  t.ctx.startPluginsPoll();
  t.fire();
  assert.strictEqual(t.calls(), 1);
  assert.strictEqual(t.timers.length, 0);
  t.pending.shift()({ mqtt: null });
  await flush();
  assert.strictEqual(t.timers.length, 1);
  t.fire();
  assert.strictEqual(t.calls(), 2);
});

test('stop: a read in flight does not re-arm and no further request follows', async () => {
  const t = setup();
  t.ctx.startPluginsPoll();
  t.fire();
  t.ctx.stopPluginsPoll();
  t.pending.shift()({});
  await flush();
  assert.strictEqual(t.timers.length, 0);
  assert.strictEqual(t.calls(), 1);
});

test('device unreachable: the tick re-arms without a request', async () => {
  const t = setup();
  t.ctx.statusFails = 2;
  t.ctx.startPluginsPoll();
  await t.fire();
  assert.strictEqual(t.calls(), 0);
  assert.strictEqual(t.timers.length, 1);
});
