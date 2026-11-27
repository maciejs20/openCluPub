// "Alarm" page of the gatealarm image (docs/gate-alarm/alarm.md 3.6, docs/api.md "Bramka alarmowa"): the beWave hub
// connection, the zones, scenes, inputs and outputs with their Satel numbers (Nr to copy into Object Manager), the
// problems, the unsupported Jablotron objects and the enabled controls, read from GET /api/gate-alarm while the page
// is visible; "Zapomnij" and "Potwierdź tę centralę" are change controls (.needs-auth: a tap without a session opens
// the login sheet and runs once after it).  Also the explanations of the gate.alarm* faults of the overview
// (GA_FAULT_DETAIL, merged into FAULT_DETAIL of status.js).  Embedded only with the board feature gate_alarm
// (scripts/build/project_config.py).
'use strict';

// Page state: the last answer, the refresh timer and the text filter of the inputs and outputs.
var gaView = { data: null, timer: null, filter: '' };

// Polish texts of the reason of State 0 (/api/status gate_alarm.reason): [level, title, text].
var GA_REASONS = {
  mqtt_off: ['err', 'Bramka alarmowa: MQTT wyłączone',
    'Centrala beWave nie jest odczytywana. Włącz MQTT w „Ustawienia” › „MQTT”.'],
  no_prefix: ['err', 'Bramka alarmowa: brak prefiksów centrali',
    'Wpisz prefiksy tematów centrali (<P> i <S>) w „Ustawienia” › „Bramka alarmowa”.'],
  broker: ['err', 'Bramka alarmowa: brak połączenia z brokerem',
    'Broker MQTT nie odpowiada albo odmówił połączenia. Obiekty Satel mają State 0.'],
  no_live_message: ['err', 'Bramka alarmowa: centrala milczy',
    'Brak bieżącej wiadomości systemowej centrali (ponad 93 s). Obiekty Satel mają State 0.'],
  other_hub: ['err', 'Bramka alarmowa: widać inną centralę',
    'Wiadomości przychodzą z innej centrali niż zapamiętana. Potwierdź ją na stronie „Alarm”, jeśli to ' +
    'zamierzone.'],
};

// Polish meanings of LastError (docs/api.md, alarm.md 5.3).
var GA_ERRORS = {
  0: 'brak błędu', 1: 'kod niezgodny albo brak kodu lokalnego', 2: 'broker niedostępny albo MQTT wyłączone',
  3: 'centrala milczy albo widać inną centralę', 4: 'polecenie odrzucone przy State 0',
  5: 'polecenie odrzucone (wyłączone sterowanie albo pełna kolejka)', 6: 'numer bez źródła',
};

// Polish names of the problem kinds (GET /api/gate-alarm problems[].kind).
var GA_PROBLEMS = {
  outside_range: 'numer poza zakresem Satel (1–256)', no_free_nr: 'brak wolnego numeru',
  used_by_scenes: 'numer zajęty przez sceny', name_too_long: 'nazwa za długa do wysłania polecenia',
  not_publishable: 'nazwa ze znakiem + lub # – polecenia odrzucane', no_sn: 'wiadomość bez sn (klucz z nazwy)',
};

// Action of the GATE ALARM fault items: the Alarm page.
function gaAlarmAction() {
  return { label: 'Alarm', run: () => selectTab('alarm') };
}

// Explanation of a State 0 reason fault from GA_REASONS (`key`), with the Alarm page action.
function gaReasonDetail(key) {
  return () => ({ text: GA_REASONS[key][2], action: gaAlarmAction() });
}

// Explanation of a counter fault: `text` with the count of /api/status gate_alarm.counters[`key`].
function gaCountDetail(key, text) {
  return (f, s) => {
    const c = ((s.gate_alarm || {}).counters || {})[key];
    return { text: `${text}: ${nf(c || 0)} od startu.`, action: gaAlarmAction() };
  };
}

