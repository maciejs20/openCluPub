// Modbus channel pane of „Źródła” (docs/api.md "Modbus plugin"): the channel table, saved with the tab's save
// bar
// (PUT /api/plugins/config?id=modbus), and the channel state of /api/plugins/state.  Uses the helpers of mqtt.js.
'use strict';

// Saved channels, the operator's edits and the last state.
var mbView = { cfg: null, edit: null, saved: null, dirty: false, state: null, fetching: false };

// Register types, data types and byte orders with their Polish names (docs/api.md channel fields).
var MB_REG = [['coil', 'cewka (FC1/5/15)'], ['discrete', 'wejście dyskretne (FC2)'],
  ['holding', 'rejestr pamiętający (FC3/6/16)'], ['input', 'rejestr wejściowy (FC4)']];
var MB_DATA = [['unsigned', 'bez znaku'], ['signed', 'ze znakiem'], ['float', 'zmiennoprzecinkowy']];
var MB_ENDIAN = [['be_be', 'słowa BE, bajty BE'], ['be_le', 'słowa BE, bajty LE'], ['le_be', 'słowa LE, bajty BE'],
  ['le_le', 'słowa LE, bajty LE']];
// Modbus exception codes (state last_exception) and the other channel errors (state last_error).
var MB_EXC = { 1: 'niedozwolona funkcja', 2: 'zły rejestr', 3: 'zła wartość', 4: 'awaria urządzenia',
  5: 'potwierdzenie', 6: 'urządzenie zajęte', 7: 'odmowa', 8: 'błąd parzystości pamięci',
  10: 'brama: brak ścieżki', 11: 'brama: urządzenie nie odpowiada' };
var MB_ERR = { timeout: 'brak odpowiedzi', crc: 'błąd CRC', frame: 'błędna ramka', aborted: 'przerwane',
  queue_full: 'kolejka pełna', bus_off: 'magistrala wyłączona', out_of_range: 'wartość poza zakresem' };

// Copy of a channel list with every field (edits never touch the saved one).
function mbCopy(list) {
  return (list || []).map(c => Object.assign({ id: '', name: '', bus: 'rs485-1', dev: 1, reg_type: 'holding', reg: 0,
    data: 'unsigned', width: 16, endian: 'le_be', bit_width: 0, bit_pos: 0, divisor: '1', period_ms: 1000,
    paused: false }, c));
}

// Body of PUT /api/plugins/config?id=modbus: every field; a new channel without an id (the firmware makes one).
function mbBody(list) {
  return { channels: list.map(c => (c.id ? c : Object.assign({}, c, { id: undefined }))) };
}

// True while the channel list differs from the saved one.
function mbDirty() {
  return !!mbView.edit && JSON.stringify(mbView.edit) !== JSON.stringify(mbView.saved);
}

// Recomputes the dirty flag after an edit and refreshes the tab's save bar.
function onMbEdit() {
  mbView.dirty = mbDirty();
  refreshPlugSaveBar();
}

// State of saved channel `id` from the last /api/plugins/state, or null.
function mbState(id) {
  return (id && ((mbView.state && mbView.state.channels) || []).find(c => c.id === id)) || null;
}

// Error text of a channel state: „wyjątek 2: zły rejestr”, „brak odpowiedzi”, '' without an error.
function mbErrText(st) {
  if (!st.last_error || st.last_error === 'none') return '';
  if (st.last_error === 'exception') return `wyjątek ${st.last_exception}: ${MB_EXC[st.last_exception] || '?'}`;
  return MB_ERR[st.last_error] || st.last_error;
}

// "Ostatnia wartość" pill: „21,4 · 3 s temu”, the error (warn), „wstrzymany”, „po zapisie” (new).
function mbLast(c) {
  if (c.paused) return { level: 'off', text: 'wstrzymany' };
  if (!c.id) return { level: 'off', text: 'po zapisie' };
  const st = mbState(c.id);
  if (!st) return { level: 'off', text: '—' };
  const err = mbErrText(st);
  if (!st.has_value) return err ? { level: 'warn', text: err } : { level: 'off', text: '—' };
  const text = String(st.value).replace('.', ',') + ' · ' + mqttAge(st.age_s || 0);
  return err ? { level: 'warn', text: text + ' · ' + err } : { level: 'ok', text };
}

