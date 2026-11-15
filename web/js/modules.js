// "Moduły" tab: the TF-Bus modules of the panel and where every port takes its signal (docs/clu-plugins.md 5.2,
// docs/web-connections.md stage 2).  A bound port is one line: port | OM object | live state | source | „Zmień”;
// a port wired on the board shows a lock and no action; ports without a source form one chip row „Bez źródła”;
// both open the „Podłącz” dialog (connect.js, decisions in connect_logic.js).  Choosing a free ESP32 pin sets
// its mode in the pending change (D4): „Zapisz” writes PUT /api/plugins/config?id=esp32 first, then PUT
// /api/clu/devices with "rev" (409 when the list changed in between); a failed second write leaves the pin
// configured but unbound, the save bar shows it and keeps the change.  The save bar says the changes in words.  Ports
// are named as in Object Manager (D3); the supply voltage is a fact of the module line, not a port row.  Type, name
// and serial number are behind „Edytuj nazwę i numer” (a fixed module has none).  A hub module
// (DIGITAL_INPUT_MINI_FM, ANALOG_DIN) has one line
// „Termometry 1-Wire: n z 20 · … · Termometry →” to „Źródła”, where thermometers are bound (D2,
// onewire.js); only a
// locked board keeps its read-only table here.  „Podepnij
// kolejno…” binds an expander's channels to the ports of an IO module in order; the count shows the board's
// module limit (0.2.44).  A locked set ("locked", or board.module_set.locked of the status) is a read-only overview
// drawn by modules_fixed.js (0.5.9).  An open set ("open", "fixed_count", Z-794) keeps its first fixed_count TF-Bus
// modules like a fixed set and lets further modules be added, changed and removed after them.
'use strict';

var modulesState = null;
var modulesDirty = false;
// Channels of /api/plugins/state as { target, kind, label, off }; null = unknown (bindings read-only).
var modulesChannels = null;
// GET /api/plugins/onewire/sensors (limits, bus, candidates); null = unknown (the hub tables are read-only).
var modulesOneWire = null;

// Pending modes of the dialog: { channelId or expander binding text ("pcf1/p0"): mode key } (D4); only channels still
// bound count (modulesActiveModes).
var modulesModes = {};
// The board's source kinds besides the terminals, for the dialog's switch: { mqtt, modbus }.
var modulesPresent = {};
// The modules as read: [{ was: copy, live: the edited object }], to say the changes in words.
var modulesSaved = [];
// Keys (moduleKey) of the rows with „Edytuj nazwę i numer” open.
var modulesEditing = new Set();
// Save bar of the tab (productSaveBar, openclu_page.js), built by initModules().
var modulesBar = null;

// Polish names of the value kinds of numeric ports (GET /api/clu/devices types[].ports[].value).
var VALUE_KIND_NAMES = {
  voltage: 'napięcie zasilania', analog_in: 'wejście analogowe', analog_out: 'wyjście analogowe',
  temperature: 'temperatura', light: 'natężenie światła',
};

// Polish names of the module fields in the error paths of PUT /api/clu/devices.
var MODULE_FIELD_NAMES = { type: 'typ', sn: 'numer seryjny', name: 'nazwa', ports: 'porty',
  hub: 'moduł nadrzędny' };

// True when the board's module list is fixed (no add, remove, type or SN change; GET "fixed").
function modulesFixed() {
  return !!(modulesState && modulesState.fixed);
}

// True when the fixed set takes further modules after its own (GET "open").
function modulesOpen() {
  return modulesFixed() && !!modulesState.open;
}

// True when the module list cannot grow or shrink at all: a fixed set that is not open.
function modulesClosed() {
  return modulesFixed() && !modulesOpen();
}

// True when `mod` is one of the board's fixed modules (no remove, type or SN change): every module of a closed set,
// on an open set the first fixed_count TF-Bus modules of the list (the firmware keeps them first).
function isFixedModule(mod) {
  if (!modulesFixed()) return false;
  if (!modulesOpen()) return true;
  const own = ((modulesState && modulesState.modules) || []).filter(m => !isSensor(m));
  const at = own.indexOf(mod);
  return at >= 0 && at < (Number(modulesState.fixed_count) || 0);
}

// True when port `portId` of `mod` is wired on the board: `mod` is fixed module n of the set and GET
// "locked_bindings" lists port `portId` of module n (Z-794).
function isLockedPort(mod, portId) {
  const locks = (modulesState && modulesState.locked_bindings) || [];
  if (!locks.length || !isFixedModule(mod)) return false;
  const n = ((modulesState.modules) || []).filter(m => !isSensor(m)).indexOf(mod);
  return locks.some(l => l.module === n && l.port === portId);
}

// True when the whole page is an overview: a locked closed set (GET "locked" without "open", or the board's
// module_set of the status before the list is read); every module is then a built-in one.
function modulesLocked() {
  return (!!(modulesState && modulesState.locked) && modulesClosed()) || moduleSetLocked();
}

// True when `mod` is a built-in module of a locked set (GET "locked", op. 2026-11-09, Z-936): its name and every
// port are the board's wiring, the card is read-only (modules_fixed.js).  On a closed set every module, on an open
// set the first fixed_count TF-Bus modules; the user's further modules stay editable.
function fixedLocked(mod) {
  return (!!(modulesState && modulesState.locked) && isFixedModule(mod)) || moduleSetLocked();
}

// Splits an error path of PUT /api/clu/devices ("modules[1].sn", "modules[0].ports.din2") into the
// list index, the field and the rest; null for another path (e.g. "rev").
function moduleErrorPath(field) {
  const m = /^modules\[(\d+)\](?:\.(\w+))?(?:\.(.+))?$/.exec(field || '');
  return m ? { index: Number(m[1]), part: m[2] || '', rest: m[3] || '' } : null;
}

// Polish place of an error path for the message ("moduł 2, numer seryjny", "czujnik 1-Wire 1W 28…, numer
// seryjny"); the path itself when it is not a module path, '' without a path.
function moduleErrorPlace(field) {
  const at = moduleErrorPath(field);
  if (!at) return field || '';
  const part = at.part ? ', ' + (MODULE_FIELD_NAMES[at.part] || at.part) + (at.rest ? ' ' + at.rest : '') : '';
  const mod = modulesState && modulesState.modules && modulesState.modules[at.index];
  // A sensor has no row of its own: it is named by its device name, shown in its hub's table.
  if (mod && isSensor(mod)) return `czujnik 1-Wire ${mod.name || mod.sn}${part}`;
  return `moduł ${at.index + 1}${part}`;
}

// Shows a status line above the module list: progress in a quiet colour, `error` in the fault colour.
function setModuleMsg(text, error = false) {
  const el = $('#mod-msg');
  if (!el) return;
  el.textContent = text || '';
  el.classList.toggle('info', !error);
  el.classList.remove('ok');
}

// Line kept after a successful save until the next edit: Object Manager sees the change only after its
// „Odśwież moduły” (ok ink, docs/web-connections.md).
function setModulesSavedMsg() {
  setModuleMsg('Zapisano. W Object Managerze kliknij „Odśwież moduły”.');
  $('#mod-msg').classList.add('ok');
}

// Marks the list as edited and shows the save bar; the line of the last save and a shown save error go.
function markModulesDirty() {
  modulesDirty = true;
  if ($('#mod-msg').classList.contains('ok')) setModuleMsg('');
  setModulesSaveError('');
  refreshModuleSaveBar();
}

// Error line of the save bar ('' hides it).
function setModulesSaveError(text) {
  const el = $('#mod-save-err');
  el.textContent = text;
  el.hidden = !text;
}

// Name of a binding text for the save bar and the dialog: the source's main name, the text itself when unknown.
function modulesSourceName(target) {
  const ch = channelOfTarget(target);
  return ch ? connSourceText(ch).main : target;
}

// Every binding text of the edited list.
function modulesBoundTargets() {
  const out = new Set();
  for (const m of (modulesState && modulesState.modules) || []) {
    for (const t of Object.values(m.ports || {})) if (t) out.add(t);
  }
  return out;
}

// Pending pin modes that still count: only pins bound in the edit.
function modulesActiveModes() {
  return connActiveModes(modulesModes, modulesBoundTargets());
}

// True for a type of 1-Wire sensor device (the argument of the decisions in connect_logic.js).
function isSensorType(type) {
  const t = typeInfo(type);
  return !!(t && t.one_wire);
}

