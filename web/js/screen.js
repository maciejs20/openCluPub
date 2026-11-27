// Screen preview of the "SmartPanel" page: the real panel screen from GET /api/screen (docs/api.md, 16-byte
// header and RGB565 pixels, raw or run-length packed) drawn on a canvas.  Images are fetched only on
// request: "Pokaż ekran" (then "Odśwież obraz") shows the frame of this moment and "Zapisz PNG" saves
// a fresh frame as a PNG file.  While the SmartPanel tab is open and the browser tab visible the preview
// also refreshes every SCREEN_AUTO_MS (operator decision 2026-10-13).  Every image request wakes a
// sleeping screen first (variant B, also the automatic one: the panel does not sleep while this tab is
// open and visible); "Obudź ekran" (POST /api/screen/wake) only wakes it.  Neither needs a login.  A
// controller without a screen (display.state "none") shows no preview.  Logged in (auth.js "admin"), a press,
// hold or swipe on the preview with a mouse or a finger is recorded as a trace in panel pixels and sent
// after the release (POST /api/screen/touch, 0.1.277); the panel replays it as a touch and the page then
// refreshes the preview twice.  Without a login the preview stays read-only and a hint says why.
'use strict';

// Time limit of one image over a slow link (the panel itself stops sending after 15 s, cfg::kScreenSendMaxMs).
var SCREEN_TIMEOUT_MS = 20000;
// Header of /api/screen (lib/screen_capture): magic "PSCR", version 1, format 1 = RGB565 LE, byte 10
// the encoding (0 raw, 1 run-length code).
var SCREEN_HEADER_BYTES = 16;
var SCREEN_MAGIC = 'PSCR';
var SCREEN_VERSION = 1;
var SCREEN_FORMAT_RGB565 = 1;
var SCREEN_ENC_RAW = 0;
var SCREEN_ENC_RLE = 1;
// The panel sends the preview at half its width and height (Z-160); the page draws it twice as large,
// so the canvas and a saved PNG have the size of the panel screen.
var SCREEN_SCALE = 2;
// Period of the automatic refresh while the SmartPanel tab is open and visible.
var SCREEN_AUTO_MS = 30000;
// Time limit of the wake request (the panel waits at most 1.5 s for the woken screen, cfg::kScreenWakeWaitMs).
var SCREEN_WAKE_TIMEOUT_MS = 10000;

// Limits of one touch gesture: the same as cfg::kScreenTouchMaxPoints and cfg::kScreenTouchMaxMs
// (src/app/app_config.h); the page ends a gesture at them, the panel refuses a longer one with 400.
var TOUCH_MAX_POINTS = 128;
var TOUCH_MAX_MS = 10000;
// Thinning of the recorded moves: a move is kept only when it is at least TOUCH_MIN_GAP_MS after the
// last kept point and at least TOUCH_MIN_MOVE_PX panel pixels away from it.
var TOUCH_MIN_GAP_MS = 20;
var TOUCH_MIN_MOVE_PX = 4;
// Refreshes after a replay: the first when it should have ended plus TOUCH_SETTLE_MS (the ui task starts
// the replay on its next loop and renders the result), the second TOUCH_AGAIN_MS later for animations.
var TOUCH_SETTLE_MS = 300;
var TOUCH_AGAIN_MS = 1000;

var touchTrace = null;    // { id, start, last, timer, points } of the gesture being recorded
var touchSending = false; // a recorded gesture is being sent and its result refreshed

var screenShown = null;   // { frame, etag, at } of the image on the canvas
var screenBusy = false;   // a request for an image is running
var screenError = '';     // message of the last failed request ('' after a success)
var screenAutoTimer = null; // timer of the automatic refresh (null = stopped)

