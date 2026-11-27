#!/usr/bin/env python3
# Generator of the plugin pin tables in docs/targets.md (Python stdlib, run from the project root).
#
#   python3 scripts/gen/board_docs.py           rewrites the tables between the marker comments
#   python3 scripts/gen/board_docs.py --check   writes nothing; exit 1 when a table is stale
# Exit codes: 0 tables current or written (docs/targets.md is rewritten only when a table changes), 1 stale table
# (--check) or missing markers, 2 usage error.
#
# Source: the kPins initializer of every src/bsp/boards/<dir>/board_spec.h. Only pins with Role::None (offered to
# plugins) are listed. Capability words are the ones of the web pin table (web/js/board.js CAP_WORDS), the warning
# words those of PIN_WARNING_SHORT. Each table sits between "<!-- board-pins:<dir> begin -->" and
# "<!-- board-pins:<dir> end -->"; platform/scripts/build/check_targets.py calls stale_boards() and fails on a stale
# table.

import glob
import os
import re
import sys

DOC = os.path.join("docs", "targets.md")
TYPES = os.path.join("platform", "lib", "core", "board_base", "src", "board_base.h")

# Capability words of the web pin table: (bit mask, word); UART covers TX and RX; 256 is the active-low flag (Z-794).
CAP_WORDS = [(1, "we"), (2, "wy"), (4, "analog"), (8, "1-Wire"), (48, "UART"), (64, "I2C"), (256, "aktywne niskim")]
CAP_NO_PULL = 128

_CONST_RE = re.compile(r"constexpr\s+PinCap\s+(k\w+)\s*=\s*([^;]+);")


class DocError(Exception):
    """A spec or the document cannot be read in the expected format."""


def cap_constants(paths):
    """dict name -> value of every PinCap constant in the given files (later files may use earlier names)."""
    consts = {}
    for path in paths:
        with open(path, encoding="utf-8") as f:
            for name, expr in _CONST_RE.findall(f.read()):
                consts[name] = eval_caps(expr, consts, path)
    return consts


def eval_caps(expr, consts, where):
    """Value of a caps expression: an integer or names joined by "|"."""
    value = 0
    for part in expr.split("|"):
        part = re.sub(r"//.*", "", part).strip()
        if part.isdigit():
            value |= int(part)
        elif part in consts:
            value |= consts[part]
        else:
            raise DocError("%s: unknown capability %r" % (where, part))
    return value


def strip_comments(text):
    """Text without // comments outside string literals."""
    out = []
    for line in text.splitlines():
        in_str = False
        cut = len(line)
        for i, ch in enumerate(line):
            if ch == '"' and (i == 0 or line[i - 1] != "\\"):
                in_str = not in_str
            elif not in_str and line.startswith("//", i):
                cut = i
                break
        out.append(line[:cut])
    return "\n".join(out)


def split_top(body):
    """Splits an initializer body into its {…} entries (braces inside strings ignored); returns their texts."""
    entries, depth, in_str, start = [], 0, False, 0
    for i, ch in enumerate(body):
        if ch == '"':
            in_str = not in_str
        elif in_str:
            continue
        elif ch == "{":
            depth += 1
            if depth == 1:
                start = i + 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                entries.append(body[start:i])
    return entries


def split_fields(entry):
    """Comma-separated fields of one entry, strings kept whole and unquoted."""
    fields, cur, in_str = [], "", False
    for ch in entry:
        if ch == '"':
            in_str = not in_str
            cur += ch
        elif ch == "," and not in_str:
            fields.append(cur.strip())
            cur = ""
        else:
            cur += ch
    if cur.strip():
        fields.append(cur.strip())
    return [f[1:-1] if f.startswith('"') and f.endswith('"') else f for f in fields]


def parse_pins(spec_path, consts):
    """List of (gpio, caps, strapping, connector) of the Role::None pins of one spec."""
    with open(spec_path, encoding="utf-8") as f:
        text = strip_comments(f.read())
    m = re.search(r"kPins\[\]\s*=\s*\{(.*?)\n\};", text, re.S)
    if not m:
        raise DocError("%s: no kPins initializer" % spec_path)
    pins = []
    for entry in split_top(m.group(1)):
        fields = split_fields(entry)
        if len(fields) < 6:
            raise DocError("%s: kPins entry with %d fields: %s" % (spec_path, len(fields), entry.strip()))
        if fields[1] != "Role::None":
            continue
        pins.append((int(fields[0]), eval_caps(fields[2], consts, spec_path), fields[3] == "true", fields[4]))
    return pins


def table(pins):
    """Markdown table of the plugin pins."""
    lines = ["| GPIO | Złącze | Możliwości | Uwagi |", "|---|---|---|---|"]
    for gpio, caps, strap, connector in pins:
        words = [w for bits, w in CAP_WORDS if caps & bits]
        notes = []
        if strap:
            notes.append("pin rozruchowy")
        if caps & CAP_NO_PULL:
            notes.append("bez podciągania")
        lines.append("| %d | %s | %s | %s |" % (gpio, connector or "–", ", ".join(words), ", ".join(notes) or "–"))
    return "\n".join(lines)


def render(root, doc_text):
    """The document text with every board table regenerated."""
    specs = sorted(glob.glob(os.path.join(root, "src", "bsp", "boards", "*", "board_spec.h")))
    for spec in specs:
        board = os.path.basename(os.path.dirname(spec))
        consts = cap_constants([os.path.join(root, TYPES), spec])
        begin = "<!-- board-pins:%s begin -->" % board
        end = "<!-- board-pins:%s end -->" % board
        pat = re.compile(re.escape(begin) + r".*?" + re.escape(end), re.S)
        if not pat.search(doc_text):
            raise DocError("%s: no markers for %s" % (DOC, board))
        block = begin + "\n" + table(parse_pins(spec, consts)) + "\n" + end
        doc_text = pat.sub(lambda _m: block, doc_text)
    return doc_text


def stale_boards(root):
    """List of error texts: empty when docs/targets.md holds the current tables."""
    try:
        with open(os.path.join(root, DOC), encoding="utf-8") as f:
            text = f.read()
        if render(root, text) != text:
            return ["%s: pin tables are stale (run python3 scripts/gen/board_docs.py)" % DOC]
    except (DocError, OSError) as exc:
        return [str(exc)]
    return []


def main():
    """Regenerates (or with --check only compares) the tables; returns the exit code."""
    root = os.getcwd()
    args = sys.argv[1:]
    if args not in ([], ["--check"]):
        print("usage: python3 scripts/gen/board_docs.py [--check]", file=sys.stderr)
        return 2
    if args:
        errors = stale_boards(root)
        for e in errors:
            print("board_docs: %s" % e)
        return 1 if errors else 0
    path = os.path.join(root, DOC)
    try:
        with open(path, encoding="utf-8") as f:
            text = f.read()
        new = render(root, text)
    except (DocError, OSError) as exc:
        print("board_docs: %s" % exc)
        return 1
    if new != text:
        tmp = path + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            f.write(new)
        os.replace(tmp, path)
    print("board_docs: %s %s" % (DOC, "updated" if new != text else "unchanged"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
