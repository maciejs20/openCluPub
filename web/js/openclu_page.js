// openClu's own part of the shared page helpers (web/js/util.js, web/js/shell.js): its section table and the hooks
// with the loaders of its sections, the fixed module set, the quick navigation chips and the names of its restart
// reasons, power inhibits, power results and memory owners.  Loads right after the login flow (web/js/auth.js) and
// before the other pages, and no script reads a name while loading.
'use strict';

// Restart reasons after "restart: " (the same list as lib/status_text for the panel screen) and the Polish labels of
// the owner module tags (the log tag of the code that took the block).
setPageNames({
  restart: {
    user: 'restart na żądanie', ota: 'restart po aktualizacji', settings: 'restart po zmianie ustawień',
    heap_low: 'restart z braku pamięci', ota_rollback: 'powrót do poprzedniego firmware',
    board_function: 'restart po zmianie funkcji płytki', lua_script: 'restart po błędzie skryptu',
    telnet: 'restart z konsoli telnet (reset/killme)', net_uplink: 'restart po zmianie łącza sieciowego',
    identity: 'restart po zmianie tożsamości w Object Managerze', lua_panic: 'restart po awarii Lua (panic)',
    flash_io: 'restart po przekroczeniu czasu operacji flash',
  },
  owners: {
    clu: 'emulacja CLU', plugins: 'obiekty Lua', mqtt: 'MQTT', onewire: '1-Wire', esp32_plugin: 'wtyczka ESP32',
    cluplug: 'wtyczki', ui: 'ekran', sp_bg: 'skórka', sp_screen: 'SmartPanel', screen: 'podgląd ekranu',
    bsp: 'sprzęt', log: 'dziennik', core: 'rdzeń', api: 'WWW', app: 'start', net: 'sieć', cluio: 'wtyczki (wolne)',
    telnet24: 'konsola 24'
  },
});

// Size text of `b` bytes in whole units of `unit` ('KB' or 'MB', rounded, "12 KB"); a missing value counts as 0.
// The memory alerts of status.js print whole units, unlike fmtBytes of util.js (one or two decimals).
function fmtBytesWhole(b, unit) {
  return Math.round((b || 0) / (unit === 'MB' ? 1048576 : 1024)) + ' ' + unit;
}

var WAKE_NAMES = { 'power-on/reset': 'włączenie lub reset', touch: 'dotyk ekranu', timer: 'timer', other: 'inna' };
var POWER_RESULTS = {
  already: 'openClu jest już w tym stanie.',
  inhibited: 'Teraz niemożliwe – trwa operacja, która wstrzymuje usypianie.',
  invalid: 'Ta zmiana nie jest możliwa w obecnym stanie openClu.',
};


// True when the whole module list and every port binding of this board are fixed: a locked set that is closed
// (GET /api/status board.module_set.locked and not open, 0.5.9; KC868-A8): the page shows modules and bindings
// read-only, without attach, detach or rebind controls (the firmware refuses such writes: FixedModules,
// FixedBinding, FixedSensor).  A locked open set (KC868-A2v3, Z-936) locks only its built-in modules (modules.js
// fixedLocked()).  False before the first status.
function moduleSetLocked() {
  const b = (typeof boardInfo !== 'undefined' && boardInfo) || (typeof lastStatus !== 'undefined' && lastStatus &&
    lastStatus.board);
  return !!(b && b.module_set && b.module_set.locked && !b.module_set.open);
}

// ---------------------------------------------------------------- sections

// Pages whose fields belong to the settings form (the screen mode lives on "SmartPanel").
var CONFIG_TABS = ['settings', 'screen'];
// First entry without a remembered page (e.g. the setup portal after joining the AP): in AP mode straight to the
// network settings.
var autoTabPending = false;
// "Ustawienia" opened before the first status (address #settings or the remembered tab): whether the
// panel is outside a Wi-Fi network, so the network list is wanted, is known only from that status.
var autoScanPending = false;

// shown() of a section that exists only with board feature `name`: true before the first status (board unknown),
// then whether the board has it (G1-G6: a section of an absent feature is left out of the navigation).
function withFeature(name) {
  return () => typeof boardInfo === 'undefined' || !boardInfo || hasFeature(name);
}

// shown() of a CLU section that the gatealarm image does not have (no TF-Bus modules, no plugin channels: alarm.md
// 1.3, 6.4): the CLU emulation without the gate_alarm feature.
function withCluSources() {
  return () => withFeature('clu')() && !(boardInfo && hasFeature('gate_alarm'));
}

// shown() wrapper: no product section while the page is in first-run setup (auth.js authMode 'setup', web-auth.md
// §Model: only the setup form); outside setup the wrapped check `f` (or true without one) decides.
function outsideSetup(f) {
  return () => !(typeof authMode !== 'undefined' && authMode === 'setup') && (!f || f());
}

