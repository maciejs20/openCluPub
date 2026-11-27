// CLU serial number of the settings group „Widoczność sterownika w Object Manager” (op. 2026-11-26): a choice
// „Z adresu MAC” (the page sends clu_sn 0, the firmware derives the number) or „Własny” (the typed number,
// 1–2147483647).  GET /api/config answers clu_sn_auto true with the derived number in clu_sn.  The own number typed
// last stays in the input while the mode changes back and forth, until a save or reload.
// Page thread; needs util.js and settings.js.
'use strict';

// Name of the mode radios; they are no setting of the firmware (fillForm and editableFields skip them).
var CLU_SN_MODE = 'clu_sn_mode';

// Number derived from the MAC as the last GET /api/config gave it in clu_sn_mac (0 = an older firmware without it).
var cluSnMac = 0;

// The mode radio that is checked: 'mac', 'own' or '' before the first load.
function cluSnMode() {
  const on = Array.from(form().elements[CLU_SN_MODE] || []).find(r => r.checked);
  return on ? on.value : '';
}

// True while „Z adresu MAC” is chosen: the number is derived from the MAC and the page sends 0.
function cluSnAuto() {
  return cluSnMode() === 'mac';
}

// Value of the CLU serial number as the page sends it: 0 in MAC mode, else the typed digits as a number (NaN when
// empty or not only digits, so the range check refuses it).
function cluSnValue(el) {
  if (cluSnAuto()) return 0;
  const text = el.value.trim();
  return /^[0-9]+$/.test(text) ? Number(text) : NaN;
}

// Shows what the mode needs: MAC mode a read-only number (the input is disabled and hidden, no typing), own mode the
// input.  Safe to call on every redraw.
function syncCluSn() {
  const sn = form().elements.clu_sn;
  const num = document.getElementById('f-sn-mac-num');
  const box = document.getElementById('f-sn-mac');
  if (!sn) return;
  const mac = cluSnAuto();
  sn.disabled = mac;
  sn.hidden = mac;
  if (box) box.hidden = !mac;
  if (num) num.textContent = cluSnMac > 0 ? String(cluSnMac) : '–';
}

// A mode change by the user: own mode starts from the MAC number when nothing was typed yet, so it can be edited.
function cluSnModeChanged() {
  const sn = form().elements.clu_sn;
  if (sn && !cluSnAuto() && sn.value.trim() === '' && cluSnMac > 0) sn.value = String(cluSnMac);
  syncCluSn();
}

// Sets the mode and the input from GET /api/config (`cfg.clu_sn_auto`, `cfg.clu_sn`): the input holds the stored own
// number, or nothing while the number is derived.
function fillCluSn(cfg) {
  const f = form();
  const auto = cfg.clu_sn_auto === true;
  cluSnMac = Number.isInteger(cfg.clu_sn_mac) ? cfg.clu_sn_mac : 0;
  for (const r of f.elements[CLU_SN_MODE] || []) r.checked = r.value === (auto ? 'mac' : 'own');
  if (f.elements.clu_sn) f.elements.clu_sn.value = auto ? '' : String(cfg.clu_sn);
  syncCluSn();
}
