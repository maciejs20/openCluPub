// "Przegląd" tab: overall state (focal point), the attention list grouped by area (every
// irregularity of the panel, the Grenton module and the plugins), Grenton diagnostics, network,
// memory, CPU load and power actions; data from GET /api/status.  The screen preview is screen.js.
// ---------------------------------------------------------------- overview

var lastStatus = null;
var lastOkAt = 0;
var statusFails = 0;
// True after the quick re-poll for a missing CPU load was spent; reset by an answer with the load.
var cpuRetried = false;
var statusTimer = null;
var holdPolling = false;    // OTA or a restart wait runs its own polling loop
var sleepingSince = null;   // inferred state: this page put the panel to sleep
var attentionKey = '';
var movedHint = null;       // {ip, host} after a network restart the panel did not come back from (settings.js)
// Polish names of the links of /api/status net.links.
// Line of the service mode (state block and attention list).
var SERVICE_TEXT = 'openClu czeka na konfigurację sieci. Emulacja CLU, wtyczki i MQTT nie działają, ' +
  'dopóki nie zapiszesz ustawień.';
var LINK_NAMES = { eth: 'Ethernet', wifi_sta: 'Wi-Fi (klient)', wifi_ap: 'Punkt dostępowy' };

// Polish names of time.source (the last setter of the clock), shown after the local time; "none" shows nothing.
var TIME_SOURCES = { rtc: 'z zegara RTC', ntp: 'NTP', set: 'ustawiony przez SetDateTime',
  kept: 'zachowany po restarcie' };

// Speed and duplex of an Ethernet link ("100 Mb/s, pełny dupleks").
function ethSpeed(l) {
  return `${l.speed_mbps}\u00a0Mb/s, ${l.full_duplex ? 'pełny dupleks' : 'półdupleks'}`;
}

// Link losses and leases of an Ethernet link since start (" · zaniki łącza: 3 · dzierżawy DHCP: 4"); empty without
// a loss, so a steady link shows nothing extra and a flapping one stays visible.
function ethFlaps(l) {
  if (!l.link_downs) return '';
  return ` · zaniki łącza: ${l.link_downs} · dzierżawy DHCP: ${l.leases || 0}`;
}

// LED level and text of the Ethernet link `l` (see linkState).
function ethLinkState(l, net) {
  if (l.fault === 'phy_not_found') return ['err', 'brak układu PHY (sterownik nie wystartował)'];
  const flaps = ethFlaps(l);
  if (l.state === 'up' && l.has_ip) return [flaps ? 'warn' : '', `połączony · ${ethSpeed(l)} · ${l.ip}${flaps}`];
  if (l.state === 'up' || l.state === 'no_ip') {
    return ['warn', `kabel podłączony · brak adresu (DHCP nie odpowiada)${flaps}`];
  }
  if (l.state === 'unused') return ['off', 'nieużywane'];
  return [net.uplink === 'eth' ? 'err' : 'off', `brak kabla albo brak sygnału${flaps}`];
}

// Signal strength `rssi` (dBm, a negative integer) as page text: the minus sign „−” and a non-breaking space
// before the unit, e.g. „−50 dBm”.  Used by every line that shows a Wi-Fi signal (status, header pill, network
// list).
function fmtDbm(rssi) {
  return `${String(rssi).replace('-', '\u2212')}\u00a0dBm`;
}

// LED level and text of the Wi-Fi station link `l` (see linkState).
function staLinkState(l, net) {
  const dbm = fmtDbm(l.rssi);
  const ssid = (l.state === 'up' ? net.ssid : configLoaded && configLoaded.wifi_ssid) || net.ssid || '';
  if (l.state === 'up') return ['', `${ssid} · ${dbm} · ${l.ip}`];
  if (l.state === 'connecting' || l.state === 'no_ip') return ['warn', `łączenie z ${ssid}…`];
  if (l.state === 'unused') return ['off', 'nieużywane'];
  return [net.uplink === 'wifi_sta' ? 'warn' : 'off', 'brak sieci'];
}

// LED level and Polish detail of one link of net.links: [level, text]; level '' = ok, 'warn', 'err', 'off'.
// A link without signal is a fault only when it is the uplink.
function linkState(l, net) {
  if (l.link === 'eth') return ethLinkState(l, net);
  if (l.link === 'wifi_sta') return staLinkState(l, net);
  if (l.state !== 'up') return ['off', 'wyłączony'];
  const n = l.clients || 0;
  return ['warn', `${net.ssid} · ${l.ip} · ${n}\u00a0${plural(n, 'urządzenie', 'urządzenia', 'urządzeń')}`];
}

// The link of net.links named `name`, or an empty object.
function findLink(net, name) {
  return (net.links || []).find(l => l.link === name) || {};
}

// State of the panel as the page sees it: wait, offline, asleep or the reported power state.
function screenState() {
  if (!lastOkAt) return statusFails ? 'offline' : 'wait';
  if (statusFails) return sleepingSince ? 'asleep' : 'offline';
  return (lastStatus.power && lastStatus.power.state) || 'active';
}

// Connection line of the header for `c` = { setup, lastOkAt, fails, moved, ip, now }: [data-state, text].  In the
// setup state (no admin password) the panel answers GET /api/auth but /api/status with 401, so a refused status poll
// is not "no answer": the line says connected (the setup screen of a new device showed "Brak odpowiedzi").
function connLine(c) {
  if (c.setup) return ['ok', 'Połączono'];
  if (!c.lastOkAt && !c.fails) return ['wait', 'Łączenie…'];
  // The panel restarted with a new uplink and did not come back here: it may have a new address (no mDNS since
  // 0.3.12 – the router's DHCP list or the panel screen shows it).
  if (c.fails && c.moved) {
    return ['err', `Brak odpowiedzi od ${c.moved.ip} – openClu może mieć nowy adres ` +
      '(sprawdź listę DHCP routera).'];
  }
  if (c.fails) {
    return ['err', c.lastOkAt ? `Brak odpowiedzi od ${fmtDuration(Math.round((c.now - c.lastOkAt) / 1000))}`
      : 'Brak odpowiedzi'];
  }
  return ['ok', c.ip || 'Połączono'];
}

// Draws the connection line of the header and the screen preview state (also every second, for the
// "no answer for ..." counter; no requests).
function renderDevice() {
  const conn = $('#conn');
  const setup = typeof authMode !== 'undefined' && authMode === 'setup';
  const fails = setup ? 0 : statusFails;
  const [state, text] = connLine({ setup, lastOkAt, fails, moved: movedHint, now: Date.now(),
    ip: lastStatus && lastStatus.net && lastStatus.net.ip });
  conn.dataset.state = state;
  setText('conn', text);
  // "Ponów teraz" only while the panel does not answer (F26).
  $('#conn-retry').hidden = !fails;
  // Pills of the header keep the last answer, dimmed while the panel does not answer.
  $('.pills').classList.toggle('stale', !!fails);
  markBoardStale(!!fails);
  // screen.js is embedded only in an image with a display (Z-796).
  if (typeof renderScreen === 'function') renderScreen();
}

// Sets one header pill: level (ok, warn, err, off) and text; hidden without text.
function setPill(id, level, text) {
  const el = document.getElementById(id);
  el.hidden = !text;
  el.dataset.level = level;
  setText(id + '-text', text);
}

// Level and text of the network pill: service mode, the Ethernet uplink, the Wi-Fi station, the access point or
// the network mode.
function netPill(net) {
  const eth = findLink(net, 'eth');
  if (net.service_mode) return ['warn', 'Tryb serwisowy'];
  if (net.uplink === 'eth') {
    if (eth.fault === 'phy_not_found') return ['err', 'Ethernet: brak układu PHY'];
    if (eth.state === 'up' && eth.has_ip) return ['ok', `Ethernet ${eth.speed_mbps}\u00a0Mb/s`];
    if (eth.state === 'up' || eth.state === 'no_ip') return ['warn', 'Ethernet: brak adresu'];
    return ['err', 'Ethernet: brak kabla'];
  }
  if (net.mode === 'sta') {
    const bars = net.rssi === undefined ? 4 : signalBars(net.rssi);
    return [bars <= 1 ? 'warn' : 'ok', net.rssi === undefined ? 'Wi-Fi' : `Wi-Fi ${fmtDbm(net.rssi)}`];
  }
  if (net.mode === 'ap') return ['warn', 'Punkt dostępowy'];
  return ['warn', 'Wi-Fi: ' + (NET_MODES[net.mode] || net.mode || '–')];
}

// Level and text of the Grenton pill (Object Manager key and the scripts), first matching state wins.  A board
// without the Lua engine (grenton.script.engine "static", LITE) names its scripts „Projekt”, not Lua.
function grentonPill(g) {
  if (!g.enabled) {
    return ['off', !g.running ? 'CLU wyłączone' : (g.factory ? 'CLU: brak Secret Key'
        : 'CLU: brak stałych')];
  }
  const name = staticEngine(g) ? 'Projekt' : 'Lua';
  if (g.lua_emergency) return ['err', name + ': tryb awaryjny'];
  if (!g.project_key_set) return ['warn', 'OM: brak klucza'];
  if (!g.lua_loaded) return ['err', staticEngine(g) ? 'Projekt nie wczytany' : 'Lua nie wczytana'];
  if (g.lua_stubs > 0) return ['warn', name + ': zaślepki'];
  if (g.lua_missing_modules > 0) return ['warn', name + ': moduły spoza listy'];
  return ['ok', staticEngine(g) ? 'Projekt wczytany' : 'Lua wczytana'];
}

// Header pills from a status: the panel's network link (#pill-net: service mode, Ethernet or Wi-Fi texts), the
// Grenton module (Object Manager key and Lua)
// and the MQTT messages per second (mqtt.js, hidden while MQTT is off).
function renderPills(s) {
  setPill('pill-net', ...netPill(s.net || {}));
  // No Grenton pill on an image without the CLU emulation (no "grenton" section).
  if (s.clu) setPill('pill-om', ...grentonPill(s.clu));
  else setPill('pill-om', 'off', '');
  // The MQTT pill only in an image with the MQTT page script (mqtt.js, feature "mqtt").
  if (typeof renderMqttPill === 'function') renderMqttPill(s.mqtt);
  else setPill('pill-mqtt', 'off', '');
}

// Polish count of faults and warnings ("2 usterki i 5 ostrzeżeń"); empty when both are 0.
function countText(errs, warns) {
  const parts = [];
  if (errs) parts.push(`${errs} ${plural(errs, 'usterka', 'usterki', 'usterek')}`);
  if (warns) parts.push(`${warns} ${plural(warns, 'ostrzeżenie', 'ostrzeżenia', 'ostrzeżeń')}`);
  return parts.join(' i ');
}

// Headline of a panel that is not running normally (connecting, asleep, offline): { level, title, sub }, or null
// for the states with an attention list.
function heroLinkState(st, s) {
  if (st === 'wait') return { level: 'wait', title: 'Łączenie z openClu…', sub: '' };
  if (st === 'asleep') {
    // Settings not read yet: the timer is unknown, but the panel fell asleep, so it has a wake source.
    return { level: 'off', title: 'openClu jest uśpiony.',
      sub: wakeText(s, configLoaded && configLoaded.wake_interval_s) || 'Obudzi go timer budzenia.' };
  }
  if (st === 'offline') {
    return { level: 'err', title: 'openClu nie odpowiada.',
      sub: `Sprawdź zasilanie i sieć ${boardNetName(boardInfo)}. Strona ponawia próby sama.` };
  }
  return null;
}

// Headline from the attention items (operator 2026-11-16: the list beside it holds every item, so the headline
// names no item and has no line below): faults, warnings, or "Wszystko działa.".
function heroItemsState(items) {
  const errs = items.filter(i => i.level === 'err').length;
  const warns = items.filter(i => i.level === 'warn').length;
  if (errs) {
    return { level: 'err', title: errs === 1 ? 'openClu ma usterkę.' : `openClu ma usterki (${errs}).`, sub: '' };
  }
  if (warns) return { level: 'warn', title: 'openClu działa, ale wymaga uwagi.', sub: '' };
  return { level: 'ok', title: 'Wszystko działa.', sub: '' };
}

// The power line of a running panel: the backlight owner, the screen timer (without a screen only the wait for
// deep sleep), the lowered clocks while the screen is off and what holds off sleep.
function heroPowerLine(st, s) {
  const pw = s.power || {};
  const line = [];
  const next = pw.next_transition_s;
  const soon = next !== null && next !== undefined;
  // A module output bound to the backlight owns the screen: no screen-off timer, no manual switch.
  if (pw.backlight_external) line.push('Ekran sterowany wyjściem z projektu CLU.');
  if (displayState(s) === 'none') {
    // A controller without a screen: the screen-off phase is only the wait for deep sleep.
    if (st === 'screen_off' && soon) line.push(`Uśpienie za ${fmtDuration(next)}.`);
  } else if (st === 'active') {
    if (!pw.backlight_external) line.push('Ekran włączony' + (soon ? `, wygaśnie za ${fmtDuration(next)}.` : '.'));
  } else {
    line.push('Ekran wygaszony' + (soon ? `, uśpienie za ${fmtDuration(next)}.` : '.'));
  }
  if (st === 'screen_off' && pw.cpu_mhz) {
    line.push(clockText(pw.cpu_mhz, (s.display || {}).pclk_hz, !!(s.net || {}).power_save, pw.cpu_mode));
  }
  return line;
}

// Shows the power buttons that apply: wake on a dark screen, screen off on a lit one (neither without a screen or
// with the backlight owned by a module output), deep sleep only on a board with the feature (the firmware answers
// 409 otherwise) while the panel runs.
function heroPowerButtons(st, s) {
  const pw = s.power || {};
  const external = !!pw.backlight_external || displayState(s) === 'none';
  $('[data-power=wake]').hidden = external || st !== 'screen_off';
  $('[data-power=screen_off]').hidden = external || st !== 'active';
  $('[data-power=deep_sleep]').hidden = !hasFeature('deep_sleep') || (st !== 'active' && st !== 'screen_off');
}

// Draws the state block, the focal point of the tab: the overall state in one headline (the items are in the list
// beside it), the power line and the power buttons.
function renderHero() {
  const st = screenState();
  const s = lastStatus || {};
  const running = st === 'active' || st === 'screen_off';
  const items = running ? attentionItems(s) : [];
  let hero = heroLinkState(st, s) || heroItemsState(items);
  const line = heroLinkState(st, s) ? [] : heroPowerLine(st, s);
  // Service mode stops Grenton: it is the state of the panel whatever else the list holds.
  const service = running && !!(s.net || {}).service_mode;
  if (service) hero = { level: 'warn', title: 'Tryb serwisowy – emulacja CLU zatrzymana', sub: SERVICE_TEXT };
  $('#hero-net-row').hidden = !service;
  $('#ov-state').dataset.level = hero.level;
  $('#hero-summary .led').className = 'led ' + ({ ok: '', warn: 'warn', err: 'err' }[hero.level] ?? 'off');
  setText('hero-title', hero.title);
  $('#hero-sub').hidden = !hero.sub;
  setText('hero-sub', hero.sub);
  setText('power-line', line.join(' '));
  heroPowerButtons(st, s);
  renderAttention(items);
}

// Polish sentence of the lowered clocks while the screen is off ("Procesor 80 MHz, zegar ekranu 4,3 MHz
// (oszczędzanie)."); without a panel (no pclk_hz) only the CPU clock; `wifiPs` (net.power_save, what the
// firmware applied) adds ", Wi-Fi w oszczędzaniu" before the final full stop.
function clockText(cpuMhz, pclkHz, wifiPs, cpuMode) {
  // power.cpu_mode "auto": cpu_mhz is only the clock of this moment.
  const cpu = cpuMode === 'auto' ? `auto (${cpuMhz} MHz)` : `${cpuMhz} MHz`;
  const wifi = wifiPs ? ', Wi-Fi w oszczędzaniu' : '';
  if (!pclkHz) return `Procesor ${cpu} (oszczędzanie)${wifi}.`;
  const mhz = String(Math.round(pclkHz / 100000) / 10).replace('.', ',');
  return `Procesor ${cpu}, zegar ekranu ${mhz} MHz (oszczędzanie)${wifi}.`;
}

// Polish sentence of what wakes the panel from deep sleep: the touch only when the touch controller
// works (hw.touch; the firmware arms the touch wake only then), the timer when `timer` seconds are set.
// '' = no wake source: the firmware then refuses deep sleep ("invalid").
function wakeText(s, timer) {
  const touch = !!(s && s.hw && s.hw.touch);
  if (touch && timer) return `Obudzi go dotyk ekranu albo timer (co ${fmtDuration(timer)}).`;
  if (touch) return 'Obudzi go dotyk ekranu.';
  if (timer) return `Obudzi go timer (co ${fmtDuration(timer)}).`;
  return '';
}

// Opens the settings tab at group `groupId` and focuses field `focusName`.
function gotoSettings(groupId, focusName) {
  const tab = settingsTabId(groupId);
  if (activeTab === 'settings') showSettingsTab(tab);
  else selectTab('settings/' + tab);
  if (focusName) {
    setTimeout(() => { const el = fieldByName(focusName); if (el) el.focus({ preventScroll: true }); }, 300);
  }
}

// Display state from a status: "none" (controller without a screen), "ok" or "failed".
function displayState(s) {
  return (s && s.display && s.display.state) || 'none';
}

