// „Źródła sygnałów” tab, address #plugins (D1, docs/clu-plugins.md 5.1, docs/web-connections.md stage 3): one
// table of
// the terminals of the board – ESP32 pins (plugin form built from its FieldSpec), board IO and operator expanders –
// in
// rows of a fixed height, used on top, free folded into one line.  Mode, options and the binding change through the
// row action: the terminal dialog here (shared #dlg) and the „Podłącz” dialog (connect.js).  Values come from
// /api/plugins, /api/plugins/config, /api/plugins/state and /api/clu/devices; the page decides nothing the firmware
// does not check again.  Buses, pins, board functions and the I2C scan are on "Płytka" (board.js).
'use strict';

var pluginsPollTimer = null;
// Save bar of the view (productSaveBar, openclu_page.js), built at page start; null without its placeholder.
var plugBar = null;

// Everything the plugin view shows: the saved data from the panel and the operator's edits.
var plugView = {
  list: null,     // GET /api/plugins
  cfg: null,      // GET /api/plugins/config?id=esp32 (saved configuration)
  devices: null,  // GET /api/clu/devices (module list with rev and port bindings)
  edit: null,     // { name, channels: { id: { field: value } }, bind: { channelId: 'sn:port' | '' } }
  saved: null,    // the same shape built from the saved data (to tell what changed)
  dirty: false,   // the operator changed something that is not saved
  changes: {},    // channel id -> { value, since_ms } for "time of the last change"
  display: null,  // hasScreen() value at the last renderPluginView(); triggers a redraw when it changes
  expCfg: {},     // operator expander id -> GET /api/plugins/config?id=<id>
  expSaved: {},   // operator expander id -> saved channel options { p0: { mode, invert } }
  expEdit: {},    // the same shape with the operator's edits
};

// Mode options of an expander channel: [mode, Polish label].
var EXP_MODES = [['off', 'wyłączony'], ['din', 'wejście'], ['dout', 'wyjście']];

// Why the ESP32 plugin did not start (its file was not used); the channels are off.
var PLUGIN_CONFIG_FAIL = {
  invalid: 'plik /plugins/esp32.json jest błędny',
  other_board: 'plik /plugins/esp32.json pochodzi z innej płytki',
  read_error: 'nie udało się odczytać /plugins/esp32.json',
  no_files: 'pamięć plików niedostępna',
};

// Polish text of a plugin file that is not used (GET /api/plugins -> files[].issue).
var FILE_ISSUES = {
  unknown_type: 'nieznany typ wtyczki',
  other_board: 'plik z innej płytki',
  bad_schema: 'nieobsługiwana wersja pliku',
  not_json: 'to nie jest JSON',
  invalid: 'błędny plik',
};

// Label of the voltage variant in "Tryb" and the hints of options the field description has no room for.
var AIN_VALUE_LABEL = 'wejście analogowe – napięcie';
var FIELD_HINTS = { scale_mv: 'napięcie na zacisku przy pełnym odczycie' };

// Voltage as Polish text with up to two decimals ("3,3", "5", "3,42").
function fmtVolts(v, digits) {
  return v.toLocaleString('pl-PL', { minimumFractionDigits: digits || 0, maximumFractionDigits: 2 });
}

// AnalogIN name of a port id ("ain4" -> "AIN5").
function ainName(port) {
  return 'AIN' + (Number(port.slice(3)) + 1);
}

// Advice of the inputs a channel fits (firmware list, e.g. ["ain4","ain5"] -> "AIN5 albo AIN6"); '' for none.
function ainAdvice(fit) {
  var names = (fit || []).map(ainName);
  if (!names.length) return '';
  if (names.length <= 2) return names.join(' albo ');
  return names[0] + '–' + names[names.length - 1];
}

// Shows a status line above the plugin list: errors in the fault colour, `ok` the line after a save in ok ink.
function setPlugMsg(text, ok) {
  var el = $('#plug-msg');
  if (!el) return;
  el.textContent = text || '';
  el.classList.toggle('ok', !!ok);
}

// True when the controller has a screen, so the backlight channel means something.  Unknown before
// the first status (the row is shown; pluginsDisplayChanged() redraws when the status says "none").
function hasScreen() {
  return !lastStatus || displayState(lastStatus) !== 'none';
}

// Key of a module port in the selects ("100000003:din0").
function portKey(sn, port) {
  return sn + ':' + port;
}

// Binding text of a channel as written in the module list: an ESP32 channel id ("gpio6" -> "esp32/gpio6"); an id with
// a slash already is one ("pcf1/p0", "mqtt/temp").
function channelTarget(id) {
  return id.includes('/') ? id : 'esp32/' + id;
}

// Port kinds of a module type from the catalogue: { din0: 'in', dout0: 'out', ... }.
function portKinds(devices, type) {
  var out = {};
  ((devices && devices.types) || []).forEach(function(t) {
    if (t.name !== type) return;
    (t.ports || []).forEach(function(p) { out[p.id] = p.kind; });
  });
  return out;
}

// Map of every bound port of the module list: 'sn:port' -> target.
function boundPorts(devices) {
  var out = {};
  ((devices && devices.modules) || []).forEach(function(m) {
    Object.keys(m.ports || {}).forEach(function(p) {
      if (m.ports[p]) out[portKey(m.sn, p)] = m.ports[p];
    });
  });
  return out;
}

// The channels of the view: the pin channels of the configuration and, when the firmware has a
// screen (display.state != "none"), the fixed backlight channel.  The firmware is the gate (Z-36):
// on a no-display image channel_count() does not include backlight; the page follows firmware.
function viewChannels() {
  var list = ((plugView.cfg && plugView.cfg.channels) || []).slice();
  if (hasScreen()) list.push({ id: 'backlight', label: 'Podświetlenie', fixed: true, modes: ['dout'] });
  return list;
}

// Terminal of expander `e` channel `c` as a channel of the table: id = its binding text; a board channel has one fixed
// mode, an operator expander the three of EXP_MODES.
function expTerm(e, c) {
  return { id: e.id + '/' + c.id, exp: e, c: c, builtin: !!e.builtin,
    label: e.builtin ? c.id.toUpperCase() : e.id + ' ' + c.id,
    modes: e.builtin ? [c.kind] : EXP_MODES.map(function(m) { return m[0]; }) };
}

// Every terminal of the table: the ESP32 channels, then the channels of the board devices and operator expanders.
function termChannels() {
  var list = viewChannels();
  ((plugView.state && plugView.state.expanders) || []).forEach(function(e) {
    if (e.builtin || plugView.expEdit[e.id]) {
      (e.channels || []).forEach(function(c) { list.push(expTerm(e, c)); });
    }
  });
  return list;
}

// Options of expander terminal `ch` in the edit; null for a board channel.
function expOpts(ch) {
  return ch.builtin ? null : plugView.expEdit[ch.exp.id][ch.c.id];
}

// Mode key of a channel in the edit (the backlight is always an output; "ain_value" for a voltage channel; a board
// channel by its kind).
function editMode(ch) {
  if (ch.exp) return ch.builtin ? ch.c.kind : expOpts(ch).mode;
  return ch.fixed ? 'dout' : modeKey(plugView.edit.channels[ch.id]);
}

