// Decisions of the „Podłącz” dialog (docs/web-connections.md stage 2, 0.5.55) without the DOM: which sources
// fit a module port and which ports fit a source, the state of every item („wolny”, „zajęty: …”), the mode
// an ESP32 pin gets when it is chosen for a port (D4), the sentence under the list, the words of the save bars and
// the body of PUT /api/plugins/config?id=esp32 with those modes.  Every function takes its data as arguments and
// returns plain values, so the page checks (scripts/test/web/web_fixed_check.py) call them directly with the a2v3
// fixture.
//  Used by modules.js („Moduły”), plugins.js („Wtyczki”) and connect.js (the dialog); only plural() of
// util.js is used.
'use strict';

// Names of the board's fixed outputs, one and several, by the kind its spec states (GET /api/status
// board.fixed_outputs, op. 2026-11-29): relays on the KC868 boards, transistor outputs on the Waveshare
// ESP32-S3-POE-ETH-8DI-8DO.
var FIXED_OUTPUT_NAMES = { relay: ['Przekaźnik', 'Przekaźniki'], transistor: ['Wyjście', 'Wyjścia'] };

// Kind of the board's fixed outputs from board.fixed_outputs of the first status (boot.js boardInfo) or the last
// one; '' before a status.
function fixedOutputKind() {
  const b = (typeof boardInfo !== 'undefined' && boardInfo) ||
    (typeof lastStatus !== 'undefined' && lastStatus && lastStatus.board);
  return (b && b.fixed_outputs) || '';
}

// Name of the board's fixed outputs: one („Przekaźnik”, „Wyjście”) or, with `many`, several
// („Przekaźniki”, „Wyjścia”); '' while the kind is unknown (before the first status) or has no name, so
// a relay board never shows a wrong word.
function fixedOutputName(many) {
  const names = FIXED_OUTPUT_NAMES[fixedOutputKind()];
  return names ? names[many ? 1 : 0] : '';
}

// Text `rest` after the output name („Przekaźnik K1”, „Wyjścia DO1–DO8”), `rest` alone while the name is
// unknown (fixedOutputName()).
function fixedOutputText(rest, many) {
  const name = fixedOutputName(many);
  return name ? `${name} ${rest}` : rest;
}

// Module port kind -> channel kinds that may be bound to it (input ports take analog inputs through their
// threshold).  MQTT input channels feed inputs and numeric inputs, MQTT output channels read outputs and analog
// outputs (docs/clu-plugins.md 12); a 1-Wire thermometer feeds the temperature port of a ONE_WIRE sensor module or of
// a SmartPanel only (13); an ESP32 voltage channel ("value") feeds ANALOG_DIN AIN1–6 only (the firmware lists them
// in the channel's "ports"); the supply voltage takes no channel.  Modbus channels by register type (docs/api.md
// "Modbus plugin"): an input takes a coil or discrete input, an output a coil, an analog input any register, an
// analog output a holding register.
var CHANNEL_KINDS_OF_PORT = { in: ['din', 'ain', 'mqtt_in', 'mb_coil', 'mb_discrete'],
  out: ['dout', 'mqtt_out', 'mb_coil'],
  value: ['mqtt_in', 'onewire', 'value', 'mb_holding', 'mb_input'], value_out: ['mqtt_out', 'mb_holding'] };

// ESP32 channel mode key -> module port kind it may drive or be driven by (docs/clu-plugins.md 4.4).  "ain_value" is
// the voltage variant of "ain" (stored as {"mode":"ain","value":true}), a source of an ANALOG_DIN AnalogIN.
var PORT_KIND_OF_MODE = { din: 'in', ain: 'in', dout: 'out', ain_value: 'value' };

// Module port kind -> mode key a pin gets when it is chosen for that port (D4, op. 2026-10-29).
var CONN_MODE_OF_PORT = { out: 'dout', in: 'din', value: 'ain_value' };

// Mode keys in the save bar sentence „GPIO4 będzie wyjściem cyfrowym” and the dialog note (Polish cases).
var CONN_MODE_NAMES = { dout: 'wyjście cyfrowe', din: 'wejście cyfrowe',
  ain_value: 'wejście analogowe – napięcie' };