// True when the panel runs as CLU_GATE_MODBUS (grenton.identity of /api/status).
function isGate(s) {
  return !!(s && s.clu && s.clu.identity === 'gate-modbus');
}

// True when the panel runs as CLU_GATE_ALARM (the gatealarm image): no TF-Bus modules, no Modbus.
function isGateAlarm(s) {
  return !!(s && s.clu && s.clu.identity === 'gate-alarm');
}

// Cause of an unmounted storage (api device.storage_fault, firmware fs_recovery::fault_name(), Z-870).
const STORAGE_FAULT_TEXT = {
  kept_data: 'Partycja zawiera dane, których nie da się odczytać (np. nowszy format) – '
    + 'pliki NIE zostały skasowane. Wgraj obraz, który je odczyta.',
  read_failed: 'Nie udało się odczytać pamięci flash – nic nie zostało skasowane. Sprawdź dziennik.',
  format_failed: 'Pusta lub uszkodzona partycja nie dała się sformatować. Sprawdź dziennik.',
  not_found: 'Brak partycji plików albo leży poza pamięcią flash. Wgraj obraz z właściwą tablicą partycji.',
  no_memory: 'Zabrakło pamięci przy montowaniu. Uruchom openClu ponownie.',
  invalid_state: 'Partycja jest już zamontowana albo zaszyfrowana. Sprawdź dziennik.',
  other: 'Sprawdź dziennik i wgraj obraz z właściwą tablicą partycji.',
};
// "Zwolnij zapis" of blocked Storage saves (Z-874 A3-03): after the confirmation the panel tries once more to keep the
// unreadable file aside and, when that fails, lets the saves overwrite it (POST /api/clu/storage/release).
async function storageRelease() {
  const ok = await ask({
    title: 'Zwolnić zapis Storage?',
    body: ['openClu spróbuje jeszcze raz odłożyć nieczytelny plik jako /user-storage.bad. Jeśli się nie uda, '
      + 'niezapisany plik Storage zostanie nadpisany przy następnym zapisie wartości.'],
    ok: 'Zwolnij zapis',
    danger: true,
  });
  if (!ok) return;
  try {
    await api('/api/clu/storage/release', { method: 'POST', body: { overwrite: true } });
    toast('Zapis Storage zwolniony.');
  } catch (e) {
    toast('Nie udało się: ' + e.message, 'err');
  }
  pollStatus();
}

// Polish names of the parts the crash escalation can leave out or blame (device.safe_mode, docs/api.md).
const SAFE_PARTS = { clu: 'emulacja CLU', plugins: 'wtyczki i MQTT', ui: 'ekran', web: 'serwer WWW',
  net: 'sieć', boot: 'start openClu', unknown: 'nieznana część' };

// Polish text of the crash escalation state: what is off and why, and how to clear it.
function safeModeText(sm) {
  const off = (sm.disabled || []).map((p) => SAFE_PARTS[p] || p);
  if (sm.web === 'minimal') {
    off.push('strona WWW poza stanem, dziennikiem, zrzutem pamięci, aktualizacją i restartem');
  }
  if (sm.web === 'off') off.push('serwer WWW');
  if (sm.net === 'factory_ap') off.push('zapisane ustawienia sieci (działa punkt dostępowy z danymi fabrycznymi)');
  if (sm.net === 'ap_only') off.push('Ethernet i Wi-Fi klienta (działa tylko punkt dostępowy)');
  if (sm.settings === 'defaults') off.push('zapisane ustawienia (użyte domyślne; zapisane zostają w pamięci)');
  let text = 'Po serii awarii wyłączono: ' + (off.length ? off.join(', ') : 'nic') + '.';
  if (sm.culprit) {
    text += ' Ostatnia awaria: ' + (SAFE_PARTS[sm.culprit] || sm.culprit) +
      (sm.culprit_task ? ' (zadanie ' + sm.culprit_task + ')' : '') + '.';
  }
  text += ' Awarie z rzędu: ' + (sm.crash_streak || 0) + ', restarty awaryjne z rzędu: ' +
    (sm.sw_restart_streak || 0) + '.';
  // device.safe_mode.retry_in_s (shared platform 0.10.5, R01-01): the restart that retries the parts left out.
  if (sm.retry_in_s > 0) text += ' Ponowna próba za ' + Math.ceil(sm.retry_in_s / 60) + ' min.';
  if (sm.level === 'rescue') {
    text += ' openClu sam się nie restartuje (działa tylko aktualizacja i restart na żądanie); ' +
      'odrzucone restarty: ' +
      (sm.restarts_refused || 0) + '.';
  }
  return text + ' Aby wyłączyć tryb: wgraj nowy firmware, naciśnij przycisk reset, wyłącz i włącz zasilanie ' +
    'albo po 10 min stabilnej pracy uruchom openClu ponownie. Sprawdź dziennik i zrzut pamięci.';
}

// Fault catalogue of the firmware (GET /api/faults/catalog, 1.21.0): code -> {code, text, severity, source,
// selectable}; null until loaded once.  The item title of a fault is its catalogue text (op. 2026-11-25 D15).
var faultCatalog = null;
// Attention list area of the items of a fault code area (fault model part 2): device areas under "panel", the CLU
// emulation and its GATE identities under "clu", the TF-Bus module under "tfbus", the plugins under "plugins".
var FAULT_PAGE_AREA = { sys: 'panel', storage: 'panel', net: 'panel', portal: 'panel', display: 'panel',
  board: 'panel', clu: 'clu', gate: 'clu', tfbus: 'tfbus', plugin: 'plugins', mqtt: 'plugins', onewire: 'plugins',
  rs485: 'plugins', modbus: 'plugins' };
// Item level of a catalogue severity.
var FAULT_LEVEL = { critical: 'err', error: 'err', warning: 'warn' };

// Loads the fault catalogue once; a failed load is tried again at the next status poll.
async function loadFaultCatalog() {
  if (faultCatalog) return;
  try {
    const r = await api('/api/faults/catalog');
    const map = {};
    for (const e of (r && r.catalog) || []) map[e.code] = e;
    faultCatalog = map;
  } catch {
    faultCatalog = null;
  }
}

// Action that opens the service tab.
function serviceAction() {
  return { label: 'Otwórz serwis', run: () => selectTab('system') };
}

// Action that opens the service tab and runs the self-test.
function selftestAction() {
  return { label: 'Autotest', run: () => { selectTab('system'); runSelftest(); } };
}

// Extra sentence of the fields-reset fault when the stored Object Manager identity is not in this build (a GATE
// identity of an experimental image in a public one, op. 2026-11-27, Z-991): openClu runs as CLU_ZWAVE_2.
function identityResetText(fields) {
  return fields.includes('clu_identity')
    ? 'Zapisana tożsamość bramki nie jest dostępna w tej wersji – openClu działa jako CLU_ZWAVE_2. ' : '';
}

// The explanation text and the action of every fault code: code -> (fault, status) -> {text, action}.
// The title comes from the catalogue; this table only says what happened in detail and what to do.

var FAULT_DETAIL = {
  'sys.safeMode': (f, s) => ({ text: safeModeText((s.device || {}).safe_mode || {}), action: serviceAction() }),
  'sys.rescueMode': (f, s) => ({ text: safeModeText((s.device || {}).safe_mode || {}), action: serviceAction() }),
  'sys.settingsUnreadable': () => ({
    text: 'openClu działa na ustawieniach domyślnych, a Secret Key jest wyliczony z adresu MAC. Zapisz ustawienia, '
      + 'żeby je zachować – zapis zastąpi nieczytelne ustawienia.',
    action: { label: 'Ustawienia', run: () => gotoSettings('g-grenton', 'clu_pass') } }),
  'sys.settingsErased': () => ({
    text: 'Pamięć ustawień (NVS) została wyczyszczona, pliki zostały zachowane. openClu działa na ustawieniach '
      + 'domyślnych z nowym Secret Key – ustaw sieć, hasło i dodaj CLU w Object Managerze ponownie.',
    action: { label: 'Ustawienia', run: () => gotoSettings() } }),
  'sys.nvsLow': () => ({ text: 'Zapis ustawień może się nie udać. Sprawdź stronę „Pamięć”.' }),
  'sys.settingsFieldsReset': (f, s) => ({
    text: 'Nieprawidłowe pola: ' + ((s.config || {}).fields_reset || []).join(', ') + '. '
      + identityResetText((s.config || {}).fields_reset || []) + 'Pozostałe ustawienia '
      + 'zostały zachowane. Sprawdź te pola i zapisz ustawienia.',
    action: { label: 'Ustawienia', run: () => gotoSettings() } }),
  'sys.crashRestart': (f, s) => ({ text: resetName((s.device || {}).reset_reason) +
    ((s.diag || {}).crash_streak > 1 ? ` – ${s.diag.crash_streak} awarii z rzędu.` : '.') }),
  'sys.coredump': () => ({ text: 'Przyda się do analizy przyczyny. Pobierz go, potem usuń.',
    action: serviceAction() }),
  'sys.heapLow': (f, s) => ({ text: heapLowText(s.memory || {}) + 'openClu może działać niestabilnie. '
    + 'Zachowaj dziennik i zgłoś problem.' }),
  'sys.stackLow': (f, s) => {
    const t = (s.tasks || []).find(x => x.name === f.source);
    return { text: `Zadanie ${f.source}` + (t ? ` ma ${fmtBytes(t.stack_free)} wolnego stosu` : '')
      + ` (próg ${fmtBytes((s.memory || {}).stack_limit || 0)}). Zadanie może się zawiesić – `
      + 'zachowaj dziennik i zgłoś problem.' };
  },
  'sys.webReplyNoMemory': (f, s) => ({ text: `${(s.web || {}).json_overflow || 0} od startu. openClu odpowiedział `
    + 'błędem zamiast niepełnych danych; sprawdź pamięć.' }),
  'sys.webRequestNoMemory': (f, s) => ({ text: `${(s.web || {}).json_nomem || 0} od startu. openClu nie zmieścił `
    + 'przesłanych danych w pamięci; sprawdź pamięć i spróbuj ponownie.' }),
  'sys.loginLocked': (f, s) => ({ text: `${(s.web || {}).auth_failed || 0} błędnych prób logowania od startu, `
    + `${(s.web || {}).auth_locked || 0} zablokowane logowania po 5 błędach.` }),
  'sys.logRawIdf': (f, s) => ({ text: `${(s.diag || {}).log_idf_raw || 0} komunikatów ESP-IDF zapisano jako surowy `
    + 'wzorzec – zadanie miało za mało wolnego stosu. Zachowaj dziennik i zgłoś problem.' }),
  'sys.noAdminPassword': () => ({ text: 'Zmiany ustawień nie są chronione. Ustaw hasło administratora.' }),
  'sys.settingsNoMemory': () => ({ text: 'openClu nie dostał pamięci na model ustawień i działa na ustawieniach '
    + 'domyślnych. Zachowaj dziennik i uruchom openClu ponownie.' }),
  'sys.listenerMissing': (f) => ({ text: `Moduł ${f.source} nie przyjmuje zmian ustawień w czasie pracy – `
    + 'zmiana zadziała po restarcie openClu.', action: serviceAction() }),
  'sys.timeInvalid': () => ({ text: 'Ani zegar RTC, ani serwer czasu nie dały ważnego czasu. Sprawdź serwer czasu '
    + 'w projekcie Object Managera (cecha NTPServer CLU) i dostęp openClu do internetu.' }),
  'storage.unmounted': (f) => ({ text: 'Partycja plików nie zamontowała się: brak skryptów CLU, plików wtyczek '
    + 'i wartości Storage; zostają tylko pliki generowane. '
    + (STORAGE_FAULT_TEXT[f.source] || STORAGE_FAULT_TEXT.other) }),
  'storage.fdExhausted': (f, s) => ({ text: `Od startu ${(s.device || {}).fs_fd_exhausted || 0} razy nie dało się `
    + 'otworzyć istniejącego pliku, bo wszystkie deskryptory plików były zajęte (nieudanych otwarć łącznie: '
    + ((s.device || {}).fs_open_failures || 0) + '). Tabela deskryptorów jest w dzienniku. '
    + 'Uruchom openClu ponownie.' }),
  'net.noSocket': (f, s) => {
    const sk = (s.net || {}).sockets || {};
    return { text: `Usługa nie dostała gniazda: ${SOCKET_SERVICE_NAMES[f.source] || f.source}.`
      + (sk.max ? ` W użyciu ${sk.used} z ${sk.max} gniazd.` : '') };
  },
  'net.ethNoPhy': () => ({ text: 'Sterownik Ethernet nie uruchomił się: układ PHY nie odpowiada. '
    + 'openClu działa bez sieci przewodowej.' }),
  'net.ethUnstable': () => ({ text: 'Łącze Ethernet zanika z błędami sygnału. Tak dzieje się po wgraniu programu '
    + 'przez USB albo po naciśnięciu przycisku RST; pomaga tylko odłączenie zasilania płyty na kilka sekund.' }),
  'net.ethNoLink': () => ({ text: 'Łącze Ethernet nie ma sygnału. Sprawdź kabel i przełącznik.' }),
  'net.ethNoIp': () => ({ text: 'Kabel podłączony, serwer DHCP nie odpowiada.',
    action: { label: 'Ustawienia', run: () => gotoSettings('g-wifi', 'ip_mode') } }),
  'portal.rejected': (f, s) => ({ text: `Odpowiedź ${portalCause(s.portalHttp)}: sprawdź token i sieci dozwolone `
    + 'w portalu. Następna próba za 5 min.', action: portalAction() }),
  'portal.error': (f, s) => ({ text: `${portalCause(s.portalHttp) || 'Błąd'}. openClu ponawia próby coraz rzadziej `
    + '(do 5 min).', action: portalAction() }),
  'portal.badSlug': () => ({ text: 'Portal przyjmuje tylko małe litery, cyfry i „-” (do 31 znaków), na początku '
    + 'litera lub cyfra.', action: { label: 'Nazwa openClu', run: () => gotoSettings('g-wifi', 'hostname') } }),
  'portal.badAddress': () => ({ text: 'Portal przyjmuje tylko adresy 10.x, 172.16–31.x i 192.168.x – openClu się '
    + 'nie rejestruje.' }),
  'display.dead': () => ({ text: 'Sterownik ekranu albo zadanie interfejsu nie wystartowało. openClu działa bez '
    + 'ekranu – autotest poda szczegóły.', action: selftestAction() }),
  'display.touchDead': () => ({ text: 'Dotyk nie odpowiada. Uruchom autotest, aby poznać szczegóły.',
    action: selftestAction() }),
  'display.uiDead': () => ({ text: 'Zadanie interfejsu ekranu nie działa. Uruchom autotest, aby poznać szczegóły.',
    action: selftestAction() }),
  'display.uiMemoryLow': () => ({ text: 'Pula pamięci interfejsu ekranu jest pełna albo nie udało się jej '
    + 'powiększyć. Kolejny widok ekranu może się nie zbudować; openClu ponawia próbę co 10 s.' }),
  'display.switchLate': (f, s) => {
    const ds = s.display || {};
    const ms = String(Math.round((ds.render_us_max || 0) / 100) / 10).replace('.', ',');
    return { text: `${ds.switch_late || 0} od startu. Najdłuższe rysowanie klatki ${ms} ms, `
      + `największy obszar ${ds.area_px_max || 0} px, pełnych klatek ${ds.full_frames || 0}.` };
  },
  'display.assetsMissing': (f, s) => ({ text: assetsText(s.assets || {}) }),
  'display.skinBgFailed': (f, s) => {
    const b = s.skin_bg || {};
    return { text: 'Skórka ' + f.source + ': ' + (SKIN_BG_ERROR_TEXT[b.error] || b.error || '–') + ' (prób: '
      + (b.attempts || 0) + '). Ekran SmartPanela ma czarne tło. Wybierz skórkę ponownie na stronie „Ekran”; '
      + 'jeśli błąd wraca, wgraj bin/assets.bin przez USB.' };
  },
  'display.spNoMemory': () => ({ text: 'Ekran SmartPanela nie dostał pamięci; pokazuje widok serwisowy. '
    + 'Uruchom openClu ponownie.' }),
  'board.imageMismatch': (f, s) => ({ text: boardCheckText(f, s), action: boardAction() }),
  'board.flashLarger': (f, s) => ({ text: boardCheckText(f, s), action: boardAction() }),
  'board.limitNearFull': (f, s) => ({ text: limitNearFullText(f.source, s.board), action: boardAction() }),
  'board.i2cDead': () => ({ text: 'Magistrala I²C nie odpowiada. Uruchom autotest, aby poznać szczegóły.',
    action: selftestAction() }),
  'board.expanderDead': () => ({ text: 'Ekspander nie odpowiada. Uruchom autotest, aby poznać szczegóły.',
    action: selftestAction() }),
  'board.rtcDead': () => ({ text: 'Zegar RTC nie odpowiada. Uruchom autotest, aby poznać szczegóły.',
    action: selftestAction() }),
  'board.rtcInvalid': () => ({ text: 'Układ działa, ale nie ma ważnego czasu (pierwsze uruchomienie, brak baterii '
    + 'albo czas odrzucony), choć czas z sieci jest ważny. Czeka na synchronizację NTP lub SetDateTime.' }),
  'board.oledDead': () => ({ text: 'Wyświetlacz OLED nie odpowiada. Uruchom autotest, aby poznać szczegóły.',
    action: selftestAction() }),
  'board.oledNoMemory': () => ({ text: 'Ekran serwisowy OLED nie dostał pamięci i jest wyłączony. '
    + 'Uruchom openClu ponownie.' }),
};

