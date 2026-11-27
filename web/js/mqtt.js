// MQTT plugin on the page (docs/clu-plugins.md 12): the two channel tables of the „Źródła” tab (inputs and
// outputs, edited in place and saved with the tab's save bar through PUT /api/plugins/config?id=mqtt), the
// channel state from /api/plugins/state ("mqtt": last value, pause, the port that names the channel, the last
// message with its field paths), the field picker (12.9: the last message as a clickable JSON tree, a pasted
// example parsed here, the listen session of POST /api/plugins/mqtt/listen), and the dashboard parts from
// /api/status ("mqtt"): attention items, state chips, the header pill with the message rate and the live state
// line of the MQTT settings group.  The firmware checks everything again and generates the id of a new channel.
'use strict';

// Saved channels, the operator's edits and the last state of the channels.
var mqttView = {
  cfg: null,    // GET /api/plugins/config?id=mqtt
  edit: null,   // channels being edited: [{ id, name, dir, type, topic, field, paused }]
                // (id '' = a new channel: the firmware makes it from the name)
  saved: null,  // the same shape from the saved data
  dirty: false,
  state: null,  // "mqtt" of /api/plugins/state
  open: new Set(),    // indexes of the input rows whose last message is unfolded (kept across redraws)
  pending: null,      // { id, field } chosen on the dashboard, applied once the channels are loaded
  pick: null,         // channel the picker dialog edits, or null while closed
  listening: false,   // this page started the listen session (stopped when the dialog closes)
};

// Polish texts of the client errors (docs/api.md mqtt.last_error).
var MQTT_ERRORS = {
  transport: 'połączenie z brokerem przerwane (błąd sieci)',
  dns: 'nie znaleziono nazwy brokera – sprawdź adres',
  port_refused: 'broker odmówił połączenia na tym porcie – sprawdź port',
  no_answer: 'brak odpowiedzi brokera – sprawdź adres i sieć',
  tls: 'błąd TLS – certyfikat brokera nie przeszedł sprawdzenia',
  refused: 'broker odrzucił połączenie',
  auth: 'broker odrzucił użytkownika lub hasło',
  subscribe: 'broker odrzucił subskrypcję tematu',
  config: 'klient MQTT nie wystartował z tymi ustawieniami',
  ca_missing: 'brak certyfikatu CA dla adresu mqtts:// – zapisz adres mqtt:// w „Ustawienia” › „MQTT”',
  no_memory: 'brak pamięci na klienta MQTT',
  tls_unsupported: 'ta płytka nie obsługuje mqtts:// – użyj mqtt://',
  low_memory: 'za mało wolnej pamięci RAM – MQTT nie wystartował (ponowna próba co 5 s)',
};

// Polish texts of a rejected payload (docs/api.md mqtt.last_decode_error, channels[].last_error).
var MQTT_DECODE = {
  empty: 'pusta wiadomość',
  too_long: 'wiadomość lub temat za długi',
  not_json: 'to nie jest obiekt JSON',
  field_missing: 'brak pola JSON',
  not_binary: 'nie 0/1 ani false/true',
  not_number: 'nie liczba',
  out_of_range: 'liczba poza zakresem portu',
  // "2" is the firmware queue depth cfg::kMqttGestureQueue (docs/api.md, MQTT values).
  gesture_busy: 'za dużo gestów naraz (czekają najwyżej 2)',
};

// Payloads of a binary input (firmware cfg::kMqttGesture*: hold 1–600 s).
var MQTT_GESTURE_HINT = 'Wartości: 0/1 (stan) albo gest: click, short, long, hold:<sekundy 1–600>.';

// Polish texts of a channel file load state that lost the file (no channels work).
var MQTT_CONFIG_FAIL = {
  invalid: 'plik kanałów MQTT jest błędny',
  other_board: 'plik kanałów MQTT pochodzi z innej płytki',
  read_error: 'nie udało się odczytać pliku kanałów MQTT',
  no_files: 'pamięć plików niedostępna',
};

// --------------------------------------------------------------- dashboard

// Message rate received ↓ and sent ↑: per second while one side has at least one a second, otherwise per minute,
// so slow traffic (a mirror change every few seconds) does not read as 0 (live test M05).
function mqttRate(m) {
  if ((m.rx_per_s || 0) >= 1 || (m.tx_per_s || 0) >= 1) return `↓${m.rx_per_s} ↑${m.tx_per_s}/s`;
  return `↓${m.rx_per_min || 0} ↑${m.tx_per_min || 0}/min`;
}

// Text of the client error, or ''.
function mqttErrorText(m) {
  return m.last_error && m.last_error !== 'none' ? MQTT_ERRORS[m.last_error] || m.last_error : '';
}

// Header pill: the message rate; hidden while MQTT is off.  Also refreshes the live state line of the settings group
// (both follow every status).
function renderMqttPill(m) {
  renderMqttSettingsState(m);
  if (!m || !m.enabled) {
    setPill('pill-mqtt', 'off', '');
    return;
  }
  const text = m.connected ? 'MQTT ' + mqttRate(m) : 'MQTT: brak połączenia';
  setPill('pill-mqtt', m.level === 'ok' ? 'ok' : (m.level === 'err' ? 'err' : 'warn'), text);
}

// Live state line under the MQTT settings legend (live test M08): connected, connecting or the last error; hidden
// while MQTT is off.
function renderMqttSettingsState(m) {
  const line = document.getElementById('mqtt-set-state');
  if (!line) return;
  line.hidden = !m || !m.enabled;
  if (line.hidden) return;
  const err = mqttErrorText(m);
  let level = 'ok';
  let text = 'Połączono z brokerem' + (m.tls ? ' (TLS)' : '') + ` · ${m.connects || 0} ` +
    plural(m.connects || 0, 'połączenie', 'połączenia', 'połączeń') + ' od startu';
  if (!m.settings_valid) {
    level = 'err';
    text = err ? 'Nie można się połączyć: ' + err : 'Ustawienia brokera są niepełne';
  } else if (!m.connected) {
    level = err ? 'err' : 'warn';
    text = err ? 'Brak połączenia: ' + err : 'Łączenie z brokerem…';
  }
  const key = level + text;
  if (line.dataset.key === key) return;
  line.dataset.key = key;
  line.replaceChildren(h('span', { class: 'led ' + level, 'aria-hidden': 'true' }), text);
}