// Section table of the espPlatform shell (docs/contract.md 12.3, tabs op. 2026-11-07): four tabs, the rest under
// "Więcej"; a class without the CLU emulation (tfbus) keeps Przegląd, Ustawienia and "Więcej".  `session` marks the
// change pages.
var OPENCLU_SECTIONS = [
  { id: 'status', label: 'Przegląd', icon: 'overview', place: 'tab', shown: outsideSetup() },
  { id: 'modules', label: 'Moduły', icon: 'chip', place: 'tab', session: true, shown: outsideSetup(withCluSources()) },
  { id: 'plugins', label: 'Źródła', icon: 'plug', place: 'tab', session: true,
    shown: outsideSetup(withCluSources()) },
  { id: 'settings', label: 'Ustawienia', icon: 'gear', place: 'tab', session: true, shown: outsideSetup() },
  { id: 'board', label: 'Płytka', icon: 'list', place: 'more', session: true,
    shown: outsideSetup(withFeature('clu')) },
  // The shell allows four tab entries in the table, so the gatealarm page sits first under "Więcej".
  { id: 'alarm', label: 'Alarm', icon: 'bell', place: 'more', session: true,
    shown: outsideSetup(withFeature('gate_alarm')) },
  // The notifier page (docs/contract.md 31) exists in every image with the notify feature.
  { id: 'notify', label: 'Powiadomienia', icon: 'bell', place: 'more', session: true,
    shown: outsideSetup(withFeature('notify')) },
  { id: 'screen', label: 'Ekran', icon: 'home', place: 'more', session: true,
    shown: outsideSetup(withFeature('display')) },
  // From 960 px the section is "Zasoby" (Z-935 D6, P12): it also holds the processor load (placeCpuPane).
  { id: 'memory', label: 'Pamięć', labelWide: 'Zasoby', icon: 'memory', place: 'more', shown: outsideSetup() },
  { id: 'system', label: 'Serwis', icon: 'wrench', place: 'more', session: true, shown: outsideSetup() },
];

// Shows section `name` through the address (#name): the shell's hash routing asks beforeLeave, shows the section
// and calls onShow.  An absent section ends on the first one (the shell's rule for an unknown address).
function selectTab(name) {
  if (location.hash === '#' + name) return;
  location.hash = name;
}

// The shell's beforeLeave hook: leaving „Źródła”, "Płytka" or the settings pages with unsaved changes first
// asks "Odrzucić zmiany?"; an accepted question drops those changes.  Resolves true when the section may change.
async function leaveSection(from, to) {
  if (!leavingWithChanges(from, to)) return true;
  const ok = await ask({ title: 'Odrzucić zmiany?', body: ['Niezapisane zmiany przepadną.'], ok: 'Odrzuć',
    danger: true });
  if (!ok) return false;
  if (from === 'board') discardBuses();
  else if (from === 'plugins') discardPluginChanges();
  else fillForm(configLoaded);
  return true;
}

// The shell's onShow hook: remembers section `name` for the next visit and runs its loaders (entered from `prev`).
function showTab(name, prev, extra) {
  try { localStorage.setItem('tab', name); } catch { /* private mode: no storage */ }
  if (CONFIG_TABS.includes(name)) openConfigTab(name, prev);
  if (name === 'settings') applySettingsAddress(extra);
  runTabLoaders(name, prev);
}

// True when leaving section `from` for `to` drops unsaved changes: „Źródła”, "Płytka", or the settings draft
// (the two settings pages share one draft: moving between them keeps it, leaving both loses it).
function leavingWithChanges(from, to) {
  if (from === to) return false;
  const configLeaving = CONFIG_TABS.includes(from) && !CONFIG_TABS.includes(to) && configLoaded &&
    Object.keys(changedFields()).length > 0;
  return (from === 'plugins' && pluginsHaveChanges()) || (from === 'board' && boardHasChanges()) || configLeaving;
}

// Entry into a settings page `name` from `prev`: moving between the two settings pages keeps the unsaved changes,
// any other entry reads the panel; without a network connection the Wi-Fi scan starts (the operator is most likely
// choosing a network right now).
function openConfigTab(name, prev) {
  autoScanPending = name === 'settings' && !lastStatus;
  const keep = CONFIG_TABS.includes(prev) && prev !== name && configLoaded && Object.keys(changedFields()).length;
  (keep ? Promise.resolve() : loadConfig()).then(() => {
    // Only a board with Wi-Fi scans (an Ethernet board has no /api/wifi/scan).
    if (name === 'settings' && hasFeature('wifi') && lastStatus && lastStatus.net && lastStatus.net.mode !== 'sta' &&
      !scanBusy) {
      autoScanPending = false;
      scanWifi();
    }
  });
}

// The loaders of page `name` (entered from `prev`): form refresh, modules, screen preview, plugins show/hide,
// board, logs, memory, the notifier page and the live module port values.
function runTabLoaders(name, prev) {
  if (typeof refreshForm === 'function' && configLoaded) refreshForm();
  if (name === 'modules' && typeof loadModules === 'function') loadModules();
  if (typeof maybeRefreshScreen === 'function') maybeRefreshScreen();
  if (name === 'plugins' && typeof onPluginsShow === 'function') onPluginsShow();
  if (name === 'board' && prev !== 'board') onBoardShow();
  if (name !== 'plugins' && typeof onPluginsHide === 'function') onPluginsHide();
  pollLogs();
  if (typeof pollMemory === 'function') pollMemory();
  // gate_alarm.js is embedded only in the gatealarm image.
  if (name === 'alarm' && typeof loadGateAlarm === 'function') loadGateAlarm();
  // notify_help.js is embedded only with the notifier; it reads while its section is on show.
  if (typeof notifyOnShow === 'function') notifyOnShow(name);
  if (typeof pollModuleValues === 'function') pollModuleValues();
}

