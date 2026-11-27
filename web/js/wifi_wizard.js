// Wi-Fi setup wizard of the configuration AP (espPlatform 0.31.0/0.32.0, contract section 26, docs/api.md "Wi-Fi setup
// wizard"): when GET /api/auth says apSetup, the overview shows one card: the network list (answered from the AP map
// while the AP runs), name and password, "Połącz" (POST /api/wifi/setup, login through the shell sheet), then the
// trial state read every WIZARD_POLL_MS from GET /api/wifi/setup until the result.  The device stores the network only
// after a successful trial and restarts into it; a failure keeps the previous settings.
'use strict';

// Poll period of GET /api/wifi/setup while a trial runs.
var WIZARD_POLL_MS = 1000;
// Mirrors wifi_trial::check_ssid / check_password of espPlatform: 1-32 bytes; empty, 8-63 characters or 64 hex digits.
var WIZARD_SSID_MAX = 32;
var wizardOffer = false; // last apSetup of GET /api/auth
var wizardTimer = null;
var wizardScanned = false;

// Polish refusal of the network name `ssid` before sending, or '' when the device accepts it.
function wizardSsidError(ssid) {
  const bytes = new TextEncoder().encode(ssid).length;
  // eslint-disable-next-line no-control-regex
  if (bytes < 1 || bytes > WIZARD_SSID_MAX || /[\x00-\x1f\x7f]/.test(ssid)) return 'Podaj nazwę sieci (1–32 znaki).';
  return '';
}

// Polish refusal of the network password `pass` before sending, or '' when the device accepts it.
function wizardPassError(pass) {
  if (pass === '' || (pass.length >= 8 && pass.length <= 63) || /^[0-9a-fA-F]{64}$/.test(pass)) return '';
  return 'Hasło sieci: puste albo 8–63 znaki lub 64 cyfry szesnastkowe.';
}

// Reason texts of a failed trial (GET /api/wifi/setup "reason").
var WIZARD_REASONS = {
  wrongPassword: 'złe hasło sieci',
  notFound: 'sieci nie ma w zasięgu',
  noAddress: 'sieć nie przydzieliła adresu IP',
  timeout: 'upłynął czas łączenia',
  saveFailed: 'nie udało się zapisać ustawień'
};

// Seconds (rounded up) of `ms`, at least 0.
function wizardSec(ms) {
  return Math.max(0, Math.ceil((ms || 0) / 1000));
}

// View of the trial state `st` (GET /api/wifi/setup): { text, kind ('' | 'ok' | 'err'), busy } where busy = keep
// polling and keep the form locked.
function wizardView(st) {
  const ssid = `„${st.ssid || ''}”`;
  switch (st.state) {
    case 'connecting': {
      if (st.stage === 'address') {
        const left = wizardSec(st.remainingMs);
        return { text: `Połączono z ${ssid}, czekam na adres IP (${left} s)…`, kind: '', busy: true };
      }
      return { text: `Łączenie z ${ssid}` + (st.channel ? `, kanał ${st.channel}` : '') +
        ` (${wizardSec(st.remainingMs)} s)…`, kind: '', busy: true };
    }
    case 'saving':
      return { text: `Połączono z ${ssid} (adres ${st.ip}). Zapisywanie ustawień…`, kind: '', busy: true };
    case 'restarting': {
      const host = st.hostname ? `http://${st.hostname}.local lub ` : '';
      return { text: `Połączono z ${ssid}. openClu uruchomi się ponownie za ${wizardSec(st.restartInMs)} s. ` +
        `Potem połącz się z siecią ${ssid} i otwórz ${host}http://${st.ip}; sieć konfiguracyjna ` +
        `„${st.apSsid || ''}” zniknie.`, kind: 'ok', busy: true };
    }
    case 'failed':
      return { text: `Nie połączono z ${ssid}: ${WIZARD_REASONS[st.reason] || st.reason}. Poprzednie ustawienia ` +
        'zostają.', kind: 'err', busy: false };
    default:
      return { text: '', kind: '', busy: false };
  }
}

// Shows or hides the card for the apSetup of GET /api/auth (`offer`); the first showing loads the network list.
function wizardSync(offer) {
  wizardOffer = !!offer;
  $('#wifi-wizard').hidden = !wizardOffer;
  if (!wizardOffer) return;
  if (!wizardScanned) { wizardScanned = true; wizardScan(); }
  wizardPoll();
}

// Fills the network list from /api/wifi/scan (the AP map while the configuration AP runs); a button sets the name.
async function wizardScan() {
  const ul = $('#wiz-nets');
  try {
    let r = await api('/api/wifi/scan', { method: 'POST' });
    for (let i = 0; r.scanning && i < 10; i++) {
      await new Promise(res => setTimeout(res, WIZARD_POLL_MS));
      r = await api('/api/wifi/scan');
    }
    const list = (r.networks || []).slice().sort((a, b) => b.rssi - a.rssi);
    ul.replaceChildren(...list.map(n => {
      const b = h('button', { type: 'button' }, h('span', { class: 'ssid', text: n.ssid, translate: 'no' }),
        h('span', { class: 'meta', text: `${n.rssi} dBm · ${n.secure ? 'zabezpieczona' : 'otwarta'}` }));
      b.addEventListener('click', () => { $('#wiz-ssid').value = n.ssid; $('#wiz-pass').focus(); });
      return h('li', {}, b);
    }));
    ul.hidden = list.length === 0;
  } catch {
    ul.hidden = true; // the name can still be typed
  }
}

// Draws the trial state and polls again while it runs.
function wizardShow(st) {
  const v = wizardView(st);
  setMsg($('#wiz-msg'), v.text, v.kind);
  $('#wiz-connect').disabled = v.busy;
  clearTimeout(wizardTimer);
  wizardTimer = v.busy ? setTimeout(wizardPoll, WIZARD_POLL_MS) : null;
}

// One read of GET /api/wifi/setup; a lost answer (the radio follows the new network's channel) polls again.
async function wizardPoll() {
  if (!wizardOffer) return;
  try {
    wizardShow(await api('/api/wifi/setup'));
  } catch {
    clearTimeout(wizardTimer);
    wizardTimer = setTimeout(wizardPoll, WIZARD_POLL_MS);
  }
}

// "Połącz": checks the fields like the device, then starts the trial.
async function wizardConnect() {
  const ssid = $('#wiz-ssid');
  const pass = $('#wiz-pass');
  const msg = $('#wiz-msg');
  ssid.removeAttribute('aria-invalid');
  pass.removeAttribute('aria-invalid');
  const bad = wizardSsidError(ssid.value) ? ssid : (wizardPassError(pass.value) ? pass : null);
  if (bad) {
    bad.setAttribute('aria-invalid', 'true');
    setMsg(msg, wizardSsidError(ssid.value) || wizardPassError(pass.value), 'err');
    return;
  }
  $('#wiz-connect').disabled = true;
  try {
    const st = await api('/api/wifi/setup', { method: 'POST', body: { ssid: ssid.value, password: pass.value } });
    pass.value = '';
    wizardShow(st);
  } catch (err) {
    const el = err.field === 'ssid' ? ssid : (err.field === 'password' ? pass : null);
    if (el) el.setAttribute('aria-invalid', 'true');
    setMsg(msg, 'Nie rozpoczęto: ' + err.message + '.', 'err');
    $('#wiz-connect').disabled = false;
  }
}

onPageStart(() => {
  $('#wiz-connect').addEventListener('click', wizardConnect);
});
