// Login of the web page (Z-915, web-auth.md §Interface, docs/api.md "Login check"): reading needs no login, every
// change except everyday operation does.  The page asks GET /api/auth {passwordSet, loggedIn} on start and when the
// status shows another password state, then draws one of four states: "wait" (not known yet), "setup" (no admin
// password: only the form "Ustaw hasło administratora"), "viewer" (no session) and "admin" (session).  The header,
// the login sheet and the session lock are the espPlatform shell's (docs/contract.md 12.4, one mode, op. 2026-11-07):
// a change control in .needs-auth tapped without a session opens the login sheet, then runs; .everyday controls and
// [data-no-lock] help buttons never ask.  The browser keeps the session cookie; the page never stores the password.
// The requests of util.js get the CSRF header from here through setRequestAuth().
'use strict';

var authMode = 'wait';
var authPasswordSet = null; // last known passwordSet / auth.enabled (null = not known yet)
var authChecking = false;
// CSRF header of every state-changing request (web-auth.md §Session and requests).
var CSRF_HEADERS = { 'X-Requested-With': 'fetch' };

// Next state from state `mode` and event `ev`: { type: 'auth', passwordSet, loggedIn } (answer of GET /api/auth),
// 'setup-ok', 'login-ok', 'logout', 'refused' (a request got 401).  An event that does not apply keeps the state.
function authTransition(mode, ev) {
  if (ev && ev.type === 'auth') {
    if (!ev.passwordSet) return 'setup';
    return ev.loggedIn ? 'admin' : 'viewer';
  }
  if (ev === 'setup-ok' && mode === 'setup') return 'admin';
  if (ev === 'login-ok' && mode === 'viewer') return 'admin';
  if ((ev === 'logout' || ev === 'refused') && mode === 'admin') return 'viewer';
  return mode;
}

// Removes the password an older page kept in localStorage for HTTP Basic (0.10.x); storage may be blocked.
function forgetStoredPassword() {
  try { localStorage.removeItem('adminPass'); } catch { /* storage blocked: nothing stored either */ }
}

// Draws state `mode`: the access state of the shell header (setAccess; `setup` makes the shell hide its navigation,
// bar and access text and button, contract 12.3, Z-961) and the setup form.  Before the first
// password the panel answers /api/status with 401, so setup stops the status poll and leaving setup starts it at once
// (R04-11); the style shows only the setup form while data-auth is "setup".
function applyAuthMode(mode) {
  const wasSetup = authMode === 'setup';
  authMode = mode;
  if (mode === 'setup') {
    clearTimeout(statusTimer);
    statusTimer = null;
  } else if (wasSetup) {
    pollStatus();
  }
  document.documentElement.dataset.auth = mode;
  setAccess({
    passwordSet: mode === 'admin' || mode === 'viewer', loggedIn: mode === 'admin', setup: mode === 'setup',
  });
  $('#auth-setup').hidden = mode !== 'setup';
  // The section shown() hooks of openclu_page.js hide every product section in setup (outsideSetup); entering or
  // leaving setup re-reads them (shell refreshSections, contract 12.3).
  if ((mode === 'setup') !== wasSetup && typeof refreshSections === 'function') refreshSections();
}

// Moves to the state that event `ev` leads to (authTransition) and draws it when it changed.
function authEvent(ev) {
  const next = authTransition(authMode, ev);
  if (next !== authMode) applyAuthMode(next);
  return next;
}

// Asks the panel for the login state and draws it.  Without an answer the state stays as it is.
async function checkAuth() {
  if (authChecking) return;
  authChecking = true;
  try {
    const r = await api('/api/auth');
    authPasswordSet = !!r.passwordSet;
    authEvent({ type: 'auth', passwordSet: !!r.passwordSet, loggedIn: !!r.loggedIn });
    wizardSync(!!r.apSetup && !!r.passwordSet); // the Wi-Fi setup wizard card (wifi_wizard.js)
  } catch {
    // The status poll shows the lost connection; the next status triggers another check.
  } finally {
    authChecking = false;
  }
}

// Called by applyStatus with the uptime of the previous status `prevUptime` (null = none) and of the new one: a
// smaller uptime means the panel restarted, which ends every session, so the login state is read again (R04-15).
function checkAuthAfterRestart(prevUptime, uptime) {
  if (prevUptime !== null && prevUptime !== undefined && uptime < prevUptime) checkAuth();
}

// Called by renderStatus with s.auth: a password set or removed elsewhere (another browser, factory reset, backup
// restore) checks the login again.
function syncAuth(auth) {
  const enabled = !!(auth && auth.enabled);
  if (authMode === 'wait' || authPasswordSet === null || enabled !== authPasswordSet) checkAuth();
}

// A request was refused: a 401 of the admin ends the session on the page (the header shows "Zaloguj się"; the shared
// request() opens the login sheet and sends the change once more, espPlatform 0.10.1); anything else (403, a 401
// before the first password) asks the panel for the login state, except in setup, where every request but the
// setup itself is refused by design (R04-11).
function onAuthRefused(status) {
  if (authMode === 'setup') return;
  if (status === 401 && authEvent('refused') === 'viewer') return;
  checkAuth();
}

setRequestAuth({
  header: () => '',
  headers: () => ({ ...CSRF_HEADERS }),
  refused: onAuthRefused,
});

// Marks `input` wrong with `text` in `msg` and focuses it.
function fieldRefused(input, msg, text) {
  input.setAttribute('aria-invalid', 'true');
  setMsg(msg, text, 'err');
  input.focus();
}

