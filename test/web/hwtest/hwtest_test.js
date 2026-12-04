// Tests of the full hardware test summary on the "Serwis" page (web/js/service.js hwtestSummary, Z-1016): running
// state with the step and progress, done with the verdict, the attention count and the duration, idle empty.
// Run from the project root: node --test test/web/hwtest/hwtest_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// Polish plural of the page (platform util.js plural) for the test context.
function plural(n, one, few, many) {
  if (n === 1) return one;
  const t = n % 10;
  const h = n % 100;
  return t >= 2 && t <= 4 && (h < 12 || h > 14) ? few : many;
}

test('running shows the Polish step name and the progress', () => {
  const ctx = loadPage(['service'], { plural });
  assert.strictEqual(ctx.hwtestSummary({ state: 'running', step: 'flash', progress: 41, results: [] }),
    'Trwa: Pamięć flash (41 %)');
  assert.strictEqual(ctx.hwtestSummary({ state: 'running', step: 'new_step', progress: 0, results: [] }),
    'Trwa: new_step (0 %)');
});

test('done and all passed', () => {
  const ctx = loadPage(['service'], { plural });
  assert.strictEqual(ctx.hwtestSummary({ state: 'done', overall: 'pass', duration_ms: 41600,
    results: [{ status: 'pass' }] }), 'Sprzęt sprawny (42 s).');
});

test('done with rows needing attention', () => {
  const ctx = loadPage(['service'], { plural });
  const rows = [{ status: 'fail' }, { status: 'warn' }, { status: 'pass' }];
  assert.strictEqual(ctx.hwtestSummary({ state: 'done', overall: 'fail', duration_ms: 30000, results: rows }),
    '2 testy wymagają uwagi (30 s).');
  assert.strictEqual(ctx.hwtestSummary({ state: 'done', overall: 'warn', duration_ms: 500, results: [rows[1]] }),
    '1 test wymaga uwagi (1 s).');
});

test('idle gives an empty line', () => {
  const ctx = loadPage(['service'], { plural });
  assert.strictEqual(ctx.hwtestSummary({ state: 'idle', progress: 0, results: [] }), '');
});
