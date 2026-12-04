// Tests of the login states of web/js/auth.js (Z-915, web-auth.md §Interface): the transition table of
// authTransition(), the access state handed to the espPlatform shell (setAccess, one-mode lock, Z-935) and the
// restore body of web/js/service.js (restoreBody: always "backup_format": 1, the admin password of a 0.10.x or
// 0.11.0 backup).
// Run from the project root: node --test test/web/auth_state/auth_state_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const vm = require('node:vm');

// Runs web/js/<name>.js files in a fresh context with `globals` (the page functions they call at load) and returns it.
function load(names, globals = {}) {
  const ctx = vm.createContext({ setRequestAuth() {}, ...globals });
  for (const name of names) vm.runInContext(fs.readFileSync(`web/js/${name}.js`, 'utf8'), ctx);
  return ctx;
}

// authTransition of the auth.js page.
function transition() {
  return load(['auth']).authTransition;
}

// Answer event of GET /api/auth.
function auth(passwordSet, loggedIn) {
  return { type: 'auth', passwordSet, loggedIn };
}

// --- transition table: one test per transition

test('wait + auth without a password -> setup', () => {
  assert.strictEqual(transition()('wait', auth(false, false)), 'setup');
});

test('wait + auth with a password, no session -> viewer', () => {
  assert.strictEqual(transition()('wait', auth(true, false)), 'viewer');
});

test('wait + auth with a session -> admin', () => {
  assert.strictEqual(transition()('wait', auth(true, true)), 'admin');
});

test('setup + setup-ok -> admin', () => {
  assert.strictEqual(transition()('setup', 'setup-ok'), 'admin');
});

test('viewer + login-ok -> admin', () => {
  assert.strictEqual(transition()('viewer', 'login-ok'), 'admin');
});

test('admin + logout -> viewer', () => {
  assert.strictEqual(transition()('admin', 'logout'), 'viewer');
});

test('admin + refused (401) -> viewer', () => {
  assert.strictEqual(transition()('admin', 'refused'), 'viewer');
});

test('admin + auth without a password (reset elsewhere) -> setup', () => {
  assert.strictEqual(transition()('admin', auth(false, false)), 'setup');
});

test('viewer + auth with a session -> admin', () => {
  assert.strictEqual(transition()('viewer', auth(true, true)), 'admin');
});

test('setup + auth with a password, no session -> viewer', () => {
  assert.strictEqual(transition()('setup', auth(true, false)), 'viewer');
});

test('events that do not apply keep the state', () => {
  const t = transition();
  assert.strictEqual(t('viewer', 'refused'), 'viewer');
  assert.strictEqual(t('setup', 'refused'), 'setup');
  assert.strictEqual(t('viewer', 'setup-ok'), 'viewer');
  assert.strictEqual(t('setup', 'login-ok'), 'setup');
  assert.strictEqual(t('wait', 'logout'), 'wait');
  assert.strictEqual(t('admin', undefined), 'admin');
});

// --- access state of the shell (one-mode session lock, op. 2026-11-07, replaces the disabled-with-reason lock)

// applyAuthMode of auth.js with stand-ins for the shell's setAccess and the page; returns the setAccess arguments
// and the state of the setup form and the html element after drawing `mode`.
function drawn(mode) {
  const seen = [];
  const setup = { hidden: false };
  const root = { dataset: {} };
  const ctx = load(['auth'], {
    setAccess: state => seen.push({ ...state }), $: () => setup, document: { documentElement: root },
    statusTimer: null, clearTimeout() {}, pollStatus() {},
  });
  ctx.applyAuthMode(mode);
  return { seen, setupHidden: setup.hidden, auth: root.dataset.auth };
}

test('viewer hands password set, no session to the shell', () => {
  assert.deepStrictEqual(drawn('viewer'), {
    seen: [{ passwordSet: true, loggedIn: false, setup: false }], setupHidden: true,
    auth: 'viewer' });
});

test('admin hands a session to the shell', () => {
  assert.deepStrictEqual(drawn('admin'), {
    seen: [{ passwordSet: true, loggedIn: true, setup: false }], setupHidden: true,
    auth: 'admin' });
});

