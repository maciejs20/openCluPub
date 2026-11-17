// Tests of web/js/onewire.js thermometer lines: an MQTT-fed one names its channel next to the ROM and says that no
// MQTT message came, a bus one keeps „—” (operator 2026-11-16); „Podepnij” offers the hubs and the SmartPanel
// temperature port, and a bus thermometer fits temperature ports only (operator 2026-11-17).
// Run from the project root: node --test test/web/ow_badge/ow_mqtt_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { makeDocument } = require('../../../platform/test/web/support/fake_dom');
const { loadPage } = require('../support/page_load');

const kMqtt = { kind: 'mqtt', id: 'kanal1', topic: '/kc868/temps/28b4c73bb222074a', has_value: false };

// onewire.js with the helpers its line drawing calls stubbed.
function page() {
  const document = makeDocument();
  const h = (tag, attrs = {}, ...kids) => {
    const el = document.createElement(tag);
    for (const [k, v] of Object.entries(attrs)) {
      if (k === 'class') el.className = v;
      else if (k === 'text') el.textContent = v;
      else if (v !== null && v !== undefined) el.setAttribute(k, v);
    }
    for (const c of kids.flat()) if (c) el.append(c);
    return el;
  };
  const ctx = loadPage(['onewire'], { document, h, tableRow: el => el,
    connOwState: () => ({ led: 'off', text: 'nowy', isNew: true }), oneWireView: {}, plugView: {} });
  // The object and action cells and the edit mark read the module list: not part of these tests.
  Object.assign(ctx, { owObjectCell: () => null, owAction: () => null, owLineChanged: () => false });
  return ctx;
}

test('an MQTT thermometer names its channel and says no MQTT message came', () => {
  const ctx = page();
  const line = { key: '28b4c73bb222074a', rom: '28b4c73bb222074a', family: 'ds18b20', source: kMqtt };
  assert.deepStrictEqual({ ...ctx.owTempCell(line) },
    { text: 'brak wiadomości MQTT', title: 'temat /kc868/temps/28b4c73bb222074a' });
  const row = ctx.owLine(line, false);
  const tag = row.querySelector('.ow-src');
  assert.ok(tag);
  assert.strictEqual(tag.textContent, 'MQTT: kanal1');
});

test('a bus thermometer has no MQTT tag and keeps the dash', () => {
  const ctx = page();
  const line = { key: '28aa', rom: '28aa', family: 'ds18b20', source: { kind: 'bus', bus: 'ow1', has_value: false } };
  assert.strictEqual(ctx.owTempCell(line).text, '—');
  assert.strictEqual(ctx.owLine(line, false).querySelector('.ow-src'), null);
});

// „Podepnij” offers the hubs (a new sensor object) and the temperature ports of other modules, the SmartPanel
// „TEMP” (operator 2026-11-17); a taken port stays in the list, off, with its owner.
test('the places of a thermometer are the hubs and the SmartPanel temperature port', () => {
  const ctx = page();
  ctx.plugView = { edit: { bind: {}, ow: { add: [], drop: [] } }, devices: {
    types: [{ name: 'DIGITAL_INPUT_MINI_FM', hub: true, ports: [] },
      { name: 'SMART_PANEL_FM_4', ports: [{ id: 'temp', kind: 'value', value: 'temperature' },
        { id: 'light', kind: 'value', value: 'light' }] }],
    modules: [{ type: 'DIGITAL_INPUT_MINI_FM', sn: 3, name: 'Mini' }, { type: 'SMART_PANEL_FM_4', sn: 2,
      name: 'SmartPanel' }] } };
  Object.assign(ctx, { owDevices: () => [], connOwNoRoom: () => '', plugPortItems: () => [
    { key: '2:temp', module: { type: 'SMART_PANEL_FM_4' }, port: 'temp', main: 'TEMP', sub: '', state: 'free',
      why: '', group: 'SmartPanel · SN 2' },
    { key: '2:light', module: { type: 'SMART_PANEL_FM_4' }, port: 'light', main: 'LIGHT', sub: '', state: 'free',
      why: '', group: 'SmartPanel · SN 2' }] });
  const places = ctx.owPlaces(kMqtt);
  assert.deepStrictEqual(places.map(p => p.value), ['hub:3', 'port:2:temp']);
  assert.strictEqual(places[1].text, 'SmartPanel · SN 2 · TEMP');
});

// A 1-Wire thermometer of the bus fits a ONE_WIRE temperature port and the SmartPanel temperature port, no other
// value port.
test('a bus thermometer is offered to temperature ports only', () => {
  const ctx = loadPage(['connect_logic']);
  const ch = { kind: 'onewire', target: 'onewire/28b4c73bb222074a' };
  const temp = { id: 'temp', kind: 'value', value: 'temperature' };
  assert.ok(ctx.channelOffer(ch, 'SMART_PANEL_FM_4', temp, '', false));
  assert.ok(ctx.channelOffer(ch, 'ONE_WIRE', temp, '', false));
  assert.strictEqual(ctx.channelOffer(ch, 'SMART_PANEL_FM_4', { id: 'light', kind: 'value', value: 'light' }, '',
    false), null);
});
