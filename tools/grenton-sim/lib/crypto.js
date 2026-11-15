'use strict';

// Kryptografia protokołu CLU (docs/grenton.md F-10; DISCOVERY_TFBUS_WIFI.md 3.2):
//  - AES-128-CBC z dopełnieniem PKCS5/PKCS7 (OM: AES/CBC/PKCS5Padding, CLU: własna pętla CBC),
//  - mix: klucz prywatny z bazy cR i 8-znakowego Secret Key (Crypt_genSecretKey),
//  - mangle: przekształcenie losowych danych discovery (Crypt_MangleData).
// Odszyfrowanie zwraca rodzaj błędu, bo CLU rozróżnia złą długość (milczy) od złego
// dopełnienia (odpowiada mimo to – DISCOVERY 3.4), a symulator ma to odwzorować.

const crypto = require('node:crypto');

const BLOCK = 16;
const SECRET_LENGTH = 8;
const SECRET_MIN_CHAR = 0x21;
const SECRET_MAX_CHAR = 0x7e;

function assertKey(buf, what) {
  if (!Buffer.isBuffer(buf) || buf.length !== BLOCK) throw new Error(`${what} must be ${BLOCK} bytes`);
}

/**
 * AES-128-CBC z dopełnieniem PKCS7.
 * @param {Buffer} key
 * @param {Buffer} iv
 * @param {Buffer} plain
 */
function encrypt(key, iv, plain) {
  assertKey(key, 'key');
  assertKey(iv, 'iv');
  const cipher = crypto.createCipheriv('aes-128-cbc', key, iv);
  return Buffer.concat([cipher.update(plain), cipher.final()]);
}

/**
 * AES-128-CBC z ręcznym sprawdzeniem dopełnienia.
 * @returns {{status: 'ok'|'length'|'padding', plain: Buffer}}
 *   'length'  – długość nie jest wielokrotnością bloku (CLU: -1, milczy),
 *   'padding' – złe dopełnienie (CLU: -2/-3); plain = surowe bajty po odszyfrowaniu.
 */
function decrypt(key, iv, data) {
  assertKey(key, 'key');
  assertKey(iv, 'iv');
  if (data.length === 0 || data.length % BLOCK !== 0) return { status: 'length', plain: Buffer.alloc(0) };
  const decipher = crypto.createDecipheriv('aes-128-cbc', key, iv);
  decipher.setAutoPadding(false);
  const raw = Buffer.concat([decipher.update(data), decipher.final()]);
  const pad = raw[raw.length - 1];
  if (pad < 1 || pad > BLOCK) return { status: 'padding', plain: raw };
  for (let i = raw.length - pad; i < raw.length; i++) {
    if (raw[i] !== pad) return { status: 'padding', plain: raw };
  }
  return { status: 'ok', plain: raw.subarray(0, raw.length - pad) };
}

/**
 * Klucz prywatny urządzenia: bajty 0..7 = cR[i] ^ s[i], bajty 8..15 = cR[8+i] ^ s[7-i].
 * Hasło nie jest rozszerzane do 16 B (Crypt_genSecretKey, OM utils.m).
 * @param {Buffer} base cR (16 B)
 * @param {Buffer} secret dokładnie 8 bajtów
 */
function mix(base, secret) {
  assertKey(base, 'mix base');
  if (!Buffer.isBuffer(secret) || secret.length !== SECRET_LENGTH) {
    throw new Error(`secret must be ${SECRET_LENGTH} bytes`);
  }
  const out = Buffer.alloc(BLOCK);
  for (let i = 0; i < SECRET_LENGTH; i++) {
    out[i] = base[i] ^ secret[i];
    out[SECRET_LENGTH + i] = base[SECRET_LENGTH + i] ^ secret[SECRET_LENGTH - 1 - i];
  }
  return out;
}

const toInt8 = (v) => (v << 24) >> 24;

/**
 * Crypt_MangleData / OM utils.G.a(byte[]) na bajtach ze znakiem (int_8 / Java byte):
 *   y[0] = x[0] ^ x[n-1];  y[i] = (1 + y[i-1] % 13) * (1 + x[i] % 19)  (obcięte do 8 bitów)
 * Reszta z dzielenia liczby ujemnej jest ujemna – w JS, C99 i Javie tak samo.
 * @param {Buffer} data
 * @returns {Buffer} nowy bufor tej samej długości
 */
function mangle(data) {
  const n = data.length;
  const out = Buffer.alloc(n);
  if (n === 0) return out;
  const x = (i) => toInt8(data[i]);
  let prev = toInt8(x(0) ^ x(n - 1));
  out[0] = prev & 0xff;
  for (let i = 1; i < n; i++) {
    prev = toInt8((1 + (prev % 13)) * (1 + (x(i) % 19)));
    out[i] = prev & 0xff;
  }
  return out;
}

/**
 * Secret Key z tekstu: dokładnie 8 znaków ASCII 0x21–0x7E (D-12). Tylko ASCII daje te same
 * bajty niezależnie od kodowania platformy, którego używa OM (getBytes()).
 * @param {string} text
 */
function secretFromText(text) {
  if (typeof text !== 'string' || text.length !== SECRET_LENGTH) {
    throw new Error(`Secret Key must have exactly ${SECRET_LENGTH} characters`);
  }
  for (const ch of text) {
    const c = ch.codePointAt(0);
    if (c < SECRET_MIN_CHAR || c > SECRET_MAX_CHAR) throw new Error('Secret Key must be printable ASCII without spaces');
  }
  return Buffer.from(text, 'ascii');
}

module.exports = { BLOCK, SECRET_LENGTH, decrypt, encrypt, mangle, mix, secretFromText, toInt8 };
