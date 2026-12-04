// "Serwis" tab actions: self-test, full hardware test, restoring a settings backup (with the plugin files, docs/api.md
// "Kopia ustawień i przywracanie"), restart, factory reset, deleting the core dump and the Grenton
// actions (reload Lua, forget the project).
// ---------------------------------------------------------------- autotest

var TEST_NAMES = { pass: 'OK', warn: 'Uwaga', fail: 'Błąd' };

// Description of the self-test for the board features `features` (boardFeatures()): names the network the board
// has and warns about the screen only with a display.  The run takes tens of milliseconds (the screen PSRAM
// measurement is the longest step: two frames read, tens of ms), hence "ułamek sekundy".
function selftestHint(features) {
  const nets = [['wifi', 'Wi-Fi'], ['eth', 'Ethernet']].filter(n => features.includes(n[0])).map(n => n[1]);
  const net = nets.length ? `sieć (${nets.join(' i ')})` : 'sieć';
  return `Sprawdza sprzęt, pamięć i ${net}. Trwa ułamek sekundy` +
    (features.includes('display') ? ', ekran może na moment mrugnąć.' : '.');
}

// Body of the factory reset question: with Wi-Fi (`wifi`) the panel forgets the network and is set up again from its
// access point; without Wi-Fi (Z-765) it comes back on Ethernet at the router's DHCP address.
function factoryResetBody(wifi) {
  if (!wifi) {
    return ['openClu zapomni hasło administratora i wszystkie ustawienia, po czym uruchomi się ponownie.',
      'Potem otwórz stronę openClu pod adresem nadanym przez router (DHCP), aby skonfigurować go od nowa.'];
  }
  return ['openClu zapomni sieć Wi-Fi, hasło administratora i wszystkie ustawienia, po czym uruchomi się ponownie.',
    'Potem połącz się z siecią Wi-Fi „openClu-…” i otwórz http://192.168.4.1/, aby skonfigurować go '
    + 'od nowa.'];
}

// Runs the self-test and lists every result with a summary line.
async function runSelftest() {
  const btn = $('#selftest-run');
  const ul = $('#selftest');
  const sum = $('#selftest-sum');
  btn.disabled = true;
  setMsg(sum, 'Trwa…');
  try {
    const r = await api('/api/selftest', { method: 'POST', timeout: 30000 });
    ul.replaceChildren(...r.results.map(t => h('li', { class: t.status },
      h('span', { class: 'st', text: TEST_NAMES[t.status] || t.status }),
      h('span', { text: t.name }),
      h('span', { class: 'detail', text: t.detail || '' }))));
    const bad = r.results.filter(t => t.status !== 'pass').length;
    const text = (r.overall === 'pass' ? 'Wszystkie testy zaliczone'
        : `${bad} ${plural(bad, 'test wymaga', 'testy wymagają', 'testów wymaga')} uwagi`) +
      ` (${r.duration_ms} ms).`;
    setMsg(sum, text, r.overall === 'pass' ? 'ok' : 'err');
  } catch (e) {
    ul.replaceChildren();
    setMsg(sum, 'Nie udało się: ' + e.message, 'err');
  } finally {
    btn.disabled = false;
  }
}

// ---------------------------------------------------------------- full hardware test (Z-1016)

// Polish names of the full hardware test steps (API names of docs/api.md "Full hardware test").
var HWTEST_STEPS = {
  clu_pause: 'Wstrzymanie CLU', ram: 'RAM wewnętrzny', psram: 'PSRAM', flash: 'Pamięć flash',
  app_image: 'Obraz firmware', partitions: 'Partycje', i2c: 'Magistrala I2C', rtc: 'Zegar RTC',
  ethernet_phy: 'PHY Ethernet', onewire: '1-Wire',
};
// Poll period of GET /api/hwtest while the test runs [ms].
var HWTEST_POLL_MS = 1000;
// Polls without an answer after which the page stops waiting (about 3 minutes; the test takes tens of seconds).
var HWTEST_POLL_MAX = 180;

// Summary line of a full hardware test state `r` (GET /api/hwtest): progress while running, the verdict with the
// count of rows needing attention and the duration in seconds when done, '' when idle.
function hwtestSummary(r) {
  if (r.state === 'running') {
    return `Trwa: ${HWTEST_STEPS[r.step] || r.step || '…'} (${r.progress} %)`;
  }
  if (r.state !== 'done') return '';
  const bad = r.results.filter(t => t.status !== 'pass').length;
  const head = r.overall === 'pass' ? 'Sprzęt sprawny'
    : `${bad} ${plural(bad, 'test wymaga', 'testy wymagają', 'testów wymaga')} uwagi`;
  return `${head} (${Math.round(r.duration_ms / 1000)} s).`;
}

