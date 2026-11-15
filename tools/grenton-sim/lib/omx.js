'use strict';

// Interfejsy OM (D-16). Komentarze XML znikają przed analizą – elementy w nich
// nie są częścią urządzenia (F-02: liczą się tylko aktywne cechy, metody i zdarzenia).

function decodeXml(text) {
  return text.replace(/&(#x?[0-9a-fA-F]+|[a-zA-Z]+);/g, (all, entity) => {
    if (entity[0] === '#') {
      const code = entity[1] === 'x' || entity[1] === 'X'
        ? Number.parseInt(entity.slice(2), 16)
        : Number.parseInt(entity.slice(1), 10);
      return Number.isFinite(code) ? String.fromCodePoint(code) : all;
    }
    return { amp: '&', lt: '<', gt: '>', quot: '"', apos: "'" }[entity] ?? all;
  });
}

function stripComments(text) {
  const out = [];
  let cursor = 0;
  while (cursor < text.length) {
    const start = text.indexOf('<!--', cursor);
    if (start < 0) {
      out.push(text.slice(cursor));
      break;
    }
    out.push(text.slice(cursor, start));
    const end = text.indexOf('-->', start + 4);
    if (end < 0) throw new Error('niedomknięty komentarz XML');
    cursor = end + 3;
  }
  return out.join('');
}

function parseXml(text) {
  const src = stripComments(String(text).replace(/^\uFEFF/, ''));
  let cursor = 0;

  function skipSpace() {
    while (cursor < src.length && /\s/.test(src[cursor])) cursor += 1;
  }

  function readName() {
    const start = cursor;
    while (cursor < src.length && /[A-Za-z0-9_:.?-]/.test(src[cursor])) cursor += 1;
    if (start === cursor) throw new Error(`oczekiwano nazwy XML przy ${cursor}`);
    return src.slice(start, cursor);
  }

  function parseNodes() {
    const nodes = [];
    while (cursor < src.length) {
      skipSpace();
      if (cursor >= src.length || src.startsWith('</', cursor)) break;
      if (src[cursor] !== '<') {
        const start = cursor;
        while (cursor < src.length && src[cursor] !== '<') cursor += 1;
        continue;
      }
      if (src.startsWith('<?', cursor) || src.startsWith('<!', cursor)) {
        const end = src.indexOf('>', cursor);
        if (end < 0) throw new Error('niedomknięta deklaracja XML');
        cursor = end + 1;
        continue;
      }
      nodes.push(parseElement());
    }
    return nodes;
  }

  function parseElement() {
    cursor += 1;
    const name = readName();
    const attrs = {};
    while (true) {
      skipSpace();
      if (src.startsWith('/>', cursor)) {
        cursor += 2;
        return { name, attrs, children: [] };
      }
      if (src[cursor] === '>') {
        cursor += 1;
        break;
      }
      const key = readName();
      skipSpace();
      if (src[cursor] !== '=') throw new Error(`atrybut ${key} bez wartości`);
      cursor += 1;
      skipSpace();
      const quote = src[cursor];
      if (quote !== '"' && quote !== "'") throw new Error(`atrybut ${key} bez cudzysłowu`);
      cursor += 1;
      const end = src.indexOf(quote, cursor);
      if (end < 0) throw new Error(`niedomknięty atrybut ${key}`);
      attrs[key] = decodeXml(src.slice(cursor, end));
      cursor = end + 1;
    }
    const children = parseNodes();
    skipSpace();
    if (!src.startsWith('</', cursor)) throw new Error(`brak domknięcia <${name}>`);
    cursor += 2;
    const close = readName();
    if (close !== name) throw new Error(`domknięto <${close}> zamiast <${name}>`);
    skipSpace();
    if (src[cursor] !== '>') throw new Error(`brak > po </${name}`);
    cursor += 1;
    return { name, attrs, children };
  }

  const nodes = parseNodes();
  const root = nodes.find((node) => node.name);
  if (!root) throw new Error('brak elementu głównego');
  return root;
}

function elements(node, name) {
  return (node.children || []).filter((child) => child.name === name);
}

function first(node, name) {
  return elements(node, name)[0] || null;
}

