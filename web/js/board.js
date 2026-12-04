// "Płytka" page and the board parts of "Przegląd": the rating plate (image, chip, flash, PSRAM, OTA, file
// system, feature chips, boot checks), the capacity of the board limits, the "Płytka" overview pane and the
// attention items of the boot checks, limits and pin resources.  Data: /api/status "board" and "board_resources"
// (docs/api.md, "Płytka – stan", "Zasoby płytki").
// The bus form also holds the I2C card (board bus with its devices, own I2C buses, PCF857x expanders; 0.2.44) and the
// I2C scan pane takes the bus to scan.  RS485 bus cards (0.2.54) sit after the 1-Wire cards in the same form.
// Which optional controls the page shows is decided once per connection in
// boot.js (applyBoard).
// ---------------------------------------------------------------- board

// Feature chips of the plate in display order: [feature name, Polish label].  The names are those of firmware
// kFeatureNames (lib/core/board_spec board_status.cpp, board::kFeatures fields).  "eth" is not a feature name:
// it comes from board.net.uplinks (boardFeatures).
var FEATURE_CHIPS = [['display', 'Ekran'], ['touch', 'Dotyk'], ['smartpanel', 'SmartPanel'], ['wifi', 'Wi-Fi'],
  ['eth', 'Ethernet'], ['mqtt_tls', 'MQTT TLS'], ['onewire', '1-Wire'], ['rs485', 'RS485'], ['modbus', 'Modbus'],
  ['i2c_expander', 'Ekspandery I2C'], ['adc_value', 'Wejścia analogowe'], ['rtc', 'Zegar RTC'],
  ['eth_spi', 'Ethernet SPI (W5500)'], ['usb_console', 'Dziennik na USB-C'],
  ['oled_service', 'Ekran serwisowy OLED']];

// Capacity rows in display order: [limit key, Polish name, value in bytes].
var LIMIT_ROWS = [['modules', 'Moduły TF-Bus'], ['object_slots', 'Obiekty'], ['lua_heap', 'Sterta Lua', true],
  ['sensors', 'Czujniki 1-Wire'], ['coroutines', 'Korutyny'], ['mqtt_channels', 'Kanały MQTT'],
  ['modbus_channels', 'Kanały Modbus'], ['devices_json', 'Lista modułów (devices.json)', true]];

// Bus limits of the one summary line: [limit key, Polish name].
var BUS_LIMITS = [['uart', 'UART'], ['onewire', '1-Wire'], ['i2c', 'I2C']];
// Board feature each bus kind needs: a limit of a kind the image does not have is not shown (the gatealarm image has
// no RS485, 1-Wire or expander buses although the board offers them).
var BUS_FEATURE = { uart: 'rs485', onewire: 'onewire', i2c: 'i2c_expander' };

// Share of a limit from which it counts as nearly full (warning row; the attention item is the firmware fault
// board.limitNearFull, 1.21.0).
var LIMIT_WARN_RATIO = 0.85;

// Chip family names of board.chip.
var CHIP_NAMES = { esp32: 'ESP32', esp32s3: 'ESP32-S3', esp32p4: 'ESP32-P4' };

// Board features plus "eth" when the board has an Ethernet uplink; [] without a board.
function boardFeatures(b) {
  if (!b) return [];
  const f = (b.features || []).slice();
  if (b.net && (b.net.uplinks || []).includes('eth')) f.push('eth');
  return f;
}

// Polish name of the network the board `b` joins as a client, from board.net.uplinks: "Wi-Fi", "Ethernet" or
// "Ethernet albo Wi-Fi" ("auto" or both uplinks); "Wi-Fi" before the first status (the uplinks default).
function boardNetName(b) {
  const up = (b && b.net && b.net.uplinks) || ['wifi'];
  const wifi = up.some(u => u === 'wifi' || u === 'auto');
  const eth = up.some(u => u === 'eth' || u === 'auto');
  if (wifi && eth) return 'Ethernet albo Wi-Fi';
  return wifi ? 'Wi-Fi' : 'Ethernet';
}

// Whole megabytes as Polish text ("16 MB").
function fmtMb(bytes) {
  return nf(bytes / 1048576) + '\u00a0MB';
}

// Chip text of the plate: "ESP32-S3", the classic ESP32 with its major revision ("ESP32 (rev 3)", from
// hw.chip_rev = major × 100 + minor).
function chipText(chip, rev) {
  const name = CHIP_NAMES[chip] || chip || '–';
  return chip === 'esp32' && rev !== undefined ? `${name} (rev ${Math.floor(rev / 100)})` : name;
}

// Attention item of one boot check (level, title, text), or null for an id the page does not know. `suggest_env` adds
// the image to flash; it may be null.
function checkItem(c, b) {
  const env = b.env || '–';
  const fl = b.flash || {};
  const sug = c.suggest_env;
  const level = c.level === 'error' ? 'err' : 'warn';
  const action = { label: 'Płytka', run: () => selectTab('board') };
  if (c.id === 'flash_smaller_than_variant') {
    return { level, title: 'Obraz dla większej pamięci flash', action,
      text: `Obraz ${env} (${fmtMb(fl.build)}) działa na układzie z ${fmtMb(fl.chip)} flash. ` +
        'System plików i zrzut pamięci nie działają.' + (sug ? ` Wgraj ${sug}.` : '') };
  }
  if (c.id === 'flash_larger_than_variant') {
    return { level, title: 'Pamięć flash większa niż obraz', action,
      text: `Układ ma ${fmtMb(fl.chip)}, obraz ${env} używa ${fmtMb(fl.build)}.` +
        (sug ? ` Wgraj ${sug} (OTA, większy system plików).` : '') };
  }
  if (c.id === 'partition_beyond_flash') {
    return { level, title: 'Partycja poza pamięcią flash', action,
      text: `Obraz ${env} ma partycję poza pamięcią flash układu (${fmtMb(fl.chip)}).` +
        (sug ? ` Wgraj ${sug}.` : '') };
  }
  if (c.id === 'chip_mismatch') {
    return { level, title: 'Obraz dla innego układu', action,
      text: `Obraz ${env} jest dla układu ${CHIP_NAMES[b.chip] || b.chip}, a płytka ma inny.` +
        (sug ? ` Wgraj ${sug}.` : '') };
  }
  if (c.id === 'psram_missing') {
    return { level, title: 'Brak pamięci PSRAM', action,
      text: `Układ nie ma pamięci PSRAM, której wymaga obraz ${env}. Skrypty CLU nie wystartują.` };
  }
  return null;
}

// Amount of a limit as text: bytes via fmtBytes, counts in Polish number format.
function limitAmount(v, bytes) {
  return bytes ? fmtBytes(v) : nf(v || 0);
}

// Level of a limit: "full" at 100 %, "warn" from LIMIT_WARN_RATIO, "" below.
function limitLevel(lim) {
  const ratio = lim.used / lim.max;
  if (ratio >= 1) return 'full';
  return ratio >= LIMIT_WARN_RATIO ? 'warn' : '';
}

// Capacity rows of a board in display order: [key, name, bytes, limit], only limits with max > 0.
function limitRows(b) {
  const lims = (b && b.limits) || {};
  return LIMIT_ROWS.filter(([k]) => lims[k] && lims[k].max > 0).map(([k, n, bytes]) => [k, n, !!bytes, lims[k]]);
}

// True when limit `key` counts what the board's fixed module set holds by design (board.module_set.fixed, 0.5.9):
// the TF-Bus modules are always exactly the set, so the limit is full on purpose and is no capacity concern.  The
// 1-Wire sensors and the module list size stay real limits (sensors are bound as found, up to the limit).  An open
// set (board.module_set.open, Z-794) takes modules of the operator's own, so its limit is a real one.
function limitFixed(b, key) {
  return key === 'modules' && !!(b && b.module_set && b.module_set.fixed && !b.module_set.open);
}

// Polish texts of the pin warnings of board_resources (codes of docs/api.md).
var PIN_WARNING_TEXT = {
  strapping_input: 'pin rozruchowy: przy włączaniu zasilania nie wymuszaj na nim stanu',
  no_pull: 'brak wewnętrznego podciągania – potrzebny zewnętrzny rezystor',
};

// Titles of the pin warning items of the dashboard.
var PIN_WARNING_TITLE = { strapping_input: 'Pin rozruchowy jako wejście', no_pull: 'Wejście bez podciągania' };

// Attention items of board_resources (area "plugins"): information per pin warning (a pin two plugins claim is the
// fault plugin.pinConflict of /api/status faults[] since 1.22.0).  [] without the section.
function boardResourceIssues(r) {
  if (!r) return [];
  const action = { label: 'Płytka', run: () => selectTab('board') };
  const out = [];
  for (const w of r.warnings || []) {
    out.push({ level: 'info', title: PIN_WARNING_TITLE[w.code] || w.code, action,
      text: `GPIO${w.gpio} (${claimText(w.owner || '')}): ${PIN_WARNING_TEXT[w.code] || w.code}.` });
  }
  return out;
}

// Information row of a limit a fixed module set fills by design: the name, the count and „stały zestaw płytki”
// where the meter would be; no level, no meter.
function capFixedRow(name, lim) {
  return h('div', { class: 'cap-row', role: 'group', 'aria-label': name },
    h('span', { class: 'cap-name', text: name }), h('span', { class: 'cap-val', text: nf(lim.used) }),
    h('span', { class: 'cap-note', text: 'stały zestaw płytki' }));
}

// One capacity row: name, "31 z 40", a styled meter and the foot ("prawie pełne · szczyt 33").  The word
// and the bar colour both carry the level, so colour is never the only signal.
function capRow(name, bytes, lim) {
  const level = limitLevel(lim);
  const word = { full: 'pełne', warn: 'prawie pełne' }[level] || '';
  const peak = lim.peak !== undefined ? `szczyt ${limitAmount(lim.peak, bytes)}` : '';
  return h('div', { class: 'cap-row', role: 'group', 'aria-label': name, 'data-level': level || null },
    h('span', { class: 'cap-name', text: name }),
    h('span', { class: 'cap-val', text: `${limitAmount(lim.used, bytes)} z ${limitAmount(lim.max, bytes)}` }),
    h('meter', { min: 0, max: lim.max, value: Math.min(lim.used, lim.max), 'aria-label': `${name}: zajętość` }),
    h('span', { class: 'cap-foot' }, word ? h('b', { text: word }) : null, word && peak ? ' · ' : '', peak));
}

// Feature chips (quiet, no LED) of a board.
function featureChips(b) {
  const f = boardFeatures(b);
  return FEATURE_CHIPS.filter(([k]) => f.includes(k)).map(([, n]) => h('li', { text: n }));
}