// The changes of the edit as { was, now } pairs: the modules as read (now = null when removed), then the new ones.
function modulesPairs() {
  const list = (modulesState && modulesState.modules) || [];
  const known = new Set(modulesSaved.map(x => x.live));
  return modulesSaved.map(x => ({ was: x.was, now: list.includes(x.live) ? x.live : null }))
    .concat(list.filter(m => !known.has(m)).map(m => ({ was: null, now: m })));
}

// Save bar of the tab: shown while the list has unsaved edits, with the changes in words („2 zmiany: …”), else
// the line about "Odśwież moduły" in Object Manager.
function refreshModuleSaveBar() {
  if (modulesBar) modulesBar.setDirty(modulesDirty);
  if (!modulesDirty || !modulesState) return;
  const notes = Object.entries(modulesActiveModes()).map(([id, mode]) => {
    const ch = channelOfTarget(id.includes('/') ? id : 'esp32/' + id);
    return connModeText(ch && ch.gpio !== undefined ? 'GPIO' + ch.gpio : (ch ? ch.label : id), mode);
  });
  const parts = connSummaryParts(connModuleChanges(modulesPairs(), modulesSourceName, isSensorType), notes);
  setText('mod-save-list', parts.head ? `${parts.head}: ${parts.text}`
    : 'Object Manager zobaczy je po „Odśwież moduły”.');
}

// Catalogue entry of a module type ({ name, one_wire, hub, sn_max, ports }), or null.
function typeInfo(type) {
  return ((modulesState && modulesState.types) || []).find(x => x.name === type) || null;
}

// True for a 1-Wire sensor device (ONE_WIRE): it lives in the table of its hub, not as a module row.
function isSensor(mod) {
  const t = typeInfo(mod.type);
  return !!(t && t.one_wire);
}

// Sensor devices of the list that hang on the hub with serial number `sn`.
function sensorsOf(sn) {
  return ((modulesState && modulesState.modules) || []).filter(m => isSensor(m) && sn && m.hub === sn);
}

// Ports of a module type from the catalogue ([{ id, kind, value?, unit?, min?, max? }]).
function typePorts(type) {
  const t = typeInfo(type);
  return (t && t.ports) || [];
}

// Ports of a module type that take a source: every port except the supply voltage (a constant reading of the
// module, shown in its fact line).
function sourcePorts(type) {
  return typePorts(type).filter(p => p.value !== 'voltage');
}

// Unit and range of a numeric port ("V, 0–10"), '' for another port.
function valueRange(port) {
  if (!port.value) return '';
  return `${VALUE_KIND_NAMES[port.value] || port.value}, ${port.min}–${port.max} ${port.unit}`;
}

// Group label of the channels of expander `e` in the binding select: „Wejścia płytki (PCF8574 0x22)”,
// „Przekaźniki płytki” for the board devices, „Ekspander pcf1” for an operator one.
function expGroupLabel(e) {
  if (!e.builtin) return 'Ekspander ' + e.id;
  const out = (e.channels || []).some(c => c.kind === 'dout');
  return out ? 'Przekaźniki płytki' : `Wejścia płytki (${expChipName(e)} ${i2cHex(e.addr)})`;
}

// Channels of the expanders of a state answer, board devices first: a board channel that is off is left out, a channel
// of an operator expander keeps its modes and mode, so the dialog offers it with the mode of the port (D4).
function expanderChannels(state, builtin) {
  const out = [];
  for (const e of (state.expanders || []).filter(x => !!x.builtin === builtin)) {
    for (const c of e.channels || []) {
      if (c.kind === 'off' && builtin) continue;
      out.push({ target: e.id + '/' + c.id, id: c.id, kind: c.kind, off: c.kind === 'off', exp: e.id, builtin,
        group: expGroupLabel(e), label: builtin ? c.id.toUpperCase() : e.id + ' ' + c.id,
        modes: builtin ? undefined : ['off', 'din', 'dout'], mode: c.kind });
    }
  }
  return out;
}

// Channel list of a /api/plugins/state answer in the order of the select groups: board devices, ESP32 pins,
// operator expanders, 1-Wire thermometers, MQTT channels, Modbus channels (of the config answer `modbus`, may be
// null); each with its binding text, kind, label and group; an ESP32 pin also with its modes (of the configuration
// answer `espCfg`, may be null) and current mode key for the „Podłącz” dialog.
function bindableChannels(state, modbus, espCfg) {
  const modes = {};
  for (const c of (espCfg && espCfg.channels) || []) modes[c.id] = c.modes;
  const esp = (state.channels || []).map(ch => ({ target: 'esp32/' + ch.id, id: ch.id, kind: ch.kind, esp: true,
    label: 'ESP32 ' + (ch.label || ch.id), off: ch.mode === 'off', ports: ch.ports, range_mv: ch.range_mv,
    group: 'ESP32 – piny', gpio: ch.gpio, connector: ch.connector, modes: modes[ch.id],
    mode: ch.kind === 'value' ? 'ain_value' : ch.mode, onewire: ch.taken_by === 'onewire',
    adc_value: hasFeature('adc_value') }));
  const mqtt = ((state.mqtt && state.mqtt.channels) || []).map(ch => ({ target: 'mqtt/' + ch.id, id: ch.id,
    kind: ch.dir === 'out' ? 'mqtt_out' : 'mqtt_in', label: 'MQTT ' + (ch.name ? `${ch.name} (${ch.id})` : ch.id),
    off: false, group: 'MQTT' }));
  const onewire = ((state.onewire && state.onewire.sensors) || []).filter(s => s.family !== 'other')
    .map(s => ({ target: 'onewire/' + s.rom, id: s.rom, kind: 'onewire', group: '1-Wire',
      label: '1-Wire ' + s.rom + (s.present ? ' (' + fmtTemp(s.temp) + ')' : ' (nie odpowiada)'), off: false }));
  const mb = ((modbus && modbus.channels) || []).map(c => ({ target: 'modbus/' + c.id, id: c.id,
    kind: 'mb_' + c.reg_type, label: 'Modbus ' + (c.name || c.id), off: false, group: 'Modbus' }));
  return expanderChannels(state, true).concat(esp, expanderChannels(state, false), onewire, mqtt, mb);
}

// Plugin channel of a binding text ("esp32/gpio6", "mqtt/temp"), or null when no known channel has it.
function channelOfTarget(target) {
  if (!modulesChannels || !target) return null;
  return modulesChannels.find(ch => ch.target === target) || null;
}

// Port label: the port id with the OM tree name when the loaded om.lua names it (F-45),
// e.g. "din0 – x100000003_DIN_01".
function portLabel(mod, port) {
  const name = mod.names && mod.names[port];
  return name ? port + ' – ' + name : port;
}

// Channel list for the dialog: a pin with a pending mode counts with that mode.
function pickerChannels() {
  const modes = modulesActiveModes();
  return (modulesChannels || []).map(ch => {
    const mode = modes[ch.esp ? ch.id : ch.target];
    return mode ? { ...ch, mode } : ch;
  });
}

// True for a port of `mod` bound in the list as read differently from the edit (the row carries the changed mark).
function portChanged(mod, portId) {
  const saved = modulesSaved.find(x => x.live === mod);
  const before = (saved && saved.was.ports && saved.was.ports[portId]) || '';
  return before !== ((mod.ports && mod.ports[portId]) || '');
}

// „zajęty” reason of binding `target` for the dialog of `portId` of `mod`: „DOUT 1 – stałe podpięcie
// płytki” or „DIN 1 – <module>”, '' when no other port holds it.
function portOwnerText(target, mod, portId) {
  for (const m of (modulesState && modulesState.modules) || []) {
    for (const [p, t] of Object.entries(m.ports || {})) {
      if (t !== target || (m === mod && p === portId)) continue;
      return `${portShortName(p)} – ${isLockedPort(m, p) ? CONN_LOCKED_WHY : (m.name || m.type)}`;
    }
  }
  return '';
}

// Puts the dialog's result for port `portId` of `mod` into the edit: 'detach' drops the binding, an item binds its
// source and records the mode the pin gets (D4).
function applyPortChoice(mod, portId, choice) {
  if (!mod.ports) mod.ports = {};
  if (choice === 'detach') {
    delete mod.ports[portId];
    return;
  }
  mod.ports[portId] = choice.target;
  const ch = channelOfTarget(choice.target);
  if (!ch || !ch.modes) return;
  const id = ch.esp ? ch.id : ch.target;
  if (choice.setMode) modulesModes[id] = choice.setMode; else delete modulesModes[id];
}

