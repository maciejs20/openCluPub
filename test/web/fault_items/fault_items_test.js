// Tests of the fault items of the overview attention list (web/js/status.js faultItems/attentionItems, fault model
// part 1, 1.21.0, the clu and plugin areas, 1.22.0): one item per fault of the areas sys, storage, net, portal,
// display, board, clu, plugin, mqtt, onewire, rs485 and modbus in /api/status faults[], titled with the catalogue text
// of GET /api/faults/catalog, level from the catalogue severity, list area from the code area, faults_more as "+n";
// the old status fields alone make no fault item; since 1.22.0 also the areas tfbus and gate (every code from
// faults[], fixture faults_gate).
// Run from the project root: node --test test/web/fault_items/fault_items_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// Fixture answer `file` of scenario `name`.
function fixture(name, file) {
  return JSON.parse(fs.readFileSync(`test/web/fixtures/${name}/${file}`, 'utf8'));
}

const kCatalog = fixture('ok', 'faults_catalog.json').catalog;
const kAreas = ['sys', 'storage', 'net', 'portal', 'display', 'board', 'clu', 'plugin', 'mqtt', 'onewire', 'rs485',
  'modbus'];
const kPluginAreas = ['plugin', 'mqtt', 'onewire', 'rs485', 'modbus'];
// Codes the CLU rules of the page showed until 1.21.0 (with the screen's Grenton tab counting them).
const kFormerElsewhere = ['storage.formatted', 'sys.psramLow', 'net.ipConfigError'];

// A page context with status.js and board.js, the shared helpers they call as plain stand-ins, and the catalogue
// loaded.
function page(scripts = ['status', 'board']) {
  const ctx = loadPage(scripts, {
    fmtBytes: b => `${b} B`,
    fmtDuration: s => `${s} s`,
    nf: v => String(v),
    fmtMb: v => `${v} MB`,
    resetName: r => String(r),
    fmtBytesWhole: v => `${v} B`,
    // Helpers of other page scripts (openclu_page.js, onewire.js, util.js) the CLU items call; not under test here.
    moduleSetLocked: () => false,
    api: async () => ({}),
    plural: (n, one, few, many) => (n === 1 ? one : (n % 10 >= 2 && n % 10 <= 4 ? few : many)),
    ainAdvice: () => '',
    ainName: p => p.toUpperCase(),
    fmtVolts: v => String(v),
    openPluginPane() {},
    TextEncoder,
    boardInfo: null,
    // Same rule walk as addRules of util.js (espPlatform).
    addRules: (out, rules, ...args) => {
      for (const rule of rules) if (rule.on(...args)) out.push(rule.item(...args));
      return out;
    },
  });
  const map = {};
  for (const e of kCatalog) map[e.code] = e;
  ctx.faultCatalog = map;
  return ctx;
}

// The faults fixture without the CLU sections (their items need the module page scripts; not under test here).
function panelStatus() {
  const s = fixture('faults', 'status.json');
  delete s.clu;
  return s;
}

// The plain copy of a value made in the vm context.
function plain(v) {
  return JSON.parse(JSON.stringify(v));
}

test('every fault of the migrated areas in the fixture gives one item titled with its catalogue text', () => {
  const s = fixture('faults', 'status.json');
  const items = plain(page().faultItems(s));
  const expected = s.faults;
  assert.strictEqual(items.length, expected.length);
  expected.forEach((f, i) => {
    assert.strictEqual(items[i].title, kCatalog.find(e => e.code === f.code).text, f.code);
  });
});

test('the fixture covers every code of the migrated areas of the catalogue', () => {
  const codes = [...new Set(fixture('faults', 'status.json').faults.map(f => f.code))];
  const migrated = kCatalog.filter(e => kAreas.includes(e.code.split('.')[0])).map(e => e.code);
  assert.deepStrictEqual(codes, migrated);
});

test('the three codes the CLU rules showed before are shown once, in the panel area', () => {
  const s = fixture('faults', 'status.json');
  // The plugin sections need the plugin page scripts (not under test here).
  delete s.plugins;
  delete s.board_resources;
  const titles = plain(page().attentionItems(s)).map(i => [i.title, i.area]);
  for (const code of kFormerElsewhere) {
    const text = kCatalog.find(e => e.code === code).text;
    assert.deepStrictEqual(titles.filter(([t]) => t === text), [[text, 'panel']], code);
  }
});