// Action of the startupPortal settings.
function portalAction() {
  return { label: 'Ustawienia portalu', run: () => gotoSettings('g-portal', 'portal_url') };
}

// Action that opens the board tab.
function boardAction() {
  return { label: 'Płytka', run: () => selectTab('board') };
}

// Text of a board boot check fault: the board page's text of the check named by the fault source (board.checks[].id),
// '' when the status has no such check.
function boardCheckText(f, s) {
  const b = s.board || {};
  const c = (b.checks || []).find(x => x.id === f.source);
  const item = c ? checkItem(c, b) : null;
  return item ? item.text : '';
}

// Text of a nearly full board limit `key`: "Obiekty: 90 z 100 na tej płytce.", '' when the board does not list it.
function limitNearFullText(key, b) {
  const row = limitRows(b).find(([k]) => k === key);
  if (!row) return '';
  const [, name, bytes, lim] = row;
  return `${name}: ${limitAmount(lim.used, bytes)} z ${limitAmount(lim.max, bytes)} na tej płytce.`;
}

// Most UTF-8 bytes of a fault source (firmware faults::kSourceBytes - 1).
const FAULT_SOURCE_BYTES = 23;

// `text` as a fault source of the firmware: cut to FAULT_SOURCE_BYTES UTF-8 bytes, never inside a character (for
// matching a source with a status entry).
function faultSource(text) {
  let out = '';
  let bytes = 0;
  for (const ch of String(text || '')) {
    const n = new TextEncoder().encode(ch).length;
    if (bytes + n > FAULT_SOURCE_BYTES) break;
    out += ch;
    bytes += n;
  }
  return out;
}

// The attention item of fault `f` of the status `s` (see faultItems): catalogue title, level, list area, explanation
// with the source and since when, and the action and choices of the explanation.
function faultItem(f, s) {
  const uptime = (s.device || {}).uptime_s;
  const area = String(f.code).split('.')[0];
  const cat = (faultCatalog || {})[f.code];
  const detail = faultDetail(f, s);
  const age = uptime !== undefined ? fmtDuration(uptime - f.since) : '';
  const tail = `Źródło: ${f.source}` + (age && age !== '–' ? `, od ${age}` : '') + '.';
  const item = { level: FAULT_LEVEL[f.severity] || 'warn', title: cat ? cat.text : f.code,
    area: FAULT_PAGE_AREA[area] || 'panel', text: (detail.text ? detail.text + ' ' : '') + tail };
  if (detail.action) item.action = detail.action;
  if (detail.choices) item.choices = detail.choices;
  return item;
}

// Explanation of fault `f` from FAULT_DETAIL with the whole status `s`; {} when the code has none or its explanation
// throws (a status without the section the explanation reads), so one fault never stops the list or the poll (R-16).
function faultDetail(f, s) {
  const fn = FAULT_DETAIL[f.code];
  if (!fn) return {};
  try {
    return fn(f, s) || {};
  } catch {
    // The item still shows its title, source and age; the missing section is a firmware/page mismatch, not a fault.
    return {};
  }
}

// Attention items of every fault in /api/status faults[] (catalogue order; since 1.22.0 the firmware evaluates every
// area): title = catalogue text,
// level from the catalogue severity, area from FAULT_PAGE_AREA, text = the explanation of FAULT_DETAIL, the source and
// since when, with its action and choices; the instances the board limits left out (faults_more) add "+n" to the last
// item of their code.  [] without faults[].
function faultItems(s) {
  const out = [];
  const byCode = {};
  for (const f of s.faults || []) {
    const item = faultItem(f, s);
    out.push(item);
    byCode[f.code] = item;
  }
  for (const m of s.faults_more || []) {
    const item = byCode[m.code];
    if (item && m.count > 0) item.text += ` +${m.count}`;
  }
  return out;
}

// Information items of the device state that are not faults (table-driven, Z-579); `s` is the whole status.
const OPENCLU_STATE_RULES = [
  {
    on: (s) => (s.device || {}).ota_pending,
    item: () => ({ level: 'warn', title: 'Nowy firmware czeka na potwierdzenie',
      text: 'Nie wyłączaj i nie restartuj openClu przez około minutę.' }),
  },
  {
    on: (s) => s.web && s.web.auth_refused > 0,
    item: (s) => ({ level: 'info', title: 'Odrzucone zmiany bez logowania',
      text: `${s.web.auth_refused} od startu (brak lub złe hasło albo zapytanie z innej strony).` }),
  },
  // Notifier warnings (/api/status notifyWarnings, only in an image with the notifier): an attention item with a
  // link to "Powiadomienia", not a fault (the reasons are on that page).
  {
    on: (s) => s.notifyWarnings > 0,
    item: (s) => ({ level: 'warn', title: 'Powiadomienia o usterkach mogą nie dochodzić',
      text: `${s.notifyWarnings} ${plural(s.notifyWarnings, 'ostrzeżenie', 'ostrzeżenia', 'ostrzeżeń')} na stronie `
        + 'Powiadomienia.',
      action: { label: 'Otwórz Powiadomienia', run: () => selectTab('notify') } }),
  },
  // Wrong admin passwords without a locked login (Z-872, Z-915); a locked login is the fault sys.loginLocked.
  {
    on: (s) => s.web && s.web.auth_failed > 0 && !(s.web.auth_locked > 0),
    item: (s) => ({ level: 'info', title: 'Błędne hasła administratora',
      text: `${s.web.auth_failed} błędnych prób logowania od startu.` }),
  },
];

// Network items of the attention list that are not faults.
const OPENCLU_NET_RULES = [
  {
    on: (s, net) => net.mode === 'ap' && net.uplink !== 'eth',
    item: () => ({ level: 'warn', title: 'openClu nie jest w sieci Wi-Fi',
      text: 'Działa jako punkt dostępowy do konfiguracji.',
      action: { label: 'Wybierz sieć', run: () => gotoSettings('g-wifi', 'wifi_ssid') } }),
  },
];

// Figures of an internal memory shortage against the board thresholds ('' without them: older firmware).
function heapLowText(mem) {
  if (mem.internal_free_limit === undefined) return '';
  return `Wolne ${fmtBytes(mem.internal_free)} (próg ${fmtBytes(mem.internal_free_limit)}), największy blok `
    + `${fmtBytes(mem.internal_largest)} (próg ${fmtBytes(mem.internal_largest_limit)}). `;
}

// Copies of the items of `list` with `area` set.
function inArea(list, area) {
  return list.map(item => ({ ...item, area }));
}

// Builds the attention list (area, level, Polish title and text, optional action) from a status.
// Areas: "panel" (device, network, hardware), "clu", "tfbus" and "plugins"; "clu" and "plugins" only from an image
// with the CLU emulation (a tfbus image has no "clu" section).  Every fault comes only from faults[], each in the
// area of its code; the other items are information and non-faults.
function attentionItems(s) {
  const net = s.net || {};
  const faults = faultItems(s);
  const out = [];
  addRules(out, OPENCLU_STATE_RULES, s);
  out.push(...netIssues(net), ...portalIssues(s));
  addRules(out, OPENCLU_NET_RULES, s, net);
  out.push(...assetsIssues(s.assets), ...skinBgIssues(s.skin_bg));
  for (const item of out) item.area = 'panel';
  out.unshift(...faults);
  if (!s.clu) return out;
  const grenton = s.clu;
  return out.concat(
    inArea(boardResourceIssues(s.board_resources), 'plugins'),
    inArea(cluInfoItems(grenton), 'clu'),
    inArea(rs485InfoItems(s.rs485), 'plugins'));
}

// ---------------------------------------------------------------- TF-Bus module

// Explanations of the TF-Bus faults (fault model, 1.22.0): the texts of the former anomaly items (the anomaly names
// stay in /api/status tfbus.anomalies for the module card), the title comes from the catalogue.
Object.assign(FAULT_DETAIL, {
  'tfbus.notStarted': () => ({
    text: 'openClu nie obsługuje magistrali. Przyczyna w /health/ready i w dzienniku (tfbus).' }),
  'tfbus.uartFailed': () => ({ text: 'openClu nie odbiera magistrali. Szczegóły w dzienniku (tfbus).' }),
  'tfbus.guardTripped': () => ({
    text: 'Nadawanie trwało za długo: linia DE jest trzymana w stanie niskim i openClu nic nie wysyła. '
      + 'Odblokuj nadawanie w karcie Moduł TF-Bus albo uruchom openClu ponownie.' }),
  'tfbus.noMemory': () => ({
    text: 'Model modułu nie dostał pamięci, więc UART nie wystartował i openClu nie odbiera magistrali. '
      + 'Uruchom openClu ponownie.' }),
  'tfbus.noClu': () => ({ text: 'openClu ma adres, ale CLU nie odpytało go od ponad 5 s.' }),
  'tfbus.addressLost': () => ({ text: 'Adres nadany przez CLU został utracony co najmniej raz.' }),
  'tfbus.xorRising': () => ({ text: 'W ciągu ostatniej minuty przyszły ramki z błędną sumą XOR.' }),
  'tfbus.latencyHigh': () => ({ text: 'Odpowiedź zaczęła się 15 ms lub później po zapytaniu.' }),
  'tfbus.repliesLate': () => ({
    text: 'W ciągu ostatniej minuty odpowiedź nie zmieściła się w oknie 15 ms i nie została wysłana; '
      + 'CLU widzi moduł jako odłączony.' }),
  'tfbus.staleRequests': () => ({
    text: 'W ciągu ostatniej minuty openClu pominął zapytania, za którymi czekały już kolejne bajty; '
      + 'CLU je powtarza.' }),
  'tfbus.lineErrors': () => ({
    text: 'W ciągu ostatniej minuty wystąpiły błędy ramki, parzystości lub przerwy na linii. '
      + 'Sprawdź okablowanie i prędkość.' }),
  'tfbus.fifoOverflows': () => ({
    text: 'W ciągu ostatniej minuty bufor odbioru UART się przepełnił i część bajtów przepadła.' }),
  'tfbus.configMissing': () => ({
    text: 'Czas oczekiwania na konfigurację minął; openClu działa na kopii zapisanej wcześniej '
      + '(może być pusta). Wyślij konfigurację z Object Managera.' }),
  'tfbus.copyWriteFailed': () => ({
    text: 'Ostatni zapis kopii (NVS) się nie udał; bez CLU openClu użyje poprzedniej kopii. '
      + 'Szczegóły w dzienniku (tfbus).' }),
  'tfbus.inputDropped': () => ({
    text: 'Kolejka dotknięć do modelu modułu była pełna; co najmniej jedno naciśnięcie '
      + 'nie dotarło do modułu.' }),
  'tfbus.screenNoSnapshot': () => ({
    text: 'Model modułu nie podał obrazu ekranu w czasie startu; ekran pokazuje widok serwisowy. '
      + 'Szczegóły w dzienniku (tfbus).' }),
  'tfbus.uartErrors': () => ({
    text: 'UART nie przyjął całej ramki odpowiedzi albo nie wyczyścił własnego echa. '
      + 'Szczegóły w dzienniku (tfbus).' }),
  'tfbus.statusNoMemory': () => ({
    text: 'Moduł działa, ale jego stan nie dostał pamięci – karta Moduł TF-Bus nie pokazuje danych. '
      + 'Uruchom openClu ponownie.' }),
});

// Explanations of the GATE MODBUS faults (fault model, 1.22.0): the texts of the former gate items; the GATE ALARM
// entries are added by gate_alarm.js.
Object.assign(FAULT_DETAIL, {
  // The first RS485 bus missing or not started (the panel keeps it enabled, Z-551: the GATE ModbusRTU objects have no
  // line to use).
  'gate.modbusNoRs485': (f, s) => ({
    text: (s.rs485 || [])[0] ? 'Magistrala RS485 rs485-1 nie wystartowała – sprawdź jej piny.'
      : 'Płytka nie ma magistrali RS485 rs485-1 – dodaj ją na stronie „Płytka”.',
    action: { label: 'Płytka', run: () => selectTab('board') } }),
  'gate.modbusServerNoMemory': () => ({
    text: 'Brak pamięci na mapę rejestrów obiektów ModbusServer – klienci Modbus TCP nie dostają odpowiedzi. '
      + 'Zmniejsz liczbę obiektów w projekcie albo uruchom openClu ponownie.' }),
  'gate.floatEmergency': (f) => ({
    text: `Obiekt Modbus ${f.source} ma typ danych float z szerokością 16 albo 48 bitów, a float wymaga `
      + '32 albo 64 bitów. Popraw DataWidth w Object Managerze i wyślij projekt ponownie.' }),
});

// Polish names of the TF-Bus link modes (tfbus.mode).
var TFBUS_MODES = {
  listen: 'nasłuch (bez nadawania)', unaddressed: 'bez adresu', addressed: 'z adresem',
  no_clu: 'brak CLU (NO CLU)',
};

// Object Manager names of the TF-Bus module types (tfbus.type, the tfbus_module setting).
var TFBUS_TYPES = { smartpanel: 'SMART_PANEL_FM_4', io_din8: 'IO_MODULE_DIN_8', din_mini: 'DIGITAL_INPUT_MINI_FM' };

// Polish state of the TF-Bus UART (tfbus.uart).
var TFBUS_UART = { up: 'działa', starting: 'uruchamia się', no_memory: 'wyłączony (brak pamięci)',
  not_started: 'nie wystartował' };

// The SmartPanel rows of the pane: shown only when the summary has the SmartPanel fields (config_received, page).
function renderTfbusSmartPanel(t, pane) {
  const sp = t.config_received !== undefined;
  $$('.tf-sp', pane).forEach(el => { el.hidden = !sp; });
  if (!sp) return;
  setText('tf-cfg', t.config_received ? 'otrzymana' : 'brak');
  setText('tf-page', t.page ? String(t.page) : 'żadna');
}

// The counter rows of the pane: frames, XOR errors, broadcast replies, stale requests, longest reply, longest loop
// pass of the tfbus task.
function renderTfbusCounters(t) {
  setText('tf-frames', t.frames !== undefined ? nf(t.frames) : '–');
  setText('tf-xor', t.xor_errors !== undefined ? nf(t.xor_errors) : '–');
  // FORCEASK answers of every module collide by design (spec L15): a count, not an error.
  setText('tf-bcast', t.broadcast_replies !== undefined ? nf(t.broadcast_replies) : '–');
  // A request already followed by more bus bytes is dropped unanswered (A-119, Z-837); never in normal use.
  setText('tf-stale', t.stale_requests !== undefined ? nf(t.stale_requests) : '–');
  setText('tf-lat', t.latency_max_us ? nf(t.latency_max_us) + ' µs' : '–');
  setText('tf-loop', t.loop_busy_max_us ? nf(t.loop_busy_max_us) + ' µs' : '–');
}

// Draws the "Moduł TF-Bus" pane from /api/status tfbus; the reset button only while the guard is tripped.
function renderTfbus(t) {
  const pane = document.getElementById('tfbus-diag');
  if (!pane || !t) return;
  const uartOk = t.uart === 'up';
  $('#tf-chips').replaceChildren(
    stateChip(uartOk ? 'ok' : 'bad', 'UART', TFBUS_UART[t.uart] || 'nie działa'),
    stateChip(t.guard_tripped ? 'bad' : 'ok', 'Zabezpieczenie nadawania',
      t.guard_tripped ? 'zadziałało' : 'w porządku'));
  setText('tf-type', TFBUS_TYPES[t.type] || t.type || '–');
  setText('tf-sn', t.sn !== undefined ? String(t.sn) : '–');
  setText('tf-mode', TFBUS_MODES[t.mode] || t.mode || '–');
  setText('tf-addr', t.address === null || t.address === undefined ? 'brak' : String(t.address));
  setText('tf-clu', t.clu_seen_ms === null || t.clu_seen_ms === undefined ? 'nigdy'
    : fmtDuration(Math.round(t.clu_seen_ms / 1000)) + ' temu');
  renderTfbusCounters(t);
  renderTfbusSmartPanel(t, pane);
  $('#tf-reset-guard').hidden = !t.guard_tripped;
}

// POST /api/tfbus/reset_guard (login); the next status shows the result.
async function resetTfbusGuard() {
  try {
    await api('/api/tfbus/reset_guard', { method: 'POST' });
    toast('Nadawanie TF-Bus odblokowane.');
  } catch (e) {
    toast('Nie odblokowano: ' + e.message, 'err', 7000);
  }
}

// Polish names of the services in net.sockets.services (lwIP socket budget).
var SOCKET_SERVICE_NAMES = {
  http: 'serwer WWW', clu_udp: 'CLU UDP 1234', tftp: 'TFTP 69', telnet_log: 'telnet 23 (dziennik)',
  telnet_shell: 'telnet 24 (konsola)', mqtt: 'MQTT', clu_tcp: 'CLU TCP 2001', modbus_tcp: 'Modbus TCP'
};

// Whether the firmware has the startupPortal registration: only a build with PLATFORM_STARTUP_PORTAL sends the portal
// keys of /api/status (portalState ...); a public image has none (G6, Z-932).
function hasPortal(s) {
  return !!s && 'portalState' in s;
}

