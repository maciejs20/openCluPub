'use strict';

// Klasyfikacja proof discovery (DISC 3.2). Symulator urządzenia składa tylko PROJECT_KEY,
// gdy zna klucz projektu; GRENTON_KEY jest rozpoznawany, bo P-02 sprawdza, czy OM go wysyła.

const { decrypt, encrypt, mangle } = require('./crypto');

function classifyProof({ proof, deviceIv, rand, privateKey, factoryKey }) {
  const expected = encrypt(privateKey, deviceIv, mangle(rand));
  if (expected.length === proof.length && expected.equals(proof)) return 'PROJECT_KEY';
  const opened = decrypt(factoryKey, deviceIv, proof);
  if (opened.status === 'ok' && opened.plain.equals(mangle(mangle(rand)))) return 'GRENTON_KEY';
  return 'NONE';
}

module.exports = { classifyProof };
