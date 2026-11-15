// Tests of the module-list save builders of the „Źródła” and „Moduły” pages: connDeviceItem
// (connect_logic.js)
// used by sendPlugChanges / devicesWithBindings (plugins.js), unbindRemoved (mqtt.js, also modbus.js) and modulesBody
// (modules.js) keeps the hub and port names of a 1-Wire sensor; a removed bound MQTT or Modbus channel leaves no
// binding behind; „Anuluj” after a failed re-read does not throw and clears the dirty flags.
// Run from the project root: node --test test/web/plugins_save/plugins_save_test.js
'use strict';

const assert = require('node:assert');
const fs = require('node:fs');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// GET /api/clu/devices of a KC868 with thermometers.
const devices = () => JSON.parse(fs.readFileSync('test/web/fixtures/kc868-n4/clu_devices.json', 'utf8'));

// The first 1-Wire sensor of `list`.
const sensorOf = (list) => list.find((m) => m.type === 'ONE_WIRE');

// A page context with the save code, recorded PUT bodies and the given devices.
function setup() {
  const puts = [];
  const ctx = loadPage(['connect_logic', 'plugins', 'mqtt', 'modbus', 'onewire', 'modules'], {
    document: { hidden: false, getElementById: () => null },
    $: () => null,
    setTimeout: () => 0,
    clearTimeout: () => {},
    async api(url, opts) {
      if (opts && opts.method === 'PUT') puts.push({ url, body: opts.body });
      return url === '/api/clu/devices' ? devices() : {};
    },
  });
  ctx.plugView.devices = devices();
  return { ctx, puts };
}

test('connDeviceItem keeps hub and names of a 1-Wire sensor', () => {
  const { ctx } = setup();
  const m = sensorOf(devices().modules);
  const item = ctx.connDeviceItem(m);
  assert.deepStrictEqual(JSON.parse(JSON.stringify(item)),
    { type: m.type, sn: m.sn, name: m.name, hub: m.hub, names: m.names, ports: m.ports });
});

test('devicesWithBindings keeps hub and names', () => {
  const { ctx } = setup();
  const out = ctx.devicesWithBindings({ bind: {}, ow: { add: [], drop: [] } });
  const m = sensorOf(devices().modules);
  const s = out.find((x) => x.sn === m.sn);
  assert.strictEqual(s.hub, m.hub);
  assert.deepStrictEqual(JSON.parse(JSON.stringify(s.names)), m.names);
});

test('unbindRemoved keeps hub and names', async () => {
  const { ctx, puts } = setup();
  ctx.plugView.devices.modules[0].ports.din0 = 'mqtt/gone';
  await ctx.unbindRemoved('mqtt/', ['gone']);
  const m = sensorOf(devices().modules);
  const s = puts[0].body.modules.find((x) => x.sn === m.sn);
  assert.strictEqual(s.hub, m.hub);
  assert.deepStrictEqual(JSON.parse(JSON.stringify(s.names)), m.names);
  assert.strictEqual(puts[0].body.modules[0].ports.din0, undefined);
});

test('modulesBody keeps hub and names of a 1-Wire sensor', () => {
  const { ctx } = setup();
  ctx.typeInfo = (t) => ({ one_wire: t === 'ONE_WIRE' });
  vmSet(ctx, 'modulesState', devices());
  const m = sensorOf(devices().modules);
  const s = ctx.modulesBody().modules.find((x) => x.sn === m.sn);
  assert.strictEqual(s.hub, m.hub);
  assert.deepStrictEqual(JSON.parse(JSON.stringify(s.names)), m.names);
});

test('a removed bound MQTT channel: no PUT item names it after another binding change', () => {
  const { ctx } = setup();
  ctx.plugView.devices.modules[0].ports.din0 = 'mqtt/temp';
  ctx.mqttView.edit = [{ id: 'other' }];
  const out = ctx.devicesWithBindings({ bind: { 'mqtt/temp': '100000027:din0', 'mqtt/other': '100000027:din1' },
    ow: { add: [], drop: [] } });
  const all = JSON.stringify(out);
  assert.ok(!all.includes('mqtt/temp'));
  assert.strictEqual(out[0].ports.din1, 'mqtt/other');
});

test('a removed bound Modbus channel leaves no binding', () => {
  const { ctx } = setup();
  ctx.plugView.devices.modules[0].ports.din0 = 'modbus/m1';
  ctx.mbView.edit = [];
  const out = ctx.devicesWithBindings({ bind: { 'modbus/m1': '100000027:din0' }, ow: { add: [], drop: [] } });
  assert.ok(!JSON.stringify(out).includes('modbus/m1'));
});

test('mqttRemove and mbRemove drop the draft binding of the channel', async () => {
  const { ctx } = setup();
  ctx.plugView.edit = { bind: { 'mqtt/a': 'x:din0', 'modbus/b': 'x:din1' } };
  ctx.mqttChannelState = () => null;
  ctx.mbState = () => null;
  ctx.onMqttEdit = ctx.renderMqtt = ctx.onMbEdit = ctx.renderModbus = () => {};
  const a = { id: 'a' };
  const b = { id: 'b' };
  ctx.mqttView.edit = [a];
  ctx.mbView.edit = [b];
  await ctx.mqttRemove(a);
  await ctx.mbRemove(b);
  assert.deepStrictEqual(JSON.parse(JSON.stringify(ctx.plugView.edit.bind)), {});
});

test('discard after a failed re-read: no throw, dirty false', () => {
  const { ctx } = setup();
  ctx.renderPluginView = ctx.renderModbus = ctx.renderOwCal = ctx.renderOneWireLines = ctx.renderMqtt = () => {};
  ctx.refreshPlugSaveBar = () => {};
  ctx.plugView.dirty = true;
  ctx.mbView.saved = [];
  ctx.mbView.cfg = null;
  ctx.mbView.dirty = true;
  ctx.owCal.saved = [];
  ctx.owCal.cfg = null;
  ctx.owCal.dirty = true;
  assert.doesNotThrow(() => ctx.discardPluginChanges());
  assert.strictEqual(ctx.pluginsHaveChanges(), false);
});

// Sets a `let` page variable of the context (not a property of the global object).
function vmSet(ctx, name, value) {
  ctx.__v = value;
  require('node:vm').runInContext(`${name} = __v;`, ctx);
}
