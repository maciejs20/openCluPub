// 1-Wire plugin on the page (docs/clu-plugins.md 13): the section „Termometry” of „Źródła” (D2,
// docs/web-connections.md stage 4): the buses as chips (edited on "Płytka"), „Skanuj” (POST
// /api/plugins/onewire/scan), the correction switch (D8, the setting ow_calibration, POST /api/config), one
// fixed-height
// line per thermometer from GET /api/plugins/onewire/sensors and /api/plugins/state ("onewire"), new ones on top, with
// „Podepnij” (a ONE_WIRE device in the module list, hub chosen automatically with one hub) and „Odepnij” (asks
// first, D9; for a bus thermometer only while it is lost, owUnbindAllowed of onewire_bind.js, op. 2026-12-02),
// saved with the tab's save bar; the coefficients a, b as columns of the same table while the
// correction is on.
// Also the dashboard parts from /api/status ("onewire"): state chips and attention items.  The firmware checks
// everything again.
'use strict';

// Plugin configuration (its presence shows the pane) and the last sensor state.
var oneWireView = {
  cfg: null,    // GET /api/plugins/config?id=onewire
  state: null,  // "onewire" of /api/plugins/state
  sensors: null, // GET /api/plugins/onewire/sensors (candidates, limits)
  shape: '',    // text of the drawn lines; another text redraws them, else only their cells follow
};

// Polish texts of the bus states (docs/api.md onewire.bus).
var OW_BUS = {
  off: 'wyłączona',
  no_pin: 'nie wybrano pinu',
  pin_conflict: 'pin jest też kanałem ESP32 – żadna wtyczka go nie używa',
  driver_error: 'sterownik RMT nie wystartował',
  no_devices: 'brak odpowiedzi czujników (brak urządzeń albo rezystora 4,7 kΩ)',
  bus_error: 'magistrala nie odpowiada poprawnie (zakłócenia, zwarcie)',
  ok: 'działa',
};

// Short badge words of the bus states for the card head of „Płytka” (fits a phone next to the title and the
// switch); the full sentence of OW_BUS goes into the card body.
var OW_BUS_BADGE = {
  off: 'wyłączona',
  no_pin: 'brak pinu',
  pin_conflict: 'konflikt pinu',
  driver_error: 'błąd sterownika',
  no_devices: 'brak czujników',
  bus_error: 'błąd magistrali',
  ok: 'działa',
};

// Polish texts of a scan that did not end normally (docs/api.md onewire.last_scan_result).
var OW_SCAN = {
  no_devices: 'brak urządzeń',
  bus_error: 'błąd magistrali',
  crc_error: 'błąd sumy kontrolnej',
  found: 'przerwany – limit kroków',
};

// Polish texts of a failed read (docs/api.md sensors[].last_error).
var OW_READ = {
  no_response: 'brak odpowiedzi',
  all_zero: 'linia zwarta do masy',
  crc: 'błąd sumy kontrolnej',
  unsupported: 'nieobsługiwany typ',
};

// Polish texts of a load state of /plugins/onewire.json that lost the file (docs/api.md onewire.config).
var OW_CONFIG_FAIL = {
  invalid: 'plik ustawień 1-Wire jest błędny',
  other_board: 'plik ustawień 1-Wire pochodzi z innej płytki',
  read_error: 'nie udało się odczytać pliku ustawień 1-Wire',
  no_files: 'pamięć plików niedostępna',
};

// Time a bus scan takes before the candidates are read again (the same wait as „Skanuj” always had on
// „Moduły”).
var OW_SCAN_READ_MS = 4000;

// Polish names of the families.
var OW_FAMILY = { ds18b20: 'DS18B20', ds18s20: 'DS18S20', other: 'inne urządzenie' };

// --------------------------------------------------------------- dashboard

// State chips of the „Źródła” section of the overview (the irregularities are attention items).
function oneWireChips(o) {
  if (!o || o.enabled === undefined) return [];
  if (!o.enabled) return [stateChip('off', '1-Wire', 'wyłączone')];
  const scan = o.scanned ? `ostatni skan ${o.last_scan_age_s} s temu: ${o.last_scan_found}` +
    (OW_SCAN[o.last_scan_result] ? ' (' + OW_SCAN[o.last_scan_result] + ')' : '') : 'jeszcze bez skanu';
  return [
    ...(o.buses || []).filter(b => b.state !== 'off').map(b => stateChip(b.state === 'ok' ? 'ok' : 'bad',
      '1-Wire ' + b.id, (b.gpio !== undefined ? 'GPIO' + b.gpio + ', ' : '') + (OW_BUS[b.state] || b.state))),
    stateChip(o.lost ? 'warn' : 'ok', 'Czujniki 1-Wire', `${o.present || 0} z ${o.sensors || 0} odpowiada` +
      (o.lost ? `, utracone: ${o.lost}` : '') + `, podpięte: ${o.bound || 0}` +
      (o.unsupported ? `, inne urządzenia: ${o.unsupported}` : '')),
    // The scan age is its own chip, so no chip line is wider than a phone screen (Z-181).
    stateChip('ok', 'Skan 1-Wire', scan),
    stateChip(o.crc_errors ? 'warn' : 'ok', 'Błędy odczytu 1-Wire',
      `CRC: ${o.crc_errors || 0}, bez odpowiedzi: ${o.read_errors || 0}`),
  ];
}

// Action of the 1-Wire fault items.
function owSourcesAction() {
  return { label: 'Źródła', run: () => selectTab('plugins') };
}

// Bus of /api/status onewire.buses[] whose id is the fault source, with its name „1-Wire ow2 (GPIO13)”.
function owBusOf(s, id) {
  const b = ((s.onewire || {}).buses || []).find(x => x.id === id) || { id };
  return { b, name: `1-Wire ${b.id}` + (b.gpio !== undefined ? ` (GPIO${b.gpio})` : '') };
}