// State chips of the „Źródła” section of the overview (the irregularities are attention items).
function mqttChips(m) {
  if (!m || m.enabled === undefined) return [];
  if (!m.enabled) return [stateChip('off', 'MQTT', 'wyłączone')];
  const err = mqttErrorText(m);
  const n = m.connects || 0;
  // Without a connection "no data" is a consequence, not a second problem (live test M14).
  const noData = !m.no_data ? ''
    : (m.connected ? ', bez danych: ' + m.no_data : ', bez danych (brak połączenia z brokerem)');
  return [
    stateChip(m.connected ? 'ok' : 'bad', 'MQTT', m.connected ? 'połączono' + (m.tls ? ' (TLS)' : '')
      : (err || 'brak połączenia')),
    stateChip(m.flapping ? 'warn' : 'ok', 'Połączenia', `${n} od startu` + (m.flapping ? ', broker rozłącza' : '')),
    stateChip('ok', 'Wiadomości', mqttRate(m) + ` · razem ↓${m.rx_total || 0} ↑${m.tx_total || 0}`),
    stateChip(m.no_data && m.connected ? 'warn' : 'ok', 'Kanały MQTT', (m.channels || 0) + noData),
    ...mqttPublishChips(m),
  ];
}

// Chips of the port mirror and the kc868 temperatures (only while switched on): „lustro: N portów”,
// „temperatury: N czujników co 60 s”.
function mqttPublishChips(m) {
  const out = [];
  if (m.mirror_no_memory) out.push(stateChip('bad', 'Lustro', 'brak pamięci'));
  else if (m.mirror_ports) {
    out.push(stateChip('ok', 'Lustro', `${m.mirror_ports} ${plural(m.mirror_ports, 'port', 'porty', 'portów')}`));
  }
  if (m.temps_period_s) {
    const n = m.temps_sensors || 0;
    // No sensor on a 1-Wire bus publishes nothing: not green (live test M07).
    out.push(n ? stateChip('ok', 'Temperatury',
      `${n} ${plural(n, 'czujnik', 'czujniki', 'czujników')} co ${m.temps_period_s.toLocaleString('pl-PL')} s`)
      : stateChip('warn', 'Temperatury', 'brak czujników z magistrali 1-Wire – nic nie jest publikowane'));
  }
  return out;
}

// Actions of the MQTT fault items.
function mqttFixAction() {
  return { label: 'Ustawienia MQTT', run: () => gotoSettings('g-mqtt', 'mqtt_url') };
}
function mqttSourcesAction() {
  return { label: 'Źródła', run: () => selectTab('plugins') };
}

// Explanation of mqtt.fieldMissing: the firmware's text naming the fields of the last message of the channel the
// source names (field_missing of /api/status), each field a choice that sets it on the channel.
function mqttFieldDetail(f, s) {
  const e = ((s.mqtt || {}).field_missing || []).find(x => faultSource(x.name || x.id) === f.source);
  if (!e) return { action: mqttSourcesAction() };
  return { text: e.field_hint || `W ostatniej wiadomości nie ma pola „${e.field}”.`,
    choices: (e.fields || []).map(path => ({ label: path, title: `Ustaw klucz JSON „${path}”`,
      run: () => mqttUseField(e.id, path) })),
    action: mqttSourcesAction() };
}

// Explanations of the MQTT faults (fault model part 2, 1.22.0): the texts and counts of the former page items, the
// title comes from the catalogue.  Only with status.js loaded before (the overview).
const MQTT_FAULT_DETAIL = {
  'mqtt.settingsInvalid': (f, s) => {
    const m = s.mqtt || {};
    return { text: m.last_error === 'ca_missing' || m.last_error === 'tls_unsupported'
      ? MQTT_ERRORS[m.last_error] + '.' : 'Ustawienia brokera są niepełne.', action: mqttFixAction() };
  },
  'mqtt.noBroker': (f, s) => {
    const err = mqttErrorText(s.mqtt || {});
    return { text: (err ? 'Ostatni błąd: ' + err + '. ' : '') + 'openClu ponawia połączenie co kilka sekund.',
      action: mqttFixAction() };
  },
  'mqtt.flapping': (f, s) => ({
    text: `Połączeń od startu: ${(s.mqtt || {}).connects}. Sprawdź, czy identyfikator klienta nie jest `
      + 'używany drugi raz (inny openClu albo inne urządzenie z tym samym identyfikatorem).',
    action: { label: 'Identyfikator klienta', run: () => gotoSettings('g-mqtt', 'mqtt_client_id') } }),
  'mqtt.mirrorNoMemory': () => ({
    text: 'Zabrakło pamięci na stan portów lustra – porty nie są publikowane.', action: mqttFixAction() }),
  'mqtt.tlsInsecure': () => ({
    text: 'Połączenie jest szyfrowane, ale openClu nie wie, czy rozmawia z właściwym brokerem.',
    action: mqttFixAction() }),
  'mqtt.channelsConfig': (f, s) => ({ text: (MQTT_CONFIG_FAIL[(s.mqtt || {}).config] || '') + '.',
    action: mqttSourcesAction() }),
  'mqtt.channelsNoData': (f, s) => {
    const n = (s.mqtt || {}).no_data;
    return { text: `${n} ${plural(n, 'kanał wejściowy', 'kanały wejściowe', 'kanałów wejściowych')} `
      + 'bez wiadomości (jeszcze nie przyszła albo minął czas braku danych). Wstrzymane kanały się nie liczą.',
      action: mqttSourcesAction() };
  },
  'mqtt.fieldMissing': mqttFieldDetail,
  'mqtt.decodeErrors': (f, s) => {
    const m = s.mqtt || {};
    return { text: `${m.decode_errors} od startu, ostatnio ${mqttAge(m.last_decode_error_age_s || 0)}: ` +
      `${MQTT_DECODE[m.last_decode_error] || m.last_decode_error}. Port modułu się nie zmienił.`,
      action: mqttSourcesAction() };
  },
  'mqtt.messagesLost': (f, s) => {
    const m = s.mqtt || {};
    return { text: `Niewysłane: ${m.publish_failed || 0}, nieodebrane (pełna kolejka): ${m.events_dropped || 0}. ` +
      'Zwykle to zerwane połączenie z brokerem albo za dużo zmian naraz – sprawdź sieć i broker; przy wielu ' +
      'modułach wyłącz lustro wejść.', action: mqttFixAction() };
  },
  'mqtt.bindingInvalid': (f, s) => {
    const n = (s.mqtt || {}).binding_issues;
    return { text: `${n} ${plural(n, 'port wskazuje', 'porty wskazują', 'portów wskazuje')} kanał MQTT, `
      + 'którego nie ma, który jest wyłączony albo ma zły kierunek.',
      action: { label: 'Moduły', run: () => selectTab('modules') } };
  },
  'mqtt.pluginNoMemory': () => ({
    text: 'Zabrakło pamięci na stan wtyczki MQTT – MQTT jest wyłączone. Uruchom openClu ponownie.',
    action: mqttFixAction() }),
};
if (typeof FAULT_DETAIL === 'object') Object.assign(FAULT_DETAIL, MQTT_FAULT_DETAIL);

