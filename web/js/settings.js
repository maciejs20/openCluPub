// "Ustawienia" tab: the settings form of GET/POST /api/config (docs/api.md "Ustawienia"), its field
// checks (the same rules as lib/settings_model in the firmware), the save bar, the group outline and
// the Wi-Fi network list of /api/wifi/scan, the network links of the board (uplink choice, link list, MAC rows, access
// point mode, the restart that a change of the uplink or access point mode needs) and the Object Manager identity.
// ---------------------------------------------------------------- settings

var form = () => $('#cfg-form');
var configLoaded = null;
// Polish field names for the save bar, the backup restore summary and errors (also used by service.js).
var FIELD_NAMES = {
  hostname: 'nazwa openClu', wifi_ssid: 'sieć Wi-Fi', wifi_pass: 'hasło Wi-Fi',
  time_zone: 'strefa czasowa', ntp_server: 'serwer czasu', screen_off_s: 'wygaszanie ekranu',
  deep_sleep_auto: 'automatyczne usypianie', wifi_roaming: 'przechodzenie między punktami dostępu',
  light_sleep: 'uśpienie przy bezczynności', deep_sleep_s: 'czas do uśpienia', wake_interval_s: 'budzenie timerem',
  cpu_clock: 'taktowanie procesora',
  clu_sn: 'numer seryjny CLU', clu_pass: 'Secret Key',
  clu_identity: 'tożsamość w Object Managerze',
  ip_mode: 'tryb adresu IP', ip_addr: 'adres IP', ip_mask: 'maska podsieci', ip_gw: 'brama domyślna',
  ip_dns1: 'serwer DNS 1', ip_dns2: 'serwer DNS 2', net_uplink: 'łącze sieciowe', ap_mode: 'punkt dostępowy',
  screen_mode: 'tryb ekranu', smartpanel_skin: 'wygląd SmartPanel',
  mqtt_enabled: 'włączenie MQTT', mqtt_url: 'adres brokera', mqtt_user: 'użytkownik MQTT', mqtt_pass: 'hasło MQTT',
  mqtt_prefix: 'prefiks tematów', mqtt_client_id: 'identyfikator klienta', mqtt_keepalive_s: 'keepalive MQTT',
  mqtt_timeout_s: 'brak danych MQTT',
  mqtt_mirror_outputs: 'lustro wyjść', mqtt_mirror_inputs: 'lustro wejść',
  mqtt_temps_enabled: 'lustro temperatur', mqtt_temps_period_s: 'co ile temperatury',
  tfbus_module: 'typ modułu TF-Bus', tfbus_sn: 'numer seryjny modułu TF-Bus', tfbus_baud: 'prędkość TF-Bus',
  tfbus_temp_c: 'temperatura SmartPanelu', tfbus_light: 'jasność SmartPanelu',
  portal_enabled: 'rejestracja w portalu', portal_url: 'adres portalu', portal_token: 'token portalu',
  gate_alarm_pub_prefix: 'prefiks publikacji centrali', gate_alarm_sub_prefix: 'prefiks poleceń centrali',
  gate_alarm_arm: 'uzbrajanie', gate_alarm_disarm: 'rozbrajanie', gate_alarm_outputs: 'sterowanie wyjściami',
  gate_alarm_scenes: 'sceny jako wyjścia', gate_alarm_code: 'kod bramki',
};
// Secrets: GET never returns them, an empty field means "no change".
var SECRET_FIELDS = ['wifi_pass', 'mqtt_pass', 'portal_token', 'gate_alarm_code'];

// True when `name` is handled like a password: a secret field, or the Secret Key while GET /api/config gave only its
// `clu_pass_set` flag (not logged in, WB-2): empty = unchanged, only a typed value is sent.
function secretLike(name) {
  return SECRET_FIELDS.includes(name)
    || (name === 'clu_pass' && !!configLoaded && !('clu_pass' in configLoaded));
}
// Fields whose change makes the panel reconnect to the network (config_store: network and IP groups).
var NETWORK_FIELDS = ['hostname', 'wifi_ssid', 'wifi_pass', 'ip_mode', 'ip_addr', 'ip_mask', 'ip_gw', 'ip_dns1',
  'ip_dns2', 'net_uplink', 'ap_mode'];
// Fields whose change restarts the panel (docs/api.md, `restart: net_uplink`, `restart: identity`).
var RESTART_FIELDS = ['net_uplink', 'ap_mode', 'clu_identity', 'tfbus_module', 'tfbus_sn', 'tfbus_baud'];
// Polish names of the Object Manager identities (clu_identity, grenton.identity of /api/status).
var IDENTITY_NAMES = { clu: 'CLU z modułami', 'gate-modbus': 'Bramka Modbus', 'gate-alarm': 'Bramka alarmowa' };
// Confirmation of an identity change (accepted design, stage 28).
var IDENTITY_TEXT = 'Po zapisaniu openClu uruchomi się ponownie i Object Manager zobaczy inne urządzenie. ' +
  'Projekt trzeba wykryć w OM od nowa. W trybie bramki moduły TF-Bus nie działają, ' +
  'a magistrala RS485 rs485-1 zostanie włączona (domyślne piny płytki, gdy była wyłączona).';
// Polish names of the uplink values (net_uplink and net.uplink of /api/status).
var UPLINK_NAMES = { eth: 'Ethernet', wifi: 'Wi-Fi', wifi_sta: 'Wi-Fi', auto: 'Ethernet albo Wi-Fi' };
// Save bar of the settings pages (productSaveBar, openclu_page.js), built by initSettings() in boot.js.
var configBar = null;

// ---------------------------------------------------------------- field checks