// Unpacks the run-length code of `bytes` (lib/screen_capture.h) into `count` 16-bit pixels.  Throws
// when the code is cut, too long or gives another number of pixels.
function unpackScreen(bytes, count) {
  const out = new Uint16Array(count);
  let pos = 0;
  let done = 0;
  const pixel = p => bytes[p] | (bytes[p + 1] << 8);
  while (pos < bytes.length) {
    const t = bytes[pos++];
    if (!(t & 0x80)) {
      const n = t + 1;
      if (pos + 2 * n > bytes.length || done + n > count) throw new Error('uszkodzony obraz ekranu');
      for (let k = 0; k < n; k++, pos += 2) out[done++] = pixel(pos);
      continue;
    }
    let n = (t & 0x3F) + 2;
    if (t & 0x40) {
      if (pos >= bytes.length) throw new Error('uszkodzony obraz ekranu');
      n = (((t & 0x3F) << 8) | bytes[pos++]) + 66;
    }
    if (pos + 2 > bytes.length || done + n > count) throw new Error('uszkodzony obraz ekranu');
    out.fill(pixel(pos), done, done + n);
    pos += 2;
    done += n;
  }
  if (done !== count) throw new Error('niepełny obraz ekranu');
  return out;
}

// Decodes an /api/screen answer and draws it on `canvas` scaled up SCREEN_SCALE times; returns the
// frame number.  Throws an Error
// with a Polish message when the data is not a screen image.
function drawScreen(buffer, canvas) {
  const dv = new DataView(buffer);
  const magic = buffer.byteLength >= SCREEN_HEADER_BYTES
    ? String.fromCharCode(dv.getUint8(0), dv.getUint8(1), dv.getUint8(2), dv.getUint8(3)) : '';
  const enc = magic ? dv.getUint8(10) : -1;
  if (magic !== SCREEN_MAGIC || dv.getUint8(4) !== SCREEN_VERSION || dv.getUint8(5) !== SCREEN_FORMAT_RGB565 ||
      (enc !== SCREEN_ENC_RAW && enc !== SCREEN_ENC_RLE)) {
    throw new Error('nieznany format obrazu ekranu');
  }
  const w = dv.getUint16(6, true);
  const ht = dv.getUint16(8, true);
  const seq = dv.getUint32(12, true);
  const count = w * ht;
  if (!count) throw new Error('niepełny obraz ekranu');
  let px;
  if (enc === SCREEN_ENC_RLE) {
    px = unpackScreen(new Uint8Array(buffer, SCREEN_HEADER_BYTES), count);
  } else {
    if (buffer.byteLength < SCREEN_HEADER_BYTES + count * 2) throw new Error('niepełny obraz ekranu');
    px = new Uint16Array(count);
    for (let i = 0; i < count; i++) px[i] = dv.getUint16(SCREEN_HEADER_BYTES + 2 * i, true);
  }
  const src = document.createElement('canvas');
  src.width = w;
  src.height = ht;
  const sctx = src.getContext('2d');
  const img = sctx.createImageData(w, ht);
  const out = img.data;
  // RGB565 -> RGBA8888 with rounding (x * 255 / 31 and x * 255 / 63 in integers).
  for (let i = 0, o = 0; i < count; i++, o += 4) {
    const v = px[i];
    out[o] = ((v >> 11) * 527 + 23) >> 6;
    out[o + 1] = (((v >> 5) & 63) * 259 + 33) >> 6;
    out[o + 2] = ((v & 31) * 527 + 23) >> 6;
    out[o + 3] = 255;
  }
  sctx.putImageData(img, 0, 0);
  // Scale up the half-size preview; smoothing keeps text readable instead of blocky pixels.
  canvas.width = w * SCREEN_SCALE;
  canvas.height = ht * SCREEN_SCALE;
  const ctx = canvas.getContext('2d');
  ctx.imageSmoothingEnabled = true;
  ctx.drawImage(src, 0, 0, canvas.width, canvas.height);
  return seq;
}