// "Podpięcie" pill: port and module (ok), „zły typ: …” (fault) when the port does not fit, or „nie”.
function mbLinked(c) {
  const st = mbState(c.id);
  if (!st || !st.linked) return { level: 'off', text: 'nie' };
  if (st.issue && st.issue !== 'none') return { level: 'err', text: 'zły typ: ' + mqttPortText(st) };
  return { level: 'ok', text: mqttPortText(st) };
}

// The link pill of a channel: the pending port while the binding is not saved, else mbLinked().
function mbLinkPill(c) {
  const pending = c.id ? plugPendingText('modbus/' + c.id) : '';
  return mqttPill(pending ? { level: 'warn', text: pending } : mbLinked(c));
}

// „Podłącz…” or „Zmień” of a saved channel (plugins.js; a new channel gets its id with the save).
function mbBindAction(c) {
  if (!c.id || !mbState(c.id)) return null;
  return channelBindAction('modbus/' + c.id, 'mb_' + c.reg_type, c.name || c.id);
}

// Select with `opts` [[value, text]] bound to field `f` of channel `c`; `num` stores a number.
function mbSelect(c, f, label, opts, num) {
  const s = h('select', { 'aria-label': label, 'data-field': f },
    opts.map(([v, t]) => h('option', { value: v, text: t, selected: String(c[f]) === String(v) })));
  s.addEventListener('change', () => { c[f] = num ? Number(s.value) : s.value; onMbEdit(); });
  return s;
}

// Number input bound to field `f` of channel `c` (an empty field keeps 0; the firmware checks the range).
function mbNum(c, f, label, min, max) {
  const i = h('input', { type: 'number', inputmode: 'numeric', min, max, value: c[f],
    'aria-label': label, autocomplete: 'off' });
  i.addEventListener('input', () => { c[f] = Number(i.value) || 0; onMbEdit(); });
  return i;
}

// Folded format of a channel (data type, width, byte order, divisor, bit field); its summary names the format.
function mbFormat(c, key) {
  const div = mqttInput(key + '-div', 'Dzielnik', c.divisor, { maxlength: 16, inputmode: 'decimal' },
    v => { c.divisor = v.trim(); onMbEdit(); });
  const sum = `Format: ${MB_DATA.find(d => d[0] === c.data)[1]}, ${c.width} b` +
    (c.divisor !== '1' ? ', ÷ ' + c.divisor : '') + (c.bit_width ? `, bity ${c.bit_pos}+${c.bit_width}` : '');
  const lab = (t, el) => h('label', { class: 'mb-f' }, h('span', { class: 'hint', text: t }), el);
  return h('details', { class: 'mq-c mb-fmt' }, h('summary', { 'data-no-lock': true, text: sum }),
    h('div', { class: 'mb-fmt-in' },
      lab('typ danych', mbSelect(c, 'data', 'Typ danych', MB_DATA)),
      lab('szerokość', mbSelect(c, 'width', 'Szerokość', [16, 32, 48, 64].map(w => [w, w + ' bity']), true)),
      lab('kolejność bajtów', mbSelect(c, 'endian', 'Kolejność bajtów', MB_ENDIAN)),
      lab('dzielnik', div),
      lab('pole bitowe: szerokość', mbNum(c, 'bit_width', 'Pole bitowe: szerokość', 0, 64)),
      lab('pozycja', mbNum(c, 'bit_pos', 'Pole bitowe: pozycja', 0, 63))));
}

// "Usuń": a channel a port names asks first; the binding is removed on save, before the channel file.
async function mbRemove(c) {
  const st = mbState(c.id);
  const label = c.name || c.id || 'nowy kanał';
  if (st && st.linked && !(await ask({ title: 'Usunąć kanał „' + label + '”?', ok: 'Usuń', danger: true,
    body: [`Kanał jest podpięty do portu ${mqttPortText(st)}. Zapis odepnie ten port i usunie kanał.`] }))) return;
  mbView.edit.splice(mbView.edit.indexOf(c), 1);
  // The draft binding of the removed channel goes with it, so the save never writes it back.
  if (c.id && plugView.edit) delete plugView.edit.bind['modbus/' + c.id];
  onMbEdit();
  renderModbus();
}