// Shows the state `r` of the full hardware test: the result rows and the summary line.
function showHwtest(r) {
  $('#hwtest').replaceChildren(...r.results.map(t => h('li', { class: t.status },
    h('span', { class: 'st', text: TEST_NAMES[t.status] || t.status }),
    h('span', { text: HWTEST_STEPS[t.name] || t.name }),
    h('span', { class: 'detail', text: t.detail || '' }))));
  const done = r.state === 'done';
  setMsg($('#hwtest-sum'), hwtestSummary(r), done ? (r.overall === 'pass' ? 'ok' : 'err') : '');
}

// Polls GET /api/hwtest until the test is done (or HWTEST_POLL_MAX polls passed) and shows every state.
async function pollHwtest() {
  for (let i = 0; i < HWTEST_POLL_MAX; i++) {
    await new Promise(resolve => setTimeout(resolve, HWTEST_POLL_MS));
    let r;
    try {
      r = await api('/api/hwtest');
    } catch {
      continue;
    }
    showHwtest(r);
    if (r.state !== 'running') return;
  }
  setMsg($('#hwtest-sum'), 'Brak wyniku testu – odśwież stronę.', 'err');
}

// Asks for a confirmation (the CLU stops for the test), starts the full hardware test and follows it to the end.
async function runHwtest() {
  const ok = await ask({ title: 'Uruchomić pełny test sprzętu?',
    body: ['Na czas testu (kilkadziesiąt sekund) emulacja CLU zostanie wstrzymana: Object Manager zobaczy CLU jako '
      + 'niedostępne, a projekt nie będzie działał.',
    'Test sprawdza całą wolną pamięć RAM i PSRAM, czyta całą pamięć flash i sprawdza układy płytki. '
      + 'Niczego nie zapisuje i nie przełącza wyjść.'], ok: 'Uruchom test' });
  if (!ok) return;
  const btn = $('#hwtest-run');
  btn.disabled = true;
  try {
    showHwtest(await api('/api/hwtest', { method: 'POST' }));
    await pollHwtest();
  } catch (e) {
    setMsg($('#hwtest-sum'), 'Nie udało się: ' + e.message, 'err');
  } finally {
    btn.disabled = false;
  }
}

// ---------------------------------------------------------------- kopia ustawień

// Plugin files of a backup listed in the restore summary (every file of the "plugins" part, WB-6).
var RESTORE_PLUGIN_PARTS = [
  ['board', 'konfiguracja płytki'], ['esp32', 'konfiguracja wtyczki ESP32'], ['mqtt', 'konfiguracja MQTT'],
  ['onewire', 'konfiguracja 1-Wire'], ['buses', 'magistrale (RS485, I2C, ekspandery)'],
  ['modbus', 'konfiguracja Modbus'], ['onewire_cal', 'korekta termometrów 1-Wire'],
];

// Reads and parses a backup file; returns its object, or null after showing why it is not a backup in `msg`.
async function readBackupFile(file, msg) {
  let data;
  try {
    data = JSON.parse(await file.text());
  } catch {
    setMsg(msg, 'To nie jest plik JSON.', 'err');
    return null;
  }
  if (!data || typeof data !== 'object' || Array.isArray(data) || typeof data.hostname !== 'string') {
    setMsg(msg, 'To nie jest kopia ustawień openClu (brak pola hostname).', 'err');
    return null;
  }
  return data;
}

// Settings of the backup `data` into `body` and the summary lines of what changes into `changes` (a secret, or the
// Secret Key the page did not read, as "will be replaced").
function restoreChanges(data, body, changes) {
  for (const k of Object.keys(FIELD_NAMES)) {
    if (!(k in data)) continue;
    body[k] = data[k];
    if (secretLike(k)) changes.push(`${FIELD_NAMES[k]} – zostanie zastąpione`);
    else if (k in configLoaded && data[k] !== configLoaded[k]) {
      changes.push(`${FIELD_NAMES[k]}: ${configLoaded[k]} → ${data[k]}`);
    }
  }
}

// Value of "backup_format" every restore sends (firmware settings::kBackupFormat): it marks the body as a backup, the
// only body that may carry the admin password, so a 0.10.x backup without the marker restores too (Z-915).
var BACKUP_FORMAT = 1;