// Explanations of the GATE ALARM faults (fault model, 1.22.0; alarm.md 3.6): the texts and counts of the former
// dashboard items, the title comes from the catalogue.  Only with status.js loaded before (the overview).
const GA_FAULT_DETAIL = {
  'gate.alarmNotRunning': () => ({
    text: 'Zabrakło pamięci przy starcie albo stan jest chwilowo niedostępny. Obiekty Satel mają State 0.' }),
  'gate.alarmMqttOff': gaReasonDetail('mqtt_off'),
  'gate.alarmNoPrefix': gaReasonDetail('no_prefix'),
  'gate.alarmNoBroker': gaReasonDetail('broker'),
  'gate.alarmPanelSilent': gaReasonDetail('no_live_message'),
  'gate.alarmOtherHub': gaReasonDetail('other_hub'),
  'gate.alarmMapDamaged': () => ({
    text: 'Plik tabeli odłożono jako /gate-alarm/map.bad; numery stref i scen mogły się zmienić – sprawdź je.',
    action: gaAlarmAction() }),
  'gate.alarmMapSaveFailed': () => ({
    text: 'Tabela jest za duża albo zapis nie powiódł się. Szczegóły w dzienniku (gate_alarm).' }),
  'gate.alarmUnknownValues': gaCountDetail('unknown', 'Wartości, których bramka nie rozpoznała'),
  'gate.alarmCmdRefused': gaCountDetail('refused', 'Polecenia odrzucone przez bramkę'),
  'gate.alarmCmdDropped': gaCountDetail('dropped', 'Polecenia porzucone bez połączenia'),
  'gate.alarmCmdUnconfirmed': gaCountDetail('unconfirmed', 'Polecenia, których stan centrala nie potwierdziła'),
  'gate.alarmMsgOversize': gaCountDetail('oversize', 'Wiadomości odrzucone przed odczytem'),
  'gate.alarmMapFull': gaCountDetail('over_capacity', 'Obiekty pominięte, bo tabela była pełna'),
  'gate.alarmJablotron': () => ({
    text: 'Projekt tworzy obiekty Jablotron; bramka ich nie obsługuje (zwracają wartości domyślne).',
    action: gaAlarmAction() }),
};
if (typeof FAULT_DETAIL === 'object') Object.assign(FAULT_DETAIL, GA_FAULT_DETAIL);

// Seconds since the event at uptime `at` (seconds since start) as "12 s temu"; "nigdy" for null.
function gaAgo(at) {
  if (at === null || at === undefined) return 'nigdy';
  const now = lastStatus && lastStatus.device ? lastStatus.device.uptime_s : null;
  if (now === null || now === undefined || now < at) return '–';
  return `${fmtDuration(now - at)} temu`;
}

// Value text: "–" for null (no value yet), the number otherwise, "(nieznana)" while the last value was unknown.
function gaValue(v, unknown) {
  const t = v === null || v === undefined ? '–' : String(v);
  return unknown ? `${t} (nieznana)` : t;
}

// Optional page field: "–" for null, else the number with `unit`.
function gaField(v, unit) {
  return v === null || v === undefined ? '–' : `${nf(v, Number.isInteger(v) ? 0 : 1)}${unit}`;
}

// "brakuje" tag of a missing entry with its "Zapomnij" button (kind zone/scene/device, number nr).
function gaMissing(missing, kind, nr) {
  if (!missing) return '';
  const btn = h('button', { type: 'button', class: 'quiet needs-auth', text: 'Zapomnij',
    'aria-label': `Zapomnij brakujący numer ${nr}` });
  btn.addEventListener('click', () => gaForget(kind, nr));
  return h('span', { class: 'ga-miss' }, h('span', { class: 'badge warn', text: 'brakuje' }), btn);
}

// Table with caption `caption`, column heads `heads` and rows `rows` (arrays of cells); `empty` when no rows.
function gaTable(caption, heads, rows, empty) {
  if (!rows.length) return h('p', { class: 'hint', text: empty });
  return h('div', { class: 'tbl-wrap' }, h('table', { class: 'pin-tbl ga-tbl' },
    h('caption', { class: 'sr-only', text: caption }),
    h('thead', {}, h('tr', {}, ...heads.map(t => h('th', { scope: 'col', text: t })))),
    h('tbody', {}, ...rows.map(r => h('tr', {}, ...r.map((c, i) => (i === 0
      ? h('th', { scope: 'row', class: 'mono', text: String(c) }) : h('td', {}, c))))))));
}

