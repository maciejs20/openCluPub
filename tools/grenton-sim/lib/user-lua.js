'use strict';

// Syntetyczny user.lua do pomiaru pamięci interpretera (docs/grenton.md, 7.6).
// Same funkcje zwracające stałą – plik ma być duży i poprawny składniowo, bez odwołań do obiektów.

function syntheticUserLua(targetBytes) {
  const size = Number(targetBytes);
  if (!Number.isInteger(size) || size < 1 || size > 2 * 1024 * 1024) {
    throw new Error('rozmiar user.lua musi być z zakresu 1…2 MiB');
  }
  const chunks = [];
  let used = 0;
  let index = 0;
  while (used < size) {
    const line = `function fn_${index}()\n  return ${index}\nend\n`;
    chunks.push(line);
    used += Buffer.byteLength(line);
    index += 1;
  }
  return chunks.join('');
}

module.exports = { syntheticUserLua };
