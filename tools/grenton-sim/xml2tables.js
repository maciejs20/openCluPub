#!/usr/bin/env node
'use strict';

// Purpose: D-16 entry point, same as `grenton-sim xml2tables`: node tools/grenton-sim/xml2tables.js <xml|dir>

const path = require('node:path');

process.argv.splice(2, 0, 'xml2tables');
require(path.join(__dirname, 'bin', 'grenton-sim.js'));
