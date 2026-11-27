// Tests of the gesture hint of an MQTT input channel in web/js/mqtt.js (mqttCommonCells, updateMqttState): the hint
// under the key field appears when the first channel state arrives after the table was drawn, and goes when the
// state no longer reports gestures.
// Run from the project root: node --test test/web/mqtt_gesture_hint/mqtt_gesture_hint_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { makeDocument } = require('../../../platform/test/web/support/fake_dom');
require('../support/fake_dom_extra');
const { loadPage } = require('../support/page_load');

// mqtt.js on a fake DOM with a drawn input row 0 (cells attached to the body); returns the context and the document.
function page(ch) {
  const document = makeDocument();
  const h = (tag, attrs = {}, ...kids) => {
    const el = document.createElement(tag);
    for (const [k, v] of Object.entries(attrs)) {
      if (k === 'class') el.className = v;
      else if (k === 'text') el.textContent = v;
      else if (typeof v === 'function') el.addEventListener(k.slice(2), v);
      else if (v !== null && v !== undefined) el.setAttribute(k, v);
    }
    for (const c of kids.flat()) if (c) el.append(c);
    return el;
  };
  const ctx = loadPage(['mqtt'], { document, h, TextEncoder, plugView: {}, refreshPlugSaveBar() {},
    setFieldError() {} });
  Object.assign(ctx, { mqttHintCell: () => h('div', { id: 'mqtt-0-hint' }), mqttUpdateMsg() {},
    renderMqttLine() {}, mqttBindAction: () => null, mqttLinkCell: () => [], mqttLastValue: () => ({}),
    mqttLastValueTitle: () => '', mqttPill: () => h('span') });
  ctx.mqttView.cfg = { limits: {} };
  ctx.mqttView.edit = [ch];
  for (const cell of ctx.mqttCommonCells(ch, 'mqtt-0')) document.body.append(cell);
  return { ctx, document };
}

const kChannel = { id: 'wej', dir: 'in', name: 'Wej', topic: '', field: '', type: 'bool' };

test('the hint appears when the first state with gestures arrives after the draw', () => {
  const { ctx, document } = page(kChannel);
  assert.strictEqual(document.getElementById('mqtt-0-gestures'), null);
  ctx.updateMqttState({ channels: [{ id: 'wej', gestures: true }] });
  const hint = document.getElementById('mqtt-0-gestures');
  assert.strictEqual(hint.textContent, ctx.MQTT_GESTURE_HINT);
});

test('a second state with gestures keeps one hint', () => {
  const { ctx, document } = page(kChannel);
  ctx.updateMqttState({ channels: [{ id: 'wej', gestures: true }] });
  ctx.updateMqttState({ channels: [{ id: 'wej', gestures: true }] });
  assert.strictEqual(document.querySelectorAll('#mqtt-0-gestures').length, 1);
});

test('the hint goes when the state no longer reports gestures', () => {
  const { ctx, document } = page(kChannel);
  ctx.updateMqttState({ channels: [{ id: 'wej', gestures: true }] });
  ctx.updateMqttState({ channels: [{ id: 'wej', gestures: false }] });
  assert.strictEqual(document.getElementById('mqtt-0-gestures'), null);
});