// Opens „Podłącz <port>” for `port` of `mod`; a choice goes into the pending changes and the row gets the
// focus back.
async function openPortDialog(mod, port) {
  if (!modulesChannels || document.documentElement.dataset.auth !== 'admin') return;
  const current = (mod.ports && mod.ports[port.id]) || '';
  const items = connSourceItems({ channels: pickerChannels(), type: mod.type, port, current,
    noScreen: !!lastStatus && displayState(lastStatus) === 'none',
    ownerOf: target => portOwnerText(target, mod, port.id) });
  const kinds = connKinds(items, modulesPresent);
  const pinSets = items.some(i => i.setMode);
  const om = mod.names && mod.names[port.id];
  const choice = await openConnectDialog({ title: 'Podłącz ' + portShortName(port.id),
    sub: [om, mod.name || mod.type, valueRange(port)].filter(Boolean).join(' · '), items, kinds,
    kind: connStartKind(kinds, items), canDetach: !!current,
    note: (item, kind) => (kind === 'pins' && pinSets ? connModeNote(port.kind, port.id) : '') });
  if (!choice) return;
  applyPortChoice(mod, port.id, choice);
  markModulesDirty();
  modulesFocus = { sn: mod.sn, port: port.id };
  renderModules();
}

// Id of the element of „Źródła” that shows channel `ch` (bound as `target`): the terminal row of an ESP32 or
// expander
// channel, the pane of MQTT, 1-Wire or Modbus; '' for an unknown channel.
function pluginAnchor(target, ch) {
  if (!ch || !target) return '';
  if (target.startsWith('esp32/') || ch.exp) return 'chan-' + (ch.esp ? ch.id : termDomId(target));
  const views = { mqtt: 'mqtt-view', onewire: 'ow-view', modbus: 'mb-view' };
  return views[target.split('/')[0]] || '';
}

// Head of a port row: the port as OM names it (the id and the access in the title), its live value (modvalues.js),
// the OM tree name (mono badge), range, an unknown channel badge and the „Źródło” link that opens
// „Źródła”
// at the row of the bound channel (on the port's own line, so a bound port stays one row).
function portRowHead(mod, port, current, ch) {
  const omName = mod.names && mod.names[port.id];
  const range = valueRange(port);
  const writable = port.kind === 'out' || port.kind === 'value_out';
  const anchor = current ? pluginAnchor(current, ch) : '';
  const link = anchor
    ? h('button', { type: 'button', class: 'link', text: 'Źródło', onclick: () => openPluginPane(anchor) }) : null;
  return h('div', { class: 'prow-id' },
    h('b', { text: portShortName(port.id), translate: 'no',
      title: `${port.id} · ${writable ? 'odczyt i zapis' : 'tylko odczyt'}` }),
    portValueCell(mod.sn, typePorts(mod.type).indexOf(port), port),
    omName ? h('span', { class: 'sym', text: omName, translate: 'no' }) : null,
    range ? h('span', { class: 'prow-range', text: range }) : null,
    current && !ch ? h('span', { class: 'badge warn', text: 'nieznany kanał' }) : null, link);
}

// 12 px lock of a port wired on the board.
function lockIcon() {
  const ns = 'http://www.w3.org/2000/svg';
  const svg = document.createElementNS(ns, 'svg');
  svg.setAttribute('class', 'lock');
  svg.setAttribute('viewBox', '0 0 12 12');
  svg.setAttribute('role', 'img');
  svg.setAttribute('aria-label', CONN_LOCKED_WHY);
  const title = document.createElementNS(ns, 'title');
  title.textContent = CONN_LOCKED_WHY;
  const body = document.createElementNS(ns, 'path');
  body.setAttribute('d', 'M3 5.5h6a1 1 0 0 1 1 1V10a1 1 0 0 1-1 1H3a1 1 0 0 1-1-1V6.5a1 1 0 0 1 1-1z');
  body.setAttribute('fill', 'currentColor');
  const bow = document.createElementNS(ns, 'path');
  bow.setAttribute('d', 'M4 5.5V4a2 2 0 0 1 4 0v1.5');
  bow.setAttribute('fill', 'none');
  bow.setAttribute('stroke', 'currentColor');
  bow.setAttribute('stroke-width', '1.3');
  svg.append(title, body, bow);
  return svg;
}

// Source cell of a port line: the source's name (a link to its row on „Źródła” when it has one), the GPIO in
// mono, a lock for a board binding and a warn badge for a binding that names no known channel or a range that does
// not fit.
function portSourceCell(mod, port, current, ch) {
  const name = ch ? connSourceText(ch) : { main: current, sub: '' };
  const anchor = pluginAnchor(current, ch);
  const main = anchor
    ? h('button', { type: 'button', class: 'link pl-src-name', text: name.main, translate: 'no',
      title: 'Pokaż na stronie „Źródła”', onclick: () => openPluginPane(anchor) })
    : h('span', { class: 'pl-src-name', text: name.main, translate: 'no' });
  const bound = ch && ch.kind === 'value' ? valuePortOf(ch, mod.type, port.id) : null;
  return h('span', { class: 'pl-src' }, main,
    name.sub ? h('span', { class: 'pl-gp', text: name.sub, translate: 'no' }) : null,
    isLockedPort(mod, port.id) ? lockIcon() : null,
    !ch ? h('span', { class: 'badge warn', text: 'nieznany kanał' }) : null,
    bound && !bound.fit ? h('span', { class: 'badge warn', text: 'zakres' }) : null);
}

// Line of a bound port in one fixed height: port (id, access and range in the title), OM object, live state, source
// and „Zmień” (none on a port wired on the board, none without the channel list).
function portLine(mod, port) {
  const current = mod.ports[port.id];
  const ch = channelOfTarget(current);
  const writable = port.kind === 'out' || port.kind === 'value_out';
  const range = valueRange(port);
  const changed = portChanged(mod, port.id);
  const action = isLockedPort(mod, port.id) || !modulesChannels ? null
    : h('button', { type: 'button', class: 'link needs-auth', text: 'Zmień', 'data-port': port.id,
      'aria-label': 'Zmień źródło ' + portShortName(port.id), onclick: () => openPortDialog(mod, port) });
  return h('div', { class: 'pline' + (changed ? ' changed' : '') },
    h('span', { class: 'pl-port', translate: 'no',
      title: `${port.id} · ${writable ? 'odczyt i zapis' : 'tylko odczyt'}${range ? ' · ' + range : ''}` },
    portShortName(port.id), changed ? h('span', { class: 'pl-dot', title: 'zmiana niezapisana' }) : null),
    h('span', { class: 'pl-om', translate: 'no', text: (mod.names && mod.names[port.id]) || '–' }),
    h('span', { class: 'pl-val' }, portValueCell(mod.sn, typePorts(mod.type).indexOf(port), port)),
    portSourceCell(mod, port, current, ch),
    h('span', { class: 'pl-act' }, action));
}

// Table of the bound ports of `mod` with its column names, or null without one.
function portLines(mod, ports) {
  const bound = ports.filter(p => mod.ports && mod.ports[p.id]);
  if (!bound.length) return null;
  return h('div', { class: 'plines', role: 'group', 'aria-label': 'Podłączone porty' },
    h('div', { class: 'pline cols', 'aria-hidden': 'true' }, h('span', { text: 'Port' }),
      h('span', { text: 'Obiekt w OM' }), h('span', { text: 'Stan' }), h('span', { text: 'Źródło' }), h('span')),
    bound.map(p => portLine(mod, p)));
}

// One warning sentence per bound voltage channel whose range does not fit its port, with the inputs that fit.
function portWarnings(mod, ports) {
  const out = [];
  for (const p of ports) {
    const ch = channelOfTarget(mod.ports && mod.ports[p.id]);
    const bound = ch && ch.kind === 'value' ? valuePortOf(ch, mod.type, p.id) : null;
    if (!bound || bound.fit) continue;
    out.push(h('p', { class: 'pl-warn', text: `${portShortName(p.id)}: zakres kanału nie pasuje: ` +
      `${connRangeText(ch, bound)}. Podepnij do ${ainAdvice(bound.fit_ports) || 'innego wejścia'}.` }));
  }
  return out;
}