// Requests one image (through the request queue) and draws it.  `fresh` skips If-None-Match (the save
// button wants the frame of this moment).  Returns true when the canvas holds the frame now shown.
async function loadScreen(fresh) {
  screenBusy = true;
  renderScreen();
  try {
    const r = await api('/api/screen', { binary: true, timeout: SCREEN_TIMEOUT_MS,
      etag: fresh || !screenShown ? null : screenShown.etag });
    if (r.notModified) {
      screenShown.at = new Date();
    } else {
      const frame = drawScreen(r.buffer, $('#screen-img'));
      screenShown = { frame, etag: r.etag, at: new Date() };
    }
    screenError = '';
    // The request may have woken the screen: read the power state again.
    pollStatus();
    return true;
  } catch (e) {
    screenError = e.message;
    return false;
  } finally {
    screenBusy = false;
    renderScreen();
  }
}

// true when an image may be requested: the panel answers, has a working screen and is awake.
function screenAvailable() {
  const st = screenState();
  return !!lastStatus && displayState(lastStatus) === 'ok' && !['wait', 'offline', 'asleep', 'deep_sleep'].includes(st);
}

// State and note of the preview: connecting, offline, asleep, a failed screen, a dark screen (unless a preview newer
// than the last status was taken after the request woke it), loading, a failed image, no image asked for yet, or
// the live image.  Returns [state, note].
function previewState(st, disp) {
  if (st === 'wait') return ['wait', 'Łączenie…'];
  if (st === 'offline') return ['offline', 'Brak połączenia z openClu'];
  if (st === 'asleep' || st === 'deep_sleep') return ['off', 'openClu uśpiony'];
  if (disp === 'failed') return ['failed', 'Ekran nie działa'];
  if (st === 'screen_off' && !(screenShown && screenShown.at.getTime() > lastOkAt)) return ['off', 'Ekran wygaszony'];
  if (screenShown) return ['live', ''];
  if (screenBusy) return ['wait', 'Pobieranie obrazu…'];
  if (screenError) return ['error', 'Nie udało się pobrać obrazu'];
  return ['idle', 'Obraz ekranu pobierany na żądanie'];
}

// Caption of the preview for `state`: loading, the time of the image (with a failed refresh), the error, or the
// plain caption.
function previewMeta(state) {
  let meta = 'Ekran openClu';
  if (screenBusy && screenShown) meta = 'Pobieranie obrazu…';
  else if (screenShown && state === 'live') meta = `Obraz z ${screenShown.at.toLocaleTimeString('pl-PL')}`;
  if (screenBusy || !screenError) return meta;
  if (screenShown && state === 'live') return meta + ` – odświeżenie nie udało się: ${screenError}`;
  if (state === 'error') return `Błąd: ${screenError}`;
  return meta;
}

// Draws the preview state: hidden without a screen; otherwise the image or a note (previewState) and the caption
// (previewMeta) with the two buttons.
function renderScreen() {
  const s = lastStatus;
  const disp = s ? displayState(s) : 'wait';
  $('#device').hidden = disp === 'none';
  if (disp === 'none') return;
  const st = screenState();
  const [state, note] = previewState(st, disp);
  $('#screen').dataset.state = state;
  setText('screen-note', note);
  $('#screen-note').hidden = !note;
  setText('screen-meta', previewMeta(state));
  const off = screenBusy || !screenAvailable();
  setText('screen-show', screenShown ? 'Odśwież obraz' : 'Pokaż ekran');
  $('#screen-show').disabled = off;
  $('#screen-save').disabled = off;
  // "Obudź ekran" only while the screen is off and the power manager may wake it.
  const external = !!(s && s.power && s.power.backlight_external);
  $('#screen-wake').hidden = st !== 'screen_off' || external;
  $('#screen-wake').disabled = screenBusy;
}

// File name of a saved screenshot: <host>-ekran-<YYYYMMDD-HHMMSS>.png in the browser's local time.
function screenFileName(host, date) {
  const p = n => String(n).padStart(2, '0');
  const stamp = `${date.getFullYear()}${p(date.getMonth() + 1)}${p(date.getDate())}-` +
    `${p(date.getHours())}${p(date.getMinutes())}${p(date.getSeconds())}`;
  return `${host}-ekran-${stamp}.png`;
}

