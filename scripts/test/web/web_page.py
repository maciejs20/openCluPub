# Shared start of openClu's browser checks (web_fixed_check.py, web_screen_check.py) on the public interface of the
# pinned espPlatform platform/scripts/web/web_shots.py (new_page, load, launch_browser; espPlatform contract).
# Not run on its own; tested by test/scripts/web_page/test_web_page.py.

import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..",
                                "platform", "scripts", "web"))
import web_shots  # noqa: E402

# Width and theme of every check page (desktop view, light theme).
CHECK_WIDTH = 1280
CHECK_THEME = "light"


# Opens `tab` of the page at `url` in a new context of `browser` (logged in when `login`); page errors are recorded
# in web_shots.PAGE_ERRORS under `where`.  Returns the loaded Playwright page.
def open_tab(browser, url, tab, login, where):
    page = web_shots.new_page(browser, url, CHECK_WIDTH, CHECK_THEME, login, where)
    web_shots.load(page, "%s#%s" % (url, tab))
    return page


# Returns Playwright's sync_playwright; prints the reason and exits 2 (missing tool, scripts.md) when Playwright for
# Python is not installed.  `label` prefixes the message.
def sync_playwright_or_exit(label):
    try:
        from playwright.sync_api import sync_playwright
    except ImportError as err:
        print("[%s] Playwright for Python missing: %s" % (label, err))
        sys.exit(2)
    return sync_playwright