// Sets the JSON field of saved channel `id` from a dashboard choice: on the „Źródła” tab, as an unsaved edit
// (the
// save bar shows it); applied now when the channels are loaded, else after the load.
async function mqttUseField(id, field) {
  mqttView.pending = { id, field };
  selectTab('plugins');
  if (mqttView.edit) mqttApplyPending();
  else await loadMqtt(false);
}

// Applies the pending dashboard choice to the channel list and focuses its key field.
function mqttApplyPending() {
  const p = mqttView.pending;
  if (!p || !mqttView.edit) return;
  mqttView.pending = null;
  const i = mqttView.edit.findIndex(ch => ch.id === p.id);
  if (i < 0) return;
  mqttSetField(mqttView.edit[i], p.field);
  toast(`Klucz JSON ustawiony na „${p.field}” – zapisz zmiany.`);
}

// --------------------------------------------------------------- channel tables

// Types of each direction with their Polish names (docs/api.md, channel "type").
var MQTT_TYPES = {
  in: [['auto', 'auto'], ['binary', 'binarny'], ['temperature', 'temperatura'], ['light', 'światło'],
    ['analog', 'analogowy']],
  out: [['auto', 'auto'], ['binary', 'binarny'], ['number', 'liczba']],
};

// Copy of a channel list (so edits do not touch the saved one); missing fields get their defaults.
function mqttCopy(list) {
  return (list || []).map(ch => ({ id: ch.id || '', name: ch.name || '', dir: ch.dir === 'out' ? 'out' : 'in',
    type: ch.type || 'auto', topic: ch.topic || '', field: ch.field || '', paused: !!ch.paused }));
}

// Body of PUT /api/plugins/config?id=mqtt: the optional fields only when set (the file keeps the same short
// form); a new channel goes without an id.  No QoS, retain or "no data" time: one for every channel (D-41).
function mqttBody(list) {
  return { channels: list.map(ch => {
    const o = {};
    if (ch.id) o.id = ch.id;
    if (ch.name) o.name = ch.name;
    o.dir = ch.dir;
    if (ch.type !== 'auto') o.type = ch.type;
    o.topic = ch.topic;
    if (ch.dir === 'in' || ch.field) o.field = ch.field;
    if (ch.paused) o.paused = true;
    return o;
  }) };
}

// True while the channel list differs from the saved one.
function mqttDirty() {
  return !!mqttView.edit && JSON.stringify(mqttBody(mqttView.edit)) !== JSON.stringify(mqttBody(mqttView.saved));
}

// Recomputes the dirty flag after an edit and refreshes the shared save bar of the tab.
function onMqttEdit() {
  mqttView.dirty = mqttDirty();
  refreshPlugSaveBar();
}

// State of one saved channel from the last /api/plugins/state, or null (new channel or no state yet).
function mqttChannelState(id) {
  const list = (mqttView.state && mqttView.state.channels) || [];
  return id ? list.find(c => c.id === id) || null : null;
}

// Module of the module list (plugins.js plugView.devices) with serial number `sn`, or null.
function mqttModule(sn) {
  const mods = (typeof plugView !== 'undefined' && plugView.devices && plugView.devices.modules) || [];
  return mods.find(m => m.sn === sn) || null;
}

// The port and its module: "din1 · Salon", or "din1 · SN 100000004" without the module list.
function mqttPortText(st) {
  const mod = mqttModule(st.sn);
  return st.port + ' · ' + (mod ? (mod.name || mod.type) : 'SN ' + st.sn);
}

// Age as Polish text: "12 s temu", "3 min temu".
function mqttAge(s) {
  return s < 60 ? `${s} s temu` : fmtDuration(s).replace(/ \d+ s$/, '') + ' temu';
}

// Short texts of a rejected payload for the "ostatnia wartość" pill (the full text stays in its title).
var MQTT_DECODE_SHORT = {
  empty: 'pusta',
  too_long: 'za długa',
  not_json: 'nie JSON',
  field_missing: 'brak pola',
  not_binary: 'nie 0/1',
  not_number: 'nie liczba',
  out_of_range: 'poza zakresem',
  gesture_busy: 'za dużo gestów',
};

// Value text of the page: a number with a decimal comma and the port unit ("21,4 °C"), 0/1 as is.
function mqttValueText(st) {
  const text = String(st.value).replace('.', ',');
  return st.unit ? text + ' ' + st.unit : text;
}

// "Ostatnia wartość" of an input: { level, text } for a status pill – the value and its age (also for an
// unbound input, which is subscribed too), a short reason when messages were rejected ("błąd: poza zakresem",
// operator 2026-10-13), "wstrzymany", "brak danych", or "—" before the first state (a new channel: "po zapisie").
function mqttLastValue(ch) {
  if (ch.paused) return { level: 'off', text: 'wstrzymany' };
  if (!ch.id) return { level: 'off', text: 'po zapisie' };
  const st = mqttChannelState(ch.id);
  if (!st) return { level: 'off', text: '—' };
  const err = st.errors > 0 ? 'błąd: ' + (MQTT_DECODE_SHORT[st.last_error] || st.last_error) : '';
  if (!st.has_value) {
    if (err) return { level: 'err', text: err };
    return st.bound ? { level: 'warn', text: 'brak danych' } : { level: 'off', text: '—' };
  }
  const text = mqttValueText(st) + ' · ' + mqttAge(st.age_s || 0);
  return err ? { level: 'warn', text: text + ' · ' + err } : { level: 'ok', text: text };
}