// Connection pane: broker state, State, LastError, hub, times, counters and the hub confirmation.
function gaRenderConn(d) {
  const st = lastStatus && lastStatus.gate_alarm;
  const reason = st && st.state === 0 && GA_REASONS[st.reason] ? GA_REASONS[st.reason][1] : '';
  const hub = d.hub || {};
  const c = d.counters || {};
  const rows = [
    ['State', d.state === 1 ? '1 – połączona'
      : `0 – rozłączona${reason ? ` (${reason.replace(/^.*?: /, '')})` : ''}`],
    ['LastError', `${d.last_error} – ${GA_ERRORS[d.last_error] || 'nieznany kod'}`],
    ['Centrala', hub.name || '–'],
    ['Firmware', hub.fw || '–'],
    ['MAC', hub.mac || '–'],
    ['Zapamiętana', hub.stored ? `${hub.stored}${hub.confirmed ? '' : ' (niepotwierdzona)'}` : 'brak'],
    ['Ostatnia wiadomość', gaAgo(d.live_at)],
    ['Ostatni stan pełny', `${gaAgo(d.snapshot_at)}${d.snapshot_complete ? '' : ' · trwa odczyt'}`],
  ];
  const list = h('dl', { class: 'facts' }, ...rows.flatMap(([k, v]) => [h('dt', { text: k }), h('dd', { text: v })]));
  const counts = h('p', { class: 'hint num',
    text: `Wiadomości ${nf(c.messages || 0)} · scalone ${nf(c.coalesced || 0)} · `
    + `za długie ${nf(c.oversize || 0)} · `
    + `nieznane wartości ${nf(c.unknown || 0)} · wysłane ${nf(c.sent || 0)} · `
    + `odrzucone ${nf(c.refused || 0)} · niepotwierdzone ${nf(c.unconfirmed || 0)}` });
  const out = [list, counts];
  if (hub.other && hub.mac) {
    const btn = h('button', { type: 'button', class: 'primary needs-auth', text: 'Potwierdź tę centralę' });
    btn.addEventListener('click', () => gaConfirmHub(hub.mac));
    out.push(h('p', { class: 'hint', text: `Widać centralę ${hub.mac}, a zapamiętana to ${hub.stored || '–'}. ` +
      'Po potwierdzeniu bramka mapuje nową centralę.' }), btn);
  }
  $('#ga-conn-body').replaceChildren(...out);
}

// The controls line and the hint about creating objects in Object Manager.
function gaRenderControls(d) {
  const ctl = d.controls || {};
  const on = (v) => (v ? 'włączone' : 'wyłączone');
  setText('ga-controls', `Uzbrajanie ${on(ctl.arm)} · rozbrajanie ${on(ctl.disarm)} · wyjścia ${on(ctl.outputs)} · `
    + `sceny ${on(ctl.scenes)} · kod lokalny `
    + (ctl.code_set ? 'ustawiony' : 'brak (polecenia odrzucane, LastError 1)'));
}

// Zones and scenes tables.
function gaRenderGroups(d) {
  $('#ga-zones-body').replaceChildren(gaTable('Strefy (SatelZone)', ['Nr', 'Nazwa', 'Stan', 'Value', 'Uwagi'],
    (d.zones || []).map(z => [z.nr, z.name, z.arming || '–', gaValue(z.value, z.unknown),
      h('span', {}, z.default ? 'domyślny · ' : '', z.stale.length ? `stare tematy: ${z.stale.join(', ')} ` : '',
        gaMissing(z.missing, 'zone', z.nr))]), 'Brak profili z centrali.'));
  const sec = $('#ga-scenes');
  sec.hidden = !d.scenes_on;
  if (d.scenes_on) {
    $('#ga-scenes-body').replaceChildren(gaTable('Sceny (SatelOutput)', ['Nr', 'Nazwa', 'Uwagi'],
      (d.scenes || []).map(s => [s.nr, s.name, gaMissing(s.missing, 'scene', s.nr)]), 'Brak scen z centrali.'));
  }
}

// True when entry `e` matches the text filter (name, type or number).
function gaMatch(e) {
  const f = gaView.filter.trim().toLocaleLowerCase('pl-PL');
  return !f || `${e.nr} ${e.name} ${e.type || ''}`.toLocaleLowerCase('pl-PL').includes(f);
}

