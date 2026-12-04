// Read-only views of the built-in modules of a locked module set (GET /api/clu/devices "locked", 0.5.9;
// KC868-A8 Z-709, KC868-A2v3 since Z-936): the "Moduły" card says the module is the board's own wiring
// (note block, op. 2026-11-09), shows the bound ports with their sources as plain text and counts the
// unbound ones in one line; the hub row keeps its 1-Wire sensors without „Podepnij” / „Odepnij”;
// „Źródła” names the bound port briefly („IO8 DIN 1”).  Nothing here edits the module list: the firmware
// keeps the built-in modules from the board spec and refuses a change (FixedModules, FixedBinding,
// FixedSensor).  Uses the helpers of modules.js (loaded before this file).
'use strict';

// Short names of the module types for the brief port reference („IO8 DIN 1”); another type keeps its name.
var MODULE_SHORT_NAMES = { IO_MODULE_DIN_8: 'IO8', DIGITAL_INPUT_MINI_FM: 'MDI', ANALOG_DIN: 'AIN',
  ONE_WIRE: '1-Wire' };

// Short name of module type `type` („IO8”, „MDI”), the type itself when it has none.
function moduleShortName(type) {
  return MODULE_SHORT_NAMES[type] || type || '';
}

// Brief reference of port `port` of module `mod` („IO8 DIN 1”, port name of modules.js portShortName), '' without
// a module.
function portShortRef(mod, port) {
  return mod ? moduleShortName(mod.type) + ' ' + portShortName(port) : '';
}

// Polish name of a bound channel for the read-only port row: the board's outputs and inputs by their
// terminal („Przekaźnik K1” or „Wyjście DO1” by fixedOutputText() of connect_logic.js,
// „Wejście DI1”), any other channel by its label („ESP32 GPIO13”); the binding text itself for an
// unknown channel.
function fixedSourceName(ch, target) {
  if (!ch) return target;
  if (ch.builtin) return ch.kind === 'dout' ? fixedOutputText(ch.label) : 'Wejście ' + ch.label;
  return ch.label;
}

// Source cell of a read-only port row: the channel's name, a grey „brak” for a port without a source and a warn
// badge for a binding that names no known channel (the supply voltage has no row: it is not shown, op. 2026-11-26).
function fixedSourceCell(target, ch) {
  const cell = h('div', { class: 'prow-src' });
  if (target) {
    cell.append(h('span', { translate: 'no', text: fixedSourceName(ch, target) }));
    if (!ch) cell.append(h('span', { class: 'badge warn', text: 'nieznany kanał' }));
  } else {
    cell.append(h('span', { class: 'io-none', text: 'brak' }));
  }
  return cell;
}

// One read-only port row of the port table (operator 2026-11-16): CLU element (port name and range), its live
// state, the name in the OM project, the „Źródło” link and the board pin as text.
function fixedPortRow(mod, port) {
  const target = (mod.ports && mod.ports[port.id]) || '';
  const ch = channelOfTarget(target);
  const omName = mod.names && mod.names[port.id];
  const range = valueRange(port);
  const writable = port.kind === 'out' || port.kind === 'value_out';
  const anchor = target ? pluginAnchor(target, ch) : '';
  const link = anchor
    ? h('button', { type: 'button', class: 'link', text: 'Źródło', onclick: () => openPluginPane(anchor) }) : null;
  return h('tr', {},
    h('th', { scope: 'row' },
      h('b', { text: portShortName(port.id), translate: 'no',
        title: `${port.id} · ${writable ? 'odczyt i zapis' : 'tylko odczyt'}` }),
      range ? h('span', { class: 'prow-range', text: range }) : null),
    h('td', {}, portValueCell(mod.sn, typePorts(mod.type).indexOf(port), port)),
    h('td', {}, omName ? h('span', { class: 'sym', text: omName, translate: 'no' }) : null),
    h('td', {}, link),
    h('td', {}, fixedSourceCell(target, ch)));
}