// Explanation of onewire.sensorLost: a bound sensor by ROM or MQTT topic (lost_sensors of /api/status: the bus
// stopped answering, or the MQTT messages stopped for longer than the channel's "no data" time), or the unbound
// thermometers of a bus by its id.
function owLostDetail(f, s) {
  const o = s.onewire || {};
  const x = (o.lost_sensors || []).find(e => e.rom === f.source || faultSource(e.topic) === f.source);
  const show = { label: 'Pokaż termometry', run: () => openPluginPane('ow-view') };
  if (x) {
    return { text: `SN ${x.sn}: ` + (x.source === 'bus' ? `magistrala 1-Wire ${x.bus || ''}, ROM ` + x.rom
      : 'MQTT ' + x.topic) + '. Obiekt CLU dostał OnDisconnect (Status 0, wartość bez zmian); następny odczyt da '
      + 'OnConnect.', action: show };
  }
  const { b } = owBusOf(s, f.source);
  const bound = (o.lost_sensors || []).filter(e => e.source === 'bus' && e.bus === b.id).length;
  const n = (b.lost || 0) - bound;
  if (n <= 0) return { action: show };
  return { text: `${n} ${plural(n, 'niepodpięty czujnik nie odpowiada', 'niepodpięte czujniki nie odpowiadają',
    'niepodpiętych czujników nie odpowiada')} w kolejnych odczytach.`, action: owSourcesAction() };
}

// Why the thermometer correction is not applied as saved ('' when the status says nothing).
function owCalWhy(c) {
  if (c.no_memory) return 'brak pamięci na tablicę korekty';
  if (c.file === 'invalid') return 'plik korekty jest błędny';
  return c.file === 'read_error' || c.file === 'no_files' ? 'nie udało się odczytać pliku korekty' : '';
}

// Explanations of the 1-Wire faults (fault model part 2, 1.22.0): the texts and counts of the former page items, each
// bus item with the bus name the old title carried; the title comes from the catalogue.  Only with status.js loaded
// before (the overview).
const OW_FAULT_DETAIL = {
  'onewire.busDead': (f, s) => {
    const { b, name } = owBusOf(s, f.source);
    return { text: b.state ? `${name}: ${OW_BUS[b.state] || b.state}.` : '', action: owSourcesAction() };
  },
  'onewire.config': (f, s) => ({ text: (OW_CONFIG_FAIL[(s.onewire || {}).config] || '') +
    ' – wtyczka jest wyłączona do zapisu nowych ustawień.', action: owSourcesAction() }),
  'onewire.sensorLost': owLostDetail,
  'onewire.calFailed': (f, s) => ({ text: owCalWhy((s.onewire || {}).calibration || {}) +
    ' – obiekty CLU, MQTT i strona dostają odczyty bez korekty. Zapisz tablicę ponownie.',
    action: owSourcesAction() }),
  'onewire.crcErrors': (f, s) => {
    const { b, name } = owBusOf(s, f.source);
    return { text: `${name}: ${b.crc_errors} od startu. Sprawdź przewody, długość magistrali i rezystor 4,7 kΩ.`,
      action: owSourcesAction() };
  },
  'onewire.tooMany': (f, s) => ({ text: `${owBusOf(s, f.source).name}: skan znalazł więcej urządzeń niż openClu `
    + 'obsługuje (20 na magistralę); nadmiarowe są pominięte.', action: owSourcesAction() }),
  'onewire.duplicateRom': (f, s) => {
    const { b, name } = owBusOf(s, f.source);
    const n = b.duplicate_roms;
    return { text: `${name}: ${n} ${plural(n, 'czujnik znaleziony też na innej magistrali – odczytuje go',
      'czujniki znalezione też na innej magistrali – odczytuje je',
      'czujników znalezionych też na innej magistrali – odczytuje je')} tamta. Sprawdź, czy jeden przewód `
      + 'nie jest podłączony do dwóch pinów.', action: owSourcesAction() };
  },
  'onewire.bindingInvalid': (f, s) => {
    const n = (s.onewire || {}).binding_issues;
    return { text: `${n} ${plural(n, 'port wskazuje', 'porty wskazują', 'portów wskazuje')} czujnik 1-Wire błędnie `
      + '(zły zapis ROM, port inny niż temperatura czujnika ONE_WIRE albo wyłączona wtyczka).',
      action: { label: 'Moduły', run: () => selectTab('modules') } };
  },
  'onewire.pluginNoMemory': () => ({
    text: 'Zabrakło pamięci na stan wtyczki 1-Wire – 1-Wire jest wyłączone. Uruchom openClu ponownie.',
    action: owSourcesAction() }),
};
if (typeof FAULT_DETAIL === 'object') Object.assign(FAULT_DETAIL, OW_FAULT_DETAIL);

// --------------------------------------------------------------- sensors

// Temperature with one decimal in pl-PL.
function fmtTemp(t) {
  return Number(t).toLocaleString('pl-PL', { minimumFractionDigits: 1, maximumFractionDigits: 1 }) + ' °C';
}

// Bus state entry of ROM `rom`, or null.
function owRead(rom) {
  return ((oneWireView.state && oneWireView.state.sensors) || []).find(s => s.rom === rom) || null;
}

// Sensor devices of the edited module list of „Źródła” (pending „Podepnij” and „Odepnij” applied).
function owDevices() {
  if (!plugView.edit || !plugView.devices) return [];
  return devicesWithBindings(plugView.edit).filter(m => plugSensorType(m.type));
}

// Modules a thermometer can hang on (catalogue "hub"), from the edited list.
function owHubs() {
  const types = (plugView.devices && plugView.devices.types) || [];
  return ((plugView.devices && plugView.devices.modules) || []).filter(m =>
    (types.find(t => t.name === m.type) || {}).hub);
}

