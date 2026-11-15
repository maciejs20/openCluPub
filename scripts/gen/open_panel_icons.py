# open_panel_icons.py – manual tool: render the 138 SmartPanel icon names from Font Awesome Free 5.9.0 Solid
# (assets/fonts/FontAwesome5.woff) to 1-bit bitmaps of the original icon sizes and write the committed header
# lib/smartpanel/smartpanel_oled/src/panel_icons.h (open replacement of the Grenton icons, Z-529).
# The build does not run it; it only compiles the committed header.
# Usage: python3 scripts/gen/open_panel_icons.py [<output-header>] [--preview <png>]
# Exit codes: 0 written, 1 on an error (uncaught exception).
"""
open_panel_icons.py – generate lib/smartpanel/smartpanel_oled/src/panel_icons.h from Font Awesome Free.

Usage (by hand, needs Pillow):
    python3 scripts/gen/open_panel_icons.py [<output-header>] [--preview <png>]

Every icon: the mapped glyph is rendered large, cropped to its ink, scaled to fit width x height with the aspect kept,
centred and thresholded at 50 %.  An "off" variant keeps only the outline of the glyph, so on/off pairs differ.
"bar1".."bar4" keep the left 1/4..4/4 of the signal glyph (level indicator).
Licence: Font Awesome Free icons CC BY 4.0, font SIL OFL 1.1 (assets/fonts/FontAwesome5-LICENSE.txt).
"""

import os
import sys

from PIL import Image, ImageFont

_HERE = os.path.dirname(os.path.abspath(__file__))
_PROJECT_DIR = os.path.dirname(os.path.dirname(_HERE))
_FONT = os.path.join(_PROJECT_DIR, "assets", "fonts", "FontAwesome5.woff")
_OUT = os.path.join(_PROJECT_DIR, "lib", "smartpanel", "smartpanel_oled", "src", "panel_icons.h")
_RENDER_PX = 256  # glyph render size before scaling down (quality of the anti-aliased source)

# Original icon sizes (width, height) of the SmartPanel 7.0.6 icon set, our own record of the names and sizes the
# renderer and the OM configuration expect.
_SIZES = {
    "a1": (12, 12), "a2": (12, 12), "ac1": (12, 12), "ac2": (12, 12), "acm": (23, 14), "ah1": (11, 11),
    "ah2": (11, 11), "aircold": (64, 32), "airwarm": (64, 32), "airwmcd": (64, 32), "alarm": (64, 32),
    "alarmgo": (64, 32), "alarmset": (64, 32), "arrdown": (64, 32), "arrdowns": (16, 16), "arrlefts": (16, 16),
    "arrodown": (64, 32), "arroleft": (64, 32), "arrorigh": (64, 32), "arroup": (64, 32), "arrright": (16, 16),
    "arrup": (64, 32), "arrups": (16, 16), "arrupsm": (16, 16), "automat": (64, 32), "autot": (40, 32),
    "back": (64, 32), "bar1": (12, 12), "bar2": (12, 12), "bar3": (12, 12), "bar4": (12, 12),
    "brekfast": (64, 32), "brektime": (64, 32), "chektime": (64, 32), "cold": (64, 32), "concierg": (64, 32),
    "dontdist": (64, 32), "doorbel": (64, 32), "down": (123, 64), "drink1": (64, 32), "drink2": (64, 32),
    "economic": (64, 32), "elevato1": (64, 32), "elevato2": (64, 32), "fan": (64, 32), "fan0s": (48, 16),
    "fan1": (64, 32), "fan1s": (48, 16), "fan2": (64, 32), "fan2s": (48, 16), "fan3": (28, 26), "fan3s": (48, 16),
    "fan4": (28, 26), "fanautos": (48, 16), "fire": (64, 32), "grclosed": (64, 32), "gropen": (64, 32),
    "gtclosed": (64, 32), "gtopen": (64, 32), "gym": (64, 32), "heart": (19, 18), "heatoff": (64, 32),
    "heaton": (64, 32), "lamp1off": (64, 32), "lamp1on": (64, 32), "lamp2off": (64, 32), "lamp2on": (64, 32),
    "lamp3off": (64, 32), "lamp3on": (64, 32), "laundry": (64, 32), "led_off": (64, 32), "led_on": (64, 32),
    "left": (128, 64), "locked": (64, 32), "longp": (43, 26), "luggtrol": (64, 32), "menu": (128, 64),
    "minminus": (16, 16), "minus": (64, 32), "movies": (64, 32), "moviet": (64, 32), "music": (64, 32),
    "next": (64, 32), "onoff": (64, 32), "path_s": (64, 32), "pause": (64, 32), "play": (64, 32), "plus": (64, 32),
    "presence": (64, 32), "previous": (64, 32), "right": (128, 64), "roll1": (64, 32), "roll2": (64, 32),
    "rollc": (64, 32), "rollcin": (64, 32), "rollcout": (64, 32), "rolldown": (64, 32), "rollmid": (64, 32),
    "rollo": (64, 32), "rolloin": (64, 32), "rolloout": (64, 32), "rollup": (64, 32), "rwinc": (64, 32),
    "rwinop": (64, 32), "safe": (64, 32), "sauna": (64, 32), "sauna2": (64, 32), "sday": (64, 32),
    "sdefault": (64, 32), "servclea": (64, 32), "servlaun": (64, 32), "shclosed": (64, 32), "shgroup": (64, 32),
    "shopen": (64, 32), "sleep": (64, 32), "smile": (64, 32), "smood": (64, 32), "smovie": (64, 32),
    "snight": (64, 32), "socket": (64, 32), "sparty": (64, 32), "sproff": (64, 32), "spron": (64, 32),
    "stoppaus": (64, 32), "sun": (64, 32), "taxi": (64, 32), "temp": (64, 32), "tempcold": (64, 32),
    "tempt": (12, 16), "tempwarm": (64, 32), "unlocked": (64, 32), "up": (128, 64), "warning": (64, 32),
    "water": (64, 32), "winclose": (64, 32), "wind": (64, 32), "wingroup": (64, 32), "winopen": (64, 32),
}