// The admin password of the backup `data` into `body`: its hash ("admin_hash", 0.11.0 on), or the clear password of a
// 0.10.x backup ("admin_pass", hashed by the panel); a summary line into `changes`.  Nothing when the backup has none.
function restoreAdmin(data, body, changes) {
  if (data.admin_hash && typeof data.admin_hash === 'object' && !Array.isArray(data.admin_hash)) {
    body.admin_hash = data.admin_hash;
  } else if (typeof data.admin_pass === 'string' && data.admin_pass !== '') {
    body.admin_pass = data.admin_pass;
  } else {
    return;
  }
  changes.push('hasło administratora – zostanie zastąpione');
}

// Request body of the restore of backup `data` with the summary lines and the "plugins" part: { body, changes,
// plugins }.  The body always carries "backup_format".
function restoreBody(data) {
  const body = {};
  const changes = [];
  restoreChanges(data, body, changes);
  restoreAdmin(data, body, changes);
  const plugins = restorePluginParts(data, body, changes);
  body.backup_format = BACKUP_FORMAT;
  return { body, changes, plugins };
}

// The "plugins" part of the backup into `body` and its summary line into `changes`; returns the part or null.
function restorePluginParts(data, body, changes) {
  const plugins = data.plugins && typeof data.plugins === 'object' && !Array.isArray(data.plugins)
    ? data.plugins : null;
  if (!plugins) return null;
  body.plugins = plugins;
  const parts = RESTORE_PLUGIN_PARTS.filter(([k]) => k in plugins).map(([, n]) => n);
  if (parts.length) {
    changes.push('Pliki wtyczek: ' + parts.join(', ') + ' – zostaną sprawdzone i zapisane, jeśli się różnią');
  }
  return plugins;
}

// True when the request body `body` fits the panel's limit (`limits.config_body` of GET /api/config, the bytes
// really sent); otherwise shows the refusal in `msg`.
function restoreFits(body, msg) {
  const limit = configLoaded.limits && configLoaded.limits.config_body;
  if (limit && new TextEncoder().encode(JSON.stringify(body)).length >= limit) {
    setMsg(msg, 'Plik jest za duży jak na kopię ustawień openClu.', 'err');
    return false;
  }
  return true;
}

// Notes of the confirmation: restart, a new admin password, a network reconnect.
function restoreNotes(body, plugins) {
  const notes = [];
  if (plugins && plugins.board) notes.push('Zmiana trybu funkcji płytki uruchomi openClu ponownie.');
  if ('admin_pass' in body || 'admin_hash' in body) {
    notes.push('Hasło administratora zmieni się na to z kopii – inne przeglądarki zostaną wylogowane.');
  }
  if (['wifi_ssid', 'wifi_pass', 'hostname'].some(k => k in body)) {
    notes.push('openClu może połączyć się ponownie z siecią i zmienić adres.');
  }
  return notes;
}

// Sends the restore and reports the result in `msg`; waits for the panel when the board mode restarts it.
async function sendRestore(body, msg) {
  try {
    const r = await api('/api/config', { method: 'POST', body });
    await loadConfig(true);
    setMsg(msg, 'Przywrócono ustawienia z kopii.' +
      (r.network_restart ? ' openClu łączy się ponownie z siecią.' : '') +
      (r.plugins_changed ? ' Pliki wtyczek zapisane.' : ''), 'ok');
    if (r.restart_required) {
      toast('Tryb funkcji płytki zmieniony. openClu uruchamia się ponownie…');
      const back = await waitForRestart();
      toast(back ? 'openClu znowu działa.' : 'openClu nie wrócił w ciągu 2 minut.', back ? '' : 'err');
    }
  } catch (e) {
    const field = e.field ? ` (pole ${FIELD_NAMES[e.field] || e.field})` : '';
    setMsg(msg, 'Nie przywrócono: ' + e.message + field, 'err');
  }
}

// Restores a backup file: shows the settings that change and which plugin files come along, asks for a
// confirmation and sends the settings and the "plugins" part to POST /api/config.  The size is checked against the
// panel's limit (`limits.config_body`) on the body really sent (WB-1).  A changed board function mode restarts the
// panel; the page then waits for it.
async function restoreBackup(file) {
  const msg = $('#restore-msg');
  setMsg(msg, '');
  if (!file) return;
  const data = await readBackupFile(file, msg);
  if (!data) return;
  await loadConfig(true);
  if (!configLoaded) { setMsg(msg, 'Nie udało się pobrać bieżących ustawień.', 'err'); return; }
  const { body, changes, plugins } = restoreBody(data);
  if (!restoreFits(body, msg)) return;
  const ok = await ask({
    title: 'Przywrócić ustawienia z kopii?',
    body: [h('ul', {}, changes.map(c => h('li', { text: c }))), ...restoreNotes(body, plugins)],
    ok: 'Przywróć',
  });
  if (ok) await sendRestore(body, msg);
}