// Chip row „Bez źródła”: one dashed chip per port without a source, opening the dialog; for a measuring port one
// sentence about what Lua sees.  Null when every port has a source.
function freePortChips(mod, ports) {
  const free = ports.filter(p => !(mod.ports && mod.ports[p.id]));
  if (!free.length) return null;
  const off = !modulesChannels;
  const measuring = free.some(p => p.kind === 'value');
  return h('div', { class: 'pfree-wrap' }, h('div', { class: 'pfree', role: 'group',
    'aria-label': 'Porty bez źródła' }, h('span', { class: 'legend', text: 'Bez źródła' }),
    free.map(p => h('button', { type: 'button', class: 'chip needs-auth', text: portShortName(p.id), translate: 'no',
      'data-port': p.id, disabled: off, title: (mod.names && mod.names[p.id]) || p.id,
      onclick: () => openPortDialog(mod, p) }))),
  measuring ? h('p', { class: 'hint',
    text: 'Port pomiarowy bez źródła: Lua widzi stan „brak danych” CLU.' }) : null);
}

// Number of the ports of `mod` with a binding (plugins.js has its own boundPorts for the plugin view).
function boundPortCount(mod) {
  return Object.values(mod.ports || {}).filter(Boolean).length;
}

// Rating line under the module name: the serial number (the type is the first field of the card).
function moduleMeta(mod) {
  return `SN ${mod.sn || '–'}`;
}

// Fact line at the top of an unfolded module row: „stały – nie można go usunąć ani zmienić numeru” for a
// board module and „zasilanie 24,0 V” (the live supply voltage, modvalues.js) for a type with a voltage port;
// null when the module has neither.
function moduleFacts(mod) {
  const parts = [];
  if (isFixedModule(mod)) parts.push(h('span', { text: 'stały – nie można go usunąć ani zmienić numeru' }));
  const all = typePorts(mod.type);
  const supply = all.find(p => p.value === 'voltage');
  if (supply) {
    parts.push(h('span', { class: 'mfact-supply' }, 'zasilanie ', portValueCell(mod.sn, all.indexOf(supply), supply)));
  }
  // A fixed module has no fields to edit; the locked overview draws this line without the action too.
  if (!isFixedModule(mod) && !modulesLocked()) {
    const open = modulesEditing.has(moduleKey(mod));
    // The whole part is login-only: its separator (.mfacts span + span) must not stay behind in the read-only view.
    parts.push(h('span', { class: 'needs-auth' }, h('button', { type: 'button', class: 'link',
      text: 'Edytuj nazwę i numer', 'aria-expanded': String(open), onclick: () => toggleModuleEdit(mod) })));
  }
  return parts.length ? h('p', { class: 'mfacts' }, parts) : null;
}

// Opens or closes the fields of `mod` („Edytuj nazwę i numer”).
function toggleModuleEdit(mod) {
  const key = moduleKey(mod);
  if (modulesEditing.has(key)) modulesEditing.delete(key); else modulesEditing.add(key);
  renderModules();
}

// One labelled field of a module card; `id` connects the label to the control.
function moduleField(id, label, control, width) {
  control.id = id;
  return h('div', { class: 'field ' + width }, h('label', { for: id, text: label }), control);
}

// Takes the modules of `list` off the module list.
function dropModules(list) {
  modulesState.modules = modulesState.modules.filter(m => list.indexOf(m) < 0);
}

// "Usuń moduł": asks first, then takes the module (and the 1-Wire sensors hanging on it) off the list (the
// panel changes on "Zapisz moduły").
async function removeModule(mod) {
  const name = mod.name || mod.type;
  const sensors = sensorsOf(mod.sn);
  const also = sensors.length ? ` Odepniesz też ${sensors.length} ${plural(sensors.length, 'czujnik', 'czujniki',
    'czujników')} 1-Wire tego modułu.` : '';
  const ok = await ask({ title: 'Usunąć moduł?', danger: true, ok: 'Usuń moduł',
    body: [`${name} (${mod.type}, ${moduleMeta(mod)}) zniknie z listy razem z podpięciami portów.${also} ` +
      'openClu zmieni się po „Zapisz moduły”; w Object Managerze moduł zniknie po „Odśwież moduły”.'] });
  if (!ok) return;
  dropModules([mod].concat(sensors));
  markModulesDirty();
  renderModules();
}

// ---------------------------------------------------------------- 1-Wire sensors of a hub (13.6)

// Key of a candidate: its ROM, or its MQTT channel when the channel names no ROM.
function owKey(c) {
  return c.rom || ('mqtt:' + ((c.sources || [])[0] || {}).id);
}

// Source of free candidate `c`: the bus (the CLU's own wire), else the only one.
function owSource(c) {
  const list = c.sources || [];
  return list.find(x => x.kind === 'bus') || list[0] || null;
}

// The sensor device of the list bound to any source of `c` (its port `temp` names the source), or null.
function owBound(c) {
  const targets = (c.sources || []).map(x => x.target);
  return ((modulesState && modulesState.modules) || [])
    .find(m => isSensor(m) && m.ports && targets.indexOf(m.ports.temp) >= 0) || null;
}

// Last two levels of an MQTT topic with an ellipsis in front of the rest: "/kc868/temps/28b4c73bb222074a"
// gives the ellipsis, "/temps/28b4c73bb222074a".
function owTopicTail(topic) {
  const parts = (topic || '').split('/');
  return parts.length > 2 ? '…/' + parts.slice(-2).join('/') : (topic || '');
}

// Polish name of a source: „magistrala 1-Wire ow2 · GPIO13” or „MQTT …/temps/28b4…” (the channel id
// without a topic).
function owSourceText(x) {
  if (x.kind === 'bus') {
    return 'magistrala 1-Wire ' + (x.bus || '') + (x.gpio !== undefined ? ' · GPIO' + x.gpio : '');
  }
  return 'MQTT ' + (x.topic ? owTopicTail(x.topic) : x.id + ' (temat po podpięciu)');
}

// Value and age of a source: „21,5 °C · 12 s temu”, „—” without a value.
function owValueText(x) {
  if (!x || !x.has_value) return '—';
  const value = x.kind === 'bus' ? fmtTemp(x.temp) : String(x.value).replace('.', ',') + ' °C';
  return `${value} · ${mqttAge(x.age_s || 0)}`;
}

// State badge of candidate `c` in the table of hub `hub`: where it is bound, then lost / paused and the
// MQTT source without a timeout (never lost).
function owStateBadges(c, hub) {
  const bound = owBound(c);
  const src = bound ? (c.sources || []).find(x => x.target === bound.ports.temp) : owSource(c);
  const out = [];
  if (bound && bound.hub === hub.sn) out.push(h('span', { class: 'badge', text: 'podpięty tu' }));
  else if (bound) {
    const other = (modulesState.modules || []).find(m => !isSensor(m) && m.sn === bound.hub);
    out.push(h('span', { class: 'badge off', text: 'podpięty do: ' + (other ? other.name || other.type : bound.hub),
      translate: 'no' }));
  } else out.push(h('span', { class: 'badge off', text: 'wolny' }));
  if (src && src.paused) out.push(h('span', { class: 'badge off', text: 'wstrzymany' }));
  else if (src && src.lost) out.push(h('span', { class: 'badge warn', text: 'zgubiony' }));
  if (src && src.kind === 'mqtt' && !src.timeout_s) {
    out.push(h('span', { class: 'badge warn', text: 'bez limitu czasu – nie będzie zgubiony',
      title: 'Ustawienia MQTT: „brak danych po” 0 s – czujnik nie zostanie zgłoszony jako zgubiony.' }));
  }
  if (c.duplicate) out.push(h('span', { class: 'badge warn', text: 'ten sam ROM w innym kanale' }));
  return out;
}

// „Skanuj”: asks the bus for a scan and reads the candidates again after the scan had time to run.
async function owScan(btn) {
  btn.disabled = true;
  try {
    await api('/api/plugins/onewire/scan', { method: 'POST' });
    toast('Skanowanie magistrali 1-Wire…');
    await new Promise(r => setTimeout(r, 4000));
    modulesOneWire = await api('/api/plugins/onewire/sensors').catch(() => modulesOneWire);
    renderModules();
  } catch (e) {
    toast('Nie zeskanowano: ' + (e.message || 'błąd'), 'err');
  } finally {
    btn.disabled = false;
  }
}