// Draws the plate: title, variant, edge level from the checks, fault rows of the failed checks, facts and
// feature chips.  `hw` gives the chip revision.
function renderPlate(b, hw) {
  const items = (b.checks || []).map(c => checkItem(c, b)).filter(Boolean);
  const plate = $('#plate');
  plate.dataset.level = items.some(i => i.level === 'err') ? 'err' : (items.length ? 'warn' : 'ok');
  $('#plate-title').textContent = b.title || b.id || '–';
  setText('plate-variant', b.variant ? `${b.id} · ${b.variant}` : b.id);
  const faults = $('#plate-faults');
  faults.hidden = !items.length;
  faults.replaceChildren(...items.map(i => h('li', { class: i.level },
    h('span', { class: 'led ' + i.level, 'aria-hidden': 'true' }),
    h('span', { class: 'att-text' }, h('b', { text: i.title }), h('span', { text: i.text })))));
  setText('pl-env', b.env);
  setText('pl-chip', chipText(b.chip, hw.chip_rev));
  const fl = b.flash || {};
  const flash = $('#pl-flash');
  const differs = fl.chip > 0 && fl.chip !== fl.build;
  flash.replaceChildren(fmtMb(fl.chip > 0 ? fl.chip : fl.build),
    differs ? h('span', { class: 'warn-ink', text: ` (obraz ${fmtMb(fl.build)})` }) : '');
  setText('pl-psram', b.psram && b.psram.found ? fmtMb(b.psram.found) : 'brak');
  setText('pl-ota', b.ota ? 'przez sieć (OTA)' : 'tylko przez USB');
  setText('pl-fs', fmtBytes(b.fs_bytes));
  $('#pl-chips').replaceChildren(...featureChips(b));
}

// Draws the capacity pane: one row per limit with max > 0, then the bus summary line.
function renderCapacity(b) {
  $('#cap').replaceChildren(...limitRows(b).map(([k, n, bytes, lim]) =>
    (limitFixed(b, k) ? capFixedRow(n, lim) : capRow(n, bytes, lim))));
  const lims = b.limits || {};
  const feats = boardFeatures(b);
  const buses = BUS_LIMITS.filter(([k]) => lims[k] && lims[k].max > 0 && feats.includes(BUS_FEATURE[k]))
    .map(([k, n]) => `${n} ${nf(lims[k].used)} z ${nf(lims[k].max)}`);
  const line = $('#cap-buses');
  line.hidden = !buses.length;
  line.textContent = buses.length ? 'Magistrale ' + buses.join(' · ') : '';
}

// Draws the "Płytka" pane of "Przegląd": title and image, feature chips and the three fullest limits (a limit a
// fixed module set fills by design is not one of them).
function renderBoardPane(b) {
  setText('ovb-title', b.title || b.id);
  $('#ovb-title').classList.remove('skel-text');
  setText('ovb-env', b.env);
  $('#ovb-chips').replaceChildren(...featureChips(b));
  const top = limitRows(b).filter(([k]) => !limitFixed(b, k))
    .sort((x, y) => y[3].used / y[3].max - x[3].used / x[3].max).slice(0, 3);
  $('#ovb-cap').replaceChildren(...top.map(([, n, bytes, lim]) => capRow(n, bytes, lim)));
}

// Draws every board part from one status (and refetches the pins when their revision changed); a status without
// "board" (older firmware) leaves them as they are.
function renderBoard(s) {
  boardRevCheck(s);
  const b = s.board;
  if (!b) return;
  renderPlate(b, s.hw || {});
  renderCapacity(b);
  renderBoardPane(b);
}

// Dims the plate, the capacity and the overview pane while the panel does not answer (last values stay).
function markBoardStale(stale) {
  ['#plate', '#cap-pane', '#ov-board'].forEach(sel => $(sel).classList.toggle('stale', stale));
}

// "Szczegóły płytki →" opens the page like the navigation does; wires the bus and pin parts.  Call once at start.
function initBoard() {
  initBoardPage();
  $('#ovb-link').addEventListener('click', e => {
    if (e.ctrlKey || e.metaKey || e.shiftKey || e.button !== 0) return;
    e.preventDefault();
    selectTab('board', true);
  });
}

// ---------------------------------------------------------------- buses and pins (GET /api/board/pins)

// Page data: the last pin answer, the saved and the edited 1-Wire bus lists, the module list (bindings of the
// sensors of a removed bus), the pin filter and the board_resources revision the pins were read at.
// Save bar of the page (productSaveBar, openclu_page.js), built by initBoardPage().
var busBar = null;
var boardView = { data: null, saved: null, edit: null, devices: null, romBus: {}, filter: 'usable', rev: null,
  busy: false, i2cSaved: null, i2cEdit: null, expState: [], scanBus: null, rsSaved: null, rsEdit: null };

// Short legend of a pin the board keeps, by role (line 2 of a strip cell).
var ROLE_LEGEND = { i2c_sda: 'I2C płytki', i2c_scl: 'I2C płytki', uart0_tx: 'KONSOLA', uart0_rx: 'KONSOLA',
  usb_can: 'USB', usb_jtag: 'USB', psram: 'PSRAM', strap: 'BOOT', button: 'BOOT', rf433: '433 MHz',
  eth: 'ETH', sd_spi: 'microSD', touch_int: 'DOTYK',
  rs485_tx: 'RS485 płytki', rs485_rx: 'RS485 płytki', expander_int: 'PCF INT',
  rs485_de: 'RS485 płytki', rtc_int: 'RTC' };

// Polish word of each pin state (screen readers, the table) and the filter of each chip.
var PIN_WORD = { free: 'wolny', used: 'zajęty', reserved: 'płytka', conflict: 'konflikt' };
// "usable" (the default, F24) = every pin except those the board holds: the reserved ones are the majority on a
// screen board and hid the few pins an installer can wire.
var PIN_FILTERS = [['usable', 'Do użycia'], ['free', 'Wolne'], ['used', 'Zajęte'], ['conflict', 'Konflikty'],
  ['reserved', 'Płytka'], ['all', 'Wszystkie']];

// Polish names of the board function modes (GET /api/board/pins functions[].modes); an unknown mode shows as sent.
var FN_MODE_NAMES = { gpio: 'piny wolne (GPIO)', sd: 'karta microSD' };
// Polish name of board function mode `m`.
var fnModeName = m => FN_MODE_NAMES[m] || m;

// True when pin `p` passes filter `f` (a base state, "usable" or "all").
function pinInFilter(p, f) {
  if (f === 'all') return true;
  return f === 'usable' ? pinBase(p) !== 'reserved' : pinBase(p) === f;
}

// Capability words of the caps mask (docs/api.md): [bits, word].  Bits of firmware PinCap (espPlatform board_base.h):
// 1 kCapDin, 2 kCapDout, 4 kCapAin, 8 kCapOneWire, 48 kCapUartTx | kCapUartRx, 64 kCapI2c; 256 is a flag
// (kCapActiveLow, Z-794): the input reads low when active.
var CAP_WORDS = [[1, 'we'], [2, 'wy'], [4, 'analog'], [8, '1-Wire'], [48, 'UART'], [64, 'I2C'],
  [256, 'aktywne niskim']];

// Base state of a pin: conflict, used (an owner, also a pin the board wires to its own output, Z-887), reserved
// (no owner and a board function holding it or a board role) or free.
function pinBase(p) {
  if ((p.conflict || []).length) return 'conflict';
  if (p.owner) return 'used';
  return !p.available || p.role !== 'none' ? 'reserved' : 'free';
}

// Drawn state of a pin: the base state, or "warn" for a free or used pin with a warning.
function pinState(p) {
  const b = pinBase(p);
  return p.warning && (b === 'free' || b === 'used') ? 'warn' : b;
}

// Short warning words of the table's state column.
var PIN_WARNING_SHORT = { strapping_input: 'pin rozruchowy', no_pull: 'bez podciągania' };

// Owner text of a pin owner object ("1-Wire ow1", "ESP32 gpio6 WE", "RS485 rs485-1 RX").
function ownerText(o) {
  const use = { din: 'WE', dout: 'WY', ain: 'AN', onewire: '' }[o.use];
  const kind = { esp32: 'ESP32', onewire: '1-Wire', i2c: 'I2C' }[o.plugin] ||
    (/^pcf\d/.test(o.plugin) ? 'Ekspander' : o.plugin.split('-')[0].toUpperCase());
  return [kind, o.label || o.plugin, use === undefined ? o.use.toUpperCase() : use].filter(Boolean).join(' ');
}

// Owner text of a "plugin:label" claim of a conflict ("esp32:gpio6" -> "ESP32 gpio6").
function claimText(c) {
  const [plugin, label] = c.split(':');
  return ownerText({ plugin, label, use: 'onewire' });
}

// Line 2 of a strip cell: the board legend, the owner legend ("OW1", "ESP32 WE") or the connector.
function pinLegend(p, st) {
  if (st === 'conflict') return 'KONFLIKT';
  if (st === 'reserved') return ROLE_LEGEND[p.role] || (p.role === 'none' ? 'FUNKCJA' : 'EKRAN');
  if (!p.owner) return p.connector || '';
  return p.owner.plugin === 'onewire' ? (p.owner.label || 'OW').toUpperCase()
    : ownerText(p.owner).replace(' ' + (p.owner.label || p.owner.plugin), '');
}

// Owner or reason text of a pin (table, cell title): the claimants, the owner or the board reason.
function pinWho(p) {
  if ((p.conflict || []).length) return 'chcą go: ' + p.conflict.map(claimText).join(', ');
  if (p.owner) return ownerText(p.owner);
  return p.reason || '';
}

// Accessible text of a strip cell: "GPIO32, zajęty: RS485 rs485-1 RX, złącze TEM/HUMI 3#".
function pinA11y(p) {
  const who = pinWho(p);
  return `GPIO${p.gpio}, ${PIN_WORD[pinBase(p)]}${who ? ': ' + who : ''}` +
    (p.warning ? ', ' + PIN_WARNING_TEXT[p.warning] : '') + (p.connector ? ', złącze ' + p.connector : '');
}

// True when pin `p` has a row in the terminal table of „Źródła”: a free pin or an ESP32 channel and the pin of a
// 1-Wire
// bus (the channel the bus took); a board function, a bus of another kind or a conflict has none.
function pinHasTerminal(p) {
  if ((p.conflict || []).length) return false;
  if (pinBase(p) === 'free') return true;
  return !!p.owner && (p.owner.plugin === 'esp32' || p.owner.plugin === 'onewire');
}

// Target of a cell without a terminal row: the pin's row in „Możliwości pinów”.
function pinHref(p) {
  return '#pin-' + p.gpio;
}

// One strip cell: number, legend, the state word for screen readers; a cell with a terminal row links to it on
// „Źródła” (stage 5, docs/web-connections.md), another used or conflict cell to its row of the pin table.
function stripCell(p) {
  const st = pinState(p);
  const legend = pinLegend(p, st);
  const body = [h('b', { text: String(p.gpio) }), h('span', { text: legend }),
    h('span', { class: 'sr-only', text: pinA11y(p) })];
  const row = pinHasTerminal(p);
  const link = row || st === 'conflict' || p.owner;
  return h('li', { class: 'term', 'data-state': st, 'data-base': pinBase(p), title: pinWho(p) || legend },
    link ? h('a', { href: row ? '#plugins' : pinHref(p), 'aria-label': pinA11y(p),
      'data-term': row ? 'chan-gpio' + p.gpio : undefined }, ...body) : h('span', {}, ...body));
}

// One table row: GPIO | connector | capabilities | state | owner or reason.
function pinRow(p) {
  const caps = CAP_WORDS.filter(([bit]) => p.caps & bit).map(([, w]) => w).join(', ');
  const st = pinState(p);
  return h('tr', { id: 'pin-' + p.gpio, 'data-base': pinBase(p), 'data-state': st },
    h('th', { scope: 'row', class: 'mono', text: 'GPIO' + p.gpio }), h('td', { text: p.connector || '–' }),
    h('td', { text: caps || '–' }),
    h('td', { text: PIN_WORD[pinBase(p)] + (p.warning ? ' · ' + PIN_WARNING_SHORT[p.warning] : '') }),
    h('td', { text: pinWho(p) || '–' }));
}