// The shell's login hook (login sheet): POST /api/login with `password`; true when the panel accepted it, else the
// sheet's text for the failure: the shared loginError() names no connection, the lockout with its time and a wrong
// password (espPlatform 0.10.2).  After the login the settings pages read the panel again, because the
// settings read with the login carry the Secret Key (WB-2), unless the form holds unsaved changes: a save waiting
// for this login (401 retry, espPlatform 0.10.4) must not lose them (R04-06).
async function authLogin(password) {
  if (!password) return false;
  try {
    await api('/api/login', { method: 'POST', body: { password }, password: '' });
  } catch (e) {
    return loginError(e);
  }
  authPasswordSet = true;
  authEvent('login-ok');
  toast('Zalogowano.');
  if (CONFIG_TABS.includes(activeTab) && !settingsUnsaved()) loadConfig(true);
  return true;
}

// "Wyloguj": POST /api/logout ends the session on the panel, then the viewer state; the Secret Key read with the
// login is dropped from the loaded settings and the form is read again without it.
async function logout() {
  try {
    await api('/api/logout', { method: 'POST', password: '' });
  } catch (err) {
    toast('Nie udało się wylogować: ' + err.message + '.', 'err', 7000);
    return;
  }
  if (configLoaded) {
    delete configLoaded.clu_pass;
    fillForm(configLoaded);
  }
  authEvent('logout');
  if (CONFIG_TABS.includes(activeTab)) loadConfig(true);
  toast('Wylogowano.');
}

// The password rule of the firmware (web_session::password_problem, web-auth.md): '' when `v` passes, else the Polish
// reason.  At least 8 characters, a digit and a special character (printable ASCII that is not a letter or digit; the
// panel also accepts non-ASCII punctuation, the page leaves that to it).  One check for the setup form and the
// password change; both show the same hint (index.html).
function passwordRuleError(v) {
  if (v.length < 8) return 'Hasło musi mieć co najmniej 8 znaków.';
  if (!/[0-9]/.test(v)) return 'Hasło musi zawierać cyfrę.';
  if (!/[\x20-\x2f\x3a-\x40\x5b-\x60\x7b-\x7e]/.test(v)) {
    return 'Hasło musi zawierać znak specjalny (nie literę i nie cyfrę).';
  }
  return '';
}

// Checks a new password `p1` and its confirmation `p2` (inputs); marks the wrong one with the reason in `msg`.
// Returns true when both pass.
function newPasswordOk(p1, p2, msg) {
  [p1, p2].forEach(el => el.removeAttribute('aria-invalid'));
  const rule = passwordRuleError(p1.value);
  if (rule) { fieldRefused(p1, msg, rule); return false; }
  if (p1.value !== p2.value) { fieldRefused(p2, msg, 'Hasła się różnią.'); return false; }
  return true;
}

// "Ustaw hasło" of a panel without a password: POST /api/setup {"password"}; the panel logs this browser in.
async function submitSetup(e) {
  e.preventDefault();
  const p1 = $('#setup-pass');
  const p2 = $('#setup-pass2');
  const msg = $('#setup-msg');
  const btn = $('#setup-save');
  if (!newPasswordOk(p1, p2, msg)) return;
  btn.disabled = true;
  btn.textContent = 'Zapisywanie…';
  try {
    await api('/api/setup', { method: 'POST', body: { password: p1.value }, password: '' });
    authPasswordSet = true;
    p1.value = '';
    p2.value = '';
    setMsg(msg, '');
    authEvent('setup-ok');
    toast('Hasło ustawione. Jesteś zalogowany.');
    if (CONFIG_TABS.includes(activeTab)) loadConfig(true);
  } catch (err) {
    if (err.field === 'password') p1.setAttribute('aria-invalid', 'true');
    setMsg(msg, 'Nie zapisano: ' + err.message + '.', 'err');
    if (err.status === 409) checkAuth();
  } finally {
    btn.disabled = false;
    btn.textContent = 'Ustaw hasło';
  }
}

// "Zmień hasło" in Ustawienia → Dostęp: POST /api/password {"current", "password"}; the panel ends every other
// session and keeps this one.  A wrong current password marks the current field.
async function submitPasswordChange() {
  const cur = $('#pw-current');
  const p1 = $('#pw-new');
  const p2 = $('#pw-new2');
  const msg = $('#pw-msg');
  const btn = $('#pw-save');
  cur.removeAttribute('aria-invalid');
  setMsg(msg, '');
  if (!cur.value) { fieldRefused(cur, msg, 'Wpisz obecne hasło.'); return; }
  if (!newPasswordOk(p1, p2, msg)) return;
  btn.disabled = true;
  try {
    await api('/api/password', { method: 'POST', body: { current: cur.value, password: p1.value } });
    [cur, p1, p2].forEach(el => { el.value = ''; });
    setMsg(msg, 'Hasło zmienione. Inne przeglądarki zostały wylogowane.', 'ok');
  } catch (err) {
    const el = err.field === 'current' ? cur : (err.field === 'password' ? p1 : null);
    if (el) el.setAttribute('aria-invalid', 'true');
    setMsg(msg, 'Nie zmieniono: ' + err.message + '.', 'err');
  } finally {
    btn.disabled = false;
  }
}

// Page start: the old stored password is removed, the setup and password forms wired, the wait state drawn, then
// the first check.
function initAuth() {
  forgetStoredPassword();
  $('#setup-form').addEventListener('submit', submitSetup);
  $('#pw-save').addEventListener('click', submitPasswordChange);
  // Enter in a password change field changes the password instead of submitting the settings form around it.
  for (const id of ['#pw-current', '#pw-new', '#pw-new2']) {
    $(id).addEventListener('keydown', e => {
      if (e.key !== 'Enter') return;
      e.preventDefault();
      submitPasswordChange();
    });
  }
  applyAuthMode('wait');
  checkAuth();
}