// ID cell: the ROM in mono with the SN the CLU gives it, or „bez ROM” for an MQTT channel without one.
function owIdCell(c) {
  if (!c.rom) return h('div', { class: 'ow-c ow-id' }, h('span', { class: 'ow-rom none', text: 'bez ROM' }));
  return h('div', { class: 'ow-c ow-id' }, h('span', { class: 'ow-rom', text: c.rom, translate: 'no' }),
    h('span', { class: 'sym', text: 'SN ' + c.sn, translate: 'no' }));
}

// Source cell: the name of the bound source, else of the source a binding would use.
function owSourceCell(c, bound) {
  const list = c.sources || [];
  const src = bound ? list.find(x => x.target === bound.ports.temp) : owSource(c);
  const text = src ? owSourceText(src) : 'nieznane źródło';
  return h('div', { class: 'ow-c ow-src', title: src && src.topic ? src.topic : text }, text);
}

// Live temperature of sensor device `sensor` (its port `temp`, modvalues.js): what the CLU reads from it now.
function owLiveValue(sensor) {
  const port = typePorts(sensor.type)[0] || { id: 'temp', kind: 'value', value: 'temperature', unit: '°C' };
  return portValueCell(sensor.sn, 0, port);
}

// One row of the read-only table: id | source | value (the live temperature of a sensor bound here, else the source's
// own value and age) | state.
function owRow(c, hub) {
  const bound = owBound(c);
  const src = bound ? (c.sources || []).find(x => x.target === bound.ports.temp) : owSource(c);
  const row = h('div', { class: 'ow-row' + (src && (src.lost || src.paused) ? ' faint' : '') },
    owIdCell(c), owSourceCell(c, bound),
    h('div', { class: 'ow-c ow-val num' }, bound && bound.hub === hub.sn ? owLiveValue(bound) : owValueText(src)),
    h('div', { class: 'ow-c ow-state' }, owStateBadges(c, hub)));
  return [row];
}

// Row of a sensor of this hub whose source is in no candidate (MQTT channel removed, bus off): its device name
// and binding text.
function owOrphanRow(sensor, hub) {
  const target = (sensor.ports && sensor.ports.temp) || '';
  return h('div', { class: 'ow-row' },
    h('div', { class: 'ow-c ow-id' }, h('span', { class: 'ow-rom', text: sensor.name || '', translate: 'no' }),
      h('span', { class: 'sym', text: 'SN ' + sensor.sn, translate: 'no' })),
    h('div', { class: 'ow-c ow-src', title: target }, target ? 'nieznane źródło (' + target + ')' : 'bez źródła'),
    h('div', { class: 'ow-c ow-val num' }, owLiveValue(sensor)),
    h('div', { class: 'ow-c ow-state' },
      h('span', { class: 'badge warn', text: 'podpięty tu, źródło nie działa' })));
}

// Empty state of the read-only hub table: no sensor list (the read failed), or no sensor (a locked board binds none
// from the page, so it only names the bus).
function owEmptyText() {
  if (!modulesOneWire) return 'Lista czujników niedostępna.';
  return 'Brak czujników: włącz magistralę 1-Wire i zeskanuj ją (Płytka).';
}

// Thermometers of hub `hub` that do not answer now: a bound candidate whose source is lost or has no value.
function owSilentCount(hub) {
  return ((modulesOneWire && modulesOneWire.candidates) || []).filter(c => {
    const bound = owBound(c);
    if (!bound || bound.hub !== hub.sn) return false;
    const src = (c.sources || []).find(x => x.target === bound.ports.temp);
    return !src || src.lost || !src.has_value;
  }).length;
}

// The line of a hub module on an editable board: count, whether they answer, the link to „Termometry” (D2).
function hubLine(hub) {
  const lim = (modulesOneWire && modulesOneWire.limits) || { per_hub: 20 };
  return h('p', { class: 'ow-hubline' },
    connOwHubLine(sensorsOf(hub.sn).length, lim.per_hub, owSilentCount(hub)), ' · ',
    h('button', { type: 'button', class: 'link', text: 'Termometry →', onclick: () => openPluginPane('ow-view') }));
}

// Read-only table „Czujniki 1-Wire” of hub module `hub` on a locked board: legend with the count, „Skanuj”, the
// candidates and the sensors of this hub without a known source.
function hubTable(hub, id) {
  const lim = (modulesOneWire && modulesOneWire.limits) || { per_hub: 20, total: 160 };
  const mine = sensorsOf(hub.sn);
  const cands = (modulesOneWire && modulesOneWire.candidates) || [];
  const shown = new Set();
  const rows = [];
  for (const c of cands) {
    const bound = owBound(c);
    if (bound) shown.add(bound);
    rows.push(...owRow(c, hub));
  }
  for (const sensor of mine) if (!shown.has(sensor)) rows.push(owOrphanRow(sensor, hub));
  // Every bus counts: scan allowed while one is on, busy while one scans (buses[]; the single "bus" is deprecated).
  const list = (modulesOneWire && modulesOneWire.buses) || [];
  const bus = { enabled: list.some(b => b.state !== 'off'), scanning: list.some(b => b.scanning) };
  const scan = h('button', { type: 'button', class: 'quiet needs-auth', text: bus.scanning ? 'Skanowanie…' : 'Skanuj',
    disabled: !bus.enabled || bus.scanning, title: bus.enabled ? '' : 'magistrale 1-Wire są wyłączone (Płytka)' });
  scan.addEventListener('click', () => owScan(scan));
  const room = `czujniki: ${mine.length} z ${lim.per_hub}`;
  const empty = !rows.length ? h('p', { class: 'hint ow-empty', text: owEmptyText() }) : null;
  return h('section', { class: 'ow-hub ro', 'aria-labelledby': id + '-ow' },
    h('div', { class: 'ow-head' },
      h('h3', { class: 'legend', id: id + '-ow', text: 'Czujniki 1-Wire' }),
      h('span', { class: 'ow-room', text: room }), scan),
    h('div', { class: 'ow-cols', 'aria-hidden': 'true' },
      ['ID termometru', 'Źródło', 'Wartość', 'Stan'].map(t => h('span', { text: t }))),
    h('div', { class: 'ow-rows' }, rows), empty);
}

// ---------------------------------------------------------------- bulk bind („Podepnij kolejno…”)

// Module types with the bulk bind action.
var BULK_TYPES = ['IO_MODULE_DIN_8', 'DIGITAL_INPUT_MINI_FM'];

// Port name in capitals with the number from 1 ("din0" -> "DIN1").
function portNo(id) {
  return id.replace(/(\d+)$/, n => String(Number(n) + 1)).toUpperCase();
}

// Sources of a bulk bind of `mod`: per expander and channel kind whose channels free for this module cover every
// port of the matching kind, { label, pairs: [{ port, target, ch }] } in channel order.
function bulkSources(mod) {
  const out = [];
  const byGroup = {};
  for (const ch of modulesChannels || []) {
    if (!ch.exp || ch.off) continue;
    const key = ch.exp + ':' + ch.kind;
    (byGroup[key] = byGroup[key] || []).push(ch);
  }
  for (const list of Object.values(byGroup)) {
    const kind = list[0].kind === 'dout' ? 'out' : 'in';
    const ports = typePorts(mod.type).filter(p => p.kind === kind);
    // A channel bound to a port of another module is not free; one bound here may move.
    const free = list.filter(ch => !otherModuleUses(ch.target, mod));
    if (!ports.length || free.length < ports.length) continue;
    const pairs = ports.map((p, i) => ({ port: p.id, target: free[i].target, ch: free[i] }));
    const ch0 = list[0];
    const name = x => (ch0.builtin ? x.toUpperCase() : x);
    const span = `${name(pairs[0].ch.id)}–${name(pairs[pairs.length - 1].ch.id)}`;
    const src = !ch0.builtin ? `Ekspander ${ch0.exp} ${span}`
      : (kind === 'out' ? `Przekaźniki ${span}` : `Wejścia ${span} płytki`);
    out.push({ label: `${src} → ${portNo(pairs[0].port)}–${portNo(pairs[pairs.length - 1].port)}`, pairs });
  }
  return out;
}

// True when a port of a module other than `mod` is bound to `target`.
function otherModuleUses(target, mod) {
  return ((modulesState && modulesState.modules) || []).some(m => m !== mod &&
    Object.values(m.ports || {}).includes(target));
}

// „Podepnij kolejno…”: quiet button, disabled with the reason when no source has enough free channels.
function bulkButton(mod) {
  const none = !modulesChannels || !bulkSources(mod).length;
  return h('div', { class: 'bulk-row needs-auth' }, h('button', { type: 'button', class: 'quiet', disabled: none,
    title: none ? 'brak ekspandera z wolnymi kanałami na wszystkie porty' : '', text: 'Podepnij kolejno…',
    onclick: () => bulkBind(mod) }));
}

