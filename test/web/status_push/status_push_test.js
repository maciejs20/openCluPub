// Tests of the panel's glue of the WebSocket status push (web/js/status_push.js over platform/web/js/push.js): the
// socket opens only after a successful poll on a board with the ws_push feature, polling stops while it delivers and a
// polled answer still on its way is dropped (never both ways at once), polling resumes at once when it ends, a refusal
// keeps polling, and an operation with its own polling or a hidden page ends the socket.  Runs the real scripts in a
// page without a DOM, with a stand-in of status.js, a fake socket, timers and clock.
// Run from the project root: node --test test/web/status_push/status_push_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const vm = require('node:vm');

// The parts of status.js the glue wraps or reads: the poll (one answer per call, given by the test through
// answer()/fail()), applyStatus, renderStatusFrame and the page globals.
const STATUS_STANDIN = `
var lastStatus = null; var statusTimer = null; var holdPolling = false; var statusFails = 0;
var polls = 0; var applied = []; var frames = 0; var features = ['ws_push']; var waiting = [];
function hasFeature(n) { return features.includes(n); }
function applyStatus(s) { applied.push(s); }
function renderStatusFrame() { frames++; }
function nextAnswer() { return new Promise((ok, ko) => waiting.push({ ok, ko })); }
async function pollStatus() {
  clearTimeout(statusTimer); statusTimer = null;
  if (holdPolling || document.hidden) return;
  polls++;
  try { applyStatus(await nextAnswer()); statusFails = 0; } catch { statusFails++; }
  renderStatusFrame();
  if (!holdPolling && !document.hidden) statusTimer = setTimeout(pollStatus, 5000);
}`;

// A page with push.js, the stand-in of status.js and status_push.js loaded in that order.
function page() {
  const sockets = [];
  const timers = new Map();
  let nextId = 1;
  let clock = 1000;
  // Fake WebSocket: records its address, close() only marks it (the test sends the events).
  class FakeSocket {
    constructor(url) { this.url = url; this.closed = false; sockets.push(this); }
    close() { this.closed = true; }
  }
  const ctx = vm.createContext({
    WebSocket: FakeSocket, JSON, Math, Promise, console,
    Date: { now: () => clock },
    location: { protocol: 'http:', host: '192.168.4.1' },
    document: { hidden: false },
    setTimeout: (fn, ms) => { const id = nextId++; timers.set(id, { fn, at: clock + ms }); return id; },
    clearTimeout: id => { timers.delete(id); },
  });
  vm.runInContext(fs.readFileSync('platform/web/js/push.js', 'utf8'), ctx);
  vm.runInContext(STATUS_STANDIN, ctx);
  vm.runInContext(fs.readFileSync('web/js/status_push.js', 'utf8'), ctx);
  const g = name => vm.runInContext(name, ctx);
  return {
    ctx, sockets, g,
    // Answers the oldest waiting poll with `doc` and lets the page run.
    async answer(doc) { g('waiting').shift().ok(doc); await settle(); },
    // Fails the oldest waiting poll.
    async fail() { g('waiting').shift().ko(new Error('down')); await settle(); },
    // Calls pollStatus() of the page (the wrapper) without waiting for its answer.
    poll() { return g('pollStatus()'); },
    // Moves the clock by `ms`.
    advance(ms) { clock += ms; },
    // True when a poll timer is armed.
    pollArmed() { return g('statusTimer') !== null && timers.has(g('statusTimer')); },
    last: () => sockets[sockets.length - 1],
  };
}

// Lets the pending promise callbacks of the page run.
function settle() {
  return new Promise(r => setImmediate(r));
}

// Plain copy of a page value (other realm).
function plain(v) {
  return JSON.parse(JSON.stringify(v));
}

// One successful poll on a board with the push opens the socket on the page's host.
test('socket opens after a successful poll with the feature', async () => {
  const p = page();
  p.poll();
  assert.strictEqual(p.sockets.length, 0);
  await p.answer({ n: 1 });
  assert.strictEqual(p.sockets.length, 1);
  assert.strictEqual(p.last().url, 'ws://192.168.4.1/api/ws');
  assert.deepStrictEqual(plain(p.g('applied')), [{ n: 1 }]);
});