// "Pokaż ekran" / "Odśwież obraz": one image of the frame shown now (304 keeps the canvas).
async function showScreen() {
  if (!(await loadScreen(false))) toast('Nie udało się pobrać obrazu ekranu: ' + screenError, 'err');
}

// "Zapisz PNG": fetches the frame shown now, then saves the canvas as PNG.
async function saveScreen() {
  const btn = $('#screen-save');
  btn.disabled = true;
  try {
    if (!(await loadScreen(true))) {
      toast('Nie udało się pobrać obrazu ekranu: ' + screenError, 'err');
      return;
    }
    const blob = await new Promise(resolve => $('#screen-img').toBlob(resolve, 'image/png'));
    if (!blob) {
      toast('Przeglądarka nie zapisała obrazu.', 'err');
      return;
    }
    const host = (lastStatus && lastStatus.device && lastStatus.device.hostname) || 'openclu';
    const url = URL.createObjectURL(blob);
    const a = h('a', { href: url, download: screenFileName(host, new Date()) });
    document.body.append(a);
    a.click();
    a.remove();
    // The download reads the blob asynchronously: release it a little later.
    setTimeout(() => URL.revokeObjectURL(url), 10000);
  } finally {
    renderScreen();
  }
}

// "Obudź ekran": wakes the screen (no login), then takes a preview of it.
async function wakeScreen() {
  screenBusy = true;
  renderScreen();
  let ok = false;
  try {
    await api('/api/screen/wake', { method: 'POST', timeout: SCREEN_WAKE_TIMEOUT_MS });
    ok = true;
  } catch (e) {
    screenError = e.message;
    toast('Nie udało się obudzić ekranu: ' + e.message, 'err');
  } finally {
    screenBusy = false;
    renderScreen();
  }
  if (ok) await showScreen();
}

// Automatic refresh (called on a tab change, on visibility and by its own timer): while the SmartPanel
// tab is open and the browser tab visible, takes one image (waking the screen) and plans the next in
// SCREEN_AUTO_MS; otherwise stops.  A failure keeps the last image and shows the error in the caption.
async function maybeRefreshScreen() {
  clearTimeout(screenAutoTimer);
  screenAutoTimer = null;
  if (activeTab !== 'screen' || document.hidden) return;
  if (!screenBusy && screenAvailable()) await loadScreen(false);
  if (activeTab === 'screen' && !document.hidden && !screenAutoTimer) {
    screenAutoTimer = setTimeout(maybeRefreshScreen, SCREEN_AUTO_MS);
  }
}

// Promise resolved after `ms` milliseconds.
function delay(ms) {
  return new Promise(resolve => setTimeout(resolve, ms));
}

// true when a gesture may start: logged in, the preview shows a live image and no gesture is being sent.
function touchAllowed() {
  return authMode === 'admin' && $('#screen').dataset.state === 'live' && !touchSending;
}

// Position of pointer event `e` on `canvas` in panel pixels (the canvas has the panel size), kept inside
// the screen.
function panelPoint(e, canvas) {
  const r = canvas.getBoundingClientRect();
  const clamp = (v, max) => Math.min(max - 1, Math.max(0, Math.round(v)));
  return {
    x: clamp((e.clientX - r.left) * canvas.width / r.width, canvas.width),
    y: clamp((e.clientY - r.top) * canvas.height / r.height, canvas.height),
  };
}

// Shows the pressed-point ring at panel point `p`, or hides it for null.
function showTouchMark(p) {
  const mark = $('#screen-touch');
  if (!p) {
    mark.hidden = true;
    return;
  }
  const canvas = $('#screen-img');
  mark.style.left = (p.x * 100 / canvas.width) + '%';
  mark.style.top = (p.y * 100 / canvas.height) + '%';
  mark.hidden = false;
}