# Font Awesome 5.9.0 Solid code points used below.
_FA = {
    "adjust": 0xF042, "arrow-down": 0xF063, "arrow-left": 0xF060, "arrow-right": 0xF061, "arrow-up": 0xF062,
    "arrow-circle-down": 0xF0AB, "arrow-circle-left": 0xF0A8, "arrow-circle-right": 0xF0A9,
    "arrow-circle-up": 0xF0AA, "arrows-alt-v": 0xF338, "backward": 0xF04A, "ban": 0xF05E, "bars": 0xF0C9,
    "bed": 0xF236, "bell": 0xF0F3, "bullhorn": 0xF0A1, "broom": 0xF51A, "calendar-check": 0xF274,
    "caret-down": 0xF0D7, "caret-up": 0xF0D8, "caret-square-down": 0xF150, "caret-square-left": 0xF191,
    "caret-square-right": 0xF152, "caret-square-up": 0xF151, "clock": 0xF017, "cocktail": 0xF561,
    "coffee": 0xF0F4, "concierge-bell": 0xF562, "dumbbell": 0xF44B, "exchange-alt": 0xF362,
    "exclamation-triangle": 0xF071, "film": 0xF008, "fire": 0xF06D, "fire-alt": 0xF7E4, "forward": 0xF04E,
    "glass-cheers": 0xF79F, "grip-lines-vertical": 0xF7A5, "hand-paper": 0xF256, "hand-pointer": 0xF25A,
    "heart": 0xF004, "hot-tub": 0xF593, "layer-group": 0xF5FD, "leaf": 0xF06C, "lightbulb": 0xF0EB,
    "list": 0xF03A, "lock": 0xF023, "lock-open": 0xF3C1, "magic": 0xF0D0, "minus-circle": 0xF056,
    "minus-square": 0xF146, "moon": 0xF186, "music": 0xF001, "pause": 0xF04C, "play": 0xF04B, "plug": 0xF1E6,
    "plus-circle": 0xF055, "power-off": 0xF011, "road": 0xF018, "beer": 0xF0FC, "shield-alt": 0xF3ED,
    "shower": 0xF2CC, "sign-in-alt": 0xF2F6, "sign-out-alt": 0xF2F5, "signal": 0xF012, "smile": 0xF118,
    "snowflake": 0xF2DC, "sort": 0xF0DC, "spa": 0xF5BB, "spinner": 0xF110, "square": 0xF0C8, "star": 0xF005,
    "stop": 0xF04D, "suitcase-rolling": 0xF5C1, "sun": 0xF185, "sync": 0xF021, "sync-alt": 0xF2F1,
    "taxi": 0xF1BA, "temperature-high": 0xF769, "temperature-low": 0xF76B, "th-large": 0xF009,
    "thermometer-half": 0xF2C9, "tint": 0xF043, "tshirt": 0xF553, "undo": 0xF0E2, "user": 0xF007,
    "utensils": 0xF2E7, "video": 0xF03D, "warehouse": 0xF494, "water": 0xF773, "wind": 0xF72E,
    "window-maximize": 0xF2D0, "window-restore": 0xF2D2, "columns": 0xF0DB, "angle-double-up": 0xF102,
    "angle-double-down": 0xF103, "compress-arrows-alt": 0xF78C, "expand-arrows-alt": 0xF31E,
}