test('setup shows the setup form and hands no password to the shell', () => {
  assert.deepStrictEqual(drawn('setup'), {
    seen: [{ passwordSet: false, loggedIn: false, setup: true }], setupHidden: false,
    auth: 'setup' });
});

test('wait hands no password and no session to the shell', () => {
  assert.deepStrictEqual(drawn('wait'), {
    seen: [{ passwordSet: false, loggedIn: false, setup: false }], setupHidden: true,
    auth: 'wait' });
});

// --- first run (R04-11): the status poll waits for the first password

// auth.js with a counting status poll and timer; `mode` is drawn after `from`.  Returns polls, cleared timers, the
// timer left and the GET /api/auth requests.
function pollAround(from, mode, refusal) {
  const n = { polls: 0, cleared: 0, asked: 0 };
  const ctx = load(['auth'], {
    setAccess() {}, $: () => ({}), document: { documentElement: { dataset: {} } },
    statusTimer: 7, clearTimeout: () => { n.cleared += 1; }, pollStatus: () => { n.polls += 1; },
    api: async () => { n.asked += 1; return {}; },
  });
  ctx.authMode = from;
  ctx.applyAuthMode(mode);
  if (refusal) ctx.onAuthRefused(refusal);
  return { ...n, timer: ctx.statusTimer };
}

test('setup stops the status poll', () => {
  assert.deepStrictEqual(pollAround('wait', 'setup'), { polls: 0, cleared: 1, asked: 0, timer: null });
});

test('setup-ok starts the status poll at once', () => {
  assert.deepStrictEqual(pollAround('setup', 'admin'), { polls: 1, cleared: 0, asked: 0, timer: 7 });
});

test('other modes leave the status poll alone', () => {
  assert.deepStrictEqual(pollAround('wait', 'viewer'), { polls: 0, cleared: 0, asked: 0, timer: 7 });
});

test('a refusal in setup does not ask for the login state again', () => {
  assert.deepStrictEqual(pollAround('wait', 'setup', 401), { polls: 0, cleared: 1, asked: 0, timer: null });
});

test('a refusal outside setup asks for the login state', () => {
  assert.strictEqual(pollAround('wait', 'wait', 403).asked, 1);
});

test('setup shows only the setup form', () => {
  const css = fs.readFileSync('web/style.css', 'utf8');
  assert.ok(css.includes('html[data-auth="setup"] section[data-section], html[data-auth="setup"] .head-extra ' +
    '{ display: none; }'));
});

// --- login state after a restart (R04-15)

// GET /api/auth requests of checkAuthAfterRestart(prev, now).
async function authChecksAfter(prev, now) {
  let asked = 0;
  const ctx = load(['auth'], { api: async () => { asked += 1; return {}; } });
  ctx.authMode = 'admin';
  ctx.authEvent = () => 'admin';
  ctx.checkAuthAfterRestart(prev, now);
  await new Promise(r => setImmediate(r));
  return asked;
}

test('a smaller uptime checks the login once', async () => {
  assert.strictEqual(await authChecksAfter(100, 99), 1);
});

test('an equal uptime does not check the login', async () => {
  assert.strictEqual(await authChecksAfter(100, 100), 0);
});

test('a greater uptime does not check the login', async () => {
  assert.strictEqual(await authChecksAfter(100, 101), 0);
});

test('the first status does not check the login', async () => {
  assert.strictEqual(await authChecksAfter(null, 5), 0);
});

test('the page has no own lock left', () => {
  const ctx = load(['auth']);
  for (const name of ['lockControls', 'setSectionHints', 'lockFields', 'lockReadOnly', 'openLogin']) {
    assert.strictEqual(typeof ctx[name], 'undefined', name);
  }
  const html = fs.readFileSync('web/index.html', 'utf8');
  for (const id of ['login-dlg', 'ro-banner', 'login-btn', 'logout-btn', 'auth-state']) {
    assert.strictEqual(html.includes(`id="${id}"`), false, id);
  }
});