// Table of the bound ports of a built-in module with its column heads; it scrolls inside its box on a phone.
function fixedPortTable(mod, ports) {
  const head = ['Element CLU', 'Stan', 'Nazwa w projekcie', '', 'Pin płytki'];
  return h('div', { class: 'ptbl-box', role: 'region', tabindex: '0', 'aria-label': 'Porty i ich źródła' },
    h('table', { class: 'ptbl' },
      h('thead', {}, h('tr', {}, head.map(t => t ? h('th', { scope: 'col', text: t })
        : h('th', { scope: 'col' }, h('span', { class: 'sr-only', text: 'Źródło' }))))),
      h('tbody', {}, ports.map(p => fixedPortRow(mod, p)))));
}

// Count of the bound board ports in the summary („4 porty płytki”).
function fixedPortCount(n) {
  return `${n} ${plural(n, 'port', 'porty', 'portów')} płytki`;
}

// Summary of a built-in module: the name (mono), the tag „wbudowany” with the lock, „<type> · SN …” and the
// count of the bound board ports.
function fixedSummary(mod, title, bound) {
  const tag = h('span', { class: 'tag mfixed-tag' }, lockIcon(), 'wbudowany');
  return h('summary', {}, title, tag,
    h('span', { class: 'sym', text: mod.type + ' · ' + moduleMeta(mod), translate: 'no' }),
    h('span', { class: 'badge', text: fixedPortCount(bound) }));
}

// Warning of a board whose fixed outputs are DC transistor switches (board.fixed_outputs "transistor", operator
// decision 4 of 2026-11-29: every user text of such a board says that no 230 V AC may be connected).
var FIXED_DC_WARNING = 'Wyjścia to klucze tranzystorowe prądu stałego do 40 V DC. Nie podłączaj 230 V AC – '
  + 'urządzenia sieciowe tylko przez zewnętrzny przekaźnik lub stycznik.';

// Note block of a built-in module (op. 2026-11-09, design §4): why it is locked; a closed set also says no other
// source can be wired (op. 2026-11-26: an open set has no add hint here, „Dodaj moduł” is in the page header);
// a board with transistor outputs adds the DC/230 V warning (FIXED_DC_WARNING).
function fixedNote() {
  return h('div', { class: 'mfixed' },
    h('p', { class: 'mfixed-h', text: 'Moduł wbudowany płytki' }),
    h('p', { text: 'Porty tego modułu są na stałe połączone z wejściami i wyjściami płytki. '
      + 'Tej konfiguracji nie można zmienić ani podłączyć do niej innych źródeł. '
      + 'Nieużywane porty zawsze wskazują 0.' }),
    fixedOutputKind() === 'transistor' ? h('p', { class: 'mfixed-warn', text: FIXED_DC_WARNING }) : null,
    modulesOpen() ? null
      : h('p', { text: 'Ta płytka ma stały zestaw modułów – innych źródeł nie można podłączyć.' }));
}

// Row of a built-in module of a locked set: the summary, the note block, the fact line, the bound
// ports only, one muted line counting the unbound ones, and the hub's 1-Wire table (scan allowed, no binding); no
// fields, no bulk bind, no „Usuń moduł”.
function fixedModuleCard(mod, index) {
  const id = 'mod-' + index;
  const title = h('b', { class: 'mrow-name', id: id + '-title', text: mod.name || mod.type, translate: 'no' });
  const info = typeInfo(mod.type);
  const ports = sourcePorts(mod.type);
  const bound = ports.filter(p => mod.ports && mod.ports[p.id]);
  const empty = ports.length - bound.length;
  return h('details', { class: 'mrow', 'aria-labelledby': title.id, 'data-key': moduleKey(mod), 'data-sn': mod.sn },
    fixedSummary(mod, title, bound.length),
    h('div', { class: 'mrow-body' },
      fixedNote(),
      moduleFacts(mod),
      bound.length ? fixedPortTable(mod, bound) : null,
      empty ? h('p', { class: 'mfixed-rest', text: `Pozostałe porty (${empty}) nie są podłączone i wskazują 0.` })
        : null,
      info && info.hub ? hubTable(mod, id) : null));
}