// Filter chips with the counts of each base state; the chosen one is pressed.
function renderPinFilter(pins) {
  $('#pin-filter').replaceChildren(...PIN_FILTERS.map(([k, n]) => {
    const cnt = k === 'all' ? '' : ' ' + pins.filter(p => pinInFilter(p, k)).length;
    return h('button', { type: 'button', 'data-f': k, 'aria-pressed': String(boardView.filter === k),
      text: n + cnt });
  }));
}

// Hides the cells and rows outside the chosen filter.
function applyPinFilter() {
  const f = boardView.filter;
  $$('#strip li, #pin-tbl tbody tr').forEach(el => {
    el.hidden = !(f === 'all' || (f === 'usable' ? el.dataset.base !== 'reserved' : el.dataset.base === f));
  });
  $$('#pin-filter button').forEach(b => b.setAttribute('aria-pressed', String(b.dataset.f === f)));
}

// Draws the strip, the filter chips and the table from the pin answer.
function renderPins() {
  const pins = (boardView.data && boardView.data.pins) || [];
  $('#strip').replaceChildren(...pins.map(stripCell));
  $('#pin-tbl tbody').replaceChildren(...pins.map(pinRow));
  renderPinFilter(pins);
  applyPinFilter();
}

// ---------------------------------------------------------------- 1-Wire bus form (PUT /api/board/buses)

// Copy of the 1-Wire bus list of a pin answer.
function busCopy(data) {
  return ((data.buses && data.buses.onewire) || []).map(b => ({ id: b.id, enabled: !!b.enabled, gpio: b.gpio }));
}

// Most 1-Wire buses this build accepts (buses.max.onewire); 0 on a board without the onewire feature.
function busMax() {
  const b = boardView.data && boardView.data.buses;
  return (hasFeature('onewire') && b && b.max && b.max.onewire) || 0;
}

// Changes of the draft against the saved lists: one per added, removed or changed 1-Wire or own I2C bus and per
// expander position whose fields differ.
function busChanges() {
  const diff = (e, s) => [...new Set([...e, ...s].map(b => b.id))]
    .filter(id => JSON.stringify(e.find(b => b.id === id)) !== JSON.stringify(s.find(b => b.id === id)));
  const de = boardView.i2cEdit || { i2c: [], expanders: [] };
  const ds = boardView.i2cSaved || { i2c: [], expanders: [] };
  const ex = [];
  for (let i = 0; i < Math.max(de.expanders.length, ds.expanders.length); i++) {
    if (JSON.stringify(expBody(de.expanders[i])) !== JSON.stringify(expBody(ds.expanders[i]))) ex.push('pcf' + (i + 1));
  }
  return [...diff(boardView.edit || [], boardView.saved || []), ...diff(de.i2c, ds.i2c), ...ex,
    ...diff(boardView.rsEdit || [], boardView.rsSaved || [])];
}

// Called by util.js before another tab is shown: true while the bus draft differs from the saved list.
function boardHasChanges() {
  return busChanges().length > 0;
}

// ROM -> bus id of the bus sensors of a GET /api/plugins/onewire/sensors answer (the bus that reads it now).
function romBusMap(ans) {
  const map = {};
  for (const c of (ans && ans.candidates) || []) {
    const src = (c.sources || []).find(x => x.kind === 'bus');
    if (c.rom && src && src.bus) map[c.rom] = src.bus;
  }
  return map;
}

// Buses the draft removes that have bound sensors: [{ id, ports: [OM name or "module.port"] }].  A sensor belongs to
// the bus whose table holds it now (a binding "onewire/<rom>" names no bus).
function removedBindings() {
  const gone = (boardView.saved || []).filter(s => !(boardView.edit || []).find(b => b.id === s.id)).map(s => s.id);
  if (!gone.length || !boardView.devices) return [];
  const out = gone.map(id => ({ id, ports: [] }));
  for (const m of boardView.devices.modules || []) {
    for (const [port, t] of Object.entries(m.ports || {})) {
      const hit = t.startsWith('onewire/') && out.find(g => g.id === boardView.romBus[t.slice(8)]);
      if (hit) hit.ports.push((m.names && m.names[port]) || `${m.name || m.type}.${port}`);
    }
  }
  return out.filter(g => g.ports.length);
}

// Saved expanders the draft drops or changes at their position (ids come from the position, so a removal in the
// middle renames the ones after it) with ports bound to their channels: [{ id, ports: [OM name or "module.port"] }].
function removedExpBindings() {
  const saved = (boardView.i2cSaved && boardView.i2cSaved.expanders) || [];
  const edit = (boardView.i2cEdit && boardView.i2cEdit.expanders) || [];
  const gone = saved.filter((e, i) => !edit[i] || edit[i].orig !== e.orig).map(e => ({ id: e.orig, ports: [] }));
  if (!gone.length || !boardView.devices) return [];
  for (const m of boardView.devices.modules || []) {
    for (const [port, t] of Object.entries(m.ports || {})) {
      const hit = gone.find(g => t.startsWith(g.id + '/'));
      if (hit) hit.ports.push((m.names && m.names[port]) || `${m.name || m.type}.${port}`);
    }
  }
  return gone.filter(g => g.ports.length);
}

// Pin of the board answer with this GPIO, or undefined.
function pinOf(gpio) {
  return ((boardView.data && boardView.data.pins) || []).find(p => p.gpio === gpio);
}

// Draft user of `gpio` other than `self` (a bus or expander id): an enabled 1-Wire bus, an enabled own I2C bus line
// or an expander INT pin of the draft, as owner text ("1-Wire ow2", "I2C i2c1 SDA", "Ekspander pcf1 INT"); "" if none.
function draftPinUser(gpio, self) {
  const ow = (boardView.edit || []).find(b => b.id !== self && b.enabled && b.gpio === gpio);
  if (ow) return '1-Wire ' + ow.id;
  const rs = rsDraftUser(gpio, self);
  if (rs) return rs;
  const d = boardView.i2cEdit || { i2c: [], expanders: [] };
  const bus = d.i2c.find(b => b.id !== self && b.enabled && (b.sda === gpio || b.scl === gpio));
  if (bus) return `I2C ${bus.id} ${bus.sda === gpio ? 'SDA' : 'SCL'}`;
  const ex = d.expanders.find(e => expId(e) !== self && e.int === gpio);
  return ex ? `Ekspander ${expId(ex)} INT` : '';
}

// True when pin owner `o` is `self` (a 1-Wire bus, an own I2C bus or an expander of the saved configuration).
function ownerIs(o, self) {
  return (o.plugin === 'onewire' || o.plugin === 'i2c') ? o.label === self : o.plugin === self;
}

// Who else holds `gpio` for bus or expander `id`: another draft user, the board, or a saved owner other than `id`;
// "" when the pin is free for it.
function pinTakenBy(gpio, id) {
  const other = draftPinUser(gpio, id);
  if (other) return other;
  const p = pinOf(gpio);
  if (!p) return '';
  // A board function pin is free only in mode gpio (`available`); its capabilities are the function's. A wired pin
  // the board gives an owner (Z-887) names that owner like any used pin.
  if (!p.available && !p.owner) return 'płytka';
  return p.owner && !ownerIs(p.owner, id) ? ownerText(p.owner) : '';
}

// Pin select of bus `b`: pins with the 1-Wire capability; taken ones disabled with the owner, warning ones with
// a suffix; the draft's own value always stays in the list.
function busPinSelect(b, i) {
  const pins = ((boardView.data && boardView.data.pins) || []).filter(p => p.caps & 8 || p.gpio === b.gpio);
  const opts = pins.map(p => {
    const taken = pinTakenBy(p.gpio, b.id);
    const warn = p.warning === 'no_pull' ? ' · bez podciągania' : (p.warning ? ' · pin rozruchowy' : '');
    return h('option', { value: String(p.gpio), selected: p.gpio === b.gpio, disabled: !!taken && p.gpio !== b.gpio,
      text: `GPIO${p.gpio}${taken ? ' – zajęty: ' + taken : (p.connector ? ' – ' + p.connector : '')}${warn}` });
  });
  if (b.gpio !== null && b.gpio !== undefined && !pins.length) {
    opts.push(h('option', { value: String(b.gpio), selected: true, text: 'GPIO' + b.gpio }));
  }
  const sel = h('select', { id: `bus-${b.id}-gpio`, 'data-field': `onewire[${i}].gpio`, disabled: boardView.busy },
    h('option', { value: '', text: '— wybierz —', selected: b.gpio === null || b.gpio === undefined }), ...opts);
  sel.addEventListener('change', () => {
    b.gpio = sel.value === '' ? null : Number(sel.value);
    onBusEdit();
  });
  return sel;
}

// Status entry of bus `id` in the last /api/status (onewire.buses[]), or undefined.
function busStatus(id) {
  const o = lastStatus && lastStatus.onewire;
  return ((o && o.buses) || []).find(x => x.id === id);
}

// Badge of a bus card: a boot conflict on its pin first, then the state of the saved bus (onewire.buses[].state),
// then on/off of the draft.
function busBadge(b) {
  const p = pinOf(b.gpio);
  if (p && (p.conflict || []).includes('onewire:' + b.id)) return ['err', `konflikt GPIO${b.gpio}`];
  const saved = (boardView.saved || []).find(s => s.id === b.id);
  const st = busStatus(b.id);
  if (!b.enabled) return ['off', 'wyłączona'];
  if (!saved || !saved.enabled || saved.gpio !== b.gpio || !st || st.state === 'off') return ['', 'włączona'];
  if (st.state === 'ok') return ['', 'działa'];
  return [st.state === 'no_devices' ? 'warn' : 'err', OW_BUS_BADGE[st.state] || st.state];
}

// Statistics line of a running bus from its status entry ("Czujniki 2 z 2 odpowiada"); a fault state starts with its
// full sentence (the badge in the head shows only its short word).
function busStats(b) {
  const saved = (boardView.saved || []).find(s => s.id === b.id);
  const st = busStatus(b.id);
  if (!st || !saved || !saved.enabled || st.state === 'off') return 'Magistrala nie działa – brak odczytów.';
  const why = st.state !== 'ok' && OW_BUS[st.state] ? OW_BUS[st.state] + ' · ' : '';
  const lost = st.lost ? ` · utracone ${st.lost}` : '';
  return why + `Czujniki ${st.present || 0} z ${st.sensors || 0} odpowiada` + lost;
}