// Detail of the last value for the title of its pill: rejected messages since the start.
function mqttLastValueTitle(ch) {
  const st = mqttChannelState(ch.id);
  if (!st || !(st.errors > 0)) return '';
  return `Odrzucone wiadomości: ${st.errors} (${MQTT_DECODE[st.last_error] || st.last_error})`;
}

// "Podpięcie" of a channel: { level, text } – the module and port that name it, with "zły typ" when the
// port does not fit the direction or the type (binding_issues), or "nie".
function mqttLinked(ch) {
  const st = mqttChannelState(ch.id);
  if (!st || !st.linked) return { level: 'off', text: 'nie' };
  if (st.issue && st.issue !== 'none') {
    return { level: 'err', text: (st.issue === 'kind_mismatch' ? 'zły typ: ' : 'błąd: ') + mqttPortText(st) };
  }
  return { level: 'ok', text: mqttPortText(st) };
}

// Status pill (LED dot and text) of a table cell; `extra` = more classes.  The title carries the full text,
// since a narrow cell cuts it with an ellipsis.
function mqttPill(state, extra, title) {
  return h('span', { class: 'badge mq-pill ' + (state.level === 'ok' ? '' : state.level) + (extra ? ' ' + extra : ''),
    text: state.text, title: title ? state.text + ' – ' + title : state.text });
}

// Note under a topic: over the byte limit (the firmware refuses it) or starting with '$' (reserved by
// brokers, e.g. $SYS).  Returns '' when there is nothing to say.
function mqttTopicNote(t) {
  const max = (mqttView.cfg.limits || {}).topic || 96;
  const bytes = new TextEncoder().encode(t).length;
  if (bytes > max) return `Temat za długi: ${bytes} z ${max} bajtów (znaki polskie zajmują po 2).`;
  if (t.startsWith('$')) {
    return 'Tematy zaczynające się od „$” są zastrzeżone przez brokera (np. $SYS) – zwykle nie da się '
      + 'na nie publikować.';
  }
  return '';
}

// JSON an output publishes under its key ("relay.state" -> {"relay":{"state":true}}), '' without a key.
function mqttJsonPreview(ch) {
  if (!ch.field) return '';
  const value = ch.type === 'number' ? '21.5' : 'true';
  return ch.field.split('.').reduceRight((inner, name) => `{"${name}":${inner}}`, value);
}

// Text input of a cell with a label for screen readers (the column caption is aria-hidden); `onInput`
// takes the new value.
function mqttInput(key, label, value, attrs, onInput) {
  const input = h('input', Object.assign({ id: key, value: value, autocomplete: 'off', spellcheck: 'false',
    autocapitalize: 'off', translate: 'no', 'aria-label': label }, attrs));
  input.addEventListener('input', () => onInput(input.value));
  return input;
}

// Content of the "Podpięcie" cell: the link pill (the pending port while the binding is not saved), and for a paused
// output a "wstrzymany" pill (an input shows its pause in "ostatnia wartość"), so the pause is visible also without
// the
// buttons (read-only view).
function mqttLinkCell(ch) {
  const pending = ch.id ? plugPendingText('mqtt/' + ch.id) : '';
  const pills = [mqttPill(pending ? { level: 'warn', text: pending } : mqttLinked(ch))];
  if (ch.dir === 'out' && ch.paused) pills.push(mqttPill({ level: 'off', text: 'wstrzymany' }));
  return pills;
}

// „Podłącz…” or „Zmień” of a saved channel (plugins.js; a new channel gets its id with the save).
function mqttBindAction(ch) {
  if (!ch.id || !mqttChannelState(ch.id)) return null;
  return channelBindAction('mqtt/' + ch.id, ch.dir === 'out' ? 'mqtt_out' : 'mqtt_in', ch.name || ch.id);
}

// "Usuń": a channel a port names asks first and names the port; the binding is removed on save, before
// the channel file (saveMqtt).
async function mqttRemove(ch) {
  const st = mqttChannelState(ch.id);
  const label = ch.name || ch.id || 'nowy kanał';
  if (st && st.linked) {
    const ok = await ask({ title: 'Usunąć kanał „' + label + '”?', ok: 'Usuń', danger: true, body: [
      `Kanał jest podpięty do portu ${mqttPortText(st)}. Zapis odepnie ten port i usunie kanał.`] });
    if (!ok) return;
  }
  mqttView.edit.splice(mqttView.edit.indexOf(ch), 1);
  // The draft binding of the removed channel goes with it, so the save never writes it back.
  if (ch.id && plugView.edit) delete plugView.edit.bind['mqtt/' + ch.id];
  mqttView.open.clear();
  onMqttEdit();
  renderMqtt();
}

// Accepted payloads of an input bound to a binary input (firmware field `gestures`, docs/api.md MQTT values), or null.
function mqttGestureHint(ch, key) {
  const st = ch.dir === 'in' ? mqttChannelState(ch.id) : null;
  if (!st || !st.gestures) return null;
  return h('p', { class: 'hint mq-note', id: key + '-gestures',
    text: MQTT_GESTURE_HINT });
}

// Adds or removes the gesture hint of input `ch` (row `index`) when the channel state brought or lost `gestures`;
// the hint sits under the key field and nothing else of the row is touched.
function mqttSyncGestureHint(ch, index) {
  const key = 'mqtt-' + index;
  const hint = document.getElementById(key + '-gestures');
  const fresh = mqttGestureHint(ch, key);
  if (hint && !fresh) hint.remove();
  if (!hint && fresh) {
    const field = document.getElementById(key + '-field');
    if (field && field.parentElement) field.parentElement.append(fresh);
  }
}