var CONN_MODE_INSTR = { dout: 'wyjściem cyfrowym', din: 'wejściem cyfrowym',
  ain_value: 'wejściem analogowym (napięcie)' };

// Source kinds of the dialog's switch in their order, with the reason shown when a kind has nothing for the port.
var CONN_KINDS = [
  { id: 'pins', label: 'Zaciski płytki', empty: 'brak zacisków pasujących do tego portu' },
  { id: 'mqtt', label: 'MQTT',
    empty: 'brak kanałów MQTT pasujących do tego portu – dodaj je w „Źródła” › „MQTT”' },
  { id: 'modbus', label: 'Modbus',
    empty: 'brak kanałów Modbus pasujących do tego portu – dodaj je w „Źródła” › „Modbus”' },
  { id: 'onewire', label: '1-Wire', empty: 'brak termometrów 1-Wire' },
];

// Reason of an item bound to a port wired on the board (GET "locked_bindings", Z-794).
var CONN_LOCKED_WHY = 'stałe podpięcie płytki';

// Mode key of a channel's options: "ain_value" for an analog input in the voltage variant, the mode otherwise.
function modeKey(opts) {
  return opts.mode === 'ain' && opts.value ? 'ain_value' : opts.mode;
}

// Port id as Object Manager and the module's label name it: the letters in capitals and the number from 1
// („din0” gives „DIN 1”, „dout7” „DOUT 8”); a port without a number stays as it is („temp”).
function portShortName(id) {
  const m = /^([a-z]+)(\d+)$/.exec(id || '');
  return m ? m[1].toUpperCase() + ' ' + (Number(m[2]) + 1) : (id || '');
}

// Port `portId` of a module of type `type` as voltage channel `ch` may feed it ({ id, range_v, fit, fit_ports }), or
// null: only the ANALOG_DIN inputs the firmware lists in the channel's "ports".
function valuePortOf(ch, type, portId) {
  if (type !== 'ANALOG_DIN') return null;
  const p = (ch.ports || []).find(x => x.id === portId);
  if (!p) return null;
  return { ...p, fit_ports: (ch.ports || []).filter(x => x.fit).map(x => x.id) };
}

// Whether channel `ch` (as built by bindableChannels of modules.js) is offered for `port` of a module of type `type`
// by its current kind: a 1-Wire thermometer only for a ONE_WIRE sensor object (like on the CLU), a register only for
// an analog input (lib modbus_runtime reg_fits), a value channel only with a matching input, the backlight only on a
// controller with a screen (`noScreen` false) or when the port is already bound to it (`current`), never a pin that
// is off (it would save but never work).  Returns { ain } (the value input of a value channel, else null), or null.
function channelOffer(ch, type, port, current, noScreen) {
  const kinds = CHANNEL_KINDS_OF_PORT[port.kind] || [];
  if (!kinds.includes(ch.kind)) return null;
  if (ch.off && current !== ch.target) return null;
  if (ch.kind === 'onewire' && type !== 'ONE_WIRE' && port.value !== 'temperature') return null;
  if (ch.kind.startsWith('mb_') && port.kind === 'value' && port.value !== 'analog_in') return null;
  const ain = ch.kind === 'value' ? valuePortOf(ch, type, port.id) : null;
  if (ch.kind === 'value' && !ain) return null;
  if (ch.target === 'esp32/backlight' && current !== ch.target && noScreen) return null;
  return { ain };
}

// How ESP32 pin `pin` ({ mode: mode key, modes: modes of the pin, onewire, adc_value }) fits a port of kind
// `portKind`: { setMode: null } when its mode already fits, { setMode: <mode key> } when choosing it switches the
// pin to the mode of the port (D4), null when the pin can never feed that port (no such mode on the pin, or the pin
// is a 1-Wire bus).
function connPinFit(pin, portKind) {
  const want = CONN_MODE_OF_PORT[portKind];
  if (!want || pin.onewire) return null;
  if (PORT_KIND_OF_MODE[pin.mode] === portKind) return { setMode: null };
  const modes = pin.modes || [];
  const allowed = want === 'ain_value' ? !!pin.adc_value && modes.includes('ain') : modes.includes(want);
  return allowed ? { setMode: want } : null;
}

