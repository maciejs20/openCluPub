# Page check of the file sets the images embed (Z-935 D1/P1): for each sample env of project_config.LAYOUT_SAMPLES
# (full, lite, tfbus) the mock server serves the page without the page scripts of the board features that env lacks
# (the same rule as embed_web.py: board_features.parse_flags + web_files.FEATURE_FILES), and
# platform/scripts/web/web_shots.py loads the overview; an uncaught script error fails the test.  One more case serves
# the LITE scenario without mqtt.js (an image without the mqtt feature but with the CLU emulation).  ModuleRows checks
# the module rows of the modules page (op. 2026-11-07, Z-935): on the phone layout a summary row of at least 52 px and
# one row open at a time; on the desktop layout several rows stay open.
# Needs Playwright and Chromium (PLAYWRIGHT_CHROMIUM); without them the tests are skipped and reported as not run.
# Run from the project root: python3 -m unittest test/scripts/page_sets/test_page_sets.py
"""Overview check of the embedded page file sets."""

import importlib.util
import os
import socket
import subprocess
import sys
import unittest

BUILD_SCRIPTS = os.path.normpath(
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "scripts", "build"))
sys.path.insert(0, BUILD_SCRIPTS)
import project_config  # noqa: E402
import project_paths  # noqa: E402

ROOT = project_paths.PROJECT_DIR
sys.path.insert(0, os.path.join(ROOT, "platform", "scripts", "build"))
import board_features  # noqa: E402

# Mock scenario (test/web/fixtures/<name>) photographed for each firmware class of LAYOUT_SAMPLES["envs"].
SCENARIO_OF_CLASS = {"full": "ok", "lite": "kc868-n4", "tfbus": "tfbus"}
# Output label below build/web-shots/ (never committed).
LABEL = "page-sets-test"


def missing_features(env):
    """Sorted features of WEB_FEATURE_FILES that env `env` does not have (their scripts are not embedded)."""
    ini = board_features.Ini(ROOT)
    flags = ini.flags(env)
    board = board_features.flag_value(flags, project_config.BOARD_MACRO)
    have = board_features.parse_flags(ROOT, board, flags)
    return sorted(f for f in set(project_config.WEB_FEATURE_FILES.values()) if not have.get(f, False))


def shoot(scenario, off):
    """Runs web_shots.py on the overview of `scenario` at 1280 px with features `off`; returns the finished process."""
    cmd = [sys.executable, "platform/scripts/web/web_shots.py", "--label", LABEL, "--scenario", scenario,
           "--section", "status", "--width", "1280", "--theme", "dark"]
    for name in off:
        cmd += ["--off", name]
    return subprocess.run(cmd, cwd=ROOT, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=180)


def browser_ready():
    """True when Playwright is importable and a Chromium executable is named or downloaded."""
    if importlib.util.find_spec("playwright") is None:
        return False
    exe = os.environ.get("PLAYWRIGHT_CHROMIUM", "")
    return bool(exe) and os.path.exists(exe)


@unittest.skipUnless(browser_ready(), "Playwright or PLAYWRIGHT_CHROMIUM missing: page sets not checked")
class PageSets(unittest.TestCase):
    """The overview loads without script errors with every embedded file set."""

    def check_env(self, env, cls):
        """The overview of env `env` (class `cls`) loads with the scripts that env embeds."""
        run = shoot(SCENARIO_OF_CLASS[cls], missing_features(env))
        self.assertEqual(run.returncode, 0, (run.stdout + run.stderr)[-2000:])

    def test_full_set(self):
        """Full image file set."""
        self.check_env(*self.sample("full"))

    def test_lite_set(self):
        """LITE image file set."""
        self.check_env(*self.sample("lite"))

    def test_tfbus_set(self):
        """tfbus image file set."""
        self.check_env(*self.sample("tfbus"))

    def test_clu_without_mqtt(self):
        """An image with the CLU emulation but without mqtt.js (Z-935 D1)."""
        run = shoot("kc868-n4", ["mqtt", "modbus", "display", "ws_push"])
        self.assertEqual(run.returncode, 0, (run.stdout + run.stderr)[-2000:])

    @staticmethod
    def sample(cls):
        """(env, class) of the LAYOUT_SAMPLES env of firmware class `cls`."""
        env = next(e for e, c in project_config.LAYOUT_SAMPLES["envs"].items() if c == cls)
        return env, cls


def free_port():
    """A free local TCP port for the mock server."""
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


@unittest.skipUnless(browser_ready(), "Playwright or PLAYWRIGHT_CHROMIUM missing: module rows not checked")
class ModuleRows(unittest.TestCase):
    """Module rows of the Moduły page per layout."""

    @classmethod
    def setUpClass(cls):
        """Starts the mock server (scenario ok) and the browser."""
        from playwright.sync_api import sync_playwright
        cls.port = free_port()
        cls.server = subprocess.Popen([sys.executable, "platform/scripts/web/web_preview.py", "--scenario", "ok",
                                       "--port", str(cls.port), "--log", os.devnull], cwd=ROOT,
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        cls.pw = sync_playwright().start()
        cls.browser = cls.pw.chromium.launch(executable_path=os.environ["PLAYWRIGHT_CHROMIUM"])

    @classmethod
    def tearDownClass(cls):
        """Stops the browser and the mock server."""
        cls.browser.close()
        cls.pw.stop()
        cls.server.terminate()
        cls.server.wait(timeout=10)

    def open_two(self, width):
        """Opens the first two module rows at `width` px; returns (open rows, height of the first summary)."""
        page = self.browser.new_page(viewport={"width": width, "height": 900})
        try:
            for _ in range(50):
                try:
                    page.goto("http://127.0.0.1:%d/#modules" % self.port)
                    break
                except Exception:  # noqa: BLE001 (server still starting)
                    page.wait_for_timeout(100)
            page.wait_for_selector("#mod-list details.mrow:nth-of-type(2) > summary")
            page.click("#mod-list details.mrow:nth-of-type(1) > summary")
            page.click("#mod-list details.mrow:nth-of-type(2) > summary")
            page.wait_for_timeout(100)
            opened = page.evaluate("[...document.querySelectorAll('#mod-list details.mrow')].filter(d => d.open)"
                                   ".map(d => d.dataset.key).length")
            height = page.evaluate("document.querySelector('#mod-list details.mrow > summary')"
                                   ".getBoundingClientRect().height")
            return opened, height
        finally:
            page.close()

    def test_phone_one_open(self):
        """At 390 px opening the second row folds the first; the summary is at least 52 px tall."""
        opened, height = self.open_two(390)
        self.assertEqual(opened, 1)
        self.assertGreaterEqual(height, 52)

    def test_desktop_many_open(self):
        """At 1280 px both rows stay open."""
        opened, _ = self.open_two(1280)
        self.assertEqual(opened, 2)


if __name__ == "__main__":
    unittest.main()