// One bus card: head (LED, title, badge, switch), the pin row and the footer; a disabled bus shows only its head.
function busCard(b, i) {
  const [lvl, word] = busBadge(b);
  const sw = h('input', { type: 'checkbox', role: 'switch', checked: b.enabled, disabled: boardView.busy,
    'aria-label': `Magistrala 1-Wire ${b.id} włączona` });
  sw.addEventListener('change', () => {
    b.enabled = sw.checked;
    onBusEdit();
  });
  const del = h('button', { type: 'button', class: 'quiet needs-auth', text: 'Usuń magistralę' });
  if (del) del.addEventListener('click', () => {
    boardView.edit.splice(i, 1);
    onBusEdit();
  });
  const pinText = b.gpio === null || b.gpio === undefined ? 'nie wybrano' : 'GPIO' + b.gpio;
  return h('section', { class: 'pane bus', id: 'bus-' + b.id, tabindex: '-1', 'aria-label': `1-Wire ${b.id}`,
    'data-on': String(b.enabled) },
    h('div', { class: 'bus-head' },
      h('span', { class: 'led ' + (lvl === 'err' ? 'err' : (b.enabled ? 'ok' : 'off')), 'aria-hidden': 'true' }),
      h('h3', {}, '1-Wire · ', h('span', { class: 'mono', translate: 'no', text: b.id })),
      h('span', { class: 'badge ' + lvl, text: word }),
      h('label', { class: 'switch needs-auth' }, sw)),
    h('div', { class: 'srow' },
      h('div', { class: 'sl' }, h('label', { for: `bus-${b.id}-gpio`, text: 'Pin magistrali' }),
        h('p', { class: 'hint', text: 'Potrzebny rezystor 4,7 kΩ do 3,3 V.' })),
      h('div', { class: 'sc' }, h('span', { class: 'ro-only', text: pinText }),
        h('div', { class: 'needs-auth' }, busPinSelect(b, i))),
      h('p', { class: 'field-err', id: `err-onewire[${i}].gpio`, role: 'alert' })),
    h('div', { class: 'bus-foot' }, h('span', { text: busStats(b) }), del));
}

// Draws the bus cards (or the empty state), the add button and the save bar.
function renderBuses() {
  const max = busMax();
  $('#bus-sec').hidden = !max && !i2cShown() && !rsMax();
  if (!boardView.edit) return;
  const list = boardView.edit;
  $('#bus-list').replaceChildren(...(!max ? [] : list.length ? list.map(busCard)
    : [h('p', { class: 'hint', text: 'Brak magistral 1-Wire.' })]));
  $('#bus-add').hidden = !max || list.length >= max;
  renderRs485();
  renderI2cCard();
  refreshBusSaveBar();
}

// Save bar of the page: the number of changes ("2 zmiany magistral") and the bindings a removal leaves behind,
// or the save error `err`.
function refreshBusSaveBar(err) {
  const n = busChanges().length;
  if (busBar) busBar.setDirty(!!n);
  setText('bus-save-count', `${n} ${plural(n, 'zmiana', 'zmiany', 'zmian')} magistral`);
  const n2 = removedBindings().reduce((sum, g) => sum + g.ports.length, 0);
  const ex = removedExpBindings().map(g => `${g.id}: ${g.ports.join(', ')}`);
  const line = $('#bus-save-line');
  line.classList.toggle('fault-ink', !!err);
  line.textContent = err || [n2 ? `Usunięte magistrale mają podpięte czujniki: ${n2}` : '',
    ex.length ? 'Usunięte ekspandery mają podpięte porty – ' + ex.join('; ') : ''].filter(Boolean).join(' · ');
}

// Clears the field messages and redraws after an edit of the draft.  The cards are rebuilt, so the focused control
// (by its stable id: bus-<id>-gpio, f-<field>) gets the focus and its text selection back without a scroll jump.
function onBusEdit() {
  const el = document.activeElement;
  const id = el && el.id;
  const sel = id && typeof el.selectionStart === 'number' ? [el.selectionStart, el.selectionEnd] : null;
  renderBuses();
  const again = id && document.getElementById(id);
  if (!again || again === el) return;
  again.focus({ preventScroll: true });
  if (sel && typeof again.setSelectionRange === 'function') again.setSelectionRange(sel[0], sel[1]);
}

// Redraw after a text field commits on "change".  When the change came from a pointer press elsewhere (the field
// lost the focus and nothing has it yet), the rebuild waits until that press has ended and its click ran, so the
// click reaches the control it was aimed at; otherwise it runs at once.
function onBusTextCommit() {
  refreshBusSaveBar();
  const el = document.activeElement;
  if (el && el !== document.body) {
    onBusEdit();
    return;
  }
  document.addEventListener('pointerup', () => setTimeout(() => requestAnimationFrame(onBusEdit), 0), { once: true });
}

// Shows a save error: under the field it names when the page has it, else in the save-bar line.
function showBusError(e) {
  const el = e.field && document.getElementById('err-' + e.field);
  if (el) {
    el.textContent = e.message;
    const ctl = $(`[data-field="${e.field}"]`);
    if (ctl) { ctl.setAttribute('aria-invalid', 'true'); ctl.focus(); }
  } else {
    refreshBusSaveBar(e.message || 'błąd');
  }
}

// Page-side check of the draft with the pin data (the firmware checks again with the same texts): a bus pin an
// ESP32 channel owns, an expander name outside 1–32 characters.  Returns { field, message } or null.
function checkBuses() {
  const ex = (boardView.i2cEdit && boardView.i2cEdit.expanders) || [];
  for (const [i, e] of ex.entries()) {
    const len = [...e.name.trim()].length;
    if (len < 1 || len > 32) return { field: `expanders[${i}].name`, message: 'nazwa: 1–32 znaki' };
  }
  const rs = checkRs485();
  if (rs) return rs;
  for (const [i, b] of boardView.edit.entries()) {
    const p = pinOf(b.gpio);
    if (b.enabled && p && p.owner && p.owner.plugin === 'esp32') {
      return { field: `onewire[${i}].gpio`,
        message: `GPIO${b.gpio} jest kanałem wtyczki ESP32 – najpierw ustaw ten kanał na „wyłączony”` };
    }
  }
  return null;
}

// Saves the draft with PUT /api/board/buses (with rev); a removal with bound sensors asks first.  Runs from the
// save bar (submit of #bus-form).
async function saveBuses() {
  if (!boardHasChanges()) return;
  const bad = checkBuses();
  if (bad) { showBusError(bad); return; }
  const bound = removedBindings();
  if (bound.length && !(await ask({ title: 'Usunąć magistralę z podpiętymi czujnikami?',
    body: bound.map(g => `Magistrala ${g.id} ma ${g.ports.length} ` +
      `${plural(g.ports.length, 'podpięty czujnik', 'podpięte czujniki', 'podpiętych czujników')}. ` +
      'Po usunięciu ich obiekty ONEW_SENSOR zgłoszą brak czujnika.'), ok: 'Usuń i zapisz', danger: true }))) return;
  const exBound = removedExpBindings();
  if (exBound.length && !(await ask({ title: 'Usunąć ekspander z podpiętymi portami?',
    body: exBound.map(g => `Do kanałów ${g.id} są podpięte: ${g.ports.join(', ')}.`).concat(
      'Podpięcia zostają w liście modułów i zgłoszą nieznany kanał, ' +
      'dopóki ich nie zmienisz na stronie „Moduły”.'),
    ok: 'Usuń i zapisz', danger: true }))) return;
  try {
    const body = { rev: boardView.data.rev, onewire: boardView.edit };
    if (i2cShown()) {
      body.i2c = boardView.i2cEdit.i2c;
      body.expanders = boardView.i2cEdit.expanders.map(expBody);
    }
    if (rsMax()) body.rs485 = boardView.rsEdit;
    await api('/api/board/buses', { method: 'PUT', body });
    toast('Zapisano. Magistrale działają z nową konfiguracją.');
    await loadBoardPage(true);
  } catch (e) {
    showBusError(e);
  }
}

// Drops the draft.
function discardBuses() {
  boardView.edit = (boardView.saved || []).map(b => ({ ...b }));
  if (boardView.data) {
    boardView.i2cEdit = i2cCopy(boardView.data);
    boardView.rsEdit = rsCopy(boardView.data);
  }
  renderBuses();
}

// Adds a bus to the draft with the next free id ("ow1", "ow2"), off and without a pin.
function addBus() {
  let n = 1;
  while (boardView.edit.some(b => b.id === 'ow' + n)) n++;
  boardView.edit.push({ id: 'ow' + n, enabled: false, gpio: null });
  onBusEdit();
}

// Loading state: skeleton cards with disabled controls and the loading line.
function renderBusSkeleton() {
  setText('board-msg', 'Wczytywanie konfiguracji płytki…');
  $('#board-msg').classList.add('info');
  if (!boardView.edit) $('#bus-list').replaceChildren(h('div', { class: 'pane bus skel' }));
}

// Loads the pins, buses and functions (and the module list for the removal check); keeps the draft unless
// `reset`.  A failed load shows the reason and "Spróbuj ponownie".
async function loadBoardPage(reset) {
  boardView.busy = true;
  renderBusSkeleton();
  try {
    const data = await api('/api/board/pins');
    boardView.devices = await api('/api/clu/devices').catch(() => null);
    boardView.romBus = romBusMap(await api('/api/plugins/onewire/sensors').catch(() => null));
    const st = await api('/api/plugins/state').catch(() => null);
    boardView.expState = (st && st.expanders) || [];
    noteExpanderFacts(boardView.expState);
    const keep = !reset && boardView.edit && boardHasChanges();
    boardView.data = data;
    boardView.rev = lastStatus && lastStatus.board_resources ? lastStatus.board_resources.rev : null;
    boardView.saved = busCopy(data);
    boardView.i2cSaved = i2cCopy(data);
    boardView.rsSaved = rsCopy(data);
    if (!keep) {
      boardView.edit = busCopy(data);
      boardView.i2cEdit = i2cCopy(data);
      boardView.rsEdit = rsCopy(data);
    }
    renderScanBusSelect();
    boardView.busy = false;
    $('#board-msg').textContent = '';
    renderBuses();
    renderPins();
    renderBoardFunctions(data);
  } catch (e) {
    boardView.busy = false;
    const msg = $('#board-msg');
    msg.classList.remove('info');
    msg.replaceChildren('Nie udało się wczytać konfiguracji płytki: ' + (e.message || 'błąd') + ' ',
      h('button', { type: 'button', class: 'quiet', text: 'Spróbuj ponownie', onclick: () => loadBoardPage() }));
  }
}

// Called by util.js when "Płytka" is shown: pins, buses, functions, then the last I2C scan of the chosen bus.
async function onBoardShow() {
  await loadBoardPage();
  loadI2c();
}

// Refetches the pins when board_resources.rev of a status differs from the one they were read at (page shown).
function boardRevCheck(s) {
  const r = s.board_resources;
  if (r && boardView.data && activeTab === 'board' && r.rev !== boardView.rev) loadBoardPage();
}

// Wires the bus form, the save bar, the filter chips, the strip links and the I2C scan button.  Call once.
function initBoardPage() {
  // Save is the submit button of #bus-form (Enter in a field saves); the product shows the result itself (false).
  busBar = productSaveBar('bus-savebar', {
    form: 'bus-form',
    onSave: async () => { await saveBuses(); return false; },
    onCancel: discardBuses,
  }, [h('span', { class: 'savebar-detail', id: 'bus-save-count', role: 'status' }),
    h('span', { class: 'savebar-detail', id: 'bus-save-line' })]);
  $('#bus-add').addEventListener('click', addBus);
  $('#rs-add').addEventListener('click', addRs485);
  $('#pin-filter').addEventListener('click', e => {
    const b = e.target.closest('button');
    if (!b) return;
    boardView.filter = b.dataset.f;
    applyPinFilter();
  });
  $('#strip').addEventListener('click', e => {
    const a = e.target.closest('a');
    if (!a) return;
    e.preventDefault();
    if (a.dataset.term) {
      openPluginPane(a.dataset.term);
      return;
    }
    const t = $(a.getAttribute('href'));
    if (!t) return;
    const fold = t.closest('details');
    if (fold) fold.open = true;
    jumpTo(t);
  });
  const scanBtn = $('#i2c-scan');
  scanBtn.addEventListener('click', () => rescanI2c(scanBtn));
  $('#i2c-bus').addEventListener('change', e => {
    boardView.scanBus = e.target.value;
    loadI2c();
  });
  window.addEventListener('beforeunload', e => { if (boardHasChanges()) e.preventDefault(); });
}