// Inputs and outputs tables (filtered).
function gaRenderDevices(d) {
  const src = { violation: 'naruszenie', input_state: 'stan wejścia' };
  $('#ga-inputs-body').replaceChildren(gaTable('Wejścia (SatelInput)',
    ['Nr', 'Nazwa', 'Typ', 'Źródło', 'Value', 'Bateria', 'Sygnał', 'Temp.', 'Alarm', 'Uwagi'],
    (d.inputs || []).filter(gaMatch).map(i => [i.nr, i.name, i.type, src[i.src] || i.src,
      gaValue(i.value, i.unknown),
      gaField(i.battery, ' %'), gaField(i.signal, ''), gaField(i.temperature, ' °C'), gaField(i.alarm_detected, ''),
      gaMissing(i.missing, 'device', i.nr)]), 'Brak wejść.'));
  $('#ga-outputs-body').replaceChildren(gaTable('Wyjścia (SatelOutput)', ['Nr', 'Nazwa', 'Typ', 'Value', 'Uwagi'],
    (d.outputs || []).filter(gaMatch).map(o => [o.nr, o.name, o.type, gaValue(o.value, o.unknown),
      gaMissing(o.missing, 'device', o.nr)]), 'Brak wyjść.'));
}

// Problems and the unsupported Jablotron objects.
function gaRenderProblems(d) {
  const of = { device: 'urządzenie', zone: 'strefa', scene: 'scena' };
  $('#ga-problems-body').replaceChildren(gaTable('Problemy', ['Nr', 'Obiekt', 'Nazwa', 'Problem', 'Uwagi'],
    (d.problems || []).map(p => [p.nr === null ? '–' : p.nr, of[p.of] || p.of, p.name,
      GA_PROBLEMS[p.kind] || p.kind,
      p.nr === null ? '' : gaMissing(p.missing, p.of, p.nr)]), 'Brak problemów.'));
  const un = d.unsupported || [];
  $('#ga-unsupported').hidden = !un.length;
  $('#ga-unsupported-list').replaceChildren(...un.map(n => h('li', { class: 'mono', text: n })));
}

// Draws the whole page from answer `d`.
function renderGateAlarm(d) {
  gaView.data = d;
  gaRenderConn(d);
  gaRenderControls(d);
  gaRenderGroups(d);
  gaRenderDevices(d);
  gaRenderProblems(d);
}

// Reads GET /api/gate-alarm and draws it; repeats at the status pace while the page is visible.
async function loadGateAlarm() {
  clearTimeout(gaView.timer);
  gaView.timer = null;
  if (activeTab !== 'alarm' || document.hidden) return;
  try {
    renderGateAlarm(await api('/api/gate-alarm'));
    setMsg($('#ga-msg'), '');
  } catch (e) {
    setMsg($('#ga-msg'), `Nie udało się odczytać bramki: ${e.message}`, 'err');
  }
  if (activeTab === 'alarm' && !document.hidden) gaView.timer = setTimeout(loadGateAlarm, STATUS_PERIOD_MS);
}

// "Zapomnij" of the missing entry `nr` of table `kind` after a confirmation.
async function gaForget(kind, nr) {
  const ok = await ask({ title: `Zapomnieć numer ${nr}?`,
    body: ['Numer zostanie zwolniony; obiekt, który wróci, może dostać inny numer.'], ok: 'Zapomnij',
    danger: true });
  if (!ok) return;
  try {
    await api('/api/gate-alarm/forget', { method: 'POST', body: { kind, nr } });
    toast(`Numer ${nr} zapomniany.`);
  } catch (e) {
    toast(e.message, 'err', 7000);
  }
  loadGateAlarm();
}

// "Potwierdź tę centralę" for MAC `mac` after a confirmation (the stored hub is replaced).
async function gaConfirmHub(mac) {
  const ok = await ask({ title: 'Potwierdzić tę centralę?',
    body: [`Bramka zapamięta centralę ${mac} i zacznie odwzorowywać jej obiekty.`], ok: 'Potwierdź' });
  if (!ok) return;
  try {
    await api('/api/gate-alarm/hub', { method: 'POST', body: { mac } });
    toast('Centrala potwierdzona.');
  } catch (e) {
    toast(e.message, 'err', 7000);
  }
  loadGateAlarm();
}

// Wires the filter and the visibility refresh.  Runs once at page start.
onPageStart(() => {
  const f = $('#ga-filter');
  f.addEventListener('input', () => {
    gaView.filter = f.value;
    if (gaView.data) gaRenderDevices(gaView.data);
  });
  document.addEventListener('visibilitychange', () => { if (!document.hidden) loadGateAlarm(); });
});
