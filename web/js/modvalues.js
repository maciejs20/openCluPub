// Live port values of the "Moduły" tab (GET /api/clu/ports, docs/api.md): next to every port of a module row and
// in the value cell of a 1-Wire sensor bound to a hub, the value the emulated module holds now – DOUT / DIN as an
// „wł.” / „wył.” badge, numbers in their unit (temperature and supply voltage to a tenth, analog values to a
// hundredth), „–” for a port without a value (never a 0 in its place).  Refreshed every MODULE_VALUES_PERIOD_MS
// only while "Moduły" is shown and the window visible; only the cells whose value changed are rewritten, so nothing
// flickers and the open rows and the focus stay.  Uses the helpers of util.js and modules.js (loaded before it).
'use strict';

// Refresh period of the live port values (operator decision 2026-10-21: 5 s): often enough to see an output switched
// from Object Manager or the CLU, while the KC868-A8 web server on core 0 answers one small read (about 400 B) per
// period.
var MODULE_VALUES_PERIOD_MS = 5000;
var modValuesTimer = null;
// Last answer as a map SN -> array of port values (null = no answer yet: every cell shows „–”).
var modValues = null;
// Last read error text ('' = none), shown under the module list head.
var modValuesError = '';
// True while a read is in flight: a second start (tab change and window shown at once) waits for it instead of
// starting a second chain of reads.
var modValuesBusy = false;

// Decimal places of a numeric port by its value kind (GET /api/clu/devices types[].ports[].value).
var VALUE_DIGITS = { temperature: 1, voltage: 1, analog_in: 2, analog_out: 2, light: 0 };

// Live value element of port `port` at position `pos` of module `sn`: „–” until the first answer.
function portValueCell(sn, pos, port) {
  const el = h('span', { class: 'pval none', 'data-sn': sn, 'data-pos': pos, 'data-port': port.id });
  showPortValue(el, port, modValues ? valueOf(sn, pos) : null);
  return el;
}

// Value of position `pos` of module `sn` in the last answer; null when unknown.
function valueOf(sn, pos) {
  const v = modValues && modValues[Number(sn)];
  return v && pos < v.length && v[pos] !== undefined ? v[pos] : null;
}

// Text, class and spoken word of value `v` of port `port`: { cls, text, word }.
function portValueView(port, v) {
  if (v === null || v === undefined || (typeof v === 'number' && !isFinite(v))) {
    return { cls: 'pval none', text: '–', word: 'brak danych' };
  }
  if (port.kind === 'in' || port.kind === 'out') {
    return v ? { cls: 'pval badge', text: 'wł.', word: 'włączone' }
      : { cls: 'pval badge off', text: 'wył.', word: 'wyłączone' };
  }
  const d = VALUE_DIGITS[port.value] !== undefined ? VALUE_DIGITS[port.value] : 2;
  const text = Number(v).toLocaleString('pl-PL', { minimumFractionDigits: d, maximumFractionDigits: d }) +
    (port.unit ? (port.unit === '%' ? ' %' : ' ' + port.unit) : '');
  return { cls: 'pval num', text, word: text };
}

// Shows value `v` in element `el` of port `port`; does nothing when the shown value is the same (no redraw).
function showPortValue(el, port, v) {
  const key = v === null || v === undefined ? '' : String(v);
  if (el.dataset.v === key && el.childNodes.length) return;
  el.dataset.v = key;
  const view = portValueView(port, v);
  el.className = view.cls;
  el.title = 'Stan teraz: ' + view.word;
  el.replaceChildren(h('span', { 'aria-hidden': 'true', text: view.text }),
    h('span', { class: 'sr-only', text: 'stan teraz: ' + view.word }));
}

// Port of position `pos` of module `sn` from the catalogue (by the module's type), or null.
function portOfCell(sn, pos) {
  const mod = ((modulesState && modulesState.modules) || []).find(m => Number(m.sn) === Number(sn));
  return mod ? typePorts(mod.type)[pos] || null : null;
}

// Rewrites every live value cell of the tab from modValues (only those whose value changed).
function applyModuleValues() {
  $$('#mod-list .pval').forEach(el => {
    const pos = Number(el.dataset.pos);
    const port = portOfCell(el.dataset.sn, pos);
    if (port) showPortValue(el, port, valueOf(el.dataset.sn, pos));
  });
  // Only a read failure is shown (op. 2026-11-26: no line about the refresh period).
  setText('mod-live', modValuesError);
  const live = $('#mod-live');
  if (live) {
    live.classList.toggle('warn', !!modValuesError);
    live.hidden = !modValuesError;
  }
}

// Map SN -> values of a GET /api/clu/ports answer.
function valuesBySn(reply) {
  const out = {};
  for (const m of (reply && reply.modules) || []) out[Number(m.sn)] = Array.isArray(m.v) ? m.v : [];
  return out;
}

// Reads the port values and shows them; repeats every MODULE_VALUES_PERIOD_MS while "Moduły" is shown and the window
// visible.  Leaving the tab forgets the values, so a later visit never shows old ones as current.
async function pollModuleValues() {
  clearTimeout(modValuesTimer);
  modValuesTimer = null;
  if (activeTab !== 'modules' || document.hidden) {
    modValues = null;
    return;
  }
  // The GATE identities have no TF-Bus modules: nothing to read.
  if (modValuesBusy || isGate(lastStatus) || isGateAlarm(lastStatus)) return;
  modValuesBusy = true;
  try {
    modValues = valuesBySn(await api('/api/clu/ports'));
    modValuesError = '';
  } catch (e) {
    // A failed read must not leave the last values looking current: every cell goes back to „–”.
    modValues = null;
    modValuesError = `Nie udało się odczytać stanu portów: ${e.message || 'błąd'}. ` +
      `Kolejna próba za ${MODULE_VALUES_PERIOD_MS / 1000} s.`;
  } finally {
    modValuesBusy = false;
  }
  applyModuleValues();
  if (activeTab === 'modules' && !document.hidden) {
    modValuesTimer = setTimeout(pollModuleValues, MODULE_VALUES_PERIOD_MS);
  }
}