// Polish text of a load state that replaced the file with the defaults; null = nothing to warn about.
var BOARD_CONFIG_WARN = {
  invalid: 'Plik konfiguracji płytki jest błędny – działają tryby domyślne.',
  other_board: 'Konfiguracja z innej płytki – działają tryby domyślne.',
  read_error: 'Nie udało się odczytać konfiguracji płytki – działają tryby domyślne.',
  no_files: 'Pamięć plików niedostępna – działają tryby domyślne.',
};

// Shows a status line above the I2C scan result: progress quiet, `error` in the fault colour.
function setI2cMsg(text, error) {
  var el = $('#i2c-msg');
  if (!el) return;
  el.textContent = text || '';
  el.classList.toggle('info', !error);
}

// Shows the I2C scan age from two panel times (millis(), wraps after 49 days); null = no scan yet.
function scanAgeText(data) {
  if (!data || !data.seq) return null;
  var age = ((data.now_ms >>> 0) - (data.started_ms >>> 0)) >>> 0;
  return Math.floor(age / 1000) + ' s temu';
}

// Two-digit hex text of an I2C address ("0x3C").
function i2cHex(addr) {
  return '0x' + (addr || 0).toString(16).padStart(2, '0').toUpperCase();
}

// Groups the scan answers: consecutive addresses with the same owner form one range
// ([{ first, last, count, owner, unknown }]); an unknown device always stands alone.
function i2cRanges(addrs) {
  var out = [];
  addrs.forEach(function(a) {
    var unknown = a.owner_type === 'unknown' || !a.owner;
    var prev = out[out.length - 1];
    if (prev && !unknown && !prev.unknown && prev.owner === a.owner && a.addr === prev.last + 1) {
      prev.last = a.addr;
      prev.count++;
    } else {
      out.push({ first: a.addr, last: a.addr, count: 1, owner: a.owner, unknown: unknown });
    }
  });
  return out;
}

// Shows the I2C scan result: age, completeness and the number of answering addresses, then one row
// per range of addresses with its owner; an unknown device is a warning row.
function renderI2c(data) {
  var root = $('#i2c-result');
  if (!root || !data) return;
  root.replaceChildren();
  var age = scanAgeText(data);
  if (age === null) {
    root.append(h('p', { class: 'hint', text: 'Skanu jeszcze nie było.' }));
    return;
  }
  var addrs = data.addresses || [];
  var info = 'Skan ' + age + (data.complete ? ', pełny' : ', niepełny') + ' · odpowiada ' + addrs.length + ' ' +
    plural(addrs.length, 'adres', 'adresy', 'adresów') + '.';
  root.append(h('p', { class: 'hint' + (data.complete ? '' : ' warn'), text: info }));
  if (!addrs.length) {
    root.append(h('p', { class: 'hint', text: 'Brak odpowiedzi na magistrali.' }));
    return;
  }
  root.append(h('ul', { class: 'i2c' }, i2cRanges(addrs).map(function(r) {
    var where = r.count > 1 ? i2cHex(r.first) + '–' + i2cHex(r.last) : i2cHex(r.first);
    return h('li', { class: r.unknown ? 'warn' : '' },
      h('span', { class: 'i2c-addr mono', text: where, translate: 'no' }),
      h('span', { class: 'i2c-owner', text: r.unknown ? 'nieznane urządzenie' : r.owner }),
      h('span', { class: 'i2c-count', text: r.count > 1 ? r.count + ' adr.' : '' }),
      r.unknown ? addAsExpanderButton(r.first) : null);
  })));
}

// Loads the last I2C scan result.
async function loadI2c() {
  setI2cMsg('Wczytywanie skanu…');
  try {
    renderI2c(await api('/api/board/i2c' + scanQuery()));
    setI2cMsg('');
  } catch (e) {
    setI2cMsg('Nie udało się wczytać skanu I2C: ' + (e.message || 'błąd'), true);
  }
}

// Shows the board functions (GET /api/board/pins): per function a mode selector with the function's name as its label,
// "Zapisz i uruchom ponownie" (active only when the chosen mode differs from the saved one, with the
// restart warning next to it), the mode in effect and the note; the pane is hidden when there is nothing to show.
// "mode" is the saved mode, "active_mode" the one in effect since start; they differ only between a save and the
// restart.
function renderBoardFunctions(data) {
  var root = $('#board-functions');
  if (!root || !data) return;
  root.replaceChildren();
  var warn = BOARD_CONFIG_WARN[data.config];
  // A board without functions and without a configuration warning has nothing to show: no empty pane.
  $('#fn-pane').hidden = !(data.functions || []).length && !warn;
  if (warn) root.append(h('p', { class: 'hint warn', text: warn }));
  (data.functions || []).forEach(function(fn) {
    var id = 'fn-' + fn.id;
    var select = h('select', { id: id, class: 'needs-auth' });
    (fn.modes || []).forEach(function(m) {
      select.append(h('option', { value: m, text: fnModeName(m), selected: m === fn.mode }));
    });
    var save = h('button', { type: 'button', class: 'needs-auth', text: 'Zapisz i uruchom ponownie', disabled: true });
    var note = h('p', { class: 'restart-note', hidden: true }, h('span', { class: 'led warn', 'aria-hidden': 'true' }),
      'Zapis uruchomi openClu ponownie: strona i ekran znikną na czas startu.');
    select.addEventListener('change', function() {
      save.disabled = select.value === fn.mode;
      note.hidden = save.disabled;
    });
    save.addEventListener('click', function() { saveBoardFunction(fn, select.value, save); });
    var info = 'Działa: ' + (fn.active_mode ? fnModeName(fn.active_mode) : '–') + '.';
    if (fn.mode !== fn.active_mode) info += ' Zapisano: ' + fnModeName(fn.mode) + ' – działa po restarcie.';
    var noteText = fn.note ? fn.note.charAt(0).toUpperCase() + fn.note.slice(1) + '.' : '';
    root.append(h('div', { class: 'fn' },
      h('div', { class: 'fn-ctl' },
        h('div', { class: 'field w-s' }, h('label', { for: id, text: fn.title || fn.id }), select), save),
      note,
      h('p', { class: 'hint', text: info }),
      noteText ? h('p', { class: 'hint', text: noteText }) : null));
  });
}

// Saves one board function mode after a confirmation; the firmware restarts only after a
// successful save, then the page waits for the panel and reloads the tab.
async function saveBoardFunction(fn, mode, button) {
  if (mode === fn.mode) { toast('Tryb bez zmian.'); return; }
  var ok = await ask({
    title: 'Zmienić tryb „' + (fn.title || fn.id) + '” na „' + fnModeName(mode) + '”?',
    body: ['openClu zapisze konfigurację płytki i uruchomi się ponownie. Strona i ekran znikną na czas ' +
      'startu; strona poczeka na openClu i wczyta stronę od nowa.'],
    ok: 'Zapisz i uruchom ponownie',
  });
  if (!ok) return;
  var functions = {};
  functions[fn.id] = mode;
  button.disabled = true;
  try {
    var r = await api('/api/board/pins', { method: 'PUT', body: { functions: functions } });
    if (!r.restart_required) { toast('Tryb bez zmian.'); return; }
  } catch (e) {
    toast('Nie zapisano: ' + e.message, 'err');
    return;
  } finally {
    button.disabled = false;
  }
  toast('Zapisano. openClu uruchamia się ponownie…');
  var back = await waitForRestart();
  toast(back ? 'openClu znowu działa.' : 'openClu nie wrócił w ciągu 2 minut.', back ? '' : 'err');
  if (back) loadBoardPage();
}

// Puts the "Skanuj ponownie" button back after a scan wait.
function resetScanButton(button) {
  button.disabled = false;
  button.textContent = 'Skanuj ponownie';
}

// Asks for a scan and keeps the number of the last finished scan from that answer, then polls once a
// second until a greater number appears (at most 30 tries; the scan does not run when the board I2C
// bus is down).
async function rescanI2c(button) {
  button.disabled = true;
  button.textContent = 'Skanowanie…';
  var baseSeq;
  try {
    var queued = await api('/api/board/i2c/scan' + scanQuery(), { method: 'POST' });
    baseSeq = queued.seq >>> 0;
  } catch (e) {
    resetScanButton(button);
    setI2cMsg('Skan nie ruszył: ' + (e.message || 'błąd'), true);
    return;
  }
  var attempts = 0;
  var poll = setInterval(async function() {
    attempts++;
    var res = null;
    try { res = await api('/api/board/i2c' + scanQuery()); } catch (_) { /* the next try asks again */ }
    if (!button.disabled) return; // an earlier tick already finished the wait
    if (res && (res.seq >>> 0) > baseSeq) {
      clearInterval(poll);
      renderI2c(res);
      setI2cMsg('');
      resetScanButton(button);
    } else if (attempts >= 30) {
      clearInterval(poll);
      if (res) renderI2c(res);
      setI2cMsg('Nowy skan nie zakończył się w ciągu 30 s.', true);
      resetScanButton(button);
    }
  }, 1000);
}


// ---------------------------------------------------------------- I2C buses and expanders (PUT /api/board/buses)

// Expander chips the PCF857x plugin drives: [chip, Polish name, first address, last address, channels]; mirrors
// firmware board_model::kPcfChips (lib/plugins/plugins_model resource_alloc.h).
var I2C_CHIPS = [['pcf8574', 'PCF8574', 0x20, 0x27, 8], ['pcf8574a', 'PCF8574A', 0x38, 0x3f, 8],
  ['pcf8575', 'PCF8575', 0x20, 0x27, 16]];

// Speeds offered for an own bus: [Hz, text].
var I2C_SPEEDS = [[100000, '100 kHz'], [400000, '400 kHz']];

// Most expanders PUT /api/board/buses accepts: buses.max.expanders of GET /api/board/pins (firmware
// board_model::kMaxExpanders, 1 on KC868-A8); 0 while not loaded.
function expMax() {
  const m = boardView.data && boardView.data.buses && boardView.data.buses.max;
  return m && m.expanders ? m.expanders : 0;
}

// Badge of an expander state (/api/plugins/state expanders[].state, board.devices[].state): [level, word].
var EXP_STATE = { ok: ['', 'działa'], no_ack: ['err', 'nie odpowiada'], pin_conflict: ['err', 'konflikt pinu INT'],
  addr_conflict: ['err', 'konflikt adresu'], off: ['off', 'wyłączony'], no_driver: ['off', 'brak sterownika'] };

// Chip entry of a chip id, the PCF8574 one for an unknown id.
function chipInfo(id) {
  return I2C_CHIPS.find(c => c[0] === id) || I2C_CHIPS[0];
}

