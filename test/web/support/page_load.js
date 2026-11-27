// Loads openClu page scripts (web/js/<name>.js) into a fresh vm context for the page tests in test/web/*/: the
// page-start hook is a no-op and the caller adds the globals the scripts call (api, toast, document, ...).
'use strict';

const fs = require('node:fs');
const vm = require('node:vm');

// Scripts that belong to a page script and are loaded with it (settings.js calls into them).
const kCompanions = { settings: ['settings_tabs', 'clu_sn'] };

// Runs web/js/<name>.js files (and their companions) in a new context with `globals` and returns the context.
function loadPage(names, globals = {}) {
  const ctx = vm.createContext({ onPageStart() {}, console, ...globals });
  const all = names.flatMap(name => [name, ...(kCompanions[name] || [])]);
  for (const name of all) vm.runInContext(fs.readFileSync(`web/js/${name}.js`, 'utf8'), ctx);
  return ctx;
}

module.exports = { loadPage };