// Shows or hides every portal part of the page ([data-portal]: the network-pane row, the settings link and the
// settings group); they start hidden, so a build without the registration never shows a broken group.
function showPortal(on) {
  $$('[data-portal]').forEach(el => { el.hidden = !on; });
}

// Polish words of the startupPortal registration states (portalState of /api/status; the same words as
// lib/ui/status_text portal_state() on the screen).
var PORTAL_STATES = {
  disabled: 'wyłączony', waiting: 'czeka na sieć', bad_slug: 'zła nazwa openClu', bad_address: 'adres spoza LAN',
  searching: 'szukam portalu', not_found: 'nie znaleziono', registered: 'zarejestrowany', rejected: 'odrzucony',
  error: 'błąd połączenia', unknown: '–',
};
// Polish causes of the transport results of portalHttp (values below 1, net::kPortal* in src/net/net.h).
var PORTAL_TRANSPORT = {
  '-1': 'brak wolnego gniazda sieciowego', '-2': 'brak pamięci', '-3': 'nie znaleziono adresu portalu',
  '-4': 'brak połączenia', '-5': 'przekroczony czas odpowiedzi', '-6': 'nieczytelna odpowiedź',
  '-7': 'zgłoszenie nie zmieściło się w buforze',
};

// Cause of the last registration result: "HTTP <code>" for an answer, the Polish transport cause otherwise.
function portalCause(code) {
  if (code > 0) return `HTTP ${code}`;
  return PORTAL_TRANSPORT[String(code)] || '';
}

// The Portal row of the network pane: the state word, with the tile name when registered and the cause after a
// failure.
function portalText(s) {
  const word = PORTAL_STATES[s.portalState] || s.portalState || '–';
  if (s.portalState === 'registered' && s.portalHostname) return `${word} (${s.portalHostname})`;
  if (s.portalState === 'rejected' || s.portalState === 'error') {
    const cause = portalCause(s.portalHttp);
    return cause ? `${word} (${cause})` : word;
  }
  return word;
}

// Information item of the startupPortal registration that is not a fault: a portal not found; the refused or
// failed registrations are faults (portal.*, faults[]).
function portalIssues(s) {
  if (s.portalState !== 'not_found') return [];
  return [{ level: 'info', title: 'Nie znaleziono portalu',
    text: 'Ani stała nazwa portalu, ani mDNS nie wskazały startupPortal. '
      + 'Wpisz adres portalu albo wyłącz rejestrację.',
    action: portalAction() }];
}

// Network item of the attention list that is not a fault: the service mode (an operator choice); the Ethernet and
// socket faults come from faults[] (net.*).
function netIssues(net) {
  return net.service_mode ? [{ level: 'warn', title: 'Tryb serwisowy', text: SERVICE_TEXT }] : [];
}

var LEVEL_ORDER = { err: 0, warn: 1, info: 2 };
var LEVEL_WORDS = { err: 'Usterka', warn: 'Ostrzeżenie', info: 'Informacja' };
var AREA_NAMES = [['panel', 'openClu'], ['tfbus', 'Moduł TF-Bus'], ['clu', 'CLU'], ['plugins', 'Źródła']];

// Draws the attention list in groups by area: a group with a fault comes first, inside a group faults
// before warnings before information.  An item may offer `choices` (quiet buttons under its text, e.g. the fields
// of an MQTT message) besides its `action`.  Rebuilt only when its content changed (keeps button focus).
function renderAttention(items) {
  const key = JSON.stringify(items.map(i => [i.area, i.level, i.title, i.text,
    (i.choices || []).map(c => c.label)]));
  if (key === attentionKey) return;
  attentionKey = key;
  const byLevel = (a, b) => LEVEL_ORDER[a.level] - LEVEL_ORDER[b.level];
  const groups = AREA_NAMES.map(([area, name]) => ({ name, items: items.filter(i => i.area === area).sort(byLevel) }))
    .filter(g => g.items.length)
    .sort((a, b) => byLevel(a.items[0], b.items[0]));
  const row = i => h('li', { class: i.level },
    h('span', { class: 'led ' + (i.level === 'info' ? 'off' : i.level), 'aria-hidden': 'true' }),
    h('div', { class: 'att-text' },
      h('b', {}, h('span', { class: 'sr-only', text: LEVEL_WORDS[i.level] + ': ' }), i.title),
      h('span', { text: i.text }),
      i.choices && i.choices.length ? h('span', { class: 'att-choices' }, i.choices.map(c =>
        h('button', { type: 'button', class: 'quiet mono', onclick: c.run, text: c.label,
          'aria-label': c.title }))) : null),
    i.action ? h('button', { type: 'button', onclick: i.action.run, text: i.action.label }) : null);
  const box = $('#attention');
  box.replaceChildren(...groups.map(g => {
    const levels = g.items.map(i => i.level);
    const count = countText(levels.filter(l => l === 'err').length, levels.filter(l => l === 'warn').length);
    return h('section', { class: 'att-group' },
      h('h2', { class: 'legend' }, g.name, count ? h('span', { text: ' · ' + count }) : null),
      h('ul', { class: 'attention' }, g.items.map(row)));
  }));
  box.hidden = items.length === 0;
  $('#ov').classList.toggle('has-att', items.length > 0);
}

// Polish texts of a plugin or board file load state that lost the file (docs/api.md).
var CONFIG_FAIL_TEXT = {
  invalid: 'plik jest błędny',
  other_board: 'plik pochodzi z innej płytki',
  read_error: 'nie udało się odczytać pliku',
  no_files: 'pamięć plików niedostępna',
};
// Polish texts of a binding irregularity (GET /api/status -> plugins.binding_issues[].issue).
var BINDING_ISSUE_TEXT = {
  unknown_channel: 'kanał nie istnieje',
  channel_disabled: 'kanał wyłączony albo niedostępny',
  kind_mismatch: 'niezgodny rodzaj kanału i portu',
  range_mismatch: 'zakres wejścia analogowego nie pasuje do portu',
  unknown_plugin: 'nieznana wtyczka',
  bad_target: 'błędny zapis podpięcia',
};
// Polish texts of a plugin file that is not used.
var PLUGIN_FILE_TEXT = {
  unknown_type: 'nieznany typ wtyczki',
  other_board: 'plik z innej płytki',
  bad_schema: 'nieobsługiwana wersja pliku',
  not_json: 'to nie jest JSON',
  invalid: 'błędny plik',
};

// Texts of the assets partition states other than "ok" (/api/status assets.state, D-47).
const ASSETS_STATE_TEXT = {
  no_partition: 'Tablica partycji nie ma partycji assets – wgraj komplet przez USB (bin/FLASH_USB.txt).',
  map_failed: 'Nie udało się odwzorować partycji assets.',
  invalid: 'Partycja assets nie zawiera poprawnego obrazu – wgraj bin/assets.bin ' +
    'na stronie „Serwis” › „Aktualizacja firmware” albo przez USB.',
  damaged: 'Część danych na partycji assets jest uszkodzona i nie jest używana – wgraj bin/assets.bin ponownie.',
  incomplete: 'Brak czcionki albo czcionka z innej wersji firmware – wgraj bin/assets.bin z tej samej kompilacji.',
  updating: 'Trwa wgrywanie bin/assets.bin – do jego końca ekran SmartPanela ma zwykłą czcionkę ' +
    'i jednolite tło.',
};

// Text of an assets partition state other than "ok" (fault display.assetsMissing and the upload in progress): the
// state text, the image error, the version and the first bad entry, the fonts and skins found.
function assetsText(a) {
  let text = ASSETS_STATE_TEXT[a.state] || ('Stan: ' + a.state + '.');
  if (a.state === 'invalid') {
    text += ' Błąd obrazu: ' + a.error + (a.error === 'bad_version'
      ? ' (wersja ' + a.version + ', firmware oczekuje ' + a.version_expected + ')' : '') + '.';
  }
  if (a.first_bad) text += ' Pierwszy błędny wpis: ' + a.first_bad + '.';
  return text + ' Czcionki OLED w wysokiej rozdzielczości: ' + a.fonts + ' z 3, skórki: ' + a.skins +
    '. openClu działa, ekran SmartPanela ma zwykłą czcionkę i jednolite tło.';
}

// Dashboard entry of the assets upload in progress (not a fault, op. 2026-11-25 D6); the other states other than
// "ok" are the fault display.assetsMissing (faults[]).
function assetsIssues(a) {
  if (!a || a.state !== 'updating') return [];
  return [{ level: 'warn', title: 'Brak czcionek i skórek SmartPanela', text: assetsText(a), area: 'panel' }];
}

// Causes of a failed SmartPanel skin background load (/api/status skin_bg.error, Z-201).
const SKIN_BG_ERROR_TEXT = {
  no_memory: 'brak pamięci PSRAM na tło',
  read_failed: 'odczyt obrazu z partycji assets nie zgadza się z sumą kontrolną',
  decode_failed: 'dekoder JPEG odrzucił obraz',
};

// Dashboard note of the skin background while the loader retries (Z-201); a loader that gave up is the fault
// display.skinBgFailed (faults[]).
function skinBgIssues(b) {
  if (!b || !b.skin || b.ready || b.error === 'none' || b.failed) return [];
  const cause = SKIN_BG_ERROR_TEXT[b.error] || b.error;
  return [{ level: 'info', title: 'Ponowne wczytywanie tła skórki', area: 'panel',
    text: 'Skórka ' + b.skin + ': ' + cause + ' (próba ' + b.attempts + '). openClu spróbuje ponownie.' }];
}

// Text of a voltage channel bound to an AnalogIN of another range, e.g. GPIO34 (0-5 V) on AIN1 of an ANALOG_DIN
// (0-10 V) with the advice to use AIN5 or AIN6 (ranges and the fitting inputs from the firmware).
function rangeText(b) {
  const pin = (b.target || '').replace(/^esp32\/gpio/, 'GPIO');
  const advice = ainAdvice(b.fit);
  return `${pin} (0–${fmtVolts(b.channel_range)} V) jest podpięte do ${ainName(b.port)} modułu ANALOG_DIN ` +
    `(0–${b.port_range} V). ` + (advice ? `Podepnij do ${advice}.` : 'Zmień pełną skalę kanału.');
}

// Polish texts of an expander state that is a fault (GET /api/status -> plugins.expanders[].state).
const EXPANDER_STATE_TEXT = {
  pin_conflict: 'pin INT zajęty przez inną wtyczkę – ekspander nie działa',
  addr_conflict: 'adres zajęty na swojej magistrali – ekspander nie działa',
  off: 'magistrala ekspandera jest wyłączona albo nie wystartowała – ekspander nie działa',
};

// Text of an expander that does not answer, from the facts of the last plugin state the page read (board.js
// expanderFacts): „pcf1 (PCF8574, 0x21, magistrala i2c1) nie odpowiada – …”, a board device „Przekaźniki
// K1–K8
// (PCF8574 0x24) nie odpowiadają.”; without facts the name only.
function noAckText(e) {
  const f = expanderFacts[e.id];
  if (!f) return `${e.name || e.id} nie odpowiada – sprawdź adres i przewody.`;
  if (e.builtin) {
    const out = (f.channels || []).some(c => c.kind === 'dout');
    const what = `${out ? 'Przekaźniki' : 'Wejścia'} ${expRange(f)}`;
    return `${what} (${expChipName(f)} ${i2cHex(f.addr)}) nie odpowiadają.`;
  }
  return `${e.id} (${expChipName(f)}, ${i2cHex(f.addr)}, magistrala ${f.bus === 'board' ? 'płytki' : f.bus}) ` +
    'nie odpowiada – sprawdź adres i przewody.';
}

// True while the page asks /api/plugins/state for the facts of a faulty expander (once per page load).
var expFactsAsked = false;

// Expander `id` of /api/status plugins.expanders ({id} when missing); asks once for the facts of a silent one.
function expanderOf(s, id, silent) {
  const e = ((s.plugins || {}).expanders || []).find(x => x.id === id) || { id };
  if (silent && !expanderFacts[e.id] && !expFactsAsked) {
    expFactsAsked = true;
    api('/api/plugins/state').then(r => noteExpanderFacts(r.expanders)).catch(() => {});
  }
  return e;
}

// Binding issue of /api/status plugins.binding_issues whose "<sn>:<port>" is the fault source, or null.
function bindingOf(s, source) {
  return ((s.plugins || {}).binding_issues || []).find(b => `${b.sn}:${b.port}` === source) || null;
}

// RS485 bus of /api/status rs485[] whose id is the fault source ({} when missing).
function rs485Of(s, id) {
  return (s.rs485 || []).find(b => b.id === id) || {};
}

// Polish texts of an RS485 bus that does not work (rs485[].state) and of its last error (rs485[].last_error).
const RS485_STATE = { driver_error: 'Sterownik UART nie wystartował.', pin_conflict: 'pin w konflikcie' };
const RS485_ERROR = {
  timeout: 'brak odpowiedzi', crc: 'błąd CRC', frame: 'błędna ramka', exception: 'wyjątek Modbus',
};
// An error younger than this (s) is the fault rs485.txErrors; older ones stay as information (firmware
// cfg::kRs485RecentS).
const RS485_RECENT_S = 600;

// Age text of a number of seconds for the RS485 items ("40 s", "2 min", "3 h").
function rs485Age(s) {
  if (s < 60) return `${s} s`;
  return s < 3600 ? `${Math.floor(s / 60)} min` : `${Math.floor(s / 3600)} h`;
}

// Transmission counters of a bus since start with its last error, device and age.
function rs485ErrorText(b) {
  return `Od startu: ${b.timeouts} bez odpowiedzi, ${b.crc_errors} błędów CRC, ` +
    `${b.frame_errors} błędnych ramek, ${b.exceptions} wyjątków Modbus. ` +
    `Ostatni: ${RS485_ERROR[b.last_error] || b.last_error} ` +
    `(urządzenie ${b.last_device}, ${b.last_error_age_s} s temu).`;
}

// Information items of the RS485 buses (area "plugins"): transmission errors older than RS485_RECENT_S (the recent
// ones are the fault rs485.txErrors).
function rs485InfoItems(list) {
  const plug = { label: 'Źródła', run: () => selectTab('plugins') };
  return (list || []).filter(b => b.last_error && b.last_error !== 'none' && b.last_error_age_s >= RS485_RECENT_S)
    .map(b => ({ level: 'info', title: `RS485 ${b.id}: błędy transmisji`, text: rs485ErrorText(b), action: plug }));
}

// Actions of the plugin fault items.
function sourcesAction() {
  return { label: 'Źródła', run: () => selectTab('plugins') };
}
function boardTabAction() {
  return { label: 'Płytka', run: () => selectTab('board') };
}
function modulesAction() {
  return { label: 'Moduły', run: () => selectTab('modules') };
}
function modbusAction() {
  return { label: 'Pokaż kanały Modbus', run: () => openPluginPane('mb-view') };
}

// Polish texts of a Modbus channel file that is not used (modbus.config).
const MODBUS_CONFIG_FAIL = { invalid: 'Plik kanałów jest błędny.',
  other_board: 'Plik kanałów pochodzi z innej płytki.',
  read_error: 'Nie udało się odczytać pliku kanałów.', no_files: 'Pamięć plików niedostępna.' };

