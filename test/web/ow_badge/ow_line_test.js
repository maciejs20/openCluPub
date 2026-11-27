// Tests of web/js/onewire.js owLine: the whole drawn line of a thermometer is pinned with the correction columns off
// and on (an entry with a, b and the switch, plus the remove button), so splitting the function keeps its DOM.
// Run from the project root: node --test test/web/ow_badge/ow_line_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { makeDocument } = require('../../../platform/test/web/support/fake_dom');
const { loadPage } = require('../support/page_load');

const kLine = { key: '28b4c73bb222074a', rom: '28b4c73bb222074a', family: 'ds18b20', sn: 4021,
  source: { kind: 'mqtt', id: 'kanal1', topic: '/kc868/temps/28b4c73bb222074a', has_value: false } };

// onewire.js with the module-list helpers of a line stubbed and `h` building fake elements.
function page() {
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
  const ctx = loadPage(['onewire'], { document, h, tableRow: el => el,
    connOwState: () => ({ led: 'ok', text: 'odczyt', isNew: false, warn: false }), oneWireView: {}, plugView: {} });
  Object.assign(ctx, { owObjectCell: () => h('i', { text: 'obj' }), owAction: () => h('i', { text: 'act' }),
    owLineChanged: () => true });
  return ctx;
}

// The element tree as plain data: tag, sorted attributes, own text, checked state and children.
function tree(el) {
  const attrs = Object.fromEntries([...el.attrs.entries()].sort());
  return { tag: el.tagName, attrs, text: el.text, checked: el.checked, kids: el.children.map(tree) };
}

// Leaf element description for the expected trees.
function leaf(tag, attrs, text = '', kids = [], checked = false) {
  return { tag, attrs, text, checked, kids };
}

// The cells every line has, around the optional correction cell.
function cells(cal) {
  return [
    leaf('SPAN', { class: 'tl-term', title: 'DS18B20 · SN wg CLU 4021' }, '', [
      leaf('B', { class: 'mono', translate: 'no' }, kLine.rom),
      leaf('SPAN', { class: 'tag ow-src', title: 'temat ' + kLine.source.topic, translate: 'no' }, 'MQTT: kanal1')]),
    leaf('SPAN', { class: 'tl-mode', title: 'temat ' + kLine.source.topic }, 'brak wiadomości MQTT'),
    leaf('SPAN', { class: 'tl-om' }, '', [leaf('I', {}, 'obj')]),
    leaf('SPAN', { class: 'tl-st', title: 'odczyt' }, '', [leaf('SPAN', { 'aria-hidden': 'true', class: 'led ok' }),
      leaf('SPAN', { class: 'tl-val' }, 'odczyt')]),
    ...(cal ? [cal] : []),
    leaf('SPAN', { class: 'tl-act pl-act' }, '', [leaf('I', {}, 'act')])];
}

test('a thermometer line without the correction columns', () => {
  const ctx = page();
  const got = tree(ctx.owLine(kLine, false));
  assert.deepStrictEqual(got, leaf('DIV', { class: 'tline ow changed', 'data-ow': kLine.key }, '', cells(null)));
});

test('a thermometer line with its correction entry', () => {
  const ctx = page();
  // The firmware ranges the page reads from GET /api/plugins/onewire/calibration (sensor_calibration.h).
  ctx.owCal.cfg = { a_min: 0.5, a_max: 1.5, b_min: -10, b_max: 10 };
  ctx.owCal.edit = [{ id: kLine.rom, a: 1.1, b: -0.5, enabled: true }];
  const got = tree(ctx.owLine(kLine, true));
  const num = (n, v, label) => leaf('INPUT', { 'aria-label': label + kLine.rom, class: 'mono',
    'data-field': `items[0].${n}`, inputmode: 'decimal', max: n === 'a' ? '1.5' : '10', min: n === 'a' ? '0.5' : '-10',
    step: 'any', type: 'number', value: v });
  const cal = leaf('SPAN', { class: 'tl-cal' }, '', [
    num('a', '1.1', 'Współczynnik a czujnika '), num('b', '-0.5', 'Przesunięcie b czujnika '),
    leaf('LABEL', { class: 'switch' }, '', [leaf('INPUT', { 'aria-label': 'Korekta czujnika ' + kLine.rom +
      ' włączona', 'data-field': 'items[0].enabled', role: 'switch', type: 'checkbox' }, '', [], true)]),
    leaf('BUTTON', { 'aria-label': 'Usuń korektę czujnika ' + kLine.rom, class: 'quiet mq-btn needs-auth',
      title: 'Usuń korektę', type: 'button' }, '×')]);
  assert.deepStrictEqual(got, leaf('DIV', { class: 'tline ow cal changed', 'data-ow': kLine.key }, '', cells(cal)));
});
