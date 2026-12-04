// Tests of the task grouping of the „Procesor” card in web/js/status.js (cpuTaskGroups, Z-1011): each task under
// the core it is pinned to, tasks without affinity in their own group, order by load kept, empty groups left out.
// Run from the project root: node --test test/web/cpu_tasks/cpu_tasks_test.js
'use strict';

const assert = require('node:assert');
const test = require('node:test');
const { loadPage } = require('../support/page_load');

// The task list of the KC868-A8 screenshot of 2026-12-02, sorted by load as the firmware sends it.
const TASKS = [
  { name: 'IDLE1', core: 1, permille: 812 }, { name: 'IDLE0', core: 0, permille: 577 },
  { name: 'cluplug', core: 0, permille: 161 }, { name: 'loopTask', core: 1, permille: 117 },
  { name: 'clu', core: 1, permille: 70 }, { name: 'emac_rx', core: -1, permille: 4 },
];

// Group titles with their task names, e.g. "Rdzeń 0: IDLE0, cluplug" (a plain array: the page runs in another
// context, whose arrays deepStrictEqual does not take as equal).
function summary(groups) {
  return Array.from(groups, g => `${g.title}: ${g.tasks.map(t => t.name).join(', ')}`);
}

test('tasks under their own core, unpinned ones last', () => {
  const ctx = loadPage(['status'], {});
  assert.deepStrictEqual(summary(ctx.cpuTaskGroups(TASKS)), [
    'Rdzeń 0: IDLE0, cluplug', 'Rdzeń 1: IDLE1, loopTask, clu', 'Dowolny rdzeń: emac_rx']);
});

test('empty groups are left out', () => {
  const ctx = loadPage(['status'], {});
  assert.deepStrictEqual(summary(ctx.cpuTaskGroups([{ name: 'net', core: 0, permille: 7 }])), ['Rdzeń 0: net']);
  assert.strictEqual(ctx.cpuTaskGroups([]).length, 0);
});