// Explanations of the plugin, RS485 and Modbus faults (fault model part 2, 1.22.0): the texts and counts of the
// former page items (the pin conflict names its plugins with claimText of board.js); the MQTT and 1-Wire entries are
// added by mqtt.js and onewire.js.
Object.assign(FAULT_DETAIL, {
  'plugin.esp32Config': (f, s) => {
    const why = CONFIG_FAIL_TEXT[(s.plugins || {}).config];
    return { text: why ? `Konfiguracja /plugins/esp32.json: ${why}. Kanały są wyłączone.` : '',
      action: sourcesAction() };
  },
  'plugin.fileRejected': (f, s) => {
    const file = ((s.plugins || {}).files || []).find(x => x.id === f.source);
    return { text: file ? `Plik /plugins/${file.id}.json: ${PLUGIN_FILE_TEXT[file.issue] || file.issue}. `
      + 'Plik zostaje na dysku.' : '', action: sourcesAction() };
  },
  'plugin.boardDefaults': (f, s) => ({
    text: `Konfiguracja płytki: ${CONFIG_FAIL_TEXT[(s.plugins || {}).board_config] || ''}. `
      + 'Działają tryby domyślne.',
    action: sourcesAction() }),
  'plugin.channelUnavailable': (f, s) => ({
    text: 'Funkcja płytki zajmuje pin skonfigurowanego kanału. Takich kanałów: ' +
      (s.plugins || {}).channels_unavailable +
      '. Przełącz funkcję na gpio albo wyłącz kanał na stronie „Źródła”.',
    action: sourcesAction() }),
  'plugin.adcCalFailed': (f, s) => ({
    text: 'Kalibracja ADC nie powiodła się – kanał nie wysyła wartości. Kanałów napięciowych bez odczytu: ' +
      (s.plugins || {}).adc_errors + '.', action: sourcesAction() }),
  'plugin.bindingInvalid': (f, s) => {
    const b = bindingOf(s, f.source);
    return { text: b ? `Moduł ${b.sn}, ${b.port} → ${b.target}: ${BINDING_ISSUE_TEXT[b.issue] || b.issue}.` : '',
      action: modulesAction() };
  },
  'plugin.rangeMismatch': (f, s) => {
    const b = bindingOf(s, f.source);
    return { text: b ? rangeText(b) : '', action: modulesAction() };
  },
  'plugin.samplerLate': (f, s) => {
    const p = (s.plugins || {}).sampler || {};
    return { text: 'Przerwa między odczytami wejść pinów przekroczyła ' + ((p.tolerance_ms || 0) + p.period_ms) +
      ' ms ' + p.missed + ' razy: zadanie cluplug nie nadążyło (ostatnio ' + p.last_late_ms + ' ms po terminie). ' +
      'Sprawdź obciążenie rdzenia 0.' };
  },
  'plugin.pinConflict': (f, s) => {
    const c = ((s.board_resources || {}).conflicts || []).find(x => `GPIO${x.gpio}` === f.source);
    const who = c ? (c.owners || []).map(claimText).join(', ') : '';
    return { text: c ? `${f.source} chcą: ${who}. Żadne z nich nie działa.` : '', action: boardTabAction() };
  },
  'plugin.expanderNoMemory': () => ({
    text: 'Zabrakło pamięci na stan ekspanderów PCF857x – część z nich nie działa i nie jest widoczna. ' +
      'Uruchom openClu ponownie.', action: boardTabAction() }),
  'plugin.expanderNoAck': (f, s) => ({ text: noAckText(expanderOf(s, f.source, true)), action: boardTabAction() }),
  'plugin.expanderOff': (f, s) => {
    const e = expanderOf(s, f.source, false);
    const text = EXPANDER_STATE_TEXT[e.state];
    return { text: text ? (e.name ? e.name + ': ' : '') + text + '.' : '', action: sourcesAction() };
  },
  'plugin.i2cBusFailed': (f, s) => {
    const b = ((s.plugins || {}).i2c_buses || []).find(x => x.id === f.source) || {};
    // A bus not started because its pins conflict (api i2c_buses[].pin_conflict, Z-874 A4-03).
    const why = b.pin_conflict
      ? 'Piny SDA/SCL są zajęte przez płytkę (funkcja nie w trybie GPIO) albo inną wtyczkę – '
        + 'zmień piny magistrali. '
      : 'Sprawdź piny SDA i SCL magistrali. ';
    return { text: why + 'Ekspandery na niej są wyłączone.', action: sourcesAction() };
  },
  'plugin.esp32NoMemory': () => ({
    text: 'Zabrakło pamięci na stan wtyczki ESP32 – jej kanały nie działają. Uruchom openClu ponownie.' }),
  'plugin.configCopyNoMemory': () => ({
    text: 'Zabrakło pamięci na kopię zapisanej konfiguracji – strona pokazuje ustawienia domyślne, a zapis jest '
      + 'odrzucany. Uruchom openClu ponownie.' }),
  'plugin.taskFailed': (f) => ({
    text: `Zadanie ${f.source} nie wystartowało – wtyczki, które obsługuje, nie działają. `
      + 'Uruchom openClu ponownie.' }),
  'rs485.busDead': (f, s) => ({ text: RS485_STATE[rs485Of(s, f.source).state] || '', action: boardTabAction() }),
  'rs485.slaveMapFailed': () => ({
    text: 'Brak pamięci na mapę rejestrów obiektów ModbusSlaveRTU – master Modbus ich nie odczyta.',
    action: boardTabAction() }),
  'rs485.noReply': (f, s) => {
    const b = rs485Of(s, f.source);
    return { text: `${nf(b.timeouts)} zapytań bez odpowiedzi, ostatnie ${rs485Age(b.last_error_age_s || 0)} temu ` +
      `(urządzenie ${b.last_device}).`, action: boardTabAction() };
  },
  'rs485.txErrors': (f, s) => ({ text: rs485ErrorText(rs485Of(s, f.source)), action: sourcesAction() }),
  'modbus.config': (f, s) => ({ text: MODBUS_CONFIG_FAIL[(s.modbus || {}).config] || '', action: modbusAction() }),
  'modbus.noMemory': () => ({ text: 'Zabrakło pamięci na stan kanałów.' }),
  'modbus.noData': (f, s) => {
    const m = s.modbus || {};
    const names = typeof modbusNoDataNames === 'function' ? modbusNoDataNames() : [];
    return { text: `${m.no_data} z ${m.channels} kanałów nie mają wartości` +
      (names.length ? ': ' + names.join(', ') : '.'), action: modbusAction() };
  },
  'modbus.channelErrors': (f, s) => {
    const m = s.modbus || {};
    return { text: `${m.failing} ${plural(m.failing, 'kanał', 'kanały', 'kanałów')} `
      + `z błędem ostatniego zapytania (od startu ${nf(m.errors)} `
      + `${plural(m.errors, 'błąd', 'błędy', 'błędów')}).`, action: modbusAction() };
  },
  'modbus.bindingInvalid': (f, s) => {
    const n = (s.modbus || {}).binding_issues;
    return { text: `${n} ${plural(n, 'port wskazuje', 'porty wskazują', 'portów wskazuje')} kanał, którego nie ma `
      + 'albo który nie pasuje do portu.', action: modbusAction() };
  },
});

// One state chip: `level` "ok", "warn" or "bad" (fault), a name and its state.
function stateChip(level, name, state) {
  return h('li', { class: level === 'ok' ? '' : level }, name, h('span', { text: state }));
}

// Plural forms of the nouns of the overview state groups (op. 2026-11-21): one, few, many.
var STATE_GROUP_NOUNS = {
  clu: ['element CLU', 'elementy CLU', 'elementów CLU'],
  sources: ['źródło', 'źródła', 'źródeł'],
};

// Plan of an overview state group (op. 2026-11-21): `levels` = the level of every item ("ok", "off", "warn", "bad"),
// `forms` = the three plural forms of the group noun.  Returns { faults, rest, text }: `faults` = the indices of the
// bad items, then of the warn items, each in their order (they stay visible); `rest` = the indices of the other items;
// `text` = the summary line of the rest, e.g. „Wszystkie 15 źródeł działa” or
// „9 elementów CLU działa, wyłączone: 1”; '' when there is no rest.  Pure: only the Polish plural rule of
// plural().
function stateGroupPlan(levels, forms) {
  const idx = [...levels.keys()];
  const faults = idx.filter(i => levels[i] === 'bad').concat(idx.filter(i => levels[i] === 'warn'));
  const rest = idx.filter(i => levels[i] !== 'bad' && levels[i] !== 'warn');
  const ok = rest.filter(i => levels[i] !== 'off').length;
  const off = rest.length - ok;
  let text = '';
  if (ok > 0) {
    const all = !faults.length && !off && ok > 1 ? 'Wszystkie ' : '';
    text = `${all}${ok} ${plural(ok, ...forms)} ${plural(ok, 'działa', 'działają', 'działa')}`;
  }
  if (off > 0) text = text ? `${text}, wyłączone: ${off}` : `Wyłączone: ${off}`;
  return { faults, rest, text };
}

// Level of a chip of stateChip(), read from its class (none = "ok").
function chipLevel(li) {
  return ['bad', 'warn', 'off'].find(c => li.classList.contains(c)) || 'ok';
}

// Draws an overview state group into the list `ul` (op. 2026-11-21): the warn and bad chips stay visible and lead,
// the other chips fold into one summary line; the folded chips stay reachable in a native details right after the
// list (id "<ul id>-more", created once, so its open state survives the redraws of every status answer).
function renderStateGroup(ul, chips, forms) {
  const plan = stateGroupPlan(chips.map(chipLevel), forms);
  const shown = plan.faults.map(i => chips[i]);
  const allOff = plan.rest.length > 0 && plan.rest.every(i => chipLevel(chips[i]) === 'off');
  if (plan.text) shown.push(h('li', { class: allOff ? 'sum off' : 'sum', text: plan.text }));
  ul.replaceChildren(...shown);
  let more = document.getElementById(ul.id + '-more');
  if (!more) {
    more = h('details', { class: 'states-more', id: ul.id + '-more' }, h('summary', { text: 'Pokaż listę' }),
      h('ul', { class: ul.className }));
    ul.after(more);
  }
  more.hidden = !plan.rest.length;
  more.lastElementChild.replaceChildren(...plan.rest.map(i => chips[i]));
}

// Order of an always-open state list (op. 2026-11-26, card „Sprzęt i zadania”): the indices of `levels` with the
// bad items first, then the warn items, then the rest, each in their order.  Pure.
function stateListOrder(levels) {
  const plan = stateGroupPlan(levels, ['', '', '']);
  return plan.faults.concat(plan.rest);
}

// Draws every chip of `chips` into the list `ul`, faults first, without a summary line or a fold (op. 2026-11-26).
function renderStateList(ul, chips) {
  ul.replaceChildren(...stateListOrder(chips.map(chipLevel)).map(i => chips[i]));
}

// State chip of the pin sampling of the cluplug task (Z-752, Z-770): period and sample gaps beyond the tolerance.
function samplerChips(s) {
  if (!s || !s.period_ms) return [];
  return [stateChip(s.missed > 0 ? 'warn' : 'ok', 'Próbkowanie pinów',
    'co ' + s.period_ms + ' ms' + (s.missed > 0 ? ', pominięte: ' + s.missed : ''))];
}

// Draws the „Źródła” section: state chips of the ESP32 plugin, of MQTT (mqtt.js) and of 1-Wire
// (onewire.js); the irregularities themselves are in the attention list.
function renderPlugins(p, g, m, o) {
  const cfgOk = !CONFIG_FAIL_TEXT[p.config];
  renderStateGroup($('#p-chips'), [
    stateChip(cfgOk ? 'ok' : 'bad', 'ESP32', cfgOk ? (p.config === 'ok' ? 'konfiguracja z pliku' : 'bez konfiguracji')
      : 'nie wystartowała'),
    stateChip(p.channels_unavailable ? 'warn' : 'ok', 'Kanały', (p.channels_enabled || 0) + ' w użyciu' +
      (p.channels_unavailable ? ', ' + p.channels_unavailable + ' niedostępne' : '')),
    stateChip('ok', 'Wyjścia', p.lua_ready ? 'za Lua' : 'czekają na Lua'),
    stateChip(p.binding_issue_count ? 'warn' : 'ok', 'Podpięcia',
      p.binding_issue_count ? p.binding_issue_count + ' błędne' : 'poprawne'),
    ...samplerChips(p.sampler),
    stateChip(g.port_input_overflow > 0 ? 'warn' : 'ok', 'Kolejka wejść',
      g.port_input_overflow > 0 ? 'przepełnienia: ' + g.port_input_overflow : 'bez strat'),
    ...(typeof mqttChips === 'function' ? mqttChips(m) : []),
    ...oneWireChips(o),
  ], STATE_GROUP_NOUNS.sources);
}

var GRENTON_PHASE = { off: 'wyłączona', factory: 'fabryczna', project: 'w projekcie' };
var IP_MODE_NAMES = { static: 'Stały', clu: 'CLU (z Object Managera)' };
// Dashboard text of the active address mode: „Grenton” shows whether OM gave an address (docs/api.md ip_mode).
function ipModeText(g) {
  if (g.ip_mode === 'clu') {
    return g.om_ip_addr && g.om_ip_addr !== '0.0.0.0' ? 'CLU – adres z OM' : 'CLU – DHCP';
  }
  return IP_MODE_NAMES[g.ip_mode] || g.ip_mode || '–';
}
// Polish names of net.ip_config_error (docs/api.md): 1 = applying the address failed, 2 = the stored
// address cannot be read.
var IP_CONFIG_ERRORS = {
  1: 'openClu nie zastosował ustawień adresu',
  2: 'zapisany adres jest nieczytelny'
};

// The "clu" section of a status ({} without it).
function cluOf(s) {
  return s.clu || {};
}

// Action that opens the module list.
function modulesAction() {
  return { label: 'Moduły', run: () => selectTab('modules') };
}

// Action that opens the CLU settings (Secret Key).
function cluKeyAction() {
  return { label: 'Ustawienia', run: () => gotoSettings('g-grenton', 'clu_pass') };
}

// Text of the "no project" fault: no project yet, the reason the scripts were rejected, or no interpreter.  LITE has
// no Lua, so it speaks of the project (Z-902).
function noProjectText(g) {
  const reload = staticEngine(g) ? 'projekt' : 'Lua';
  // "bez skryptów" = no project yet; any other text is the reason the scripts were rejected.
  if (g.lua === 'bez skryptów') return 'openClu nie ma jeszcze skryptów projektu – wyślij projekt z Object '
    + 'Managera.';
  if (g.lua) {
    return g.lua.replace(/^./, ch => ch.toUpperCase()) + '. Popraw projekt i wyślij go ponownie z Object Managera '
      + 'albo przeładuj ' + reload + ' na stronie „Serwis”.';
  }
  return staticEngine(g) ? 'Projekt nie wystartował. CLU nie wykona skryptów.'
    : 'Interpreter nie wystartował. CLU nie wykona skryptów.';
}

// Text of the value ports without data: the listed ports and how many more.
function valuePortsText(g) {
  const ports = (g.value_ports || []).map(v => v.type + ' SN ' + v.sn + ' ' + v.port);
  const more = (g.value_ports_no_data || 0) - ports.length;
  return 'Bez źródła danych (MQTT, 1-Wire): ' + ports.join(', ') + (more > 0 ? ' i ' + more + ' więcej' : '')
    + '. Lua widzi stan „brak danych” CLU (wejście analogowe 0, czujnik 1-Wire -255).';
}