// Port kinds pin `pin` may feed from the „Wtyczki” row: the kind of its mode, or for a pin that is off every kind
// one of its modes can take (the mode then follows the chosen port, D4); none for a 1-Wire bus pin.
function connPortKindsOfPin(pin) {
  if (pin.onewire) return [];
  if (pin.mode && pin.mode !== 'off') return PORT_KIND_OF_MODE[pin.mode] ? [PORT_KIND_OF_MODE[pin.mode]] : [];
  const modes = pin.modes || [];
  const out = [];
  if (modes.includes('dout')) out.push('out');
  if (modes.includes('din') || modes.includes('ain')) out.push('in');
  if (modes.includes('ain') && pin.adc_value) out.push('value');
  return out;
}

// Source kind of a channel for the dialog's switch: MQTT, Modbus, 1-Wire by the binding text, every other channel
// (ESP32 pins, board relays and inputs, expanders) is a board terminal.
function connKindOf(target) {
  const plugin = String(target || '').split('/')[0];
  return ['mqtt', 'modbus', 'onewire'].includes(plugin) ? plugin : 'pins';
}

// Name of a channel in the dialog and the save bar: { main, sub } – an ESP32 pin by its connector on the board
// („P7 pin 1 (FIO1)”, sub „GPIO4”), the backlight as „Podświetlenie ekranu”, a board relay or input by
// its terminal („Przekaźnik K1”, „Wyjście DO1” by fixedOutputText()), any other channel by its label.
function connSourceText(ch) {
  if (ch.target === 'esp32/backlight') return { main: 'Podświetlenie ekranu', sub: '' };
  if (ch.esp) {
    const gpio = ch.gpio !== undefined ? 'GPIO' + ch.gpio : '';
    return { main: ch.connector || gpio || ch.label, sub: ch.connector ? gpio : '' };
  }
  if (ch.builtin) return { main: ch.kind === 'dout' ? fixedOutputText(ch.label) : 'Wejście ' + ch.label, sub: '' };
  return { main: ch.label, sub: '' };
}

// "0–5 V do portu 0–10 V" of a voltage channel `ch` and an input `port` it does not fit.
function connRangeText(ch, port) {
  const v = (ch.range_mv || 0) / 1000;
  return `0–${v.toLocaleString('pl-PL', { maximumFractionDigits: 2 })} V do portu 0–${port.range_v} V`;
}

// How channel `ch` fits `port`: { setMode, ain }, or null when it is not offered.  An ESP32 pin with known modes goes
// by connPinFit (its mode follows the port), an expander channel with its modes too, every other channel by its current
// kind (channelOffer).
function connChannelFit(ch, type, port, current, noScreen) {
  if (!ch.modes) {
    const offer = channelOffer(ch, type, port, current, noScreen);
    return offer ? { setMode: null, ain: offer.ain } : null;
  }
  const fit = connPinFit(ch, port.kind);
  if (!fit) return null;
  const ain = port.kind === 'value' ? valuePortOf(ch, type, port.id) : null;
  if (port.kind === 'value' && !ain) return null;
  return { setMode: fit.setMode, ain };
}

// Items of the dialog for port `port` (catalogue entry) of a module of type `type` currently bound to `current`:
// every channel of `channels` that fits, in channel order, as { target, kind, main, sub, state, why, setMode, warn }.
// `state` is „current” (bound to this port), „taken” (`ownerOf(target)` names another port: `why` is its
// text) or „free”; `setMode` is the mode an ESP32 pin gets (D4); `warn` a range that does not fit.  A current
// binding that names no known channel is kept as a „current” item with the warning „nieznany kanał”.
function connSourceItems({ channels, type, port, current, noScreen, ownerOf }) {
  const out = [];
  for (const ch of channels || []) {
    const fit = connChannelFit(ch, type, port, current, noScreen);
    if (!fit) continue;
    const owner = ch.target === current ? '' : ownerOf(ch.target);
    const text = connSourceText(ch);
    out.push({ target: ch.target, kind: connKindOf(ch.target), main: text.main, sub: text.sub,
      state: ch.target === current ? 'current' : (owner ? 'taken' : 'free'), why: owner || '', setMode: fit.setMode,
      warn: fit.ain && !fit.ain.fit ? connRangeText(ch, fit.ain) : '' });
  }
  if (current && !out.some(i => i.target === current) && !(channels || []).some(c => c.target === current)) {
    out.push({ target: current, kind: connKindOf(current), main: current, sub: '', state: 'current', why: '',
      setMode: null, warn: 'nieznany kanał' });
  }
  return out;
}