// Limits of the board's thermometers ({ per_hub, total }).
function owLimits() {
  return (oneWireView.sensors && oneWireView.sensors.limits) || { per_hub: 25, total: 160 };
}

// Temperature cell of a line: { text, title }: the value and its age, a corrected reading with the sensor's own value;
// „—” without a value.
function owTempCell(line) {
  const read = line.rom ? owRead(line.rom) : null;
  const src = line.source;
  if (read && read.has_value) {
    const value = read.corrected ? `${fmtTemp(read.raw_temp)} → ${fmtTemp(read.temp)}` : fmtTemp(read.temp);
    const stale = read.present ? '' : ' · ostatnio';
    return { text: `${value} · ${read.age_s} s${stale}`, title: `${read.bits} bit, ${read.age_s} s temu` };
  }
  if (src && src.has_value) {
    const v = src.kind === 'bus' ? fmtTemp(src.temp) : String(src.value).replace('.', ',') + ' °C';
    return { text: `${v} · ${src.age_s || 0} s`, title: src.topic || '' };
  }
  if (src && src.kind === 'mqtt') {
    return { text: 'brak wiadomości MQTT', title: src.topic ? 'temat ' + src.topic : '' };
  }
  return { text: '—', title: '' };
}

// Number of the thermometers of the table fed by an MQTT channel.
function owMqttCount() {
  return owCurrentLines().filter(l => l.source && l.source.kind === 'mqtt').length;
}

// Kind of the „Podłącz” items of thermometer source `x`: an MQTT input channel or a bus ROM.
function owSourceKind(x) {
  return x.kind === 'mqtt' ? 'mqtt_in' : 'onewire';
}

// Temperature ports of the other modules (the SmartPanel „TEMP”) that source `x` can feed, as „Podłącz” items
// (operator 2026-11-17: „Podepnij” is not only a new sensor object on a hub).
function owPortItems(x) {
  if (!x || !plugView.devices || !plugView.edit) return [];
  const types = plugView.devices.types || [];
  const isTemp = it => ((types.find(t => t.name === it.module.type) || {}).ports || [])
    .some(p => p.id === it.port && p.value === 'temperature');
  return plugPortItems({ target: x.target, kind: owSourceKind(x), off: false }).filter(isTemp);
}

// Port of a module other than a sensor that a source of `line` is bound to: { module, port, target }, or null.
function owPortOf(line) {
  if (!plugView.edit || !plugView.devices) return null;
  const targets = (line.sources || []).map(x => x.target);
  for (const m of devicesWithBindings(plugView.edit)) {
    if (plugSensorType(m.type)) continue;
    const hit = Object.entries(m.ports || {}).find(([, t]) => targets.includes(t));
    if (hit) return { module: m, port: hit[0], target: hit[1] };
  }
  return null;
}

// State of a line (connOwState); a thermometer on a module port counts as bound there.
function owState(line) {
  const read = line.rom ? owRead(line.rom) : null;
  return connOwState(line.port ? Object.assign({}, line, { bound: line.port.module }) : line, read, OW_READ);
}

// True when the module-list parts of a line can change here: a logged-in board with an open module set.
function owCanBind() {
  return !plugBindingsLocked() && !!plugView.devices && !!plugView.edit;
}

// Reason „Podepnij” of free line `line` is off, '' when it works: a hub with room or a free temperature port.
function owBindBlock(line) {
  const hubs = owHubs();
  const port = line.sources.some(x => owPortItems(x).some(i => i.state === 'free'));
  if (!hubs.length && !port) return 'najpierw dodaj moduł DIGITAL_INPUT_MINI_FM albo ANALOG_DIN';
  const devs = owDevices();
  if (!port && !hubs.some(m => !connOwNoRoom(m.sn, devs, owLimits()))) {
    return connOwNoRoom(hubs[0].sn, devs, owLimits());
  }
  const list = boundPorts({ modules: devicesWithBindings(plugView.edit) });
  const taken = line.sources.length === 1 && Object.values(list).includes(line.sources[0].target);
  return taken ? 'to źródło jest już podpięte do portu' : '';
}

// Places of source `x` in the dialog of „Podepnij”: a hub with room (a new ONEW_SENSOR object there) and the
// temperature ports of other modules (the SmartPanel „TEMP”, operator 2026-11-17); taken ones stay visible, off.
function owPlaces(x) {
  const devs = owDevices();
  const limits = owLimits();
  const hubs = owHubs().map(m => {
    const full = connOwNoRoom(m.sn, devs, limits);
    return { value: 'hub:' + m.sn, hub: m.sn, off: !!full,
      text: `${m.name || m.type} · SN ${m.sn} – nowy czujnik` + (full ? ' – ' + full : '') };
  });
  const ports = owPortItems(x).map(i => ({ value: 'port:' + i.key, key: i.key, off: i.state === 'taken',
    text: `${i.group} · ${i.main}` + (i.sub ? ` (${i.sub})` : '') +
      (i.state === 'taken' ? ' – zajęty: ' + i.why : '') }));
  return hubs.concat(ports);
}

