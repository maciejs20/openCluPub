'use strict';

// Minimalny czytnik plików klas Javy: pula stałych, odwołania do pól i kod <clinit>.
// Służy do odczytu tablic byte[] z interfejsu com.grenton.om.m (stałe fabryczne Grentona).
// Kod bajtowy jest WYKONYWANY na prostym stosie – obsługiwane są tylko instrukcje budujące
// tablice (newarray/dup/push/bastore/putstatic); fragment z czymkolwiek innym jest pomijany
// do najbliższego putstatic, a pole w nim przypisane – odrzucane (nie zgadujemy wartości).

const CLASS_MAGIC = 0xcafebabe;
const OP = Object.freeze({
  ICONST_M1: 0x02,
  ICONST_5: 0x08,
  BIPUSH: 0x10,
  SIPUSH: 0x11,
  BASTORE: 0x54,
  DUP: 0x59,
  RETURN: 0xb1,
  PUTSTATIC: 0xb3,
  NEWARRAY: 0xbc,
});
const T_BYTE = 8;

// Długości instrukcji, które mogą wystąpić w <clinit> interfejsu ze stałymi. Instrukcja spoza
// listy przerywa analizę błędem – lepiej odmówić niż źle policzyć przesunięcia.
const INSTRUCTION_SIZE = {
  0x01: 1, 0x02: 1, 0x03: 1, 0x04: 1, 0x05: 1, 0x06: 1, 0x07: 1, 0x08: 1, 0x09: 1, 0x0a: 1,
  0x0b: 1, 0x0c: 1, 0x0d: 1, 0x0e: 1, 0x0f: 1, 0x10: 2, 0x11: 3, 0x12: 2, 0x13: 3, 0x14: 3,
  0x4f: 1, 0x50: 1, 0x51: 1, 0x52: 1, 0x53: 1, 0x54: 1, 0x55: 1, 0x56: 1, 0x57: 1, 0x59: 1,
  0x5a: 1, 0x5b: 1, 0x5c: 1, 0xb1: 1, 0xb2: 3, 0xb3: 3, 0xb6: 3, 0xb7: 3, 0xb8: 3, 0xb9: 5,
  0xba: 5, 0xbb: 3, 0xbc: 2, 0xbd: 3, 0xc0: 3,
};

/**
 * @param {Buffer} b treść pliku .class
 * @returns {{clinit: Buffer|null, fieldRef: (index: number) => {owner: string, name: string, desc: string}}}
 */
function parseClass(b) {
  if (b.length < 10 || b.readUInt32BE(0) !== CLASS_MAGIC) throw new Error('not a Java class file');
  const cp = [null];
  const count = b.readUInt16BE(8);
  let p = 10;
  for (let i = 1; i < count; i++) {
    const tag = b[p];
    p += 1;
    switch (tag) {
      case 1: {
        const length = b.readUInt16BE(p);
        cp[i] = { tag, s: b.toString('utf8', p + 2, p + 2 + length) };
        p += 2 + length;
        break;
      }
      case 3: case 4:
        cp[i] = { tag };
        p += 4;
        break;
      case 5: case 6: // long/double zajmują dwa wpisy puli
        cp[i] = { tag };
        p += 8;
        i += 1;
        break;
      case 7: case 8: case 16: case 19: case 20:
        cp[i] = { tag, x: b.readUInt16BE(p) };
        p += 2;
        break;
      case 9: case 10: case 11: case 12: case 17: case 18:
        cp[i] = { tag, x: b.readUInt16BE(p), y: b.readUInt16BE(p + 2) };
        p += 4;
        break;
      case 15:
        cp[i] = { tag };
        p += 3;
        break;
      default:
        throw new Error(`unknown constant pool tag ${tag}`);
    }
  }
  const utf = (i) => (cp[i] ? cp[i].s : undefined);
  const fieldRef = (i) => {
    const ref = cp[i];
    if (!ref || ref.tag !== 9) throw new Error(`constant ${i} is not a field reference`);
    const nameAndType = cp[ref.y];
    return { owner: utf(cp[ref.x].x), name: utf(nameAndType.x), desc: utf(nameAndType.y) };
  };

  p += 6; // access_flags, this_class, super_class
  p += 2 + b.readUInt16BE(p) * 2; // interfejsy
  const walkMembers = (wantCode) => {
    const members = b.readUInt16BE(p);
    p += 2;
    let code = null;
    for (let i = 0; i < members; i++) {
      const name = utf(b.readUInt16BE(p + 2));
      const attributes = b.readUInt16BE(p + 6);
      p += 8;
      for (let k = 0; k < attributes; k++) {
        const attributeName = utf(b.readUInt16BE(p));
        const length = b.readUInt32BE(p + 2);
        if (wantCode && name === '<clinit>' && attributeName === 'Code') {
          const codeLength = b.readUInt32BE(p + 10);
          code = b.subarray(p + 14, p + 14 + codeLength);
        }
        p += 6 + length;
      }
    }
    return code;
  };
  walkMembers(false); // pola
  const clinit = walkMembers(true);
  return { clinit, fieldRef };
}