// A board without the feature (such an image has no status_push.js at all) never opens a socket: no console error.
test('no socket without the ws_push feature', async () => {
  const p = page();
  p.g('features = []');
  p.poll();
  await p.answer({ n: 1 });
  assert.strictEqual(p.sockets.length, 0);
  assert.strictEqual(p.pollArmed(), true);
});

// A failed poll opens no socket.
test('no socket after a failed poll', async () => {
  const p = page();
  p.poll();
  await p.fail();
  assert.strictEqual(p.sockets.length, 0);
  assert.strictEqual(p.g('statusFails'), 1);
});

// The first push makes the socket deliver: the poll timer is cancelled, the document is taken like a polled one, and
// pollStatus() fetches nothing while it delivers.
test('polling stops while the socket delivers', async () => {
  const p = page();
  p.poll();
  await p.answer({ n: 1 });
  assert.strictEqual(p.pollArmed(), true);
  p.last().onmessage({ data: '{"n":2}' });
  assert.strictEqual(p.pollArmed(), false);
  assert.deepStrictEqual(plain(p.g('applied')), [{ n: 1 }, { n: 2 }]);
  assert.strictEqual(p.g('frames'), 2);
  await p.poll();
  assert.strictEqual(p.g('polls'), 1);
  assert.strictEqual(p.g('waiting').length, 0);
  assert.strictEqual(p.pollArmed(), false);
});

// A poll still on its way when the socket goes live is dropped and arms no poll timer: never both ways at once.
test('a polled answer is dropped while the socket delivers', async () => {
  const p = page();
  p.poll();
  await p.answer({ n: 1 });
  p.poll();
  p.last().onmessage({ data: '{"n":2}' });
  await p.answer({ n: 'late' });
  assert.deepStrictEqual(plain(p.g('applied')), [{ n: 1 }, { n: 2 }]);
  assert.strictEqual(p.pollArmed(), false);
});

// The socket ends after delivering: a poll runs at once and polling goes on; the next socket only after the wait.
test('polling resumes at once when the socket ends', async () => {
  const p = page();
  p.poll();
  await p.answer({ n: 1 });
  p.last().onmessage({ data: '{"n":2}' });
  p.last().onclose({ code: 1006 });
  assert.strictEqual(p.g('polls'), 2);
  await p.answer({ n: 3 });
  assert.strictEqual(p.pollArmed(), true);
  assert.strictEqual(p.sockets.length, 1);
  p.advance(5000);
  p.poll();
  await p.answer({ n: 4 });
  assert.strictEqual(p.sockets.length, 2);
});

// A refusal (close before any push: cap, switch off) never stopped polling: no extra poll, the timer stays.
test('a refused socket keeps polling', async () => {
  const p = page();
  p.poll();
  await p.answer({ n: 1 });
  p.last().onclose({ code: 1013 });
  assert.strictEqual(p.g('polls'), 1);
  assert.strictEqual(p.pollArmed(), true);
});

// An operation with its own polling (OTA, restart wait) ends the socket at the next push, which is not taken.
test('holdPolling ends the socket without taking the push', async () => {
  const p = page();
  p.poll();
  await p.answer({ n: 1 });
  const s = p.last();
  s.onmessage({ data: '{"n":2}' });
  p.g('holdPolling = true');
  s.onmessage({ data: '{"n":3}' });
  assert.strictEqual(s.closed, true);
  assert.deepStrictEqual(plain(p.g('applied')), [{ n: 1 }, { n: 2 }]);
  p.g('holdPolling = false');
  p.poll();
  assert.strictEqual(p.g('polls'), 2);
});

// A hidden page ends the socket when pollStatus() runs, and polls nothing.
test('a hidden page ends the socket', async () => {
  const p = page();
  p.poll();
  await p.answer({ n: 1 });
  const s = p.last();
  s.onmessage({ data: '{"n":2}' });
  p.g('document.hidden = true');
  await p.poll();
  assert.strictEqual(s.closed, true);
  assert.strictEqual(p.g('polls'), 1);
});