// pointerdown on the preview: starts recording (primary mouse button, a finger or a pen) with the press
// at t = 0; the pointer is captured so a swipe leaving the canvas still ends here.  A gesture still held
// at TOUCH_MAX_MS ends by itself.
function touchDown(e) {
  if (touchTrace || !touchAllowed() || (e.pointerType === 'mouse' && e.button !== 0)) return;
  e.preventDefault();
  const canvas = e.currentTarget;
  canvas.setPointerCapture(e.pointerId);
  const p = panelPoint(e, canvas);
  touchTrace = { id: e.pointerId, start: performance.now(), last: p, points: [{ x: p.x, y: p.y, t: 0 }] };
  touchTrace.timer = setTimeout(() => touchEnd(null), TOUCH_MAX_MS);
  showTouchMark(p);
}

// pointermove while recording: moves the ring and keeps the thinned point; the gesture ends when one more
// point would leave no room for the release.
function touchMove(e) {
  const tr = touchTrace;
  if (!tr || e.pointerId !== tr.id) return;
  const p = panelPoint(e, e.currentTarget);
  tr.last = p;
  showTouchMark(p);
  const t = Math.min(TOUCH_MAX_MS, Math.round(performance.now() - tr.start));
  const prev = tr.points[tr.points.length - 1];
  if (t - prev.t < TOUCH_MIN_GAP_MS || Math.hypot(p.x - prev.x, p.y - prev.y) < TOUCH_MIN_MOVE_PX) return;
  tr.points.push({ x: p.x, y: p.y, t });
  if (tr.points.length >= TOUCH_MAX_POINTS - 1) touchEnd(null);
}

// pointerup / pointercancel (event `e`) or a limit (null): adds the release at the last position and sends
// the trace.  A cancelled pointer keeps the last position (a cancel event has no reliable one).
function touchEnd(e) {
  const tr = touchTrace;
  if (!tr || (e && e.pointerId !== tr.id)) return;
  touchTrace = null;
  clearTimeout(tr.timer);
  showTouchMark(null);
  if (e && e.type === 'pointerup') tr.last = panelPoint(e, e.currentTarget);
  const prev = tr.points[tr.points.length - 1];
  const t = Math.min(TOUCH_MAX_MS, Math.max(prev.t, Math.round(performance.now() - tr.start)));
  tr.points.push({ x: tr.last.x, y: tr.last.y, t });
  sendTouch(tr.points);
}

// Sends the recorded trace (login required); after the replay time the preview is refreshed at once and
// once more TOUCH_AGAIN_MS later, then the normal automatic refresh goes on.  A refusal is a toast with
// the panel's message.
async function sendTouch(points) {
  touchSending = true;
  clearTimeout(screenAutoTimer);
  screenAutoTimer = null;
  try {
    const r = await api('/api/screen/touch', { method: 'POST', body: { points } });
    await delay(r.duration_ms + TOUCH_SETTLE_MS);
    if (screenAvailable()) await loadScreen(false);
    await delay(TOUCH_AGAIN_MS);
    if (screenAvailable()) await loadScreen(false);
  } catch (e) {
    toast('Nie udało się dotknąć ekranu: ' + e.message, 'err');
  } finally {
    touchSending = false;
    if (activeTab === 'screen' && !document.hidden && !screenAutoTimer) {
      screenAutoTimer = setTimeout(maybeRefreshScreen, SCREEN_AUTO_MS);
    }
  }
}

// Connects the buttons of the preview, the touch gestures on it and the automatic refresh to the
// visibility (page start).
function initScreen() {
  $('#screen-show').addEventListener('click', showScreen);
  $('#screen-save').addEventListener('click', saveScreen);
  $('#screen-wake').addEventListener('click', wakeScreen);
  const canvas = $('#screen-img');
  canvas.addEventListener('pointerdown', touchDown);
  canvas.addEventListener('pointermove', touchMove);
  canvas.addEventListener('pointerup', touchEnd);
  canvas.addEventListener('pointercancel', touchEnd);
  document.addEventListener('visibilitychange', maybeRefreshScreen);
}