// One channel row: name, bus (only with several buses), device, register, period, value, link, actions, format.
function mbRow(c, i, buses) {
  const key = 'mb-' + i;
  const label = c.name || c.id || 'nowy kanał';
  const name = mqttInput(key + '-name', 'Nazwa kanału', c.name, { maxlength: (mbView.cfg.limits || {}).name || 32,
    placeholder: c.id || 'Nazwa kanału…', title: c.id ? 'Identyfikator: ' + c.id : null },
    v => { c.name = v; onMbEdit(); });
  const remove = h('button', { type: 'button', class: 'quiet mq-btn needs-auth', text: 'Usuń',
    'aria-label': 'Usuń kanał ' + label });
  remove.addEventListener('click', () => mbRemove(c));
  const verb = c.paused ? 'Wznów' : 'Wstrzymaj';
  const pause = h('button', { type: 'button', class: 'mq-btn needs-auth', 'aria-pressed': String(c.paused), text: verb,
    'aria-label': verb + ' kanał ' + label });
  pause.addEventListener('click', () => { c.paused = !c.paused; onMbEdit(); renderModbus(); });
  const period = mbNum(c, 'period_ms', 'Co ile (ms; 0 = wyjście tylko przy zmianie portu)', 0, 3600000);
  period.title = '0 = tylko przy zmianie portu (wyjścia)';
  return h('div', { class: 'mq-row mb-row' + (c.paused ? ' paused' : ''), 'data-field': `channels[${i}]`,
    tabindex: '-1' },
    h('div', { class: 'mq-c mq-name' }, name),
    buses.length > 1
      ? h('div', { class: 'mq-c' }, mbSelect(c, 'bus', 'Magistrala', buses.map(b => [b.id, b.name || b.id]))) : null,
    h('div', { class: 'mq-c' }, mbNum(c, 'dev', 'Urządzenie', 1, 247)),
    h('div', { class: 'mq-c mb-reg' }, mbSelect(c, 'reg_type', 'Rodzaj rejestru', MB_REG),
      mbNum(c, 'reg', 'Adres rejestru', 0, 65535)),
    h('div', { class: 'mq-c' }, h('div', { class: 'unit' }, period, h('span', { text: 'ms' }))),
    h('div', { class: 'mq-c mq-last', id: key + '-last' }, mqttPill(mbLast(c))),
    h('div', { class: 'mq-c mq-link-c' }, h('div', { class: 'mq-link', id: key + '-link' }, mbLinkPill(c)),
      h('span', { class: 'mq-bind', id: key + '-bind' }, mbBindAction(c))),
    h('div', { class: 'mq-c mq-act' }, remove, pause),
    mbFormat(c, key));
}

// Draws the table, the count and "Dodaj kanał" (disabled at the board limit, with the reason).
function renderModbus() {
  const root = $('#mb-rows');
  if (!mbView.edit || !root) return;
  const buses = (mbView.cfg.buses || []).filter(b => b.enabled);
  $('#mb-group').classList.toggle('mb-multi', buses.length > 1);
  root.replaceChildren(...mbView.edit.map((c, i) => mbRow(c, i, buses)));
  if (!mbView.edit.length) root.append(h('p', { class: 'hint mq-empty', text: 'Brak kanałów.' }));
  const max = (mbView.cfg.limits || {}).channels || 0; // = board.limits.modbus_channels.max
  const full = mbView.edit.length >= max;
  setText('mb-count', String(mbView.edit.length));
  $('#mb-add').disabled = full || !buses.length;
  const why = full ? `Limit tej płytki: ${max} kanałów` : (buses.length ? ''
    : 'Brak włączonej magistrali RS485 – dodaj ją na stronie „Płytka”.');
  $('#mb-limit').textContent = why;
  // A disabled quiet button carries its reason as a tooltip too (the 1-Wire „Skanuj magistrale” pattern).
  $('#mb-add').title = why;
  $('#mb-limit').hidden = !why;
}