test('every clu fault gives one item in the clu area, level from its catalogue severity', () => {
  const s = fixture('faults', 'status.json');
  const items = plain(page().faultItems(s));
  s.faults.forEach((f, i) => {
    if (!f.code.startsWith('clu.')) return;
    const cat = kCatalog.find(e => e.code === f.code);
    assert.strictEqual(items[i].title, cat.text, f.code);
    assert.strictEqual(items[i].area, 'clu', f.code);
    assert.strictEqual(items[i].level, cat.severity === 'warning' ? 'warn' : 'err', f.code);
  });
});

test('clu.emergency and clu.noProject are critical: err items', () => {
  const s = { device: { uptime_s: 9 }, clu: { lua: 'bez skryptów' }, faults: [
    { code: 'clu.noProject', source: 'clu', severity: 'critical', since: 9 },
    { code: 'clu.emergency', source: 'clu', severity: 'critical', since: 9 }] };
  const items = plain(page().faultItems(s));
  assert.deepStrictEqual(items.map(i => i.level), ['err', 'err']);
  assert.strictEqual(items[0].text, 'openClu nie ma jeszcze skryptów projektu – wyślij projekt z Object Managera. '
    + 'Źródło: clu, od 0 s.');
});

test('clu items carry the counts and texts of the old items', () => {
  const s = { device: { uptime_s: 9 }, clu: { sensors_dropped: 4, lua_stubs: 3, lua_missing_modules: 2,
    lua_req: 'brak obiektu X', limit_overflow: { max: 64, name: 'LAMP' } }, faults: [
    { code: 'clu.sensorsDropped', source: 'clu', severity: 'warning', since: 9 },
    { code: 'clu.objectLimit', source: 'LAMP', severity: 'error', since: 9 },
    { code: 'clu.notListening', source: 'tftp69', severity: 'error', since: 9 },
    { code: 'clu.stubObjects', source: 'clu', severity: 'warning', since: 9 },
    { code: 'clu.callRejected', source: 'clu', severity: 'warning', since: 9 }] };
  const texts = plain(page().faultItems(s)).map(i => i.text);
  assert.deepStrictEqual(texts, [
    'Usunięte: 4. Żaden moduł-hub nie miał miejsca. Sprawdź listę i zapisz ją. Źródło: clu, od 0 s.',
    'Obiekt „LAMP” nie powstał: limit 64 obiektów. Usuń obiekty w OM albo użyj płytki z PSRAM. '
      + 'Źródło: LAMP, od 0 s.',
    'Nie otworzył się port TFTP 69. Źródło: tftp69, od 0 s.',
    'Obiektów bez wtyczki: 3. Obiekt bez wtyczki openClu przyjmuje wywołania, ale nic nie robi. Źródło: '
      + 'clu, od 0 s.',
    'brak obiektu X Źródło: clu, od 0 s.',
  ]);
});

test('without faults[] the old CLU fields make no err or warn item in the clu area', () => {
  const s = { device: { uptime_s: 1 }, clu: {} };
  Object.assign(s.clu, { running: true, workspace: false, factory: false, udp: false, lua_loaded: false,
    lua_req: 'x', events_dropped: 3, limit_overflow: { max: 1, name: 'A' }, port_input_overflow: 2,
    client_reports_cloud: 1, om_ip_result: 1, identity: 'clu', gate_tcp_map_failed: false });
  const clu = plain(page().attentionItems(s)).filter(i => i.area === 'clu');
  assert.deepStrictEqual(clu.map(i => [i.level, i.title]), [['info', 'Raporty klientów MQTT'],
    ['info', 'Pominięty adres z Object Managera']]);
  const titles = plain(page().attentionItems(s)).map(i => i.title);
  for (const t of ['Kolejka wejść portów przepełniona', 'Utracone zmiany wyjść modułów']) {
    assert.ok(!titles.includes(t), t);
  }
});

test('without faults[] the old GATE, GATE ALARM and TF-Bus fields make no attention item', () => {
  const s = { clu: { identity: 'gate-modbus', gate_tcp_map_failed: true, lua_loaded: true, lua_emergency: true,
    lua_emergency_cause: 'gate_modbus_float', lua: 'MB1' }, rs485: [],
    tfbus: { uart: 'failed', anomalies: ['uart_failed', 'no_clu', 'not_started'] },
    gate_alarm: { running: false } };
  const items = plain(page(['status', 'board', 'gate_alarm']).attentionItems(s));
  assert.deepStrictEqual(items.filter(i => i.area === 'tfbus' || i.level !== 'info').map(i => i.title), []);
});