# Icon name -> (glyph, style).  Style "solid" = filled glyph, "outline" = only its edge (the "off" member of an
# on/off pair), "barN" = left N/4 of the glyph.  Glyphs without an exact Font Awesome 5.9.0 equivalent are the
# closest available (fan -> spinner, elevator -> arrows, radiator -> fire-alt, text icons -> arrows / list).
_MAP = {
    "a1": ("sync-alt", "solid"), "a2": ("sync", "solid"), "ac1": ("snowflake", "solid"),
    "ac2": ("snowflake", "outline"), "acm": ("exchange-alt", "solid"), "ah1": ("water", "solid"),
    "ah2": ("water", "outline"), "aircold": ("snowflake", "solid"), "airwarm": ("sun", "solid"),
    "airwmcd": ("adjust", "solid"), "alarm": ("bullhorn", "solid"), "alarmgo": ("bell", "solid"),
    "alarmset": ("clock", "solid"), "arrdown": ("arrow-circle-down", "solid"),
    "arrdowns": ("caret-square-down", "solid"), "arrlefts": ("caret-square-left", "solid"),
    "arrodown": ("arrow-circle-down", "outline"), "arroleft": ("arrow-circle-left", "solid"),
    "arrorigh": ("arrow-circle-right", "solid"), "arroup": ("arrow-circle-up", "outline"),
    "arrright": ("caret-square-right", "solid"), "arrup": ("arrow-circle-up", "solid"),
    "arrups": ("caret-square-up", "solid"), "arrupsm": ("caret-up", "solid"), "automat": ("magic", "solid"),
    "autot": ("thermometer-half", "solid"), "back": ("undo", "solid"), "bar1": ("signal", "bar1"),
    "bar2": ("signal", "bar2"), "bar3": ("signal", "bar3"), "bar4": ("signal", "bar4"),
    "brekfast": ("utensils", "solid"), "brektime": ("coffee", "solid"), "chektime": ("calendar-check", "solid"),
    "cold": ("snowflake", "solid"), "concierg": ("concierge-bell", "solid"), "dontdist": ("hand-paper", "solid"),
    "doorbel": ("bell", "solid"), "down": ("arrow-down", "solid"), "drink1": ("cocktail", "solid"),
    "drink2": ("beer", "solid"), "economic": ("leaf", "solid"), "elevato1": ("arrows-alt-v", "solid"),
    "elevato2": ("sort", "solid"), "fan": ("spinner", "solid"), "fan0s": ("spinner", "outline"),
    "fan1": ("spinner", "solid"), "fan1s": ("spinner", "solid"), "fan2": ("spinner", "solid"),
    "fan2s": ("spinner", "solid"), "fan3": ("spinner", "solid"), "fan3s": ("spinner", "solid"),
    "fan4": ("spinner", "solid"), "fanautos": ("sync-alt", "solid"), "fire": ("fire", "solid"),
    "grclosed": ("warehouse", "solid"), "gropen": ("warehouse", "outline"),
    "gtclosed": ("grip-lines-vertical", "solid"), "gtopen": ("grip-lines-vertical", "outline"),
    "gym": ("dumbbell", "solid"), "heart": ("heart", "solid"), "heatoff": ("fire-alt", "outline"),
    "heaton": ("fire-alt", "solid"), "lamp1off": ("lightbulb", "outline"), "lamp1on": ("lightbulb", "solid"),
    "lamp2off": ("lightbulb", "outline"), "lamp2on": ("lightbulb", "solid"),
    "lamp3off": ("lightbulb", "outline"), "lamp3on": ("lightbulb", "solid"), "laundry": ("tshirt", "solid"),
    "led_off": ("lightbulb", "outline"), "led_on": ("lightbulb", "solid"), "left": ("arrow-left", "solid"),
    "locked": ("lock", "solid"), "longp": ("hand-pointer", "solid"), "luggtrol": ("suitcase-rolling", "solid"),
    "menu": ("list", "solid"), "minminus": ("minus-square", "solid"), "minus": ("minus-circle", "solid"),
    "movies": ("film", "solid"), "moviet": ("video", "solid"), "music": ("music", "solid"),
    "next": ("forward", "solid"), "onoff": ("power-off", "solid"), "path_s": ("road", "solid"),
    "pause": ("pause", "solid"), "play": ("play", "solid"), "plus": ("plus-circle", "solid"),
    "presence": ("user", "solid"), "previous": ("backward", "solid"), "right": ("arrow-right", "solid"),
    "roll1": ("sign-in-alt", "solid"), "roll2": ("sign-out-alt", "solid"), "rollc": ("bars", "solid"),
    "rollcin": ("compress-arrows-alt", "solid"), "rollcout": ("expand-arrows-alt", "solid"),
    "rolldown": ("angle-double-down", "solid"), "rollmid": ("columns", "solid"), "rollo": ("square", "outline"),
    "rolloin": ("compress-arrows-alt", "outline"), "rolloout": ("expand-arrows-alt", "outline"),
    "rollup": ("angle-double-up", "solid"), "rwinc": ("window-maximize", "solid"),
    "rwinop": ("window-maximize", "outline"), "safe": ("shield-alt", "solid"), "sauna": ("hot-tub", "solid"),
    "sauna2": ("spa", "solid"), "sday": ("sun", "solid"), "sdefault": ("star", "solid"),
    "servclea": ("broom", "solid"), "servlaun": ("tshirt", "solid"), "shclosed": ("bars", "solid"),
    "shgroup": ("layer-group", "solid"), "shopen": ("square", "outline"), "sleep": ("bed", "solid"),
    "smile": ("smile", "solid"), "smood": ("heart", "solid"), "smovie": ("film", "solid"),
    "snight": ("moon", "solid"), "socket": ("plug", "solid"), "sparty": ("glass-cheers", "solid"),
    "sproff": ("shower", "outline"), "spron": ("shower", "solid"), "stoppaus": ("stop", "solid"),
    "sun": ("sun", "solid"), "taxi": ("taxi", "solid"), "temp": ("thermometer-half", "solid"),
    "tempcold": ("temperature-low", "solid"), "tempt": ("thermometer-half", "solid"),
    "tempwarm": ("temperature-high", "solid"), "unlocked": ("lock-open", "solid"), "up": ("arrow-up", "solid"),
    "warning": ("exclamation-triangle", "solid"), "water": ("tint", "solid"),
    "winclose": ("window-restore", "solid"), "wind": ("wind", "solid"), "wingroup": ("th-large", "solid"),
    "winopen": ("window-restore", "outline"),
}