// Dialog of a bulk bind: source select, „Zastąp istniejące podpięcia”, the preview of the pairs;
// „Podepnij” puts
// the pairs into the draft (nothing is saved).
async function bulkBind(mod) {
  const sources = bulkSources(mod);
  if (!sources.length) return;
  const sel = h('select', { id: 'bulk-src' }, sources.map((s, i) => h('option', { value: String(i), text: s.label })));
  const repl = h('input', { type: 'checkbox', id: 'bulk-repl' });
  const list = h('ul', { class: 'bulk-pairs', 'aria-live': 'polite' });
  const draw = () => {
    list.replaceChildren(...sources[Number(sel.value)].pairs.map(p => {
      const cur = mod.ports && mod.ports[p.port];
      const keep = cur && cur !== p.target && !repl.checked;
      return h('li', { class: keep ? 'faint' : '' }, h('b', { class: 'mono', text: portNo(p.port) }), ' ← ',
        h('span', { class: 'mono', translate: 'no', text: p.ch.label }),
        keep ? h('span', { class: 'meta', text: ` (zostaje: ${cur})` }) : null);
    }));
  };
  sel.addEventListener('change', draw);
  repl.addEventListener('change', draw);
  draw();
  const ok = await ask({ title: `Podepnij kolejno – ${mod.name || mod.type}`, ok: 'Podepnij', body: [
    h('div', { class: 'field' }, h('label', { for: 'bulk-src', text: 'Źródło' }), sel),
    h('label', { class: 'check' }, repl, 'Zastąp istniejące podpięcia'), list,
    h('p', { class: 'hint', text: 'Podpięcia trafią do zmian modułów; zapisze je „Zapisz moduły”.' })] });
  if (!ok) return;
  if (!mod.ports) mod.ports = {};
  let n = 0;
  for (const p of sources[Number(sel.value)].pairs) {
    if (mod.ports[p.port] && !repl.checked) continue;
    // The channel leaves its old port of this module first (one channel, one port).
    for (const [k, t] of Object.entries(mod.ports)) if (t === p.target) delete mod.ports[k];
    mod.ports[p.port] = p.target;
    n++;
  }
  markModulesDirty();
  renderModules();
  toast(`Podpięto ${n} ${plural(n, 'port', 'porty', 'portów')} – zapisz moduły.`);
}

// Modules added on this page and not saved yet: only they may pick a type (operator 2026-10-13: the type of a
// device is never changed – remove it and add a new one; the firmware refuses it too, TypeChanged).
var newModules = new WeakSet();

// Keys of the module rows by module object, and the last key given.
var moduleKeys = new WeakMap();
var moduleKeySeq = 0;

// Key of a module row that survives a redraw and an edit of its fields (the object's identity).
function moduleKey(mod) {
  if (!moduleKeys.has(mod)) moduleKeys.set(mod, 'm' + (++moduleKeySeq));
  return moduleKeys.get(mod);
}

// Type select of the module row `id`: every pickable type (ONE_WIRE is not one: a sensor is bound in the table of
// its hub), locked on a board with a fixed module set or for a saved module; a change asks before it unbinds the
// sensors of a hub and lets a default name follow the type.
function moduleTypeSelect(mod, id) {
  const typeSel = h('select', { name: id + '-type', autocomplete: 'off' }, ...((modulesState.types || [])
    .filter(t => !t.one_wire).map(t => h('option', { value: t.name, text: t.name, selected: t.name === mod.type }))));
  if (isFixedModule(mod)) {
    typeSel.disabled = true;
    typeSel.title = 'Zestaw modułów tej płytki jest stały.';
  } else if (!newModules.has(mod)) {
    typeSel.disabled = true;
    typeSel.title = 'Typu nie można zmienić – usuń moduł i dodaj nowy.';
  }
  typeSel.addEventListener('change', async () => {
    const next = typeInfo(typeSel.value);
    const sensors = sensorsOf(mod.sn);
    // A type that carries no sensors drops the ones hanging on this module (asked first).
    if (sensors.length && !(next && next.hub) && !await ask({ title: 'Zmienić typ modułu?', danger: true,
      ok: 'Zmień typ', body: [`${typeSel.value} nie ma magistrali 1-Wire: ${sensors.length} ` +
        `${plural(sensors.length, 'czujnik zostanie odpięty', 'czujniki zostaną odpięte',
          'czujników zostanie odpiętych')}.`] })) {
      typeSel.value = mod.type;
      return;
    }
    if (sensors.length && !(next && next.hub)) dropModules(sensors);
    // A default name (the type name or empty) follows the type, a name typed by hand stays (operator's board:
    // a mini named „IO_MODULE_DIN_8” after its type was changed).
    if (!mod.name || mod.name === mod.type) mod.name = typeSel.value;
    mod.type = typeSel.value;
    markModulesDirty();
    renderModules();
  });
  return typeSel;
}

// Summary line of a module row: the name `title`, the type badge when the name differs, `meta`, the 1-Wire sensor
// count of a hub and the pill with the bound ports out of `ports` (the ports that take a source, sourcePorts()).
function moduleSummary(mod, title, meta, info, ports) {
  const bound = boundPortCount(mod);
  const pill = ports.length ? h('span', { class: 'badge' + (bound ? '' : ' off'),
    text: `podpięte ${bound} z ${ports.length}` }) : null;
  const sensorCount = info && info.hub ? sensorsOf(mod.sn).length : 0;
  const owPill = sensorCount ? h('span', { class: 'sym', text: `1-Wire: ${sensorCount}`, translate: 'no' }) : null;
  return h('summary', {}, title,
    mod.name && mod.name !== mod.type ? h('span', { class: 'sym', text: mod.type, translate: 'no' }) : null,
    meta, owPill, pill);
}

// Fields of a module row behind „Edytuj nazwę i numer”: type, name, serial number and „Usuń moduł”; null
// while closed and for a fixed module.  `title` and `meta` of the summary follow the typing.
function moduleEditFields(mod, id, title, meta) {
  if (isFixedModule(mod) || !modulesEditing.has(moduleKey(mod))) return null;
  const typeSel = moduleTypeSelect(mod, id);
  const name = h('input', { type: 'text', name: id + '-name', maxlength: '32', value: mod.name || '',
    autocomplete: 'off', translate: 'no' });
  name.addEventListener('input', () => {
    mod.name = name.value;
    title.textContent = mod.name || mod.type;
    markModulesDirty();
  });
  // Text with a numeric keyboard, not type=number (F25): arrow keys and the wheel must never change a serial number.
  const sn = h('input', { type: 'text', name: id + '-sn', autocomplete: 'off', inputmode: 'numeric',
    pattern: '[0-9]*', maxlength: '10', spellcheck: 'false', value: mod.sn || '', translate: 'no' });
  sn.addEventListener('input', () => {
    const old = mod.sn;
    // Only digits count as a number ("1e3" or "12a" is NaN, which snMessage() rejects).
    const v = sn.value.trim();
    mod.sn = v === '' ? '' : (/^\d+$/.test(v) ? Number(v) : NaN);
    // The sensors of a hub name it by its SN: they follow the change.
    for (const s of sensorsOf(old)) s.hub = mod.sn;
    meta.textContent = moduleMeta(mod);
    markModulesDirty();
    // A shown error follows the typing; a new one waits for blur, so half a number is not called wrong.
    if (sn.hasAttribute('aria-invalid')) setFieldError(sn, snMessage(mod));
  });
  sn.addEventListener('blur', () => setFieldError(sn, snMessage(mod)));
  return h('div', { class: 'medit' }, h('div', { class: 'mfields' },
    moduleField(id + '-type', 'Typ', typeSel, 'w-m'),
    moduleField(id + '-name', 'Nazwa', name, 'w-m'),
    moduleField(id + '-sn', 'Numer seryjny', sn, 'w-s')),
  h('div', { class: 'mod-foot' }, h('button', { type: 'button', class: 'danger needs-auth', text: 'Usuń moduł',
    onclick: () => removeModule(mod) })));
}