// Refreshes only the state cells from a new /api/plugins/state (focus and open formats stay).
function updateModbusState(state) {
  mbView.state = state || null;
  (mbView.edit || []).forEach((c, i) => {
    const last = document.getElementById('mb-' + i + '-last');
    if (last) last.replaceChildren(mqttPill(mbLast(c)));
    const link = document.getElementById('mb-' + i + '-link');
    if (link) link.replaceChildren(mbLinkPill(c));
    const bind = document.getElementById('mb-' + i + '-bind');
    // Replaced only when its text changes, so a focused action keeps its focus.
    const act = mbBindAction(c);
    if (bind && (bind.textContent !== (act ? act.textContent : ''))) bind.replaceChildren(...(act ? [act] : []));
  });
}

// Loads the saved channels (unless there are unsaved edits) and draws the pane; a board without the plugin answers
// 404 (the pane stays hidden by its data-feature).
async function loadModbus(force) {
  if (!$('#mb-view') || (mbView.dirty && !force)) return;
  try {
    mbView.cfg = await api('/api/plugins/config?id=modbus');
    mbView.edit = mbCopy(mbView.cfg.channels);
    mbView.saved = mbCopy(mbView.cfg.channels);
    mbView.dirty = false;
    renderModbus();
  } catch (e) {
    if (e.status !== 404) setPlugMsg('Nie udało się wczytać kanałów Modbus: ' + (e.message || 'błąd'));
  }
}

// Drops the unsaved channel edits.
function discardModbus() {
  // Without the saved channels or the configuration (a failed read) there is nothing to redraw: only clean up.
  if (!mbView.saved || !mbView.cfg) { mbView.dirty = false; return; }
  mbView.edit = mbCopy(mbView.saved);
  mbView.dirty = false;
  renderModbus();
}

// Saves the channels when they changed (savePlugins of plugins.js); the bindings of deleted channels go first, as in
// saveMqtt.  Throws the API error.
async function saveModbus() {
  if (!mbDirty()) return false;
  const kept = mbView.edit.map(c => c.id).filter(Boolean);
  await unbindRemoved('modbus/', mbView.saved.map(c => c.id).filter(id => !kept.includes(id)));
  await api('/api/plugins/config?id=modbus', { method: 'PUT', body: mbBody(mbView.edit) });
  mbView.dirty = false;
  return true;
}

// Names of the bound, running input channels without a value (the dashboard item names them), from the loaded state.
// Before the „Źródła” tab was opened the channels and their state are read once in the background; the next
// status
// refresh shows the names.
function modbusNoDataNames() {
  if (!mbView.state && !mbView.fetching) {
    mbView.fetching = true;
    Promise.all([api('/api/plugins/config?id=modbus'), api('/api/plugins/state')]).then(([cfg, st]) => {
      if (!mbView.saved) mbView.saved = mbCopy(cfg.channels);
      mbView.state = st.modbus || null;
    }).catch(() => { mbView.fetching = false; });
  }
  return ((mbView.state && mbView.state.channels) || [])
    .filter(s => s.bound && !s.output && !s.paused && !s.has_value).map(s => {
      const c = (mbView.saved || []).find(x => x.id === s.id);
      return (c && c.name) || s.id;
    });
}

// "Dodaj kanał": a new holding register channel on the first enabled bus, its name focused.
onPageStart(() => {
  const add = $('#mb-add');
  if (!add) return;
  add.addEventListener('click', () => {
    if (!mbView.edit) return;
    const bus = (mbView.cfg.buses || []).find(b => b.enabled);
    mbView.edit.push(mbCopy([{ bus: bus ? bus.id : 'rs485-1' }])[0]);
    onMbEdit();
    renderModbus();
    const el = document.getElementById('mb-' + (mbView.edit.length - 1) + '-name');
    if (el) el.focus();
  });
});
