// Tests of web/js/modules.js moduleErrorPlace for the refusal of an answering 1-Wire thermometer (op. 2026-12-02,
// docs/api.md PUT /api/clu/devices): the firmware names the ROM in the message and sends no field, so the page adds no
// module place that could name another row of the edited list.
// Run from the project root: node --test test/web/ow_autobind/ow_remove_error_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

test('no field: no place, the message with the ROM stands alone', () => {
  const ctx = loadPage(['modules']);
  ctx.modulesState = { modules: [{ type: 'DIGITAL_INPUT_MINI_FM', sn: 1 }] };
  assert.strictEqual(ctx.moduleErrorPlace(undefined), '');
  assert.strictEqual(ctx.moduleErrorPlace(''), '');
});

test('a module field still names the module of the edited list', () => {
  const ctx = loadPage(['modules']);
  ctx.modulesState = { modules: [{ type: 'IO_MODULE_DIN_8', sn: 1 }] };
  assert.strictEqual(ctx.moduleErrorPlace('modules[0]'), 'moduł 1');
});