// Chip names of the API "chip" values of a board device (firmware board_model::device_kind_name).
var EXP_CHIP_NAMES = { pcf8574: 'PCF8574', pcf8574a: 'PCF8574A', pcf8575: 'PCF8575', tca9554: 'TCA9554',
  mcp23017: 'MCP23017' };

// Chip name of a plugin state entry: the "chip" a board device reports (TCA9554 on the Waveshare
// ESP32-S3-POE-ETH-8DI-8DO); an operator expander is a PCF857x, so 16 channels is a PCF8575, an address of
// 0x38–0x3F a PCF8574A, any other a PCF8574.
function expChipName(e) {
  if (e.chip && EXP_CHIP_NAMES[e.chip]) return EXP_CHIP_NAMES[e.chip];
  if ((e.channels || []).length > 8) return 'PCF8575';
  return e.addr >= 0x38 && e.addr <= 0x3f ? 'PCF8574A' : 'PCF8574';
}

// Channel range of a plugin state entry in capitals ("DI1–DI8", "P0–P7"); '' without channels.
function expRange(e) {
  const ch = e.channels || [];
  return ch.length ? `${ch[0].id.toUpperCase()}–${ch[ch.length - 1].id.toUpperCase()}` : '';
}

// Facts of every expander seen in a plugin state answer, for the dashboard texts (status.js): id -> entry.
var expanderFacts = {};

// Keeps the facts (chip, address, bus, channels) of the expanders of a /api/plugins/state answer.
function noteExpanderFacts(list) {
  for (const e of list || []) expanderFacts[e.id] = e;
}

// Copy of the own I2C buses and the expanders of a pin answer; every expander keeps its saved id as `orig`.
function i2cCopy(data) {
  const b = data.buses || {};
  return {
    i2c: (b.i2c || []).map(x => ({ id: x.id, enabled: !!x.enabled, sda: x.sda, scl: x.scl, hz: x.hz })),
    expanders: (b.expanders || []).map(e => ({ orig: e.id, name: e.name || '', chip: e.chip, bus: e.bus,
      addr: e.addr, int: e.int === undefined ? null : e.int })),
  };
}

// Body entry of an expander (the id comes from the position); undefined stays undefined.
function expBody(e) {
  return e && { name: e.name.trim(), chip: e.chip, bus: e.bus, addr: e.addr, int: e.int };
}

// Id an expander gets at its draft position ("pcf2").
function expId(e) {
  return 'pcf' + ((boardView.i2cEdit ? boardView.i2cEdit.expanders.indexOf(e) : -1) + 1);
}

// The I2C card exists on a board with the i2c_expander feature that has a board bus or room for own buses.
function i2cShown() {
  const b = boardView.data && boardView.data.buses;
  return !!b && hasFeature('i2c_expander') && !!(b.board_bus || (b.max && b.max.i2c > 0));
}

// Pins an own bus line may use: pins with the I2C capability (board function pins in mode gpio report the
// function's capabilities); the draft's value always stays.
function i2cPins(cur) {
  return ((boardView.data && boardView.data.pins) || [])
    .filter(p => p.caps & 64 || p.gpio === cur);
}

// Pin select of a draft field `obj[key]` for owner `self`: "— wybierz —" (or `none` text for an optional pin),
// pins of `pins`, taken ones disabled with the owner; `other` is a pin of the same owner to keep apart.
function i2cPinSelect(obj, key, self, pins, field, label, none, other) {
  const cur = obj[key];
  const sel = h('select', { id: 'f-' + field, 'data-field': field, 'aria-label': label, disabled: boardView.busy },
    h('option', { value: '', text: none || '— wybierz —', selected: cur === null || cur === undefined }),
    ...pins.map(p => {
      const taken = p.gpio === other ? 'druga linia tej magistrali' : pinTakenBy(p.gpio, self);
      return h('option', { value: String(p.gpio), selected: p.gpio === cur, disabled: !!taken && p.gpio !== cur,
        text: `GPIO${p.gpio}${taken ? ' – zajęty: ' + taken : (p.connector ? ' – ' + p.connector : '')}` });
    }));
  sel.addEventListener('change', () => {
    obj[key] = sel.value === '' ? null : Number(sel.value);
    onBusEdit();
  });
  return sel;
}

// Status entry of own bus `id` (/api/status plugins.i2c_buses), or undefined.
function i2cBusStatus(id) {
  const p = lastStatus && lastStatus.plugins;
  return ((p && p.i2c_buses) || []).find(b => b.id === id);
}

// Badge of an own bus: off in the draft, failed or running when saved unchanged, else on.
function i2cBusBadge(b) {
  if (!b.enabled) return ['off', 'wyłączona'];
  const saved = (boardView.i2cSaved.i2c || []).find(s => s.id === b.id);
  const st = i2cBusStatus(b.id);
  if (!saved || JSON.stringify(saved) !== JSON.stringify(b) || !st) return ['', 'włączona'];
  if (st.failed) return ['err', 'nie wystartowała'];
  return st.running ? ['', 'działa'] : ['', 'włączona'];
}

// Field wrapper of the I2C card: label, control and the error line of the API field.
function i2cField(label, ctl, field, cls) {
  return h('div', { class: 'field ' + (cls || '') }, h('label', { for: ctl.id, text: label }), ctl,
    h('p', { class: 'field-err', id: 'err-' + field, role: 'alert' }));
}

// One own bus row: id, switch, SDA and SCL selects, speed, "Usuń".
function i2cBusRow(b, i) {
  const [lvl, word] = i2cBusBadge(b);
  const sw = h('input', { type: 'checkbox', role: 'switch', checked: b.enabled, disabled: boardView.busy,
    'aria-label': `Magistrala I2C ${b.id} włączona` });
  sw.addEventListener('change', () => { b.enabled = sw.checked; onBusEdit(); });
  const speeds = I2C_SPEEDS.some(([hz]) => hz === b.hz) ? I2C_SPEEDS : I2C_SPEEDS.concat([[b.hz, nf(b.hz) + ' Hz']]);
  const hz = h('select', { id: `f-i2c[${i}].hz`, 'data-field': `i2c[${i}].hz`, disabled: boardView.busy },
    ...speeds.map(([v, t]) => h('option', { value: String(v), text: t, selected: v === b.hz })));
  hz.addEventListener('change', () => { b.hz = Number(hz.value); onBusEdit(); });
  const del = h('button', { type: 'button', class: 'quiet needs-auth', text: 'Usuń' });
  del.addEventListener('click', () => {
    boardView.i2cEdit.i2c.splice(i, 1);
    onBusEdit();
  });
  return h('div', { class: 'i2c-row', id: 'i2c-' + b.id },
    h('div', { class: 'i2c-row-head' },
      h('span', { class: 'led ' + (lvl === 'err' ? 'err' : (b.enabled ? 'ok' : 'off')), 'aria-hidden': 'true' }),
      h('b', { class: 'mono', translate: 'no', text: b.id }), h('span', { class: 'badge ' + lvl, text: word }),
      h('label', { class: 'switch needs-auth' }, sw)),
    h('div', { class: 'i2c-fields needs-auth' },
      i2cField('SDA', i2cPinSelect(b, 'sda', b.id, i2cPins(b.sda), `i2c[${i}].sda`, `${b.id} SDA`, '', b.scl),
        `i2c[${i}].sda`),
      i2cField('SCL', i2cPinSelect(b, 'scl', b.id, i2cPins(b.scl), `i2c[${i}].scl`, `${b.id} SCL`, '', b.sda),
        `i2c[${i}].scl`),
      i2cField('Prędkość', hz, `i2c[${i}].hz`), del),
    h('p', { class: 'ro-only hint', text: `SDA ${b.sda === null ? '–' : 'GPIO' + b.sda} / SCL ` +
      `${b.scl === null ? '–' : 'GPIO' + b.scl} · ${nf(b.hz / 1000)} kHz` }));
}

// Who holds address `a` on bus `bus` besides expander `self`: the board's reserved range owner, another draft
// expander's id, or ''.
function addrTakenBy(a, bus, self) {
  const bb = boardView.data.buses.board_bus;
  if (bus === 'board' && bb) {
    const r = (bb.reserved || []).find(x => a >= x.first && a <= x.last);
    if (r) return r.owner;
  }
  const other = boardView.i2cEdit.expanders.find(e => e !== self && e.bus === bus && e.addr === a);
  return other ? expId(other) : '';
}

// Address select of an expander: only the chip's range; taken addresses disabled with their owner.
function expAddrSelect(e, i) {
  const [, , lo, hi] = chipInfo(e.chip);
  const opts = [];
  for (let a = lo; a <= hi; a++) {
    const taken = addrTakenBy(a, e.bus, e);
    opts.push(h('option', { value: String(a), selected: a === e.addr, disabled: !!taken && a !== e.addr,
      text: i2cHex(a) + (taken ? ' – zajęty: ' + taken : '') }));
  }
  if (e.addr < lo || e.addr > hi) opts.unshift(h('option', { value: '', text: '— wybierz —', selected: true }));
  const sel = h('select', { id: `f-expanders[${i}].addr`, 'data-field': `expanders[${i}].addr`,
    disabled: boardView.busy }, ...opts);
  sel.addEventListener('change', () => { e.addr = sel.value === '' ? null : Number(sel.value); onBusEdit(); });
  return sel;
}

// First address of chip `chip` free on bus `bus` for expander `self`, or the chip's first address.
function freeAddr(chip, bus, self) {
  const [, , lo, hi] = chipInfo(chip);
  for (let a = lo; a <= hi; a++) if (!addrTakenBy(a, bus, self)) return a;
  return lo;
}

// Bus select of an expander: the board bus (when the board has one) and every own bus of the draft.
function expBusSelect(e, i) {
  const opts = [];
  if (boardView.data.buses.board_bus) opts.push(['board', 'płytki']);
  for (const b of boardView.i2cEdit.i2c) opts.push([b.id, b.id + (b.enabled ? '' : ' (wyłączona)')]);
  if (!opts.some(([v]) => v === e.bus)) opts.push([e.bus, e.bus + ' (nie ma jej)']);
  const sel = h('select', { id: `f-expanders[${i}].bus`, 'data-field': `expanders[${i}].bus`,
    disabled: boardView.busy }, ...opts.map(([v, t]) => h('option', { value: v, text: t, selected: v === e.bus })));
  sel.addEventListener('change', () => {
    e.bus = sel.value;
    if (addrTakenBy(e.addr, e.bus, e)) e.addr = freeAddr(e.chip, e.bus, e);
    onBusEdit();
  });
  return sel;
}

// Chip select of an expander; a chip change moves the address into the new chip's range.
function expChipSelect(e, i) {
  const sel = h('select', { id: `f-expanders[${i}].chip`, 'data-field': `expanders[${i}].chip`,
    disabled: boardView.busy }, ...I2C_CHIPS.map(([v, t, lo, hi]) =>
    h('option', { value: v, selected: v === e.chip, text: t, title: `${i2cHex(lo)}–${i2cHex(hi)}` })));
  sel.addEventListener('change', () => {
    e.chip = sel.value;
    const [, , lo, hi] = chipInfo(e.chip);
    if (e.addr < lo || e.addr > hi || addrTakenBy(e.addr, e.bus, e)) e.addr = freeAddr(e.chip, e.bus, e);
    onBusEdit();
  });
  return sel;
}