// Cells shared by both tables: name, topic (with its note and folded options), key, type.
function mqttCommonCells(ch, key) {
  const limits = mqttView.cfg.limits || {};
  const name = mqttInput(key + '-name', 'Nazwa kanału', ch.name, { maxlength: limits.name || 32,
    placeholder: ch.id || 'Nazwa kanału…', title: ch.id ? 'Identyfikator: ' + ch.id : null, name: key + '-name',
    'aria-required': ch.id ? null : 'true' }, v => {
    ch.name = v;
    onMqttEdit();
    // A shown error follows the typing, so it goes away with the first letter.
    if (name.hasAttribute('aria-invalid')) setFieldError(name, mqttNameMessage(ch));
  });
  // No maxlength and no trim: the limit is in bytes and spaces belong to an MQTT topic (docs/api.md).
  const note = h('p', { class: 'hint mq-note', id: key + '-topic-note', 'aria-live': 'polite',
    text: mqttTopicNote(ch.topic) });
  // The full topic is the tooltip: the table cell cuts a long one (F21).
  const topic = mqttInput(key + '-topic', 'Temat', ch.topic, { 'aria-describedby': key + '-topic-note',
    placeholder: 'domyślny …/' + (ch.dir === 'out' ? 'state' : 'set'), title: ch.topic || null }, v => {
    ch.topic = v;
    topic.title = v;
    note.textContent = mqttTopicNote(v);
    onMqttEdit();
  });
  const preview = h('p', { class: 'hint mq-note mono', id: key + '-json', text: mqttJsonPreview(ch),
    title: mqttJsonPreview(ch) || null });
  const field = mqttInput(key + '-field', ch.dir === 'out' ? 'Struktura JSON i klucz' : 'Klucz JSON', ch.field,
    { maxlength: limits.field || 32, placeholder: ch.dir === 'out' ? 'np. relay.state…' : 'np. temp…',
      'aria-describedby': key + '-json' }, v => {
      ch.field = v.trim();
      preview.textContent = mqttJsonPreview(ch);
      preview.title = preview.textContent;
      onMqttEdit();
    });
  const type = h('select', { id: key + '-type', 'aria-label': 'Typ' },
    MQTT_TYPES[ch.dir].map(([v, t]) => h('option', { value: v, text: t, selected: ch.type === v })));
  type.addEventListener('change', () => {
    ch.type = type.value;
    preview.textContent = mqttJsonPreview(ch);
    onMqttEdit();
  });
  return [
    h('div', { class: 'mq-c mq-name' }, name),
    h('div', { class: 'mq-c mq-topic' }, topic, note),
    h('div', { class: 'mq-c mq-field' }, field, ch.dir === 'out' ? preview : mqttGestureHint(ch, key)),
    h('div', { class: 'mq-c mq-type' }, type),
  ];
}

// One channel row: the cells of its table, then "Usuń" and the pause toggle.  `index` is the position
// in mqttView.edit (ids of the controls and the API error path channels[index]).
function mqttRow(ch, index) {
  const key = 'mqtt-' + index;
  const label = ch.name || ch.id || 'nowy kanał';
  const remove = h('button', { type: 'button', class: 'quiet mq-btn needs-auth', text: 'Usuń',
    'aria-label': 'Usuń kanał ' + label });
  remove.addEventListener('click', () => mqttRemove(ch));
  const verb = ch.paused ? 'Wznów' : 'Wstrzymaj';
  const pause = h('button', { type: 'button', class: 'mq-btn needs-auth', 'aria-pressed': String(ch.paused),
    text: verb, 'aria-label': verb + ' kanał ' + label });
  pause.addEventListener('click', () => { ch.paused = !ch.paused; onMqttEdit(); renderMqtt(); });
  const cells = mqttCommonCells(ch, key);
  if (ch.dir === 'in') {
    const last = mqttLastValue(ch);
    cells.push(h('div', { class: 'mq-c mq-last', id: key + '-last' }, mqttPill(last, '', mqttLastValueTitle(ch))));
  }
  cells.push(h('div', { class: 'mq-c mq-link-c' }, h('div', { class: 'mq-link', id: key + '-link' }, mqttLinkCell(ch)),
    h('span', { class: 'mq-bind', id: key + '-bind' }, mqttBindAction(ch))),
  h('div', { class: 'mq-c mq-act' }, remove, pause));
  if (ch.dir === 'in') cells.push(mqttHintCell(ch, key), mqttMsgCell(ch, index));
  return h('div', { class: 'mq-row mq-' + ch.dir + (ch.paused ? ' paused' : ''), 'data-field': `channels[${index}]`,
    tabindex: '-1' }, cells);
}

// Draws both tables, the counts and the add buttons (disabled at the channel limit).
function renderMqtt() {
  if (!mqttView.edit || !$('#mqtt-in-rows')) return;
  const limit = (mqttView.cfg.limits || {}).channels || 16;
  ['in', 'out'].forEach(dir => {
    const rows = mqttView.edit.map((ch, i) => (ch.dir === dir ? mqttRow(ch, i) : null)).filter(Boolean);
    const root = $('#mqtt-' + dir + '-rows');
    root.replaceChildren(...rows);
    if (!rows.length) {
      root.append(h('p', { class: 'hint mq-empty', text: dir === 'in' ? 'Brak wejść.' : 'Brak wyjść.' }));
    }
    setText('mqtt-' + dir + '-count', String(rows.length));
    const add = $('#mqtt-add-' + dir);
    add.disabled = mqttView.edit.length >= limit;
    add.title = add.disabled ? `Limit: ${limit} kanałów MQTT` : '';
  });
  renderMqttLine();
}

// State line of the pane: off, or the connection, the prefix and the channel count.
function renderMqttLine() {
  const limit = (mqttView.cfg.limits || {}).channels || 16;
  const m = (lastStatus && lastStatus.mqtt) || {};
  // MQTT off and no channel: one state line with its action instead of two empty tables (F20).
  const idle = !m.enabled && !mqttView.edit.length;
  for (const g of $$('#mqtt-view .mq-group')) g.hidden = idle;
  if (!m.enabled) {
    const line = $('#mqtt-state-line');
    // Redrawn on every status: replaced only when it changes, so a focused link keeps its focus.
    if (line.querySelector('a')) return;
    line.replaceChildren('MQTT jest wyłączone – ',
      h('a', { href: '#settings', text: 'włącz je w „Ustawienia” › „MQTT”' }), '.');
    return;
  }
  setText('mqtt-state-line', (m.connected ? 'Połączono z brokerem' : 'Brak połączenia z brokerem') +
    ' · prefiks ' + (mqttView.cfg.prefix || m.prefix || '–') + ` · kanały: ${mqttView.edit.length} z ${limit}`);
}