// Message of a topic prefix field (mqtt_text prefix_valid after one trailing '/' is removed; empty allowed): ''
// when valid.
function prefixMessage(v) {
  const p = mqttPrefixNorm(v);
  const ok = p === '' || (MQTT_PREFIX_RE.test(p) && !/[+#]/.test(p) && p !== '/' && !/\/$|\/\//.test(p)
    && p.length <= 64);
  return ok ? '' : 'Znaki ASCII bez spacji, „+” i „#”, bez pustych poziomów („//”), nie sam „/”.';
}

// Dotted IPv4 without leading zeros (lib/settings_model ipv4_valid, strict).
var IPV4_RE = /^(?:(?:25[0-5]|2[0-4]\d|1\d\d|[1-9]?\d)\.){3}(?:25[0-5]|2[0-4]\d|1\d\d|[1-9]?\d)$/;
var HOSTNAME_RE = /^[A-Za-z0-9](?:[A-Za-z0-9-]{0,30}[A-Za-z0-9])?$/;
var NTP_RE = /^[A-Za-z0-9][A-Za-z0-9.-]*$/;
var PRINTABLE_RE = /^[\x20-\x7e]*$/;
var HEX64_RE = /^[0-9A-Fa-f]{64}$/;
// Value of setting `name` as loaded, in the form the page sends: clu_sn stored as 0 (GET /api/config gives the MAC
// number with clu_sn_auto) counts as 0.
function loadedValue(name) {
  return name === 'clu_sn' && configLoaded.clu_sn_auto === true ? 0 : configLoaded[name];
}

var SECRET_KEY_RE = /^[\x21-\x7e]{8}$/;
var IP_HINT = 'np. 192.0.2.50';
// MQTT (lib/mqtt_text): broker URL with the port, an exact topic prefix, a client id.
var MQTT_URL_RE = /^mqtt:\/\/[A-Za-z0-9](?:[A-Za-z0-9.-]{0,61}[A-Za-z0-9])?:([1-9]\d{0,4})$/;
// startupPortal registry URL: http://host[:port][/] without a path (lib/net/net_portal_reg parse_registry_url).
var PORTAL_URL_RE = /^http:\/\/[A-Za-z0-9.-]{1,63}(?::([1-9]\d{0,4}))?\/?$/;
// Bearer token: printable ASCII without space, at most 64 characters ("-" removes the stored one).
var PORTAL_TOKEN_RE = /^[\x21-\x7e]{0,64}$/;
var MQTT_PREFIX_RE = /^[\x21-\x7e]+$/;
var MQTT_CLIENT_RE = /^[A-Za-z0-9_-]*$/;
// Gateway code (lib/settings_model settings_gate_alarm.cpp): empty (no change), 1-5 digits, or "-" (removes it).
var GATE_CODE_RE = /^(?:\d{0,5}|-)$/;

// The prefix as the firmware stores it: one trailing '/' collapsed ("/kc868/" -> "/kc868"; lib/mqtt_text
// prefix_normalize), "/" alone and "a//" unchanged.
function mqttPrefixNorm(v) {
  return v.length > 1 && v.endsWith('/') && !v.endsWith('//') ? v.slice(0, -1) : v;
}

// Value of a dotted IPv4 text as an unsigned 32-bit number (the text must match IPV4_RE).
function ipv4Number(text) {
  return text.split('.').reduce((n, o) => ((n << 8) | Number(o)) >>> 0, 0);
}

// Message for a number field: '' when `v` is 0 or inside [min, max], else `range`.
function rangeOrZero(v, min, max, range) {
  if (!Number.isInteger(v)) return 'Wpisz liczbę całkowitą: ' + range + '.';
  return v === 0 || (v >= min && v <= max) ? '' : 'Dozwolone ' + range + '.';
}

// Message for a number field without the 0 exception: '' when `v` is inside [min, max], else `range`.
function inRange(v, min, max, range) {
  if (!Number.isInteger(v)) return 'Wpisz liczbę całkowitą: ' + range + '.';
  return v >= min && v <= max ? '' : 'Dozwolone ' + range + '.';
}

// Message for an optional IPv4 field (gateway, DNS): '' when empty or a valid address.
function optionalIpv4(v) {
  return v === '' || IPV4_RE.test(v) ? '' : `Poprawny adres IPv4 (${IP_HINT}) albo puste pole.`;
}

// Page mirrors of the settings limits (lib/core/settings_model settings_model.h; docs/api.md).  Each names its
// firmware constant; scripts/test/settings_limits.py checks the values against the firmware and index.html.
const SCREEN_OFF_MIN_S = 10;          // settings::kScreenOffMinS
const SCREEN_OFF_MAX_S = 86400;       // settings::kScreenOffMaxS
const DEEP_SLEEP_MIN_S = 30;          // settings::kDeepSleepMinS
const DEEP_SLEEP_MAX_S = 604800;      // settings::kDeepSleepMaxS
const WAKE_INTERVAL_MIN_S = 60;       // settings::kWakeIntervalMinS
const WAKE_INTERVAL_MAX_S = 604800;   // settings::kWakeIntervalMaxS
const CLU_SN_MAX = 2147483647;        // settings::kCluSnMax
const TFBUS_SN_MAX = 4294967294;      // settings::kTfbusSnBroadcast - 1 (the broadcast number is never a module's)
const TFBUS_BAUD_MIN = 9600;          // settings::kTfbusBaudMin
const TFBUS_BAUD_MAX = 250000;        // settings::kTfbusBaudMax
const TFBUS_TEMP_MIN = -200;          // settings::kTfbusTempMin (0.1 °C)
const TFBUS_TEMP_MAX = 500;           // settings::kTfbusTempMax (0.1 °C)
const TFBUS_LIGHT_MAX = 1000;         // settings::kTfbusLightMax (0.1 %)
const MQTT_KEEPALIVE_MIN_S = 10;      // settings::kMqttKeepaliveMinS
const MQTT_KEEPALIVE_MAX_S = 3600;    // settings::kMqttKeepaliveMaxS
const MQTT_TIMEOUT_MAX_S = 86400;     // settings::kMqttTimeoutMaxS
const MQTT_TEMPS_PERIOD_MIN_S = 10;   // settings::kMqttTempsPeriodMinS
const MQTT_TEMPS_PERIOD_MAX_S = 3600; // settings::kMqttTempsPeriodMaxS
const PORTAL_URL_MAX = 96;            // portal_reg::kUrlMax (lib/net/net_portal_reg)

// A whole number as the messages write it: from 10 000 up the thousands are separated by `sep` (Polish style),
// smaller numbers stay ungrouped ("9600").
function groupNum(n, sep = ' ') {
  const text = String(Math.abs(n));
  const grouped = Math.abs(n) >= 10000 ? text.replace(/\B(?=(\d{3})+$)/g, sep) : text;
  return (n < 0 ? '−' : '') + grouped;
}

// A value kept in tenths written with one decimal comma ("-200" -> "−20,0").
function tenths(n) {
  return (n < 0 ? '−' : '') + (Math.abs(n) / 10).toFixed(1).replace('.', ',');
}

// Checks of single fields: name -> function(value, form) returning '' or a Polish message.  The rules
// and ranges are those of lib/settings_model (docs/api.md), so the panel rejects nothing the page let
// through; the server's answer still decides.
var FIELD_CHECKS = {
  hostname: v => HOSTNAME_RE.test(v)
    ? '' : '1–32 znaki: litery, cyfry i myślnik, bez myślnika na początku i końcu.',
  wifi_pass: v => v === '' || (PRINTABLE_RE.test(v) && v.length >= 8 && v.length <= 63) || HEX64_RE.test(v)
    ? '' : '8–63 znaki ASCII albo 64 znaki szesnastkowe. Sieć bez hasła – zaznacz „Sieć otwarta”.',
  ntp_server: v => v === '' ? 'Wpisz serwer czasu.'
    : (NTP_RE.test(v) ? '' : 'Nazwa hosta albo adres IPv4: litery, cyfry, kropka i myślnik.'),
  screen_off_s: v => rangeOrZero(v, SCREEN_OFF_MIN_S, SCREEN_OFF_MAX_S,
    `0 (nigdy) albo ${groupNum(SCREEN_OFF_MIN_S)}–${groupNum(SCREEN_OFF_MAX_S)} s`),
  deep_sleep_s: v => rangeOrZero(v, DEEP_SLEEP_MIN_S, DEEP_SLEEP_MAX_S,
    `0 (nigdy) albo ${groupNum(DEEP_SLEEP_MIN_S)}–${groupNum(DEEP_SLEEP_MAX_S)} s`),
  wake_interval_s: v => rangeOrZero(v, WAKE_INTERVAL_MIN_S, WAKE_INTERVAL_MAX_S,
    `0 (tylko dotyk) albo ${groupNum(WAKE_INTERVAL_MIN_S)}–${groupNum(WAKE_INTERVAL_MAX_S)} s`),
  // 0 is sent only by the choice „Z adresu MAC” (the field is disabled then and not checked).
  clu_sn: v => inRange(v, 1, CLU_SN_MAX, `1–${groupNum(CLU_SN_MAX)} albo wybierz „Z adresu MAC”`),
  clu_pass: v => (v !== '' && !SECRET_KEY_RE.test(v) ? 'Dokładnie 8 znaków drukowalnych ASCII, bez spacji.' : ''),
  tfbus_sn: v => inRange(v, 1, TFBUS_SN_MAX, `1–${groupNum(TFBUS_SN_MAX)}`),
  tfbus_baud: v => inRange(v, TFBUS_BAUD_MIN, TFBUS_BAUD_MAX,
    `${groupNum(TFBUS_BAUD_MIN)}–${groupNum(TFBUS_BAUD_MAX)} bit/s`),
  tfbus_temp_c: v => inRange(v, TFBUS_TEMP_MIN, TFBUS_TEMP_MAX,
    `${tenths(TFBUS_TEMP_MIN)}–${tenths(TFBUS_TEMP_MAX)} °C, jedno miejsce po przecinku`),
  tfbus_light: v => inRange(v, 0, TFBUS_LIGHT_MAX,
    `${tenths(0)}–${tenths(TFBUS_LIGHT_MAX)}%, jedno miejsce po przecinku`),
  ip_addr: v => {
    if (v === '') return `Wpisz adres IPv4 (${IP_HINT}).`;
    const n = IPV4_RE.test(v) ? ipv4Number(v) : 0;
    return n !== 0 && n !== 0xffffffff ? '' : `Poprawny adres IPv4 (${IP_HINT}).`;
  },
  ip_mask: v => {
    if (v === '') return 'Wpisz maskę podsieci (np. 255.255.255.0).';
    const inv = IPV4_RE.test(v) ? (~ipv4Number(v)) >>> 0 : 0xffffffff;
    // Contiguous mask: the inverted mask is 2^k - 1 (and not all ones, i.e. not 0.0.0.0).
    return inv !== 0xffffffff && ((inv & (inv + 1)) >>> 0) === 0 ? '' : 'Ciągła maska IPv4, np. 255.255.255.0.';
  },
  ip_gw: optionalIpv4,
  ip_dns1: optionalIpv4,
  ip_dns2: optionalIpv4,
  mqtt_url: (v, f) => {
    if (v === '') return f.elements.mqtt_enabled.checked ? 'Włączone MQTT wymaga adresu brokera.' : '';
    const m = MQTT_URL_RE.exec(v);
    return m && Number(m[1]) <= 65535 ? '' : 'mqtt://host:port, port 1–65 535 (bez TLS).';
  },
  mqtt_user: v => PRINTABLE_RE.test(v) ? '' : 'Tylko znaki ASCII.',
  mqtt_pass: v => PRINTABLE_RE.test(v) ? '' : 'Tylko znaki ASCII.',
  mqtt_prefix: v => prefixMessage(v),
  gate_alarm_pub_prefix: v => prefixMessage(v),
  gate_alarm_sub_prefix: v => prefixMessage(v),
  gate_alarm_code: v => GATE_CODE_RE.test(v) ? '' : '1–5 cyfr albo „-” (usuwa kod).',
  mqtt_client_id: v => MQTT_CLIENT_RE.test(v) ? '' : 'Litery, cyfry, „-” i „_”.',
  mqtt_keepalive_s: v => Number.isInteger(v) && v >= MQTT_KEEPALIVE_MIN_S && v <= MQTT_KEEPALIVE_MAX_S
    ? '' : `Dozwolone ${groupNum(MQTT_KEEPALIVE_MIN_S)}–${groupNum(MQTT_KEEPALIVE_MAX_S)} s.`,
  mqtt_timeout_s: v => Number.isInteger(v) && v >= 0 && v <= MQTT_TIMEOUT_MAX_S
    ? '' : `Dozwolone 0–${groupNum(MQTT_TIMEOUT_MAX_S, '\u00a0')}\u00a0s.`,
  mqtt_temps_period_s: v => Number.isInteger(v) && v >= MQTT_TEMPS_PERIOD_MIN_S && v <= MQTT_TEMPS_PERIOD_MAX_S
    ? '' : `Dozwolone ${groupNum(MQTT_TEMPS_PERIOD_MIN_S)}–${groupNum(MQTT_TEMPS_PERIOD_MAX_S)} s.`,
  portal_url: v => {
    if (v === '') return '';
    const m = PORTAL_URL_RE.exec(v);
    const ok = m && v.length <= PORTAL_URL_MAX && (!m[1] || Number(m[1]) <= 65535);
    return ok ? '' : 'http://host albo http://host:port, bez ścieżki.';
  },
  portal_token: v => PORTAL_TOKEN_RE.test(v) ? '' : 'Do 64 znaków ASCII bez spacji.',
};

// Message for one form control ('' = valid).  Hidden and disabled fields are not checked: hidden ones
// (static address outside the "Stały" mode, settings the firmware does not know) hold the loaded
// values, which the panel accepted.
function fieldMessage(el) {
  if (el.disabled || el.closest('[hidden]') || el.type === 'checkbox' || el.type === 'radio') return '';
  const check = FIELD_CHECKS[el.name];
  if (check) return check(fieldValue(el), form());
  return el.checkValidity() ? '' : 'Nieprawidłowa wartość.';
}

// Checks one field and shows or clears its message (after an edit, on "change").
function checkField(el) {
  if (!el.name) return;
  setFieldError(el, fieldMessage(el));
}

// ---------------------------------------------------------------- form state

// First control of setting `name` in the settings form (a radio group such as ip_mode has several,
// and form.elements[name] is then a list without focus() or closest(); the checked one is preferred);
// null when there is none.
function fieldByName(name) {
  const sel = `[name="${CSS.escape(name)}"]`;
  // form.elements also holds the controls bound with form="cfg-form" outside the form (SmartPanel page).
  const bound = form().elements[name];
  return form().querySelector(sel + ':checked') || form().querySelector(sel) ||
    (bound instanceof Element ? bound : null);
}

// Controls of the settings the firmware knows (an older firmware may lack newer settings).
function editableFields() {
  // Of a radio group only the checked control carries the value.
  return Array.from(form().elements).filter(el => el.name && configLoaded &&
    (el.type !== 'radio' || el.checked) && (el.name in configLoaded || secretLike(el.name)));
}

// Tenths of a decimal text with at most one decimal (comma or dot, e.g. "21,5" -> 215); NaN otherwise.
function tenthsOf(text) {
  const m = /^(-?)(\d+)(?:[.,](\d))?$/.exec(text.trim().replace('−', '-'));
  if (!m) return NaN;
  const v = Number(m[2]) * 10 + Number(m[3] || 0);
  return m[1] ? -v : v;
}

// Decimal text of tenths with one decimal and a comma (215 -> "21,5", -5 -> "-0,5").
function tenthsText(v) {
  const n = Number(v);
  const sign = n < 0 ? '-' : '';
  const a = Math.abs(n);
  return `${sign}${Math.floor(a / 10)},${a % 10}`;
}

// Value of a control in the type of the API: bool, number (NaN when empty), tenths of a decimal field
// (data-tenths) or trimmed text.
function fieldValue(el) {
  if (el.type === 'checkbox') return el.checked;
  if (el.name === 'clu_sn') return cluSnValue(el);
  if ('tenths' in el.dataset) return tenthsOf(el.value);
  if (el.type === 'number' || 'number' in el.dataset) return el.value === '' ? NaN : Number(el.value);
  return el.value.trim();
}

// True for a form control that holds a firmware setting: named, and not a page-only control (the serial number mode).
function isSettingControl(el) {
  return !!el.name && el.name !== CLU_SN_MODE;
}

// Fills the form from a GET /api/config answer; hides the fields of settings it does not contain.
function fillForm(cfg) {
  const f = form();
  for (const el of f.elements) {
    if (!isSettingControl(el)) continue;
    const known = el.name in cfg || SECRET_FIELDS.includes(el.name) || (el.name + '_set') in cfg;
    // The whole setting row goes when the firmware does not know the setting.
    const wrap = el.closest('.srow') || el.closest('.field, .switch');
    if (wrap) wrap.hidden = !known;
    if (!(el.name in cfg)) continue;
    if (el.type === 'checkbox') el.checked = !!cfg[el.name];
    else if (el.type === 'radio') el.checked = el.value === String(cfg[el.name]);
    else if ('tenths' in el.dataset) el.value = tenthsText(cfg[el.name]);
    else el.value = cfg[el.name];
  }
  fillCluSn(cfg);
  // No TLS on the page (op. 2026-11-26): a stored mqtts:// address shows as mqtt://, so saving turns TLS off.
  if (f.elements.mqtt_url && 'mqtt_url' in cfg) f.elements.mqtt_url.value = mqttPlainUrl(cfg.mqtt_url);
  f.elements.wifi_pass.value = '';
  f.elements.wifi_pass.disabled = false;
  f.elements.mqtt_pass.value = '';
  f.elements.portal_token.value = '';
  // The gateway card exists on every page; an older page copy without it is skipped.
  if (f.elements.gate_alarm_code) f.elements.gate_alarm_code.value = '';
  $('#wifi-open').checked = false;
  setTag('wifi-pass-tag', cfg.wifi_pass_set, 'ustawione', 'brak');
  setTag('mqtt-pass-tag', cfg.mqtt_pass_set, 'ustawione', 'brak');
  setTag('portal-token-tag', cfg.portal_token_set, 'ustawiony', 'brak');
  setTag('ga-code-tag', cfg.gate_alarm_code_set, 'ustawiony', 'brak');
  fillSecretKey(cfg);
  $$('[aria-invalid]', f).forEach(el => setFieldError(el, ''));
  refreshForm();
}

// The Secret Key row: with the key (logged in) the field shows it and the tag is hidden; with only `clu_pass_set`
// the field is empty and the tag says whether a key is stored.
function fillSecretKey(cfg) {
  const tag = document.getElementById('grenton-pass-tag');
  if (!tag) return;
  tag.hidden = 'clu_pass' in cfg;
  if ('clu_pass' in cfg) return;
  form().elements.clu_pass.value = '';
  setTag('grenton-pass-tag', cfg.clu_pass_set, 'ustawiony – zaloguj się, aby zobaczyć', 'brak');
}

// Sets the small tag next to a password label: `yes` with the "set" look when `on`, else `no`.
function setTag(id, on, yes, no) {
  const el = document.getElementById(id);
  el.textContent = on ? yes : no;
  el.className = 'tag' + (on ? ' set' : '');
}

// Loads the settings into the form; a failure is shown above the form unless `quiet`.
async function loadConfig(quiet = false) {
  const msg = $('#cfg-load-msg');
  try {
    // With the login the answer carries the Secret Key (WB-2).
    configLoaded = await api('/api/config', { auth: true });
    fillForm(configLoaded);
    msg.textContent = '';
    blockConfigForm(false);
    loadMqttChannels();
  } catch (e) {
    // Never read: the fields hold the defaults of the page, not the panel's values, so they stay locked.
    if (!configLoaded) blockConfigForm(true);
    if (!quiet) {
      msg.replaceChildren('Nie udało się pobrać ustawień: ' + e.message + '. ',
        h('button', { type: 'button', class: 'link', text: 'Spróbuj ponownie', onclick: () => loadConfig() }));
    }
  }
}

// Locks (`on`) or unlocks every group of the settings form; a disabled fieldset keeps the own disabled
// state of its fields, so the read-only lock of auth.js is not touched.
function blockConfigForm(on) {
  $$('fieldset.group', form()).forEach(fs => { fs.disabled = on; });
}

// Fields changed against the loaded settings, as the POST body.  An empty password = no change;
// "Sieć otwarta" sends an empty Wi-Fi password.
function changedFields() {
  if (!configLoaded) return {};
  const out = {};
  for (const el of editableFields()) {
    const v = fieldValue(el);
    if (secretLike(el.name)) {
      if (v) out[el.name] = v;
    } else if (v !== loadedValue(el.name)) {
      out[el.name] = v;
    }
  }
  if ($('#wifi-open').checked) out.wifi_pass = '';
  return out;
}

// Hints of the time fields: the entered value as a human duration ("1 min"), the meaning of 0
// where 0 is allowed, and the allowed range (the hint's first text) while the field is empty or wrong.
function updateDurations() {
  for (const hint of $$('[data-dur]')) {
    const el = form().elements[hint.dataset.dur];
    if (!el) continue;
    if (!hint.dataset.base) hint.dataset.base = hint.textContent.replace(/\s+/g, ' ').trim();
    const v = Number(el.value);
    let text = hint.dataset.base;
    if (el.value !== '' && v === 0 && hint.dataset.zero) text = hint.dataset.zero;
    else if (el.value !== '' && Number.isInteger(v) && v > 0 && !fieldMessage(el)) {
      // One unit only (op. 2026-11-26): "45 s", "1 min", "1 min 30 s", "2 h 5 min"; never "60 s · 1 min".
      text = fmtDuration(v);
    }
    hint.textContent = text;
  }
}

// Rows that matter only while a switch is on: hidden while the switch row is shown and off (a firmware
// without that switch keeps them visible).
function showWhenOn(wrapId, switchId) {
  const sw = document.getElementById(switchId);
  const row = sw && sw.closest('.srow');
  document.getElementById(wrapId).hidden = !!row && !row.hidden && !sw.checked;
}

// Address fields of the IP mode: the static address only in "Stały", the address given by Object
// Manager (om_* of /api/config) only in "Grenton".
function refreshIpFields() {
  const f = form();
  const mode = f.elements.ip_mode ? f.elements.ip_mode.value : 'clu';
  const ipModeKnown = !$('#f-ip-mode-wrap').hidden;
  $('#ip-static').hidden = !ipModeKnown || mode !== 'static';
  const grentonWrap = $('#f-ip-grenton-wrap');
  // The address from Object Manager exists only with the CLU emulation (Z-935 D13).
  grentonWrap.hidden = !ipModeKnown || mode !== 'clu' || !hasFeature('clu');
  if (grentonWrap.hidden) return;
  const cfg = configLoaded || {};
  const omAddr = cfg.om_ip_addr || '';
  $('#f-ip-grenton-facts').hidden = !omAddr;
  setText('f-ip-grenton-addr', omAddr || '–');
  setText('f-ip-grenton-mask', cfg.om_ip_mask || '–');
  setText('f-ip-grenton-gw', cfg.om_ip_gw || '–');
  setText('f-ip-grenton-dns1', cfg.om_ip_dns1 || '–');
  setText('f-ip-grenton-dns2', cfg.om_ip_dns2 || '–');
  setText('f-ip-grenton-hint', omAddr
    ? `Zmiana sieci ${boardNetName(boardInfo)} albo usunięcie projektu wraca do adresu z routera (DHCP).`
    : 'Object Manager jeszcze nie nadał adresu – do tego czasu adres przydziela router (DHCP).');
}

// Save bar and group dots: names of the unsaved fields, the shared restart note for a change that restarts
// openClu, the product's note when saving only reconnects it, a dot on every group of the outline that holds a
// change.
function refreshSaveBar(changed) {
  const keys = Object.keys(changed);
  const restart = restartChange(keys);
  // The bar sits outside the form: shown only on the two pages that hold settings fields.
  if (configBar) {
    configBar.setDirty(keys.length > 0 && CONFIG_TABS.includes(activeTab),
      { changed: keys.map(k => FIELD_NAMES[k] || k), restart });
  }
  const note = $('#save-note');
  if (note) note.hidden = restart || !keys.some(k => NETWORK_FIELDS.includes(k));
  // Changes per group: the dot on the group's chip and the count badge in the group's head.
  const perGroup = {};
  for (const k of keys) {
    const el = fieldByName(k);
    const set = el && el.closest('fieldset');
    if (set) perGroup[set.id] = (perGroup[set.id] || 0) + 1;
  }
  settingsTabButtons().forEach(b => b.toggleAttribute('data-changed', !!perGroup['g-' + b.getAttribute('data-tab')]));
  $$('fieldset.group').forEach(set => {
    const badge = $('.gbadge', set);
    const c = perGroup[set.id] || 0;
    badge.hidden = c === 0;
    badge.textContent = c ? `${c} ${plural(c, 'zmiana', 'zmiany', 'zmian')}` : '';
  });
}

// Leaves the "SmartPanel" page (screen mode and preview) for "Przegląd" on a board without the display
// feature; the page and its navigation entry are shown or hidden by applyBoard (boot.js, [data-feature]).
function refreshScreenGroup() {
  if (boardInfo && !hasFeature('display') && activeTab === 'screen') selectTab('status');
}

// True when the settings form holds a change not saved yet (the same changedFields() the save bar shows); the login
// hook then keeps the form instead of reading the panel again (R04-06).
function settingsUnsaved() {
  return Object.keys(changedFields()).length > 0;
}

// Redraws everything that depends on the field values (after every edit and load).
function refreshForm() {
  refreshSaveBar(changedFields());
  showWhenOn('ds-time', 'f-ds-auto');
  showWhenOn('mqtt-detail', 'f-mqtt-on');
  showWhenOn('mqtt-temps-detail', 'f-mqtt-temps');
  updateDurations();
  markPickedNetwork();
  refreshIpFields();
  refreshNetGroup();
  refreshIdentityRow();
  refreshTfbusModules();
  refreshCpuClocks();
  refreshScreenGroup();
  refreshMqttGroup();
  syncCluSn();
  refreshSettingsTabs();
}

// ---------------------------------------------------------------- MQTT group

var mqttChannels = [];    // channels of GET /api/plugins/config?id=mqtt (the feedback warning of the temperatures)
var mqttModules = null;   // GET /api/clu/devices (the mirror example); null = unknown

// TLS on the page (op. 2026-11-26): the page offers no TLS.  Returns the address `url` with a leading "mqtts://"
// replaced by "mqtt://" (host and port kept), any other text unchanged.  Pure.
function mqttPlainUrl(url) {
  return typeof url === 'string' && /^mqtts:\/\//.test(url) ? 'mqtt://' + url.slice(8) : url;
}

// Shows the notice of a stored TLS address (the loaded mqtt_url starts with mqtts://; fillForm() shows it as
// mqtt://, so saving the form turns TLS off) and refreshes the publish example.
function refreshMqttGroup() {
  const f = form();
  if (!f.elements.mqtt_url) return;
  const stored = configLoaded && configLoaded.mqtt_url;
  const note = $('#mqtt-tls-off');
  if (note) note.hidden = !(typeof stored === 'string' && stored !== mqttPlainUrl(stored));
  refreshMqttPublish();
}

// Mirror family of a catalogue port (lib/mqtt_model mirror_kind/mirror_output): 'out' for DOUT and AnalogOUT, 'in'
// for DIN, AnalogIN and the supply voltage, '' for a port that is never mirrored (1-Wire and SmartPanel sensors).
function mirrorFamily(port) {
  if (port.kind === 'out' || (port.kind === 'value_out' && port.value === 'analog_out')) return 'out';
  if (port.kind === 'in' || (port.kind === 'value' && (port.value === 'analog_in' || port.value === 'voltage'))) {
    return 'in';
  }
  return '';
}

// Mirrored ports of the module list: [{family, name}] with the firmware's port name (mirror_port_name): the bound
// channel upper-case ("rel/k1" -> "K1"), else and for a channel name shared within the family "<SN>_<PORT ID>".
function mirrorPorts(devices) {
  const list = [];
  for (const mod of (devices && devices.modules) || []) {
    const type = (devices.types || []).find(t => t.name === mod.type);
    for (const port of (type && type.ports) || []) {
      const family = mirrorFamily(port);
      if (!family) continue;
      const target = (mod.ports || {})[port.id] || '';
      const cut = target.indexOf('/');
      const chan = cut >= 0 ? target.slice(cut + 1).toUpperCase() : '';
      list.push({ family, chan: chan.length <= 24 ? chan : '', serial: `${mod.sn}_${port.id}`.toUpperCase() });
    }
  }
  return list.map(p => ({ family: p.family, name: p.chan && list.filter(o => o.family === p.family &&
    o.chan === p.chan).length === 1 ? p.chan : p.serial }));
}

// Live example of the topics under the prefix being typed: the first mirrored input and output of the module list
// (or K1 / DI1 as on the KC868-A8 when the list is unknown), a 1-Wire sensor and the status; a family whose switch is
// off is shown muted.  Also the warning when an input channel subscribes under <prefix>/temp/ (it would receive the
// panel's own readings).
function refreshMqttPublish() {
  const f = form();
  if (!f.elements.mqtt_temps_enabled) return;
  const typed = mqttPrefixNorm(f.elements.mqtt_prefix.value.trim());
  const prefix = typed || '/cluBridge/' + (f.elements.hostname.value.trim() || 'nazwa');
  const ports = mirrorPorts(mqttModules);
  const first = fam => (ports.find(p => p.family === fam) || {}).name;
  const rom = (((mqttModules && mqttModules.modules) || []).map(m => (m.ports || {}).temp || '')
    .find(t => t.startsWith('onewire/')) || 'onewire/28b4c73bb222074a').slice(8);
  const rows = [
    [`${prefix}/in/${first('in') || 'DI1'}`, '0 / 1', f.elements.mqtt_mirror_inputs.checked],
    [`${prefix}/out/${first('out') || 'K1'}`, '0 / 1', f.elements.mqtt_mirror_outputs.checked],
  ];
  if (hasFeature('onewire')) {
    rows.push([`${prefix}/temp/${rom}`, '{"temp":21.7}', f.elements.mqtt_temps_enabled.checked]);
  }
  rows.push([`${prefix}/status`, 'online / offline', true]);
  const ul = $('#mqtt-topics-ex');
  ul.replaceChildren(...rows.map(([topic, payload, on]) => {
    const li = document.createElement('li');
    li.className = on ? '' : 'off';
    const t = document.createElement('span');
    t.textContent = topic;
    const v = document.createElement('span');
    v.textContent = on ? payload : 'wyłączone';
    li.append(t, v);
    return li;
  }));
  const under = prefix + '/temp/';
  const loop = f.elements.mqtt_temps_enabled.checked &&
    mqttChannels.find(c => c.dir === 'in' && typeof c.topic === 'string' && c.topic.startsWith(under));
  const warn = $('#mqtt-temps-loop');
  warn.hidden = !loop;
  const name = loop ? loop.name || loop.id : '';
  warn.textContent = loop ? `Ten temat publikuje sam openClu – kanał „${name}” odbierze własne odczyty.` : '';
}

// Reads the MQTT channels and the module list (quietly: an older firmware has no MQTT plugin).  Only on an image with
// the MQTT channel plugin (derived board feature "mqtt_channels": MQTT with the CLU emulation and its routes, not the
// gatealarm image without channels, not the tfbus image whose broker serves only the notifications); before the first
// status nothing is asked (applyBoard calls it again).
async function loadMqttChannels() {
  const features = boardInfo ? boardFeatures(boardInfo) : [];
  if (!features.includes('mqtt_channels')) return;
  try {
    const cfg = await api('/api/plugins/config?id=mqtt');
    mqttChannels = Array.isArray(cfg.channels) ? cfg.channels : [];
  } catch (_) {
    mqttChannels = [];
  }
  mqttModules = await api('/api/clu/devices').catch(() => null);
  refreshMqttGroup();
}

// Shows `text` under the field of `el` (aria-invalid and aria-describedby); an empty text clears it.
function setFieldError(el, text) {
  const field = el.closest('.field') || el.parentElement;
  let p = $('.field-err', field);
  if (!text) {
    el.removeAttribute('aria-invalid');
    el.removeAttribute('aria-describedby');
    if (p) p.remove();
    return;
  }
  if (!p) {
    p = h('p', { class: 'field-err', id: 'err-' + el.name });
    field.append(p);
  }
  p.textContent = text;
  el.setAttribute('aria-invalid', 'true');
  el.setAttribute('aria-describedby', p.id);
}

// Checks every field before saving; shows each message and focuses the first wrong field.
// Returns true when all fields are valid.
function validateForm() {
  let first = null;
  for (const el of editableFields()) {
    const text = fieldMessage(el);
    setFieldError(el, text);
    if (text && !first) first = el;
  }
  if (first) {
    revealSettingsField(first);
    first.focus();
  }
  return !first;
}

// Puts the fields of a successful save into the loaded settings (a secret as its "_set" flag) and
// fills the form from them, so the save bar clears without a new read.
function applySaved(body) {
  for (const [k, v] of Object.entries(body)) {
    if (secretLike(k)) configLoaded[k + '_set'] = v !== '';
    else configLoaded[k] = v;
  }
  fillForm(configLoaded);
}

// Form submit: checks, sends the changed fields, reloads the settings (quietly when the panel reconnects
// to the network: the read may fail then).  An error naming a field
// (`field` of the answer) is shown under that field, any other one as a toast.
async function saveConfig() {
  if (!validateForm()) return;
  const body = changedFields();
  if (!Object.keys(body).length) return;
  const restart = restartChange(Object.keys(body));
  const text = 'clu_identity' in body ? IDENTITY_TEXT : restartText(body);
  if (restart && !(await ask({ title: 'Zapisać i uruchomić openClu ponownie?', body: [text],
    ok: 'Zapisz i uruchom ponownie' }))) return;
  try {
    const r = await api('/api/config', { method: 'POST', body });
    // The panel took the values, so they are the loaded settings now, also when the reload below
    // fails: a network change can cut the connection right after the answer (access point mode).
    applySaved(body);
    if (restart) {
      waitForUplinkRestart(body);
      return;
    }
    await loadConfig(r.network_restart);
    toast('Zapisano zmiany.');
    if (r.network_restart) {
      toast('openClu łączy się ponownie z siecią. Jeśli zmieni adres, otwórz stronę pod nowym.', '', 9000);
    }
  } catch (e) {
    const el = e.field && fieldByName(e.field);
    if (el) {
      setFieldError(el, e.message);
      el.focus();
    } else {
      toast('Nie zapisano: ' + e.message, 'err', 7000);
    }
  } finally {
    // The bar follows the remaining changes (restart note or plain save).
    refreshSaveBar(changedFields());
  }
}

// ---------------------------------------------------------------- Wi-Fi networks

var scanBusy = false;

// Marks the network of the SSID field in the scan list.
function markPickedNetwork() {
  const ssid = form().elements.wifi_ssid.value.trim();
  $$('#wifi-scan-list button').forEach(b => b.setAttribute('aria-pressed', String(b.dataset.ssid === ssid)));
}

// One row of the scan list (F23): signal bars, name, „połączona” for the network the panel uses now, the signal
// in dBm and secured or open; a click picks the network.  The panel sends the list strongest first (docs/api.md).
function networkItem(n) {
  const bars = h('span', { class: 'bars b' + n.bars, 'aria-hidden': 'true' }, h('i'), h('i'), h('i'), h('i'));
  const net = (lastStatus && lastStatus.net) || {};
  const current = net.mode !== 'ap' && !!net.ssid && net.ssid === n.ssid;
  const meta = `${current ? 'połączona · ' : ''}${fmtDbm(n.rssi)} · ${n.secure ? 'zabezpieczona' : 'otwarta'}`;
  const b = h('button', { type: 'button', 'aria-pressed': 'false', title: `${n.ssid} – ${fmtDbm(n.rssi)}` },
    bars, h('span', { class: 'ssid', text: n.ssid, translate: 'no' }),
    h('span', { class: 'meta' + (current ? ' current' : ''), text: meta }));
  b.dataset.ssid = n.ssid;
  b.addEventListener('click', () => pickNetwork(n));
  return h('li', {}, b);
}

// Puts a picked network into the form: SSID, "Sieć otwarta" for an open one, focus on the password of
// a secured one.
function pickNetwork(n) {
  const f = form();
  f.elements.wifi_ssid.value = n.ssid;
  const open = $('#wifi-open');
  open.checked = !n.secure;
  open.dispatchEvent(new Event('change'));
  if (n.secure) f.elements.wifi_pass.focus();
  refreshForm();
}

// "Szukaj sieci": starts a scan (`refresh` = a new one) and polls until it ends or the poll limit.
// The scan switches the radio channels, so an access point client can lose the page for a moment:
// a single failed read during the polling does not end the scan.
async function scanWifi(refresh = false) {
  if (scanBusy) return;
  scanBusy = true;
  const btn = $('#wifi-scan');
  const msg = $('#wifi-scan-msg');
  btn.disabled = true;
  const ap = lastStatus && lastStatus.net && lastStatus.net.mode === 'ap';
  msg.textContent = 'Szukanie sieci…' + (ap ? ' Połączenie ze stroną może zniknąć na 2–3 s.' : '');
  try {
    let r = await api('/api/wifi/scan' + (refresh ? '?refresh=1' : ''), { method: 'POST' });
    for (let i = 0; r.scanning && i < SCAN_POLL_LIMIT; i++) {
      await new Promise(res => setTimeout(res, SCAN_POLL_MS));
      try {
        r = await api('/api/wifi/scan');
      } catch (e) {
        if (e.status !== 0) throw e;
      }
    }
    // Strongest first even if an older panel sends another order.
    const list = (r.networks || []).slice().sort((a, b) => b.rssi - a.rssi);
    const ul = $('#wifi-scan-list');
    ul.replaceChildren(...list.map(networkItem));
    ul.hidden = list.length === 0;
    markPickedNetwork();
    if (r.scanning) msg.textContent = 'Szukanie trwa zbyt długo – spróbuj ponownie.';
    else if (!list.length) msg.textContent = r.failed ? 'Szukanie nieudane – spróbuj ponownie.'
        : 'Nie znaleziono sieci w zasięgu.';
    else msg.textContent = `${list.length} ${plural(list.length, 'sieć', 'sieci', 'sieci')} w zasięgu` +
      (r.failed ? ' (ostatnie szukanie nieudane – lista wcześniejsza)' : '') + '. Wybierz, aby wpisać nazwę.';
  } catch (e) {
    msg.textContent = 'Szukanie nieudane: ' + e.message;
  } finally {
    scanBusy = false;
    btn.disabled = false;
  }
}

// ---------------------------------------------------------------- Grenton identity

// Row „Tożsamość w Object Managerze”: only on a board with two identities (board.identities); the hint line when
// the saved identity differs from the one running (grenton.identity of /api/status).
function refreshIdentityRow() {
  const ids = (boardInfo && boardInfo.identities) || ['clu'];
  const cfg = configLoaded || {};
  $('#f-identity-wrap').hidden = ids.length < 2 || !('clu_identity' in cfg);
  const running = lastStatus && lastStatus.clu && lastStatus.clu.identity;
  const saved = cfg.clu_identity;
  const pending = !!(running && saved && saved !== running);
  $('#identity-hint').hidden = !pending;
  if (pending) {
    setText('identity-hint',
      `Zapisane: ${IDENTITY_NAMES[saved]} · działa: ${IDENTITY_NAMES[running]} – zadziała po restarcie`);
  }
}

// ---------------------------------------------------------------- TF-Bus module

// "Typ modułu": only the types the board offers (board.tfbus_modules) can be chosen; the others are hidden.  The
// rows of one type (data-tfbus-type, the SmartPanel sensor values) are shown only while that type is chosen and the
// firmware knows the setting (fillForm hides unknown ones).
function refreshTfbusModules() {
  const sel = document.getElementById('f-tfbus-module');
  if (!sel) return;
  const offered = (boardInfo && boardInfo.tfbus_modules) || [];
  for (const opt of sel.options) {
    const on = offered.includes(opt.value);
    opt.hidden = !on;
    opt.disabled = !on;
  }
  $$('[data-tfbus-type]').forEach(row => {
    const input = row.querySelector('input');
    const known = !!(configLoaded && input && input.name in configLoaded);
    row.hidden = !known || row.dataset.tfbusType !== sel.value;
  });
}

// ---------------------------------------------------------------- CPU clock

// "Taktowanie procesora": only the values the board offers (board.cpu_clocks, Z-1014: no "auto" on a board that cannot
// lower the clock) can be chosen; before the board is known every value stays.
function refreshCpuClocks() {
  const sel = document.getElementById('f-cpu-clock');
  if (!sel || !boardInfo || !Array.isArray(boardInfo.cpu_clocks)) return;
  for (const opt of sel.options) {
    const on = boardInfo.cpu_clocks.includes(opt.value);
    opt.hidden = !on;
    opt.disabled = !on;
  }
}

// ---------------------------------------------------------------- network links

// True when saving the changed fields `keys` restarts the panel: the uplink or the access point mode, or any
// network field while the panel is in service mode (saving the group ends it with a restart).
function restartChange(keys) {
  const service = !!(lastStatus && lastStatus.net && lastStatus.net.service_mode);
  return keys.some(k => RESTART_FIELDS.includes(k) || (service && NETWORK_FIELDS.includes(k)));
}

// Body of the restart confirmation for the saved fields `body`: where the panel will answer after the restart
// (the static address or the DHCP address of the chosen uplink).
function restartText(body) {
  const cfg = { ...configLoaded, ...body };
  const where = cfg.ip_mode === 'static' && cfg.ip_addr ? `pod adresem ${cfg.ip_addr}`
    : `pod adresem z DHCP łącza ${UPLINK_NAMES[cfg.net_uplink] || 'Wi-Fi'}`;
  return `openClu uruchomi się ponownie i będzie dostępny ${where}. ` +
    'Strona spróbuje połączyć się sama.';
}

// After a save that restarts the panel: waits for it with the reconnect loop (status.js); when it does not come
// back at the old address, the header names that address (renderDevice).
async function waitForUplinkRestart(body) {
  const cfg = { ...configLoaded, ...body };
  toast('Zapisano. openClu uruchamia się ponownie…');
  const back = await waitForRestart();
  if (back) {
    toast('openClu znowu działa.');
    loadConfig(true);
    return;
  }
  movedHint = { ip: location.hostname, host: cfg.hostname };
  renderDevice();
}

// Link list of the „Sieć” group: one entry per interface of /api/status net.links (LED, name, detail).
function renderLinks(net) {
  const items = (net.links || []).map(l => {
    const [level, raw] = linkState(l, net);
    // A no-break space before each "·" keeps the separator at the end of a line, never at the start (F17).
    const text = raw.replace(/ · /g, '\u00a0· ');
    return h('li', {}, h('span', { class: 'led ' + level, 'aria-hidden': 'true' }),
      h('p', {}, h('b', { text: LINK_NAMES[l.link] || l.link }), h('span', { text, translate: 'no' })));
  });
  $('#net-links').replaceChildren(...items);
}

// Interface names of the MAC row labels (net.links `link` → „Adres MAC (Wi-Fi)”).
const MAC_NAMES = { eth: 'Ethernet', wifi_sta: 'Wi-Fi', wifi_ap: 'punkt dostępowy' };

// Interfaces of net.links whose MAC the „Sieć” group shows: Ethernet and the Wi-Fi station always (when listed),
// the access point only while it runs and its MAC differs from the station's.
function macLinks(net) {
  const links = (net.links || []).filter(l => l.mac);
  const sta = links.find(l => l.link === 'wifi_sta');
  return links.filter(l => l.link !== 'wifi_ap' || (l.state === 'up' && (!sta || sta.mac !== l.mac)));
}

// Read-only MAC rows of the „Sieć” group („Adres MAC (Ethernet)”), the uplink marked „aktywne”; the
// address is
// selectable as a whole for copying.  Rebuilt only when the shown set changes.
function renderMacs(net) {
  const links = macLinks(net);
  const key = links.map(l => `${l.link}=${l.mac}=${l.link === net.uplink}`).join(',');
  const box = $('#net-macs');
  if (box.dataset.key === key) return;
  box.dataset.key = key;
  box.replaceChildren(...links.map(l => {
    const lbl = h('p', { class: 'lbl', text: `Adres MAC (${MAC_NAMES[l.link] || l.link})` });
    const sl = h('div', { class: 'sl' }, lbl);
    if (l.link === net.uplink) sl.append(h('span', { class: 'tag set', text: 'aktywne' }));
    const mac = h('span', { class: 'mac num', text: l.mac, translate: 'no' });
    return h('div', { class: 'field srow' }, sl, h('div', { class: 'sc' }, mac));
  }));
}

// The uplink rows of the „Sieć” group: the choice (more than one uplink offered; else a fixed line, none for a
// Wi-Fi-only board) and the saved ≠ running uplink hint.  `running` is the running uplink ('eth', 'wifi' or '').
function refreshUplinkRows(uplinks, cfg, running) {
  const known = 'net_uplink' in cfg;
  const choice = uplinks.length > 1;
  $('#f-uplink-wrap').hidden = !known || (!choice && uplinks[0] === 'wifi');
  $('#f-uplink-seg').hidden = !choice;
  $$('#f-uplink-seg input').forEach(el => { el.closest('label').hidden = !uplinks.includes(el.value); });
  $('#f-uplink-fixed').hidden = choice;
  // Without Wi-Fi on the board Ethernet is the only link (no configuration access point either).
  const ethText = hasFeature('wifi') ? 'Ethernet (Wi-Fi tylko do pierwszej konfiguracji)' : 'Ethernet (bez Wi-Fi)';
  setText('f-uplink-fixed', uplinks[0] === 'eth' ? ethText : UPLINK_NAMES[uplinks[0]] || uplinks[0]);
  // Saved and running uplink differ (auto runs either): the change waits for a restart.
  const saved = cfg.net_uplink;
  const pending = known && running && saved && saved !== 'auto' && saved !== running;
  $('#uplink-hint').hidden = !pending;
  $('#uplink-reboot').hidden = !pending;
  if (pending) {
    setText('uplink-hint',
      `Zapisane: ${UPLINK_NAMES[saved]} · działa: ${UPLINK_NAMES[running]} – zadziała po restarcie`);
  }
}

// The running uplink of the status `net`: 'eth', 'wifi', or '' without one.
function runningUplink(net) {
  if (!net.uplink || net.uplink === 'none') return '';
  return net.uplink === 'eth' ? 'eth' : 'wifi';
}

// Note under „Uśpienie przy bezczynności”: shown while the status reports the setting refused by the board
// (power.light_sleep_refused, Z-1018).
function refreshLightSleepNote(status) {
  const note = $('#light-sleep-refused');
  if (note) note.hidden = !((status && status.power) || {}).light_sleep_refused;
}

// Rows of the „Sieć” group that depend on the board and the status: the uplink rows (refreshUplinkRows), the Wi-Fi
// rows (Wi-Fi allowed as uplink), the access point mode (more than one mode), the link of the IP mode and the
// service mode hint.
function refreshNetGroup() {
  const bn = (boardInfo && boardInfo.net) || {};
  const uplinks = bn.uplinks || ['wifi'];
  const apModes = bn.ap_modes || [];
  const cfg = configLoaded || {};
  const net = (lastStatus && lastStatus.net) || {};
  const f = form();
  const running = runningUplink(net);
  refreshUplinkRows(uplinks, cfg, running);
  const wifi = hasFeature('wifi') && uplinks.some(u => u === 'wifi' || u === 'auto');
  $$('[data-wifi-row]').forEach(row => { row.hidden = !wifi; });
  $('#f-ap-wrap').hidden = !('ap_mode' in cfg) || 2 > apModes.length;
  $$('#f-ap-mode option').forEach(o => { o.hidden = o.disabled = !apModes.includes(o.value); });
  const linkHint = $('#ip-mode-link');
  linkHint.hidden = !uplinks.includes('eth');
  const target = f.elements.net_uplink && f.elements.net_uplink.value;
  const ipLink = target === 'auto' || !target ? running || uplinks[0] : target;
  setText('ip-mode-link', `Dotyczy łącza: ${UPLINK_NAMES[ipLink] || 'Ethernet'}`);
  $('#net-service-hint').hidden = !net.service_mode;
  refreshLightSleepNote(lastStatus);
  renderLinks(net);
  renderMacs(net);
}