// Switch of the source kinds for `items`: every kind with an item, plus the kinds of `present` (the board has MQTT,
// Modbus) even without one; { id, label, count, disabled, why } in CONN_KINDS order, „Zaciski płytki” always. A
// kind with no item is disabled with its reason.
function connKinds(items, present) {
  return CONN_KINDS.filter(k => k.id === 'pins' || (present && present[k.id]) || items.some(i => i.kind === k.id))
    .map(k => {
      const count = items.filter(i => i.kind === k.id).length;
      return { id: k.id, label: k.label, count, disabled: count === 0, why: count === 0 ? k.empty : '' };
    });
}

// Kind the dialog opens with: the kind of the current binding, else the first kind with an item, else the first.
function connStartKind(kinds, items) {
  const cur = items.find(i => i.state === 'current');
  if (cur && kinds.some(k => k.id === cur.kind)) return cur.kind;
  const first = kinds.find(k => !k.disabled);
  return (first || kinds[0] || { id: 'pins' }).id;
}

// Items of the dialog of ESP32 pin `pin` ({ target, mode, modes, onewire, adc_value, ports }) in „Wtyczki”: the
// ports of every module of `modules` (sensors left out by `isSensorType(type)`) whose kind the pin may feed
// (connPortKindsOfPin), the supply voltage never, an AnalogIN only when the firmware lists it for the pin, as { key:
// 'sn:port', module, port, portKind, main, sub, state, why, setMode, warn, group }.  `boundOf(key)` is the target
// bound to the port in the edit ('' for none), `lockedKeys` the ports wired on the board, `labelOf(target)` the name
// of another source for „zajęty: …”, `typePortsOf(type)` the catalogue ports, `skipSns` the serial numbers
// of the built-in modules of a locked set, whose ports are never offered (connFixedLockedSns, Z-936).
function connPortItems({ pin, modules, typePortsOf, isSensorType, boundOf, lockedKeys, labelOf, skipSns }) {
  const kinds = pin.kind ? null : connPortKindsOfPin(pin);
  const out = [];
  for (const m of modules || []) {
    if (connSkipModule(m, isSensorType, skipSns)) continue;
    for (const p of typePortsOf(m.type)) {
      if (p.value === 'voltage') continue;
      if (kinds ? !kinds.includes(p.kind) : !channelOffer(pin, m.type, p, boundOf(m.sn + ':' + p.id), false)) continue;
      const ain = p.kind === 'value' ? valuePortOf(pin, m.type, p.id) : null;
      if (p.kind === 'value' && !ain) continue;
      const key = m.sn + ':' + p.id;
      const owner = boundOf(key);
      const why = owner && owner !== pin.target
        ? (lockedKeys && lockedKeys.has(key) ? CONN_LOCKED_WHY : labelOf(owner)) : '';
      out.push(connPortItem(m, p, key, pin, owner, why, ain));
    }
  }
  return out;
}

// True when module `m` gives no item: a sensor (`isSensorType`) or a built-in module of a locked set (`skipSns`).
function connSkipModule(m, isSensorType, skipSns) {
  return isSensorType(m.type) || !!(skipSns && skipSns.has(m.sn));
}

// One item of connPortItems: port `p` of module `m` for `pin`, held by `owner` (a binding text or '').
function connPortItem(m, p, key, pin, owner, why, ain) {
  const mine = owner === pin.target;
  return { key, module: m, port: p.id, portKind: p.kind, main: portShortName(p.id),
    sub: (m.names && m.names[p.id]) || '', state: mine ? 'current' : (owner ? 'taken' : 'free'), why,
    setMode: pin.kind || PORT_KIND_OF_MODE[pin.mode] === p.kind ? null : CONN_MODE_OF_PORT[p.kind],
    warn: ain && !ain.fit ? connRangeText(pin, ain) : '', group: `${m.name || m.type} · SN ${m.sn}` };
}