// Refreshes the state cells (last value, "Podpięcie") and the state line from a new /api/plugins/state;
// only those cells are replaced, so focus and open options stay.
function updateMqttState(state) {
  mqttView.state = state || null;
  (mqttView.edit || []).forEach((ch, i) => {
    const last = document.getElementById('mqtt-' + i + '-last');
    if (last) last.replaceChildren(mqttPill(mqttLastValue(ch), '', mqttLastValueTitle(ch)));
    const link = document.getElementById('mqtt-' + i + '-link');
    if (link) link.replaceChildren(...mqttLinkCell(ch));
    const bind = document.getElementById('mqtt-' + i + '-bind');
    // Replaced only when its text changes, so a focused action keeps its focus.
    const act = mqttBindAction(ch);
    if (bind && (bind.textContent !== (act ? act.textContent : ''))) bind.replaceChildren(...(act ? [act] : []));
    const hint = document.getElementById('mqtt-' + i + '-hint');
    // Replaced only when its text or choices changed, so a focused choice keeps its focus.
    const fresh = mqttHintCell(ch, 'mqtt-' + i);
    if (hint && hint.dataset.key !== fresh.dataset.key) hint.replaceWith(fresh);
    mqttSyncGestureHint(ch, i);
    mqttUpdateMsg(ch, i);
  });
  if (mqttView.edit) renderMqttLine();
  if (mqttView.pick) renderPickListen();
}

// Loads the saved channels (unless there are unsaved edits) and draws the pane; an older firmware
// without the plugin hides it.
async function loadMqtt(force) {
  const pane = $('#mqtt-view');
  if (!pane || (mqttView.dirty && !force)) return;
  try {
    const cfg = await api('/api/plugins/config?id=mqtt');
    // An edit made while the answer was on its way (a field chosen on the dashboard) is not overwritten.
    if (mqttView.dirty && !force) return;
    mqttView.cfg = cfg;
    mqttView.edit = mqttCopy(mqttView.cfg.channels);
    mqttView.saved = mqttCopy(mqttView.cfg.channels);
    mqttView.dirty = false;
    mqttView.open.clear();
    pane.hidden = false;
    renderMqtt();
    mqttApplyPending();
  } catch (e) {
    pane.hidden = e.status === 404;
    if (e.status !== 404) setPlugMsg('Nie udało się wczytać kanałów MQTT: ' + (e.message || 'błąd'));
  }
}

// Drops the unsaved channel edits.
function discardMqtt() {
  if (!mqttView.saved) return;
  mqttView.edit = mqttCopy(mqttView.saved);
  mqttView.dirty = false;
  mqttView.open.clear();
  renderMqtt();
}

// Removes from the module list the bindings "<prefix><id>" of the deleted channel ids `gone` (PUT
// /api/clu/devices with the rev read with the list; 409 when someone else saved it in between) and reads the
// list again for the next save.  Nothing to do when no port names a deleted channel.  Also used by modbus.js.
async function unbindRemoved(prefix, gone) {
  const named = t => t && t.startsWith(prefix) && gone.includes(t.slice(prefix.length));
  const mods = (plugView.devices && plugView.devices.modules) || [];
  if (!gone.length || !mods.some(m => Object.values(m.ports || {}).some(named))) return;
  const modules = mods.map(m => {
    const ports = {};
    Object.keys(m.ports || {}).forEach(p => { if (m.ports[p] && !named(m.ports[p])) ports[p] = m.ports[p]; });
    return connDeviceItem(m, ports);
  });
  await api('/api/clu/devices', { method: 'PUT', body: { schema: 1, rev: plugView.devices.rev, modules } });
  plugView.devices = await api('/api/clu/devices');
}

// Message for the name of channel `ch`, or '' when it is fine: a new channel (no id yet) needs a name, since the
// firmware makes the id from it; a saved one keeps its id, so its name may stay empty.
function mqttNameMessage(ch) {
  return !ch.id && !ch.name.trim() ? 'Wpisz nazwę kanału – z niej powstanie jego identyfikator.' : '';
}

// Checks the channel names before saving: shows each message under its field and focuses the first wrong one.
// Returns true when all are valid.
function mqttValidate() {
  let first = null;
  mqttView.edit.forEach((ch, i) => {
    const input = document.getElementById('mqtt-' + i + '-name');
    const text = mqttNameMessage(ch);
    if (input) setFieldError(input, text);
    if (text && !first) first = input;
  });
  if (first) first.focus();
  return !first;
}

// Saves the channels when they changed (called by savePlugins of plugins.js); throws the API error.  The
// bindings of deleted channels go first: there is no save across both files, and this order never
// leaves a port naming a channel that is gone.
async function saveMqtt() {
  if (!mqttDirty()) return false;
  const kept = mqttView.edit.map(ch => ch.id).filter(Boolean);
  await unbindRemoved('mqtt/', mqttView.saved.map(ch => ch.id).filter(id => !kept.includes(id)));
  await api('/api/plugins/config?id=mqtt', { method: 'PUT', body: mqttBody(mqttView.edit) });
  mqttView.dirty = false;
  return true;
}

// --------------------------------------------------------------- field picker (docs/clu-plugins.md 12.9)

// Sets the JSON field (and, from a listen session, the topic) of channel `ch` as an unsaved edit, redraws the tables
// and focuses the key field so the change is seen.
function mqttSetField(ch, field, topic) {
  if (topic !== undefined) ch.topic = topic;
  ch.field = field;
  onMqttEdit();
  renderMqtt();
  const i = mqttView.edit.indexOf(ch);
  const el = document.getElementById('mqtt-' + i + '-field');
  if (el) {
    el.focus({ preventScroll: true });
    el.scrollIntoView({ block: 'nearest' });
  }
}

// True when `name` can be one level of a JSON field path (the firmware takes names without '.', not empty).
function mqttPathName(name) {
  return name !== '' && !name.includes('.');
}