// Dialog of „Podepnij”, only for what has a choice: where it goes (a hub or a temperature port), the source of a
// sensor seen on the bus and in MQTT, the ROM of an MQTT sensor without one that goes to a hub.  Returns
// { hub, port, target, id } or null when cancelled.
async function owBindDialog(line) {
  const src = h('select', { id: 'ow-src' }, line.sources.map(x =>
    h('option', { value: x.target, text: owSourceText(x) })));
  const place = h('select', { id: 'ow-place' });
  const fill = () => {
    const x = line.sources.find(s => s.target === src.value) || line.sources[0];
    const list = owPlaces(x);
    const first = list.find(o => !o.off);
    place.replaceChildren(...list.map(o => h('option', { value: o.value, disabled: o.off, selected: o === first,
      text: o.text })));
    return list;
  };
  src.addEventListener('change', fill);
  const places = fill();
  const body = [];
  if (places.length > 1) body.push(h('div', { class: 'field' }, h('label', { for: 'ow-place', text: 'Gdzie' }), place));
  if (line.sources.length > 1) {
    body.push(h('div', { class: 'field' }, h('label', { for: 'ow-src', text: 'Źródło' }), src));
  }
  const typed = h('input', { id: 'ow-typed', type: 'text', maxlength: '24', autocomplete: 'off', spellcheck: 'false',
    translate: 'no' });
  const toHub = places.some(o => o.hub && !o.off);
  if (!line.rom && toHub) {
    body.push(h('div', { class: 'field' }, h('label', { for: 'ow-typed',
      text: 'ROM termometru (16 znaków) albo numer seryjny – dla nowego czujnika' }), typed));
  }
  if (!body.length || (await ask({ title: 'Podepnij termometr', ok: 'Podepnij', body }))) {
    const v = place.value || '';
    return { hub: v.startsWith('hub:') ? Number(v.slice(4)) : 0, port: v.startsWith('port:') ? v.slice(5) : '',
      target: src.value, id: typed.value.trim() };
  }
  return null;
}

// „Podepnij”: adds the sensor device to the pending list: SN and name of the ROM (F-82), or as the firmware answers
// for
// a typed id (GET /api/plugins/onewire/check); a taken SN or a refused id is a toast and nothing changes.
async function owBind(line) {
  const c = await owBindDialog(line);
  if (!c) return;
  if (c.port) {
    // A temperature port of another module: the source is bound to it like from „Podłącz”, no new object.
    plugView.edit.bind[c.target] = c.port;
    setPlugDirty(plugChangedParts().any);
    renderOneWire();
    return;
  }
  let sn = line.sn;
  let name = line.name;
  if (!line.rom) {
    try {
      const r = await api('/api/plugins/onewire/check?id=' + encodeURIComponent(c.id));
      sn = r.sn;
      name = r.name;
    } catch (e) {
      toast('Nie podpięto: ' + (e.message || 'błąd'), 'err', 7000);
      return;
    }
  }
  const owner = devicesWithBindings(plugView.edit).find(m => Number(m.sn) === Number(sn));
  if (owner) {
    toast(`Numer seryjny ${sn} ma już ${owner.name || owner.type} – każde urządzenie musi mieć inny.`, 'err',
      7000);
    return;
  }
  plugView.edit.ow.add.push({ type: 'ONE_WIRE', sn, name, hub: c.hub, ports: { temp: c.target } });
  setPlugDirty(true);
  renderOneWire();
}

// „Odepnij”: a saved thermometer asks first, its OM object disappears (D9); one bound in this edit just goes.
async function owUnbind(line) {
  const edit = plugView.edit;
  const pending = edit.ow.add.findIndex(m => m.sn === line.bound.sn);
  if (pending >= 0) {
    edit.ow.add.splice(pending, 1);
  } else {
    const om = line.bound.names && line.bound.names.temp;
    if (!await ask({ title: 'Odpiąć termometr?', danger: true, ok: 'Odepnij', body: [
      `Obiekt ${om || line.bound.name} zniknie z Object Managera po „Odśwież moduły”, a skrypty, ` +
      'które go używają, przestaną dostawać temperaturę. openClu zmieni się po „Zapisz”.'] })) return;
    edit.ow.drop.push(line.bound.sn);
  }
  setPlugDirty(plugChangedParts().any);
  renderOneWire();
}

// OM object cell of a line: the object in mono, an unbound line says where it goes; a pending binding says when;
// a thermometer on a module port names that port („SmartPanel · TEMP”).
function owObjectCell(line) {
  if (line.other) return [h('span', { class: 'io-none', text: '—' })];
  if (line.port) {
    const m = line.port.module;
    const om = m.names && m.names[line.port.port];
    return [h('span', { class: 'tl-obj', translate: 'no',
      text: om || `${m.name || m.type} · ${portShortName(line.port.port)}` })];
  }
  if (!line.bound) {
    if (plugBindingsLocked()) return [h('span', { class: 'io-none', text: 'nie podpięty' })];
    const places = line.sources.length ? owPlaces(line.sources[0]).filter(o => !o.off) : [];
    const hubs = owHubs();
    const only = places.length === 1 && places[0].hub ? hubs.find(m => m.sn === places[0].hub) : null;
    return [h('span', { class: 'io-none', translate: 'no',
      text: only ? 'trafi do ' + (only.name || only.type) : 'nie podpięty' })];
  }
  const om = line.bound.names && line.bound.names.temp;
  return [h('span', { class: om ? 'tl-obj' : 'io-none', translate: 'no', text: om || 'obiekt po zapisie' })];
}

// Action of a line: „Podepnij” (disabled with its reason), „Odepnij”, none on a locked board or for another
// device.
function owAction(line) {
  if (!owCanBind() || line.other) return null;
  if (line.port) {
    // „Odepnij” of a module port: the port loses the source, its object stays (like „Odłącz”, D9).
    return h('button', { type: 'button', class: 'link needs-auth', text: 'Odepnij',
      'aria-label': 'Odepnij ' + (line.rom || line.name), onclick: () => {
        plugView.edit.bind[line.port.target] = '';
        setPlugDirty(plugChangedParts().any);
        renderOneWire();
      } });
  }
  if (line.bound) {
    if (!owUnbindAllowed(line)) return null;
    return h('button', { type: 'button', class: 'link needs-auth', text: 'Odepnij',
      'aria-label': 'Odepnij ' + (line.rom || line.name), onclick: () => owUnbind(line) });
  }
  const why = owBindBlock(line);
  return h('button', { type: 'button', class: 'link needs-auth', text: 'Podepnij', disabled: !!why, title: why,
    'aria-label': 'Podepnij ' + (line.rom || line.name), onclick: () => owBind(line) });
}