def _glyph(font: ImageFont.FreeTypeFont, glyph: str) -> Image.Image:
    """Render `glyph` at _RENDER_PX and return the grey image cropped to its ink; stops when the glyph is empty."""
    mask = font.getmask(chr(_FA[glyph]))
    img = Image.frombytes("L", mask.size, bytes(mask))
    box = img.getbbox()
    if box is None:
        raise SystemExit(f"[open_panel_icons] glyph {glyph!r} is empty in {_FONT}")
    return img.crop(box)


def _fit(img: Image.Image, w: int, h: int) -> list[list[bool]]:
    """Scale `img` to fit w x h with the aspect kept, centre it, threshold at 50 %; return rows of lit flags."""
    scale = min(w / img.width, h / img.height)
    sw = max(1, round(img.width * scale))
    sh = max(1, round(img.height * scale))
    small = img.resize((sw, sh), Image.LANCZOS)
    ox = (w - sw) // 2
    oy = (h - sh) // 2
    rows = [[False] * w for _ in range(h)]
    for y in range(sh):
        for x in range(sw):
            rows[oy + y][ox + x] = small.getpixel((x, y)) >= 128
    return rows


def _outline(rows: list[list[bool]]) -> list[list[bool]]:
    """Keep only lit pixels with an unlit (or outside) 4-neighbour: the edge of the shape."""
    h = len(rows)
    w = len(rows[0])

    # Pixel lookup that treats everything outside the bitmap as unlit.
    def lit(x: int, y: int) -> bool:
        return 0 <= x < w and 0 <= y < h and rows[y][x]

    return [[rows[y][x] and not (lit(x - 1, y) and lit(x + 1, y) and lit(x, y - 1) and lit(x, y + 1))
             for x in range(w)] for y in range(h)]


