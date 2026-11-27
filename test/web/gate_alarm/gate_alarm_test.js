// Tests of the GATE ALARM fault items of the overview (web/js/gate_alarm.js GA_FAULT_DETAIL through status.js
// faultItems, 1.22.0; formerly gateAlarmIssues): one item per gate.alarm* fault of /api/status faults[] with the
// catalogue title and the old explanation, none for a healthy gateway, and the State 0 reason texts.
// Run from the project root: node --test test/web/gate_alarm/gate_alarm_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

const kCatalog = JSON.parse(fs.readFileSync('test/web/fixtures/ok/faults_catalog.json', 'utf8')).catalog;

// status.js and gate_alarm.js with the number format of util.js (pl-PL grouping) and the catalogue loaded.
function page() {
  const ctx = loadPage(['status', 'gate_alarm'], { nf: v => v.toLocaleString('pl-PL'), fmtDuration: s => `${s} s`,
    TextEncoder });
  const map = {};
  for (const e of kCatalog) map[e.code] = e;
  ctx.faultCatalog = map;
  return ctx;
}

// A status with the gate_alarm section `g` and the faults of `codes` (source gate_alarm, severity from the catalogue).
function status(g, codes) {
  return { device: { uptime_s: 3 }, gate_alarm: g, faults: codes.map(code => ({ code, source: 'gate_alarm',
    severity: kCatalog.find(e => e.code === code).severity, since: 3 })) };
}

// "level:title" of the items of `s` (copied out of the vm context, so deepStrictEqual compares plain arrays).
function titles(s) {
  return JSON.parse(JSON.stringify(page().faultItems(s).map(i => `${i.level}:${i.title}`)));
}

test('a healthy gateway without faults gives no item', () => {
  assert.deepStrictEqual(titles(status({ running: true, state: 1 }, [])), []);
});

test('a gateway that does not run is one critical fault', () => {
  assert.deepStrictEqual(titles(status({ running: false }, ['gate.alarmNotRunning'])),
    ['err:Bramka alarmowa nie dziala']);
});

test('each reason of State 0 has its own fault with the old explanation', () => {
  const expected = {
    'gate.alarmMqttOff': 'Centrala beWave nie jest odczytywana. Włącz MQTT w „Ustawienia” › „MQTT”.',
    'gate.alarmNoPrefix': 'Wpisz prefiksy tematów centrali (<P> i <S>) w „Ustawienia” › „Bramka alarmowa”.',
    'gate.alarmNoBroker': 'Broker MQTT nie odpowiada albo odmówił połączenia. Obiekty Satel mają State 0.',
    'gate.alarmPanelSilent': 'Brak bieżącej wiadomości systemowej centrali (ponad 93 s). '
      + 'Obiekty Satel mają State 0.',
    'gate.alarmOtherHub': 'Wiadomości przychodzą z innej centrali niż zapamiętana. Potwierdź ją na stronie '
      + '„Alarm”, jeśli to zamierzone.',
  };
  for (const [code, text] of Object.entries(expected)) {
    const items = page().faultItems(status({ running: true, state: 0 }, [code]));
    assert.strictEqual(items.length, 1);
    assert.strictEqual(items[0].text, `${text} Źródło: gate_alarm, od 0 s.`);
    assert.strictEqual(items[0].action.label, 'Alarm');
  }
});

test('map, counter and Jablotron faults each give one item in order', () => {
  const codes = ['gate.alarmMapDamaged', 'gate.alarmMapSaveFailed', 'gate.alarmUnknownValues',
    'gate.alarmCmdRefused', 'gate.alarmCmdDropped', 'gate.alarmCmdUnconfirmed', 'gate.alarmMsgOversize',
    'gate.alarmMapFull', 'gate.alarmJablotron'];
  assert.deepStrictEqual(titles(status({ running: true, state: 1 }, codes)), [
    'err:Tabela bramki byla uszkodzona', 'err:Tabela bramki nie zapisuje sie',
    'warn:Nieznane wartosci z centrali', 'warn:Odrzucone polecenia alarmu', 'warn:Polecenia porzucone przy State 0',
    'warn:Polecenia alarmu niepotwierdzone', 'warn:Za dlugie wiadomosci MQTT alarmu', 'warn:Pelna tabela bramki',
    'warn:Obiekty Jablotron nie dzialaja']);
});

test('a counter item names the count', () => {
  const s = status({ running: true, state: 1, counters: { refused: 2000 } }, ['gate.alarmCmdRefused']);
  assert.strictEqual(page().faultItems(s)[0].text,
    `Polecenia odrzucone przez bramkę: ${(2000).toLocaleString('pl-PL')} od startu. Źródło: gate_alarm, od 0 s.`);
});

test('the old gate_alarm fields alone give no item', () => {
  const s = status({ running: false, map_damaged: true, counters: { refused: 2 } }, []);
  assert.deepStrictEqual(titles(s), []);
});