// Badge of an expander row: the plugin state of the saved expander at the same position, "nowy" for an added one,
// "po zapisie" for a changed one.
function expBadge(e, i) {
  const saved = boardView.i2cSaved.expanders[i];
  if (!saved || saved.orig !== e.orig) return ['', 'nowy'];
  if (JSON.stringify(expBody(saved)) !== JSON.stringify(expBody(e))) return ['', 'zmiana po zapisie'];
  const st = boardView.expState.find(x => x.id === e.orig);
  return EXP_STATE[st && st.state] || ['off', st ? st.state : 'brak stanu'];
}

// One expander row: id, name, chip, bus, address, INT pin, state, "Usuń" and (saved) "Kanały →".
function expRow(e, i) {
  const id = expId(e);
  const [lvl, word] = expBadge(e, i);
  const name = h('input', { type: 'text', id: `f-expanders[${i}].name`, 'data-field': `expanders[${i}].name`,
    name: `expanders[${i}].name`, maxlength: '32', value: e.name, autocomplete: 'off', translate: 'no',
    disabled: boardView.busy });
  name.addEventListener('input', () => { e.name = name.value; refreshBusSaveBar(); });
  const intPins = ((boardView.data && boardView.data.pins) || []).filter(p => p.available || p.gpio === e.int);
  const del = h('button', { type: 'button', class: 'quiet needs-auth', text: 'Usuń' });
  del.addEventListener('click', () => {
    boardView.i2cEdit.expanders.splice(i, 1);
    onBusEdit();
  });
  const saved = word !== 'nowy';
  const link = saved ? h('a', { href: '#exp-' + e.orig, class: 'i2c-link', 'data-no-lock': true, text: 'Kanały →',
    onclick: ev => { ev.preventDefault(); openPluginPane('exp-' + e.orig); } }) : null;
  return h('div', { class: 'i2c-row', id: 'exp-row-' + i },
    h('div', { class: 'i2c-row-head' },
      h('span', { class: 'led ' + (lvl === 'err' ? 'err' : lvl === 'off' ? 'off' : 'ok'), 'aria-hidden': 'true' }),
      h('b', { class: 'mono', translate: 'no', text: id }),
      h('span', { class: 'i2c-row-name', translate: 'no', text: e.name }),
      h('span', { class: 'badge ' + lvl, text: word }), link),
    h('div', { class: 'i2c-fields exp needs-auth' },
      i2cField('Nazwa', name, `expanders[${i}].name`, 'w-m'),
      i2cField('Układ', expChipSelect(e, i), `expanders[${i}].chip`, 'w-m'),
      i2cField('Magistrala', expBusSelect(e, i), `expanders[${i}].bus`),
      i2cField('Adres', expAddrSelect(e, i), `expanders[${i}].addr`),
      i2cField('Pin INT', i2cPinSelect(e, 'int', id, intPins, `expanders[${i}].int`, `${id} pin INT`,
        'brak – odczyt co 5 ms'), `expanders[${i}].int`),
      del),
    h('p', { class: 'ro-only hint', text: `${chipInfo(e.chip)[1]} · ${i2cHex(e.addr)} · magistrala ` +
      `${e.bus === 'board' ? 'płytki' : e.bus} · INT ${e.int === null ? 'brak' : 'GPIO' + e.int}` }));
}

// Board bus block: facts line and the board devices with address, chip, title and state.
function boardBusBlock(bb) {
  const devs = (lastStatus && lastStatus.board && lastStatus.board.devices) || [];
  const rows = devs.map(d => {
    const st = boardView.expState.find(x => x.id === d.id) || {};
    const [lvl, word] = EXP_STATE[st.state || d.state] || ['off', d.state || '–'];
    return h('li', {},
      h('span', { class: 'mono', translate: 'no', text: st.addr !== undefined ? i2cHex(st.addr) : '–' }),
      h('span', { text: `${st.addr !== undefined ? expChipName(st) + ' – ' : ''}${d.title || d.id}` }),
      h('span', { class: 'badge ' + lvl, text: word }));
  });
  return h('div', { class: 'i2c-board' },
    h('p', { class: 'i2c-facts', text: `Magistrala płytki · GPIO${bb.sda} SDA / GPIO${bb.scl} SCL · ` +
      `${nf(bb.hz / 1000)} kHz` }),
    rows.length ? h('ul', { class: 'i2c-devs', 'aria-label': 'Układy płytki' }, rows) : null);
}

// Draws the I2C card: the board bus, the own buses with "Dodaj magistralę I2C" below the board's limit, the
// expanders with "Dodaj ekspander".
function renderI2cCard() {
  const card = $('#i2c-card');
  card.hidden = !i2cShown();
  if (card.hidden || !boardView.i2cEdit) return;
  const b = boardView.data.buses;
  const d = boardView.i2cEdit;
  const max = (b.max && b.max.i2c) || 0;
  const addBus = h('button', { type: 'button', class: 'quiet needs-auth', text: 'Dodaj magistralę I2C',
    hidden: d.i2c.length >= max, onclick: addI2cBus });
  const addExp = h('button', { type: 'button', class: 'quiet needs-auth', text: 'Dodaj ekspander',
    disabled: d.expanders.length >= expMax() || (!b.board_bus && !d.i2c.length),
    title: d.expanders.length >= expMax() ? `najwyżej ${expMax()} ekspanderów` : '', onclick: () => addExpander() });
  card.replaceChildren(...[
    h('div', { class: 'bus-head' }, h('h3', { text: 'I2C i ekspandery' })),
    b.board_bus ? boardBusBlock(b.board_bus) : null,
    max ? h('div', { class: 'i2c-group' },
      h('div', { class: 'i2c-group-head' }, h('h4', { class: 'legend', text: 'Własne magistrale' }), addBus),
      d.i2c.length ? d.i2c.map(i2cBusRow) : h('p', { class: 'hint', text: 'Brak własnych magistral I2C.' })) : null,
    h('div', { class: 'i2c-group' },
      h('div', { class: 'i2c-group-head' }, h('h4', { class: 'legend', text: 'Ekspandery' }), addExp),
      d.expanders.length ? d.expanders.map(expRow)
        : h('p', { class: 'hint', text: 'Brak ekspanderów. Dodaj PCF8574, PCF8574A albo PCF8575.' }))]
    .filter(Boolean));
}

// Adds an own bus to the draft with the next free id ("i2c1"), off, without pins, at 100 kHz.
function addI2cBus() {
  let n = 1;
  while (boardView.i2cEdit.i2c.some(b => b.id === 'i2c' + n)) n++;
  boardView.i2cEdit.i2c.push({ id: 'i2c' + n, enabled: false, sda: null, scl: null, hz: 100000 });
  onBusEdit();
}

// Adds an expander to the draft (prefilled from the scan when given) and puts the focus on its name.
function addExpander(chip, bus, addr) {
  const d = boardView.i2cEdit;
  if (!d || d.expanders.length >= expMax()) return;
  const b = bus || (boardView.data.buses.board_bus ? 'board' : (d.i2c[0] && d.i2c[0].id));
  const e = { orig: null, name: 'Ekspander ' + (d.expanders.length + 1), chip: chip || 'pcf8574', bus: b,
    addr: null, int: null };
  d.expanders.push(e);
  e.addr = addr !== undefined ? addr : freeAddr(e.chip, b, e);
  onBusEdit();
  const row = $('#exp-row-' + (d.expanders.length - 1));
  if (row) {
    jumpTo($('#i2c-card'));
    $('input', row).focus();
  }
}

// "Dodaj jako ekspander" of an unknown address within the chips' ranges (0x20–0x27 PCF8574, 0x38–0x3F PCF8574A);
// null for another address.
function addAsExpanderButton(addr) {
  const chip = addr >= 0x38 && addr <= 0x3f ? 'pcf8574a' : (addr >= 0x20 && addr <= 0x27 ? 'pcf8574' : null);
  if (!chip || !boardView.i2cEdit || !i2cShown()) return null;
  const full = boardView.i2cEdit.expanders.length >= expMax();
  return h('button', { type: 'button', class: 'link needs-auth', text: 'Dodaj jako ekspander', disabled: full,
    title: full ? `najwyżej ${expMax()} ekspanderów` : '', onclick: () => addExpander(chip, scanBusId(), addr) });
}

// Bus id the scan pane shows: the chosen one, else the board bus, else the first saved own bus.
function scanBusId() {
  const b = boardView.data && boardView.data.buses;
  if (boardView.scanBus) return boardView.scanBus;
  if (!b || b.board_bus) return 'board';
  return (b.i2c && b.i2c[0] && b.i2c[0].id) || 'board';
}

// Query of the scan requests: "" for the board bus, "?bus=<id>" for an own bus.
function scanQuery() {
  const id = scanBusId();
  return id === 'board' ? '' : '?bus=' + encodeURIComponent(id);
}

// Fills the bus select of the scan pane (board bus and saved own buses); hidden with one choice or less.
function renderScanBusSelect() {
  const b = boardView.data.buses || {};
  const opts = (b.board_bus ? [['board', 'Magistrala płytki']] : []).concat((b.i2c || []).map(x => [x.id, x.id]));
  if (!opts.some(([v]) => v === boardView.scanBus)) boardView.scanBus = null;
  const sel = $('#i2c-bus');
  const cur = scanBusId();
  sel.replaceChildren(...opts.map(([v, t]) => h('option', { value: v, text: t, selected: v === cur })));
  $('#i2c-bus-field').hidden = opts.length < 2;
}

// ---------------------------------------------------------------- RS485 bus cards (PUT /api/board/buses, 0.2.54)

// Speeds of the "Prędkość" select (b/s), the parity and stop-bit choices: [value, Polish text].
// RS_BAUDS mirrors firmware board_model kBauds (lib/plugins/plugins_model bus_config.cpp, docs/clu-plugins.md rule 10).
var RS_BAUDS = [1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200];
var RS_PARITY = [['none', 'brak'], ['odd', 'nieparzysta'], ['even', 'parzysta']];
var RS_STOP = [[1, '1'], [1.5, '1,5'], [2, '2']];

// Badge of a running bus by rs485[].state of the last status: [level, word].
var RS_STATE = { ok: ['', 'działa'], driver_error: ['err', 'sterownik nie wystartował'],
  pin_conflict: ['err', 'pin w konflikcie'], off: ['', 'włączona'] };

// Copy of the RS485 bus list of a pin answer (fields of docs/api.md; de null when absent).
function rsCopy(data) {
  return ((data.buses && data.buses.rs485) || []).map(b => ({ id: b.id, name: b.name || '', enabled: !!b.enabled,
    uart: b.uart, tx: b.tx, rx: b.rx, de: b.de === undefined ? null : b.de, baud: b.baud, parity: b.parity,
    stop: b.stop }));
}

// Most RS485 buses the page offers: buses.max.uart on a board with the rs485 feature, else 0.
function rsMax() {
  const b = boardView.data && boardView.data.buses;
  return hasFeature('rs485') && b && b.max ? b.max.uart || 0 : 0;
}

// Draft RS485 user of `gpio` other than bus `self` (an enabled bus on its own pins): "RS485 rs485-2 TX"; "" if none.
function rsDraftUser(gpio, self) {
  for (const b of boardView.rsEdit || []) {
    if (b.id === self || !b.enabled || b.uart === 'board') continue;
    const use = [['tx', 'TX'], ['rx', 'RX'], ['de', 'DE']].find(([k]) => b[k] === gpio);
    if (use) return `RS485 ${b.id} ${use[1]}`;
  }
  return '';
}

