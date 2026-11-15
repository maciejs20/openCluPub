Import("env")

# Każdy znak w tekstach interfejsu musi być w czcionkach panelu – brakujący glif
# LVGL rysuje jako pustkę i przy każdym odświeżeniu loguje ostrzeżenie.
# The text literals in src/ui and src/diag (self-test results are shown on the screen) are checked against the
# ranges stored in the generated files src/ui/fonts/font_pl_*.c (the "Opts:" line), not in scripts/gen/ui_fonts.py,
# so a range change without regenerating the fonts shows up too.
# A missing character stops the build: add it to TEXT_RANGES in scripts/gen/ui_fonts.py
# and run "python scripts/gen/ui_fonts.py".

import glob
import os
import re
import sys

PROJECT_DIR = env.subst("$PROJECT_DIR")
FONT_GLOB = os.path.join(PROJECT_DIR, "src", "ui", "fonts", "font_pl_*.c")
# Screen texts: the ui task (src/ui), the self-test results (src/diag) and the screen libraries (lib/ui), sources and
# headers.
SOURCE_DIRS = [os.path.join(PROJECT_DIR, "src", "ui"), os.path.join(PROJECT_DIR, "src", "diag"),
               os.path.join(PROJECT_DIR, "lib", "ui")]
SOURCE_EXTS = ("*.cpp", "*.h")


def _parse_ranges(spec, base):
    codes = set()
    for part in spec.split(","):
        part = part.strip()
        if not part:
            continue
        if "-" in part:
            a, b = part.split("-")
            codes.update(range(int(a, base), int(b, base) + 1))
        else:
            codes.add(int(part, base))
    return codes


def _font_codes(path):
    """Znaki czcionki z wiersza Opts (lv_font_conv): pary "--font plik -r zakres"."""
    with open(path, encoding="utf-8") as f:
        head = f.read(4096)
    m = re.search(r"Opts:(.*)", head)
    if not m:
        return None
    codes = set()
    for _font, spec in re.findall(r"--font\s+(\S+)\s+-r\s+(\S+)", m.group(1)):
        codes |= _parse_ranges(spec, 16 if "0x" in spec else 10)
    return codes


def _string_literals(text):
    """Treść literałów "..." poza komentarzami i literałami znakowymi."""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            i = text.find("\n", i)
            i = n if i < 0 else i
        elif text.startswith("/*", i):
            i = text.find("*/", i + 2)
            i = n if i < 0 else i + 2
        elif c == "'":
            i += 1
            while i < n and text[i] != "'":
                i += 2 if text[i] == "\\" else 1
            i += 1
        elif c == '"':
            i += 1
            start = i
            while i < n and text[i] != '"':
                i += 2 if text[i] == "\\" else 1
            out.append(text[start:i])
            i += 1
        else:
            i += 1
    return out


def _check():
    fonts = sorted(glob.glob(FONT_GLOB))
    allowed = None
    for path in fonts:
        codes = _font_codes(path)
        if codes is None:
            sys.stderr.write("[check-glyphs] BŁĄD: brak wiersza Opts w %s\n" % os.path.basename(path))
            env.Exit(1)
        allowed = codes if allowed is None else allowed & codes
    if not allowed:
        sys.stderr.write("[check-glyphs] BŁĄD: brak czcionek src/ui/fonts/font_pl_*.c\n")
        env.Exit(1)

    missing = {}
    for d in SOURCE_DIRS:
        paths = [p for ext in SOURCE_EXTS for p in glob.glob(os.path.join(d, "**", ext), recursive=True)]
        for path in sorted(paths):
            if os.sep + "fonts" + os.sep in path:
                continue
            with open(path, encoding="utf-8") as f:
                literals = _string_literals(f.read())
            for lit in literals:
                for ch in lit:
                    if ord(ch) > 0x7E and ord(ch) not in allowed:
                        missing.setdefault(ord(ch), set()).add(os.path.relpath(path, PROJECT_DIR))
    if missing:
        for code, files in sorted(missing.items()):
            sys.stderr.write("[check-glyphs] BŁĄD: znak U+%04X nie ma glifu w czcionkach (%s)\n"
                             % (code, ", ".join(sorted(files))))
        sys.stderr.write("[check-glyphs] dopisz go do TEXT_RANGES w scripts/gen/ui_fonts.py "
                         "i uruchom: python scripts/gen/ui_fonts.py\n")
        env.Exit(1)
    print("[check-glyphs] OK (%d czcionek)" % len(fonts))


_check()