// True when a line differs from the saved list (a pending „Podepnij”).
function owLineChanged(line) {
  return !!line.bound && plugView.edit && plugView.edit.ow.add.some(m => m.sn === line.bound.sn);
}

// Cells of the correction of a line (columns a, b, on, remove; one `.tl-cal` cell), for a thermometer with a ROM.
function owCalCell(id) {
  if (!id) return h('span', { class: 'tl-cal' });
  const at = (owCal.edit || []).findIndex(x => x.id === id);
  const e = at >= 0 ? owCal.edit[at] : null;
  const en = h('input', { type: 'checkbox', role: 'switch', 'aria-label': 'Korekta czujnika ' + id + ' włączona',
    'data-field': at >= 0 ? `items[${at}].enabled` : undefined });
  en.checked = !!(e && e.enabled);
  en.addEventListener('change', () => { owCalTake(id).enabled = en.checked; onOwCalEdit(); });
  return h('span', { class: 'tl-cal' }, owCalInput(id, 'a', e ? e.a : 1, at), owCalInput(id, 'b', e ? e.b : 0, at),
    h('label', { class: 'switch' }, en),
    e ? h('button', { type: 'button', class: 'quiet mq-btn needs-auth', text: '×',
      'aria-label': 'Usuń korektę czujnika ' + id, title: 'Usuń korektę', onclick: () => {
        owCal.edit = owCal.edit.filter(x => x.id !== id);
        onOwCalEdit();
        renderOneWireLines(true);
      } }) : null);
}

// Title of a line's ROM cell: family, the SN the CLU gives it and the bus reading, joined with „·”.
function owTermTitle(line) {
  const read = line.rom ? owRead(line.rom) : null;
  const fam = OW_FAMILY[line.family] || line.family || '';
  return [fam, line.sn ? 'SN wg CLU ' + line.sn : '', read && read.bus ? oneWireBusText(read) : '']
    .filter(Boolean).join(' · ');
}

// ROM cell of a line: the name in bold and, for a thermometer fed by an MQTT channel (not by a bus), a tag naming
// that channel (operator 2026-11-16: with the bus off it looked like a sensor from nowhere).
function owTermCell(line) {
  const name = line.rom || line.name || (line.source && line.source.topic) || line.key;
  const src = line.source || {};
  const mqtt = src.kind === 'mqtt' ? h('span', { class: 'tag ow-src', translate: 'no', text: 'MQTT: ' + (src.id || ''),
    title: src.topic ? 'temat ' + src.topic : '' }) : null;
  return h('span', { class: 'tl-term', title: owTermTitle(line) },
    h('b', { class: 'mono', translate: 'no', text: name }), mqtt);
}

// Class list of a line's row: correction columns, a new thermometer, a pending change.
function owLineClass(line, cal, st) {
  return 'tline ow' + (cal ? ' cal' : '') + (st.isNew ? ' fresh' : '') + (owLineChanged(line) ? ' changed' : '');
}

// One line of the table in one fixed height: ROM (family and the SN the CLU gives it in the title) | temperature and
// age | OM object | state | action; while the correction is on also a, b, on.
function owLine(line, cal) {
  const temp = owTempCell(line);
  const st = owState(line);
  const row = h('div', { class: owLineClass(line, cal, st), 'data-ow': line.key },
    owTermCell(line), h('span', { class: 'tl-mode', title: temp.title, text: temp.text }),
    h('span', { class: 'tl-om' }, owObjectCell(line)),
    owStateCell(st), cal ? owCalCell(line.rom) : null, h('span', { class: 'tl-act pl-act' }, owAction(line)));
  return tableRow(row);
}

// State cell of a line: LED and word, „nowy” as a signal tag.
function owStateCell(st) {
  if (st.isNew) return h('span', { class: 'tl-st' }, h('span', { class: 'tag signal', text: st.text }));
  return h('span', { class: 'tl-st' + (st.warn ? ' warn' : ''), title: st.text },
    h('span', { class: 'led ' + st.led, 'aria-hidden': 'true' }), h('span', { class: 'tl-val', text: st.text }));
}

// Line of a correction entry with no thermometer on the bus: ROM, the reason, a, b, on, remove.
function owCalOnlyLine(id) {
  return tableRow(h('div', { class: 'tline ow cal', 'data-ow': 'cal:' + id },
    h('span', { class: 'tl-term' }, h('b', { class: 'mono', translate: 'no', text: id })),
    h('span', { class: 'tl-mode', text: 'nie ma go na magistrali' }), h('span', { class: 'tl-om' }),
    h('span', { class: 'tl-st' }), owCalCell(id), h('span', { class: 'tl-act' })));
}

// The lines of the table with the current edits.
function owCurrentLines() {
  const lines = connOwLines((oneWireView.sensors && oneWireView.sensors.candidates) || [],
    (oneWireView.state && oneWireView.state.sensors) || [], owDevices());
  for (const l of lines) {
    if (l.bound || l.other) continue;
    l.port = owPortOf(l);
    if (l.port) l.source = l.sources.find(x => x.target === l.port.target) || l.source;
  }
  return lines;
}