test('the Grenton pill reads the stub and missing-module numbers', () => {
  const ctx = page();
  const g = { enabled: true, running: true, project_key_set: true, lua_loaded: true, lua: 'zaślepki 1',
    script: { engine: 'lua' } };
  assert.deepStrictEqual(plain(ctx.grentonPill({ ...g, lua_stubs: 0 })), ['ok', 'Lua wczytana']);
  assert.deepStrictEqual(plain(ctx.grentonPill({ ...g, lua_stubs: 2 })), ['warn', 'Lua: zaślepki']);
  assert.deepStrictEqual(plain(ctx.grentonPill({ ...g, lua_missing_modules: 1 })), ['warn', 'Lua: moduły spoza '
    + 'listy']);
});

test('critical and error map to err, warning to warn', () => {
  const ctx = page();
  const s = { device: { uptime_s: 100 }, faults: [
    { code: 'storage.unmounted', source: 'kept_data', severity: 'critical', since: 1 },
    { code: 'net.ethNoPhy', source: 'eth', severity: 'error', since: 1 },
    { code: 'sys.nvsLow', source: 'nvs', severity: 'warning', since: 1 },
  ] };
  assert.deepStrictEqual(plain(ctx.faultItems(s)).map(i => i.level), ['err', 'err', 'warn']);
});

test('the item text ends with the source and the age from since', () => {
  const s = { device: { uptime_s: 100 }, faults: [{ code: 'sys.nvsLow', source: 'nvs', severity: 'warning',
    since: 40 }] };
  assert.strictEqual(page().faultItems(s)[0].text,
    'Zapis ustawień może się nie udać. Sprawdź stronę „Pamięć”. Źródło: nvs, od 60 s.');
});

test('faults_more adds "+n" to the item of its code', () => {
  const s = { device: { uptime_s: 10 }, faults: [{ code: 'sys.stackLow', source: 'app', severity: 'warning',
    since: 10 }], faults_more: [{ code: 'sys.stackLow', count: 3 }] };
  assert.match(page().faultItems(s)[0].text, / \+3$/);
});

test('without faults[] the old status fields make no fault item', () => {
  const s = panelStatus();
  delete s.faults;
  delete s.faults_more;
  s.portalState = 'rejected';
  const titles = plain(page().attentionItems(s)).filter(i => i.area === 'panel').map(i => i.title);
  const catTexts = kCatalog.map(e => e.text);
  assert.deepStrictEqual(titles.filter(t => catTexts.includes(t)), []);
  for (const t of ['Usterka sprzętu', 'Ekran nie działa', 'Ethernet: brak kabla', 'Pojemność prawie wyczerpana',
    'Portal odrzucił rejestrację openClu']) assert.ok(!titles.includes(t), t);
});

test('the faults added in 1.21.0 (D9) show on the list', () => {
  const s = panelStatus();
  const titles = plain(page().attentionItems(s)).map(i => i.title);
  for (const code of ['sys.settingsNoMemory', 'sys.listenerMissing', 'display.spNoMemory', 'sys.noAdminPassword',
    'board.oledDead', 'board.oledNoMemory']) {
    assert.ok(titles.includes(kCatalog.find(e => e.code === code).text), code);
  }
});

test('every tfbus and gate fault gives one item titled with its catalogue text, level and area from its code', () => {
  const s = fixture('faults_gate', 'status.json');
  const items = plain(page(['status', 'board', 'gate_alarm']).faultItems(s));
  assert.strictEqual(items.length, 36);
  s.faults.forEach((f, i) => {
    const cat = kCatalog.find(e => e.code === f.code);
    assert.strictEqual(items[i].title, cat.text, f.code);
    assert.strictEqual(items[i].area, f.code.startsWith('tfbus.') ? 'tfbus' : 'clu', f.code);
    assert.strictEqual(items[i].level, cat.severity === 'warning' ? 'warn' : 'err', f.code);
  });
});

test('the two fault fixtures together cover every code of the catalogue', () => {
  const codes = new Set([...fixture('faults', 'status.json').faults, ...fixture('faults_gate', 'status.json').faults]
    .map(f => f.code));
  assert.deepStrictEqual(kCatalog.map(e => e.code).filter(c => !codes.has(c)), []);
});