function hintPl(node) {
  const hint = elements(node, 'hint').find((item) => item.attrs.lang === 'pl');
  return hint ? hint.attrs.value || '' : '';
}

function numberAttr(attrs, key) {
  if (attrs[key] === undefined) return null;
  const value = Number(attrs[key]);
  if (!Number.isInteger(value)) throw new Error(`${key} nie jest liczbą całkowitą`);
  return value;
}

function flags(attrs) {
  return { canGet: attrs.get === 'true', canSet: attrs.set === 'true' };
}

function readInterface(node) {
  // Plik obiektu wirtualnego (object_timer_v1.xml) trzyma cechy wprost pod korzeniem.
  const iface = first(node, 'interface') || node;
  const features = elements(first(iface, 'features') || { children: [] }, 'feature').map((feature) => ({
    index: numberAttr(feature.attrs, 'index'),
    name: feature.attrs.name,
    valueType: feature.attrs.type || '',
    unit: feature.attrs.unit || '',
    range: feature.attrs.range || '',
    ...flags(feature.attrs),
    hintPl: hintPl(feature),
  }));
  const methods = elements(first(iface, 'methods') || { children: [] }, 'method').map((method) => ({
    index: numberAttr(method.attrs, 'index'),
    name: method.attrs.name,
    call: method.attrs.call || '',
    // set_value: the XML set= attribute as a number; -1 when absent or non-numeric (F-79).
    // OM uses execute(<index>, <set_value>) for LED methods that carry a numeric set=.
    // Other methods use set="true"/"false" as a boolean capability flag; those are -1.
    set_value: (function(raw) {
      if (raw === undefined || raw === 'true' || raw === 'false') return -1;
      const n = Number(raw);
      return Number.isNaN(n) ? -1 : n;
    }(method.attrs.set)),
    hintPl: hintPl(method),
  }));
  const events = elements(first(iface, 'events') || { children: [] }, 'event').map((event) => ({
    address: numberAttr(event.attrs, 'address'),
    name: event.attrs.name,
    hintPl: hintPl(event),
  }));
  return { features, methods, events };
}

function parseInterfaceFile(xml, fileName = '') {
  const root = parseXml(xml);
  if (root.name === 'CLU') {
    const face = readInterface(root);
    return {
      kind: 'clu',
      fileName,
      typeName: root.attrs.typeName || '',
      firmwareType: root.attrs.firmwareType || '',
      firmwareVersion: root.attrs.firmwareVersion || '',
      hardwareType: root.attrs.hardwareType || '',
      hardwareVersion: root.attrs.hardwareVersion || '',
      ...face,
      virtualObjects: elements(first(root, 'objects') || { children: [] }, 'object').map((object) => ({
        name: object.attrs.name,
        maxInstances: numberAttr(object.attrs, 'maxInstances'),
        version: object.attrs.version || '',
      })),
      constraints: elements(first(root, 'modulesVersionConstraints') || { children: [] }, 'module').map((item) => ({
        type: item.attrs.type,
        version: item.attrs.version,
      })),
      options: elements(first(root, 'options') || { children: [] }, 'option').map((item) => ({
        name: item.attrs.name,
        value: item.attrs.value,
      })),
    };
  }
  if (root.name === 'module') {
    return {
      kind: 'module',
      fileName,
      name: root.attrs.name || '',
      typeId: root.attrs.typeId || '',
      firmwares: elements(root, 'firmware').map((firmware) => ({
        fwType: firmware.attrs.typeId || '',
        fwApiVer: firmware.attrs.version || '',
        objects: elements(firmware, 'object').map((object) => ({
          classId: numberAttr(object.attrs, 'class'),
          count: numberAttr(object.attrs, 'count'),
          name: object.attrs.name || '',
          direction: object.attrs.type || '',
          ...readInterface(object),
        })),
      })),
    };
  }
  if (root.name === 'object') {
    return {
      kind: 'object',
      fileName,
      classId: numberAttr(root.attrs, 'class'),
      name: root.attrs.name || '',
      version: root.attrs.version || '',
      ...readInterface(root),
    };
  }
  throw new Error(`nieobsługiwany korzeń XML <${root.name}>`);
}

module.exports = { parseInterfaceFile, parseXml, stripComments };
