#!/usr/bin/env python3
# Convention check of the web API routes and the list of login-guarded routes (A2-10, Z-861, Z-874).
"""Convention check of the web API routes (testing.md "Convention-enforcing tests", A2-10, Z-861).

Reads every route table entry {"<path>", HTTP_<METHOD>, <handler>, ...} of src/web/*.cpp and checks:
  - every route is listed in docs/api.md as a table row "| <METHOD>[ 🔒] | `<path>` |";
  - every state-changing route (not GET) is marked 🔒 there, except the documented open ones (OPEN_ROUTES);
  - the first statement of every state-changing handler is a require_auth(req) guard; the documented everyday
    routes (GUARD_EXCEPTIONS) start with require_everyday(req) instead; the shared login routes (OWN_GUARD) check
    themselves (platform web/auth.cpp, tested in its test_web_session).

Usage: check_routes.py [--src <dir>] [--api <file>] [--list-guarded]
  --src  directory with the route sources, repeatable (default src/web and platform/src/web)
  --api  API document (default docs/api.md)
  --list-guarded  print "<METHOD> <path>" of every state-changing route that needs a login (not GET, not in
                  OPEN_ROUTES) and exit 0; the remote suite sweeps them expecting 401 (test/remote/cases/web.js)
Run from the repository root.  Exit codes: 0 clean, 1 findings (one "FAIL" line each), 2 usage error or missing
files.  Not checked: handlers registered outside a {"path", HTTP_x, handler} initializer, the GET routes' guards.
"""

import argparse
import pathlib
import re
import sys

# Route table entries: {"/api/x", HTTP_POST, handler, nullptr} (the handler may be a qualified template name).
ROUTE_RE = re.compile(r'\{\s*"(/[^"]*)"\s*,\s*HTTP_([A-Z]+)\s*,\s*([A-Za-z_][\w:<>]*)\s*,')
# Everyday operation routes the API documents without login (operator decisions 2026-10-13, docs/api.md).
EVERYDAY_ROUTES = {
    ("POST", "/api/wifi/scan"),
    ("POST", "/api/screen/wake"),
}
# The shared login routes that need no session (platform web/auth.h, Z-915): each runs its own CSRF and setup checks.
OWN_GUARD = {
    ("POST", "/api/setup"),
    ("POST", "/api/login"),
    ("POST", "/api/logout"),
}
# Non-GET routes without login.
OPEN_ROUTES = EVERYDAY_ROUTES | OWN_GUARD
# Non-GET handlers whose first guard is the everyday check (CSRF only).
GUARD_EXCEPTIONS = EVERYDAY_ROUTES
# The page files (wildcard GET after every API route), documented as the page, not as an API route.
PAGE_ROUTE = "/*"
AUTH_CALL = "require_auth(req"
ORIGIN_CALL = "require_everyday(req"


# Route source directories of the project.
DEFAULT_SRC = ("platform/src/web", "src/web")


def routes(src):
    """Returns [(method, path, handler, file)] of every route table entry under the directories `src`."""
    found = []
    for f in sorted(p for d in src for p in d.glob("*.cpp")):
        for m in ROUTE_RE.finditer(f.read_text(encoding="utf-8")):
            found.append((m.group(2), m.group(1), m.group(3), f))
    return found


def strip_comments(text):
    """Returns `text` without // and /* */ comments."""
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def first_statement(cpp, handler, depth=0):
    """Returns the first statement of the body of `handler` (last name part) in `cpp`, or None when not found.  A
    handler that only delegates ("return helper(req, ...);") is followed into the helper of the same file, once."""
    name = handler.split("::")[-1].split("<")[0]
    text = strip_comments(cpp.read_text(encoding="utf-8"))
    m = re.search(r"\b" + re.escape(name) + r"\s*\(\s*httpd_req_t\s*\*\s*req\b[^)]*\)\s*\{", text)
    if m is None:
        return None
    body = text[m.end():].lstrip()
    end = body.find(";")
    stmt = body[: end + 1] if end >= 0 else body
    call = re.match(r"return\s+([A-Za-z_]\w*)\s*\(\s*req\b", stmt)
    if call is not None and depth == 0 and not call.group(1).startswith("require_"):
        return first_statement(cpp, call.group(1), depth + 1)
    return stmt


def doc_path(text):
    """Returns the route path of a documented path: without its query ("?id=...") or option ("[?refresh=1]")."""
    return re.split(r"[?\[]", text, maxsplit=1)[0]


def api_rows(api):
    """Returns {(method, path): locked} of every route of the API document: table rows "| POST 🔒 | `/api/x` |" and
    section headings "### `GET /api/x`" (locked when the heading carries 🔒)."""
    rows = {}
    text = api.read_text(encoding="utf-8")
    for m in re.finditer(r"^\|\s*([A-Z]+)(\s*🔒)?\s*\|\s*`(/[^`]*)`", text, re.M):
        rows[(m.group(1), doc_path(m.group(3)))] = m.group(2) is not None
    for m in re.finditer(r"^#+\s*`([A-Z]+)\s+(/[^`\s]*)`(.*)$", text, re.M):
        key = (m.group(1), doc_path(m.group(2)))
        rows[key] = rows.get(key, False) or "🔒" in m.group(3)
    return rows


def check(src, api):
    """Returns the list of findings (empty = clean)."""
    fails = []
    docs = api_rows(api)
    for method, path, handler, cpp in routes(src):
        key = (method, path)
        if path == PAGE_ROUTE:
            continue
        if key not in docs:
            fails.append(f"FAIL {method} {path}: not listed in {api}")
        if method == "GET":
            continue
        if key not in OPEN_ROUTES and key in docs and not docs[key]:
            fails.append(f"FAIL {method} {path}: not marked 🔒 in {api}")
        if key in OWN_GUARD:
            continue
        stmt = first_statement(cpp, handler)
        want = ORIGIN_CALL if key in GUARD_EXCEPTIONS else AUTH_CALL
        if stmt is None:
            fails.append(f"FAIL {method} {path}: handler {handler} not found in {cpp}")
        elif want not in stmt:
            fails.append(f"FAIL {method} {path}: {handler} does not start with {want})")
    return fails


def guarded(src):
    """Returns ["<METHOD> <path>"] of the state-changing routes under `src` that need a login, sorted, unique."""
    return sorted({f"{m} {p}" for m, p, _, _ in routes(src) if m != "GET" and (m, p) not in OPEN_ROUTES})


def main():
    """Parses the options, runs the check, prints the findings and a summary; returns the exit code."""
    ap = argparse.ArgumentParser(description="Convention check of the web API routes")
    ap.add_argument("--src", action="append")
    ap.add_argument("--api", default="docs/api.md")
    ap.add_argument("--list-guarded", action="store_true")
    args = ap.parse_args()
    src = [pathlib.Path(d) for d in args.src or DEFAULT_SRC]
    api = pathlib.Path(args.api)
    if not all(d.is_dir() for d in src) or not api.is_file():
        print(f"missing {src} or {api} (run from the repository root)", file=sys.stderr)
        return 2
    if args.list_guarded:
        for line in guarded(src):
            print(line)
        return 0
    count = len(routes(src))
    fails = check(src, api)
    for line in fails:
        print(line)
    print(f"{count} routes, {len(fails)} findings")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
