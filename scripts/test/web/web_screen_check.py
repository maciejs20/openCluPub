#!/usr/bin/env python3
# Check of the screen preview of the "SmartPanel" tab (docs/testy.md 11.1, web/js/screen.js).
#
# Drives the page in Chromium against the mock API of platform/scripts/web/web_preview.py and counts the
# GET /api/screen lines of the mock's request log.  Asserts: no image while "Przegląd" is open, one
# automatic image when the SmartPanel tab opens (its 30 s refresh, operator decision 2026-10-13, is
# lengthened for the run so it does not fire), none when the frame counter changes, one image per
# press of "Pokaż ekran" / "Odśwież obraz", the packed image decoded to the right pixels, an image
# arriving over a 50 KB/s link, the "Ekran wygaszony" note while the screen is off, the "Zapisz PNG"
# file, and no image and no preview for a controller without a screen or with a failed one.  The
# status poll of the page is shortened for the run; the logic is the page's own.
#
# Needs Playwright for Python and Chromium like platform/scripts/web/web_shots.py.  Run from the project root:
#     python3 scripts/test/web/web_screen_check.py [--chromium <path>]
#     PLAYWRIGHT_CHROMIUM=/usr/bin/google-chrome ~/pio-build/pwvenv/bin/python scripts/test/web/web_screen_check.py
# PLAYWRIGHT_CHROMIUM (read by web_shots.launch_browser, like --chromium) names the Chromium executable when
# Playwright has no downloaded browser (needed on the operator's Linux machine); ~/pio-build/pwvenv is the venv
# with Playwright there.  Output: one PASS/FAIL line per check and a summary; no log file.
# Exit code 0 = every check passed, 1 = a check failed, 2 = usage error (argparse).

import argparse
import os
import re
import sys
import tempfile
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..",
                                "platform", "scripts", "web"))
import web_shots  # noqa: E402
import web_page  # noqa: E402

# Shortened status poll for the run.
STATUS_PERIOD_MS = 600
# Wait that covers a few status polls.
SETTLE_S = 2.0
# Slow link of the mock for the slow-link check (bytes per second) and the longest wait for the image.
SLOW_RATE = 50000
SLOW_WAIT_S = 10.0
# The packed mock image (about 28 KB) needs at least this long at SLOW_RATE: proof the limit acted.
SLOW_MIN_S = 0.5
# Automatic refresh period for the run: longer than the whole check, so only the image on opening the tab is
# automatic and every later one comes from a press.
AUTO_PERIOD_MS = 3600000
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
FILE_NAME = re.compile(r"^openclu-ekran-\d{8}-\d{6}\.png$")
# Centre pixel of the colour bars in the mock pattern (frame 0): 8 bars over 800 px, x = 50 is the
# first (light grey 235, 235, 235 -> RGB565 -> RGBA rounded back).
PIXEL_PROBE = (50, 100)
PIXEL_EXPECT = [239, 235, 239, 255]


# One run against one scenario: the page, the mock URL, its request log and the check results.
class Run:
    # Opens the page of `scenario` on "Przegląd" with the shortened timing.
    def __init__(self, browser, scenario, log_dir, results):
        self.results = results
        self.scenario = scenario
        self.log = os.path.join(log_dir, "requests-%s.log" % scenario)
        self.server, self.url = web_shots.start_server(scenario, self.log)
        self.page = web_page.open_tab(browser, self.url, "status", False, scenario)
        self.page.evaluate("([p, a]) => { STATUS_PERIOD_MS = p; SCREEN_AUTO_MS = a; pollStatus(); }",
                           [STATUS_PERIOD_MS, AUTO_PERIOD_MS])

    # Opens the SmartPanel tab through its navigation link (the page's own tab change).
    def open_screen_tab(self):
        self.page.click('#shell-nav a[data-id="screen"]')

    # Number of GET /api/screen requests the mock has seen.
    def images(self):
        with open(self.log, encoding="utf-8") as f:
            return sum(1 for line in f if line.startswith("GET /api/screen"))

    # Waits `seconds` in the page (timers and requests keep running).
    def wait(self, seconds=SETTLE_S):
        self.page.wait_for_timeout(int(seconds * 1000))

    # Changes the mock state through POST /__mock/state.
    def mock(self, change):
        # The CSRF header: the preview checks it on every POST, also on the open test route (web-auth.md).
        self.page.evaluate("c => fetch('/__mock/state', {method: 'POST', headers: {'X-Requested-With': 'fetch'}, "
                           "body: JSON.stringify(c)}).then(r => r.ok)", change)

    # Makes the browser tab look hidden or visible to the page and fires visibilitychange.
    def set_hidden(self, hidden):
        self.page.evaluate("""h => {
            Object.defineProperty(document, 'hidden', {configurable: true, get: () => h});
            const state = h ? 'hidden' : 'visible';
            Object.defineProperty(document, 'visibilityState', {configurable: true, get: () => state});
            document.dispatchEvent(new Event('visibilitychange'));
        }""", hidden)

    # Records one check: name, expected and actual image count.
    def expect(self, name, expected):
        got = self.images()
        self.results.append((self.scenario, name, got == expected, "images %d, expected %d" % (got, expected)))

    # Records a check with a boolean outcome and a detail text.
    def expect_true(self, name, ok, detail):
        self.results.append((self.scenario, name, bool(ok), detail))

    # Closes the page and stops the mock.
    def close(self):
        self.page.context.close()
        self.server.shutdown()
        self.server.server_close()


