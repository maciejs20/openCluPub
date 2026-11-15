// WebSocket status push of the "Przegląd" data (board feature ws_push, operator 2026-11-02; platform js/push.js,
// docs/api.md GET /api/ws): after a successful poll on a board with the push the page opens the socket; while it
// delivers, the page stops polling GET /api/status and takes every pushed document through applyStatus() exactly as a
// polled one; when it fails, is refused, goes silent or closes, polling starts again at once and the socket is tried
// again after the wait of push.js.  A polled answer that arrives while the socket delivers is dropped, so the page
// never takes the state both ways at once.  Embedded only on a board with the feature (status.js polls alone
// elsewhere), loaded after status.js: it wraps pollStatus() and applyStatus().
'use strict';

// A socket without a push for this long is closed and the page polls: five periods of cfg::kWsPushIntervalMs (2 s),
// so a push delayed by a slow other client (cfg::kHttpSendTimeoutS, 5 s) or a long request does not end it.
var STATUS_PUSH_STALE_MS = 10000;

// The two functions of status.js this file wraps.
var pollStatusByRequest = pollStatus;
var applyPolledStatus = applyStatus;

// The socket of this page (push.js); created at once, opened only by resume().
var statusPush = createStatusPush({
  staleMs: STATUS_PUSH_STALE_MS,
  // A pushed document: taken like a polled one, unless an operation polls by itself or the page is hidden, which end
  // the socket (polling restarts through pollStatus() when they end).
  onStatus: s => {
    if (holdPolling || document.hidden) {
      statusPush.stop();
      return;
    }
    try {
      applyPolledStatus(s);
    } catch (e) {
      console.error(e);
    }
    renderStatusFrame();
  },
  // The socket delivers: no poll waits any more.
  onLive: () => {
    clearTimeout(statusTimer);
    statusTimer = null;
  },
  // The socket ended after delivering: poll at once.
  onDown: () => { pollStatus(); },
});

// A polled document is taken only while no socket delivers (a request still on its way when the socket went live).
applyStatus = function applyStatusUnlessPushed(s) {
  if (!statusPush.live()) applyPolledStatus(s);
};

// Polls as status.js does while no socket delivers, and after a successful poll on a board with the push tries the
// socket (push.js keeps the wait between tries); while the socket delivers it only cancels the poll timer.  Hidden
// page or an operation with its own polling: the socket ends and status.js decides as before.
pollStatus = async function pollStatusOrPush() {
  if (holdPolling || document.hidden) {
    statusPush.stop();
    return pollStatusByRequest();
  }
  if (!statusPush.live()) {
    await pollStatusByRequest();
    if (!statusPush.live() && !statusFails && hasFeature('ws_push')) statusPush.resume();
  }
  if (statusPush.live()) {
    clearTimeout(statusTimer);
    statusTimer = null;
  }
};