// Clickable tree of a JSON object `obj`: each value a button that calls `pick(path)` (its dot path); objects nest,
// arrays and names a path cannot hold are shown but not offered; a path longer than the field limit is disabled.
// `current` is the channel's field (its button is pressed).
function mqttTree(obj, pick, current, prefix = '') {
  const max = ((mqttView.cfg && mqttView.cfg.limits) || {}).field || 32;
  const items = Object.entries(obj).map(([name, v]) => {
    const path = prefix ? prefix + '.' + name : name;
    const label = h('span', { class: 'mono', text: name || '""' });
    if (!mqttPathName(name)) {
      return h('li', { class: 'mq-t-off', title: 'Tej nazwy nie da się wpisać jako klucz JSON (kropka albo pusta)' },
        label);
    }
    if (Array.isArray(v)) {
      return h('li', { class: 'mq-t-off', title: 'Tablica – klucz JSON nie wskazuje jej elementów' }, label,
        h('span', { class: 'mq-t-val', text: `[${v.length}]` }));
    }
    if (v !== null && typeof v === 'object') return h('li', {}, label, mqttTree(v, pick, current, path));
    const long = new TextEncoder().encode(path).length > max;
    const btn = h('button', { type: 'button', class: 'mq-leaf', 'aria-pressed': String(path === current),
      disabled: long,
      title: long ? `Ścieżka „${path}” jest dłuższa niż ${max} znaków` : `Ustaw klucz „${path}”`,
      'aria-label': `Ustaw klucz ${path}, wartość ${JSON.stringify(v)}` },
    h('span', { class: 'mono', text: name }), h('span', { class: 'mq-t-val', text: JSON.stringify(v) }));
    btn.addEventListener('click', () => pick(path));
    return h('li', {}, btn);
  });
  return h('ul', { class: 'mq-tree' }, items);
}

// Content for message `text`: the clickable tree of a JSON object; otherwise the raw text with what it means for
// the key (a bare value needs no key, broken JSON is said so) and a "whole message" choice.
function mqttMsgBody(text, truncated, pick, current) {
  let value;
  try { value = JSON.parse(text); } catch (_) { value = undefined; }
  const out = [];
  if (value !== null && typeof value === 'object' && !Array.isArray(value)) {
    out.push(mqttTree(value, pick, current));
  } else {
    out.push(h('pre', { class: 'mq-raw mono', text }));
    const note = truncated ? 'Wiadomość ucięta – to tylko jej początek, drzewa nie da się pokazać.'
      : value === undefined ? 'To nie jest JSON – kanał bierze całą wiadomość (klucz pusty).'
        : 'Sama wartość – kanał bierze całą wiadomość (klucz pusty).';
    const whole = h('button', { type: 'button', class: 'quiet mq-btn', 'aria-pressed': String(current === ''),
      text: 'Cała wiadomość' });
    whole.addEventListener('click', () => pick(''));
    out.push(h('p', { class: 'hint', text: note }), whole);
  }
  if (truncated && out.length === 1) {
    out.push(h('p', { class: 'hint', text: 'Wiadomość ucięta – pokazano jej początek.' }));
  }
  return out;
}

// Line under an input row while its last message lacked the field: the firmware's text and each field of that
// message as a choice (visible without unfolding anything: a fault is never hidden).
function mqttHintCell(ch, key) {
  const st = mqttChannelState(ch.id);
  const el = h('div', { class: 'mq-c mq-hint', id: key + '-hint' });
  el.dataset.key = st && st.field_hint && !ch.paused ? JSON.stringify([st.field_hint, st.fields]) : '';
  if (!st || !st.field_hint || ch.paused) {
    el.hidden = true;
    return el;
  }
  el.append(h('span', { text: st.field_hint }), ...(st.fields || []).map(path => {
    const b = h('button', { type: 'button', class: 'quiet mq-btn mono', text: path,
      'aria-label': `Ustaw klucz JSON ${path}` });
    b.addEventListener('click', () => mqttSetField(ch, path));
    return b;
  }));
  return el;
}

// Summary of the last message: its age, or that none came yet.
function mqttMsgSummary(st) {
  if (!st || !st.message) return 'Ostatnia wiadomość: jeszcze nie przyszła';
  return 'Ostatnia wiadomość · ' + mqttAge(st.message.age_s || 0) + (st.message.truncated ? ' · ucięta' : '');
}

// Folded last message of input row `index` (kept by the panel until a restart, docs/api.md): the clickable tree,
// and the picker dialog for a channel without a message or another topic.
function mqttMsgCell(ch, index) {
  const st = mqttChannelState(ch.id);
  const det = h('details', { class: 'mq-c mq-msg', id: 'mqtt-' + index + '-msg', open: mqttView.open.has(index) },
    h('summary', { 'data-no-lock': true, text: mqttMsgSummary(st) }), h('div', { class: 'mq-msg-in' }));
  det.addEventListener('toggle', () => {
    if (det.open) mqttView.open.add(index); else mqttView.open.delete(index);
  });
  mqttFillMsg(det, ch, st);
  return det;
}

// Fills the body of a message fold from channel state `st` (remembers the text it shows).
function mqttFillMsg(det, ch, st) {
  const body = det.querySelector('.mq-msg-in');
  const text = st && st.message ? st.message.text : null;
  det.dataset.text = text === null ? '' : text;
  det.dataset.field = ch.field;
  const open = h('button', { type: 'button', class: 'quiet mq-btn', text: 'Podsłuchaj temat lub wklej przykład…' });
  open.addEventListener('click', () => openMqttPicker(ch));
  body.replaceChildren(...(text === null ? [] : mqttMsgBody(text, st.message.truncated, f => mqttSetField(ch, f),
    ch.field)), open);
}

// Refreshes the fold of input row `i` after a new state: the summary always, the body only when the message or the
// field changed (an unfolded tree keeps its focus otherwise).
function mqttUpdateMsg(ch, i) {
  const det = document.getElementById('mqtt-' + i + '-msg');
  if (!det) return;
  const st = mqttChannelState(ch.id);
  det.querySelector('summary').textContent = mqttMsgSummary(st);
  const text = st && st.message ? st.message.text : '';
  if (det.dataset.text !== text || det.dataset.field !== ch.field) mqttFillMsg(det, ch, st);
}