// ---------------------------------------------------------------- restart i reset

// Restarts the panel after a confirmation and waits until it is back.
async function reboot() {
  const ok = await ask({ title: 'Uruchomić openClu ponownie?',
    body: ['openClu będzie niedostępny przez kilka–kilkanaście sekund.'], ok: 'Uruchom ponownie' });
  if (!ok) return;
  try {
    await api('/api/reboot', { method: 'POST' });
  } catch (e) {
    toast('Nie udało się: ' + e.message, 'err');
    return;
  }
  toast('openClu uruchamia się ponownie…');
  const back = await waitForRestart();
  toast(back ? 'openClu znowu działa.' : 'openClu nie wrócił w ciągu 2 minut.', back ? '' : 'err');
}

// Factory reset after typing the panel name; the page then explains how to reach the panel's own
// access point.
async function factoryReset() {
  const host = (lastStatus && lastStatus.device && lastStatus.device.hostname) || '';
  const ok = await ask({
    title: 'Przywrócić ustawienia fabryczne?',
    body: factoryResetBody(hasFeature('wifi')),
    ok: 'Przywróć fabryczne',
    danger: true,
    confirmText: host,
    confirmLabel: host ? `Wpisz nazwę openClu (${host}), aby potwierdzić` : '',
  });
  if (!ok) return;
  try {
    await api('/api/config/reset', { method: 'POST' });
  } catch (e) {
    toast('Nie udało się: ' + e.message, 'err');
    return;
  }
  holdPolling = true;
  clearTimeout(statusTimer);
  await ask({
    title: 'openClu wraca do ustawień fabrycznych',
    body: ['Za chwilę ta strona przestanie działać. ' +
      'Połącz się z siecią Wi-Fi „openClu-…” i otwórz http://192.168.4.1/.'],
    ok: 'Zamknij',
    cancel: false,
  });
}

// "Przeładuj Lua": the Grenton module loads the project scripts again (POST /api/clu/restart).
async function grentonReload() {
  const ok = await ask({
    title: 'Przeładować skrypty Lua?',
    body: ['Obiekty projektu na chwilę wrócą do stanu początkowego.'],
    ok: 'Przeładuj',
  });
  if (!ok) return;
  try {
    await api('/api/clu/restart', { method: 'POST' });
    toast('Skrypty Lua wczytują się od nowa.');
  } catch (e) {
    toast('Nie udało się: ' + e.message, 'err');
  }
  pollStatus();
}

// "Zapomnij projekt": after typing the panel name the Grenton module drops the key, the project files
// and the address from OM (POST /api/clu/forget); the panel waits for OM in the factory phase.
async function grentonForget() {
  const host = (lastStatus && lastStatus.device && lastStatus.device.hostname) || '';
  const ok = await ask({
    title: 'Zapomnieć projekt CLU?',
    body: [
      'openClu skasuje klucz projektu, pliki Lua, wartości Storage i adres nadany przez Object Manager.',
      'Aby wrócił do instalacji, dodaj go ponownie w Object Managerze i wyślij projekt.',
    ],
    ok: 'Zapomnij projekt',
    danger: true,
    confirmText: host,
    confirmLabel: host ? `Wpisz nazwę openClu (${host}), aby potwierdzić` : '',
  });
  if (!ok) return;
  try {
    await api('/api/clu/forget', { method: 'POST' });
    toast('openClu zapomina projekt CLU.');
  } catch (e) {
    toast('Nie udało się: ' + e.message, 'err');
  }
  pollStatus();
}

// Deletes the stored core dump after a confirmation.
async function deleteCoredump() {
  const ok = await ask({ title: 'Usunąć zrzut pamięci?',
    body: ['Pobierz go wcześniej, jeśli chcesz zbadać przyczynę awarii.'], ok: 'Usuń', danger: true });
  if (!ok) return;
  try {
    await api('/api/coredump', { method: 'DELETE' });
    toast('Zrzut usunięty.');
  } catch (e) {
    toast('Nie udało się: ' + e.message, 'err');
  }
  pollStatus();
}