// Row of one module: a summary line (name, type and serial number as mono badges, a pill with the bound ports) that
// unfolds into the fact line, the fields when opened, the lines of the bound ports, the chip row of the free ones and
// the hub table.  No card per module: the rows share the one housing of the page.
function moduleCard(mod, index) {
  if (fixedLocked(mod)) return fixedModuleCard(mod, index);
  const id = 'mod-' + index;
  const title = h('b', { class: 'mrow-name', id: id + '-title', text: mod.name || mod.type, translate: 'no' });
  const meta = h('span', { class: 'sym', text: moduleMeta(mod), translate: 'no' });
  const info = typeInfo(mod.type);
  const ports = sourcePorts(mod.type);
  const bulk = BULK_TYPES.includes(mod.type) ? bulkButton(mod) : null;
  return h('details', { class: 'mrow', 'aria-labelledby': title.id, 'data-key': moduleKey(mod), 'data-sn': mod.sn },
    moduleSummary(mod, title, meta, info, ports),
    h('div', { class: 'mrow-body' },
      moduleFacts(mod),
      moduleEditFields(mod, id, title, meta),
      bulk,
      portLines(mod, ports),
      portWarnings(mod, ports),
      freePortChips(mod, ports),
      info && info.hub ? hubLine(mod) : null));
}

// Module count of the „Moduły” header and the state of „Dodaj moduł” for `count` drawn module rows: the board
// limit disables it when full; a fixed set or the GATE identity hides it.
function renderModuleCount(count) {
  const lim = lastStatus && lastStatus.board && lastStatus.board.limits && lastStatus.board.limits.modules;
  // A closed fixed set is always full by design: only its count.
  setText('mod-count', lim && !modulesClosed() ? `${count} z ${lim.max}` : String(count));
  const add = $('#mod-add');
  const full = !!lim && count >= lim.max;
  add.disabled = full;
  add.title = full ? `Limit tej płytki: ${lim.max} ${plural(lim.max, 'moduł', 'moduły', 'modułów')}` : '';
  // A closed fixed module set has no "Dodaj moduł" (the firmware refuses a changed set, FixedModules); an open one
  // takes modules after its own; the GATE identity has no TF-Bus modules.
  add.hidden = isGate(lastStatus) || modulesClosed();
}

// Notes under the module rows: the GATE identity in place of the list, the empty state for `count` 0 rows and the
// missing plugin channel list (bindings cannot change then; only when a module outside the locked built-in ones is
// drawn, fixedLocked()).
function renderModulesNotes(root, count) {
  // GATE identity: no TF-Bus modules; the list is kept on the panel and returns with the CLU identity.
  const gate = isGate(lastStatus);
  if (gate) {
    root.replaceChildren(h('p', { class: 'empty' },
      'openClu działa jako bramka Modbus (CLU_GATE_MODBUS) i nie ma modułów TF-Bus. Lista modułów ' +
        'jest zachowana ' +
      'i wróci po przełączeniu na CLU. ',
      h('a', { href: '#g-grenton', text: 'Zmień w Ustawieniach → CLU',
        onclick: (e) => { e.preventDefault(); gotoSettings('g-grenton', 'clu_identity'); } })));
  } else if (!count) {
    root.append(h('p', { class: 'empty', text: 'Brak modułów. Dodaj pierwszy moduł TF-Bus.' }));
  }
  // Only when a drawn module takes bindings (a built-in module of a locked set has none to change).
  const editable = ((modulesState && modulesState.modules) || []).some(m => !isSensor(m) && !fixedLocked(m));
  if (!modulesChannels && editable) {
    root.append(h('p', { class: 'hint',
      text: 'Lista kanałów wtyczek niedostępna – podpięć nie da się teraz zmienić.' }));
  }
}

// Phone layout of the page (below the 960 px desktop breakpoint of the shell): one module row open at a time
// (op. 2026-11-07, Z-935 module rows).
var MODULE_PHONE_QUERY = '(max-width: 959.98px)';

// Once per list `root`: on the phone layout, opening a module row folds the other open rows.  The toggle event does
// not bubble, so the list listens in the capture phase.
function keepOneRowOpen(root) {
  if (root.dataset.oneOpen) return;
  root.dataset.oneOpen = '1';
  root.addEventListener('toggle', (e) => {
    const row = e.target;
    if (!row.matches || !row.matches('details.mrow') || !row.open || !matchMedia(MODULE_PHONE_QUERY).matches) return;
    $$('details.mrow', root).forEach(d => { if (d !== row && d.open) d.open = false; });
  }, true);
}

// Draws every module row (the 1-Wire sensors go into the tables of their hubs), the empty state and the
// note about read-only bindings; keeps the open state of the rows across redraws (by module, so a removed
// row does not pass its state on).
function renderModules() {
  const root = $('#mod-list');
  if (!root || !modulesState) return;
  const open = new Set($$('details.mrow', root).filter(d => d.open).map(d => d.dataset.key));
  // A locked set is an overview: its rows start unfolded (later draws keep what the operator folded).
  const first = !$$('details.mrow', root).length && modulesLocked();
  const all = modulesState.modules || [];
  const rows = all.map((mod, i) => (isSensor(mod) ? null : moduleCard(mod, i))).filter(Boolean);
  root.replaceChildren(...rows);
  const phone = matchMedia(MODULE_PHONE_QUERY).matches;
  $$('details.mrow', root).forEach((d, i) => { d.open = (first && (!phone || i === 0)) || open.has(d.dataset.key); });
  keepOneRowOpen(root);
  renderModuleCount(rows.length);
  renderModulesNotes(root, rows.length);
  refreshModuleSaveBar();
  applyModulesFocus();
  applyModuleValues();
}

// Port to focus once "Moduły" has drawn ({ sn, port }): the port of the last dialog.
var modulesFocus = null;

// Unfolds the module and focuses the port of the pending focus request, when that row is drawn.
function applyModulesFocus() {
  if (!modulesFocus) return;
  const row = $(`#mod-list details[data-sn="${modulesFocus.sn}"]`);
  if (!row) return;
  row.open = true;
  const action = $(`button[data-port="${modulesFocus.port}"]`, row);
  modulesFocus = null;
  if (action) {
    action.scrollIntoView({ block: 'center' });
    action.focus({ preventScroll: true });
  }
}

// Message for the serial number of module `mod` (empty, outside 1…sn_max of its type, or taken by another
// device of the list), or '' when it is valid.  The panel checks the same on save (grenton_devices.cpp).
function snMessage(mod) {
  const info = typeInfo(mod.type);
  const max = (info && info.sn_max) || 2147483647;
  if (mod.sn === '' || mod.sn === undefined || mod.sn === null) return 'Wpisz numer seryjny modułu.';
  const n = Number(mod.sn);
  if (!Number.isInteger(n) || n < 1 || n > max) return `Numer seryjny to liczba od 1 do ${max}.`;
  const other = (modulesState.modules || []).find(m => m !== mod && Number(m.sn) === n);
  return other ? `Numer ${n} ma już ${other.name || other.type} – każde urządzenie musi mieć inny.` : '';
}

// Checks the serial numbers of every module row before saving: shows each message under its field, unfolds
// the first wrong row and focuses its field.  Returns true when all are valid.
function validateModules() {
  const wrong = (modulesState.modules || []).filter(m => !isSensor(m) && snMessage(m));
  if (!wrong.length) return true;
  // The field of a wrong module has to be on the page to carry its message.
  for (const m of wrong) if (!isFixedModule(m)) modulesEditing.add(moduleKey(m));
  renderModules();
  let first = null;
  (modulesState.modules || []).forEach((mod, i) => {
    if (isSensor(mod)) return;
    const input = document.getElementById(`mod-${i}-sn`);
    const text = snMessage(mod);
    if (input) setFieldError(input, text);
    if (text && !first) first = input;
  });
  if (first) {
    first.closest('details').open = true;
    first.focus();
  }
  return false;
}

// Remembers the list as read, for the save bar's words.
function rememberModules() {
  modulesSaved = modulesState.modules.map(live => ({ live, was: JSON.parse(JSON.stringify(live)) }));
  modulesModes = {};
}

// Loads the module list and the plugin channels (unless there are unsaved edits) and draws them.
async function loadModules() {
  if (modulesDirty && modulesState) return;
  setModuleMsg('Wczytywanie modułów…');
  try {
    modulesState = await api('/api/clu/devices');
    if (!modulesState.modules) modulesState.modules = [];
    rememberModules();
    const state = await api('/api/plugins/state').catch(() => null);
    const modbus = await api('/api/plugins/config?id=modbus').catch(() => null);
    const espCfg = await api('/api/plugins/config?id=esp32').catch(() => null);
    modulesChannels = state ? bindableChannels(state, modbus, espCfg) : null;
    modulesPresent = { mqtt: hasFeature('mqtt'), modbus: hasFeature('modbus') };
    modulesOneWire = await api('/api/plugins/onewire/sensors').catch(() => null);
    setModuleMsg('');
    renderModules();
  } catch (e) {
    showModulesLoadError(e);
  }
}

