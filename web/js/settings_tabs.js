// Sub-tabs of the page „Ustawienia” (web/index.html #settings-tabs): one settings group (fieldset.group) shown at a
// time, the others kept in the one form so a single save still sends every change.  WAI-ARIA tabs (arrow keys, Home,
// End, automatic activation, roving tabindex) like the notifier page of espPlatform; the address is
// #settings/<group> (replaceState, no history entry per tab).  A group hidden by its feature (data-feature,
// data-portal) has no tab.  An inactive group is hidden with data-tab-off, never with `hidden`, so the field
// checks of settings.js still reach its fields.  Runs in the page thread; needs util.js ($, $$) and settings.js.
'use strict';

// Tab asked by the address (#settings/<group>) that could not open yet because its feature tab was still hidden
// (the first /api/status had not arrived); '' when none waits.  Page thread only.
let settingsTabWanted = '';

// Tab id of a group fieldset id (`g-mqtt` gives `mqtt`); an id without the prefix stays as it is.
function settingsTabId(groupId) {
  return String(groupId).replace(/^g-/, '');
}

// All tab buttons of the page, in order.
function settingsTabButtons() {
  return $$('#settings-tabs [role="tab"]');
}

// The tabs on show (their feature is present), in order.
function settingsTabsShown() {
  return settingsTabButtons().filter(b => !b.hidden);
}

// The tab id on show now ('' before the first show).
function currentSettingsTab() {
  const on = settingsTabButtons().find(b => b.getAttribute('aria-selected') === 'true');
  return on ? on.getAttribute('data-tab') : '';
}

// Puts `#settings/<id>` into the address without a history entry; only while the settings page is on show.
function writeSettingsAddress(id) {
  const canReplace = typeof history !== 'undefined' && typeof history.replaceState === 'function';
  if (!canReplace || activeTab !== 'settings') return;
  history.replaceState(null, '', '#settings/' + id);
}

// Shows tab `id` (its group, aria-selected, roving tabindex).  An unknown or absent tab falls back to the first one
// on show.  `focus` moves the focus to the tab button, `address` false leaves the address alone; `address` true is a
// choice of the user, which drops a tab still asked by the address.  Returns the id shown.
function showSettingsTab(id, focus = false, address = true) {
  if (address) settingsTabWanted = '';
  const shown = settingsTabsShown();
  const pick = shown.find(b => b.getAttribute('data-tab') === id) || shown[0];
  if (!pick) return '';
  const now = pick.getAttribute('data-tab');
  for (const b of settingsTabButtons()) {
    const on = b === pick;
    b.setAttribute('aria-selected', String(on));
    b.setAttribute('tabindex', on ? '0' : '-1');
    const panel = document.getElementById(b.getAttribute('aria-controls'));
    if (panel) panel.toggleAttribute('data-tab-off', !on);
  }
  if (focus) pick.focus();
  if (address) writeSettingsAddress(now);
  return now;
}

// Shows the tab that holds field `el` (a hidden tab opens), so the field can take the focus.
function revealSettingsField(el) {
  const set = el && el.closest ? el.closest('fieldset.group') : null;
  if (set && set.id) showSettingsTab(settingsTabId(set.id));
}

// Applies the address part after `#settings/` (`extra`): that tab, or the first one for an empty or unknown part.  A
// tab whose feature is not on show yet is remembered and opens when refreshSettingsTabs() finds it shown (R-12).
function applySettingsAddress(extra) {
  const id = settingsTabId(extra || '');
  settingsTabWanted = showSettingsTab(id, false, false) === id ? '' : id;
}

// Keeps a tab on show after a feature change: the tab asked by the address once its feature shows; otherwise the
// active tab, or the first one when the active tab has gone.
function refreshSettingsTabs() {
  const shown = settingsTabsShown().map(b => b.getAttribute('data-tab'));
  if (settingsTabWanted && shown.includes(settingsTabWanted)) {
    showSettingsTab(settingsTabWanted, false, false);
    settingsTabWanted = '';
    return;
  }
  if (!shown.includes(currentSettingsTab())) showSettingsTab('', false, false);
}

// Arrow keys, Home and End move between the shown tabs.
function onSettingsTabKey(e) {
  const tab = e.target && e.target.closest ? e.target.closest('[role="tab"]') : null;
  if (!tab) return;
  const tabs = settingsTabsShown();
  const i = tabs.indexOf(tab);
  const next = { ArrowRight: i + 1, ArrowLeft: i - 1, Home: 0, End: tabs.length - 1 }[e.key];
  if (next === undefined) return;
  if (e.preventDefault) e.preventDefault();
  showSettingsTab(tabs[(next + tabs.length) % tabs.length].getAttribute('data-tab'), true);
}

// Wires the tab row (click, keys) and opens the first tab.  Call once at start.
function initSettingsTabs() {
  const bar = $('#settings-tabs');
  if (!bar) return;
  bar.addEventListener('click', e => {
    const tab = e.target.closest ? e.target.closest('[role="tab"]') : null;
    if (tab) showSettingsTab(tab.getAttribute('data-tab'));
  });
  bar.addEventListener('keydown', onSettingsTabKey);
  showSettingsTab('', false, false);
}
