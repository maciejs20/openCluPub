// Tests of the split between the shared page helpers (web/js/util.js, log.js, memory.js, ota.js) and the product's
// page script web/js/openclu_page.js (Z-927): the shared files name nothing of the product, the names come through
// setPageNames().  Run from the project root: node --test test/web/page_names/page_names_test.js
'use strict';

const test = require('node:test');
const assert = require('node:assert');
const fs = require('node:fs');
const vm = require('node:vm');

// Text of page script `name` of the shared or the product's page directory.
function script(name) {
  const shared = `platform/web/js/${name}.js`;
  return fs.readFileSync(fs.existsSync(shared) ? shared : `web/js/${name}.js`, 'utf8');
}

// Runs the named scripts of web/js in a fresh page without a DOM; returns the context.
function page(names) {
  const ctx = vm.createContext({ matchMedia: () => ({ matches: false, addEventListener() {} }) });
  for (const name of names) vm.runInContext(script(name), ctx);
  return ctx;
}

// The code of a script without its comment lines: comments may say where the product part lives.
function code(name) {
  return script(name).split('\n').filter(l => !l.trim().startsWith('//')).join('\n');
}

test('the shared scripts name nothing of the product', () => {
  const words = ['Grenton', 'grenton', 'CLU', 'Lua', 'moduleSetLocked', 'selectTab', 'TABS', 'RESTART_NAMES',
    'INHIBIT_NAMES', 'POWER_RESULTS', 'WAKE_NAMES', 'MEM_OWNERS', 'onBoardShow', 'plugins', 'telnet', 'SmartPanel'];
  for (const name of ['util', 'log', 'memory']) {
    for (const word of words) assert.strictEqual(code(name).includes(word), false, `${name}: ${word}`);
  }
});

test('without the product a restart reason stays as reported', () => {
  assert.strictEqual(page(['util']).resetName('restart: lua_panic'), 'restart: lua_panic');
});

test('without the product a reset reason keeps its shared name', () => {
  assert.strictEqual(page(['util']).resetName('task watchdog (x)'), 'watchdog zadań (x)');
});

test('the product names every restart reason of its list', () => {
  const list = fs.readFileSync('src/app/platform_lists.h', 'utf8');
  const block = list.slice(list.indexOf('#define PLATFORM_RESTART_REASONS'), list.indexOf('PLATFORM_SOCKET_SERVICES'));
  const ctx = page(['util', 'openclu_page']);
  const known = ['user', 'ota', 'settings', 'heap_low', 'ota_rollback', 'board_function', 'lua_script', 'telnet',
    'net_uplink', 'identity', 'lua_panic'];
  assert.strictEqual(ctx.resetName('restart: lua_panic'), 'restart po awarii Lua (panic)');
  for (const name of known) {
    assert.strictEqual(block.includes(`"${name}"`), true, name);
    assert.notStrictEqual(ctx.resetName(`restart: ${name}`), `restart: ${name}`, name);
  }
});

test('the product names the memory owners, others stay as tagged', () => {
  const ctx = vm.createContext({ matchMedia: () => ({ matches: false, addEventListener() {} }) });
  for (const name of ['util', 'openclu_page']) vm.runInContext(script(name), ctx);
  assert.strictEqual(vm.runInContext('pageNames.owners.telnet24', ctx), 'konsola 24');
  assert.strictEqual(vm.runInContext('pageNames.owners.clu', ctx), 'emulacja CLU');
});

test('the section switch and the section table are in the product script', () => {
  const ctx = page(['util', 'openclu_page']);
  assert.strictEqual(typeof ctx.selectTab, 'function');
  assert.strictEqual(typeof ctx.moduleSetLocked, 'function');
  assert.strictEqual(vm.runInContext('OPENCLU_SECTIONS.length', ctx), 8);
  assert.strictEqual(vm.runInContext('INHIBIT_NAMES.length', ctx), 5);
});