// Draws the lines, or only their cells when the set of lines is the same (`force` redraws; a focused field stops a
// redraw): temperature and state follow every poll without taking the focus off a button or a coefficient.
function renderOneWireLines(force) {
  const root = $('#ow-sensors');
  const lines = owCurrentLines();
  const cal = !!owCal.cfg && owCal.switchOn;
  const extra = cal ? owCalRowIds().filter(id => !lines.some(l => l.rom === id)) : [];
  const shape = JSON.stringify([cal, extra, (owCal.edit || []).map(e => e.id), lines.map(l => [l.key, !!l.bound,
    l.bound && l.bound.sn, l.port && l.port.target, owState(l).isNew]), owCanBind()]);
  if (force || (shape !== oneWireView.shape && !root.contains(document.activeElement))) {
    oneWireView.shape = shape;
    owDrawLines(root, lines, cal, extra);
    return;
  }
  for (const l of lines) {
    const row = $(`[data-ow="${l.key}"]`, root);
    if (!row) continue;
    const t = owTempCell(l);
    setCellText($('.tl-mode', row), t.text);
    $('.tl-mode', row).title = t.title;
    const st = owState(l);
    const fresh = owStateCell(st);
    const old = $('.tl-st', row);
    if (old.textContent !== fresh.textContent || old.className !== fresh.className) old.replaceWith(fresh);
  }
}

// Sets `el`'s text only on a change.
function setCellText(el, text) {
  if (el.textContent !== text) el.textContent = text;
}

// Fills the table: captions, lines and correction-only lines, or the empty state of the bus.
function owDrawLines(root, lines, cal, extra) {
  const heads = ['Termometr (ROM)', 'Temperatura', 'Obiekt w OM', 'Stan']
    .concat(cal ? ['a · b · włączona'] : [], ['']);
  const caps = h('div', { class: 'tline ow cols' + (cal ? ' cal' : ''), role: 'row' }, heads.map(t =>
    h('span', { role: 'columnheader', text: t, 'aria-label': t || 'Akcja' })));
  const rows = lines.map(l => owLine(l, cal)).concat(extra.map(owCalOnlyLine));
  if (rows.length) {
    root.replaceChildren(caps, ...rows);
  } else if (lastStatus && lastStatus.onewire && lastStatus.onewire.enabled) {
    root.replaceChildren(h('p', { class: 'hint mq-empty',
      text: 'Brak czujników. Podłącz je i użyj „Skanuj”.' }));
  } else {
    root.replaceChildren(h('p', { class: 'hint mq-empty' }, 'Magistrala wyłączona – ',
      h('a', { href: '#board', text: 'włącz ją na stronie „Płytka”' }), '.'));
  }
}

// Bus of a sensor or a bus entry as "ow2 · GPIO13" (the pin left out when none).
function oneWireBusText(b) {
  return (b.bus || b.id || '') + (b.gpio !== undefined && b.gpio !== null ? ' · GPIO' + b.gpio : '');
}

// Connector of a pin from the ESP32 channels („P6 TMP1 (1-Wire)”), '' when unknown.
function owConnector(gpio) {
  const ch = ((plugView.state && plugView.state.channels) || []).find(c => c.gpio === gpio);
  return (ch && ch.connector) || '';
}

// Bus chips: LED, id, connector and pin, how many answer or why the bus does not work; the link to „Płytka”, the
// only
// editor of the buses.
function renderOneWireBuses() {
  const o = (lastStatus && lastStatus.onewire) || {};
  const list = o.buses || (oneWireView.state && oneWireView.state.buses) || [];
  const chips = list.map(b => h('span', { class: 'ow-bus', title: OW_BUS[b.state] || b.state },
    h('span', { class: 'led ' + (b.state === 'ok' ? 'ok' : (b.state === 'off' ? 'off' : 'warn')),
      'aria-hidden': 'true' }),
    h('b', { translate: 'no', text: b.id }),
    h('span', { class: 'mono', translate: 'no', text: [owConnector(b.gpio), b.gpio !== undefined ? 'GPIO' + b.gpio : '']
      .filter(Boolean).join(' · ') }),
    h('span', { text: b.state === 'ok' ? `${b.present || 0} z ${b.sensors || 0} odpowiada`
      : (OW_BUS[b.state] || b.state) })));
  $('#ow-buses').replaceChildren(...chips,
    h('a', { href: '#board', class: 'ow-buslink', text: 'Magistrale – Płytka →' }));
}

// Count line of the head and the scan line.
function renderOneWireLine() {
  const o = (lastStatus && lastStatus.onewire) || {};
  const lim = owLimits();
  const n = owDevices().length;
  setText('ow-count', `${n} ${plural(n, 'podpięty', 'podpięte', 'podpiętych')} · limit ${lim.per_hub} na moduł, ` +
    `${lim.total} razem`);
  // Off: the empty state of the sensor list says it once, with the action (F20); thermometers that still show come
  // from MQTT channels, and the line says so (operator 2026-11-16).
  const mqtt = owMqttCount();
  $('#ow-state-line').hidden = !o.enabled && !mqtt;
  if (!o.enabled) {
    if (mqtt) {
      setText('ow-state-line', `Magistrala 1-Wire jest wyłączona. ${mqtt === 1 ? 'Termometr na liście przychodzi'
        : 'Termometry na liście przychodzą'} z kanałów MQTT (Źródła → MQTT – kanały).`);
    }
    return;
  }
  setText('ow-state-line', (o.scanning ? 'Skanowanie…' : (o.scanned ? `Ostatni skan ${o.last_scan_age_s} s temu, ` +
    `znaleziono ${o.last_scan_found}.` : 'Bez skanu.')) + (mqtt ? ` Z kanałów MQTT: ${mqtt}.` : ''));
}

// Correction switch of the section (D8): the edit, a text in the read-only view; hidden without the setting.
function renderOwCalSwitch() {
  const row = $('#ow-calrow');
  row.hidden = !owCal.cfg;
  if (!owCal.cfg) return;
  const sw = $('#ow-cal-switch');
  if (sw.checked !== owCal.switchOn) sw.checked = owCal.switchOn;
  setText('ow-cal-ro', owCal.switchOn ? ': włączona' : ': wyłączona');
}