// Ports wired on the board as a Set of 'sn:port' keys of the module list `devices` (GET /api/clu/devices):
// "locked_bindings" name module n of the board's set (the first TF-Bus modules, sensors not counted; on an open set
// only the first fixed_count).
function connLockedPortKeys(devices, isSensorType) {
  const out = new Set();
  if (!devices || !devices.fixed) return out;
  const own = (devices.modules || []).filter(m => !isSensorType(m.type));
  const count = devices.open ? (Number(devices.fixed_count) || 0) : own.length;
  for (const l of devices.locked_bindings || []) {
    if (l.module < count && own[l.module]) out.add(own[l.module].sn + ':' + l.port);
  }
  return out;
}

// Serial numbers of the built-in modules of a locked set (op. 2026-11-09, Z-936) as a Set, from the module list
// `devices` (GET /api/clu/devices "locked"): every TF-Bus module of a closed set, the first fixed_count of an open
// one; empty without a locked set.
function connFixedLockedSns(devices, isSensorType) {
  const out = new Set();
  if (!devices || !devices.fixed || !devices.locked) return out;
  const own = (devices.modules || []).filter(m => !isSensorType(m.type));
  const count = devices.open ? (Number(devices.fixed_count) || 0) : own.length;
  own.slice(0, count).forEach(m => out.add(m.sn));
  return out;
}

// Line under the „Podłącz” list on a board with a locked set (Z-936): the built-in ports are not offered.
var CONN_FIXED_NOTE = 'Porty modułu wbudowanego są stałe – aby podłączyć źródło, dodaj nowy moduł ';

// Text of the item state for its tag and accessible name: „wolny”, „podłączony tutaj” or „zajęty:
// <why>”.
function connStateText(item) {
  if (item.state === 'current') return 'podłączony tutaj';
  if (item.state === 'taken') return 'zajęty' + (item.why ? ': ' + item.why : '');
  return 'wolny';
}

// Sentence under the dialog's list for a port of kind `portKind` with id `portId` (accepted wording, op.
// 2026-10-29): the mode a free terminal gets, for an output also its start state; '' for a port without a pin mode.
function connModeNote(portKind, portId) {
  const mode = CONN_MODE_OF_PORT[portKind];
  if (!mode) return '';
  const prefix = /^([a-z]+)/.exec(portId || '');
  const name = prefix ? prefix[1].toUpperCase() : portShortName(portId);
  const text = `Wolny zacisk podłączony do portu ${name} zostanie przełączony na ${CONN_MODE_NAMES[mode]}.`;
  return mode === 'dout' ? text + ' Po starcie wyłączone; stan ustawia projekt Lua.' : text;
}

// Words of one binding change: „DOUT 3 ← P7 pin 1 (FIO1)”, „DOUT 3 bez źródła” when `source` is ''.
function connBindText(port, source) {
  return source ? `${port} ← ${source}` : `${port} bez źródła`;
}

// Words of one pending pin mode: „GPIO4 będzie wyjściem cyfrowym”.
function connModeText(pinName, mode) {
  return `${pinName} będzie ${CONN_MODE_INSTR[mode] || mode}`;
}

// Save bar line of `changes` (counted) and `notes` (not counted, e.g. the pin modes) in two parts: { head: „1
// zmiana”, text: „a; b” }; both '' without changes.
function connSummaryParts(changes, notes) {
  const n = changes.length;
  if (!n) return { head: '', text: '' };
  return { head: `${n} ${plural(n, 'zmiana', 'zmiany', 'zmian')}`, text: changes.concat(notes || []).join('; ') };
}

// Save bar line as one text: „1 zmiana: DOUT 3 ← P7 pin 1 (FIO1); GPIO4 będzie wyjściem cyfrowym”, ''
// without changes.
function connSummary(changes, notes) {
  const p = connSummaryParts(changes, notes);
  return p.head ? `${p.head}: ${p.text}` : '';
}

// Changes of the module list in words, from `pairs` [{ was, now }] (`was` = the module as read, null for a new one;
// `now` = the edited one, null for a removed one): new and removed modules, name and serial number, each port whose
// binding changed („DOUT 3 ← <labelOf(target)>”, with the module name in front when ports of more than one module
// changed), bound and unbound 1-Wire thermometers (`isSensorType(type)`).
function connModuleChanges(pairs, labelOf, isSensorType) {
  const out = [];
  const bindings = [];
  for (const { was, now } of pairs) {
    const mod = now || was;
    if (isSensorType(mod.type)) {
      out.push(...connSensorChange(was, now));
      continue;
    }
    out.push(...connModuleFacts(was, now));
    if (now) bindings.push(...connPortDiff(was, now, labelOf));
  }
  const many = new Set(bindings.map(x => x.name)).size > 1;
  return out.concat(bindings.map(x => connBindText((many ? x.name + ' ' : '') + x.port, x.source)));
}