// Explanation and action of every code of the CLU emulation area and of the codes of other areas the CLU rules used
// to show (formatted storage, PSRAM, address error), with the counts the old items carried (fault model part 2a).
Object.assign(FAULT_DETAIL, {
  'clu.notRunning': () => ({ text: 'Zadanie nie wystartowało.' }),
  'clu.noMemory': () => ({ text: 'Nie powstał obszar roboczy. Integracja nie nasłuchuje.' }),
  'clu.noFactory': () => ({ text: 'Bez stałych fabrycznych w obrazie openClu nie odezwie się do Object Managera.' }),
  'clu.noSecretKey': () => ({ text: 'Bez Secret Key openClu nie odezwie się do Object Managera. Wpisz go '
    + 'w „Ustawienia” › „Widoczność sterownika w Object Manager”.', action: cluKeyAction() }),
  'clu.keyDerived': (f, s) => ({ text: 'Wpisz Secret Key w „Ustawienia” › „Widoczność sterownika '
    + 'w Object Manager” i w Object Managerze'
    + (cluOf(s).key_seed_volatile ? ' (klucz zmieni się po restarcie).' : '.'), action: cluKeyAction() }),
  'clu.noProjectKey': () => ({ text: 'CLU czeka, aż Object Manager nada klucz.' }),
  'clu.keyStoreFailed': () => ({ text: 'Przy req_start_ftp nie udało się zapisać klucza projektu w pamięci '
    + 'trwałej. '
    + 'TFTP ruszyło jak w CLU, ale po restarcie openClu wróci do poprzedniego klucza. Wyślij projekt z OM '
    + 'ponownie.' }),
  'clu.noModules': () => ({ text: 'Lista modułów TF-Bus jest pusta albo odrzucona. Dodaj moduły na stronie '
    + '„Moduły” '
    + 'i zapisz je.', action: modulesAction() }),
  'clu.devicesRejected': (f, s) => ({ text: 'Powód: ' + (cluOf(s).devices_file_reason || 'nieznany') + '. openClu '
    + 'używa domyślnej listy; następny zapis na stronie „Moduły” nadpisze plik.', action: modulesAction() }),
  'clu.devicesReadError': (f, s) => ({ text: 'Powód: ' + (cluOf(s).devices_file_reason || 'nieznany') + '. openClu '
    + 'używa domyślnej listy; plik pozostaje nienaruszony, a zapis listy jest zablokowany. Uruchom openClu ponownie.',
  action: modulesAction() }),
  'clu.sensorsDropped': (f, s) => ({ text: 'Usunięte: ' + (cluOf(s).sensors_dropped || 0) + '. Żaden moduł-hub nie '
    + 'miał miejsca. Sprawdź listę i zapisz ją.', action: modulesAction() }),
  'clu.bindingsDropped': (f, s) => ({ text: 'Po aktualizacji odpięto ' + (cluOf(s).bindings_dropped || 0)
    + ' źródeł – podłącz je do nowego modułu. Kanały tych źródeł zostały w ustawieniach wtyczek. '
    + 'Szczegóły '
    + 'w dzienniku.', action: modulesAction() }),
  'clu.outputsStale': () => ({ text: 'Zabrakło pamięci na nowy stan wyjść; zostały poprzednie.' }),
  'clu.objectNoMemory': () => ({ text: 'Część obiektów modułów działa bez czasów (przełączanie czasowe, '
    + 'przytrzymanie) lub z wartościami startowymi.' }),
  'clu.objectLimit': (f, s) => ({ text: `Obiekt „${f.source}” nie powstał: limit `
    + `${(cluOf(s).limit_overflow || {}).max || '–'} obiektów. Usuń obiekty w OM albo użyj płytki z PSRAM.`,
  action: boardAction() }),
  'clu.notListening': (f) => ({ text: f.source === 'tftp69' ? 'Nie otworzył się port TFTP 69.'
    : 'Nie otworzył się port UDP 1234.' }),
  'clu.tcpClosed': () => ({ text: 'Nie otworzył się port TCP 2001. Ramki po TCP nie dotrą do openClu do ponownego '
    + 'uruchomienia.' }),
  'clu.noProject': (f, s) => ({ text: noProjectText(cluOf(s)) }),
  'clu.emergency': () => ({ text: 'Skrypty projektu nie wczytały się. CLU odpowiada na zapytania OM '
    + '(checkAlive = "emergency", State = 3). Popraw projekt i wyślij go ponownie z Object Managera.' }),
  'clu.projectReadError': () => ({ text: 'Pliki projektu są zapisane, ale ich odczyt się nie powiódł, więc '
    + 'działa '
    + 'skrypt awaryjny CLU. openClu ponawia wczytanie raz po 2 s; jeśli błąd trwa, uruchom openClu ponownie. '
    + 'Projekt nie został zmieniony.' }),
  'clu.stubObjects': (f, s) => ({ text: 'Obiektów bez wtyczki: ' + (cluOf(s).lua_stubs || 0) + '. Obiekt bez '
    + 'wtyczki openClu przyjmuje wywołania, ale nic nie robi.' }),
  'clu.modulesMissing': (f, s) => ({ text: 'om.lua tworzy obiekty modułów, których nie ma na liście modułów '
    + 'openClu: ' + (cluOf(s).lua_missing_modules || 0) + '. Jak w CLU obiekt powstaje, a jego cecha Connected ma '
    + 'wartość false. ' + (moduleSetLocked() ? 'Zestaw modułów tej płytki jest stały – usuń je z projektu '
      + 'w Object Managerze.' : 'Dodaj moduł na stronie „Moduły” albo usuń go z projektu w Object '
      + 'Managerze.') }),
  'clu.liteLoadFailed': (f, s) => {
    const why = (cluOf(s).script || {}).load_error;
    return { text: (SCRIPT_LOAD_ERROR[why] || why || '–') + '. Wgraj projekt z Object Managera.' };
  },
  'clu.liteLinesSkipped': (f, s) => {
    const n = (cluOf(s).script || {}).anomaly_total || 0;
    return { text: n + ' ' + plural(n, 'linia', 'linie', 'linii') + ' om.lua lub main.lua poza zakresem silnika '
      + 'LITE – lista w karcie „CLU”.' };
  },
  'clu.liteTextCut': (f, s) => ({ text: 'Tekst zmiennej użytkownika lub odpowiedzi innego CLU przekroczył limit '
    + 'płytki albo zabrakło pamięci na większy bufor – został przycięty (razy: '
    + ((cluOf(s).script || {}).text_cut || 0) + ').' }),
  'clu.liteActionErrors': (f, s) => ({ text: 'Akcja z błędnym argumentem przerwała obsługę zdarzenia (razy: '
    + ((cluOf(s).script || {}).action_errors || 0) + ').' }),
  'clu.eventsDropped': (f, s) => {
    const g = cluOf(s);
    return { text: (staticEngine(g) ? 'Pełna kolejka zdarzeń albo brak miejsca na oczekujące wywołanie innego CLU.'
      : 'Brak wolnej korutyny.') + ' Odrzucone: ' + (g.events_dropped || 0) + '.' };
  },
  'clu.eventLoop': (f, s) => ({ text: 'Projekt wywołuje zdarzenia w pętli: przerwano '
    + (cluOf(s).event_pass_limits || 0) + ' razy.' }),
  'clu.eventNoMemory': (f, s) => ({ text: 'Brak pamięci Lua na obsługę zdarzenia – skrypt zajmuje cały '
    + 'przydział. '
    + 'Odrzucone: ' + (cluOf(s).events_no_memory || 0) + '.' }),
  'clu.scriptTimeout': (f, s) => ({ text: 'Zdarzenie Lua działało ponad 10 s bez oddania sterowania i zostało '
    + 'przerwane. Razem: ' + (cluOf(s).lua_slice_timeouts || 0) + '. Popraw skrypt (pętla bez SYSTEM.Wait).' }),
  'clu.luaHostError': (f, s) => ({ text: 'Błąd Lua w kroku openClu (tick obiektu, raport klienta, zdarzenie '
    + 'wewnętrzne) – krok pominięty, openClu działa dalej. Razem: ' + (cluOf(s).lua_host_errors || 0)
    + '. Szczegóły w dzienniku.' }),
  'clu.luaError': (f, s) => {
    const g = cluOf(s);
    const last = g.lua_last_error;
    return { text: 'Obsługa zdarzenia przerwana błędem Lua (razem: ' + (g.lua_errors || 0) + ').' + (last
      ? ' Ostatni: ' + last.object + ', ' + fmtDuration(last.age_s) + ' temu: ' + last.text + '.' : '')
      + ' Kolejne w dzienniku.' };
  },
  'clu.luaNoMemory': (f, s) => {
    const g = cluOf(s);
    return { text: 'Skrypt przekroczył limit ' + fmtBytesWhole(g.lua_heap_limit, 'MB') + '. Odmowy: '
      + g.lua_heap_denied + '. Szczyt: ' + fmtBytesWhole(g.lua_heap_peak, 'KB') + '.' };
  },
  'clu.luaNoPsram': (f, s) => {
    const g = cluOf(s);
    return { text: 'Odmowy: ' + g.lua_heap_failed + ', szczyt: ' + fmtBytesWhole(g.lua_heap_peak, 'KB')
      + ', wolne PSRAM: ' + fmtBytesWhole((s.memory || {}).psram_free, 'KB') + '.' };
  },
  'clu.treeNames': (f, s) => ({ text: 'Komentarze NAME_IO w om.lua: pominięte ' + (cluOf(s).tree_name_issues || 0)
    + '. openClu pokazuje dla nich symbole Lua.' }),
  'clu.telnetDropped': (f, s) => ({ text: 'Odrzucone albo przerwane: ' + (cluOf(s).telnet_dropped || 0) + '.' }),
  'clu.fileNoMemory': (f, s) => ({ text: 'Zabrakło pamięci na bufor pliku: budowany plik CLU (np. CONFIG.JSON), '
    + 'kopia w powłoce albo odczyt ustawień obiektów lub Storage (razy: ' + (cluOf(s).file_buffer_no_memory || 0)
    + '). Plik mógł nie zostać zapisany.' }),
  'clu.frameNoMemory': (f, s) => ({ text: 'Zabrakło pamięci na odebraną ramkę, odpowiedź resp: albo wywołanie '
    + 'innego CLU (razy: ' + (cluOf(s).frame_no_memory || 0) + '). Te ramki przepadły.' }),
  'clu.callRejected': (f, s) => ({ text: cluOf(s).lua_req || '' }),
  'clu.poolFull': (f, s) => ({ text: 'OBJECT:new zwróciło nil, bo pula 64 obiektów klasy jest pełna (razy: '
    + (cluOf(s).pool_full || 0) + '). Tak samo zachowuje się CLU; zmienna obiektu w skrypcie jest pusta.' }),
  'clu.freedrawOverflow': () => ({ text: 'Odrzucono polecenia rysowania powyżej limitu 512 poleceń.' }),
  'clu.clientReportDropped': (f, s) => ({ text: 'Raport clientReport przekroczył 16 KB albo zabrakło pamięci, więc '
    + 'nie poszedł do klienta. Odrzucone: ' + (cluOf(s).client_reports_dropped || 0) + '.' }),
  'clu.thermNoScheduler': () => ({ text: 'Pula 64 harmonogramów (Scheduler razem z wbudowanymi harmonogramami '
    + 'termostatów) jest pełna, więc termostat nie dostał harmonogramu: jego Data, Min i Max zwracają nil, a tryb '
    + 'automatyczny nie działa. Zmniejsz liczbę harmonogramów w projekcie.' }),
  'clu.storageLoadFailed': (f, s) => {
    const blocked = cluOf(s).storage_save_blocked;
    // Release of the blocked saves (POST /api/clu/storage/release, Z-874 A3-03).
    return { text: blocked ? 'Pliku wartości Storage nie dało się odczytać ani odłożyć, więc wartości '
      + 'są puste, '
      + 'a zapis czeka, żeby nie nadpisać jedynej kopii. Zapis wróci po restarcie openClu albo po zwolnieniu.'
      : 'Pliku wartości Storage nie dało się odczytać, więc wartości są puste. Uszkodzony plik zachowano jako '
      + '/user-storage.bad.', action: blocked ? { label: 'Zwolnij zapis', run: storageRelease } : undefined };
  },
  'clu.storageSaveFailed': () => ({ text: 'Zapis wartości Storage do pliku na openClu się nie udał. openClu ponawia '
    + 'próbę co kilka sekund; do udanego zapisu zmiany przepadną przy restarcie.' }),
  'clu.objectSettingsFailed': () => ({ text: 'Plik SETTINGS.USR nie wczytał się w całości albo jego zapis się nie '
    + 'udał: ustawienia obiektów zachowywane przez restart mogły przepaść. openClu ponawia zapis.' }),
  'clu.framesRejected': (f, s) => {
    const g = cluOf(s);
    return { text: 'Nieotwarte (inny klucz): ' + (g.frames_not_opened || 0) + ', odrzucone w fazie klucza: '
      + (g.frames_rejected || 0) + (g.frames_refused_from ? '; ostatnia od ' + g.frames_refused_from : '')
      + '. Sprawdź, czy Object Manager używa projektu tego openClu.' };
  },
  'clu.repliesLost': (f, s) => ({ text: 'Kolejka odpowiedzi czekających skryptów była pełna, więc część '
    + 'zapytań '
    + 'Object Managera została bez odpowiedzi. Utracone: ' + (cluOf(s).req_queue_full || 0) + '.' }),
  'clu.spTouchLost': (f, s) => ({ text: 'Kolejka zdarzeń ekranu SmartPanel była pełna, więc część dotknięć '
    + '(naciśnięć lub gestów) nie dotarła do skryptu. Zwolnienia przycisków openClu wysyła ponownie. Utracone: '
    + (cluOf(s).smartpanel_input_dropped || 0) + '.' }),
  'clu.spKeyNoScript': (f, s) => ({ text: 'Część naciśnięć przycisków ekranu SmartPanel nie dotarła do '
    + 'skryptu: Lua '
    + 'nie działała albo projekt nie ma obiektu PANEL_BUTTON o tym numerze. Ekran pokazał wtedy czerwoną ramkę. '
    + 'Liczba: ' + (cluOf(s).smartpanel_key_undelivered || 0) + '.' }),
  'clu.spKeyErrors': (f, s) => ({ text: 'Skrypt zdarzenia przycisku SmartPanela zakończył się błędem Lua albo nie '
    + 'mógł ruszyć (brak wolnej korutyny). Ekran pokazał wtedy czerwoną ramkę; treść błędu jest w '
    + 'dzienniku Lua. '
    + 'Liczba: ' + (cluOf(s).smartpanel_key_handler_errors || 0) + '.' }),
  'clu.spRemoteFailed': (f, s) => ({ text: 'Skrypt przycisku SmartPanela wywołał inne CLU, ale ramki nie dało się '
    + 'wysłać (brak sieci) albo odpowiedź nie przyszła w czasie sesji. Ekran pokazał wtedy czerwoną '
    + 'ramkę. Liczba: '
    + (cluOf(s).smartpanel_key_remote_failed || 0) + '.' }),
  'clu.spThermIdsRefused': (f, s) => ({ text: 'Strona termostatów SmartPanela ma obiekty z nazwą, których '
    + 'Object_X_Id jest pusty, ma ponad 23 znaki albo „CLU” bez „->”, albo którym skrypt próbował wpisać '
    + 'identyfikator niebędący termostatem (wpis odrzucony, zostaje poprzedni); jak w CLU wykonuje dla nich puste '
    + 'wywołanie, więc odczyt daje 0. Szczegóły w dzienniku. Liczba obiektów: '
    + (cluOf(s).smartpanel_therm_ids_refused || 0) + '.' }),
  'clu.spThermQueueFull': (f, s) => ({ text: 'Kolejka 15 zapytań strony termostatów była pełna, więc '
    + 'część zapytań '
    + 'przepadła (jak w CLU: „BUFFER IS OVERFLOWING”). Utracone: ' + (cluOf(s).smartpanel_therm_req_dropped || 0)
    + '.' }),
  'clu.valuePortsNoData': (f, s) => ({ text: valuePortsText(cluOf(s)), action: modulesAction() }),
  'clu.remoteTooLong': (f, s) => ({ text: 'openClu nie wysłał execute(0, …) dłuższego niż ramka UDP. Odrzucone: '
    + (cluOf(s).remote_too_long || 0) + '.' }),
  'clu.tcpDropped': (f, s) => ({ text: 'Kanał TCP 2001 nie wysłał odpowiedzi (pełny bufor klienta) albo nie '
    + 'przyjął '
    + 'ramki (brak pamięci). Od startu: ' + (cluOf(s).tcp_dropped || 0) + '. Szczegóły w dzienniku.' }),
  'clu.udpSendFailed': (f, s) => ({ text: 'Stos sieciowy odrzucił wysłanie ramek CLU (np. brak pamięci nadawania '
    + 'Wi-Fi). Od startu: ' + (cluOf(s).udp_send_failed || 0) + '. Szczegóły (errno, wolna pamięć) w dzienniku.' }),
  'clu.ipMismatch': (f, s) => ({ text: 'Adres zadeklarowany w om.lua (' + (cluOf(s).clu_ip || '–') + ') różni się '
    + 'od adresu openClu (' + (cluOf(s).ip || '–') + ').' }),
  'clu.omIpRejected': () => ({ text: 'Brak dzierżawy DHCP – nie można uzupełnić maski podsieci.' }),
  'clu.omIpInvalid': (f, s) => ({ text: 'Object Manager nadał niepoprawny adres IP'
    + (cluOf(s).om_req_ip ? ' (' + cluOf(s).om_req_ip + ')' : '') + '.' }),
  'clu.omIpSaveFailed': () => ({ text: 'Nie udało się zapisać adresu w pamięci NVS.' }),
  'clu.omIpUnassigned': (f, s) => ({ text: 'Nie udało się przypisać adresu'
    + (cluOf(s).om_req_ip ? ' ' + cluOf(s).om_req_ip : '')
    + ' (zajęty albo brak odpowiedzi sieci) – openClu został przy poprzednim adresie.' }),
  'clu.ipWaitTimeout': () => ({ text: 'Object Manager nadał adres, ale openClu nie uzyskał go w sieci przed upływem '
    + 'limitu czasu.' }),
  'clu.ipNoLink': () => ({ text: `openClu nie ma połączenia z siecią ${boardNetName(boardInfo)} po nadaniu adresu `
    + 'przez Object Manager.' }),
  'clu.portInputOverflow': (f, s) => ({ text: 'Zdarzenia wejściowe z wtyczek zostały odrzucone. Przepełnienia: '
    + (cluOf(s).port_input_overflow || 0) + '. Sprawdź obciążenie zadania clu.' }),
  'clu.portUpdatesLost': (f, s) => ({ text: 'Zmiany wyjść i wejść modułów czekające na zajętą blokadę '
    + 'portów nie '
    + 'zmieściły się w kolejce: ' + (cluOf(s).port_updates_lost || 0) + '. Wyjście może pokazywać starą '
    + 'wartość do '
    + 'następnej zmiany. Sprawdź obciążenie zadania clu.' }),
  'clu.portQueueNoMemory': () => ({ text: 'Zabrakło pamięci na kolejkę wartości ze źródeł danych (MQTT, 1-Wire, '
    + 'Modbus): moduły nie dostaną ich wartości do restartu. Uruchom openClu ponownie.' }),
  'clu.shellClosed': () => ({ text: 'Port 24 konsoli serwisowej nie jest otwarty (brak pamięci albo gniazda). '
    + 'openClu ponawia próbę; szczegóły w dzienniku.' }),
  'clu.spThermNoMemory': () => ({ text: 'Strona termostatów SmartPanela nie dostała pamięci i jest wyłączona do '
    + 'restartu. Uruchom openClu ponownie.' }),
  'storage.formatted': () => ({ text: 'Pamięci plików nie dało się zamontować, więc została wyczyszczona: '
    + 'skrypty, '
    + 'lista modułów, konfiguracja wtyczek i korekta termometrów przepadły. Jednorazowo po wgraniu przez USB nowej '
    + 'tablicy partycji to oczekiwane (aktualizacja OTA nigdy nie zmienia plików). Przywróć kopię ustawień '
    + 'na stronie '
    + '„Serwis” i wyślij projekt z Object Managera.' }),
  'sys.psramLow': (f, s) => {
    const mem = s.memory || {};
    return { text: 'Wolne ' + fmtBytesWhole(mem.psram_free, 'KB') + ', największy blok '
      + fmtBytesWhole(mem.psram_largest, 'KB') + ' (próg ' + fmtBytesWhole(mem.psram_low_threshold, 'KB')
      + '). Skrypty Lua, wtyczki i zapis ustawień obiektów mogą nie dostać pamięci.' };
  },
  'net.ipConfigError': (f, s) => {
    const e = (s.net || {}).ip_config_error;
    const what = IP_CONFIG_ERRORS[e] || ('kod błędu ' + e);
    return { text: what.replace(/^./, ch => ch.toUpperCase()) + '. Sprawdź tryb i adres IP w „Ustawienia” '
      + '› „Sieć”.',
      action: { label: 'Ustawienia sieci', run: () => gotoSettings('g-wifi', 'ip_mode') } };
  },
});

