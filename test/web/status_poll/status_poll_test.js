// Tests of the status poll of the overview (web/js/status.js pollStatus, faultItems; R-16): a fault explanation that
// throws costs only its own text, and a drawing step that throws never stops the next poll.
// Run from the project root: node --test test/web/status_poll/status_poll_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// A page context with status.js; nf() throws on a missing number like the shared util.js one
// (`v.toLocaleString`), setTimeout records the delay of the next poll.
function page() {
  const timers = [];
  const ctx = loadPage(['status'], {
    nf: v => v.toLocaleString('pl-PL'),
    fmtDuration: s => `${s} s`,
    plural: (n, one) => one,
    api: async () => ({}),
    setTimeout: (fn, ms) => { timers.push(ms); return timers.length; },
    clearTimeout() {},
    document: { hidden: false },
    authMode: 'ready',
    boardInfo: null,
    // Poll periods of the shared util.js (espPlatform).
    STATUS_PERIOD_MS: 5000,
    STATUS_BACKOFF_MAX_MS: 10000,
    CPU_RETRY_MS: 2500,
  });
  ctx.loadFaultCatalog = async () => {};
  ctx.applyStatus = () => {};
  ctx.faultCatalog = { 'rs485.noReply': { text: 'RS485: urządzenie nie odpowiada' } };
  return { ctx, timers };
}

test('R-16: a fault of a bus missing from the status still gives its item; the other items stay', () => {
  const p = page();
  const s = { device: { uptime_s: 100 }, faults: [
    { code: 'rs485.noReply', source: 'rs485_9', severity: 'warning', since: 40 },
    { code: 'rs485.noReply', source: 'rs485_9', severity: 'error', since: 50 },
  ] };
  const items = p.ctx.faultItems(s);
  assert.strictEqual(items.length, 2);
  assert.strictEqual(items[0].title, 'RS485: urządzenie nie odpowiada');
  assert.strictEqual(items[0].text, 'Źródło: rs485_9, od 60 s.');
  assert.strictEqual(items[1].text, 'Źródło: rs485_9, od 50 s.');
});

test('R-16: the next poll is scheduled although drawing the frame throws', async () => {
  const p = page();
  p.ctx.renderStatusFrame = () => { throw new TypeError('v is undefined'); };
  await assert.rejects(p.ctx.pollStatus(), TypeError);
  assert.deepStrictEqual(p.timers, [5000]);
});