// Words of a bound or unbound thermometer (nothing while it stays).
function connSensorChange(was, now) {
  const name = (now || was).name || (now || was).type;
  if (!was) return [`termometr ${name} podpięty`];
  return now ? [] : [`termometr ${name} odpięty`];
}

// Words of a new or removed module, a changed name and serial number.
function connModuleFacts(was, now) {
  const name = (now || was).name || (now || was).type;
  if (!was) return [`nowy moduł ${name}`];
  if (!now) return [`usunięty moduł ${name}`];
  const out = [];
  if ((was.name || '') !== (now.name || '')) out.push(`${was.name || was.type}: nazwa ${now.name || '–'}`);
  if (String(was.sn) !== String(now.sn)) out.push(`${name}: numer seryjny ${now.sn}`);
  return out;
}

// Ports of a module whose binding differs between `was` (may be null) and `now`: [{ name, port, source }].
function connPortDiff(was, now, labelOf) {
  const before = (was && was.ports) || {};
  const after = now.ports || {};
  const out = [];
  for (const port of new Set(Object.keys(before).concat(Object.keys(after)))) {
    const b = after[port] || '';
    if ((before[port] || '') !== b) {
      out.push({ name: now.name || now.type, port: portShortName(port), source: b ? labelOf(b) : '' });
    }
  }
  return out;
}

// Pending pin modes `modes` ({ channelId: mode key }) that still matter: only pins bound in the edit (`boundTargets`
// holds the binding texts of every port), so a pin chosen and then let go again keeps its saved mode.  A key with a
// slash is the binding text of an expander channel ("pcf1/p0").
function connActiveModes(modes, boundTargets) {
  const out = {};
  for (const [id, mode] of Object.entries(modes || {})) {
    if (boundTargets.has(id.includes('/') ? id : 'esp32/' + id)) out[id] = mode;
  }
  return out;
}

// Options of every channel of the ESP32 configuration `cfg` (GET /api/plugins/config?id=esp32) as the page edits
// them: the file holds only the visible options, the others start at their default (so a mode change shows the real
// default, e.g. pull-up on); a pin without internal pull resistors has no pull-up, whatever the file says; the full
// scale of a pin with a divider on the board starts at the board's value.  Returns { channelId: options }.
function connSavedOptions(cfg) {
  const out = {};
  for (const ch of (cfg && cfg.channels) || []) {
    const opts = Object.assign({}, ch.options || {});
    for (const f of cfg.fields || []) if (opts[f.id] === undefined) opts[f.id] = f.default;
    if (ch.no_pull) opts.pullup = false;
    if (ch.options && ch.options.scale_mv === undefined && ch.scale_mv_default !== undefined) {
      opts.scale_mv = ch.scale_mv_default;
    }
    out[ch.id] = opts;
  }
  return out;
}

// True when field `f` of `fields` is shown for the channel options `opts` (visible_when of FieldSpec): its condition
// holds and the field the condition names is visible itself (chain mode -> value -> scale_mv, like the firmware).
function connFieldVisible(fields, f, opts) {
  for (let depth = 0; depth <= fields.length; depth++) {
    if (!f.visible_when) return true;
    if (opts[f.visible_when.field] !== f.visible_when.value) return false;
    const next = f.visible_when.field;
    f = fields.find(x => x.id === next);
    if (!f) return false;
  }
  return false;
}

// Body of PUT /api/plugins/config?id=esp32: the plugin name and every channel of `channels` ({ id: options }) with its
// visible options of `fields`.
function connConfigBody(fields, name, channels) {
  const out = {};
  for (const [id, opts] of Object.entries(channels)) {
    const one = {};
    for (const f of fields || []) {
      if (connFieldVisible(fields, f, opts) && opts[f.id] !== undefined) one[f.id] = opts[f.id];
    }
    out[id] = one;
  }
  return { name, channels: out };
}