// Information items of the CLU emulation that are not faults: MQTT client reports going to the producer's cloud
// (A-21) and an Object Manager address skipped by the address mode.  [] without the "clu" section.
function cluInfoItems(g) {
  if (!g) return [];
  const out = [];
  if (g.client_reports_cloud > 0) {
    out.push({ level: 'info', title: 'Raporty klientów MQTT', text: 'Klienci zarejestrowani przez mqttRegister '
      + 'dostają raporty przez chmurę producenta CLU, której openClu nie obsługuje (A-21). Niewysłane raporty: '
      + g.client_reports_cloud + '.' });
  }
  if (g.om_ip_result === 1) {
    out.push({ level: 'info', title: 'Pominięty adres z Object Managera', text: 'Object Manager nadał adres '
      + (g.om_req_ip || '') + ', pominięty: tryb adresu ' + (IP_MODE_NAMES[g.ip_mode] || g.ip_mode) + '.' });
  }
  return out;
}

// State of the telnet log chip: the level and a connected client, or "wyłączony".
function telnetChipState(g) {
  const TELNET_LEVELS = ['OFF', 'ERROR', 'WARNING', 'INFO', 'DEBUG'];
  if (!(g.telnet_level > 0)) return 'wyłączony';
  const level = TELNET_LEVELS[g.telnet_level] || String(g.telnet_level);
  return level + (g.telnet_client ? ', podłączony' : '');
}

// Level and state of the port 24 service shell chip: login data missing is a state (every login refused), not an
// error.
function shellChip(g) {
  if (!g.telnet_shell_listen) return ['bad', 'brak portu'];
  if (!g.telnet_shell_credentials) return ['warn', 'brak loginu w stałych obrazu – logowanie zablokowane'];
  return ['ok', g.telnet_shell_client ? 'podłączony' : 'czeka'];
}

// Level and state of the Lua chip (the project chip of the static engine).
function luaChip(g) {
  if (g.lua_emergency) return ['warn', 'tryb awaryjny'];
  // „Projekt” (static engine) is masculine, „Lua” feminine.
  const loaded = staticEngine(g) ? 'wczytany' : 'wczytana';
  return g.lua_loaded ? ['ok', loaded] : ['warn', 'nie ' + loaded];
}

// True on a board whose project runs in the static engine (LITE, no Lua interpreter).
function staticEngine(g) {
  return !!g.script && g.script.engine === 'static';
}

// Polish text of an anomaly kind of the static engine (/api/status grenton.script.anomalies[].kind) and why the line
// is not run.
const SCRIPT_ANOMALY = {
  user_call: ['Wywołanie funkcji użytkownika', 'LITE nie wykonuje user.lua (A-101).'],
  unsupported: ['Konstrukcja spoza gramatyki LITE', 'Silnik bez Lua wykonuje tylko proste akcje (A-100).'],
  line_too_long: ['Linia za długa', 'Dłuższa niż bufor linii płytki.'],
  table_full: ['Brak miejsca w programie', 'Limit obiektów płytki albo program większy niż 64 KB.'],
  unknown_object: ['Nieznany obiekt', 'Nazwa nie jest obiektem projektu.'],
  user_variable: ['Nieznana zmienna', 'Nazwa nie jest zmienną użytkownika zadeklarowaną w om.lua (A-102).'],
  virtual_object: ['Obiekt wirtualny', 'LITE nie uruchamia obiektów wirtualnych (A-103).'],
  name_too_long: ['Nazwa za długa', 'Nazwa obiektu lub funkcji dłuższa niż silnik przechowuje.'],
  missing: ['Niepełny main.lua', 'Brak części stałego kształtu main.lua.'],
  user_script: ['user.lua nie jest wykonywany', 'Plik zawiera instrukcje, a LITE go nie uruchamia (A-101).'],
  missing_file: ['Brak pliku projektu', 'Plik wymagany przez main.lua – projekt nie wystartował.'],
  module_type: ['Moduł spoza zestawu płytki', 'Element modułu, którego płytka nie obsługuje (A-105).'],
};
const SCRIPT_FILE = { om: 'om.lua', main: 'main.lua', user: 'user.lua' };
// Polish reason of a failed start of the static engine (grenton.script.load_error).
const SCRIPT_LOAD_ERROR = {
  no_files: 'brak plików skryptów',
  no_memory: 'brak pamięci na program',
  missing_main: 'brak main.lua',
  missing_user: 'brak user.lua wymaganego przez main.lua',
  missing_om: 'brak om.lua wymaganego przez main.lua',
  read_error: 'błąd odczytu zapisanych plików projektu',
  no_interpreter: 'brak pamięci interpretera',
  emergency_failed: 'skrypt awaryjny nie wystartował',
};

// State of the static engine's project in words.
function scriptStateText(sc) {
  const why = SCRIPT_LOAD_ERROR[sc.load_error];
  if (sc.emergency) return 'tryb awaryjny CLU' + (why ? ' – ' + why : '');
  if (!sc.loaded) return 'nie działa' + (why ? ' – ' + why : '');
  return sc.ready ? 'działa' : 'wczytany, czeka na OnInit';
}

// One row of the anomaly list: the place (file and line) as the badge, the kind and why it is not run.
function scriptAnomalyRow(a) {
  const k = SCRIPT_ANOMALY[a.kind] || ['Linia niewykonana', a.kind];
  const where = (SCRIPT_FILE[a.file] || a.file) + (a.line ? ' ' + a.line : '');
  return h('li', { class: a.kind === 'missing_file' ? 'fail' : 'warn' },
    h('span', { class: 'st mono', text: where }),
    h('span', { text: k[0] }),
    h('span', { class: 'detail', text: a.line ? k[1] : k[1] + ' Dotyczy całego pliku.' }));
}

// Draws the „Projekt LITE” block of the Grenton section (only with the static engine).
function renderScript(g) {
  const sc = g.script || {};
  const on = staticEngine(g);
  document.getElementById('g-script').hidden = !on;
  if (!on) return;
  const used = (t) => (t && t.used || 0) + ' z ' + (t && t.max || 0);
  setText('g-script-state', scriptStateText(sc));
  setText('g-script-objects', used(sc.objects));
  setText('g-script-events', 'zdarzenia ' + (sc.events || 0) + ', akcje ' + (sc.actions || 0)
    + ', zmienne ' + (sc.variables || 0));
  const m = sc.memory || {};
  setText('g-script-memory', ((m.names || 0) + (m.pool || 0) + (m.objects || 0)) + ' B');
  const q = sc.req || {};
  setText('g-script-req', 'odpowiedzi ' + (q.answered || 0) + ', odrzucone ' + (q.refused || 0)
    + ', bez odpowiedzi ' + (q.unanswered || 0));
  showOptionalRow('g-script-last-label', 'g-script-last', !!q.last_refused, q.last_refused);
  const list = sc.anomalies || [];
  const total = sc.anomaly_total || 0;
  setText('g-script-sum', total === 0 ? 'Każda linia projektu jest wykonywana.'
    : total + ' ' + plural(total, 'linia niewykonana', 'linie niewykonane', 'linii niewykonanych')
      + (sc.anomalies_dropped ? ' (na liście ' + list.length + ', pominięte ' + sc.anomalies_dropped + ')' : '')
      + '.');
  $('#g-script-anomalies').replaceChildren(...list.map(scriptAnomalyRow));
}

// The state chips of the module and its ports (first half of the Grenton chips).
function grentonPortChips(g) {
  const up = !!g.running && !!g.workspace;
  const listening = !!g.udp && !!g.tftp_listen;
  const integration = g.enabled === false;
  const tcp = g.tcp_listen ? 'klienci: ' + (g.tcp_clients || 0) + (g.qos_link ? ', łącze QoS' : '') : 'zamknięty';
  return [
    stateChip(up ? 'ok' : 'bad', 'Emulacja', up ? 'działa' : 'nie wystartowała'),
    stateChip(integration ? 'warn' : 'ok', 'Integracja', integration ? 'nie działa' : 'działa'),
    stateChip(g.files ? 'ok' : 'bad', 'Pliki', g.files ? 'gotowe' : 'niedostępne'),
    stateChip(listening ? 'ok' : 'bad', 'Nasłuch', listening ? 'UDP i TFTP' : 'brak portu'),
    stateChip(g.tcp_listen ? 'ok' : 'bad', 'TCP 2001', tcp),
  ];
}

// The state chips of the project key, the scripts, the consoles and the measuring ports (second half).  The port 24
// console runs with the Lua engine only (board feature "lua"; A-106: off on LITE), so a board without it has no
// console chip rather than a red „brak portu”.
function grentonScriptChips(g) {
  const noData = g.value_ports_no_data > 0;
  const lua = luaChip(g);
  const shell = shellChip(g);
  return [
    stateChip(!g.enabled || g.project_key_set ? 'ok' : 'warn', 'Klucz projektu', g.project_key_set ? 'jest' : 'brak'),
    stateChip(lua[0], staticEngine(g) ? 'Projekt' : 'Lua', lua[1]),
    stateChip('ok', 'Telnet', telnetChipState(g)),
    hasFeature('lua') ? stateChip(shell[0], 'Konsola 24', shell[1]) : null,
    stateChip(noData ? 'warn' : 'ok', 'Porty pomiarowe',
              noData ? 'brak danych: ' + g.value_ports_no_data : 'z danymi lub brak'),
  ];
}

// Shows the label `labelId` and the value `id` only when `show`; the value gets `text` then.
function showOptionalRow(labelId, id, show, text) {
  document.getElementById(labelId).hidden = !show;
  document.getElementById(id).hidden = !show;
  if (show) setText(id, text);
}

// Text of the last req_set_clu_ip result (0xff = none yet): the result name, or the skipped address with the
// address mode, plus a pending confirmation.
function omResultText(g) {
  const OM_RESULT = {
    0: 'adres przyjęty',
    1: 'pominięty (tryb DHCP lub stały)',
    2: 'brak dzierżawy',
    3: 'zły adres',
    4: 'błąd zapisu',
    5: 'adres nieprzypisany'
  };
  const omRes = g.om_ip_result;
  const pending = g.om_ip_pending ? ' (oczekiwanie na potwierdzenie)' : '';
  let resText = OM_RESULT[omRes] || ('kod ' + omRes);
  if (omRes === 1 && g.om_req_ip) {
    const mode = IP_MODE_NAMES[g.ip_mode] || g.ip_mode;
    resText = `Object Manager nadał adres ${g.om_req_ip}, pominięty: tryb adresu ${mode}`;
  }
  return resText + pending;
}

// The optional address rows of the Grenton section: the port 24 console binding (in force until a restart, hidden
// while the saved settings apply), the address from OM, the address of om.lua, the address mismatch and the last
// OM address result.
function renderGrentonAddresses(g, net) {
  const CONSOLE_BIND = {
    unbound: 'brak adresu (ipconfig unbind) – do restartu',
    static: 'stały (ipconfig staticip) – do restartu',
    dhcp: 'DHCP z adresem zapasowym (ipconfig dhcp) – do restartu',
    dhcpnoauto: 'DHCP bez adresu zapasowego (ipconfig dhcp) – do restartu',
  };
  const bind = net.console_bind;
  showOptionalRow('g-console-bind-label', 'g-console-bind', !!bind && bind !== 'none', CONSOLE_BIND[bind] || bind);
  showOptionalRow('g-om-ip-label', 'g-om-ip-addr', !!g.om_ip_addr && g.om_ip_addr !== '0.0.0.0', g.om_ip_addr);
  // The address of om.lua (OBJECT:new(0, ip, …)).
  const hasCluIp = !!g.clu_ip && g.clu_ip !== '0.0.0.0' && g.clu_ip !== '';
  showOptionalRow('g-clu-ip-label', 'g-clu-ip', hasCluIp, g.clu_ip + (g.ip_mismatch
      ? ' (rozbieżność z adresem openClu)' : ''));
  // Address mismatch (IpMismatch enum: 0 = none, 1 = timeout, 2 = timeout without a network address).
  const IP_MISMATCH = { 1: 'limit czasu – OM nadał adres, openClu go nie przyjął',
    2: 'limit czasu – openClu nie ma adresu z sieci' };
  const mismatch = g.ip_mismatch_reason;
  showOptionalRow('g-ip-mismatch-label', 'g-ip-mismatch', mismatch !== undefined && mismatch !== 0,
    IP_MISMATCH[mismatch] || ('kod ' + mismatch));
  showOptionalRow('g-om-result-label', 'g-om-result', g.om_ip_result !== undefined && g.om_ip_result !== 255,
    omResultText(g));
}

// Draws the Grenton section: state chips (the port 24 console only on a board with it), phase, serial number and
// addresses, with the console binding from `net` (the irregularities themselves are in the attention list).
function renderGrenton(g, net) {
  renderStateGroup($('#g-chips'), [...grentonPortChips(g), ...grentonScriptChips(g).filter(Boolean)],
    STATE_GROUP_NOUNS.clu);
  setText('g-phase', GRENTON_PHASE[g.phase] || g.phase || '–');
  const sn = Number(g.sn);
  setText('g-sn', sn ? sn.toString(16).padStart(8, '0') : '–');
  setText('g-ip', g.ip || '–');
  setText('g-ip-mode', ipModeText(g));
  renderGrentonAddresses(g, net);
  setText('g-lua-label', staticEngine(g) ? 'Skrypty' : 'Lua');
  setText('g-lua', g.lua || (g.lua_loaded ? 'wczytana' : 'nie wczytana'));
  renderScript(g);
}

// Head of the „Sieć” pane: Ethernet with a link LED („Ethernet · 100 Mb/s, pełny dupleks”), Wi-Fi
// station with the signal bars, else the access point or the network mode.  `eth` is the Ethernet uplink link or
// null.
function renderNetHead(net, eth) {
  const bars = $('#signal-bars');
  const led = $('#signal-led');
  bars.hidden = !!eth;
  led.hidden = !eth;
  if (eth) {
    const [level, text] = linkState(eth, net);
    led.className = 'led ' + level;
    setText('signal-val', eth.state === 'up' ? `Ethernet · ${ethSpeed(eth)}` : 'Ethernet');
    setText('signal-word', eth.state === 'up' && eth.has_ip ? 'połączony' : text);
    return;
  }
  if (net.mode === 'sta' && net.rssi !== undefined) {
    const b = signalBars(net.rssi);
    bars.className = 'bars big b' + b;
    setText('signal-val', fmtDbm(net.rssi));
    setText('signal-word', SIGNAL_WORDS[b]);
    return;
  }
  bars.className = 'bars big';
  const ap = net.mode === 'ap';
  const n = net.ap_clients || 0;
  setText('signal-val', ap ? 'Punkt dostępowy' : (NET_MODES[net.mode] || '–'));
  setText('signal-word', ap
    ? `${n} ${plural(n, 'urządzenie podłączone', 'urządzenia podłączone', 'urządzeń podłączonych')}` : '');
}

// Draws the overview „Sieć” pane, uplink first (renderNetHead); then the access point line when it is active and
// the facts of the uplink's interface.
function renderNetPane(net) {
  const eth = net.uplink === 'eth' ? findLink(net, 'eth') : null;
  const ap = findLink(net, 'wifi_ap');
  renderNetHead(net, eth);
  // The access point line only beside another uplink (in AP mode the head already names it).
  const apLine = ap.state === 'up' && (eth || net.mode !== 'ap');
  $('#s-ap-line').hidden = !apLine;
  if (apLine) {
    const n = ap.clients || 0;
    setText('s-ap-line', `Punkt dostępowy: ${n} ${plural(n, 'urządzenie', 'urządzenia', 'urządzeń')}`);
  }
  // The Wi-Fi network row only on a Wi-Fi uplink (an Ethernet uplink has no network name).
  showOptionalRow('s-ssid-label', 's-ssid', !eth, net.ssid);
  if (eth) {
    setText('s-net-mode', 'Ethernet');
    setText('s-ip', eth.ip || '–');
    setText('s-mac', eth.mac);
  } else {
    setText('s-net-mode', NET_MODES[net.mode] || net.mode);
    setText('s-ip', net.ip);
    setText('s-mac', net.mac);
  }
  // Connected since: the station, or the Ethernet uplink with its address (mode "eth", 0.5.9).
  const since = (eth ? net.mode === 'eth' : net.mode === 'sta') && net.connected_for_s !== undefined;
  setText('s-net-since', since ? fmtDuration(net.connected_for_s) : '–');
}

// Polish names of the firmware classes of board.firmware (docs/api.md).
var FIRMWARE_NAMES = { full: 'Pełny (CLU z Lua)', lite: 'LITE (CLU bez Lua)', tfbus: 'Moduł TF-Bus' };