// Draws the section: buses, scan state, the correction switch and the lines; a new thermometer in the state reads the
// candidates again.
function renderOneWire() {
  const scan = $('#ow-scan');
  scan.disabled = !(lastStatus && lastStatus.onewire && lastStatus.onewire.enabled);
  // A disabled quiet button needs its reason (F04): the pointer gets it as a tooltip.
  scan.title = scan.disabled ? 'Magistrale 1-Wire są wyłączone – włącz je na stronie „Płytka”.' : '';
  renderOneWireBuses();
  renderOneWireLine();
  renderOwCalSwitch();
  renderOneWireLines(false);
  renderOwCal();
  owCheckCandidates();
}

// Reads the candidates again when the bus state names a thermometer they lack (after a scan); at most one read at a
// time.
function owCheckCandidates() {
  const known = ((oneWireView.sensors && oneWireView.sensors.candidates) || []).map(c => c.rom);
  const fresh = ((oneWireView.state && oneWireView.state.sensors) || []).some(s => s.family !== 'other' &&
    !known.includes(s.rom));
  if (!fresh || oneWireView.reading) return;
  oneWireView.reading = true;
  api('/api/plugins/onewire/sensors').then(r => {
    oneWireView.sensors = r;
    renderOneWire();
  }).catch(() => {}).finally(() => { oneWireView.reading = false; });
}

// Takes a new /api/plugins/state "onewire" part: the cells of the lines follow it.
function updateOneWireState(state) {
  oneWireView.state = state || null;
  if (oneWireView.cfg) renderOneWire();
}

// Loads the plugin configuration to learn whether the firmware has the plugin (an older firmware hides the pane),
// and the thermometer correction (kept while it has unsaved edits, unless `force`).
async function loadOneWire(force) {
  const pane = $('#ow-view');
  if (!pane) return;
  loadOwCal(force);
  try {
    oneWireView.cfg = await api('/api/plugins/config?id=onewire');
    oneWireView.sensors = await api('/api/plugins/onewire/sensors').catch(() => null);
    pane.hidden = false;
    renderOneWire();
    applyPlugJump();
  } catch (e) {
    pane.hidden = e.status === 404;
    if (e.status !== 404) setPlugMsg('Nie udało się wczytać ustawień 1-Wire: ' + (e.message || 'błąd'));
  }
}

// Asks for a scan; the result comes with the next state polls.
async function scanOneWire() {
  const btn = $('#ow-scan');
  btn.disabled = true;
  try {
    await api('/api/plugins/onewire/scan', { method: 'POST' });
    toast('Skanowanie magistral 1-Wire – wynik za kilka sekund.');
    // The candidates carry the new thermometer once the scan ran (the bus state names it earlier, owCheckCandidates).
    setTimeout(() => {
      api('/api/plugins/onewire/sensors').then(r => {
        oneWireView.sensors = r;
        renderOneWire();
      }).catch(() => {});
    }, OW_SCAN_READ_MS);
  } catch (e) {
    toast('Skan 1-Wire: ' + (e.message || 'błąd'), 'err');
  } finally {
    renderOneWire();
  }
}

// Controls of the section: the scan button, the correction switch and the link that stays in „Ustawienia” (D8).
onPageStart(() => {
  const scan = $('#ow-scan');
  if (scan) scan.addEventListener('click', scanOneWire);
  const sw = $('#ow-cal-switch');
  if (sw) {
    sw.addEventListener('change', () => {
      owCal.switchOn = sw.checked;
      onOwCalEdit();
      renderOneWire();
    });
  }
});

// --------------------------------------------------------------- thermometer correction

// Per-sensor correction y = a·x + b (operator 2026-10-19; GET/PUT /api/plugins/onewire/calibration): columns of the
// thermometer table while the setting ow_calibration is on.  `edit` holds the table entries the operator keeps; a
// thermometer the bus sees without an entry shows a 1, b 0, off and joins the table once edited.  Saved with the tab's
// save bar (plugins.js); the firmware validates everything again.
var owCal = {
  cfg: null,    // last GET reply
  saved: null,  // entries as saved: [{ id, a, b, enabled }]
  edit: null,   // entries being edited
  dirty: false,
  switchOn: false, // the setting ow_calibration in the edit
  retry: false, // a read is planned because the plugin had not taken a change yet
};

// Normalised ROM text (lower case, no spaces).
function owCalId(text) {
  return String(text || '').trim().toLowerCase();
}

// Copy of a list of entries.
function owCalCopy(list) {
  return (list || []).map(e => ({ id: owCalId(e.id), a: Number(e.a), b: Number(e.b), enabled: !!e.enabled }));
}

// True while the entries differ from the saved ones.
function owCalTableDirty() {
  return !!owCal.edit && JSON.stringify(owCal.edit) !== JSON.stringify(owCal.saved);
}

// True while the switch differs from the setting as read.
function owCalSwitchDirty() {
  return !!owCal.cfg && owCal.switchOn !== !!owCal.cfg.enabled;
}

// True while the correction has unsaved edits.
function owCalDirty() {
  return owCalTableDirty() || owCalSwitchDirty();
}

// Recomputes the dirty flag after an edit and refreshes the tab's save bar.
function onOwCalEdit() {
  owCal.dirty = owCalDirty();
  if (typeof refreshPlugSaveBar === 'function') refreshPlugSaveBar();
}

// Thermometers of the last sensor state (other devices are never corrected).
function owCalSensors() {
  return ((oneWireView.state && oneWireView.state.sensors) || []).filter(s => s.family !== 'other');
}

// Entry of `id` in the edit list, or null.
function owCalEntry(id) {
  return (owCal.edit || []).find(e => e.id === id) || null;
}

// Entry of `id`, added to the edit list (a 1, b 0, off) when the row was an extra one.
function owCalTake(id) {
  let e = owCalEntry(id);
  if (!e) {
    e = { id, a: 1, b: 0, enabled: false };
    owCal.edit.push(e);
  }
  return e;
}

