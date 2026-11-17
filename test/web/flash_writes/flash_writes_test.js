// Tests of the flash write lines of the "RAM i PSRAM" card in web/js/status.js (renderFlashWrites): the total line
// "Zapisy na flash: N op., X kB od startu", one row per writer, hidden without flash_writes, last values kept on a
// busy result.
// Run from the project root: node --test test/web/flash_writes/flash_writes_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// A flash_writes object as espPlatform 0.19.0 fill() writes it (docs/contract.md section 22).
const FW = {
  total_bytes: 3072, total_ops: 3, full: false, lost: 0,
  writers: [{ name: 'settings', ops: 2, bytes: 2560, last_ms: 7000 },
    { name: 'clu_files', ops: 1, bytes: 512, last_ms: 900 }],
};

// The status page with stand-ins for the DOM helpers renderFlashWrites uses; returns the context, the elements and
// the texts set by id.
function page() {
  const els = new Map();
  const texts = new Map();
  // One element per selector, recording its children.
  const el = sel => {
    if (!els.has(sel)) els.set(sel, { hidden: false, children: [], replaceChildren(...c) { this.children = c; } });
    return els.get(sel);
  };
  const ctx = loadPage(['status'], {
    $: el,
    setText(id, t) { texts.set(id, t); },
    h: (tag, attrs, ...children) => ({ tag, attrs, children }),
    nf: (v, digits) => v.toFixed(digits).replace('.', ','),
  });
  return { ctx, el, texts };
}

// Texts of the writer rows as "<name> | <detail>".
function rows(el) {
  return el('#flash-writes-rows').children.map(r => `${r.children[0].attrs.text} | ${r.children[1].attrs.text}`);
}

test('the total line and one row per writer', () => {
  const { ctx, el, texts } = page();
  ctx.renderFlashWrites(FW);
  assert.strictEqual(el('#flash-writes').hidden, false);
  assert.strictEqual(texts.get('flash-writes-total'), 'Zapisy na flash: 3 op., 3,0 kB od startu');
  assert.deepStrictEqual(rows(el), ['settings | 2 op., 2,5 kB', 'clu_files | 1 op., 0,5 kB']);
});

test('no writes yet: zero line and no rows', () => {
  const { ctx, el, texts } = page();
  ctx.renderFlashWrites({ total_bytes: 0, total_ops: 0, writers: [], full: false, lost: 0 });
  assert.strictEqual(texts.get('flash-writes-total'), 'Zapisy na flash: 0 op., 0,0 kB od startu');
  assert.deepStrictEqual(rows(el), []);
});

test('hidden when the reply has no flash_writes', () => {
  const { ctx, el } = page();
  ctx.renderFlashWrites(FW);
  ctx.renderFlashWrites(undefined);
  assert.strictEqual(el('#flash-writes').hidden, true);
});

test('a busy result keeps the last values', () => {
  const { ctx, el, texts } = page();
  ctx.renderFlashWrites(FW);
  ctx.renderFlashWrites({ busy: true, lost: 1 });
  assert.strictEqual(el('#flash-writes').hidden, false);
  assert.strictEqual(texts.get('flash-writes-total'), 'Zapisy na flash: 3 op., 3,0 kB od startu');
  assert.strictEqual(rows(el).length, 2);
});