// Builds the edit state from the saved data: options of every channel, the first port each terminal is bound to, and
// the port of every bound MQTT and Modbus channel (their „Podłącz…” edits the same map).
function editFromSaved() {
  var cfg = plugView.cfg;
  var e = { name: cfg.name || '', channels: connSavedOptions(cfg), bind: {}, ow: { add: [], drop: [] } };
  var bound = boundPorts(plugView.devices);
  termChannels().forEach(function(ch) {
    var key = Object.keys(bound).find(function(k) { return bound[k] === channelTarget(ch.id); });
    e.bind[ch.id] = key || '';
  });
  Object.keys(bound).forEach(function(k) {
    if (/^(mqtt|modbus)\//.test(bound[k])) e.bind[bound[k]] = k;
  });
  return e;
}

// True when the field `f` is shown for the channel options `opts` (connect_logic.js).
function fieldVisible(f, opts) {
  return connFieldVisible((plugView.cfg && plugView.cfg.fields) || [], f, opts);
}

// Body of PUT /api/plugins/config from an edit: the name and every channel with its visible options.
function configBody(edit) {
  return connConfigBody((plugView.cfg && plugView.cfg.fields) || [], edit.name, edit.channels);
}

// True when `target` names an MQTT ("mqtt/<id>") or Modbus ("modbus/<id>") channel that is not in the current channel
// draft of mqtt.js or modbus.js (removed and not saved yet); false for every other target or without that draft.
function draftChannelGone(target) {
  var m = /^(mqtt|modbus)\/(.+)$/.exec(target || '');
  if (!m) return false;
  var view = m[1] === 'mqtt' ? (typeof mqttView !== 'undefined' && mqttView)
    : (typeof mbView !== 'undefined' && mbView);
  if (!view || !view.edit) return false;
  return !view.edit.some(function(c) { return c.id === m[2]; });
}

// Module list with the bindings of the edit applied: every port bound to a channel of this view loses
// that binding, then each channel's chosen port gets it.  Other ports keep their target.  Thermometers unbound on
// „Termometry” leave the list, new ones join it (edit.ow).
function devicesWithBindings(edit) {
  var targets = Object.keys(edit.bind).map(channelTarget);
  // A port naming an MQTT or Modbus channel removed from its draft loses the binding (the channel file goes first).
  var modules = ((plugView.devices && plugView.devices.modules) || []).filter(function(m) {
    return edit.ow.drop.indexOf(m.sn) < 0;
  }).map(function(m) {
    var ports = {};
    Object.keys(m.ports || {}).forEach(function(p) {
      if (m.ports[p] && targets.indexOf(m.ports[p]) < 0 && !draftChannelGone(m.ports[p])) ports[p] = m.ports[p];
    });
    // A 1-Wire sensor keeps its hub: the firmware refuses a sensor without it.
    return { type: m.type, sn: m.sn, name: m.name, hub: m.hub, ports: ports, names: m.names };
  });
  Object.keys(edit.bind).forEach(function(id) {
    var key = edit.bind[id];
    if (!key || draftChannelGone(id)) return;
    var parts = key.split(':');
    var mod = modules.find(function(m) { return String(m.sn) === parts[0]; });
    if (mod) mod.ports[parts[1]] = channelTarget(id);
  });
  edit.ow.add.forEach(function(m) { modules.push(Object.assign({}, m, { ports: Object.assign({}, m.ports) })); });
  return modules;
}

// Marks the view as changed or saved; the save bar is shown while there are changes.  An edit takes the line of the
// last save and a shown save error away.
function setPlugDirty(dirty) {
  plugView.dirty = dirty;
  if (dirty) {
    var msg = $('#plug-msg');
    if (msg && msg.classList.contains('ok')) setPlugMsg('');
    setPlugSaveError('');
  }
  refreshPlugSaveBar();
}

// Error line of the save bar ('' hides it).
function setPlugSaveError(text) {
  var el = $('#plug-save-err');
  if (!el) return;
  el.textContent = text;
  el.hidden = !text;
}

// Name of a terminal in the words of the save bar and the dialog: its connector, else GPIO, else the id (an expander
// channel by its label).
function plugPinName(ch) {
  if (ch.fixed) return 'Podświetlenie';
  if (ch.exp) return ch.label;
  return ch.connector || (ch.gpio !== undefined ? 'GPIO' + ch.gpio : ch.id);
}

// Bound port of `key` in words („DOUT 3”).
function plugKeyPort(key) {
  return portShortName(key.slice(key.lastIndexOf(':') + 1));
}

// True when the options of terminal `ch` differ from the saved ones.
function termOptsChanged(ch) {
  if (ch.exp) {
    return !ch.builtin && JSON.stringify(expOpts(ch)) !== JSON.stringify(plugView.expSaved[ch.exp.id][ch.c.id]);
  }
  return !ch.fixed && JSON.stringify(plugView.edit.channels[ch.id] || null) !==
    JSON.stringify(plugView.saved.channels[ch.id] || null);
}

// Saved mode key of terminal `ch` ('' for one without a mode of its own).
function termSavedMode(ch) {
  if (ch.exp) return ch.builtin ? '' : plugView.expSaved[ch.exp.id][ch.c.id].mode;
  return ch.fixed ? '' : modeKey(plugView.saved.channels[ch.id]);
}

// Words of the bindings and modes of the terminals and of the MQTT and Modbus bindings: { changes, notes } (notes: the
// mode a bound pin gets, not counted); a terminal with only other options changed is named by its GPIO or label.
function plugChannelWords() {
  var e = plugView.edit;
  var sv = plugView.saved;
  var changes = [];
  var notes = [];
  var terms = termChannels();
  terms.forEach(function(ch) {
    var now = e.bind[ch.id] || '';
    var was = sv.bind[ch.id] || '';
    var name = ch.gpio !== undefined ? 'GPIO' + ch.gpio : plugPinName(ch);
    if (now !== was) {
      changes.push(connBindText(plugKeyPort(now || was), now ? plugPinName(ch) : ''));
      var mode = editMode(ch);
      if (now && !ch.fixed && !ch.builtin && mode !== termSavedMode(ch)) notes.push(connModeText(name, mode));
    } else if (termOptsChanged(ch)) {
      changes.push(name);
    }
  });
  Object.keys(e.bind).concat(Object.keys(sv.bind)).filter(function(id, i, all) {
    return all.indexOf(id) === i && !terms.some(function(t) { return t.id === id; }) && id.includes('/');
  }).forEach(function(id) {
    var now = e.bind[id] || '';
    var was = sv.bind[id] || '';
    if (now !== was) changes.push(connBindText(plugKeyPort(now || was), now ? plugSourceName(id) : ''));
  });
  return { changes: changes, notes: notes };
}

// Names of what the edit changed against the saved data, in words: { changes, notes } for connSummaryParts().
function plugChanges() {
  var e = plugView.edit;
  var sv = plugView.saved;
  if (!e || !sv) return { changes: [], notes: [] };
  var out = [];
  if (e.name !== sv.name) out.push('nazwa');
  if (typeof mqttDirty === 'function' && mqttDirty()) out.push('kanały MQTT');
  if (typeof mbDirty === 'function' && mbDirty()) out.push('kanały Modbus');
  if (typeof owCalDirty === 'function' && owCalDirty()) out.push('korekta termometrów');
  e.ow.add.forEach(function(m) { out.push('termometr ' + m.name + ' podpięty'); });
  e.ow.drop.forEach(function(sn) {
    var m = plugView.devices.modules.find(function(x) { return x.sn === sn; });
    out.push('termometr ' + ((m && m.name) || sn) + ' odpięty');
  });
  var words = plugChannelWords();
  return { changes: out.concat(words.changes), notes: words.notes };
}

// Save bar of the plugin view: shown while dirty, with the number of changes and the changes in words.
function refreshPlugSaveBar() {
  if (!plugBar) return;
  var dirty = pluginsHaveChanges();
  plugBar.setDirty(dirty);
  var words = dirty ? plugChanges() : { changes: [], notes: [] };
  setText('plug-save-list', connSummary(words.changes, words.notes));
}

// Called by util.js before another tab is shown: true while the ESP32 view, the MQTT channels (mqtt.js), the
// Modbus channels (modbus.js) or the 1-Wire thermometer correction (onewire.js) have unsaved changes.
function pluginsHaveChanges() {
  return plugView.dirty || (typeof mqttView !== 'undefined' && mqttView.dirty) ||
    (typeof mbView !== 'undefined' && mbView.dirty) || (typeof owCal !== 'undefined' && owCal.dirty);
}

// Drops the unsaved changes (the operator chose to leave the tab without saving).
// A helper that throws (data missing after a failed read) still leaves the view clean and redrawn.
function discardPluginChanges() {
  try {
    if (plugView.cfg) plugView.edit = editFromSaved();
    plugView.expEdit = JSON.parse(JSON.stringify(plugView.expSaved || {}));
    if (typeof discardMqtt === 'function') discardMqtt();
    if (typeof discardModbus === 'function') discardModbus();
    if (typeof discardOwCal === 'function') discardOwCal();
  } finally {
    setPlugDirty(false);
    renderPluginView();
  }
}

// True when the 1-Wire plugin owns the pin of ESP32 channel `id` (taken_by in /api/plugins/state).
function takenByOneWire(id) {
  var list = (plugView.state && plugView.state.channels) || [];
  return list.some(function(c) { return c.id === id && c.taken_by === 'onewire'; });
}

// Text of a channel value: 0/1 with a word for digital channels, the raw ADC value for an analog
// input, "niedostępny" for a configured channel whose pin a board function took, "działa" and the like for a pin of
// the 1-Wire bus (its bus state), "—" for one that is off.
function valueText(ch) {
  if (ch.taken_by === 'onewire') return termBusCell(ch).text;
  if (!ch.enabled) return ch.available === false && ch.mode !== 'off' ? 'niedostępny' : '—';
  if (ch.kind === 'ain') return String(ch.value) + ' (ADC)';
  if (ch.kind === 'value' && ch.adc_error) return 'błąd kalibracji ADC';
  if (ch.kind === 'value') return ch.volts === undefined ? 'brak odczytu ADC' : fmtVolts(ch.volts, 2) + ' V';
  return ch.value ? '1 – wysoki' : '0 – niski';
}

// Bus of 1-Wire pin `ch` (GPIO of /api/plugins/state "onewire".buses), or null.
function termBusOf(ch) {
  var buses = (plugView.state && plugView.state.onewire && plugView.state.onewire.buses) || [];
  return buses.find(function(b) { return b.gpio === ch.gpio; }) || null;
}

// State cell of 1-Wire pin `ch` (owBusCell of onewire.js with "awaiting_sensors" of /api/plugins/state "onewire").
function termBusCell(ch) {
  var o = (plugView.state && plugView.state.onewire) || {};
  return owBusCell(termBusOf(ch), !!o.awaiting_sensors);
}

// LED class of a channel state: ok for a working bus or a high input, off for a bus that is off or waits for its
// first sensor, warn for a fault, off otherwise.
function stateLed(ch, mismatch) {
  if (ch.taken_by === 'onewire') return termBusCell(ch).led;
  if (mismatch || ch.adc_error || (!ch.enabled && ch.available === false && ch.mode !== 'off')) return 'warn';
  return ch.enabled && ch.value ? 'ok' : 'off';
}

// Updates the state cell of every channel from /api/plugins/state: LED, value, Lua value of an output
// (warn ink when the pin differs), and the time of the last change seen by this page; the full text in the title,
// the cell holds one line.
function updateStateCells(state) {
  var now = state.now_ms >>> 0;
  (state.channels || []).forEach(function(ch) {
    var cell = $('[data-state-for="' + ch.id + '"]');
    if (!cell) return;
    var last = plugView.changes[ch.id];
    if (!last || last.value !== ch.value) {
      plugView.changes[ch.id] = { value: ch.value, since: now, first: !last };
      last = plugView.changes[ch.id];
    }
    var text = valueText(ch);
    var mismatch = ch.lua_value !== undefined && ch.lua_value !== ch.value;
    if (ch.lua_value !== undefined) text += ', Lua: ' + ch.lua_value;
    // A 1-Wire pin shows the short bus word; the full sentence goes into the title.
    var title = ch.taken_by === 'onewire' ? termBusCell(ch).title : text;
    if (ch.enabled && !last.first) title += ' · zmiana ' + Math.floor((((now - last.since) >>> 0)) / 1000) + ' s temu';
    var value = $('.tl-val', cell);
    if (value.textContent !== text) value.textContent = text;
    cell.title = title;
    $('.led', cell).className = 'led ' + stateLed(ch, mismatch);
    cell.classList.toggle('warn', mismatch || !!ch.adc_error);
  });
}

// Builds one option input from its FieldSpec: checkbox for bool, number for int, select for enum.
function optionInput(ch, f, opts) {
  var path = 'channels.' + ch.id + '.' + f.id;
  var input;
  if (f.type === 'bool') {
    input = h('input', { type: 'checkbox', 'data-field': path });
    input.checked = !!opts[f.id];
    // The pull-up of a pin without internal pull resistors stays off and locked.
    if (f.id === 'pullup' && ch.no_pull) {
      input.checked = false;
      input.disabled = true;
      return h('label', { class: 'check', title: 'Ten pin nie ma wewnętrznego podciągania.' }, input, f.label);
    }
    input.addEventListener('change', function() { opts[f.id] = input.checked; onPlugEdit(input); });
    return h('label', { class: 'check' }, input, f.label);
  }
  if (f.type === 'enum') {
    input = h('select', { 'data-field': path });
    (f.values || []).forEach(function(v, i) {
      input.append(h('option', { value: v, text: (f.labels || [])[i] || v, selected: v === opts[f.id] }));
    });
    input.addEventListener('change', function() { opts[f.id] = input.value; onPlugEdit(input); });
  } else {
    input = h('input', { type: 'number', inputmode: 'numeric', min: String(f.min), max: String(f.max),
      value: String(opts[f.id] !== undefined ? opts[f.id] : f.default), 'data-field': path });
    input.addEventListener('input', function() {
      opts[f.id] = input.value === '' ? '' : Number(input.value);
      onPlugEdit(input);
    });
  }
  var range = f.type === 'int' ? ' (' + f.min + '–' + f.max + ')' : '';
  input.id = 'ch-' + ch.id + '-' + f.id;
  var hint = FIELD_HINTS[f.id];
  if (hint) input.setAttribute('aria-describedby', input.id + '-hint');
  return h('div', { class: 'field w-s' }, h('label', { for: input.id, text: f.label + range }), input,
    hint ? h('p', { class: 'hint', id: input.id + '-hint', text: hint }) : null);
}

// Clears the error mark of an edited input and marks the view as changed.
function onPlugEdit(input) {
  if (input) input.removeAttribute('aria-invalid');
  setPlugDirty(true);
}

// Redraws the channel rows when the first status shows that the controller has no screen (the backlight
// row was drawn before the status arrived).  Called by status.js after every status.
function pluginsDisplayChanged() {
  if (!plugView.cfg || !plugView.edit || plugView.display === hasScreen()) return;
  renderPluginView();
}

// The pin of terminal `ch` for the decisions of the dialog (connect_logic.js), with the mode of the edit.
function plugPinOf(ch) {
  if (ch.exp) return { target: ch.id, mode: editMode(ch), modes: ch.modes };
  var st = stateChannel(ch.id);
  return { target: channelTarget(ch.id), mode: editMode(ch), modes: ch.fixed ? ['dout'] : (ch.modes || []),
    onewire: takenByOneWire(ch.id), adc_value: hasFeature('adc_value'), ports: st && st.ports,
    range_mv: st && st.range_mv };
}

// True for a module type of a 1-Wire sensor in the list of this view.
function plugSensorType(type) {
  return (((plugView.devices && plugView.devices.types) || []).find(function(t) { return t.name === type; }) || {})
    .one_wire === true;
}

// Name of another source for „zajęty: …” of a port: a pin by its connector, a known channel by its name, else
// the binding text.
function plugSourceName(target) {
  var st = target.indexOf('esp32/') === 0 ? stateChannel(target.slice('esp32/'.length)) : null;
  if (st) return st.connector || st.label || target;
  var term = termChannels().find(function(t) { return t.id === target; });
  if (term) return term.label;
  var ch = typeof channelOfTarget === 'function' ? channelOfTarget(target) : null;
  return ch ? connSourceText(ch).main : target;
}

// Dialog items of `pin` (plugPinOf, or { target, kind } of an MQTT or Modbus channel): the ports that fit it.
function plugPortItems(pin) {
  var bound = boundPorts({ modules: devicesWithBindings(plugView.edit) });
  return connPortItems({ pin: pin, modules: plugView.devices.modules,
    typePortsOf: function(type) {
      var t = (plugView.devices.types || []).find(function(x) { return x.name === type; });
      return (t && t.ports) || [];
    },
    isSensorType: plugSensorType, boundOf: function(key) { return bound[key] || ''; },
    lockedKeys: connLockedPortKeys(plugView.devices, plugSensorType), labelOf: plugSourceName,
    skipSns: connFixedLockedSns(plugView.devices, plugSensorType) });
}

// Id of the elements of a terminal or channel („pcf1/p0” -> „pcf1-p0”).
function termDomId(id) {
  return id.replace('/', '-');
}

// Opens the dialog of terminal `ch`: the ports that fit it; the choice binds in the edit and sets the mode the port
// needs (D4), „Odłącz” lets the port go.  Nothing is saved here.
async function openPinDialog(ch) {
  var pin = plugPinOf(ch);
  var choice = await openConnectDialog({ title: 'Podłącz ' + plugPinName(ch),
    sub: ch.fixed ? 'ekran openClu' : (ch.gpio !== undefined ? 'GPIO' + ch.gpio : ''), items: plugPortItems(pin),
    kinds: null, canDetach: !!plugView.edit.bind[ch.id], fixedNote: connFixedLockedSns(plugView.devices,
      plugSensorType).size > 0,
    note: function(item) {
      if (ch.fixed) return 'Podpięte wyjście przejmuje ekran: 1 – włączony, 0 – wygaszony; ' +
        'wygaszanie po czasie i budzenie dotykiem nie działają.';
      return item && item.setMode ? connModeNote(item.portKind, item.port) : '';
    } });
  if (choice) {
    if (choice === 'detach') {
      plugView.edit.bind[ch.id] = '';
    } else {
      plugView.edit.bind[ch.id] = choice.key;
      if (choice.setMode && !ch.fixed) {
        if (ch.exp) expOpts(ch).mode = choice.setMode;
        else connApplyMode(plugView.edit.channels[ch.id], choice.setMode);
      }
    }
    setPlugDirty(plugChangedParts().any);
    renderPluginView();
  }
  focusTermAction(ch.id);
}

// Focuses the action of terminal `id` after a dialog closed (its row was drawn again).
function focusTermAction(id) {
  var again = document.getElementById('ch-' + termDomId(id) + '-bind');
  if (again) again.focus();
}

// Opens the „Podłącz” dialog of MQTT or Modbus channel `target` ("mqtt/temp", kind "mqtt_in", name `label`): the
// ports
// of its kind; the choice goes into the bindings of this page and is saved after the channels.
async function openChannelDialog(target, kind, label) {
  var choice = await openConnectDialog({ title: 'Podłącz ' + label, sub: '', kinds: null,
    items: plugPortItems({ target: target, kind: kind, off: false }), canDetach: !!plugView.edit.bind[target],
    fixedNote: connFixedLockedSns(plugView.devices, plugSensorType).size > 0,
    note: function() { return ''; } });
  if (!choice) return;
  plugView.edit.bind[target] = choice === 'detach' ? '' : choice.key;
  setPlugDirty(plugChangedParts().any);
  if (typeof updateMqttState === 'function') updateMqttState(plugView.state.mqtt);
  if (typeof updateModbusState === 'function') updateModbusState(plugView.state.modbus);
}

// True while a bound channel `target` feeds a 1-Wire sensor device (bound on „Termometry”, not by this action).
function plugFeedsSensor(target) {
  var key = (plugView.edit && plugView.edit.bind[target]) || '';
  var mod = key && ((plugView.devices && plugView.devices.modules) || []).find(function(m) {
    return String(m.sn) === key.slice(0, key.lastIndexOf(':'));
  });
  return !!mod && plugSensorType(mod.type);
}

// „Podłącz…” or „Zmień” of the row of MQTT or Modbus channel `target`: none on a locked board, for a
// channel not saved
// yet, a thermometer or before the module list arrived.  The text in the row's cell follows the pending binding
// (plugPendingText).
function channelBindAction(target, kind, label) {
  if (!plugView.edit || !plugView.devices || plugBindingsLocked() || plugFeedsSensor(target)) return null;
  var bound = !!plugView.edit.bind[target];
  return h('button', { type: 'button', class: 'link needs-auth', text: bound ? 'Zmień' : 'Podłącz…',
    'aria-label': (bound ? 'Zmień podłączenie ' : 'Podłącz ') + label,
    onclick: function() { openChannelDialog(target, kind, label); } });
}

// Words of an unsaved binding of channel `target` for its row („DIN 1, nie zapisano”), '' while it is as saved.
function plugPendingText(target) {
  var e = plugView.edit;
  var sv = plugView.saved;
  if (!e || !sv || (e.bind[target] || '') === (sv.bind[target] || '')) return '';
  return (e.bind[target] ? plugKeyPort(e.bind[target]) : 'nie') + ', nie zapisano';
}

// Text of the port terminal `ch` is bound to in the edit: the OM name with the brief port reference („IO8 DIN 1”),
// a grey `none` when it feeds no port.
function channelBoundText(ch, none) {
  var key = plugView.edit.bind[ch.id] || '';
  if (!key) return [h('span', { class: 'io-none', text: none })];
  var at = key.lastIndexOf(':');
  var sn = Number(key.slice(0, at));
  var port = key.slice(at + 1);
  var mod = ((plugView.devices && plugView.devices.modules) || []).find(function(m) { return m.sn === sn; });
  return [h('span', { class: 'tl-obj', translate: 'no', text: (mod && mod.names && mod.names[port]) || port }), ' ',
    h('span', { class: 'sym', translate: 'no', text: portShortRef(mod, port) || 'SN ' + sn })];
}

// Field of a terminal dialog: the bound port as text and a link that closes the dialog with its edits kept and opens
// the „Podłącz” dialog.
function termBindField(ch, onBind) {
  var bound = !!plugView.edit.bind[ch.id];
  return h('div', { class: 'field' }, h('p', { class: 'label', text: 'Obiekt w OM' }),
    h('p', { class: 'static-value' }, channelBoundText(ch, 'bez portu'),
      h('button', { type: 'button', class: 'link', text: bound ? 'Zmień podłączenie…' : 'Podłącz…',
        onclick: onBind })));
}

// Mode select of ESP32 channel `ch` in its dialog (only the modes of the pin selectable); a change sets the mode, lets
// a
// binding of the other kind go and redraws the options through `redraw`.
function espModeSelect(ch, opts, redraw) {
  var fields = plugView.cfg.fields || [];
  var modeField = fields.find(function(f) { return f.id === 'mode'; }) || { values: [], labels: [] };
  var mode = h('select', { id: 'ch-' + ch.id + '-mode', 'data-field': 'channels.' + ch.id + '.mode' });
  // A pin of the 1-Wire bus stays "off" here (the firmware refuses anything else with 409).
  var current = modeKey(opts);
  modeField.values.forEach(function(v, i) {
    var allowed = (ch.modes || []).indexOf(v) >= 0;
    var text = (modeField.labels[i] || v) + (allowed ? '' : ' – niedozwolony na tym pinie');
    mode.append(h('option', { value: v, text: text, disabled: !allowed, selected: v === current }));
    // The voltage variant of the analog input, on a board with ADC value channels.
    if (v === 'ain' && hasFeature('adc_value')) {
      mode.append(h('option', { value: 'ain_value', disabled: !allowed, selected: current === 'ain_value',
        text: AIN_VALUE_LABEL + (allowed ? '' : ' – niedozwolony na tym pinie') }));
    }
  });
  mode.addEventListener('change', function() {
    connApplyMode(opts, mode.value);
    // A binding to a port of the other kind would only be an irregularity: the channel lets it go.
    var key = plugView.edit.bind[ch.id];
    // A locked board keeps it (the firmware refuses a changed binding, FixedBinding).
    if (key && !plugBindingsLocked() && PORT_KIND_OF_MODE[modeKey(opts)] !== portKindOfKey(key)) {
      plugView.edit.bind[ch.id] = '';
    }
    onPlugEdit(mode);
    redraw();
  });
  return h('div', { class: 'field' }, h('label', { for: mode.id, text: 'Tryb' }), mode);
}

// Mode select and invert of operator expander channel `ch` in its dialog.
function expDialogFields(ch) {
  var opts = expOpts(ch);
  var id = 'ch-' + termDomId(ch.id) + '-mode';
  var mode = h('select', { id: id, 'data-field': ch.exp.id + '.channels.' + ch.c.id + '.mode' },
    EXP_MODES.map(function(m) { return h('option', { value: m[0], text: m[1], selected: m[0] === opts.mode }); }));
  mode.addEventListener('change', function() {
    opts.mode = mode.value;
    var key = plugView.edit.bind[ch.id];
    if (key && PORT_KIND_OF_MODE[opts.mode] !== portKindOfKey(key)) plugView.edit.bind[ch.id] = '';
    onPlugEdit(mode);
  });
  var inv = h('input', { type: 'checkbox', 'data-field': ch.exp.id + '.channels.' + ch.c.id + '.invert' });
  inv.checked = opts.invert;
  inv.addEventListener('change', function() { opts.invert = inv.checked; onPlugEdit(inv); });
  return [h('div', { class: 'field' }, h('label', { for: id, text: 'Tryb' }), mode),
    h('label', { class: 'check' }, inv, 'Odwróć')];
}

// Option inputs of ESP32 channel `ch` for its options `opts` (the fields visible for its mode); `locked`: wired on the
// board, its invert, pull-up and debounce stay read-only (Z-794; whole configuration locked, op. 2026-11-10).
var ESP_LOCKED_OPTIONS = ['invert', 'pullup', 'debounce_ms'];
function espOptionFields(ch, opts, locked) {
  return termOptionFields(opts).map(function(f) {
    var node = optionInput(ch, f, opts);
    var input = locked && ESP_LOCKED_OPTIONS.indexOf(f.id) >= 0 && $('input', node);
    if (input) input.disabled = true;
    return node;
  });
}

// FieldSpecs of the options shown for options `opts`: visible, without the mode and the value variant (both are the
// „Tryb” choice).
function termOptionFields(opts) {
  return (plugView.cfg.fields || []).filter(function(f) {
    return f.id !== 'mode' && f.id !== 'value' && fieldVisible(f, opts);
  });
}

// Puts the fields of terminal `ch` into the dialog box `box`: the mode (text with the lock on a wired channel), the
// options and, while the terminal can feed a port, the binding line.  `onBind` runs when its link is pressed.
function drawTermFields(ch, box, onBind) {
  var locked = plugChannelLocked(ch.id);
  var parts = [];
  if (ch.exp) {
    parts = expDialogFields(ch);
  } else {
    var opts = plugView.edit.channels[ch.id];
    if (locked) {
      parts.push(h('p', { class: 'static-value' }, termModeText(ch), ' ', lockIcon()));
    } else {
      parts.push(espModeSelect(ch, opts, function() { drawTermFields(ch, box, onBind); }));
    }
    parts = parts.concat(espOptionFields(ch, opts, locked));
  }
  if (!locked && !plugBindingsLocked() && plugView.devices) parts.push(termBindField(ch, onBind));
  box.replaceChildren.apply(box, parts);
}

// Opens the dialog of terminal `ch`: mode, options and the binding line, editing the draft live; „Anuluj” puts the
// draft back, the link of the binding keeps the edits and goes on to the „Podłącz” dialog.  Nothing is saved
// here.
async function openTermDialog(ch) {
  var edit = plugView.edit;
  var opts = ch.exp ? expOpts(ch) : edit.channels[ch.id];
  var before = JSON.stringify({ opts: opts, bind: edit.bind[ch.id] });
  var goBind = false;
  var box = h('div', { class: 'term-fields' });
  drawTermFields(ch, box, function() {
    goBind = true;
    $('#dlg').close('ok');
  });
  var ok = await ask({ title: plugPinName(ch), ok: 'Gotowe', body: [
    ch.gpio !== undefined ? h('p', { class: 'hint', translate: 'no', text: 'GPIO' + ch.gpio }) : '', box] });
  if (!ok) {
    var old = JSON.parse(before);
    Object.keys(opts).forEach(function(k) { delete opts[k]; });
    Object.assign(opts, old.opts);
    edit.bind[ch.id] = old.bind;
  }
  setPlugDirty(plugChangedParts().any);
  renderPluginView();
  if (goBind) openPinDialog(ch); else focusTermAction(ch.id);
}

// Saved state of channel `id` (/api/plugins/state), or null.
function stateChannel(id) {
  return ((plugView.state && plugView.state.channels) || []).find(function(c) { return c.id === id; }) || null;
}

// Short text of the options of a channel for the title of its row: every visible option as "name: value" (flags as
// tak/nie), joined with " · ".
function optionsSummary(fields, opts) {
  return fields.map(function(f) {
    var v = opts[f.id];
    if (f.type === 'bool') return f.label + ': ' + (v ? 'tak' : 'nie');
    if (f.type === 'enum') {
      var i = (f.values || []).indexOf(v);
      return f.label + ': ' + ((f.labels || [])[i] || v);
    }
    return f.label + ': ' + (v === '' || v === undefined ? '–' : v);
  }).join(' · ');
}

// Mode of terminal `ch` in words: the label of the FieldSpec („wejście cyfrowe”), the voltage variant, the mode of
// an
// expander; the 1-Wire bus, a pin a board function holds and the fixed backlight in their own words.
function termModeText(ch) {
  if (ch.fixed) return 'wyjście (stałe)';
  if (ch.exp) return (EXP_MODES.find(function(m) { return m[0] === editMode(ch); }) || ['', editMode(ch)])[1];
  if (takenByOneWire(ch.id)) {
    var st = stateChannel(ch.id);
    var bus = st && termBusOf(st);
    return 'magistrala 1-Wire' + (bus ? ' ' + bus.id : '');
  }
  if ((ch.modes || []).length <= 1) return 'zajęty przez funkcję płytki';
  var key = editMode(ch);
  if (key === 'ain_value') return AIN_VALUE_LABEL;
  var f = (plugView.cfg.fields || []).find(function(x) { return x.id === 'mode'; }) || { values: [], labels: [] };
  return f.labels[f.values.indexOf(key)] || key;
}

// Decision inputs of terminal `ch` for its table row (connect_logic.js).
function termFacts(ch) {
  var bound = !!plugView.edit.bind[ch.id];
  var bus = !ch.exp && takenByOneWire(ch.id);
  var held = !ch.exp && !ch.fixed && (ch.modes || []).length <= 1 && !bus;
  var mode = ch.fixed ? '' : editMode(ch);
  var opts = !ch.exp && !ch.fixed ? plugView.edit.channels[ch.id] : null;
  var shown = opts ? termOptionFields(opts) : [];
  var facts = { bound: bound, bus: bus, held: held, fixed: !!ch.fixed, mode: mode, wired: plugChannelLocked(ch.id),
    locked: plugBindingsLocked(), hasMode: !ch.fixed && !ch.builtin, hasOptions: shown.length > 0,
    wiredOptions: shown.some(function(f) { return f.id !== 'invert'; }),
    canBind: !!(plugView.devices && (plugView.devices.modules || []).length &&
      connPortKindsOfPin(plugPinOf(ch)).length) };
  facts.free = connTermFree(facts);
  facts.action = connTermAction(facts);
  return facts;
}

// Action cell of a row: the button of connTermAction with the id of the jump and focus; on a free row of a pin with
// modes also „Tryb…”.
function termActions(ch, facts) {
  var dom = termDomId(ch.id);
  var name = plugPinName(ch);
  if (facts.action === 'bus') {
    return h('button', { type: 'button', class: 'link', 'data-no-lock': true, text: 'Termometry', onclick: function() {
      openPluginPane('ow-view');
    } });
  }
  if (!facts.action) return null;
  var run = facts.action === 'bind' ? openPinDialog : openTermDialog;
  var text = { bind: facts.bound ? 'Zmień' : 'Podłącz…', edit: 'Zmień', options: 'Opcje' }[facts.action];
  return h('button', { type: 'button', class: 'link needs-auth', id: 'ch-' + dom + '-bind', text: text,
    'aria-label': text.replace('…', '') + ' ' + name, onclick: function() { run(ch); } });
}

// One row of the terminal table in one fixed height: terminal with its GPIO | mode with the options as a short suffix
// (the full list in the title) | OM object | state | action.  A free row says what the terminal can do instead of the
// object, and offers „Tryb…” in the state column.
function termRow(ch) {
  var facts = termFacts(ch);
  var dom = termDomId(ch.id);
  var opts = !ch.exp && !ch.fixed ? plugView.edit.channels[ch.id] : (ch.exp ? expOpts(ch) : null);
  var changed = (plugView.edit.bind[ch.id] || '') !== (plugView.saved.bind[ch.id] || '') || termOptsChanged(ch);
  var term = termCell(ch, changed);
  var act = h('span', { class: 'tl-act pl-act' }, termActions(ch, facts));
  if (facts.free) return freeTermRow(ch, term, act, changed, dom);
  var om = h('span', { class: 'tl-om' }, termOmCell(ch, facts));
  return tableRow(h('div', { class: 'tline' + (changed ? ' changed' : ''), id: 'chan-' + dom }, term,
    termModeCell(ch, opts, facts), om, termStateCell(ch), act));
}

// The terminal cell of a row: the terminal name, its GPIO (or „ekran panelu”), the strapping note and the
// unsaved dot.
function termCell(ch, changed) {
  var sub = ch.gpio !== undefined ? 'GPIO' + ch.gpio : (ch.fixed ? 'ekran openClu' : '');
  return h('span', { class: 'tl-term', title: [plugPinName(ch), sub].filter(Boolean).join(' · ') },
    h('b', { translate: 'no', text: plugPinName(ch) }),
    sub ? h('span', { class: 'tl-gp', translate: 'no', text: sub + (ch.strapping ? ' · rozruchowy' : '') }) : null,
    changed ? h('span', { class: 'pl-dot', title: 'zmiana niezapisana' }) : null);
}

// A free terminal row: „nieużywany”, what the terminal can do and „Tryb…” when it has more than one mode.
function freeTermRow(ch, term, act, changed, dom) {
  var can = connTermCan(ch.modes);
  var modeBtn = !ch.fixed && (ch.modes || []).length > 1 ? h('button', { type: 'button', class: 'link needs-auth',
    text: 'Tryb…', 'aria-label': 'Tryb ' + plugPinName(ch), onclick: function() { openTermDialog(ch); } }) : null;
  return tableRow(h('div', { class: 'tline free' + (changed ? ' changed' : ''), id: 'chan-' + dom }, term,
    h('span', { class: 'tl-mode io-none', text: 'nieużywany' }),
    h('span', { class: 'tl-om', text: can ? 'może: ' + can : '' }),
    h('span', { class: 'tl-st pl-act' }, modeBtn), act));
}

// The mode cell: the mode, its options as a short suffix (the full list in the title) and the lock of a wired one.
function termModeCell(ch, opts, facts) {
  var suffix = opts && !ch.exp ? connTermSuffix(opts) : (opts && opts.invert ? 'odwrócony' : '');
  var modeTitle = opts && !ch.exp ? optionsSummary(termOptionFields(opts), opts) : '';
  return h('span', { class: 'tl-mode', title: modeTitle }, termModeText(ch),
    suffix ? h('span', { class: 'tl-opt', text: ' · ' + suffix }) : null,
    facts.wired ? ' ' : null, facts.wired ? lockIcon() : null);
}

// The OM object cell content: the thermometer count of a 1-Wire bus, else the bound object.
function termOmCell(ch, facts) {
  if (!facts.bus) return channelBoundText(ch, plugBindingsLocked() ? 'brak' : '—');
  var st = stateChannel(ch.id);
  var bus = st && termBusOf(st);
  var n = bus ? bus.sensors : 0;
  return [h('span', { text: n + ' ' + plural(n, 'termometr', 'termometry', 'termometrów') })];
}

// The state cell: an expander channel fills it now, a pin channel gets a LED and a value the state refresh fills.
function termStateCell(ch) {
  if (!ch.exp) {
    return h('span', { class: 'tl-st', 'data-state-for': ch.id },
      h('span', { class: 'led off', 'aria-hidden': 'true' }), h('span', { class: 'tl-val' }));
  }
  var state = h('span', { class: 'tl-st', 'data-exp-state': ch.exp.id + '/' + ch.c.id });
  fillExpState(state, ch.c);
  return state;
}

// Gives row `el` of a terminal table its table roles (the cells are spans, for the fixed-height grid).
function tableRow(el) {
  el.setAttribute('role', 'row');
  Array.from(el.children).forEach(function(c) { c.setAttribute('role', 'cell'); });
  return el;
}

// Port kind of a select key ('sn:port') from the module list.
function portKindOfKey(key) {
  var parts = key.split(':');
  var modules = (plugView.devices && plugView.devices.modules) || [];
  var mod = modules.find(function(m) { return String(m.sn) === parts[0]; });
  return mod ? portKinds(plugView.devices, mod.type)[parts[1]] : null;
}

// Draws the banners of the view: plugin not started, unavailable channels, no modules.
function renderBanners() {
  var root = $('#plug-banners');
  if (!root) return;
  var items = [];
  var esp = plugView.list && (plugView.list.plugins || [])[0];
  var fail = esp && PLUGIN_CONFIG_FAIL[esp.config];
  if (fail) {
    items.push(h('li', { class: 'err' }, h('div', { class: 'att-text' },
      h('b', { text: 'Wtyczka ESP32 nie wystartowała' }),
      h('span', { text: 'Przyczyna: ' + fail + '. Kanały są wyłączone do zapisu poprawnej konfiguracji.' }))));
  }
  if (esp && esp.channels_unavailable > 0) {
    items.push(h('li', { class: 'warn' }, h('div', { class: 'att-text' }, h('b', { text: 'Kanał niedostępny' }),
      h('span', { text: 'Kanały, których pin zajmuje funkcja płytki: ' + esp.channels_unavailable +
        '. Przełącz tę funkcję na gpio na stronie „Płytka” albo wyłącz kanał.' }))));
  }
  var modules = (plugView.devices && plugView.devices.modules) || [];
  if (!plugView.devices) {
    items.push(h('li', { class: 'warn' }, h('div', { class: 'att-text' },
      h('b', { text: 'Lista modułów niedostępna' }),
      h('span', { text: 'Podpięć nie da się teraz zmienić – emulacja CLU nie odpowiada.' }))));
  } else if (!modules.length) {
    items.push(h('li', { class: 'info' }, h('div', { class: 'att-text' }, h('b', { text: 'Brak modułów' }),
      h('span', { text: 'Dodaj moduł na stronie „Moduły” – bez niego zacisku nie ma do czego podpiąć.' })),
      h('button', { type: 'button', text: 'Moduły', onclick: function() { selectTab('modules'); } })));
  }
  root.replaceChildren.apply(root, items);
  // An empty list must not leave its frame behind.
  root.hidden = items.length === 0;
}

// Draws the list of plugin files that are not used (the only plugin of this firmware is ESP32, so
// its view opens directly).
function renderPluginFiles() {
  var root = $('#plug-files');
  if (!root) return;
  var files = (plugView.list && plugView.list.files) || [];
  root.replaceChildren.apply(root, files.map(function(f) {
    return h('li', { class: 'warn' }, h('span', { class: 'st', text: 'nieużywany' }),
      h('b', { text: 'Plik wtyczki ' + f.id + '.json' }),
      h('span', { class: 'detail', text: (FILE_ISSUES[f.issue] || f.issue) + ' – plik zostaje na dysku.' }));
  }));
  root.hidden = files.length === 0;
}

// Group line of an expander in the terminal table (the target of a jump): its title, chip and address, state badge.
function expGroupRow(e) {
  var title = e.builtin ? (expBoardTitle(e)) : 'Ekspander ' + e.id + (e.name ? ' – ' + e.name : '');
  var st = EXP_STATE[e.state] || ['off', e.state];
  return tableRow(h('div', { class: 'tline grp', id: 'exp-' + e.id, tabindex: '-1' },
    h('b', { text: title }),
    h('span', { class: 'sym', translate: 'no', text: expChipName(e) + ' ' + i2cHex(e.addr) +
      (e.bus && e.bus !== 'board' ? ' · ' + e.bus : '') }),
    h('span', { class: 'badge ' + st[0], text: st[1] })));
}

// Title of a board device: its name in the status (board.devices), else in the state answer.
function expBoardTitle(e) {
  var devs = (lastStatus && lastStatus.board && lastStatus.board.devices) || [];
  var d = devs.find(function(x) { return x.id === e.id; });
  return (d && d.title) || e.name || e.id;
}

// Id of the terminal row that has the focus (a jump from „Płytka” landed there), '' when none has it.
function focusedTermRow() {
  var el = document.activeElement;
  return el && el.id && el.classList && el.classList.contains('tline') ? el.id : '';
}

// Gives the focus back to row `id` after the table was drawn again (a state answer that arrives after a jump
// replaces the rows, and the focus of the jump would be lost), with the jump's temporary tabindex.
function refocusTermRow(id) {
  var el = id && document.getElementById(id);
  if (!el || document.activeElement === el) return;
  el.tabIndex = -1;
  el.addEventListener('blur', function() { el.removeAttribute('tabindex'); }, { once: true });
  el.focus({ preventScroll: true });
}

// Draws the terminal table: the used rows under their captions (with the group line of each expander), the free ones
// folded with their names in the summary; both keep one height per row.
function renderTerminals() {
  var focused = focusedTermRow();
  var used = [];
  var free = [];
  var group = null;
  termChannels().forEach(function(ch) {
    if (termFacts(ch).free) {
      free.push(ch);
      return;
    }
    if (ch.exp && ch.exp !== group) {
      group = ch.exp;
      used.push(expGroupRow(ch.exp));
    }
    used.push(termRow(ch));
  });
  var caps = h('div', { class: 'tline cols', role: 'row' }, ['Zacisk', 'Tryb', 'Obiekt w OM', 'Stan', '']
    .map(function(t) { return h('span', { role: 'columnheader', text: t, 'aria-label': t || 'Akcja' }); }));
  var root = $('#plug-channels');
  root.replaceChildren.apply(root, [caps].concat(used));
  var det = $('#term-free');
  det.hidden = !free.length;
  setText('term-free-n', String(free.length));
  var names = free.map(plugPinName).join(', ');
  setText('term-free-names', names);
  $('#term-free-names').title = names;
  var box = $('#term-free-rows');
  box.replaceChildren.apply(box, free.map(termRow));
  setText('term-count', used.filter(function(r) { return !r.classList.contains('grp'); }).length + ' w użyciu · ' +
    free.length + ' ' + plural(free.length, 'wolny', 'wolne', 'wolnych'));
  refocusTermRow(focused);
  applyPlugJump();
  // A pin of „Płytka” without a terminal row: nothing to land on later.
  if (plugJump && plugJump.startsWith('chan-')) plugJump = null;
}

// Draws the terminal view from plugView (saved data plus edits); the state cells are filled by the poll.  The focus
// of a row action stays with the id of the action (focusTermAction).
function renderPluginView() {
  var root = $('#plug-channels');
  if (!root || !plugView.cfg || !plugView.edit) return;
  plugView.display = hasScreen(); // track the screen state to detect the first status (pluginsDisplayChanged)
  if (!termChannels().length) {
    root.replaceChildren(h('p', { class: 'hint', text: 'Ta płytka nie ma wolnych pinów.' }));
  } else {
    renderTerminals();
  }
  renderBanners();
  if (typeof renderOneWire === 'function' && oneWireView.cfg) renderOneWire();
  refreshPlugSaveBar();
  if (plugView.state) updateStateCells(plugView.state);
}

// Draws the loading skeleton (no empty state flashes before the data arrives).
function renderPluginSkeleton() {
  var root = $('#plug-channels');
  if (!root) return;
  root.replaceChildren(h('div', { class: 'tline skel' }), h('div', { class: 'tline skel' }));
}

// Loads the plugin list, the configuration, the module list and the first state, then draws the
// view.  Unsaved changes are kept (a reload only happens on the operator's request).
async function loadPlugins(force) {
  if (typeof loadMqtt === 'function') loadMqtt(force);
  if (typeof loadModbus === 'function') loadModbus(force);
  if (typeof loadOneWire === 'function') loadOneWire(force);
  if (plugView.dirty && !force) return;
  setPlugMsg('');
  if (!plugView.cfg) renderPluginSkeleton();
  try {
    plugView.list = await api('/api/plugins');
    plugView.cfg = await api('/api/plugins/config?id=esp32');
    // Without the module list the view still configures the channels; only the bindings wait.
    plugView.devices = await api('/api/clu/devices').catch(function() { return null; });
    plugView.state = await api('/api/plugins/state');
    noteExpanderFacts(plugView.state.expanders);
    await loadExpanderConfigs(plugView.state);
    if (typeof updateMqttState === 'function') updateMqttState(plugView.state.mqtt);
    if (typeof updateModbusState === 'function') updateModbusState(plugView.state.modbus);
    if (typeof updateOneWireState === 'function') updateOneWireState(plugView.state.onewire);
    plugView.edit = editFromSaved();
    plugView.saved = editFromSaved();
    setPlugDirty(false);
    renderPluginFiles();
    renderPluginView();
  } catch (e) {
    setPlugMsg('Nie udało się wczytać wtyczki: ' + (e.message || 'błąd'));
  }
}

// Marks the input of an API error field (e.g. "channels.gpio6.debounce_ms", an expander's under its id); an option of a
// terminal lives in its dialog, which opens with the field marked; otherwise its fold opens.
async function markPlugError(field) {
  if (!field) return;
  var at = /^(?:(\w+)\.)?channels\.(\w+)\./.exec(field);
  var id = at && (at[1] ? at[1] + '/' + at[2] : at[2]);
  var ch = id && termChannels().find(function(t) { return t.id === id; });
  if (ch) {
    openTermDialog(ch);
    await Promise.resolve();
  }
  var el = $('[data-field="' + field + '"]') || $('[data-field$=".' + field + '"]');
  if (!el) return;
  el.setAttribute('aria-invalid', 'true');
  var det = el.closest('details');
  if (det) det.open = true;
  el.focus();
}

// Bindings of a map { channel: key } as comparable text: without the empty ones, in key order.
function bindText(bind) {
  return JSON.stringify(Object.keys(bind).filter(function(k) { return bind[k]; }).sort().map(function(k) {
    return [k, bind[k]];
  }));
}

// What of the plugin view changed since it was read: { cfg, bind, mqtt, mb, owcal, exp, any }.
function plugChangedParts() {
  var c = {
    cfg: JSON.stringify(configBody(plugView.edit)) !== JSON.stringify(configBody(plugView.saved)),
    bind: bindText(plugView.edit.bind) !== bindText(plugView.saved.bind) ||
      JSON.stringify(plugView.edit.ow) !== JSON.stringify(plugView.saved.ow),
    mqtt: typeof mqttDirty === 'function' && mqttDirty(),
    mb: typeof mbDirty === 'function' && mbDirty(),
    owcal: typeof owCalDirty === 'function' && owCalDirty(),
    exp: expChanges().length > 0,
  };
  c.any = c.cfg || c.bind || c.mqtt || c.mb || c.owcal || c.exp;
  return c;
}

// Sends the changed parts `c` in order: MQTT channels, Modbus channels, the 1-Wire correction, expanders, the
// configuration (PUT /api/plugins/config) and the bindings (PUT /api/clu/devices with the rev read with the list;
// a saved MQTT or Modbus table may have written the list itself, so the rev is read again after it).
async function sendPlugChanges(c) {
  if (c.mqtt) await saveMqtt();
  if (c.mb) await saveModbus();
  if (c.owcal) await saveOwCal();
  if (c.exp) await saveExpanders();
  if (c.cfg) {
    await api('/api/plugins/config?id=esp32', { method: 'PUT', body: configBody(plugView.edit) });
    c.cfgSent = true;
  }
  if (c.bind) {
    if (c.mqtt || c.mb) plugView.devices.rev = (await api('/api/clu/devices')).rev;
    await api('/api/clu/devices', { method: 'PUT', body: { schema: 1, rev: plugView.devices.rev,
      modules: devicesWithBindings(plugView.edit).map(function(m) { return connDeviceItem(m); }) } });
  }
}

// Saves the view: the MQTT and Modbus channels (when changed, mqtt.js, modbus.js), the configuration (when
// changed) through PUT /api/plugins/config, then the bindings (when changed) through PUT /api/clu/devices with the
// rev read with the list (409 when someone else saved the module list in between).
async function savePlugins() {
  if (!plugView.edit) return;
  var c = plugChangedParts();
  if (!c.any) {
    setPlugDirty(false);
    toast('Bez zmian.');
    return;
  }
  // A new MQTT channel without a name would get a made-up id ("kanal-2"): stop at its field first.
  if (c.mqtt && !mqttValidate()) return;
  setPlugSaveError('');
  try {
    await sendPlugChanges(c);
    setPlugDirty(false);
    await loadPlugins(true);
    if (c.bind) setPlugMsg('Zapisano. W Object Managerze kliknij „Odśwież moduły”.', true);
    toast('Zapisano.' + (c.bind ? ' W Object Managerze użyj „Odśwież moduły”.' : ''));
    if (typeof loadModulesFresh === 'function') loadModulesFresh();
  } catch (e) {
    var why = e.message + (e.field ? ' (' + e.field + ')' : '');
    // The configuration went through and only the binding did not: the pin is configured but unbound (harmless).
    var head = c.cfgSent && c.bind ? 'Tryb zacisku zapisany, podłączenie nie: ' : 'Nie zapisano: ';
    setPlugSaveError(head + why + '.');
    toast('Nie zapisano: ' + why, 'err', 7000);
    markPlugError(e.field);
  }
}

// Refreshes only the state cells and the Lua banner (polled every second while the tab is shown).
async function updatePluginState() {
  try {
    plugView.state = await api('/api/plugins/state');
    updateStateCells(plugView.state);
    updateExpanderCells(plugView.state);
    if (typeof updateMqttState === 'function') updateMqttState(plugView.state.mqtt);
    if (typeof updateModbusState === 'function') updateModbusState(plugView.state.modbus);
    if (typeof updateOneWireState === 'function') updateOneWireState(plugView.state.onewire);
  } catch (_) { /* state unavailable: the next poll tries again */ }
}

// Starts the one-second refresh of channel values (only while the tab is shown). The next read is armed only after
// the previous answer, so a slow or absent device never piles requests up in the shared queue; while the status poll
// reports the device unreachable (statusFails > 0) the tick skips the read and only re-arms.
function startPluginsPoll() {
  if (pluginsPollTimer) return;
  pluginsPollTimer = setTimeout(pluginsPollTick, 1000);
}

// One poll step: reads the state when the tab is visible and the device answers, then re-arms unless stopped.
async function pluginsPollTick() {
  var offline = typeof statusFails !== 'undefined' && statusFails > 0;
  if (!document.hidden && !offline) await updatePluginState();
  if (pluginsPollTimer) pluginsPollTimer = setTimeout(pluginsPollTick, 1000);
}

// Stops the refresh when the tab is hidden; a read still in flight does not re-arm.
function stopPluginsPoll() {
  if (pluginsPollTimer) {
    clearTimeout(pluginsPollTimer);
    pluginsPollTimer = null;
  }
}

// Wires the buttons and the name field of the tab, and the browser question before leaving the page
// with unsaved changes.
onPageStart(function() {
  // The shared bar disables its button while the save runs; the product shows the result itself (false).
  if ($('#plug-savebar')) {
    plugBar = productSaveBar('plug-savebar', {
      onSave: async function() { await savePlugins(); return false; },
      onCancel: discardPluginChanges,
    }, [h('span', { class: 'savebar-detail', id: 'plug-save-list' }),
      h('span', { class: 'savebar-detail fault-ink', id: 'plug-save-err', role: 'alert', hidden: true })]);
  }
  window.addEventListener('beforeunload', function(e) {
    if (pluginsHaveChanges()) e.preventDefault();
  });
});

// Called by util.js when the tab is shown.
function onPluginsShow() {
  loadPlugins(false);
  startPluginsPoll();
}

// Called by util.js when the tab is hidden.
function onPluginsHide() {
  stopPluginsPoll();
}

// ---------------------------------------------------------------- board IO and expanders (PCF857x plugin)

// Pane to jump to once „Źródła” has drawn (openPluginPane), or null.
var plugJump = null;

// Opens „Źródła” and jumps to the pane or channel row with id `id` once it is drawn (the "Kanały →" link of
// "Płytka", the „Wtyczka” link of a port on "Moduły").
function openPluginPane(id) {
  plugJump = id;
  selectTab('plugins');
  if (document.getElementById(id)) applyPlugJump();
}

// Jumps to the pending pane when it exists.  A channel row is focusable only for the jump (tabindex until it loses
// the focus), so a click on its text later does not draw the focus ring.
function applyPlugJump() {
  const el = plugJump && document.getElementById(plugJump);
  if (!el) return;
  const fold = el.closest('details');
  if (fold) fold.open = true;
  // A pane not shown yet (its plugin still loading): the loader comes back here.
  if (el.offsetParent === null) return;
  plugJump = null;
  if (!el.hasAttribute('tabindex')) {
    el.tabIndex = -1;
    el.addEventListener('blur', () => el.removeAttribute('tabindex'), { once: true });
  }
  jumpTo(el);
}

// Saved channel options of an expander configuration answer: { p0: { mode, invert } }.
function expChannelsCopy(cfg) {
  const out = {};
  Object.keys((cfg && cfg.channels) || {}).forEach(function(id) {
    out[id] = { mode: cfg.channels[id].mode || 'off', invert: !!cfg.channels[id].invert };
  });
  return out;
}

// Ids of the operator expanders whose channel draft differs from the saved one.
function expChanges() {
  return Object.keys(plugView.expEdit || {}).filter(function(id) {
    return JSON.stringify(plugView.expEdit[id]) !== JSON.stringify(plugView.expSaved[id]);
  });
}

// True when channel `chId` (an ESP32 id or an expander's binding text) is wired on the board (a target "esp32/<chId>"
// of GET /api/clu/devices
// "locked_bindings", Z-794): its binding, mode and invert are read-only (the firmware refuses a change).
function plugChannelLocked(chId) {
  var locks = (plugView.devices && plugView.devices.locked_bindings) || [];
  return locks.some(function(l) { return l.target === channelTarget(chId); });
}

// True when this board's bindings are fixed (GET /api/clu/devices "locked" or the status board.module_set):
// every binding is shown as text, without an action to change it.
function plugBindingsLocked() {
  const d = plugView.devices;
  return !!(d && d.locked && !d.open) || moduleSetLocked();
}

// Writes the state of channel `c` into its cell (first draw and every poll).
function fillExpState(td, c) {
  const off = c.kind === 'off';
  const text = off ? '—' : (c.kind === 'dout' ? (c.value ? 'załączony' : 'wyłączony') : String(c.value));
  const key = (off ? 'x' : c.value) + text;
  if (td.dataset.k === key) return;
  td.dataset.k = key;
  td.replaceChildren(off ? '' : h('span', { class: 'led ' + (c.value ? 'ok' : 'off'), 'aria-hidden': 'true' }),
    h('span', { class: 'tl-val', text: text }));
}

// Updates the state cells of the expander channels from a /api/plugins/state answer.
function updateExpanderCells(state) {
  ((state && state.expanders) || []).forEach(function(e) {
    (e.channels || []).forEach(function(c) {
      const td = $('[data-exp-state="' + e.id + '/' + c.id + '"]');
      if (td) fillExpState(td, c);
    });
  });
}

// Loads the configuration of every operator expander of a state answer (saved and draft copies).
async function loadExpanderConfigs(state) {
  plugView.expCfg = {};
  plugView.expSaved = {};
  plugView.expEdit = {};
  for (const e of (state && state.expanders) || []) {
    if (e.builtin) continue;
    const cfg = await api('/api/plugins/config?id=' + encodeURIComponent(e.id)).catch(function() { return null; });
    if (!cfg) continue;
    plugView.expCfg[e.id] = cfg;
    plugView.expSaved[e.id] = expChannelsCopy(cfg);
    plugView.expEdit[e.id] = expChannelsCopy(cfg);
  }
}

// Saves the changed expander channels one by one; each answer's rev goes into the next request.
async function saveExpanders() {
  let rev = null;
  for (const id of expChanges()) {
    const body = { channels: plugView.expEdit[id] };
    body.rev = rev !== null ? rev : plugView.expCfg[id].rev;
    const r = await api('/api/plugins/config?id=' + encodeURIComponent(id), { method: 'PUT', body: body });
    if (r && r.rev !== undefined) rev = r.rev;
  }
}