// Range [lo, hi] of coefficient `name` from the API (a_min..b_max: the firmware ranges, lib onewire_model
// sensor_calibration.h).
function owCalRange(name) {
  const c = owCal.cfg || {};
  return name === 'a' ? [c.a_min, c.a_max] : [c.b_min, c.b_max];
}

// A range bound in Polish number format (decimal comma).
function owCalNum(v) {
  return String(v).replace('.', ',');
}

// Error text of a coefficient (the firmware ranges of owCalRange), or ''.
function owCalCheck(name, value) {
  const [lo, hi] = owCalRange(name);
  if (!Number.isFinite(value) || value < lo || value > hi) {
    return name === 'a' ? `a musi być liczbą od ${owCalNum(lo)} do ${owCalNum(hi)}`
      : `b musi być liczbą od ${owCalNum(lo)} do ${owCalNum(hi)} °C`;
  }
  return '';
}

// Number input of coefficient `name` of row `id` (item index `i` names the API field of a save error).
function owCalInput(id, name, value, i) {
  const [lo, hi] = owCalRange(name);
  const input = h('input', { type: 'number', inputmode: 'decimal', step: 'any', class: 'mono',
    min: lo, max: hi, value: String(value),
    'aria-label': (name === 'a' ? 'Współczynnik a czujnika ' : 'Przesunięcie b czujnika ') + id,
    'data-field': i >= 0 ? `items[${i}].${name}` : undefined });
  input.addEventListener('input', () => {
    const v = Number(input.value.replace(',', '.'));
    const err = owCalCheck(name, v);
    input.setAttribute('aria-invalid', err ? 'true' : 'false');
    input.title = err;
    // An invalid value is kept too, so the save stops at this field instead of keeping the old value unseen.
    owCalTake(id)[name] = v;
    onOwCalEdit();
  });
  return input;
}

// Ids of the lines of the correction: the entries in their order, then the thermometers of the bus without an entry.
function owCalRowIds() {
  const ids = (owCal.edit || []).map(e => e.id);
  owCalSensors().forEach(s => { if (!ids.includes(s.rom)) ids.push(s.rom); });
  return ids;
}

// State line of the correction: off / no memory / file state / counts.
function owCalLine() {
  const c = owCal.cfg || {};
  if (c.no_memory) return 'Brak pamięci na tablicę korekty – odczyty idą bez zmian.';
  if (c.file === 'invalid') return 'Plik korekty jest błędny – odczyty idą bez zmian do zapisu nowej tablicy.';
  if (c.file === 'read_error' || c.file === 'no_files') {
    return 'Nie udało się odczytać pliku korekty – odczyty idą bez zmian.';
  }
  return `Korekta włączona dla ${c.applied || 0} z ${c.count || 0} czujników w tablicy (najwyżej ${c.max || 0}).`;
}

// Draws the state line under the table while the correction is on.
function renderOwCal() {
  const sec = $('#ow-cal');
  if (!sec) return;
  const on = !!owCal.cfg && owCal.switchOn;
  sec.hidden = !on;
  if (!on) return;
  const line = $('#ow-cal-line');
  line.textContent = owCalLine();
  line.classList.toggle('warn', !!(owCal.cfg.no_memory || ['invalid', 'read_error', 'no_files']
    .includes(owCal.cfg.file)));
}

// Loads the correction (unless there are unsaved edits); an older firmware without the route hides the section.
async function loadOwCal(force) {
  if (!$('#ow-cal') || (owCal.dirty && !force)) return;
  try {
    owCal.cfg = await api('/api/plugins/onewire/calibration');
    owCal.saved = owCalCopy(owCal.cfg.items);
    owCal.edit = owCalCopy(owCal.cfg.items);
    owCal.switchOn = !!owCal.cfg.enabled;
    owCal.dirty = false;
    // Right after a save or a switch change the plugin may not have read the file yet: one more read shortly.
    if (owCal.cfg.pending && !owCal.retry) {
      owCal.retry = true;
      setTimeout(() => { owCal.retry = false; loadOwCal(false); }, 600);
    }
  } catch (e) {
    // A failed re-read keeps the last good configuration, so „Anuluj” and the switch still have it.
    if (e.status === 404) owCal.cfg = null;
    if (e.status !== 404) setPlugMsg('Nie udało się wczytać korekty termometrów: ' + (e.message || 'błąd'));
  }
  if (oneWireView.cfg) renderOneWire();
}

// Drops the unsaved edits.
function discardOwCal() {
  // Without the saved entries or the configuration (a failed read) there is nothing to redraw: only clean up.
  if (!owCal.saved || !owCal.cfg) { owCal.dirty = false; return; }
  owCal.edit = owCalCopy(owCal.saved);
  owCal.switchOn = !!owCal.cfg.enabled;
  owCal.dirty = false;
  renderOneWireLines(true);
  renderOwCal();
}

// Saves the switch (POST /api/config takes a partial body, docs/api.md; „Ustawienia” reads it again) and the
// entries,
// each when changed (savePlugins of plugins.js).  Throws the API error.
async function saveOwCal() {
  if (owCalSwitchDirty()) {
    await api('/api/config', { method: 'POST', body: { ow_calibration: owCal.switchOn } });
    if (typeof loadConfig === 'function' && configLoaded) loadConfig(true);
  }
  if (!owCalTableDirty()) return false;
  owCal.edit.forEach((e, i) => {
    for (const name of ['a', 'b']) {
      const err = owCalCheck(name, e[name]);
      if (err) throw new ApiError(400, err, `items[${i}].${name}`);
    }
  });
  await api('/api/plugins/onewire/calibration', { method: 'PUT', body: { items: owCal.edit } });
  owCal.dirty = false;
  return true;
}