// The device facts of the overview: host name (top bar, side bar, page title), version, firmware class, build,
// uptime, reset and wake causes and the clock.
function renderDeviceFacts(s) {
  const dev = s.device || {};
  const fw = (s.board || {}).firmware;
  setText('s-firmware', FIRMWARE_NAMES[fw] || fw || '–');
  const pw = s.power || {};
  const t = s.time || {};
  setText('top-host', dev.hostname || 'openClu');
  // Firmware version next to the address line of the top bar, visible on every width (Z-884).
  setText('top-version', dev.version);
  $('#top-version').hidden = !dev.version;
  document.title = dev.hostname ? `${dev.hostname} – openClu` : 'openClu';
  setText('s-version', dev.version);
  const git = dev.git && dev.git !== 'nogit' ? ` (${dev.git})` : '';
  setText('s-build', dev.build_time ? dev.build_time + git : dev.git);
  setText('s-uptime', fmtDuration(dev.uptime_s));
  // Log tail of the previous run replayed at this boot (Z-881): its lines are in the log as "previous boot:".
  const prevLog = dev.prev_log_lines > 0 ? ` – w dzienniku ${dev.prev_log_lines} wierszy sprzed restartu` : '';
  setText('s-reset', resetName(dev.reset_reason) + prevLog);
  setText('s-wake', WAKE_NAMES[pw.wake_cause] || pw.wake_cause);
  const src = TIME_SOURCES[t.source];
  setText('s-time', t.synced ? t.local + (src ? ` (${src})` : '') : 'brak synchronizacji');
}

// One-time steps after the first status: an access point opens the settings tab, which then scans for networks
// when the panel has no uplink.
function autoNetSteps(net) {
  if (autoTabPending) {
    autoTabPending = false;
    if (net.mode === 'ap' && activeTab !== 'settings') selectTab('settings');
  }
  if (autoScanPending) {
    autoScanPending = false;
    if (activeTab === 'settings' && net.mode !== 'sta' && net.uplink !== 'eth' && !scanBusy) scanWifi();
  }
}

// The memory facts: the PSRAM meter (without PSRAM, of the board or the memory report, a quiet "brak (płytka)"
// fact), the internal heap and the task with the least free stack.
function renderMemoryFacts(s) {
  const mem = s.memory || {};
  const noPsram = !mem.psram_total || (s.board && s.board.psram && !s.board.psram.found);
  $('#s-psram-block').hidden = noPsram;
  $('#s-psram-none-label').hidden = !noPsram;
  $('#s-psram-none').hidden = !noPsram;
  setText('s-psram', mem.psram_total ? `${fmtBytes(mem.psram_free)} wolne z ${fmtBytes(mem.psram_total)}` : '–');
  $('#s-psram-bar').style.width = mem.psram_total
    ? `${Math.round(100 * (mem.psram_total - mem.psram_free) / mem.psram_total)}%` : '0';
  setText('s-heap', fmtBytes(mem.internal_free));
  setText('s-heap-min', fmtBytes(mem.internal_min_free !== undefined ? mem.internal_min_free : mem.internal_min));
  setText('s-heap-blk', fmtBytes(mem.internal_largest));
  const tasks = s.tasks || [];
  const least = tasks.reduce((m, t) => (m === null || t.stack_free < m.stack_free ? t : m), null);
  setText('s-stack-min', least ? `${fmtBytes(least.stack_free)} (${least.name})` : '–');
}

// State chip of one hardware key of `hw` (I2C errors make the bus a warning).
function hwKeyChip(hw, k, name) {
  let state = hw[k] ? 'działa' : 'nie działa';
  if (k === 'i2c' && hw.i2c_errors) {
    state += `, ${hw.i2c_errors} ${plural(hw.i2c_errors, 'błąd', 'błędy', 'błędów')}`;
  }
  const level = hw[k] ? (k === 'i2c' && hw.i2c_errors ? 'warn' : 'ok') : 'bad';
  return stateChip(level, name, state);
}

// The hardware chips: a controller without a screen has no display, touch and ui (one quiet chip instead of three
// faults); the parts come from hw.devices[] (0.2.35) when the firmware sends it, the bus and the ui task stay keys.
function hwChips(s) {
  const hw = s.hw || {};
  const noScreen = displayState(s) === 'none';
  const keys = hw.devices ? [['i2c', 'Magistrala I²C'], ['ui', 'Interfejs']]
    : [['display', 'Wyświetlacz'], ['touch', 'Dotyk'], ['i2c', 'Magistrala I²C'], ['expander', 'Ekspander'],
      ['ui', 'Interfejs']];
  const chips = keys.filter(([k]) => k in hw && !(noScreen && ['display', 'touch', 'ui'].includes(k)))
    .map(([k, n]) => hwKeyChip(hw, k, n));
  for (const d of hw.devices || []) chips.push(deviceChip(d));
  if (noScreen) chips.unshift(stateChip('off', 'Ekran', 'brak – sterownik bez ekranu'));
  return chips;
}

// Draws every section of the tab from one /api/status answer.
function renderStatus(s) {
  renderDeviceFacts(s);
  renderPills(s);
  if (typeof syncAuth === 'function') syncAuth(s.auth);
  const net = s.net || {};
  autoNetSteps(net);
  renderNetPane(net);
  showPortal(hasPortal(s));
  if (hasPortal(s)) setText('s-portal', portalText(s));
  if (typeof refreshNetGroup === 'function' && configLoaded) refreshNetGroup();
  if (typeof refreshIdentityRow === 'function' && configLoaded) refreshIdentityRow();
  // The warning count on the "Powiadomienia" entry also while that page is not open (only with the notifier).
  if (s.notifyWarnings !== undefined) setBadge('notify', s.notifyWarnings);
  // GATE identity: hides the Modbus channels ([data-hide-gate]) and switches the module page to its empty state.
  document.body.classList.toggle('gate', isGate(s));
  // Address apply error: shown only when non-zero.
  const ipErr = net.ip_config_error;
  showOptionalRow('s-ip-err-label', 's-ip-config-error', ipErr !== undefined && ipErr !== 0,
                  IP_CONFIG_ERRORS[ipErr] || ('kod ' + ipErr));
  renderMemoryFacts(s);
  renderStateList($('#hw'), hwChips(s));
  $('#tasks').replaceChildren(...(s.tasks || []).map(tk => h('div', { class: 'task' },
    h('b', { text: tk.name }), h('span', { class: tk.stack_low ? 'warn-ink' : null,
      text: `rdzeń ${tk.core}, wolny stos ${fmtBytes(tk.stack_free)}`
        + (tk.stack_low ? ' – poniżej progu' : '') }))));
  renderSections(s, net);
}

// The sections below the overview facts: CPU, assets OTA, board, Grenton, plugins, the core dump row, the Grenton
// actions (they need a running module: the firmware answers 503 otherwise) and the screen settings group.
function renderSections(s, net) {
  renderCpu(s.cpu || {});
  renderFlashWrites(s.flash_writes);
  if (typeof renderAssetsOta === 'function') renderAssetsOta(s.assets);
  renderBoard(s);
  renderTfbus(s.tfbus);
  renderGrenton(s.clu || {}, net);
  renderPlugins(s.plugins || {}, s.clu || {}, s.mqtt, s.onewire);
  $('#coredump-row').hidden = !(s.coredump && s.coredump.present);
  const gUp = !!(s.clu && s.clu.running);
  for (const row of document.querySelectorAll('.grenton-row')) row.hidden = !gUp;
  if (typeof refreshScreenGroup === 'function') refreshScreenGroup();
}

// BSP chips of hw.devices[]: `ok` false means the chip failed.  The other entries are I2C devices of the board
// spec, whose `ok` false means "no driver yet" – not a fault.
var BSP_DEVICES = ['ch422g', 'gt911', 'lcd', 'pcf85063', 'ds3231', 'ssd1306'];

// State chip of one hw.devices[] entry.
function deviceChip(d) {
  if (d.ok) return stateChip('ok', d.title, 'działa');
  return BSP_DEVICES.includes(d.id) ? stateChip('bad', d.title, 'nie działa')
    : stateChip('off', d.title, 'bez sterownika');
}

// Permille as a Polish percentage text.
var pct = permille => `${nf(permille / 10, 1)}%`;

// Rows of the "Taktowanie od startu" section from cpu.clock (espPlatform v0.17.0): one row per clock in MHz,
// ascending; power-management modes with the same clock (APB_MIN and APB_MAX, both 80 MHz) are merged by summing
// their time and share.  Returns [{mhz, ms, permille}].
function cpuClockRows(clock) {
  const byMhz = new Map();
  for (const m of clock.modes || []) {
    const row = byMhz.get(m.mhz) || { mhz: m.mhz, ms: 0, permille: 0 };
    row.ms += m.ms;
    row.permille += m.permille;
    byMhz.set(m.mhz, row);
  }
  return [...byMhz.values()].sort((a, b) => a.mhz - b.mhz);
}

// Draws the time per CPU clock since start; hidden when the image does not report it (esp32, failed parse).  The
// lock table cpu.clock.locks is read only through the API (not shown since 1.32.1).
function renderCpuClock(clock) {
  $('#cpu-clock').hidden = !clock;
  if (!clock) return;
  $('#cpu-clock-rows').replaceChildren(...cpuClockRows(clock).map(r => h('div', { class: 'task' },
    h('b', { text: `${r.mhz} MHz` }),
    h('span', { text: `${pct(r.permille)} · ${fmtDuration(Math.floor(r.ms / 1000))}` }))));
}

// Bytes as a Polish kB text with one decimal (1 kB = 1024 B).
var kbText = bytes => `${nf(bytes / 1024, 1)} kB`;

// Draws the flash write counter (flash_writes, espPlatform v0.19.0): the total line "Zapisy na flash: N op., X kB od
// startu" and one row per writer; hidden when the reply has no counter, the last values kept on a busy result.
function renderFlashWrites(fw) {
  if (fw && fw.busy) return;
  $('#flash-writes').hidden = !fw;
  if (!fw) return;
  setText('flash-writes-total', `Zapisy na flash: ${fw.total_ops} op., ${kbText(fw.total_bytes)} od startu`);
  $('#flash-writes-rows').replaceChildren(...(fw.writers || []).map(w => h('div', { class: 'task' },
    h('b', { text: w.name }),
    h('span', { text: `${w.ops} op., ${kbText(w.bytes)}` }))));
}

// Draws the CPU load per core and per task; a busy result (cpu.busy, Z-165) keeps the last values on the page.
// The clock times come with a busy result too (they do not depend on the load sampling); a busy result without them
// keeps the last ones.
function renderCpu(cpu) {
  if (!cpu.busy || cpu.clock) renderCpuClock(cpu.clock);
  if (cpu.busy) return;
  const cores = cpu.cores_permille || [];
  // Captions from the task layout of the board (cpu.cores[].label, 0.2.35); the HTML text stays without it.
  for (const c of cpu.cores || []) if (c.label && 1 >= c.core) setText(`cpu-core${c.core}-label`, c.label);
  // Empty "cpu": the panel samples only while the load is requested (Z-200), so the first answer after a pause
  // (hidden tab, slow or failed requests) has no result yet.  Show "–" and the reason, never an endless "pomiar…".
  $('#cpu-wait').hidden = cores.length > 0;
  for (const i of [0, 1]) {
    setText(`cpu-core${i}`, cores[i] === undefined ? '–' : pct(cores[i]));
    $(`#cpu-core${i}-bar`).style.width = cores[i] === undefined ? '0' : `${cores[i] / 10}%`;
  }
  if (cpu.window_ms) setText('cpu-window', nf(cpu.window_ms / 1000, 1));
  $('#cpu-tasks').replaceChildren(...(cpu.tasks || []).map(t => h('div', { class: 'task' },
    h('b', { text: t.name }),
    h('span', { text: cpuTaskPlace(t) + ` · ${pct(t.permille)}` }))));
}

// Compact place of a task on the „Procesor” card: FreeRTOS priority and core, e.g. „p5 · r0” (0.5.10, Z-770);
// a task without affinity „p1 · dowolny”, an older firmware without `prio` only the core.
function cpuTaskPlace(t) {
  const core = 0 > t.core ? 'dowolny' : `r${t.core}`;
  return t.prio === undefined ? core : `p${t.prio} · ${core}`;
}

// Takes one /api/status document `s` as the panel's current state and redraws its tabs: the one path of a polled and
// of a pushed document (status_push.js).
function applyStatus(s) {
  checkAuthAfterRestart(lastStatus && lastStatus.device ? lastStatus.device.uptime_s : null, s.device.uptime_s);
  applyBoard(s.board);
  lastStatus = s;
  lastOkAt = Date.now();
  statusFails = 0;
  movedHint = null;
  // The panel still answers for a moment after it accepted sleep; once woken it starts anew (small uptime).
  if (sleepingSince && (Date.now() - sleepingSince) / 1000 > s.device.uptime_s) sleepingSince = null;
  renderStatus(s);
}

// Redraws the header, the overall state and the plugin views after an answer or a failure.
function renderStatusFrame() {
  renderDevice();
  renderHero();
  if (typeof pluginsDisplayChanged === 'function') pluginsDisplayChanged();
}

// Fetches /api/status and redraws; repeats with back-off after failures, pauses while hidden.
async function pollStatus() {
  clearTimeout(statusTimer);
  statusTimer = null;
  // Resumed by visibilitychange, after an operation, or when the first password is set (auth.js applyAuthMode):
  // before it the panel answers /api/status with 401 (R04-11).
  if (holdPolling || document.hidden || authMode === 'setup') return;
  await loadFaultCatalog();
  try {
    applyStatus(await api('/api/status'));
  } catch {
    statusFails++;
  }
  try {
    renderStatusFrame();
  } finally {
    scheduleStatusPoll();
  }
}

// Arms the next status poll (pollStatus) unless polling is held or the page is hidden; a drawing error of the frame
// never stops it (R-16).
function scheduleStatusPoll() {
  if (!holdPolling && !document.hidden) {
    // Without a CPU result the next request comes after one sampling window (CPU_RETRY_MS), not after the full
    // period: the panel stops sampling 10 s after the last request, so slow polling would never see a result.
    // Once per gap: a panel that never measures (timer failed) must not be polled every 2.5 s.
    const cpuMissing = !statusFails && lastStatus && !((lastStatus.cpu || {}).cores_permille || []).length;
    const quick = cpuMissing && !cpuRetried;
    cpuRetried = cpuMissing;
    const delay = statusFails ? Math.min(STATUS_BACKOFF_MAX_MS, STATUS_PERIOD_MS * 2 ** (statusFails - 1))
      : (quick ? CPU_RETRY_MS : STATUS_PERIOD_MS);
    statusTimer = setTimeout(pollStatus, delay);
  }
}

// Waits until the panel has restarted: its uptime must drop below the uptime before the restart plus
// the time that passed (the old firmware still answers right after the restart request).  Returns
// true when the panel is back within RESTART_WAIT_MS.
async function waitForRestart(onTick) {
  const prevUptime = lastStatus && lastStatus.device ? lastStatus.device.uptime_s : null;
  const t0 = Date.now();
  holdPolling = true;
  clearTimeout(statusTimer);
  try {
    while (Date.now() - t0 < RESTART_WAIT_MS) {
      await new Promise(r => setTimeout(r, RESTART_PROBE_MS));
      if (onTick) onTick(Math.round((Date.now() - t0) / 1000));
      try {
        const s = await api('/api/status', { timeout: 3000 });
        const elapsed = (Date.now() - t0) / 1000;
        if (prevUptime === null || s.device.uptime_s + 1 < prevUptime + elapsed) {
          lastStatus = s;
          lastOkAt = Date.now();
          statusFails = 0;
          renderStatus(s);
          // The restart ended every session: the header must not keep „Administrator” (R04-15).
          checkAuth();
          return true;
        }
      } catch {
        statusFails = Math.max(statusFails, 1);
        renderDevice();
      }
    }
    return false;
  } finally {
    holdPolling = false;
    pollStatus();
  }
}

// ---------------------------------------------------------------- zasilanie

// Sends a power action (screen off, wake, deep sleep after a confirmation; without a wake source it explains
// the refusal instead) and shows the result.
async function powerAction(action, btn) {
  if (action === 'deep_sleep') {
    if (!configLoaded) await loadConfig(true);
    const timer = configLoaded && configLoaded.wake_interval_s;
    const wake = wakeText(lastStatus, timer);
    if (!wake && configLoaded) {
      // The firmware refuses deep sleep without a wake source; say why and where to set the timer.
      const go = await ask({
        title: 'openClu nie może zasnąć',
        body: ['Nic by go nie obudziło: dotyk ekranu nie działa, a budzenie timerem jest wyłączone.',
          'Ustaw „Budź openClu co” w „Ustawienia” › „Zasilanie”.'],
        ok: 'Ustawienia zasilania',
      });
      if (go) gotoSettings('g-power', 'wake_interval_s');
      return;
    }
    const net = hasFeature('wifi') ? 'Wi-Fi' : 'sieć';
    const off = displayState(lastStatus) === 'none' ? net : `ekran i ${net}`;
    const ok = await ask({
      title: 'Uśpić openClu?',
      body: [
        `W uśpieniu openClu wyłącza ${off} – ta strona przestanie odpowiadać i nie da się go stąd obudzić.`,
        wake,
      ].filter(Boolean),
      ok: 'Uśpij',
    });
    if (!ok) return;
  }
  btn.disabled = true;
  try {
    const r = await api('/api/power', { method: 'POST', body: { action } });
    const res = r && r.result;
    if (res === 'accepted' && action === 'deep_sleep') {
      sleepingSince = new Date();
      toast('openClu usypia się.');
    } else if (res === 'accepted') {
      toast(action === 'wake' ? 'Ekran włączony.' : 'Ekran wygaszony.');
    } else {
      toast(POWER_RESULTS[res] || `Odrzucone: ${res}`, res === 'already' ? '' : 'err');
    }
  } catch (e) {
    toast('Nie udało się: ' + e.message, 'err');
  } finally {
    btn.disabled = false;
    pollStatus();
  }
}