// Sets mode key `key` in the channel options `opts` ("ain_value" = analog input with the voltage value).
function connApplyMode(opts, key) {
  opts.mode = key === 'ain_value' ? 'ain' : key;
  opts.value = key === 'ain_value';
}

// Body of PUT /api/plugins/config?id=esp32 of the saved configuration `cfg` with the pin modes `modes`
// ({ channelId: mode key }) applied; every other option stays as saved.
function connConfigWithModes(cfg, modes) {
  const channels = connSavedOptions(cfg);
  for (const [id, key] of Object.entries(modes || {})) if (channels[id]) connApplyMode(channels[id], key);
  return connConfigBody(cfg.fields || [], cfg.name || '', channels);
}

// Channels of the expander configuration `cfg` with the modes `modes` ({ channelId: mode }) applied: every channel with
// its mode and invert, the body part of PUT /api/plugins/config?id=<expander>.
function connExpanderChannels(cfg, modes) {
  const out = {};
  for (const [id, c] of Object.entries((cfg && cfg.channels) || {})) {
    out[id] = { mode: modes[id] || c.mode || 'off', invert: !!c.invert };
  }
  return out;
}

// Short suffix of the options of a terminal in its table row („akt. niskim · odbicia 20 ms”), for the options that
// differ from the plain use of the mode; '' when none (the full list goes to the row's title).
function connTermSuffix(opts) {
  const out = [];
  if (opts.invert) out.push('akt. niskim');
  if (opts.mode === 'din' && opts.pullup === false) out.push('bez podciągania');
  if (opts.mode === 'din' && opts.debounce_ms > 0) out.push(`odbicia ${opts.debounce_ms} ms`);
  if (opts.mode === 'ain' && !opts.value && opts.low !== undefined) out.push(`próg ${opts.low}–${opts.high}`);
  return out.join(' · ');
}

// What a pin can do in the words of a free row („we, wy, analog”), from its modes; '' for none.
function connTermCan(modes) {
  const words = { din: 'we', dout: 'wy', ain: 'analog' };
  return (modes || []).filter(m => words[m]).map(m => words[m]).join(', ');
}

// True for a terminal of the folded free list: nothing uses it – mode off, no binding, not a bus, not held by a board
// function (a pin with at most one mode).  `t`: { mode, bound, bus, held, fixed }.
function connTermFree(t) {
  return !t.bound && !t.bus && !t.held && (t.fixed || t.mode === 'off');
}

// Row action of a terminal: 'bus' (the 1-Wire bus: „Termometry”), 'bind' („Podłącz…” or, on a channel
// without
// options, „Zmień”), 'edit' (the dialog of mode, options and binding), 'options' (the dialog without a binding: a
// channel wired on the board with options besides invert, or a locked board), '' for none.  `t`: { bus, held, wired,
// locked, free, canBind, hasMode, hasOptions, wiredOptions }.
function connTermAction(t) {
  if (t.bus) return 'bus';
  if (t.held) return '';
  if (t.wired) return t.wiredOptions ? 'options' : '';
  if (t.locked) return t.hasMode || t.hasOptions ? 'options' : '';
  if (t.free || !t.hasMode) return t.canBind ? 'bind' : '';
  return 'edit';
}

// The line of candidate `c` of GET /api/plugins/onewire/sensors: the sensor device of `sensors` that names one of
// its sources (`bound`, null when none) and that source (else its first one).
function connOwCandidateLine(c, sensors) {
  const sources = c.sources || [];
  const targets = sources.map(x => x.target);
  const bound = (sensors || []).find(m => targets.includes((m.ports || {}).temp)) || null;
  const source = bound ? sources.find(x => x.target === bound.ports.temp) : sources[0];
  return { key: c.rom || 'mqtt:' + (sources[0] || {}).id, rom: c.rom || '', sn: c.sn, name: c.name,
    family: c.family, sources, source: source || null, bound, duplicate: !!c.duplicate };
}