# Waits until no image request is running or `seconds` pass, then a moment for the mock to write its
# request log line (written after the last byte is sent).
def wait_idle(run, seconds):
    run.page.wait_for_function("() => !screenBusy", timeout=int(seconds * 1000))
    run.wait(0.3)


# Checks of the on-demand rules on a controller with a working screen.
def check_on_demand(browser, log_dir, results):
    run = Run(browser, "ok", log_dir, results)
    try:
        run.wait()
        run.expect("no image while Przegląd is open", 0)
        run.open_screen_tab()
        wait_idle(run, SETTLE_S)
        run.expect("one automatic image when the SmartPanel tab opens", 1)
        run.mock({"frame": 1})
        run.wait()
        run.expect("no image after the frame counter changed", 1)

        run.page.click("#screen-show")
        wait_idle(run, SETTLE_S)
        run.expect("one image after Odśwież obraz", 2)
        pixel = run.page.evaluate("([x, y]) => Array.from($('#screen-img').getContext('2d')"
                                  ".getImageData(x, y, 1, 1).data)", list(PIXEL_PROBE))
        run.expect_true("packed image decoded", pixel == PIXEL_EXPECT, "pixel %r" % pixel)
        label = run.page.text_content("#screen-show") or ""
        run.expect_true("button becomes Odśwież obraz", label == "Odśwież obraz", "label %r" % label)
        run.mock({"frame": 1})
        run.wait()
        run.expect("no image after another frame", 2)

        run.page.click("#screen-show")
        wait_idle(run, SETTLE_S)
        run.expect("one image per press", 3)

        run.mock({"rate": SLOW_RATE, "frame": 1})
        started = time.monotonic()
        run.page.click("#screen-show")
        wait_idle(run, SLOW_WAIT_S)
        took = time.monotonic() - started
        run.expect_true("the slow link was slow", took >= SLOW_MIN_S, "%.2f s" % took)
        meta = run.page.text_content("#screen-meta") or ""
        run.expect("image over a 50 KB/s link", 4)
        run.expect_true("no error over a 50 KB/s link", meta.startswith("Obraz z ") and "nie udało" not in meta,
                        "meta %r" % meta)
        run.mock({"rate": 0})

        run.mock({"power": "screen_off"})
        run.wait()
        note = run.page.text_content("#screen-note") or ""
        run.expect_true("screen off note", note == "Ekran wygaszony" and run.page.is_visible("#screen-note"),
                        "note %r" % note)
        run.mock({"power": "active"})
        run.wait()

        with run.page.expect_download() as info:
            run.page.click("#screen-save")
        download = info.value
        path = download.path()
        with open(path, "rb") as f:
            head = f.read(8)
        run.expect_true("saved file name", FILE_NAME.match(download.suggested_filename),
                        download.suggested_filename)
        run.expect_true("saved file is PNG", head == PNG_SIGNATURE, head.hex())
        run.expect("the save button fetches a fresh frame", 5)
    finally:
        run.close()


# Checks of a controller without a screen and of a failed screen: no preview requests at all.
def check_without_screen(browser, log_dir, results):
    run = Run(browser, "no-display", log_dir, results)
    try:
        run.mock({"frame": 1})
        run.wait()
        run.expect("no image without a screen", 0)
        run.expect_true("no preview without a screen", not run.page.is_visible("#device"), "device hidden")
    finally:
        run.close()
    run = Run(browser, "faults-stub", log_dir, results)
    try:
        run.wait()
        run.expect("no image with a failed screen", 0)
        note = run.page.text_content("#screen-note") or ""
        run.expect_true("failed screen note", note == "Ekran nie działa", "note %r" % note)
    finally:
        run.close()


# Command line: optional Chromium path; prints one line per check and the summary.
def main():
    ap = argparse.ArgumentParser(description="Check of the on-demand screen preview against the mock API.")
    ap.add_argument("--chromium", help="Chromium executable when Playwright has no downloaded browser")
    args = ap.parse_args()

    sync_playwright = web_page.sync_playwright_or_exit("web-screen-check")

    results = []
    with tempfile.TemporaryDirectory() as log_dir, sync_playwright() as pw:
        browser = web_shots.launch_browser(pw, args.chromium)
        try:
            check_on_demand(browser, log_dir, results)
            check_without_screen(browser, log_dir, results)
        finally:
            browser.close()
    failed = 0
    for scenario, name, ok, detail in results:
        failed += 0 if ok else 1
        print("[%s] %-11s %s (%s)" % ("PASS" if ok else "FAIL", scenario, name, detail))
    print("[web-screen-check] %d checks, %d failed" % (len(results), failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
