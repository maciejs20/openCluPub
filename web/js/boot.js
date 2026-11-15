// Page start: connects the controls of every page, the login and the visibility handling, declares the sections to
// the espPlatform shell (navigation, theme button, session lock) and starts polling the status.  It also keeps the
// board of the connection (applyBoard): the board features decide once which optional controls and network texts
// exist on the page.
// ---------------------------------------------------------------- start

var boardInfo = null; // "board" of the first status of this page load; null until it arrives

// True when the board of this connection has feature `name` (false before the first status).
function hasFeature(name) {
  return boardFeatures(boardInfo).includes(name);
}

// Backup note of "Serwis" for the board features `features`: names exactly the secrets the backup holds in clear
// text (Wi-Fi password only on a board with Wi-Fi, Z-765; Secret Key with the CLU emulation; MQTT password with
// MQTT) and says the admin password is stored only as its hash ("admin_hash" of GET /api/config/backup, Z-915).
function backupNote(features) {
  const clear = [];
  if (features.includes('wifi')) clear.push('hasło Wi-Fi');
  if (features.includes('clu')) clear.push('Secret Key');
  if (features.includes('mqtt')) clear.push('hasło MQTT');
  // Plugin files exist only with the CLU emulation; the 1-Wire correction only with the 1-Wire feature too.
  let files = '';
  if (features.includes('clu')) {
    files = features.includes('onewire') ? ', pliki wtyczek (z korektą termometrów 1-Wire)' : ', pliki wtyczek';
  }
  const secrets = clear.length ? `; ${clear.join(', ')} – jawnym tekstem` : '';
  return `Kopia zawiera ustawienia${files}${secrets}; hasło administratora tylko jako skrót. ` +
    'Przechowuj ją bezpiecznie.';
}

// Takes the "board" of a status.  The first one shows every [data-feature] element whose feature the board
// has (all start hidden: no dead controls) and swaps the firmware picker of "Serwis" for the USB note on a
// variant without OTA.  A later status of another board or image (id or env changed: the panel was
// reflashed) reloads the page, because the page was built for the old one.
function applyBoard(b) {
  if (!b) return;
  if (boardInfo) {
    if (boardInfo.id !== b.id || boardInfo.env !== b.env) location.reload();
    return;
  }
  boardInfo = b;
  // A fixed module set ([data-set] texts of index.html): "locked" texts shown, "free" ones (bind, add) hidden.
  document.body.classList.toggle('set-locked', moduleSetLocked());
  const features = boardFeatures(b);
  $$('[data-feature]').forEach(el => { el.hidden = !features.includes(el.dataset.feature); });
  // [data-feature-off]: the text for a board without that feature (e.g. "DHCP" without the CLU emulation, Z-935 D13).
  $$('[data-feature-off]').forEach(el => { el.hidden = features.includes(el.dataset.featureOff); });
  $('#selftest-hint').textContent = selftestHint(features);
  $('#backup-note').textContent = backupNote(features);
  $('#ota-form').hidden = !b.ota;
  $('#ota-hint').hidden = !b.ota;
  // The assets upload needs both the partition (feature "assets") and the network update of the variant.
  $('#assets-ota').hidden = !b.ota || !features.includes('assets');
  const none = $('#ota-none');
  none.hidden = !!b.ota;
  none.textContent = b.ota ? '' : `Ten wariant (${b.variant}) nie ma miejsca na aktualizację przez sieć. ` +
    `Wgraj obraz ${b.env} przez USB (scripts/flash/flash.py).`;
  if (typeof refreshForm === 'function' && configLoaded) refreshForm();
  if (configLoaded) loadMqttCa();
  // The sections of absent features leave the navigation (e.g. #modules in a tfbus image); the shell moves away from
  // a section no longer shown.
  refreshSections();
}

// The group outline of "Ustawienia": scrolls to the group without putting it in the address (the address holds the
// section).
function initTabs() {
  $$('.toc a').forEach(a => a.addEventListener('click', e => {
    const target = document.getElementById(a.getAttribute('href').slice(1));
    if (!target) return;
    e.preventDefault();
    jumpTo(target);
  }));

  initToc();
}