test('tfbus and gate items carry the texts of the old items', () => {
  const s = fixture('faults_gate', 'status.json');
  const items = plain(page(['status', 'board', 'gate_alarm']).faultItems(s));
  const textOf = code => items[s.faults.findIndex(f => f.code === code)].text;
  assert.strictEqual(textOf('tfbus.noClu'),
    'openClu ma adres, ale CLU nie odpytało go od ponad 5 s. Źródło: tfbus, od 5 s.');
  assert.strictEqual(textOf('gate.modbusNoRs485'),
    'Magistrala RS485 rs485-1 nie wystartowała – sprawdź jej piny. Źródło: rs485-1, od 5 s.');
  assert.strictEqual(textOf('gate.floatEmergency'), 'Obiekt Modbus MB_TEMP ma typ danych float z szerokością 16 '
    + 'albo 48 bitów, a float wymaga 32 albo 64 bitów. Popraw DataWidth w Object Managerze i wyślij projekt '
    + 'ponownie. Źródło: MB_TEMP, od 5 s.');
  assert.strictEqual(textOf('gate.alarmNoBroker'), 'Broker MQTT nie odpowiada albo odmówił połączenia. Obiekty '
    + 'Satel mają State 0. Źródło: gate_alarm, od 5 s.');
  assert.strictEqual(textOf('gate.alarmCmdRefused'),
    'Polecenia odrzucone przez bramkę: 2 od startu. Źródło: gate_alarm, od 5 s.');
  assert.strictEqual(textOf('gate.alarmMapFull'),
    'Obiekty pominięte, bo tabela była pełna: 6 od startu. Źródło: gate_alarm, od 5 s.');
});

test('a GATE MODBUS image without bus rs485-1 is told to add it on the board page', () => {
  const s = { device: { uptime_s: 1 }, rs485: [], faults: [{ code: 'gate.modbusNoRs485', source: 'rs485-1',
    severity: 'error', since: 1 }] };
  const item = plain(page().faultItems(s))[0];
  assert.strictEqual(item.text, 'Płytka nie ma magistrali RS485 rs485-1 – dodaj ją na stronie „Płytka”. '
    + 'Źródło: rs485-1, od 0 s.');
  assert.strictEqual(item.action.label, 'Płytka');
});

test('without the catalogue the code is the title', () => {
  const ctx = page();
  ctx.faultCatalog = null;
  const s = { device: { uptime_s: 1 }, faults: [{ code: 'sys.coredump', source: 'coredump', severity: 'warning',
    since: 1 }] };
  assert.strictEqual(ctx.faultItems(s)[0].title, 'sys.coredump');
});

test('non-faults stay: service mode, AP mode, OTA waiting, assets updating', () => {
  const s = { device: { ota_pending: true }, net: { mode: 'ap', uplink: 'wifi', service_mode: true },
    assets: { state: 'updating', fonts: 0, skins: 0 }, faults: [] };
  const titles = plain(page().attentionItems(s)).map(i => i.title);
  assert.deepStrictEqual(titles, ['Nowy firmware czeka na potwierdzenie', 'Tryb serwisowy',
    'openClu nie jest w sieci Wi-Fi', 'Brak czcionek i skórek SmartPanela']);
});

test('a board check fault takes the board page text of its check', () => {
  const s = { device: { uptime_s: 1 }, board: { env: 'x', chip: 'esp32', checks: [{ id: 'chip_mismatch',
    level: 'error' }] }, faults: [{ code: 'board.imageMismatch', source: 'chip_mismatch', severity: 'error',
    since: 1 }] };
  assert.strictEqual(page().faultItems(s)[0].text,
    'Obraz x jest dla układu ESP32, a płytka ma inny. Źródło: chip_mismatch, od 0 s.');
});

test('every plugin area fault gives one item in the plugins area, level from its catalogue severity', () => {
  const s = fixture('faults', 'status.json');
  const items = plain(page(['status', 'board', 'mqtt', 'onewire']).faultItems(s));
  let seen = 0;
  s.faults.forEach((f, i) => {
    if (!kPluginAreas.includes(f.code.split('.')[0])) return;
    const cat = kCatalog.find(e => e.code === f.code);
    assert.strictEqual(items[i].title, cat.text, f.code);
    assert.strictEqual(items[i].area, 'plugins', f.code);
    assert.strictEqual(items[i].level, cat.severity === 'warning' ? 'warn' : 'err', f.code);
    seen += 1;
  });
  assert.strictEqual(seen, 47);
});

