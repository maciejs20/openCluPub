// Loads openClu page scripts (web/js/<name>.js) into a fresh vm context for the page tests in test/web/*/: the
// page-start hook is a no-op and the caller adds the globals the scripts call (api, toast, document, ...).
'use strict';

const fs = require('node:fs');
const vm = require('node:vm');

// Runs web/js/<name>.js files in a new context with `globals` and returns the context.
function loadPage(names, globals = {}) {
  const ctx = vm.createContext({ onPageStart() {}, console, ...globals });
  for (const name of names) vm.runInContext(fs.readFileSync(`web/js/${name}.js`, 'utf8'), ctx);
  return ctx;
}

module.exports = { loadPage };