// Settings form: save, field checks after an edit (the message clears while typing), reload, the restart
// for a pending uplink, „Ustaw sieć” of the service mode, Wi-Fi scan, open network, password reveal, the MQTT
// CA upload and the warning before leaving with unsaved changes.
function initSettings() {
  const f = form();
  // Save is the submit button of #cfg-form (Enter in a field saves); the product shows the result itself (false).
  configBar = productSaveBar('savebar', {
    form: 'cfg-form',
    onSave: async () => { await saveConfig(); return false; },
    onCancel: () => loadConfig(),
  }, [h('span', { class: 'savebar-detail', id: 'save-note', hidden: true,
    text: 'Zapis przerwie na chwilę połączenie z openClu.' })]);
  // The screen mode group sits on the "SmartPanel" page, outside the form element (form="cfg-form"), so
  // its events do not bubble to the form: both get the same handlers.
  [f, $('#g-screen')].forEach(box => {
    box.addEventListener('input', e => {
      if (e.target.name) setFieldError(e.target, '');
      refreshForm();
    });
    // A field is checked when the operator leaves it after an edit ("change"), not on every key.
    box.addEventListener('change', e => {
      checkField(e.target);
      if (e.target.name === 'mqtt_enabled') checkField(f.elements.mqtt_url);
      refreshForm();
    });
  });
  $('#uplink-reboot').addEventListener('click', reboot);
  $('#tf-reset-guard').addEventListener('click', resetTfbusGuard);
  $('#hero-net').addEventListener('click', () => gotoSettings('g-wifi'));
  $('#f-mqtt-ca-send').addEventListener('click', () => sendMqttCa(false));
  $('#f-mqtt-ca-del').addEventListener('click', () => sendMqttCa(true));
  $('#wifi-scan').addEventListener('click', () => scanWifi(true));
  $('#wifi-open').addEventListener('change', e => {
    const p = f.elements.wifi_pass;
    p.disabled = e.target.checked;
    if (e.target.checked) { p.value = ''; setFieldError(p, ''); }
    refreshForm();
  });
  $$('.reveal').forEach(b => b.addEventListener('click', () => {
    const input = $('input', b.parentElement);
    const show = input.type === 'password';
    input.type = show ? 'text' : 'password';
    b.setAttribute('aria-pressed', String(show));
    b.setAttribute('aria-label', show ? 'Ukryj hasło' : 'Pokaż hasło');
    b.textContent = show ? 'Ukryj' : 'Pokaż';
  }));
  window.addEventListener('beforeunload', e => {
    if (Object.keys(changedFields()).length) e.preventDefault();
  });
}

// File picker and drop zone of one upload form: `pick` gets the chosen or dropped file.
function wireDrop(drop, input, pick) {
  input.addEventListener('change', e => pick(e.target.files[0]));
  ['dragenter', 'dragover'].forEach(t => drop.addEventListener(t,
    e => { e.preventDefault(); drop.classList.add('over'); }));
  ['dragleave', 'drop'].forEach(t => drop.addEventListener(t, () => drop.classList.remove('over')));
  drop.addEventListener('drop', e => {
    e.preventDefault();
    const file = e.dataTransfer.files[0];
    if (file) pick(file);
  });
}

// "Serwis" tab: firmware and assets files (picker and drop), self-test, backup restore, restart, factory reset,
// core dump, the Grenton actions and the log toolbar.
function initService() {
  wireDrop($('#drop'), $('#ota-file'), pickFirmware);
  wireDrop($('#assets-drop'), $('#assets-file'), pickAssets);
  $('#ota-form').addEventListener('submit', e => { e.preventDefault(); uploadFirmware(false); });
  $('#assets-form').addEventListener('submit', e => { e.preventDefault(); uploadAssets(); });
  $('#ota-force').addEventListener('click', forceFirmware);
  $('#selftest-run').addEventListener('click', runSelftest);
  $('#backup-get').addEventListener('click', () => downloadFile('/api/config/backup', 'openclu-config.json'));
  $('#coredump-get').addEventListener('click', () => downloadFile('/api/coredump', 'coredump.bin'));
  $('#restore-file').addEventListener('change', e => { restoreBackup(e.target.files[0]); e.target.value = ''; });
  $('#reboot').addEventListener('click', reboot);
  $('#factory').addEventListener('click', factoryReset);
  $('#coredump-del').addEventListener('click', deleteCoredump);
  $('#grenton-reload').addEventListener('click', grentonReload);
  $('#grenton-forget').addEventListener('click', grentonForget);

  $('#log-level').addEventListener('change', () => renderLog(logEntries, true));
  $('#log-find').addEventListener('input', () => renderLog(logEntries, true));
  $('#log-pause').addEventListener('click', e => {
    logPaused = !logPaused;
    e.currentTarget.setAttribute('aria-pressed', String(logPaused));
    e.currentTarget.textContent = logPaused ? 'Wznów' : 'Wstrzymaj';
    pollLogs();
  });
  $('#log-save').addEventListener('click', saveLog);
  $('#log-clear').addEventListener('click', () => { logEntries.length = 0; renderLog([], true); });
}

// Page start (onPageStart in index.html, after every script loaded): every section, power buttons, polling
// paused while the browser tab is hidden, then the sections of the shell and the first status.
function init() {
  $$('[data-power]').forEach(b => b.addEventListener('click', () => powerAction(b.dataset.power, b)));
  initTabs();
  initAuth();
  initSettings();
  initInfo();
  initJump();
  initCpuPane();
  initModules();
  initService();
  // screen.js is embedded only in an image with a display (Z-796).
  if (typeof initScreen === 'function') initScreen();
  initBoard();
  document.addEventListener('visibilitychange', () => {
    if (!document.hidden) { pollStatus(); pollLogs(); pollMemory(); pollModuleValues(); }
  });
  // Network back (F26): ask the panel at once instead of waiting out the back-off.
  window.addEventListener('online', () => { if (!document.hidden) pollStatus(); });
  $('#conn-retry').addEventListener('click', () => pollStatus());
  // The "no answer for …" counter of the header ticks locally, without requests.
  setInterval(() => { if (!document.hidden) renderDevice(); }, 1000);

  // The section of the address, else the remembered one, else "Przegląd"; login and logout through the shell.
  startSections({ login: authLogin, logout });
  pollStatus();
}

onPageStart(init);