// Declares the sections to the shell, which then shows the section of the address.  Without one the remembered
// section opens (written to the address first), else the first; `autoTabPending` lets the first status move a
// panel in AP mode to the network settings.  Call once at page start, after every page script loaded.
function startSections(hooks) {
  if (!location.hash) {
    let tab = null;
    try { tab = localStorage.getItem('tab'); } catch { /* private mode: no storage */ }
    autoTabPending = !tab;
    if (tab && OPENCLU_SECTIONS.some(s => s.id === tab)) history.replaceState(null, '', '#' + tab);
  }
  defineSections(OPENCLU_SECTIONS, { beforeLeave: leaveSection, onShow: showTab, ...hooks });
}

// ---------------------------------------------------------------- quick navigation

// Counts of the quick navigation chips (`.jump a[data-count]` = selector of the counted rows); a chip
// whose target is hidden or which counts nothing it needs (Uwagi = 0) is hidden.
function updateJumpCounts() {
  for (const a of $$('.jump a')) {
    const target = document.getElementById(a.getAttribute('href').slice(1));
    const cnt = $('.cnt', a);
    const n = a.dataset.count ? $$(a.dataset.count).length : -1;
    // Writes only on a change: the observer of initJump would otherwise see its own writes forever.
    const text = n >= 0 ? String(n) : '';
    if (cnt && cnt.textContent !== text) cnt.textContent = text;
    const hide = !target || target.hidden || (a.getAttribute('href') === '#attention' && n === 0);
    if (a.hidden !== hide) a.hidden = hide;
  }
}

// Quick navigation chips: click handling and counts that follow every redraw of the pages (one
// observer per page body, coalesced to one update per frame).  Call once at start.
function initJump() {
  $$('.jump a').forEach(a => a.addEventListener('click', e => {
    const target = document.getElementById(a.getAttribute('href').slice(1));
    if (!target || e.ctrlKey || e.metaKey) return;
    e.preventDefault();
    jumpTo(target);
  }));
  let queued = false;
  const obs = new MutationObserver(() => {
    if (queued) return;
    queued = true;
    requestAnimationFrame(() => { queued = false; updateJumpCounts(); });
  });
  ['#tab-status', '#tab-plugins'].forEach(sel => {
    const root = $(sel);
    if (root) obs.observe(root, { childList: true, subtree: true, attributes: true, attributeFilter: ['hidden'] });
  });
  updateJumpCounts();
}

// ---------------------------------------------------------------- save bars

// A save bar of the shared shell (saveBar of shell.js, espPlatform 0.10.3) in place of the placeholder element `#id`:
// it keeps that id, locks behind the login (.needs-auth) and carries the product's own lines `extras` (elements:
// an error line, a hint) under the shared "Niezapisane zmiany" text.  The extras stay product lines, not the
// shared status line: a failed save leaves the changes pending, and the status line shows only at rest.
// `opts` = { onSave, onCancel, form } of
// saveBar(); onSave returns false so the product hides the bar itself after its own save.  Returns { el, setDirty }.
function productSaveBar(id, opts, extras = []) {
  const bar = saveBar(opts);
  bar.el.id = id;
  bar.el.classList.add('needs-auth');
  $('.savebar-text', bar.el).append(...extras);
  $('#' + id).replaceWith(bar.el);
  return bar;
}

// ---------------------------------------------------------------- processor pane

// The wide view (side navigation, espPlatform 0.10.2) from this width: the same 960 px as labelWide.
var WIDE_VIEW_QUERY = '(min-width: 960px)';

// Puts the "Procesor" pane (#ov-cpu) where the view wants it (Z-935 D6, D28): from 960 px in "Zasoby" before
// "Stosy zadań", so the task load and the task stacks sit together; below it back at the end of its overview column
// `home`.  The pane keeps its ids, so the status drawing finds it in either place.
function placeCpuPane(home) {
  const pane = $('#ov-cpu');
  const stacks = $('#mem-stacks');
  if (!pane || !stacks || !home) return;
  if (matchMedia(WIDE_VIEW_QUERY).matches) {
    if (pane.nextElementSibling !== stacks) stacks.before(pane);
  } else if (pane.parentElement !== home) {
    home.append(pane);
  }
}

// Places the processor pane now and again whenever the window crosses 960 px.  Call once at start.
function initCpuPane() {
  const pane = $('#ov-cpu');
  if (!pane) return;
  const home = pane.parentElement;
  placeCpuPane(home);
  matchMedia(WIDE_VIEW_QUERY).addEventListener('change', () => placeCpuPane(home));
}