// A failed read: no list to edit, so "Dodaj moduł" is off with its reason, the count is "–" and the message
// offers "Spróbuj ponownie" (an older list already shown stays, with the button off until a read works).
function showModulesLoadError(e) {
  const add = $('#mod-add');
  add.disabled = true;
  add.title = 'Lista modułów nie została wczytana.';
  setText('mod-count', '–');
  const el = $('#mod-msg');
  el.classList.remove('info');
  el.replaceChildren('Nie udało się wczytać modułów: ' + (e.message || 'błąd') + '. ',
    h('button', { type: 'button', class: 'link', text: 'Spróbuj ponownie', onclick: () => loadModules() }));
}

// Forgets the loaded list after another tab saved it, so the next visit reads it again (unsaved edits
// are kept; their save then gets 409 and asks for a refresh).
function loadModulesFresh() {
  if (!modulesDirty) modulesState = null;
}

// Serial number offered for a new module of type `type` (docs/web-connections.md D5): the first panel number + n
// (n from 1) that no device of the list has, so never the panel's own number; '' when the panel number is unknown
// or the next free one is above the type's sn_max.  The operator may change it.
function suggestModuleSn(type) {
  const panel = Number(modulesState && modulesState.panel_sn);
  if (!Number.isInteger(panel) || panel < 1) return '';
  const used = new Set(((modulesState && modulesState.modules) || []).map(m => Number(m.sn)));
  let sn = panel + 1;
  while (used.has(sn)) sn++;
  const info = typeInfo(type);
  const max = (info && info.sn_max) || 2147483647;
  return sn <= max ? sn : '';
}

// Adds a module of the first catalogue type with the suggested serial number (suggestModuleSn).
function addModule() {
  if (!modulesState || $('#mod-add').disabled) return;
  const type = (modulesState.types && modulesState.types[0] && modulesState.types[0].name) || 'IO_MODULE_DIN_8';
  const added = { type, sn: suggestModuleSn(type), name: type, ports: {} };
  newModules.add(added);
  modulesEditing.add(moduleKey(added));
  modulesState.modules.push(added);
  markModulesDirty();
  renderModules();
  // The new module is the last row (sensors have none): unfold it and select its serial number, so typing
  // replaces the suggestion.
  const rows = $$('#mod-list .mrow');
  const last = rows[rows.length - 1];
  const sn = last && $('input[name$="-sn"]', last);
  if (last) last.open = true;
  if (sn) {
    sn.focus();
    sn.select();
  }
}

// "Odrzuć": drops the unsaved edits and reads the list again.
async function discardModules() {
  setModulesSaveError('');
  modulesEditing.clear();
  modulesDirty = false;
  modulesState = null;
  refreshModuleSaveBar();
  await loadModules();
}

// Body of PUT /api/clu/devices: the modules with their non-empty bindings and the rev read with the
// list.
function modulesBody() {
  return {
    schema: 1,
    rev: modulesState.rev,
    // Only a 1-Wire sensor carries "hub" (a missing one is refused by the panel with a message).
    modules: (modulesState.modules || []).map(mod => {
      const info = typeInfo(mod.type);
      return connDeviceItem(info && info.one_wire ? mod : Object.assign({}, mod, { hub: undefined }));
    }),
  };
}

// Writes the pending modes of the channels of expander `id` ({ channelId: mode }): the configuration is read again, so
// only the modes change, then PUT /api/plugins/config?id=<id> with its rev.
async function saveExpanderModes(id, modes) {
  const cfg = await api('/api/plugins/config?id=' + encodeURIComponent(id));
  await api('/api/plugins/config?id=' + encodeURIComponent(id), { method: 'PUT',
    body: { rev: cfg.rev, channels: connExpanderChannels(cfg, modes) } });
}

// Writes the pending modes (D4), when there are any: the ESP32 pins (the configuration is read again, so only the modes
// change, then PUT /api/plugins/config?id=esp32), then the expander channels per expander.  Returns true when something
// was written; the channel list follows it and the modes are no longer pending, so a retry of the second write does
// not repeat them.
async function savePinModes() {
  const modes = modulesActiveModes();
  const keys = Object.keys(modes);
  if (!keys.length) return false;
  const pins = Object.fromEntries(Object.entries(modes).filter(([k]) => !k.includes('/')));
  if (Object.keys(pins).length) {
    const cfg = await api('/api/plugins/config?id=esp32');
    await api('/api/plugins/config?id=esp32', { method: 'PUT', body: connConfigWithModes(cfg, pins) });
  }
  const byExp = {};
  for (const k of keys.filter(x => x.includes('/'))) {
    const [exp, chan] = k.split('/');
    (byExp[exp] = byExp[exp] || {})[chan] = modes[k];
  }
  for (const [exp, list] of Object.entries(byExp)) await saveExpanderModes(exp, list);
  for (const ch of modulesChannels || []) {
    const mode = modes[ch.esp ? ch.id : ch.target];
    if (mode) ch.mode = mode;
  }
  modulesModes = {};
  return true;
}

// Shows a failed save: the status line, the save bar (the change stays) and a toast; a wrong field of a module opens
// its fields and gets the focus.  `pinsWritten`: the pin modes went through and only the bindings did not.
function showModulesSaveError(e, pinsWritten) {
  const place = moduleErrorPlace(e.field);
  const why = (e.message || 'błąd') + (place ? ' (' + place + ')' : '');
  setModuleMsg('Nie zapisano: ' + why + '.', true);
  setModulesSaveError((pinsWritten ? 'Tryb zacisku zapisany, podłączenie nie: ' : 'Nie zapisano: ') + why + '.');
  toast('Nie zapisano modułów: ' + (e.message || 'błąd'), 'err', 7000);
  const at = moduleErrorPath(e.field);
  if (!at || !['type', 'name', 'sn', 'hub'].includes(at.part)) return;
  const mod = modulesState.modules[at.index];
  if (mod && !isFixedModule(mod) && !isSensor(mod)) {
    modulesEditing.add(moduleKey(mod));
    renderModules();
  }
  const control = document.getElementById(`mod-${at.index}-${at.part}`);
  if (control) control.focus();
}

// Saves the changes in the order of docs/web-connections.md: the pin modes, then the list with its rev; on success
// reloads it (new rev) and leaves the line about "Odśwież moduły" in OM; a rejection keeps the change, says it in
// the save bar and names the module and its field.
async function saveModules() {
  if (!modulesState || !validateModules()) return;
  setModuleMsg('Zapisywanie…');
  setModulesSaveError('');
  let pinsWritten = false;
  try {
    pinsWritten = await savePinModes();
    await api('/api/clu/devices', { method: 'PUT', body: modulesBody() });
    modulesDirty = false;
    modulesState = null;
    modulesEditing.clear();
    refreshModuleSaveBar();
    await loadModules();
    setModulesSavedMsg();
    toast('Zapisano moduły.');
  } catch (e) {
    showModulesSaveError(e, pinsWritten);
    refreshModuleSaveBar();
    // 409: someone saved the list in between; the edits are based on an old list.
    if (e.status === 409 && await ask({ title: 'Wczytać listę modułów od nowa?',
      body: ['Lista zmieniła się od wczytania. Twoje niezapisane zmiany przepadną.'], ok: 'Wczytaj' })) {
      await discardModules();
    }
  }
}

// Wires the buttons of the tab and the warning before leaving the page with unsaved edits (called once
// from boot.js).
function initModules() {
  $('#mod-add').addEventListener('click', addModule);
  // The shared bar disables its button while the save runs; the product shows the result itself (false).
  modulesBar = productSaveBar('mod-savebar', {
    onSave: async () => { await saveModules(); return false; },
    onCancel: discardModules,
  }, [h('span', { class: 'savebar-detail', id: 'mod-save-list' }),
    h('span', { class: 'savebar-detail fault-ink', id: 'mod-save-err', role: 'alert', hidden: true })]);
  // The edits live only in this page: closing or reloading it with unsaved ones asks first.
  window.addEventListener('beforeunload', e => {
    if (modulesDirty) e.preventDefault();
  });
}
