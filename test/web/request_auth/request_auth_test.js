// Tests of the split between the shared requests of web/js/util.js and the login flow of web/js/auth.js (Z-927,
// Z-915): the exact headers (CSRF, no Authorization), the 401 message and the refusal call, with and without the
// flow, and the load order.
// Run from the project root: node --test test/web/request_auth/request_auth_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const vm = require('node:vm');

// Text of page script `name` of the shared or the product's page directory.
function script(name) {
  const shared = `platform/web/js/${name}.js`;
  return fs.readFileSync(fs.existsSync(shared) ? shared : `web/js/${name}.js`, 'utf8');
}

// Runs the named scripts in a fresh page without a DOM.  `answer` is the reply of every fetch; returns the context and
// the list of fetch calls ({ path, opts }).
function page(names, answer = { status: 200, text: '{}' }) {
  const calls = [];
  const ctx = vm.createContext({
    AbortController, TextEncoder, btoa, setTimeout, clearTimeout, Promise,
    matchMedia: () => ({ matches: false, addEventListener() {} }),
    fetch: async (path, opts) => {
      calls.push({ path, opts });
      return { status: answer.status, ok: answer.status < 400, text: async () => answer.text };
    },
  });
  for (const name of names) vm.runInContext(script(name), ctx);
  return { ctx, calls };
}

// Calls request() in the page and resolves to its error (null when it succeeded).
async function requestError(ctx, path, opts) {
  ctx.path = path;
  ctx.opts = opts;
  return vm.runInContext('request(path, opts).then(() => null, e => e)', ctx);
}

// Headers object of a fetch call as a plain object (it was built in another context).
function headersOf(call) {
  return JSON.parse(JSON.stringify(call.opts.headers));
}

// The shared file names nothing of the product's login flow (since espPlatform 0.10.0 the shell's own login texts,
// e.g. "Zaloguj się", are shared page texts and no longer a sign of the product's flow).
test('util.js does not know the login flow', () => {
  const text = script('util');
  for (const word of ['adminPass', 'onAuthRefused', 'auth.js', 'Basic', 'X-Requested-With']) {
    assert.strictEqual(text.includes(word), false, word);
  }
});

// Without a login flow a state change goes out with no header.
test('util.js alone sends no login', async () => {
  const { ctx, calls } = page(['util']);
  assert.strictEqual(await requestError(ctx, '/x', { method: 'POST' }), null);
  assert.deepStrictEqual(headersOf(calls[0]), {});
});

// Without a login flow a 401 shows the panel's own text, then the status.
test('util.js alone reports a 401 from the answer', async () => {
  let { ctx } = page(['util'], { status: 401, text: '{"error":"nie"}' });
  assert.strictEqual((await requestError(ctx, '/x', {})).message, 'nie');
  ({ ctx } = page(['util'], { status: 401, text: '' }));
  // espPlatform 0.32.0: an error answer without a message reads "urządzenie zgłosiło błąd (HTTP <n>)".
  assert.strictEqual((await requestError(ctx, '/x', {})).message, 'urządzenie zgłosiło błąd (HTTP 401)');
});

// A state change carries exactly the CSRF header and no Authorization; the browser sends the cookie.
test('POST carries exactly the CSRF header', async () => {
  const { ctx, calls } = page(['util', 'auth']);
  await requestError(ctx, '/x', { method: 'POST' });
  assert.deepStrictEqual(headersOf(calls[0]), { 'X-Requested-With': 'fetch' });
});

// A JSON state change carries the CSRF header next to the content type.
test('POST with a body carries the CSRF header and the content type', async () => {
  const { ctx, calls } = page(['util', 'auth']);
  await requestError(ctx, '/x', { method: 'POST', body: { a: 1 } });
  assert.deepStrictEqual(headersOf(calls[0]), { 'X-Requested-With': 'fetch', 'Content-Type': 'application/json' });
});

// A plain read carries no header.
test('GET carries no header', async () => {
  const { ctx, calls } = page(['util', 'auth']);
  await requestError(ctx, '/x', {});
  assert.deepStrictEqual(headersOf(calls[0]), {});
});

// An `auth` read (backup, core dump) carries the CSRF header only.
test('auth read carries the CSRF header only', async () => {
  const { ctx, calls } = page(['util', 'auth']);
  await requestError(ctx, '/x', { auth: true });
  assert.deepStrictEqual(headersOf(calls[0]), { 'X-Requested-With': 'fetch' });
});

// The upload of ota.js reads the same hooks: no Authorization value, the CSRF header.
test('requestAuth hooks of the upload', () => {
  const { ctx } = page(['util', 'auth']);
  assert.strictEqual(vm.runInContext('requestAuth.header(null)', ctx), '');
  assert.deepStrictEqual(JSON.parse(vm.runInContext('JSON.stringify(requestAuth.headers())', ctx)),
    { 'X-Requested-With': 'fetch' });
});

// Since espPlatform 0.10.1 the shared request() opens the login and retries, so the page sets no own 401 message:
// a refused login request shows the panel's text.
test('401 message is the panel text', async () => {
  const { ctx } = page(['util', 'auth'], { status: 401, text: '{"error":"nie"}' });
  const e = await requestError(ctx, '/x', { method: 'POST', password: '' });
  assert.strictEqual(e.message, 'nie');
  assert.strictEqual(e.status, 401);
});

// Counts the refusals of a request with the given answer and options.
async function refusals(status, opts) {
  const { ctx } = page(['util', 'auth'], { status, text: '' });
  vm.runInContext('var seen = []; requestAuth.refused = s => seen.push(s)', ctx);
  await requestError(ctx, '/x', opts);
  return Array.from(vm.runInContext('seen', ctx));
}

// 401 and 403 of a request without `password` call the flow with the status; nothing else does (a login request
// passes password '' and keeps its refusal in the card).
test('refusal goes to the login flow', async () => {
  assert.deepStrictEqual(await refusals(401, { method: 'POST' }), [401]);
  assert.deepStrictEqual(await refusals(403, { method: 'POST' }), [403]);
  assert.deepStrictEqual(await refusals(404, { method: 'POST' }), []);
  assert.deepStrictEqual(await refusals(401, { method: 'POST', password: '' }), []);
});

// util.js loads first; auth.js registers while loading, so it follows util.js, and no script requests before it.
test('index.html loads util, then the shell, then auth, before the rest', () => {
  const html = fs.readFileSync('web/index.html', 'utf8');
  const names = /const SCRIPTS = \[(.*?)\];/s.exec(html)[1].match(/[\w-]+/g);
  assert.deepStrictEqual(names.slice(0, 3), ['util', 'shell', 'auth']);
});
