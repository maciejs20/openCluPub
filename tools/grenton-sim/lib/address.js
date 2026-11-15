'use strict';

// Adresy, na które wolno wysłać discovery. Rozgłoszenie ogłusza CLU w sieci (F-13a, D-21),
// więc om-sim i probe przyjmują wyłącznie unicast IPv4.

function parseIpv4(text) {
  if (typeof text !== 'string') return null;
  const match = /^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$/.exec(text);
  if (!match) return null;
  const parts = match.slice(1).map((part) => Number(part));
  if (parts.some((part) => part > 255)) return null;
  return parts;
}

function formatIpv4(parts) {
  return parts.join('.');
}

/**
 * @param {string} text
 * @returns {string} ten sam adres, gdy jest unicastem
 */
function assertUnicastIpv4(text) {
  const parts = parseIpv4(text);
  if (!parts) throw new Error(`adres ${text || '(pusty)'} nie jest IPv4`);
  const address = formatIpv4(parts);
  if (parts[0] === 0 || parts[0] >= 224 || parts[3] === 255) {
    throw new Error(`odmowa: ${address} jest rozgłoszeniem albo multicastem (D-21 – discovery tylko na adres)`);
  }
  return address;
}

function formatMac(mac) {
  if (!Buffer.isBuffer(mac) || mac.length !== 6) throw new Error('MAC must be 6 bytes');
  return [...mac].map((byte) => byte.toString(16).padStart(2, '0')).join(':');
}

function formatMacPlain(mac) {
  return formatMac(mac).replaceAll(':', '');
}

function parseMac(text) {
  const hex = String(text).trim().toLowerCase().replaceAll(':', '').replaceAll('-', '');
  if (!/^[0-9a-f]{12}$/.test(hex)) throw new Error('MAC musi mieć 6 bajtów (aa:bb:cc:dd:ee:ff)');
  return Buffer.from(hex, 'hex');
}

function parseSn(text) {
  const raw = String(text).trim().toLowerCase();
  const value = raw.startsWith('0x') ? Number.parseInt(raw.slice(2), 16) : Number.parseInt(raw, 10);
  if (!Number.isInteger(value) || value < 1 || value > 0x7fffffff) {
    throw new Error('SN musi być z zakresu 1…0x7FFFFFFF');
  }
  return value;
}

module.exports = {
  assertUnicastIpv4,
  formatIpv4,
  formatMac,
  formatMacPlain,
  parseIpv4,
  parseMac,
  parseSn,
};
