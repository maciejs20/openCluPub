#!/usr/bin/env node
'use strict';

// Odczyt stałych fabrycznych Grentona z Object Managera i zapis do src/app/grenton_secrets.h
// (docs/grenton.md, D-12, F-07). Logika w lib/factory-constants.js; ten plik zostaje pod
// ścieżką podaną w dokumentacji i w grenton_secrets.h.example.
//
// Użycie: node tools/grenton-sim/extract-constants.js <com.grenton.om_*.jar> [grenton_secrets.h]

const { runExtractConstants } = require('./lib/factory-constants');

const code = runExtractConstants(process.argv.slice(2), process.stdout, process.stderr);
process.exitCode = code;