function skipToPutstatic(code, i) {
  while (i < code.length && code[i] !== OP.PUTSTATIC) {
    if (code[i] === OP.RETURN) return code.length;
    const size = INSTRUCTION_SIZE[code[i]];
    if (!size) throw new Error(`unsupported opcode 0x${code[i].toString(16)} in <clinit>`);
    i += size;
  }
  return i;
}

/**
 * Wartości statycznych pól byte[] przypisanych w <clinit>.
 * @param {{clinit: Buffer, fieldRef: Function}} classInfo
 * @param {string} owner np. 'com/grenton/om/m'
 * @param {string[]} fieldNames
 * @returns {Map<string, Buffer>} tylko pola, które dało się jednoznacznie odtworzyć
 */
function extractStaticByteArrays(classInfo, owner, fieldNames) {
  const { clinit, fieldRef } = classInfo;
  if (!clinit) throw new Error('class has no static initializer');
  const wanted = new Set(fieldNames);
  const result = new Map();
  let stack = [];
  let i = 0;
  while (i < clinit.length) {
    const op = clinit[i];
    if (op === OP.RETURN) break;
    if (op >= OP.ICONST_M1 && op <= OP.ICONST_5) {
      stack.push(op - 0x03);
      i += 1;
    } else if (op === OP.BIPUSH) {
      stack.push(clinit.readInt8(i + 1));
      i += 2;
    } else if (op === OP.SIPUSH) {
      stack.push(clinit.readInt16BE(i + 1));
      i += 3;
    } else if (op === OP.NEWARRAY && clinit[i + 1] === T_BYTE) {
      stack.push(new Int8Array(stack.pop()));
      i += 2;
    } else if (op === OP.DUP) {
      stack.push(stack[stack.length - 1]);
      i += 1;
    } else if (op === OP.BASTORE) {
      const value = stack.pop();
      const index = stack.pop();
      const array = stack.pop();
      if (!(array instanceof Int8Array) || !Number.isInteger(index) || index < 0 || index >= array.length) {
        throw new Error('unexpected bastore operands');
      }
      array[index] = value;
      i += 1;
    } else if (op === OP.PUTSTATIC) {
      const ref = fieldRef(clinit.readUInt16BE(i + 1));
      const value = stack.pop();
      if (ref.owner === owner && wanted.has(ref.name)) {
        if (ref.desc !== '[B' || !(value instanceof Int8Array)) throw new Error(`${ref.name} is not a byte[] literal`);
        result.set(ref.name, Buffer.from(value.buffer.slice(0)));
      }
      stack = [];
      i += 3;
    } else {
      // Fragment inicjalizujący inne pole – przewijamy do jego putstatic. Gdyby to było
      // jedno z naszych pól, putstatic dostanie null i zgłosi błąd powyżej.
      stack = [null];
      i = skipToPutstatic(clinit, i);
    }
  }
  return result;
}

module.exports = { parseClass, extractStaticByteArrays };
