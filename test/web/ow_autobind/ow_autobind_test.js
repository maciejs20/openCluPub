// Tests of web/js/onewire_bind.js owAutoBindItems (A-131): the attention items of /api/status "onewire"
// new_sensors[] and
// unbound_new[] and new_hubs[] with their exact Polish texts, and owUnbindAllowed (op. 2026-12-02).
// Run from the project root: node --test test/web/ow_autobind/ow_autobind_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// onewire.js in a fresh context (no pending edit: owLineChanged false).
function page() {
  const ctx = loadPage(['onewire', 'onewire_bind']);
  ctx.plugView = { edit: { ow: { add: [] } } };
  return ctx;
}

// The items as plain data of this realm, the action reduced to its label.
function plain(items) {
  return JSON.parse(JSON.stringify(items.map(({ action, ...rest }) => ({ ...rest,
    action: action ? action.label : null }))));
}

test('no fields, empty arrays or no onewire section give no item', () => {
  const ctx = page();
  assert.deepStrictEqual(plain(ctx.owAutoBindItems(undefined)), []);
  assert.deepStrictEqual(plain(ctx.owAutoBindItems({})), []);
  assert.deepStrictEqual(plain(ctx.owAutoBindItems({ new_sensors: [], unbound_new: [], new_sensors_total: 0 })), []);
});

test('one warning per new sensor with the exact title and text', () => {
  const ctx = page();
  const items = ctx.owAutoBindItems({ new_sensors_total: 1,
    new_sensors: [{ rom: '28b4c73bb222074a', hub_sn: 100000002 }] });
  assert.deepStrictEqual(plain(items), [{ level: 'warn',
    title: 'Nowy termometr 28b4c73bb222074a podłączony – wykonaj discovery w projekcie Grenton (Object Manager)',
    text: 'openClu podpiął go do modułu SN 100000002. Ostrzeżenie zniknie, gdy Object Manager wyśle projekt '
      + 'z tym czujnikiem.', action: null }]);
});

test('new sensors beyond the listed ones are counted on the last item', () => {
  const ctx = page();
  const items = ctx.owAutoBindItems({ new_sensors_total: 3,
    new_sensors: [{ rom: '2800000000000001', hub_sn: 5 }, { rom: '2800000000000002', hub_sn: 5 }] });
  assert.strictEqual(items.length, 2);
  assert.strictEqual(items[0].text, 'openClu podpiął go do modułu SN 5. Ostrzeżenie zniknie, gdy Object Manager '
    + 'wyśle projekt z tym czujnikiem.');
  assert.strictEqual(items[1].text, 'openClu podpiął go do modułu SN 5. Ostrzeżenie zniknie, gdy Object Manager '
    + 'wyśle projekt z tym czujnikiem. Kolejne nowe termometry: 1.');
});

test('one warning per unbound thermometer with the reason text', () => {
  const ctx = page();
  const items = ctx.owAutoBindItems({ unbound_new: [
    { rom: '2800000000000001', reason: 'no_hub' }, { rom: '2800000000000002', reason: 'hub_full' },
    { rom: '2800000000000003', reason: 'list_full' }, { rom: '2800000000000004', reason: 'no_memory' }] });
  assert.deepStrictEqual(plain(items), [
    { level: 'warn', title: 'Termometr 2800000000000001 nie został podpięty', action: 'Pokaż termometry',
      text: 'Brak modułu z magistralą 1-Wire, a openClu nie mógł go dodać (stały zestaw modułów płytki): '
        + 'dodaj go na stronie „Moduły”.' },
    { level: 'warn', title: 'Termometr 2800000000000002 nie został podpięty', action: 'Pokaż termometry',
      text: 'Każdy moduł z magistralą 1-Wire ma już 25 czujników: dodaj kolejny na stronie „Moduły”.' },
    { level: 'warn', title: 'Termometr 2800000000000003 nie został podpięty', action: 'Pokaż termometry',
      text: 'Lista modułów jest pełna (160 czujników 1-Wire albo limit modułów płytki).' },
    { level: 'warn', title: 'Termometr 2800000000000004 nie został podpięty', action: 'Pokaż termometry',
      text: 'Brak pamięci na nowy wpis listy modułów.' }]);
});

test('new sensors come before the unbound ones', () => {
  const ctx = page();
  const items = ctx.owAutoBindItems({ new_sensors_total: 1, new_sensors: [{ rom: 'a', hub_sn: 1 }],
    unbound_new: [{ rom: 'b', reason: 'no_hub' }] });
  assert.deepStrictEqual(plain(items).map(i => i.title.slice(0, 15)), ['Nowy termometr ', 'Termometr b nie']);
});

test('a failed save is listed with its reason', () => {
  const ctx = page();
  const o = { unbound_new: [{ rom: '2800000000000009', reason: 'save_failed' }] };
  assert.deepStrictEqual(plain(ctx.owAutoBindItems(o)),
    [{ level: 'warn', title: 'Termometr 2800000000000009 nie został podpięty', action: 'Pokaż termometry',
      text: 'Nie udało się zapisać listy modułów; openClu spróbuje znowu przy następnym skanie.' }]);
});

test('a hub module openClu added gets its own warning first', () => {
  const ctx = page();
  const items = plain(ctx.owAutoBindItems({ new_hubs: [100000002], new_sensors_total: 1,
    new_sensors: [{ rom: '2800000000000001', hub_sn: 100000002 }] }));
  assert.deepStrictEqual(items[0], { level: 'warn', action: null,
    title: 'Nowy moduł 1-Wire 100000002 dodany – wykonaj discovery w projekcie Grenton (Object Manager)',
    text: 'openClu dodał moduł DIGITAL_INPUT_MINI_FM dla nowego termometru. Ostrzeżenie zniknie, gdy Object Manager '
      + 'wyśle projekt z jego czujnikiem.' });
  assert.strictEqual(items.length, 2);
});

test('„Odepnij”: a lost bus thermometer, an MQTT sensor and a binding of this edit; not an answering one', () => {
  const ctx = page();
  const target = 'onewire/28b4c73bb222074a';
  const bus = { bound: { sn: 7, ports: { temp: target } }, sources: [{ target, lost: false }] };
  const lost = { bound: { sn: 7, ports: { temp: target } }, sources: [{ target, lost: true }] };
  const mqtt = { bound: { sn: 8, ports: { temp: 'mqtt/kanal1' } }, sources: [] };
  assert.strictEqual(ctx.owUnbindAllowed(bus), false);
  assert.strictEqual(ctx.owUnbindAllowed(lost), true);
  assert.strictEqual(ctx.owUnbindAllowed(mqtt), true);
  ctx.plugView.edit.ow.add.push({ sn: 7 });
  assert.strictEqual(ctx.owUnbindAllowed(bus), true);
});