// One line per thermometer for „Termometry” (D2), new ones on top: the candidates of GET
// /api/plugins/onewire/sensors,
// each with the sensor device of `sensors` that names one of its sources (`bound`), then devices of the bus state
// `stateSensors` the candidates lack (`other`: not a thermometer), then sensor devices with no known source (`orphan`).
function connOwLines(candidates, stateSensors, sensors) {
  const lines = [];
  const used = new Set();
  for (const c of candidates || []) {
    const line = connOwCandidateLine(c, sensors);
    if (line.bound) used.add(line.bound);
    lines.push(line);
  }
  for (const st of stateSensors || []) {
    if (lines.some(l => l.rom === st.rom)) continue;
    lines.push({ key: st.rom, rom: st.rom, sn: st.clu_sn, family: st.family, sources: [], source: null, bound: null,
      other: true });
  }
  for (const m of sensors || []) {
    if (!used.has(m)) lines.push({ key: 'sn:' + m.sn, rom: '', sn: m.sn, name: m.name, sources: [], source: null,
      bound: m, orphan: true });
  }
  const isNew = l => !l.bound && !l.other;
  return lines.filter(isNew).concat(lines.filter(l => !isNew(l)));
}

// The fault state of a thermometer line (connOwState), in its order, or null without one.
function connOwFault(line, read, errorWords) {
  const off = text => ({ led: 'off', text, warn: false });
  const bad = text => ({ led: 'warn', text, warn: true });
  const src = line.source || {};
  if (line.other) return off(line.family === 'other' ? 'nie jest termometrem' : 'bez źródła');
  if (line.orphan) return bad('źródło nie działa');
  if (line.duplicate) return bad('ten sam ROM w innym kanale');
  if (src.paused) return off('wstrzymany');
  if (src.lost) return bad('zgubiony');
  if (read && !read.present && read.errors > 0) {
    return bad('nie odpowiada: ' + (errorWords[read.last_error] || read.last_error));
  }
  if (src.kind === 'mqtt' && !src.timeout_s) return bad('bez limitu czasu');
  return null;
}

// State of a thermometer line: { led, text, warn, isNew } – a fault first (not a thermometer, a device with a dead
// source, a lost or silent sensor, the same ROM in another channel, an MQTT source that is never lost), then a free
// sensor as „nowy”.  `read` is its entry of the bus state (null for MQTT): present, errors, last_error;
// `errorWords` the Polish texts of last_error.
function connOwState(line, read, errorWords) {
  const off = text => ({ led: 'off', text, warn: false });
  const fault = connOwFault(line, read, errorWords);
  if (fault) return fault;
  const src = line.source;
  if (!line.bound) return { led: 'off', text: 'nowy', warn: false, isNew: true };
  if (read ? read.present : src && src.has_value) return { led: 'ok', text: 'odpowiada', warn: false };
  return off('czeka na odczyt');
}

// Reason a further thermometer does not fit on hub `hubSn` ('' when it fits): the limits of `limits` ({ per_hub, total
// })
// over the sensor devices `sensors`.
function connOwNoRoom(hubSn, sensors, limits) {
  if ((sensors || []).filter(m => m.hub === hubSn).length >= limits.per_hub) {
    return `limit ${limits.per_hub} czujników na jednym module`;
  }
  return (sensors || []).length >= limits.total ? `limit ${limits.total} czujników 1-Wire na sterowniku` : '';
}

// The line of a hub module on „Moduły”: „Termometry: 9 z 20 · wszystkie odpowiadają”, „… · 2 nie
// odpowiada”; no count of answers without a thermometer.
function connOwHubLine(count, perHub, silent) {
  const head = `Termometry: ${count} z ${perHub}`;
  if (!count) return head;
  return `${head} · ${silent ? `nie odpowiada: ${silent}` : 'wszystkie odpowiadają'}`;
}

// One item of PUT /api/clu/devices from module `m` of GET /api/clu/devices with the ports `ports` (default: its own):
// type, sn, name, the hub of a 1-Wire sensor (the firmware refuses a sensor without it), the port names when the
// list has them, and only the non-empty bindings.  The single builder of every page that saves the module list.
function connDeviceItem(m, ports) {
  var item = { type: m.type, sn: Number(m.sn), name: (m.name || '').trim() };
  if (m.hub) item.hub = Number(m.hub);
  if (m.names) item.names = m.names;
  var src = ports || m.ports || {};
  var kept = {};
  Object.keys(src).forEach(function(p) { if (src[p]) kept[p] = src[p]; });
  if (Object.keys(kept).length) item.ports = kept;
  return item;
}