test('plugin items carry the texts and counts of the old items', () => {
  const s = fixture('faults', 'status.json');
  const items = plain(page(['status', 'board', 'mqtt', 'onewire']).faultItems(s));
  const textOf = (code, source) => items[s.faults.findIndex(f => f.code === code && f.source === source)].text;
  assert.strictEqual(textOf('plugin.bindingInvalid', '100000003:din1'),
    'Moduł 100000003, din1 → esp32/gpio99: kanał nie istnieje. Źródło: 100000003:din1, od 5 s.');
  assert.strictEqual(textOf('plugin.pinConflict', 'GPIO6'),
    'GPIO6 chcą: ESP32 gpio6, 1-Wire ow1. Żadne z nich nie działa. Źródło: GPIO6, od 5 s.');
  assert.strictEqual(textOf('rs485.noReply', 'rs485-2'),
    '12 zapytań bez odpowiedzi, ostatnie 3 s temu (urządzenie 4). Źródło: rs485-2, od 5 s.');
  assert.strictEqual(textOf('onewire.busDead', 'ow2'),
    '1-Wire ow2 (GPIO14): brak odpowiedzi czujników (brak urządzeń albo rezystora 4,7 kΩ). '
    + 'Źródło: ow2, od 5 s.');
  assert.strictEqual(textOf('modbus.noData', 'modbus'),
    '2 z 6 kanałów nie mają wartości. Źródło: modbus, od 5 s.');
});

test('the binding issues beyond the list add "+n" to the last binding item', () => {
  const s = fixture('faults', 'status.json');
  const items = plain(page().faultItems(s));
  const last = s.faults.map(f => f.code).lastIndexOf('plugin.bindingInvalid');
  assert.match(items[last].text, / \+1$/);
});

test('mqtt.fieldMissing offers the fields of the last message as choices', () => {
  const ctx = page(['status', 'board', 'mqtt']);
  const s = fixture('faults', 'status.json');
  const items = plain(ctx.faultItems(s));
  const item = items[s.faults.findIndex(f => f.code === 'mqtt.fieldMissing')];
  assert.deepStrictEqual(item.choices.map(c => c.label), ['temperature', 'humidity', 'battery.level']);
  assert.strictEqual(item.text, 'W ostatniej wiadomości nie ma pola „temp” – dostępne: temperature, humidity, '
    + 'battery.level Źródło: Salon temperatura, od 5 s.');
});

test('a fault source is cut to 23 UTF-8 bytes like the firmware, never inside a character', () => {
  const ctx = page();
  assert.strictEqual(ctx.faultSource('abcdefghijklmnopqrstuvwxyz'), 'abcdefghijklmnopqrstuvw');
  assert.strictEqual(ctx.faultSource('abcdefghijklmnopqrstu€'), 'abcdefghijklmnopqrstu');
  assert.strictEqual(ctx.faultSource('abcdefghijklmnopqrstuł'), 'abcdefghijklmnopqrstuł');
});

test('without faults[] the old plugin fields make no err or warn item in the plugins area', () => {
  const s = fixture('faults', 'status.json');
  delete s.faults;
  delete s.faults_more;
  const items = plain(page(['status', 'board', 'mqtt', 'onewire']).attentionItems(s))
    .filter(i => i.area === 'plugins' && i.level !== 'info');
  assert.deepStrictEqual(items, []);
});

test('an RS485 error older than the recent age stays an information item', () => {
  const s = { clu: {}, rs485: [{ id: 'rs485-1', state: 'ok', timeouts: 1, crc_errors: 0, frame_errors: 0,
    exceptions: 0, last_error: 'timeout', last_error_age_s: 600, last_device: 3 }], faults: [] };
  const items = plain(page().attentionItems(s)).filter(i => i.area === 'plugins');
  assert.deepStrictEqual(items.map(i => [i.level, i.title]), [['info', 'RS485 rs485-1: błędy transmisji']]);
  s.rs485[0].last_error_age_s = 599;
  assert.deepStrictEqual(plain(page().attentionItems(s)).filter(i => i.area === 'plugins'), []);
});

test('a stored GATE identity reset at start adds the CLU_ZWAVE_2 sentence to the fields-reset text', () => {
  const ctx = page();
  const detail = ctx.FAULT_DETAIL['sys.settingsFieldsReset'];
  assert.strictEqual(detail({}, { config: { fields_reset: ['clu_identity'] } }).text,
    'Nieprawidłowe pola: clu_identity. Zapisana tożsamość bramki nie jest dostępna w tej wersji – '
    + 'openClu działa jako CLU_ZWAVE_2. Pozostałe ustawienia zostały zachowane. Sprawdź te pola i zapisz ustawienia.');
  assert.strictEqual(detail({}, { config: { fields_reset: ['hostname'] } }).text,
    'Nieprawidłowe pola: hostname. Pozostałe ustawienia zostały zachowane. Sprawdź te pola i zapisz ustawienia.');
});
