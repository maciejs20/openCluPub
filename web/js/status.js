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
var ethDownSince = 0;       // when this page first saw the Ethernet uplink without a link (ms), 0 = link up
// Polish names of the links of /api/status net.links.
// Line of the service mode (state block and attention list).
var SERVICE_TEXT = 'openClu czeka na konfigurację sieci. emulacja CLU, wtyczki i MQTT nie działają, ' +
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

// LED level and text of the Wi-Fi station link `l` (see linkState).
function staLinkState(l, net) {
  const dbm = `${l.rssi}\u00a0dBm`.replace('-', '\u2212');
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
  const st = screenState();
  $('.mark').classList.toggle('lit', st === 'active');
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
    return [bars <= 1 ? 'warn' : 'ok', net.rssi === undefined ? 'Wi-Fi' : `Wi-Fi ${net.rssi} dBm`];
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
  if (g.lua && g.lua.indexOf('zaślepki') === 0) return ['warn', name + ': zaślepki'];
  if (missingModules(g.lua) > 0) return ['warn', name + ': moduły spoza listy'];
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

// Number of module objects off the panel's module list from the Lua load text ("moduły spoza listy N", or
// "zaślepki K, spoza listy N" together with stubs),
// 0 when the text does not name any.
function missingModules(lua) {
  const m = /spoza listy (\d+)/.exec(lua || '');
  return m ? Number(m[1]) : 0;
}

// Polish text of the sleep inhibit mask.
function inhibitText(mask) {
  const named = INHIBIT_NAMES.filter(([bit]) => mask & bit).map(([, n]) => n);
  const unknownBits = [];
  for (const [bit] of INHIBIT_NAMES) {
    mask &= ~bit;
  }
  if (mask !== 0) {
    unknownBits.push(String(mask));
  }
  return [...named, ...unknownBits].join(', ');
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
  if (pw.inhibit) line.push(`Usypianie wstrzymane: ${inhibitText(pw.inhibit)}.`);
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
  selectTab('settings');
  const g = document.getElementById(groupId);
  if (g) g.scrollIntoView({ behavior: 'smooth', block: 'start' });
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

// GATE identity whose first RS485 bus is missing or failed to start (the panel keeps it enabled, Z-551): the GATE
// ModbusRTU objects have no line to use.
function gateIssues(s) {
  if (!isGate(s)) return [];
  const bus = (s.rs485 || [])[0];
  if (bus && bus.state !== 'driver_error' && bus.state !== 'pin_conflict') return [];
  return [{ level: 'err', title: 'Bramka Modbus bez magistrali RS485',
    text: bus ? 'Magistrala RS485 rs485-1 nie wystartowała – sprawdź jej piny.'
      : 'Płytka nie ma magistrali RS485 rs485-1 – dodaj ją na zakładce Płytka.',
    action: { label: 'Płytka', run: () => selectTab('board') } }];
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

// Hardware items of the attention list: safe mode, a failed screen and the broken hardware parts (without a screen
// the display, touch and ui are not faults; a failed screen has its own item).
function panelHardwareIssues(s) {
  const dev = s.device || {};
  const hw = s.hw || {};
  const disp = displayState(s);
  const out = [];
  const sm = dev.safe_mode || {};
  if (sm.active) {
    out.push({ level: 'err', title: sm.level === 'rescue' ? 'Tryb ratunkowy' : 'Tryb awaryjny', text: safeModeText(sm),
      action: { label: 'Otwórz serwis', run: () => selectTab('system') } });
  }
  const skip = disp === 'none' ? ['display', 'touch', 'ui'] : (disp === 'failed' ? ['display', 'ui'] : []);
  if (disp === 'failed' && !(sm.disabled || []).includes('ui')) {
    out.push({ level: 'err', title: 'Ekran nie działa',
      text: 'Sterownik ekranu albo zadanie interfejsu nie wystartowało. ' +
        'openClu działa bez ekranu – autotest poda szczegóły.',
      action: { label: 'Autotest', run: () => { selectTab('system'); runSelftest(); } } });
  }
  const broken = [['display', 'wyświetlacz'], ['touch', 'dotyk'], ['i2c', 'magistrala I²C'],
    ['expander', 'ekspander'], ['rtc', 'zegar RTC'], ['ui', 'interfejs']]
    .filter(([k]) => hw[k] === false && !skip.includes(k)).map(([, n]) => n);
  if (broken.length) {
    out.push({ level: 'err', title: 'Usterka sprzętu',
      text: `Nie działa: ${broken.join(', ')}. Uruchom autotest, aby poznać szczegóły.`,
      action: { label: 'Autotest', run: () => { selectTab('system'); runSelftest(); } } });
  }
  // LVGL pool of the screen without room (hw.ui_memory_low): a new screen view may fail to build.
  if (hw.ui_memory_low === true && !skip.includes('ui')) {
    out.push({ level: 'warn', title: 'Brak pamięci na ekran',
      text: 'Pula pamięci interfejsu ekranu jest pełna albo nie udało się jej powiększyć. ' +
        'Kolejny widok ekranu może się nie zbudować; openClu ponawia próbę co 10 s.' });
  }
  // A working board RTC without a valid time is a warning, not a fault (operator 2026-10-23): it clears after the
  // next SNTP sync or SetDateTime.
  if (hw.rtc === true && hw.rtc_time_valid === false) {
    out.push({ level: 'warn', title: 'Zegar RTC bez ważnego czasu',
      text: 'Układ działa, ale nie ma ważnego czasu (pierwsze uruchomienie, brak baterii albo czas odrzucony). ' +
        'Czeka na synchronizację NTP lub SetDateTime.' });
  }
  return out;
}

// Device state items of the attention list, in list order (table-driven, Z-579); `s` is the whole status.
const OPENCLU_STATE_RULES = [
  // Frame switches the screen did not confirm in time (display.switch_late, Z-200); shown only when > 0.
  {
    on: (s) => (s.display || {}).switch_late > 0,
    item: (s) => {
      const ds = s.display;
      const ms = String(Math.round((ds.render_us_max || 0) / 100) / 10).replace('.', ',');
      return { level: 'warn', title: 'Ekran: spóźnione przełączenia klatek',
        text: `${ds.switch_late} od startu. Najdłuższe rysowanie klatki ${ms} ms, ` +
          `największy obszar ${ds.area_px_max || 0} px, pełnych klatek ${ds.full_frames || 0}.` };
    },
  },
  // Stored settings that could not be read (corrupt, or from a newer firmware): defaults run, the record is kept.
  {
    on: (s) => (s.device || {}).config_unreadable,
    item: () => ({ level: 'warn', title: 'Nie udało się odczytać zapisanych ustawień',
      text: 'openClu działa na ustawieniach domyślnych, a Secret Key jest wyliczony z adresu MAC. Zapisz ustawienia, '
        + 'żeby je zachować – zapis zastąpi nieczytelne ustawienia.',
      action: { label: 'Ustawienia', run: () => gotoSettings('g-grenton', 'clu_pass') } }),
  },
  // NVS erased under existing files at this start (Z-870): settings and keys were lost.
  {
    on: (s) => (s.config || {}).nvs_erased,
    item: () => ({ level: 'err', title: 'Ustawienia zostały skasowane przy starcie',
      text: 'Pamięć ustawień (NVS) została wyczyszczona, pliki zostały zachowane. openClu działa na ustawieniach '
        + 'domyślnych z nowym Secret Key – ustaw sieć, hasło i dodaj CLU w Object Managerze ponownie.',
      action: { label: 'Ustawienia', run: () => gotoSettings() } }),
  },
  // Few free NVS entries (Z-870): a settings save may fail.
  {
    on: (s) => (s.config || {}).nvs_low,
    item: () => ({ level: 'warn', title: 'Mało wolnego miejsca w pamięci ustawień (NVS)',
      text: 'Zapis ustawień może się nie udać. Sprawdź stronę Pamięć.' }),
  },
  // Stored settings fields that failed validation run on their defaults until the next save (Z-870).
  {
    on: (s) => ((s.config || {}).fields_reset || []).length > 0,
    item: (s) => ({ level: 'warn', title: 'Część zapisanych ustawień zastąpiono domyślnymi',
      text: 'Nieprawidłowe pola: ' + s.config.fields_reset.join(', ') + '. Pozostałe ustawienia zostały zachowane. '
        + 'Sprawdź te pola i zapisz ustawienia.',
      action: { label: 'Ustawienia', run: () => gotoSettings() } }),
  },
  // The storage partition did not mount (Z-864): no Grenton files, plugin files or Storage.
  {
    on: (s) => (s.device || {}).storage_mounted === false,
    item: (s) => ({ level: 'err', title: 'Pamięć plików niedostępna',
      text: 'Partycja plików nie zamontowała się: brak skryptów CLU, plików wtyczek i wartości Storage. '
        + (STORAGE_FAULT_TEXT[(s.device || {}).storage_fault] || STORAGE_FAULT_TEXT.other) }),
  },
  // An existing file did not open because the descriptor table was full (Z-881): files may look missing.
  {
    on: (s) => ((s.device || {}).fs_fd_exhausted || 0) > 0,
    item: (s) => ({ level: 'err', title: 'Zabrakło deskryptorów plików',
      text: `Od startu ${s.device.fs_fd_exhausted} razy nie dało się otworzyć istniejącego pliku, bo wszystkie `
        + 'deskryptory plików były zajęte (nieudanych otwarć łącznie: ' + s.device.fs_open_failures + '). '
        + 'Tabela deskryptorów jest w logu. Uruchom openClu ponownie.' }),
  },
  {
    on: (s) => (s.device || {}).ota_pending,
    item: () => ({ level: 'warn', title: 'Nowy firmware czeka na potwierdzenie',
      text: 'Nie wyłączaj i nie restartuj openClu przez około minutę.' }),
  },
  {
    on: (s) => (s.diag || {}).prev,
    item: (s) => ({ level: 'warn', title: 'Ostatni restart był awarią',
      text: resetName((s.device || {}).reset_reason) +
      (s.diag.crash_streak > 1 ? ` – ${s.diag.crash_streak} awarii z rzędu.` : '.') }),
  },
  {
    on: (s) => s.web && s.web.json_overflow > 0,
    item: (s) => ({ level: 'warn', title: 'Odpowiedzi strony odrzucone z braku pamięci',
      text: `${s.web.json_overflow} od startu. openClu odpowiedział błędem zamiast niepełnych danych; ` +
        'sprawdź pamięć.' }),
  },
  {
    on: (s) => s.web && s.web.json_nomem > 0,
    item: (s) => ({ level: 'warn', title: 'Zapytania odrzucone z braku pamięci',
      text: `${s.web.json_nomem} od startu. openClu nie zmieścił przesłanych danych w pamięci; ` +
        'sprawdź pamięć i spróbuj ponownie.' }),
  },
  {
    on: (s) => s.web && s.web.auth_refused > 0,
    item: (s) => ({ level: 'info', title: 'Odrzucone zmiany bez logowania',
      text: `${s.web.auth_refused} od startu (brak lub złe hasło albo zapytanie z innej strony).` }),
  },
  // Wrong admin passwords and locked logins since start (Z-872, Z-915).
  {
    on: (s) => s.web && (s.web.auth_failed > 0 || s.web.auth_locked > 0),
    item: (s) => ({ level: s.web.auth_locked > 0 ? 'warn' : 'info', title: 'Błędne hasła administratora',
      text: `${s.web.auth_failed} błędnych prób logowania od startu, ${s.web.auth_locked} zablokowane logowania `
        + 'po 5 błędach.' }),
  },
  {
    on: (s) => s.coredump && s.coredump.present,
    item: () => ({ level: 'warn', title: 'Zapisany zrzut pamięci z awarii',
      text: 'Przyda się do analizy przyczyny. Pobierz go, potem usuń.',
      action: { label: 'Otwórz serwis', run: () => selectTab('system') } }),
  },
];

// Network, clock and system log items of the attention list, after the network issues of netIssues().
const OPENCLU_NET_RULES = [
  {
    on: (s, net) => net.mode === 'ap' && net.uplink !== 'eth',
    item: () => ({ level: 'warn', title: 'openClu nie jest w sieci Wi-Fi',
      text: 'Działa jako punkt dostępowy do konfiguracji.',
      action: { label: 'Wybierz sieć', run: () => gotoSettings('g-wifi', 'wifi_ssid') } }),
  },
  // Only when the panel is not an access point (the two were one if / else if).
  {
    on: (s, net) => !(net.mode === 'ap' && net.uplink !== 'eth') && (net.mode === 'sta' || net.mode === 'eth') &&
      s.time && !s.time.synced,
    item: () => ({ level: 'warn', title: 'Zegar nie jest zsynchronizowany',
      text: 'Sprawdź serwer czasu w projekcie Object Managera (cecha NTPServer CLU) i dostęp openClu do ' +
        'internetu.' }),
  },
  {
    on: (s) => (s.diag || {}).log_idf_raw > 0,
    item: (s) => ({ level: 'warn', title: 'Komunikaty systemu bez formatowania',
      text: `${s.diag.log_idf_raw} komunikatów ESP-IDF zapisano jako surowy wzorzec – ` +
        'zadanie miało za mało wolnego stosu. Zachowaj dziennik i zgłoś problem.' }),
  },
  {
    on: (s) => (s.diag || {}).heap_low,
    item: (s) => ({ level: 'warn', title: 'Mało wolnej pamięci RAM',
      text: heapLowText(s.memory || {}) + 'openClu może działać niestabilnie. Zachowaj dziennik i ' +
        'zgłoś problem.' }),
  },
  {
    on: (s) => lowStackTasks(s).length > 0,
    item: (s) => ({ level: 'warn', title: 'Mało wolnego stosu zadania',
      text: lowStackTasks(s).map(t => `${t.name} ${fmtBytes(t.stack_free)}`).join(', ')
        + ` (próg ${fmtBytes((s.memory || {}).stack_limit || 0)}). Zadanie może się zawiesić – `
        + 'zachowaj dziennik i zgłoś problem.' }),
  },
];

// The tasks of a status whose stack is below the board threshold (tasks[].stack_low, LITE 4c).
function lowStackTasks(s) {
  return (s.tasks || []).filter(t => t.stack_low);
}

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
// Areas: "panel" (device, network, hardware), "grenton" and "plugins"; the last two only from an image with the CLU
// emulation (a tfbus image has no "grenton" section).
function attentionItems(s) {
  const net = s.net || {};
  const out = panelHardwareIssues(s);
  addRules(out, OPENCLU_STATE_RULES, s);
  out.push(...netIssues(net), ...portalIssues(s));
  addRules(out, OPENCLU_NET_RULES, s, net);
  out.push(...assetsIssues(s.assets), ...skinBgIssues(s.skin_bg), ...boardIssues(s.board));
  for (const item of out) item.area = 'panel';
  out.push(...inArea(tfbusIssues(s.tfbus), 'tfbus'));
  if (!s.clu) return out;
  const grenton = s.clu;
  return out.concat(
    inArea(boardResourceIssues(s.board_resources), 'plugins'),
    inArea(gateIssues(s), 'clu'),
    inArea(overflowIssues(s.clu), 'clu'),
    inArea(grentonIssues(grenton, net, s.memory || {}), 'clu'),
    inArea(pluginIssues(s.plugins || {}, grenton), 'plugins'),
    // mqtt.js is embedded only with the mqtt feature (not on LITE, Z-935 D1).
    inArea(typeof mqttIssues === 'function' ? mqttIssues(s.mqtt) : [], 'plugins'),
    inArea(oneWireIssues(s.onewire), 'plugins'),
    inArea(rs485Issues(s.rs485), 'plugins'),
    inArea(modbusIssues(s.modbus), 'plugins'));
}

// ---------------------------------------------------------------- TF-Bus module

// Polish texts of the TF-Bus anomalies of /api/status tfbus.anomalies (docs/api.md): [level, title, text].
var TFBUS_ANOMALIES = {
  not_started: ['err', 'Moduł TF-Bus nie wystartował',
    'openClu nie obsługuje magistrali. Przyczyna w /health/ready i w dzienniku (tfbus).'],
  uart_failed: ['err', 'UART magistrali TF-Bus nie wystartował',
    'openClu nie odbiera magistrali. Szczegóły w dzienniku (tfbus).'],
  guard_tripped: ['err', 'Zadziałało zabezpieczenie nadawania TF-Bus',
    'Nadawanie trwało za długo: linia DE jest trzymana w stanie niskim i openClu nic nie wysyła. ' +
    'Odblokuj nadawanie w karcie Moduł TF-Bus albo uruchom openClu ponownie.'],
  no_clu: ['warn', 'Brak odpytywania przez CLU', 'openClu ma adres, ale CLU nie odpytało go od ponad 5 s.'],
  address_lost: ['warn', 'Moduł TF-Bus stracił adres', 'Adres nadany przez CLU został utracony co najmniej raz.'],
  xor_rising: ['warn', 'Przybywa błędów XOR na TF-Bus', 'W ciągu ostatniej minuty przyszły ramki z błędną sumą XOR.'],
  latency_high: ['warn', 'Zbyt wolna odpowiedź na TF-Bus', 'Odpowiedź zaczęła się 15 ms lub później po zapytaniu.'],
  replies_late: ['warn', 'Odpowiedzi modułu za późno – CLU widzi moduł jako odłączony',
    'W ciągu ostatniej minuty odpowiedź nie zmieściła się w oknie 15 ms i nie została wysłana.'],
  stale_requests: ['warn', 'Zapytania CLU przeterminowane na TF-Bus',
    'W ciągu ostatniej minuty openClu pominął zapytania, za którymi czekały już kolejne bajty; CLU je powtarza.'],
  line_errors: ['warn', 'Błędy linii TF-Bus',
    'W ciągu ostatniej minuty wystąpiły błędy ramki, parzystości lub przerwy na linii. ' +
    'Sprawdź okablowanie i prędkość.'],
  fifo_overflows: ['warn', 'Przepełnienie odbioru TF-Bus',
    'W ciągu ostatniej minuty bufor odbioru UART się przepełnił i część bajtów przepadła.'],
  no_memory: ['err', 'Brak pamięci na model modułu TF-Bus',
    'Model modułu nie dostał pamięci, więc UART nie wystartował i openClu nie odbiera magistrali. ' +
    'Uruchom openClu ponownie.'],
  config_missing: ['warn', 'SmartPanel nie dostał konfiguracji z CLU',
    'Czas oczekiwania na konfigurację minął; openClu działa na kopii zapisanej wcześniej (może być pusta). ' +
    'Wyślij konfigurację z Object Managera.'],
  copy_write_failed: ['warn', 'Nie zapisano kopii konfiguracji SmartPanelu',
    'Ostatni zapis kopii (NVS) się nie udał; bez CLU openClu użyje poprzedniej kopii. ' +
    'Szczegóły w dzienniku (tfbus).'],
  input_dropped: ['warn', 'Ekran SmartPanelu zgubił dotknięcie',
    'Kolejka dotknięć do modelu modułu była pełna; co najmniej jedno naciśnięcie nie dotarło do modułu.'],
  screen_no_snapshot: ['err', 'Ekran SmartPanelu nie dostał obrazu',
    'Model modułu nie podał obrazu ekranu w czasie startu; ekran pokazuje widok serwisowy. ' +
    'Szczegóły w dzienniku (tfbus).'],
  uart_errors: ['warn', 'Błędy UART magistrali TF-Bus',
    'UART nie przyjął całej ramki odpowiedzi albo nie wyczyścił własnego echa. ' +
    'Szczegóły w dzienniku (tfbus).'],
};

// Polish names of the TF-Bus link modes (tfbus.mode).
var TFBUS_MODES = {
  listen: 'nasłuch (bez nadawania)', unaddressed: 'bez adresu', addressed: 'z adresem',
  no_clu: 'brak CLU (NO CLU)',
};

// Object Manager names of the TF-Bus module types (tfbus.type, the tfbus_module setting).
var TFBUS_TYPES = { smartpanel: 'SMART_PANEL_FM_4', io_din8: 'IO_MODULE_DIN_8', din_mini: 'DIGITAL_INPUT_MINI_FM' };

// Attention items of the TF-Bus anomalies; none without the tfbus object (other images).
function tfbusIssues(t) {
  if (!t) return [];
  return (t.anomalies || []).map(a => {
    const row = TFBUS_ANOMALIES[a] || ['warn', 'Nieprawidłowość TF-Bus', a];
    return { level: row[0], title: row[1], text: row[2] };
  });
}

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

// Attention item for services that could not get an lwIP socket (net.sockets.services[].failures > 0).
function socketIssues(sk) {
  const failed = ((sk && sk.services) || []).filter((e) => e.failures > 0);
  if (!failed.length) return [];
  const list = failed.map((e) => `${SOCKET_SERVICE_NAMES[e.name] || e.name} (${e.failures}×)`).join(', ');
  return [{ level: 'warn', title: 'Brak wolnego gniazda sieciowego',
    text: `Usługa nie dostała gniazda: ${list}. W użyciu ${sk.used} z ${sk.max} gniazd.` }];
}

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

// Attention items of the startupPortal registration: a refused or failed registration, a host name or address the
// portal cannot take (warnings), a portal not found (information); none while it is off, waiting or working.
function portalIssues(s) {
  const go = { label: 'Ustawienia portalu', run: () => gotoSettings('g-portal', 'portal_url') };
  const cause = portalCause(s.portalHttp);
  switch (s.portalState) {
  case 'rejected':
    return [{ level: 'warn', title: 'Portal odrzucił rejestrację openClu',
      text: `Odpowiedź ${cause}: sprawdź token i sieci dozwolone w portalu. Następna próba za 5 min.`,
      action: go }];
  case 'error':
    return [{ level: 'warn', title: 'Rejestracja w portalu nie powiodła się',
      text: `${cause || 'Błąd'}. openClu ponawia próby coraz rzadziej (do 5 min).`, action: go }];
  case 'bad_slug':
    return [{ level: 'warn', title: 'Nazwa openClu nie pasuje do portalu',
      text: 'Portal przyjmuje tylko małe litery, cyfry i „-” (do 31 znaków), na początku litera lub cyfra.',
      action: { label: 'Nazwa openClu', run: () => gotoSettings('g-wifi', 'hostname') } }];
  case 'bad_address':
    return [{ level: 'warn', title: 'Adres openClu spoza sieci lokalnej',
      text: 'Portal przyjmuje tylko adresy 10.x, 172.16–31.x i 192.168.x – openClu się nie rejestruje.' }];
  case 'not_found':
    return [{ level: 'info', title: 'Nie znaleziono portalu',
      text: 'Ani stała nazwa portalu, ani mDNS nie wskazały startupPortal. '
        + 'Wpisz adres portalu albo wyłącz rejestrację.',
      action: go }];
  default:
    return [];
  }
}

// Irregularities of the network uplink for the attention list: service mode, an Ethernet PHY that did not answer,
// an unstable Ethernet link that needs a power cycle (Z-747), Ethernet uplink without a link (the minutes counted
// from when this page first saw it) or without an address, and services without a socket.
function netIssues(net) {
  const out = socketIssues(net.sockets);
  if (net.service_mode) {
    out.push({ level: 'warn', title: 'Tryb serwisowy',
      text: SERVICE_TEXT });
  }
  const eth = findLink(net, 'eth');
  if (eth.fault === 'phy_not_found') {
    out.push({ level: 'err', title: 'Ethernet: brak układu PHY',
      text: 'Sterownik Ethernet nie uruchomił się: układ PHY nie odpowiada. openClu działa bez ' +
        'sieci przewodowej.' });
    return out;
  }
  if (eth.phy_unstable) {
    out.push({ level: 'err', title: 'Ethernet: łącze niestabilne – wyłącz i włącz zasilanie płyty',
      text: 'Łącze Ethernet zanika z błędami sygnału. Tak dzieje się po wgraniu programu przez USB albo po ' +
        'naciśnięciu przycisku RST; pomaga tylko odłączenie zasilania płyty na kilka sekund.' });
  }
  const down = net.uplink === 'eth' && eth.state === 'down';
  if (!down) ethDownSince = 0;
  else if (!ethDownSince) ethDownSince = Date.now();
  if (down) {
    const min = Math.max(1, Math.ceil((Date.now() - ethDownSince) / 60000));
    out.push({ level: 'err', title: 'Ethernet: brak kabla',
      text: `Łącze Ethernet nie ma sygnału od ${min}\u00a0min. Sprawdź kabel i przełącznik.` });
  } else if (net.uplink === 'eth' && (eth.state === 'no_ip' || (eth.state === 'up' && !eth.has_ip))) {
    out.push({ level: 'warn', title: 'Ethernet bez adresu IP', text: 'Kabel podłączony, serwer DHCP nie odpowiada.',
      action: { label: 'Ustawienia', run: () => gotoSettings('g-wifi', 'ip_mode') } });
  }
  return out;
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
    'w Serwis → Aktualizacja firmware albo przez USB.',
  damaged: 'Część danych na partycji assets jest uszkodzona i nie jest używana – wgraj bin/assets.bin ponownie.',
  incomplete: 'Brak czcionki albo czcionka z innej wersji firmware – wgraj bin/assets.bin z tej samej kompilacji.',
  updating: 'Trwa wgrywanie bin/assets.bin – do jego końca ekran SmartPanela ma zwykłą czcionkę ' +
    'i jednolite tło.',
};

// Dashboard entry of the assets partition (fonts and skins, D-47): one warning when the start check was not
// "ok", with the state text, the image error, the version and the first bad entry; none before the check.
function assetsIssues(a) {
  if (!a || a.state === 'ok' || a.state === 'not_checked') return [];
  let text = ASSETS_STATE_TEXT[a.state] || ('Stan: ' + a.state + '.');
  if (a.state === 'invalid') {
    text += ' Błąd obrazu: ' + a.error + (a.error === 'bad_version'
      ? ' (wersja ' + a.version + ', firmware oczekuje ' + a.version_expected + ')' : '') + '.';
  }
  if (a.first_bad) text += ' Pierwszy błędny wpis: ' + a.first_bad + '.';
  text += ' Czcionki OLED w wysokiej rozdzielczości: ' + a.fonts + ' z 3, skórki: ' + a.skins +
    '. openClu działa, ekran SmartPanela ma zwykłą czcionkę i jednolite tło.';
  return [{ level: 'warn', title: 'Brak czcionek i skórek SmartPanela', text, area: 'panel' }];
}

// Causes of a failed SmartPanel skin background load (/api/status skin_bg.error, Z-201).
const SKIN_BG_ERROR_TEXT = {
  no_memory: 'brak pamięci PSRAM na tło',
  read_failed: 'odczyt obrazu z partycji assets nie zgadza się z sumą kontrolną',
  decode_failed: 'dekoder JPEG odrzucił obraz',
};

// Dashboard entry of the skin background (Z-201): a warning when the loader gave up (black background), a note
// while it retries; none when the background is shown or no image skin is requested.
function skinBgIssues(b) {
  if (!b || !b.skin || b.ready || b.error === 'none') return [];
  const cause = SKIN_BG_ERROR_TEXT[b.error] || b.error;
  if (b.failed) {
    return [{ level: 'warn', title: 'Tło skórki SmartPanela nie wczytało się', area: 'panel',
      text: 'Skórka ' + b.skin + ': ' + cause + ' (prób: ' + b.attempts + '). Ekran SmartPanela ma czarne tło. ' +
        'Wybierz skórkę ponownie w ustawieniach; jeśli błąd wraca, wgraj bin/assets.bin przez USB.' }];
  }
  return [{ level: 'info', title: 'Ponowne wczytywanie tła skórki', area: 'panel',
    text: 'Skórka ' + b.skin + ': ' + cause + ' (próba ' + b.attempts + '). openClu spróbuje ponownie.' }];
}

// Attention item of a voltage channel bound to an AnalogIN of another range: "GPIO34 (0–5 V) jest podpięte do AIN1
// modułu ANALOG_DIN (0–10 V). Podepnij do AIN5 albo AIN6." (ranges and the fitting inputs from the firmware).
function rangeIssue(b) {
  const pin = (b.target || '').replace(/^esp32\/gpio/, 'GPIO');
  const advice = ainAdvice(b.fit);
  return { level: 'warn', title: 'Zakres wejścia analogowego',
    text: `${pin} (0–${fmtVolts(b.channel_range)} V) jest podpięte do ${ainName(b.port)} modułu ANALOG_DIN ` +
      `(0–${b.port_range} V). ` + (advice ? `Podepnij do ${advice}.` : 'Zmień pełną skalę kanału.'),
    action: { label: 'Moduły', run: () => selectTab('modules') } };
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

// Irregularities of the PCF857x expanders and the own I2C buses (docs/clu-plugins.md 14).  Missing memory and an
// expander that does not answer are faults with the board action; the facts of such an expander are read once from
// the plugin state when missing.
function expanderIssues(p, open) {
  const out = [];
  const board = { label: 'Płytka', run: () => selectTab('board') };
  if (p.expanders_no_memory) {
    out.push({ level: 'err', title: 'Ekspandery bez pamięci',
      text: 'Zabrakło pamięci na stan ekspanderów PCF857x – część z nich nie działa i nie jest widoczna. ' +
        'Uruchom openClu ponownie.', action: board });
  }
  for (const e of p.expanders || []) {
    if (e.state === 'no_ack') {
      if (!expanderFacts[e.id] && !expFactsAsked) {
        expFactsAsked = true;
        api('/api/plugins/state').then(s => noteExpanderFacts(s.expanders)).catch(() => {});
      }
      out.push({ level: 'err', title: 'Ekspander nie odpowiada', text: noAckText(e), action: board });
      continue;
    }
    const text = EXPANDER_STATE_TEXT[e.state];
    if (!text) continue;
    out.push({ level: 'warn', title: 'Ekspander ' + e.id + ' nie działa',
      text: (e.name ? e.name + ': ' : '') + text + '.', action: open });
  }
  for (const b of p.i2c_buses || []) {
    if (!b.failed) continue;
    // A bus not started because its pins conflict (api i2c_buses[].pin_conflict, Z-874 A4-03).
    const why = b.pin_conflict
      ? 'Piny SDA/SCL są zajęte przez płytkę (funkcja nie w trybie GPIO) albo inną wtyczkę – '
        + 'zmień piny magistrali. '
      : 'Sprawdź piny SDA i SCL magistrali. ';
    out.push({ level: 'warn', title: 'Magistrala I2C ' + b.id + ' nie wystartowała',
      text: why + 'Ekspandery na niej są wyłączone.', action: open });
  }
  return out;
}

// Attention items of the Modbus channels (area "plugins"): the channel file not used, no memory for the channels,
// bound inputs without a valid answer, channels whose last request failed, port bindings that do not fit.
function modbusIssues(m) {
  const out = [];
  if (!m) return out;
  const plug = { label: 'Pokaż kanały Modbus', run: () => openPluginPane('mb-view') };
  const fail = { invalid: 'Plik kanałów jest błędny.', other_board: 'Plik kanałów pochodzi z innej płytki.',
    read_error: 'Nie udało się odczytać pliku kanałów.', no_files: 'Pamięć plików niedostępna.' }[m.config];
  if (fail) out.push({ level: 'warn', title: 'Kanały Modbus nie działają', text: fail, action: plug });
  if (m.no_memory) {
    out.push({ level: 'err', title: 'Kanały Modbus nie działają', text: 'Zabrakło pamięci na stan kanałów.' });
  }
  if (m.no_data > 0) {
    const names = typeof modbusNoDataNames === 'function' ? modbusNoDataNames() : [];
    out.push({ level: 'warn', title: 'Modbus: kanały bez odpowiedzi', action: plug,
      text: `${m.no_data} z ${m.channels} kanałów nie mają wartości` +
        (names.length ? ': ' + names.join(', ') : '.') });
  }
  if (m.failing > 0) {
    out.push({ level: 'warn', title: 'Błędy kanałów Modbus', action: plug,
      text: `${m.failing} kanał(y) z błędem ostatniego zapytania (od startu ${nf(m.errors)} błędów).` });
  }
  if (m.binding_issues > 0) {
    out.push({ level: 'warn', title: 'Błędne podpięcia kanałów Modbus', action: plug,
      text: `${m.binding_issues} port(y) wskazują kanał, którego nie ma albo który nie pasuje do portu.` });
  }
  return out;
}

// Polish texts of an RS485 bus that does not work (rs485[].state) and of its last error (rs485[].last_error).
const RS485_STATE = { driver_error: 'Sterownik UART nie wystartował.', pin_conflict: 'pin w konflikcie' };
const RS485_ERROR = {
  timeout: 'brak odpowiedzi', crc: 'błąd CRC', frame: 'błędna ramka', exception: 'wyjątek Modbus',
};
// An error younger than this (s) makes the transmission item a warning; older ones stay as information.
const RS485_RECENT_S = 600;

// Timeout counters of the previous status (bus id -> timeouts) and which buses grew since then; one step per new
// status list, so a redraw with the same status does not clear the growth.
var rs485Poll = { list: null, prev: {}, grown: {} };

// Bus ids whose `timeouts` grew since the previous status: { id: true }.  The first status grows nothing.
function rs485Growth(list) {
  if (list !== rs485Poll.list) {
    const prev = {};
    rs485Poll.grown = {};
    for (const b of list || []) {
      prev[b.id] = b.timeouts;
      if (rs485Poll.prev[b.id] !== undefined && b.timeouts > rs485Poll.prev[b.id]) rs485Poll.grown[b.id] = true;
    }
    rs485Poll.prev = prev;
    rs485Poll.list = list;
  }
  return rs485Poll.grown;
}

// Age text of a number of seconds for the RS485 items ("40 s", "2 min", "3 h").
function rs485Age(s) {
  if (s < 60) return `${s} s`;
  return s < 3600 ? `${Math.floor(s / 60)} min` : `${Math.floor(s / 3600)} h`;
}

// Attention items of the RS485 buses (area "plugins"): a bus that does not work (error); a GATE slave register map
// that could not be stored (error); timeouts that grew since
// the previous status (warning, action "Płytka"); otherwise the transmission errors since start (no answer, CRC,
// broken frames, Modbus exceptions) with the device and age of the last one.
function rs485Issues(list) {
  const out = [];
  const plug = { label: 'Źródła', run: () => selectTab('plugins') };
  const board = { label: 'Płytka', run: () => selectTab('board') };
  const grown = rs485Growth(list);
  for (const b of list || []) {
    if (RS485_STATE[b.state]) {
      out.push({ level: 'err', title: `RS485 ${b.id} nie działa`, text: RS485_STATE[b.state], action: board });
    }
    if (b.slave_map_failed) {
      out.push({ level: 'err', title: `RS485 ${b.id}: mapa rejestrów slave nie zapisana`,
        text: 'Brak pamięci na mapę rejestrów obiektów ModbusSlaveRTU – master Modbus ich nie odczyta.',
        action: board });
    }
    if (grown[b.id]) {
      out.push({ level: 'warn', title: `RS485 ${b.id}: brak odpowiedzi`,
        text: `${nf(b.timeouts)} zapytań bez odpowiedzi, ostatnie ${rs485Age(b.last_error_age_s || 0)} temu ` +
          `(urządzenie ${b.last_device}).`, action: board });
      continue;
    }
    if (b.last_error === 'none' || b.last_error === undefined) continue;
    // A recent error is a warning, an older one information.
    const recent = RS485_RECENT_S > b.last_error_age_s;
    out.push({ level: recent ? 'warn' : 'info', title: `RS485 ${b.id}: błędy transmisji`,
      text: `Od startu: ${b.timeouts} bez odpowiedzi, ${b.crc_errors} błędów CRC, ` +
        `${b.frame_errors} błędnych ramek, ` +
        `${b.exceptions} wyjątków Modbus. Ostatni: ${RS485_ERROR[b.last_error] || b.last_error} ` +
        `(urządzenie ${b.last_device}, ${b.last_error_age_s} s temu).`, action: plug });
  }
  return out;
}

// Irregularities of the plugins for the attention list and the „Źródła” section
// (docs/clu-plugins.md 5.3): plugin not started, unused plugin files, board file, unavailable
// channels, expanders and own I2C buses, binding issues and the input queue overflow.
function pluginIssues(p, g) {
  const out = [];
  const open = { label: 'Źródła', run: () => selectTab('plugins') };
  if (CONFIG_FAIL_TEXT[p.config]) {
    out.push({ level: 'err', title: 'Wtyczka ESP32 nie wystartowała',
      text: 'Konfiguracja /plugins/esp32.json: ' + CONFIG_FAIL_TEXT[p.config] + '. Kanały są wyłączone.',
      action: open });
  }
  for (const f of p.files || []) {
    out.push({ level: 'warn', title: 'Wtyczka ' + f.id + ' nie wystartowała',
      text: 'Plik /plugins/' + f.id + '.json: ' + (PLUGIN_FILE_TEXT[f.issue] || f.issue) + '. Plik zostaje na dysku.',
      action: open });
  }
  if (CONFIG_FAIL_TEXT[p.board_config]) {
    out.push({ level: 'warn', title: 'Funkcje płytki w trybie domyślnym',
      text: 'Konfiguracja płytki: ' + CONFIG_FAIL_TEXT[p.board_config] + '. Działają tryby domyślne.',
      action: open });
  }
  if (p.channels_unavailable > 0) {
    out.push({ level: 'warn', title: 'Kanał wtyczki niedostępny',
      text: 'Funkcja płytki zajmuje pin skonfigurowanego kanału. Takich kanałów: ' + p.channels_unavailable +
        '. Przełącz funkcję na gpio albo wyłącz kanał na stronie Źródła.',
      action: open });
  }
  if (p.adc_errors > 0) {
    out.push({ level: 'warn', title: 'Kalibracja ADC nie powiodła się',
      text: 'Kalibracja ADC nie powiodła się – kanał nie wysyła wartości. ' +
        'Kanałów napięciowych bez odczytu: ' +
        p.adc_errors + '.',
      action: open });
  }
  out.push(...expanderIssues(p, open));
  for (const b of p.binding_issues || []) {
    if (b.issue === 'range_mismatch') {
      out.push(rangeIssue(b));
      continue;
    }
    out.push({ level: 'warn', title: 'Błędne podpięcie portu ' + b.port,
      text: 'Moduł ' + b.sn + ', ' + b.port + ' → ' + b.target + ': ' +
        (BINDING_ISSUE_TEXT[b.issue] || b.issue) + '.',
      action: { label: 'Moduły', run: () => selectTab('modules') } });
  }
  const shown = (p.binding_issues || []).length;
  if (p.binding_issue_count > shown) {
    out.push({ level: 'warn', title: 'Więcej błędnych podpięć',
      text: 'Pozostałe: ' + (p.binding_issue_count - shown) + '.' });
  }
  if (p.sampler && p.sampler.missed > 0) {
    out.push({ level: 'warn', title: 'Pominięte próbki wejść pinów',
      text: 'Przerwa między odczytami wejść pinów przekroczyła ' +
        ((p.sampler.tolerance_ms || 0) + p.sampler.period_ms) + ' ms ' + p.sampler.missed + ' razy: zadanie ' +
        'cluplug nie nadążyło (ostatnio ' + p.sampler.last_late_ms + ' ms po terminie). ' +
        'Sprawdź obciążenie rdzenia 0.' });
  }
  if (g.port_input_overflow > 0) {
    out.push({ level: 'warn', title: 'Kolejka wejść portów przepełniona',
      text: 'Zdarzenia wejściowe z wtyczek zostały odrzucone. Przepełnienia: ' + g.port_input_overflow +
        '. Sprawdź obciążenie zadania clu.' });
  }
  if (g.port_updates_lost > 0) {
    out.push({ level: 'warn', title: 'Utracone zmiany wyjść modułów',
      text: 'Zmiany wyjść i wejść modułów czekające na zajętą blokadę portów nie zmieściły się ' +
        'w kolejce: ' + g.port_updates_lost + '. Wyjście może pokazywać starą wartość do następnej ' +
        'zmiany. Sprawdź obciążenie zadania clu.' });
  }
  return out;
}

// One state chip: `level` "ok", "warn" or "bad" (fault), a name and its state.
function stateChip(level, name, state) {
  return h('li', { class: level === 'ok' ? '' : level }, name, h('span', { text: state }));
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
  $('#p-chips').replaceChildren(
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
  );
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
  1: 'panel nie zastosował ustawień adresu',
  2: 'zapisany adres jest nieczytelny'
};

// Module list anomalies of the Grenton snapshot (MD-1): a devices.json the panel could not use (it runs the default
// list and the next save overwrites the file), 1-Wire sensors removed at start, a skipped outputs refresh and object
// state without memory.  Appends to `out`.
function deviceListIssues(g, out) {
  const modules = { label: 'Moduły', run: () => selectTab('modules') };
  if (g.devices_file_rejected) {
    out.push({ level: 'err', title: 'Lista modułów z pliku odrzucona',
      text: 'Powód: ' + (g.devices_file_reason || 'nieznany') + '. openClu używa domyślnej listy; następny zapis '
        + 'w zakładce Moduły nadpisze plik.', action: modules });
  }
  if (g.devices_file_read_error) {
    out.push({ level: 'err', title: 'Nie odczytano zapisanej listy modułów',
      text: 'Powód: ' + (g.devices_file_reason || 'nieznany') + '. openClu używa domyślnej listy; plik pozostaje '
        + 'nienaruszony, a zapis listy jest zablokowany. Uruchom openClu ponownie.', action: modules });
  }
  if (g.sensors_dropped > 0) {
    out.push({ level: 'warn', title: 'Usunięto czujniki 1-Wire bez modułu-huba: ' + g.sensors_dropped,
      text: 'Żaden moduł-hub nie miał miejsca. Sprawdź listę i zapisz ją.', action: modules });
  }
  if (g.bindings_dropped > 0) {
    out.push({ level: 'warn',
      title: 'Po aktualizacji odpięto ' + g.bindings_dropped + ' źródeł od modułu wbudowanego – '
        + 'podłącz je do nowego modułu',
      text: 'Kanały tych źródeł zostały w ustawieniach wtyczek. Szczegóły w logu.', action: modules });
  }
  if (g.outputs_refresh_skipped) {
    out.push({ level: 'warn', title: 'Wyjścia modułów nieodświeżone',
      text: 'Zabrakło pamięci na nowy stan wyjść; zostały poprzednie.' });
  }
  if (g.object_alloc_failed) {
    out.push({ level: 'warn', title: 'Brak pamięci na stan obiektów',
      text: 'Część obiektów modułów działa bez czasów (przełączanie czasowe, przytrzymanie) '
        + 'lub z wartościami startowymi.' });
  }
}

// Rules of the Grenton attention entries, in list order (table-driven, Z-579): `on` decides with the "grenton"
// object `g` of /api/status (and `net`, `mem` where named), `item` builds the entry.  Setup of the module first.
const GRENTON_SETUP_RULES = [
  {
    on: (g) => !g.workspace,
    item: (g) => ({ level: 'err', title: 'Brak pamięci emulacji CLU',
      text: 'Nie powstał obszar roboczy. Integracja nie nasłuchuje.' }),
  },
  {
    on: (g) => !g.factory,
    item: (g) => ({ level: 'err', title: 'Brak stałych fabrycznych CLU',
      text: 'Bez stałych fabrycznych w obrazie openClu nie odezwie się do Object Managera.' }),
  },
  // The integration is always on: off with the factory constants present means no valid Secret Key.
  {
    on: (g) => g.factory && !g.enabled,
    item: (g) => ({ level: 'warn', title: 'Brak Secret Key',
      text: 'Bez Secret Key openClu nie odezwie się do Object Managera. Wpisz go w ustawieniach.',
      action: { label: 'Ustawienia', run: () => gotoSettings('g-grenton', 'clu_pass') } }),
  },
  {
    on: (g) => g.key_derived,
    item: (g) => ({ level: 'warn', title: 'Secret Key ustawiony awaryjnie',
      text: 'Secret Key ustawiony awaryjnie – wpisz go w Ustawieniach i w Object Managerze'
        + (g.key_seed_volatile ? ' (klucz zmieni się po restarcie).' : '.'),
      action: { label: 'Ustawienia', run: () => gotoSettings('g-grenton', 'clu_pass') } }),
  },
  {
    on: (g) => g.enabled && !g.project_key_set,
    item: (g) => ({ level: 'warn', title: 'Brak klucza projektu', text: 'CLU czeka, aż Object Manager nada klucz.' }),
  },
  {
    on: (g) => !g.files,
    item: (g) => ({ level: 'err', title: 'Pliki CLU niedostępne',
      text: 'Pamięć plików nie wstała. Zostają tylko pliki generowane.' }),
  },
  {
    on: (g) => g.fs_formatted,
    item: (g) => ({ level: 'err', title: 'Pamięć plików sformatowana przy starcie – pliki zresetowane',
      text: 'Nie dało się jej zamontować, więc została wyczyszczona: skrypty, lista modułów, konfiguracja wtyczek '
      + 'i korekta termometrów przepadły. Jednorazowo po wgraniu przez USB nowej tablicy partycji to oczekiwane '
      + '(aktualizacja OTA nigdy nie zmienia plików). Przywróć kopię ustawień (Serwis) i wyślij projekt '
      + 'z Object Managera.' }),
  },
  {
    // GATE identity: the module list stays empty by design (no modules on a gateway).
    on: (g) => !g.devices && g.identity !== 'gate-modbus',
    item: (g) => ({ level: 'err', title: 'Brak modułu w openClu',
      text: 'Lista modułów TF-Bus jest pusta albo odrzucona. Dodaj moduły w zakładce Moduły i zapisz je.',
      action: { label: 'Moduły', run: () => selectTab('modules') } }),
  },
];

// The listening ports (after the device list issues).
const GRENTON_LISTEN_RULES = [
  {
    on: (g) => g.workspace && (!g.udp || !g.tftp_listen),
    item: (g) => ({ level: 'err', title: 'CLU nie nasłuchuje',
      text: 'Nie otworzył się port UDP 1234 albo TFTP 69.' }),
  },
];

// Run time of the scripts, memory, frames, SmartPanel, TCP/UDP and the address of the panel (after the Lua state).
const GRENTON_RUN_RULES = [
  {
    on: (g) => g.gate_tcp_map_failed,
    item: (g) => {
      // GATE identity: the register map of the ModbusServer objects could not be built (no memory).
      return { level: 'err', title: 'ModbusServer nie odpowiada',
      text: 'Brak pamięci na mapę rejestrów obiektów ModbusServer – klienci Modbus TCP nie dostają odpowiedzi. '
      + 'Zmniejsz liczbę obiektów w projekcie albo uruchom openClu ponownie.' };
    },
  },
  {
    on: (g) => g.events_dropped,
    item: (g) => staticEngine(g)
      ? { level: 'warn', title: 'Odrzucone zdarzenia', text: 'Pełna kolejka zdarzeń albo brak miejsca na '
          + 'oczekujące wywołanie innego CLU. Odrzucone: ' + g.events_dropped + '.' }
      : { level: 'warn', title: 'Zdarzenie bez korutyny', text: 'Brak wolnej korutyny. Odrzucone: '
          + g.events_dropped + '.' },
  },
  {
    // An event loop of the project (handlers raising each other): each run stopped at the per-pass bound.
    on: (g) => g.event_pass_limits,
    item: (g) => ({ level: 'warn', title: 'Zdarzenia w pętli',
      text: 'Projekt wywołuje zdarzenia w pętli: przerwano ' + g.event_pass_limits + ' razy.' }),
  },
  {
    on: (g) => staticEngine(g) && g.script.load_error && g.script.load_error !== 'none',
    item: (g) => ({ level: 'err', title: 'Projekt LITE nie wystartował',
      text: (SCRIPT_LOAD_ERROR[g.script.load_error] || g.script.load_error) + '. Wgraj projekt z Object Managera.' }),
  },
  {
    on: (g) => staticEngine(g) && g.script.anomaly_total > 0,
    item: (g) => ({ level: 'warn', title: 'Linie projektu niewykonane',
      text: g.script.anomaly_total + ' ' + plural(g.script.anomaly_total, 'linia', 'linie', 'linii')
        + ' om.lua lub main.lua poza zakresem silnika LITE – lista w sekcji CLU.' }),
  },
  {
    on: (g) => staticEngine(g) && g.script.text_cut > 0,
    item: (g) => ({ level: 'warn', title: 'Przycięty tekst',
      text: 'Tekst zmiennej użytkownika lub odpowiedzi innego CLU przekroczył limit płytki albo zabrakło pamięci '
        + 'na większy bufor – został przycięty (razy: ' + g.script.text_cut + ').' }),
  },
  {
    on: (g) => staticEngine(g) && g.script.action_errors > 0,
    item: (g) => ({ level: 'warn', title: 'Błąd akcji zdarzenia',
      text: 'Akcja z błędnym argumentem przerwała obsługę zdarzenia (razy: ' + g.script.action_errors + ').' }),
  },
  {
    on: (g) => g.events_no_memory,
    item: (g) => ({ level: 'warn', title: 'Zdarzenie bez pamięci Lua',
      text: 'Brak pamięci Lua na obsługę zdarzenia – skrypt zajmuje cały przydział. Odrzucone: ' +
      g.events_no_memory + '.' }),
  },
  {
    on: (g) => g.lua_slice_timeouts,
    item: (g) => ({ level: 'warn', title: 'Przekroczony czas skryptu',
      text: 'Zdarzenie Lua działało ponad 10 s bez oddania sterowania i zostało przerwane. Razem: '
      + g.lua_slice_timeouts + '. Popraw skrypt (pętla bez SYSTEM.Wait).' }),
  },
  {
    on: (g) => g.lua_host_errors,
    item: (g) => ({ level: 'warn', title: 'Błąd Lua poza skryptem',
      text: 'Błąd Lua w kroku openClu (tick obiektu, raport klienta, zdarzenie wewnętrzne) – krok pominięty, '
      + 'panel działa dalej. Razem: ' + g.lua_host_errors + '. Szczegóły w logu.' }),
  },
  // Z-880: event handlers stopped by a Lua error (the CLU drops them silently); the last one with its Lua text.
  {
    on: (g) => g.lua_errors > 0 && g.lua_last_error,
    item: (g) => ({ level: 'warn', title: 'Błąd skryptu Lua',
      text: 'Obsługa zdarzenia przerwana błędem Lua (razem: ' + g.lua_errors + '). Ostatni: '
      + g.lua_last_error.object + ', ' + fmtDuration(g.lua_last_error.age_s) + ' temu: '
      + g.lua_last_error.text + '. Kolejne w logu.' }),
  },
  {
    on: (g) => g.tree_name_issues > 0,
    item: (g) => ({ level: 'warn', title: 'Niepełne nazwy z drzewa projektu',
      text: 'Komentarze NAME_IO w om.lua: pominięte ' + g.tree_name_issues +
      '. openClu pokazuje dla nich symbole Lua.' }),
  },
  {
    on: (g) => g.telnet_dropped > 0,
    item: (g) => ({ level: 'warn', title: 'Dziennik telnet gubił wpisy', text: 'Odrzucone albo przerwane: '
        + g.telnet_dropped + '.' }),
  },
  // Two causes counted apart (Z-187): the script's own limit, or no PSRAM block left on the panel.
  {
    on: (g) => g.lua_heap_denied > 0,
    item: (g) => {
      const mb = Math.round((g.lua_heap_limit || 0) / (1024 * 1024));
      const kb = Math.round((g.lua_heap_peak || 0) / 1024);
      return {
      level: 'err',
      title: 'Brak pamięci Lua',
      text: 'Skrypt przekroczył limit ' + mb + ' MB. Odmowy: ' + g.lua_heap_denied + '. Szczyt: ' + kb + ' KB.'
      };
    },
  },
  {
    on: (g) => g.lua_heap_failed > 0,
    item: (g, net, mem) => {
      const kb = Math.round((g.lua_heap_peak || 0) / 1024);
      const freeKb = Math.round(((mem && mem.psram_free) || 0) / 1024);
      return {
      level: 'err',
      title: 'Brak PSRAM dla Lua',
      text: 'Brak PSRAM dla Lua (odmowy: ' + g.lua_heap_failed + ', szczyt: ' + kb + ' KB, wolne PSRAM: '
      + freeKb + ' KB)'
      };
    },
  },
  {
    on: (g, net, mem) => mem && mem.psram_low,
    item: (g, net, mem) => ({
      level: 'warn',
      title: 'Mało wolnej pamięci PSRAM',
      text: 'Wolne ' + Math.round((mem.psram_free || 0) / 1024) + ' KB, największy blok '
      + Math.round((mem.psram_largest || 0) / 1024) + ' KB (próg '
      + Math.round((mem.psram_low_threshold || 0) / 1024)
      + ' KB). Skrypty Lua, wtyczki i zapis ustawień obiektów mogą nie dostać pamięci.'
      }),
  },
  {
    on: (g) => g.file_buffer_no_memory > 0,
    item: (g) => ({
      level: 'err',
      title: 'Brak pamięci na plik',
      text: 'Zabrakło pamięci na bufor pliku: budowany plik CLU (np. CONFIG.JSON), kopia w powłoce albo odczyt '
      + 'ustawień obiektów lub Storage (razy: ' + g.file_buffer_no_memory + '). Plik mógł nie zostać zapisany.'
      }),
  },
  {
    on: (g) => g.frame_no_memory > 0,
    item: (g) => ({
      level: 'err',
      title: 'Brak pamięci na ramkę',
      text: 'Zabrakło pamięci na odebraną ramkę, odpowiedź resp: albo wywołanie innego CLU (razy: '
      + g.frame_no_memory + '). Te ramki przepadły.'
      }),
  },
  {
    on: (g) => g.lua_req,
    item: (g) => ({ level: 'warn', title: 'Odrzucone wywołanie', text: g.lua_req }),
  },
  {
    on: (g) => g.pool_full > 0,
    item: (g) => ({ level: 'warn', title: 'Pełna pula obiektów',
      text: 'OBJECT:new zwróciło nil, bo pula 64 obiektów klasy jest pełna (razy: ' + g.pool_full
      + '). Tak samo zachowuje się CLU; zmienna obiektu w skrypcie jest pusta.' }),
  },
  {
    on: (g) => g.freedraw_overflow,
    item: (g) => ({ level: 'warn', title: 'Przepełnienie bufora FreeDraw',
      text: 'Odrzucono polecenia rysowania powyżej limitu 512 poleceń.' }),
  },
  {
    on: (g) => g.key_store_failed,
    item: (g) => ({
      level: 'err',
      title: 'Klucz projektu niezapisany',
      text: 'Przy req_start_ftp nie udało się zapisać klucza projektu w pamięci trwałej. TFTP ruszyło jak w CLU, '
      + 'ale po restarcie openClu wróci do poprzedniego klucza. Wyślij projekt z OM ponownie.'
      }),
  },
  {
    on: (g) => g.client_reports_cloud > 0,
    item: (g) => ({
      level: 'info',
      title: 'Raporty klientów MQTT',
      text: 'Klienci zarejestrowani przez mqttRegister dostają raporty przez chmurę producenta CLU, ' +
        'której openClu nie '
      + 'obsługuje (A-21). Niewysłane raporty: ' + g.client_reports_cloud + '.'
      }),
  },
  {
    on: (g) => g.client_reports_dropped > 0,
    item: (g) => ({
      level: 'warn',
      title: 'Niewysłany raport klienta',
      text: 'Raport clientReport przekroczył 16 KB albo zabrakło pamięci, więc nie poszedł do klienta. '
      + 'Odrzucone: ' + g.client_reports_dropped + '.'
      }),
  },
  {
    on: (g) => g.therm_no_scheduler,
    item: (g) => ({
      level: 'warn',
      title: 'Termostat bez harmonogramu',
      text: 'Pula 64 harmonogramów (Scheduler razem z wbudowanymi harmonogramami termostatów) jest pełna, więc '
      + 'termostat nie dostał harmonogramu: jego Data, Min i Max zwracają nil, a tryb automatyczny nie działa. '
      + 'Zmniejsz liczbę harmonogramów w projekcie.'
      }),
  },
  {
    on: (g) => g.storage_load_failed,
    item: (g) => ({
      level: 'err',
      title: 'Nie wczytano Storage',
      text: g.storage_save_blocked
        ? 'Pliku wartości Storage nie dało się odczytać ani odłożyć, więc wartości są puste, '
        + 'a zapis czeka, żeby nie nadpisać jedynej kopii. Zapis wróci po restarcie openClu albo po zwolnieniu.'
        : 'Pliku wartości Storage nie dało się odczytać, więc wartości są puste. Uszkodzony plik zachowano jako '
        + '/user-storage.bad.',
      // Release of the blocked saves (POST /api/clu/storage/release, Z-874 A3-03).
      action: g.storage_save_blocked ? { label: 'Zwolnij zapis', run: storageRelease } : undefined,
      }),
  },
  {
    on: (g) => g.object_settings_failed,
    item: (g) => ({
      level: 'err',
      title: 'Problem z ustawieniami obiektów',
      text: 'Plik SETTINGS.USR nie wczytał się w całości albo jego zapis się nie udał: ustawienia obiektów '
      + 'zachowywane przez restart mogły przepaść. openClu ponawia zapis.'
      }),
  },
  {
    on: (g) => g.frames_not_opened > 0 || g.frames_rejected > 0,
    item: (g) => ({
      level: 'warn',
      title: 'Odrzucone ramki CLU',
      text: 'Nieotwarte (inny klucz): ' + g.frames_not_opened + ', odrzucone w fazie klucza: '
      + g.frames_rejected + (g.frames_refused_from ? '; ostatnia od ' + g.frames_refused_from : '')
      + '. Sprawdź, czy Object Manager używa projektu tego openClu.'
      }),
  },
  {
    on: (g) => g.req_queue_full > 0,
    item: (g) => ({
      level: 'warn',
      title: 'Utracone odpowiedzi na zapytania',
      text: 'Kolejka odpowiedzi czekających skryptów była pełna, więc część zapytań Object Managera '
      + 'została bez odpowiedzi. Utracone: ' + g.req_queue_full + '.'
      }),
  },
  {
    on: (g) => g.storage_save_failed,
    item: (g) => ({
      level: 'err',
      title: 'Nie zapisano Storage',
      text: 'Zapis wartości Storage do pliku na openClu się nie udał. openClu ponawia próbę co kilka sekund; '
      + 'do udanego zapisu zmiany przepadną przy restarcie.'
      }),
  },
  {
    on: (g) => g.smartpanel_input_dropped > 0,
    item: (g) => ({
      level: 'warn',
      title: 'Utracone dotknięcia SmartPanela',
      text: 'Kolejka zdarzeń ekranu SmartPanel była pełna, więc część dotknięć (naciśnięć lub gestów) nie '
      + 'dotarła do skryptu. Zwolnienia przycisków openClu wysyła ponownie. Utracone: '
      + g.smartpanel_input_dropped + '.'
      }),
  },
  {
    on: (g) => g.smartpanel_key_undelivered > 0,
    item: (g) => ({
      level: 'warn',
      title: 'Naciśnięcia SmartPanela bez skryptu',
      text: 'Część naciśnięć przycisków ekranu SmartPanel nie dotarła do skryptu: Lua nie działała albo '
      + 'projekt nie ma obiektu PANEL_BUTTON o tym numerze. Ekran pokazał wtedy czerwoną ramkę. Liczba: '
      + g.smartpanel_key_undelivered + '.'
      }),
  },
  {
    on: (g) => g.smartpanel_key_handler_errors > 0,
    item: (g) => ({
      level: 'warn',
      title: 'Błędy obsługi przycisków SmartPanela',
      text: 'Skrypt zdarzenia przycisku SmartPanela zakończył się błędem Lua albo nie mógł ruszyć (brak wolnej '
      + 'korutyny). Ekran pokazał wtedy czerwoną ramkę; treść błędu jest w dzienniku Lua. Liczba: '
      + g.smartpanel_key_handler_errors + '.'
      }),
  },
  {
    on: (g) => g.smartpanel_key_remote_failed > 0,
    item: (g) => ({
      level: 'warn',
      title: 'Nieudane wywołania innego CLU z przycisków SmartPanela',
      text: 'Skrypt przycisku SmartPanela wywołał inne CLU, ale ramki nie dało się wysłać (brak sieci) albo '
      + 'odpowiedź nie przyszła w czasie sesji. Ekran pokazał wtedy czerwoną ramkę. Liczba: '
      + g.smartpanel_key_remote_failed + '.'
      }),
  },
  {
    on: (g) => g.smartpanel_therm_ids_refused > 0,
    item: (g) => ({
      level: 'warn',
      title: 'Odrzucone identyfikatory termostatów SmartPanela',
      text: 'Strona termostatów SmartPanela ma obiekty z nazwą, których Object_X_Id jest pusty, ma ponad '
      + '23 znaki albo „CLU” bez „->”, albo którym skrypt próbował wpisać identyfikator niebędący '
      + 'termostatem (wpis odrzucony, zostaje poprzedni); jak w CLU wykonuje dla nich puste wywołanie, '
      + 'więc odczyt daje 0. '
      + 'Szczegóły w dzienniku. '
      + 'Liczba obiektów: ' + g.smartpanel_therm_ids_refused + '.'
      }),
  },
  {
    on: (g) => g.smartpanel_therm_req_dropped > 0,
    item: (g) => ({
      level: 'warn',
      title: 'Przepełniona kolejka zapytań SmartPanela',
      text: 'Kolejka 15 zapytań strony termostatów była pełna, więc część zapytań przepadła (jak w CLU: '
      + '„BUFFER IS OVERFLOWING”). Utracone: ' + g.smartpanel_therm_req_dropped + '.'
      }),
  },
  // Analog inputs and 1-Wire sensors whose data source does not report (no MQTT channel or 1-Wire sensor
  // bound, or the source timed out / the sensor is lost): Lua sees the "no data" state of the CLU there
  // (AnalogIN 0, ONEW_SENSOR -255).
  {
    on: (g) => g.value_ports_no_data > 0,
    item: (g) => {
      const ports = (g.value_ports || []).map(v => v.type + ' SN ' + v.sn + ' ' + v.port);
      const more = g.value_ports_no_data - ports.length;
      return { level: 'warn', title: 'Brak danych na portach pomiarowych',
      text: 'Bez źródła danych (MQTT, 1-Wire): ' + ports.join(', ') + (more > 0 ? ' i ' + more + ' więcej' : '')
      + '. Lua widzi stan „brak danych” CLU (wejście analogowe 0, czujnik 1-Wire -255).',
      action: { label: 'Moduły', run: () => selectTab('modules') } };
    },
  },
  {
    on: (g) => g.remote_too_long > 0,
    item: (g) => ({
      level: 'warn',
      title: 'Za długie wywołanie innego CLU',
      text: 'openClu nie wysłał execute(0, …) dłuższego niż ramka UDP. Odrzucone: ' + g.remote_too_long + '.'
      }),
  },
  // 0.2.7: datagrams the network stack refused (e.g. no Wi-Fi transmit memory); the frame is lost like on a busy link.
  // 0.2.25: TCP channel 2001: the listener stays closed after a failed open (like the CLU, until restart).
  {
    on: (g) => g.workspace && g.tcp_listen === false,
    item: (g) => ({ level: 'err', title: 'Kanał TCP 2001 zamknięty',
      text: 'Nie otworzył się port TCP 2001. Ramki po TCP nie dotrą do openClu do ponownego uruchomienia.' }),
  },
  // 0.2.25: answers the client socket did not take at once (I-22) or frames without memory.
  {
    on: (g) => g.tcp_dropped > 0,
    item: (g) => ({
      level: 'warn',
      title: 'Odrzucone ramki TCP',
      text: 'Kanał TCP 2001 nie wysłał odpowiedzi (pełny bufor klienta) albo nie przyjął ramki (brak pamięci). '
      + 'Od startu: ' + g.tcp_dropped + '. Szczegóły w dzienniku.'
      }),
  },
  {
    on: (g) => g.udp_send_failed > 0,
    item: (g) => ({
      level: 'warn',
      title: 'Nie wysłano ramek UDP',
      text: 'Stos sieciowy odrzucił wysłanie ramek CLU (np. brak pamięci nadawania Wi-Fi). Od startu: '
      + g.udp_send_failed + '. Szczegóły (errno, wolna pamięć) w dzienniku.'
      }),
  },
  // Nieprawidłowości adresu IP (D-06, F-68)
  {
    on: (g) => g.ip_mismatch,
    item: (g) => ({
      level: 'warn',
      title: 'Rozbieżność adresu z om.lua',
      text: 'Adres zadeklarowany w om.lua (' + (g.clu_ip || '–') + ') różni się od adresu openClu ('
        + (g.ip || '–')
          + ').'
      }),
  },
  {
    on: (g) => g.om_ip_result === 1,
    item: (g) => ({
      level: 'info',
      title: 'Pominięty adres z Object Managera',
      text: 'Object Manager nadał adres ' + (g.om_req_ip || '') + ', pominięty: tryb adresu '
          + (IP_MODE_NAMES[g.ip_mode] || g.ip_mode) + '.'
      }),
  },
  {
    on: (g) => g.om_ip_result === 2,
    item: (g) => ({
      level: 'warn',
      title: 'Odrzucony adres z Object Managera',
      text: 'Brak dzierżawy DHCP – nie można uzupełnić maski podsieci.'
      }),
  },
  {
    on: (g) => g.om_ip_result === 3,
    item: (g) => ({
      level: 'warn',
      title: 'Nieprawidłowy adres z Object Managera',
      text: 'Object Manager nadał niepoprawny adres IP' + (g.om_req_ip ? ' (' + g.om_req_ip + ')' : '') + '.'
      }),
  },
  {
    on: (g) => g.om_ip_result === 4,
    item: (g) => ({
      level: 'warn',
      title: 'Błąd zapisu adresu z Object Managera',
      text: 'Nie udało się zapisać adresu w pamięci NVS.'
      }),
  },
  {
    on: (g) => g.om_ip_result === 5,
    item: (g) => ({
      level: 'warn',
      title: 'Nieprzypisany adres z Object Managera',
      text: 'Nie udało się przypisać adresu' + (g.om_req_ip ? ' ' + g.om_req_ip : '') +
      ' (zajęty albo brak odpowiedzi sieci) – openClu został przy poprzednim adresie.'
      }),
  },
  {
    on: (g) => g.ip_mismatch_reason === 1,
    item: (g) => ({
      level: 'warn',
      title: 'Limit czasu oczekiwania na adres',
      text: 'Object Manager nadał adres, ale openClu nie uzyskał go w sieci przed upływem limitu czasu.'
      }),
  },
  {
    on: (g) => g.ip_mismatch_reason === 2,
    item: (g) => ({
      level: 'warn',
      title: 'Brak połączenia po nadaniu adresu',
      text: `openClu nie ma połączenia z siecią ${boardNetName(boardInfo)} po nadaniu adresu przez Object Manager.`
      }),
  },
  // Listed with Grenton (the address modes of D-06): the "Grenton" tab of the panel screen counts the
  // same entries as this group (lib/grenton_screen issue_count).
  {
    on: (g, net) => net.ip_config_error,
    item: (g, net) => {
      const what = IP_CONFIG_ERRORS[net.ip_config_error] || ('kod błędu ' + net.ip_config_error);
      return { level: 'warn', title: 'Błąd konfiguracji adresu IP',
      text: what.replace(/^./, ch => ch.toUpperCase()) + '. Sprawdź tryb i adres IP w ustawieniach sieci.',
      action: { label: 'Ustawienia sieci', run: () => gotoSettings('g-wifi', 'ip_mode') } };
    },
  },
];

// Text of the "not loaded" entry: no project yet, the reason the scripts were rejected, or no interpreter.  LITE has no
// Lua, so it speaks of the project (Z-902).
function luaNotLoadedText(g) {
  const reload = staticEngine(g) ? 'projekt' : 'Lua';
  // "bez skryptów" = no project yet; any other text is the reason the scripts were rejected.
  if (g.lua === 'bez skryptów') {
    return 'openClu nie ma jeszcze skryptów projektu – wyślij projekt z Object Managera.';
  }
  if (g.lua) {
    return g.lua.replace(/^./, ch => ch.toUpperCase()) +
      '. Popraw projekt i wyślij go ponownie z Object Managera albo przeładuj ' + reload + ' w Serwisie.';
  }
  return staticEngine(g) ? 'Projekt nie wystartował. CLU nie wykona skryptów.'
    : 'Interpreter nie wystartował. CLU nie wykona skryptów.';
}

// Entries of the loaded scripts: objects without a plugin (stubs) and module objects missing from the device list.
function luaLoadedIssues(g, out) {
  if (g.lua && g.lua.indexOf('zaślepki') === 0) {
    out.push({ level: 'warn', title: 'Obiekty bez wtyczki',
      text: g.lua.split(',')[0] + '. Obiekt bez wtyczki openClu przyjmuje wywołania, ale nic nie robi.' });
  }
  const missing = missingModules(g.lua);
  if (missing > 0) {
    out.push({ level: 'warn', title: 'Moduły spoza listy urządzeń',
      text: 'om.lua tworzy obiekty modułów, których nie ma na liście modułów openClu: ' + missing
        + '. Jak w CLU obiekt powstaje, a jego cecha Connected ma wartość false. '
        + (moduleSetLocked() ? 'Zestaw modułów tej płytki jest stały – usuń je z projektu w Object Managerze.'
          : 'Dodaj moduł na stronie „Moduły” albo usuń go z projektu w Object Managerze.') });
  }
}

// The Lua state entry: not loaded (with its reason), the GATE emergency of a float Modbus object, the CLU emergency
// mode, or the entries of the loaded scripts.
function luaStateIssues(g, out) {
  if (!g.lua_loaded) {
    out.push({ level: 'warn', title: staticEngine(g) ? 'Projekt nie jest wczytany' : 'Lua nie jest wczytana',
      text: luaNotLoadedText(g) });
  } else if (g.lua_emergency && g.lua_emergency_cause === 'gate_modbus_float') {
    // GATE identity: a Modbus object (RTU, slave, client or server) with float 16/48 bits sends the gateway into
    // emergency mode.
    out.push({ level: 'warn', title: 'Bramka w trybie awaryjnym',
      text: `Obiekt Modbus ${g.lua || ''} ma typ danych float z szerokością 16 albo 48 bitów, a float wymaga `
        + '32 albo 64 bitów. Popraw DataWidth w Object Managerze i wyślij projekt ponownie.' });
  } else if (g.lua_emergency && g.lua_emergency_cause === 'read_error') {
    // A stored project file existed but could not be read (Z-881): not renamed, one retry 2 s later.
    out.push({ level: 'err', title: 'Nie udało się odczytać plików projektu',
      text: 'Pliki projektu są zapisane, ale ich odczyt się nie powiódł, więc działa skrypt awaryjny CLU. '
        + 'openClu ponawia wczytanie raz po 2 s; jeśli błąd trwa, uruchom openClu ponownie. '
        + 'Projekt nie został zmieniony.' });
  } else if (g.lua_emergency) {
    out.push({ level: 'warn', title: 'CLU w trybie awaryjnym',
      text: 'Skrypty projektu nie wczytały się. CLU odpowiada na zapytania OM '
        + '(checkAlive = "emergency", State = 3). Popraw projekt i wyślij go ponownie z Object Managera.' });
  } else {
    luaLoadedIssues(g, out);
  }
}

// Irregularities of the Grenton module (and the file system it uses, the address of the panel, and the
// PSRAM its scripts and plugins live in: `mem` is the "memory" object of /api/status) for the attention
// list.  A module that does not run gives only that entry.
function grentonIssues(g, net, mem) {
  if (!g.running) {
    return [{ level: 'err', title: 'Emulacja CLU nie działa', text: 'Zadanie nie wystartowało.' }];
  }
  const out = [];
  addRules(out, GRENTON_SETUP_RULES, g, net, mem);
  deviceListIssues(g, out);
  addRules(out, GRENTON_LISTEN_RULES, g, net, mem);
  luaStateIssues(g, out);
  addRules(out, GRENTON_RUN_RULES, g, net, mem);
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
    stateChip(up ? 'ok' : 'bad', 'Moduł', up ? 'wstał' : 'nie wstał'),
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
  $('#g-chips').replaceChildren(...grentonPortChips(g), ...grentonScriptChips(g).filter(Boolean));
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
    setText('signal-val', `${net.rssi} dBm`);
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
  const prevLog = dev.prev_log_lines > 0 ? ` – w logu ${dev.prev_log_lines} wierszy sprzed restartu` : '';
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
  if (typeof refreshCpuClockHint === 'function') refreshCpuClockHint(s.power);
  // GATE identity: hides the Modbus channels ([data-hide-gate]) and switches the module page to its empty state.
  document.body.classList.toggle('gate', isGate(s));
  // Address apply error: shown only when non-zero.
  const ipErr = net.ip_config_error;
  showOptionalRow('s-ip-err-label', 's-ip-config-error', ipErr !== undefined && ipErr !== 0,
                  IP_CONFIG_ERRORS[ipErr] || ('kod ' + ipErr));
  renderMemoryFacts(s);
  $('#hw').replaceChildren(...hwChips(s));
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

// Draws the time per CPU clock since start; hidden when the image does not report it (esp32, failed parse).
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
  try {
    applyStatus(await api('/api/status'));
  } catch {
    statusFails++;
  }
  renderStatusFrame();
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
          'Ustaw „Budź openClu co” w ustawieniach zasilania.'],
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