// UART units bus `b` may take: the free units of the answer (uart_units) other draft buses do not hold, plus its
// own; "board" (the board connector) is not a choice of the select.
function rsUnits(b) {
  const free = ((boardView.data && boardView.data.buses.uart_units) || []).filter(u => u !== 'board' &&
    !(boardView.rsEdit || []).some(o => o !== b && o.uart === u));
  if (typeof b.uart === 'number' && !free.includes(b.uart)) free.push(b.uart);
  return free.sort((x, y) => x - y);
}

// Status entry of RS485 bus `id` in the last /api/status (rs485[]), or undefined.
function rsStatus(id) {
  return ((lastStatus && lastStatus.rs485) || []).find(x => x.id === id);
}

// True when the draft bus equals the saved one, so its status entry describes it.
function rsSavedSame(b) {
  const saved = (boardView.rsSaved || []).find(s => s.id === b.id);
  return !!saved && JSON.stringify(saved) === JSON.stringify(b);
}

// Badge of an RS485 card: off in the draft, the state of the saved unchanged bus, else on.
function rsBadge(b) {
  if (!b.enabled) return ['off', 'wyłączona'];
  const st = rsStatus(b.id);
  if (!rsSavedSame(b) || !st) return ['', 'włączona'];
  return RS_STATE[st.state] || ['err', st.state];
}

// Statistics line of a running bus ("1 204 zapytań · 3 bez odpowiedzi · 0 CRC · ostatni błąd 2 min temu").
function rsStats(b) {
  const st = rsStatus(b.id);
  if (!st || !rsSavedSame(b) || st.state !== 'ok') return 'Magistrala nie działa – brak statystyk.';
  const last = st.last_error && st.last_error !== 'none' && st.last_error_age_s !== null
    ? ` · ostatni błąd ${rs485Age(st.last_error_age_s)} temu` : '';
  // Thousands are grouped from four digits, as in the design ("1 204"); nf groups only from five in pl-PL.
  const n = v => v.toLocaleString('pl-PL', { useGrouping: 'always' });
  return `${n(st.tx_frames)} zapytań · ${n(st.timeouts)} bez odpowiedzi · ${n(st.crc_errors)} CRC${last}`;
}

// Pin select of field `key` of bus `b` (index `i`): pins with capability `cap` (DE: outputs that are not strapping
// pins), taken ones disabled with the owner; TX and RX keep each other apart; `none` is the empty option's text.
function rsPinSelect(b, i, key, cap, none) {
  const pins = ((boardView.data && boardView.data.pins) || [])
    .filter(p => p.gpio === b[key] || (p.caps & cap && !(key === 'de' && p.strapping)));
  const other = { tx: b.rx, rx: b.tx }[key];
  return i2cPinSelect(b, key, b.id, pins, `rs485[${i}].${key}`, `${b.id} ${key.toUpperCase()}`, none,
    other === null ? undefined : other);
}

// Select of field `key` of bus `b` from `choices` ([value, text]); the value keeps its type.
function rsChoice(b, i, key, choices) {
  const sel = h('select', { id: `f-rs485[${i}].${key}`, 'data-field': `rs485[${i}].${key}`, disabled: boardView.busy },
    ...choices.map(([v, t]) => h('option', { value: String(v), text: t, selected: v === b[key] })));
  sel.addEventListener('change', () => {
    const hit = choices.find(([v]) => String(v) === sel.value);
    b[key] = hit[0];
    onBusEdit();
  });
  return sel;
}

// Setting row of an RS485 card: label, control and the error line of the API field.
// `cls` adds a width class to the control cell.
function rsRow(label, ctl, field, cls) {
  return h('div', { class: 'srow' },
    h('div', { class: 'sl' }, h('label', { for: ctl.id, text: label })),
    h('div', { class: 'sc ' + (cls || '') }, ctl), h('p', { class: 'field-err', id: 'err-' + field, role: 'alert' }));
}

// Connection rows: the board connector as a fact, or the UART select (only with a choice), TX/RX and DE selects.
function rsWiring(b, i) {
  if (b.uart === 'board') {
    return [h('div', { class: 'srow' }, h('div', { class: 'sl' }, h('span', { class: 'lbl', text: 'Złącze' })),
      h('div', { class: 'sc' }, h('span', { class: 'rs-fact',
        text: 'GPIO15 / GPIO16 – złącze RS485 płytki (SP3485, kierunek automatyczny)' })))];
  }
  const rows = [];
  const units = rsUnits(b);
  if (units.length > 1) {
    rows.push(rsRow('UART', rsChoice(b, i, 'uart', units.map(u => [u, 'UART' + u])), `rs485[${i}].uart`));
  }
  const tx = rsPinSelect(b, i, 'tx', 16);
  const rx = rsPinSelect(b, i, 'rx', 32);
  rows.push(h('div', { class: 'srow' }, h('div', { class: 'sl' }, h('span', { class: 'lbl', text: 'TX, RX' })),
    h('div', { class: 'sc rs-pair' },
      i2cField('TX', tx, `rs485[${i}].tx`), i2cField('RX', rx, `rs485[${i}].rx`))));
  rows.push(rsRow('DE (kierunek)', rsPinSelect(b, i, 'de', 2,
    'brak – konwerter z automatycznym kierunkiem'), `rs485[${i}].de`));
  return rows;
}

// One RS485 card: head (LED, title, badge, switch), name, wiring, line settings, the transceiver note on board
// terminals, the footer with statistics and "Usuń magistralę"; a disabled bus shows only its head.
// In the GATE identity the first bus is the port of the GATE objects (Z-551): always on, no switch-off, no removal.
function rsCard(b, i) {
  const [lvl, word] = rsBadge(b);
  const gateBus = i === 0 && isGate(lastStatus);
  const sw = h('input', { type: 'checkbox', role: 'switch', checked: b.enabled, disabled: boardView.busy || gateBus,
    'aria-label': `Magistrala RS485 ${b.id} włączona` });
  sw.addEventListener('change', () => { b.enabled = sw.checked; onBusEdit(); });
  const name = h('input', { id: `f-rs485[${i}].name`, 'data-field': `rs485[${i}].name`, value: b.name,
    maxlength: '32', autocomplete: 'off', spellcheck: 'false', disabled: boardView.busy });
  name.addEventListener('change', () => { b.name = name.value; onBusTextCommit(); });
  const del = gateBus ? null : h('button', { type: 'button', class: 'quiet needs-auth', text: 'Usuń magistralę' });
  if (del) del.addEventListener('click', () => { boardView.rsEdit.splice(i, 1); onBusEdit(); });
  const baud = rsChoice(b, i, 'baud', (RS_BAUDS.includes(b.baud) ? RS_BAUDS : RS_BAUDS.concat([b.baud]))
    .map(v => [v, nf(v) + ' b/s']));
  return h('section', { class: 'pane bus rs', id: 'bus-' + b.id, tabindex: '-1', 'aria-label': `RS485 ${b.id}`,
    'data-on': String(b.enabled) },
    h('div', { class: 'bus-head' },
      h('span', { class: 'led ' + (lvl === 'err' ? 'err' : (b.enabled ? 'ok' : 'off')), 'aria-hidden': 'true' }),
      h('h3', {}, 'RS485 · ', h('span', { class: 'mono', translate: 'no', text: b.id })),
      h('span', { class: 'badge ' + lvl, text: word }),
      h('label', { class: 'switch needs-auth' }, sw)),
    gateBus ? h('p', { class: 'hint', text: 'W trybie bramki Modbus ta magistrala jest zawsze włączona.' }) : null,
    h('div', { class: 'needs-auth' },
      rsRow('Nazwa', name, `rs485[${i}].name`, 'w-m'),
      ...rsWiring(b, i),
      rsRow('Prędkość', baud, `rs485[${i}].baud`),
      isGate(lastStatus) ? h('p', { class: 'hint', text: 'Domyślne dla kanałów Modbus; obiekty ModbusRTU z OM ' +
        'ustawiają własną prędkość i parzystość.' }) : null,
      rsRow('Parzystość', rsChoice(b, i, 'parity', RS_PARITY), `rs485[${i}].parity`),
      rsRow('Bity stopu', rsChoice(b, i, 'stop', RS_STOP), `rs485[${i}].stop`),
      b.uart === 'board' ? null : h('p', { class: 'more', text: 'Zaciski płytki nie mają nadajnika RS485 – ' +
        'potrzebny moduł 3,3 V (MAX3485/SP3485) z automatycznym kierunkiem albo z DE/RE na wybranym pinie DE. ' +
        'Na obu końcach magistrali 120 Ω, wspólna masa; nadajnik 5 V wymaga konwertera poziomów na RO→RX.' })),
    h('p', { class: 'ro-only hint',
      text: `${b.name} · ${b.uart === 'board' ? 'złącze płytki' : 'UART' + b.uart} · ${nf(b.baud)} b/s` }),
    h('div', { class: 'bus-foot' }, h('span', { class: 'rs-stats', text: rsStats(b) }), del));
}

// Draws the RS485 cards (or the empty state) and the add button; nothing on a board without RS485.
function renderRs485() {
  const max = rsMax();
  $('#rs-list').hidden = !max;
  $('#rs-add').hidden = !max || !boardView.rsEdit || boardView.rsEdit.length >= max;
  if (!max || !boardView.rsEdit) return;
  const list = boardView.rsEdit;
  $('#rs-list').replaceChildren(...(list.length ? list.map(rsCard)
    : [h('p', { class: 'hint', text: 'Brak magistral RS485.' })]));
}

// Adds a bus to the draft (id from the position, "rs485-2"), off, 9600 b/s 8N1: on the board connector when the
// board has one (a free unit "board", or a saved bus on it) no other bus uses, else on the first free UART.
function addRs485() {
  const list = boardView.rsEdit;
  const own = (boardView.data.buses.uart_units || []).includes('board') ||
    (boardView.rsSaved || []).some(b => b.uart === 'board');
  const board = own && !list.some(b => b.uart === 'board');
  const unit = board ? 'board' : rsUnits({ uart: null })[0];
  list.push({ id: 'rs485-' + (list.length + 1), name: 'RS485', enabled: false, uart: unit === undefined ? null : unit,
    tx: null, rx: null, de: null, baud: 9600, parity: 'none', stop: 1 });
  onBusEdit();
}

// Page-side check of the RS485 draft (the firmware checks again with the same texts): name 1–32 characters, TX
// different from RX, one UART unit per bus.  Returns { field, message } or null.
function checkRs485() {
  const list = boardView.rsEdit || [];
  for (const [i, b] of list.entries()) {
    const len = [...b.name.trim()].length;
    if (len < 1 || len > 32) return { field: `rs485[${i}].name`, message: 'nazwa: 1–32 znaki' };
    if (b.uart !== 'board' && b.tx !== null && b.tx === b.rx) {
      return { field: `rs485[${i}].rx`, message: 'TX i RX muszą być różnymi pinami' };
    }
    const other = list.find((o, j) => j < i && o.uart === b.uart && b.uart !== null);
    if (other) {
      return { field: `rs485[${i}].uart`,
        message: `UART${b.uart === 'board' ? '' : b.uart} jest już używany: RS485 ${other.id}` };
    }
  }
  return null;
}
