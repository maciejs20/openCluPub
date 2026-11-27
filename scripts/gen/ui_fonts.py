#!/usr/bin/env python3
# LVGL font generator of the service screen (Polish glyphs + LV_SYMBOL_*): writes src/ui/fonts/*.c, see the docstring.
# Usage: python3 scripts/gen/ui_fonts.py (no options; needs Node.js / npx)
# Exit codes: 0 written, 1 the font converter failed (an uncaught error also exits non-zero), 2 usage error.
"""Generates the LVGL fonts with Polish glyphs of the service screen: src/ui/fonts/*.c

The built-in LVGL fonts (Montserrat) have no Polish letters, so the panel has its own, from the same typefaces, with
the LV_SYMBOL_* symbols (FontAwesome) merged in, so labels like LV_SYMBOL_WIFI " Wi-Fi" work unchanged.

Needs Node.js (npx).  Run after a change of the character ranges (TEXT_RANGES) or the sizes:
    python scripts/gen/ui_fonts.py
The output is committed: a normal build does NOT need Node.js (scripts/build/check_glyphs.py checks the texts).

Sources (assets/fonts/): Montserrat (SIL OFL 1.1, OFL.txt),
FontAwesome 5 Free (from the LVGL repository, SIL OFL 1.1 / MIT).
"""

import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
# ścieżki względem ROOT (narzędzie wpisuje je do nagłówka pliku .c – wynik
# ma być taki sam na każdym komputerze)
SRC = "assets/fonts"
OUT = "src/ui/fonts"
CONVERTER = "lv_font_conv@1.5.3"

# ASCII + polskie litery + stopień, myślnik, cudzysłowy („” “ ’), punktor, wielokropek, strzałka →
# Znaki w tekstach UI spoza tego zakresu przerywają kompilację (scripts/build/check_glyphs.py).
TEXT_RANGES = (
    "0x20-0x7E,0xB0,0xD3,0xF3,0x104-0x107,0x118,0x119,0x141-0x144,0x15A,0x15B,0x179-0x17C,"
    "0x2013,0x2019,0x201C-0x201E,0x2022,0x2026,0x2192"
)

# Symbole LV_SYMBOL_* (lista z lvgl/scripts/built_in_font/built_in_font_gen.py, v9.2)
SYMBOLS = (
    "61441,61448,61451,61452,61453,61457,61459,61461,61465,61468,61473,61478,61479,61480,61502,61507,"
    "61512,61515,61516,61517,61521,61522,61523,61524,61543,61544,61550,61552,61553,61556,61559,61560,"
    "61561,61563,61587,61589,61636,61637,61639,61641,61664,61671,61674,61683,61724,61732,61787,61931,"
    "62016,62017,62018,62019,62020,62087,62099,62189,62212,62810,63426,63650"
)

# nazwa, plik kroju, rozmiar, zakres tekstu, czy dołączyć symbole
FONTS = [
    ("font_pl_14", "Montserrat-Medium.ttf", 14, TEXT_RANGES, True),
    ("font_pl_20", "Montserrat-Medium.ttf", 20, TEXT_RANGES, True),
    ("font_pl_28", "Montserrat-SemiBold.ttf", 28, TEXT_RANGES, True),
    # zegar: tylko cyfry i separatory – duży rozmiar bez kosztu całego alfabetu
    ("font_clock_72", "Montserrat-SemiBold.ttf", 72, "0x20,0x2D,0x2E,0x30-0x3A", False),
]


def converter_options(name, face, size, ranges, symbols):
    """Options of the font converter for one FONTS entry (relative paths, as written into the "Opts:" line of the
    generated file that scripts/build/check_glyphs.py reads)."""
    opts = [
        "--size", str(size), "--bpp", "4", "--format", "lvgl", "--no-compress",
        "--lv-include", "lvgl.h", "--lv-font-name", name,
        "--font", SRC + "/" + face, "-r", ranges,
    ]
    if symbols:
        opts += ["--font", SRC + "/FontAwesome5.woff", "-r", SYMBOLS]
    return opts + ["-o", OUT + "/" + name + ".c"]


def main(argv):
    """Generates every font of FONTS with the converter; returns the exit code (2 for any argument)."""
    if argv:
        print("usage: python3 scripts/gen/ui_fonts.py (no options)", file=sys.stderr)
        return 2
    os.chdir(ROOT)
    os.makedirs(OUT, exist_ok=True)
    npx = "npx.cmd" if os.name == "nt" else "npx"
    for name, face, size, ranges, symbols in FONTS:
        cmd = [npx, "-y", CONVERTER] + converter_options(name, face, size, ranges, symbols)
        print("[gen-fonts] %s (%d px)" % (name, size))
        result = subprocess.run(cmd, capture_output=True, text=True)
        if result.returncode != 0:
            print(result.stdout + result.stderr, file=sys.stderr)
            return 1
    print("[gen-fonts] gotowe: %s" % OUT)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