test('the reason hint "zaloguj się, aby zmienić" is gone', () => {
  for (const file of ['web/index.html', ...fs.readdirSync('web/js').map(f => `web/js/${f}`)]) {
    assert.strictEqual(fs.readFileSync(file, 'utf8').includes('aby zmienić'), false, file);
  }
});

test('the login hook refuses an empty password without a request', async () => {
  let asked = 0;
  const ctx = load(['auth'], { api: async () => { asked += 1; } });
  assert.strictEqual(await ctx.authLogin(''), false);
  assert.strictEqual(asked, 0);
});

// espPlatform 0.10.2: a refused login hands the sheet the shared failure text instead of false.
test('a refused login returns the shared failure text', async () => {
  const err = { status: 429, retryAfter: 30 };
  const ctx = load(['auth'], { api: async () => { throw err; }, loginError: e => (e === err ? 'zablokowane' : '') });
  assert.strictEqual(await ctx.authLogin('tajne-1!'), 'zablokowane');
});

// Login hook with the settings page globals; returns how often the settings were read again.
async function loginReloads(unsaved) {
  let reloads = 0;
  const ctx = load(['auth'], {
    api: async () => ({}),
    toast() {},
    CONFIG_TABS: ['settings'],
    activeTab: 'settings',
    settingsUnsaved: () => unsaved,
    loadConfig: () => { reloads += 1; },
  });
  assert.strictEqual(await ctx.authLogin('tajne-1!'), true);
  return reloads;
}

// R04-06: a save waiting for the login keeps the unsaved form.
test('a login with unsaved settings does not read the settings again', async () => {
  assert.strictEqual(await loginReloads(true), 0);
});

test('a login without unsaved settings reads the settings again', async () => {
  assert.strictEqual(await loginReloads(false), 1);
});

test('everyday controls are not behind the login', () => {
  const html = fs.readFileSync('web/index.html', 'utf8');
  assert.match(html, /<button type="button" class="everyday" id="wifi-scan">/);
  assert.match(html, /<button type="button" class="quiet everyday" id="screen-wake" hidden>/);
});

test('the setup and login forms have no user name field', () => {
  const html = fs.readFileSync('web/index.html', 'utf8');
  assert.strictEqual(/name="username"/.test(html), false);
});

// --- restore body

// restoreBody of service.js with the settings page globals it reads.
function restoreBody(data) {
  const ctx = load(['service'], {
    FIELD_NAMES: { hostname: 'nazwa panelu', wifi_pass: 'hasło Wi-Fi' },
    configLoaded: { hostname: 'panel' },
    secretLike: k => k === 'wifi_pass',
  });
  return JSON.parse(JSON.stringify(ctx.restoreBody(data)));
}

test('restore of a 0.10.x backup sends backup_format and the clear password', () => {
  const r = restoreBody({ hostname: 'panel', admin_pass: 'stare-haslo1!' });
  assert.deepStrictEqual(r.body, { hostname: 'panel', admin_pass: 'stare-haslo1!', backup_format: 1 });
  assert.deepStrictEqual(r.changes, ['hasło administratora – zostanie zastąpione']);
});

test('restore of a 0.11.0 backup sends the hash, not a clear password', () => {
  const hash = { iterations: 10000, salt: 'aa', hash: 'bb' };
  const r = restoreBody({ hostname: 'nowy', admin_hash: hash, admin_pass: 'x', backup_format: 1 });
  assert.deepStrictEqual(r.body, { hostname: 'nowy', admin_hash: hash, backup_format: 1 });
  assert.deepStrictEqual(r.changes, ['nazwa panelu: panel → nowy', 'hasło administratora – zostanie zastąpione']);
});

test('restore of a backup without a password still sends backup_format', () => {
  const r = restoreBody({ hostname: 'panel', admin_pass: '' });
  assert.deepStrictEqual(r.body, { hostname: 'panel', backup_format: 1 });
  assert.deepStrictEqual(r.changes, []);
  assert.strictEqual(r.plugins, null);
});