// Opens the picker dialog for channel `ch`: paste an example, or listen to a topic (prefilled with the channel's
// topic).  Closing it stops a running listen session.
function openMqttPicker(ch) {
  const dlg = $('#mqtt-pick');
  mqttView.pick = ch;
  setText('mqtt-pick-title', `Temat i klucz JSON – ${ch.name || ch.id || 'nowy kanał'}`);
  $('#mqtt-pick-paste').value = '';
  $('#mqtt-pick-paste-out').replaceChildren();
  $('#mqtt-pick-topic').value = ch.topic || '';
  setMsg($('#mqtt-pick-msg'), '');
  const listen = (mqttView.state && mqttView.state.listen) || {};
  const sel = $('#mqtt-pick-time');
  const min = Math.round((listen.min_s || 60) / 60);
  const max = Math.round((listen.max_s || 300) / 60);
  sel.replaceChildren(...Array.from({ length: max - min + 1 }, (_, k) => min + k).map(n =>
    h('option', { value: String(n * 60), text: `${n} min`, selected: n === 2 })));
  renderPickListen();
  dlg.showModal();
  // The title, not the textarea: a phone would open its keyboard over the dialog.
  $('#mqtt-pick-title').focus();
}

// Chooses a field (and the topic of a listened message) in the dialog: applied to the channel, dialog closed.
function mqttPicked(field, topic) {
  const ch = mqttView.pick;
  $('#mqtt-pick').close();
  if (ch && mqttView.edit && mqttView.edit.includes(ch)) mqttSetField(ch, field, topic);
}

// Parses the pasted example locally (no request to the panel) and shows its tree.
function onPickPaste() {
  const text = $('#mqtt-pick-paste').value.trim();
  const out = $('#mqtt-pick-paste-out');
  if (!text) {
    out.replaceChildren();
    return;
  }
  const ch = mqttView.pick || {};
  out.replaceChildren(...mqttMsgBody(text, false, f => mqttPicked(f), ch.field));
}

// Draws the listen session of the dialog from the last state: the state line, the buttons and the topics, each
// with its last payload as a tree (a click takes the topic and the field).
function renderPickListen() {
  const l = (mqttView.state && mqttView.state.listen) || {};
  const start = $('#mqtt-pick-start');
  const stop = $('#mqtt-pick-stop');
  if (!start) return;
  start.hidden = !!l.active;
  stop.hidden = !l.active;
  let line = '';
  if (l.no_memory) line = 'Brak pamięci na podsłuch – spróbuj później.';
  else if (l.active) {
    const n = (l.topics || []).length;
    line = `Słucham „${l.topic}” · zostało ${fmtDuration(l.remaining_s || 0)} · ${n} ` +
      plural(n, 'temat', 'tematy', 'tematów') +
      (l.dropped ? ` · pominięte (limit ${l.max_topics}): ${l.dropped}` : '') +
      (l.subscribed ? '' : ' · czekam na połączenie z brokerem');
  }
  setText('mqtt-pick-state', line);
  const list = $('#mqtt-pick-topics');
  const key = JSON.stringify((l.topics || []).map(t => [t.topic, t.payload]));
  if (list.dataset.key === key) {
    (l.topics || []).forEach((t, i) => {
      const sum = list.querySelector(`[data-i="${i}"] .mq-pick-age`);
      if (sum) sum.textContent = ' · ' + mqttAge(t.age_s || 0) + ` · ${t.count}×`;
    });
    return;
  }
  list.dataset.key = key;
  const opened = new Set($$('details[open]', list).map(d => d.dataset.topic));
  list.replaceChildren(...(l.topics || []).map((t, i) => {
    const use = h('button', { type: 'button', class: 'quiet mq-btn', text: 'Użyj tematu (cała wiadomość)' });
    use.addEventListener('click', () => mqttPicked('', t.topic));
    return h('li', { 'data-i': String(i) }, h('details', { 'data-topic': t.topic, open: opened.has(t.topic) },
      h('summary', { 'data-no-lock': true }, h('span', { class: 'mono', text: t.topic }),
        h('span', { class: 'mq-pick-age', text: ' · ' + mqttAge(t.age_s || 0) + ` · ${t.count}×` })),
      h('div', { class: 'mq-msg-in' }, ...mqttMsgBody(t.payload, t.truncated, f => mqttPicked(f, t.topic), ''),
        use)));
  }));
}

// Starts the listen session with the dialog's topic and time (POST /api/plugins/mqtt/listen; login needed).
async function startPickListen() {
  const msg = $('#mqtt-pick-msg');
  setMsg(msg, '');
  try {
    await api('/api/plugins/mqtt/listen', { method: 'POST', body: { topic: $('#mqtt-pick-topic').value.trim(),
      duration_s: Number($('#mqtt-pick-time').value) } });
    mqttView.listening = true;
    setMsg(msg, 'Podsłuch uruchomiony – tematy pojawią się poniżej.', 'ok');
  } catch (e) {
    setMsg(msg, e.message || 'Nie udało się uruchomić podsłuchu.', 'err');
  }
}

// Stops the listen session this page started (also when the dialog closes or the page goes away); a failure is
// harmless, the session ends by its own time.
function stopPickListen(keepalive) {
  if (!mqttView.listening) return;
  mqttView.listening = false;
  // A page going away cannot wait in the request queue.
  (keepalive ? request : api)('/api/plugins/mqtt/listen', { method: 'POST', body: { stop: true }, keepalive })
    .catch(() => {});
}

// Wires the picker dialog once.
onPageStart(() => {
  const dlg = $('#mqtt-pick');
  if (!dlg) return;
  $('#mqtt-pick-paste').addEventListener('input', onPickPaste);
  $('#mqtt-pick-start').addEventListener('click', startPickListen);
  $('#mqtt-pick-stop').addEventListener('click', () => { stopPickListen(false); });
  dlg.addEventListener('close', () => {
    stopPickListen(false);
    mqttView.pick = null;
  });
  window.addEventListener('pagehide', () => stopPickListen(true));
});

// "Dodaj wejście" / "Dodaj wyjście": a new channel of that direction at the end, its name focused.  It
// has no id until saved (the firmware makes it from the name).
onPageStart(() => {
  ['in', 'out'].forEach(dir => {
    const add = $('#mqtt-add-' + dir);
    if (!add) return;
    add.addEventListener('click', () => {
      if (!mqttView.edit) return;
      mqttView.edit.push({ id: '', name: '', dir, type: 'auto', topic: '', field: '', paused: false });
      onMqttEdit();
      renderMqtt();
      const el = document.getElementById('mqtt-' + (mqttView.edit.length - 1) + '-name');
      if (el) el.focus();
    });
  });
});