def render(font: ImageFont.FreeTypeFont, name: str) -> list[list[bool]]:
    """Return the lit-pixel rows of icon `name` at its original size, following _MAP."""
    w, h = _SIZES[name]
    glyph, style = _MAP[name]
    img = _glyph(font, glyph)
    if style.startswith("bar"):
        # Level N of 4: the left N quarters of the signal glyph, placed at its full-glyph position.
        keep = img.width * int(style[3:]) // 4
        part = Image.new("L", img.size, 0)
        part.paste(img.crop((0, 0, keep, img.height)), (0, 0))
        img = part
    rows = _fit(img, w, h)
    return _outline(rows) if style == "outline" else rows


def pack(rows: list[list[bool]]) -> bytes:
    """Pack lit-pixel rows to 1 bpp, MSB = leftmost pixel, bytes per row = ceil(width / 8)."""
    out = bytearray()
    for row in rows:
        line = bytearray((len(row) + 7) // 8)
        for x, on in enumerate(row):
            if on:
                line[x // 8] |= 0x80 >> (x % 8)
        out += line
    return bytes(out)


def preview(icons: dict[str, list[list[bool]]], path: str) -> None:
    """Write a PNG sheet of all icons (10 per row, white on dark grey) for a visual check."""
    from PIL import ImageDraw  # noqa: PLC0415

    cw, ch, cols = 140, 80, 10
    names = sorted(icons)
    sheet = Image.new("L", (cols * cw, ((len(names) + cols - 1) // cols) * ch), 40)
    draw = ImageDraw.Draw(sheet)
    for i, name in enumerate(names):
        ox = (i % cols) * cw + 2
        oy = (i // cols) * ch + 2
        for y, row in enumerate(icons[name]):
            for x, on in enumerate(row):
                if on:
                    sheet.putpixel((ox + x, oy + y), 255)
        draw.text((ox, oy + 66), name, fill=180)
    sheet.save(path)


def main(argv: list[str]) -> None:
    """Render every icon, write the header (and the preview PNG with --preview <png>)."""
    sys.path.insert(0, _HERE)
    from smartpanel_icons import build_header, write_header  # noqa: PLC0415

    args = list(argv)
    preview_path = None
    if "--preview" in args:
        i = args.index("--preview")
        preview_path = args[i + 1]
        del args[i:i + 2]
    out = args[0] if args else _OUT
    if set(_SIZES) != set(_MAP):
        raise SystemExit(f"[open_panel_icons] size and glyph tables differ: {sorted(set(_SIZES) ^ set(_MAP))}")
    font = ImageFont.truetype(_FONT, _RENDER_PX)
    icons = {name: render(font, name) for name in sorted(_SIZES)}
    packed = [(name, _SIZES[name][0], _SIZES[name][1], pack(icons[name])) for name in sorted(icons)]
    preamble = ("// AUTO-GENERATED by scripts/gen/open_panel_icons.py from Font Awesome Free 5.9.0 Solid\n"
                "// (icons CC BY 4.0, font SIL OFL 1.1 – assets/fonts/FontAwesome5-LICENSE.txt) – do not edit.\n"
                f"// {len(packed)} icons with the names and sizes of the SmartPanel icon set (Z-529).\n"
                "// Regenerate with: python3 scripts/gen/open_panel_icons.py")
    write_header(out, build_header(packed, preamble), len(packed), sum(len(p[3]) for p in packed),
                 "open_panel_icons")
    if preview_path:
        preview(icons, preview_path)


if __name__ == "__main__":
    main(sys.argv[1:])
