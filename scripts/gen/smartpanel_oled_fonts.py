#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright 2026 openClu project contributors
#
# Generates bitmap fonts for the SmartPanel OLED renderer.
# Produces two headers:
#   lib/smartpanel/smartpanel_oled/src/gen/oled_fonts_gen.h       – 1-bit, 10/14/28 px cap-height
#   lib/smartpanel/smartpanel_oled/src/gen/oled_fonts_hires_gen.h – 4-bit alpha, 30/42/84 px cap-height (3×): glyph
#     descriptors and data sizes only; the bitmaps go to assets/gen/hires_font{1,2,3}.bin, packed into the
#     "assets" flash partition by scripts/build/build_assets.py (D-47, read in place, not copied to PSRAM)
#
# Mono header (oled_fonts_gen.h):
#   Three sizes matching the SmartPanel PrintText/PrintFloat API
#   (manual ch. XII.5, section "Print Text"):
#     size 1 → 10 px tall  (kOledFont1)
#     size 2 → 14 px tall  (kOledFont2)
#     size 3 → 28 px tall  (kOledFont3)
#   Metrics of SmartPanel module firmware 7.0.6 (build/spec-smartpanel-thermostat-page.md 1.1: cap height
#   10/14/28, digit advance 7/9/19, '.' 4/5/10, space 3/4/9, '°' 5/7/15, 'C' 8/11/22; size 3 bold).  The
#   module's glyph bitmaps are not free, so the glyphs are drawn from DejaVu Sans (sizes 1, 2) and DejaVu Sans
#   Bold (size 3), narrowed horizontally so the digit advance matches; the measured advances are set exactly.
#   Rendered antialiased, narrowed, then thresholded at 50 %; packed 1 bit per pixel.
#
# Hi-res header (oled_fonts_hires_gen.h):
#   Three sizes at 3× the mono cap-heights (30/42/84 px), rendered antialiased
#   (fontmode = "L", greyscale, 8-bit per channel), narrowed by the same factor as the mono size, then
#   quantised to 4 bits per pixel (0–15, where 15 = fully lit).  The hi-res advance is exactly 3× the mono
#   advance, so the hi-res pen for each glyph step is:
#     hires_pen = 3 × logical_pen
#   x_off and y_off are in hi-res pixels (= 3× the mono offsets).
#
# Glyph set: ASCII printable (0x20–0x7E) + Polish letters + degree sign (114 glyphs).
#
# Source fonts: DejaVuSans.ttf and DejaVuSans-Bold.ttf (Bitstream Vera / DejaVu licence, free to embed)
# copied to assets/fonts/ (DejaVuSans-LICENSE.txt covers both).
#
# Usage:
#   python scripts/gen/smartpanel_oled_fonts.py
# Exit codes: 0 written, 1 on an error (uncaught exception).
# All outputs (headers and assets/gen blobs) are committed; a plain build does NOT need this script.

import os
import math
from PIL import Image, ImageFont, ImageDraw

# ---------------------------------------------------------------------------
# Configuration

ROOT        = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FONT_PATH   = os.path.join(ROOT, "assets", "fonts", "DejaVuSans.ttf")
BOLD_PATH   = os.path.join(ROOT, "assets", "fonts", "DejaVuSans-Bold.ttf")
MONO_PATH   = os.path.join(ROOT, "lib", "smartpanel", "smartpanel_oled", "src", "gen", "oled_fonts_gen.h")
HIRES_PATH  = os.path.join(ROOT, "lib", "smartpanel", "smartpanel_oled", "src", "gen", "oled_fonts_hires_gen.h")
# Hi-res bitmaps (one blob per size) for the asset image, packed by scripts/build/build_assets.py.
ASSET_DIR   = os.path.join(ROOT, "assets", "gen")

# Mono font sizes: (constant name, API index, target cap-height in pixels).
MONO_FONT_CONFIGS = [
    ("kOledFont1", 1, 10),
    ("kOledFont2", 2, 14),
    ("kOledFont3", 3, 28),
]

# Hi-res font sizes: 3× the mono cap-heights.
HIRES_FONT_CONFIGS = [
    ("kHiResFont1", 1, 30),
    ("kHiResFont2", 2, 42),
    ("kHiResFont3", 3, 84),
]

# Per API size: source font and the advances measured in SmartPanel module firmware 7.0.6
# (build/spec-smartpanel-thermostat-page.md 1.1).  The digit advance sets the horizontal narrowing factor.
SIZE_FONT = {1: FONT_PATH, 2: FONT_PATH, 3: BOLD_PATH}
SIZE_ADVANCE = {
    1: {"digit": 7, ".": 4, " ": 3, "\u00b0": 5, "C": 8},
    2: {"digit": 9, ".": 5, " ": 4, "\u00b0": 7, "C": 11},
    3: {"digit": 19, ".": 10, " ": 9, "\u00b0": 15, "C": 22},
}


def x_scale(font, api_idx: int, factor: int = 1) -> float:
    """Horizontal narrowing factor of size `api_idx` rendered `factor` times larger (3 for hi-res):
    `factor` x 7.0.6 digit advance / advance of '0' in `font`."""
    return factor * SIZE_ADVANCE[api_idx]["digit"] / font.getlength("0")


def advance_of(font, cp: int, api_idx: int, scale: float) -> int:
    """Logical advance of `cp`: the 7.0.6 value for digits and the measured glyphs, else the narrowed one."""
    ch = chr(cp)
    table = SIZE_ADVANCE[api_idx]
    if ch.isdigit():
        return table["digit"]
    if ch in table:
        return table[ch]
    return max(1, int(round(font.getlength(ch) * scale)))


def narrowed_glyph(font, ch: str, scale: float, bbox):
    """Greyscale image of `ch` cropped to its ink box and narrowed by `scale`; (image, x offset)."""
    glyph_w = bbox[2] - bbox[0]
    glyph_h = bbox[3] - bbox[1]
    img = Image.new("L", (glyph_w + 2, glyph_h + 2), 0)
    draw = ImageDraw.Draw(img)
    draw.fontmode = "L"
    draw.text((-bbox[0] + 1, -bbox[1] + 1), ch, font=font, fill=255)
    img = img.crop((1, 1, glyph_w + 1, glyph_h + 1))
    new_w = max(1, int(round(glyph_w * scale)))
    img = img.resize((new_w, glyph_h), Image.LANCZOS)
    return img, int(round(bbox[0] * scale))

# Glyph codepoints: ASCII printable (0x20–0x7E) + Polish letters + degree sign.
CODEPOINTS = list(range(0x20, 0x7F)) + [
    0xB0,   # degree sign °
    0xD3,   # Ó
    0xF3,   # ó
    0x104,  # Ą
    0x105,  # ą
    0x106,  # Ć
    0x107,  # ć
    0x118,  # Ę
    0x119,  # ę
    0x141,  # Ł
    0x142,  # ł
    0x143,  # Ń
    0x144,  # ń
    0x15A,  # Ś
    0x15B,  # ś
    0x179,  # Ź
    0x17A,  # ź
    0x17B,  # Ż
    0x17C,  # ż
]

# ---------------------------------------------------------------------------
# Helpers

def find_pil_size(font_path: str, target_height: int) -> int:
    """Binary-search the PIL font size that gives cap-height == target_height."""
    lo, hi = 4, target_height * 3
    for _ in range(30):
        mid = (lo + hi) // 2
        font = ImageFont.truetype(font_path, size=mid)
        bbox = font.getbbox("H")
        h = bbox[3] - bbox[1]
        if h < target_height:
            lo = mid + 1
        else:
            hi = mid
    return lo


def render_glyph_mono(font, cp: int, cap_h: int, cap_top: int, api_idx: int, scale: float):
    """Render one codepoint to a 1-bit bitmap cropped to its ink box, narrowed by `scale`.

    Returns (width, rows, bpr, data_bytes, x_off, y_off, advance).
    Pixels with luminance >= 128 after narrowing are set to 1 (white); background is 0.
    For whitespace glyphs the bitmap is all-zero with cap_h rows.
    """
    ch = chr(cp)
    bbox = font.getbbox(ch)
    adv = advance_of(font, cp, api_idx, scale)
    if bbox is None or bbox[2] <= bbox[0] or bbox[3] <= bbox[1]:
        bpr = max(1, math.ceil(adv / 8))
        data = bytes(bpr * cap_h)
        return adv, cap_h, bpr, data, 0, 0, adv

    img, x_off = narrowed_glyph(font, ch, scale, bbox)
    pixels = img.load()
    w, rows = img.size
    bpr = max(1, math.ceil(w / 8))
    data = bytearray(bpr * rows)
    for row in range(rows):
        for col in range(w):
            if pixels[col, row] >= 128:
                byte_idx = row * bpr + col // 8
                bit = 7 - (col % 8)
                data[byte_idx] |= (1 << bit)
    y_off = bbox[1] - cap_top
    return w, rows, bpr, bytes(data), x_off, y_off, adv


def render_glyph_hires(font, cp: int, cap_h: int, cap_top: int, mono_adv: int, scale: float):
    """Render one codepoint to a 4-bit-per-pixel antialiased bitmap cropped to ink box, narrowed by `scale`.

    Rendered with fontmode = "L" (greyscale), narrowed, then quantised: alpha = round(lum / 255 * 15).
    Packed as two nibbles per byte: high nibble = left pixel, low nibble = right pixel.
    bpr = ceil(width / 2).  The advance is 3 x `mono_adv` (the logical advance of the mono size).
    Returns (width, rows, bpr, data_bytes, x_off, y_off, advance).
    """
    ch = chr(cp)
    bbox = font.getbbox(ch)
    adv = 3 * mono_adv
    if bbox is None or bbox[2] <= bbox[0] or bbox[3] <= bbox[1]:
        bpr = max(1, math.ceil(adv / 2))
        data = bytes(bpr * cap_h)
        return adv, cap_h, bpr, data, 0, 0, adv

    img, x_off = narrowed_glyph(font, ch, scale, bbox)
    pixels = img.load()
    w, rows = img.size
    # Pack two 4-bit values per byte: pixels at even columns in the high nibble,
    # odd columns in the low nibble.  bpr = ceil(w / 2).
    bpr = max(1, math.ceil(w / 2))
    data = bytearray(bpr * rows)
    for row in range(rows):
        for col in range(w):
            lum = pixels[col, row]
            alpha4 = round(lum / 255.0 * 15.0)
            byte_idx = row * bpr + col // 2
            if col % 2 == 0:
                data[byte_idx] = (data[byte_idx] & 0x0F) | (alpha4 << 4)
            else:
                data[byte_idx] = (data[byte_idx] & 0xF0) | alpha4
    y_off = bbox[1] - cap_top
    return w, rows, bpr, bytes(data), x_off, y_off, adv


# ---------------------------------------------------------------------------
# Common glyph descriptor emitter

def emit_font_block(lines, const_name, api_idx, cap_h, glyph_data, offsets,
                    data_array_name, glyph_struct_name, glyph_table_name,
                    glyph_count_name, height_name, bits_per_pixel_desc):
    """Emit the glyph data array, descriptor struct, table, count and height constant."""

    # Emit raw bitmap data.
    lines.append(f"// Raw bitmap data for all glyphs of font size {api_idx}.")
    lines.append(f"// Encoding: {bits_per_pixel_desc}")
    lines.append(f"// Order: ascending codepoint order (see {glyph_table_name}[]).")
    lines.append(f"static const std::uint8_t {data_array_name}[] = {{")
    for cp in CODEPOINTS:
        w, rows, bpr, data, _, _ = glyph_data[cp]
        hex_vals = ", ".join(f"0x{b:02x}" for b in data)
        disp_safe = {0x2f: "slash", 0x2a: "asterisk", 0x5c: "backslash"}
        ch_disp = disp_safe.get(cp, chr(cp) if 0x21 <= cp < 0x80 else "?")
        prefix = f"  /* U+{cp:04X} ({ch_disp}) {w}x{rows}px bpr={bpr} */"
        if hex_vals:
            lines.append(f"{prefix} {hex_vals},")
        else:
            lines.append(f"  /* U+{cp:04X} ({ch_disp}) {w}x{rows}px bpr={bpr} no-data */")
    lines.append("};")
    lines.append("")

    # Emit glyph descriptor struct and table.
    lines.append(f"// Glyph descriptors for font size {api_idx}.")
    lines.append(f"// Fields: codepoint, advance_px, glyph_width, glyph_height,")
    lines.append(f"//         bytes_per_row, data_offset_in_{data_array_name}[],")
    lines.append(f"//         x_off (ink box from pen x), y_off (ink box from cap top of 'H').")
    lines.append(f"struct {glyph_struct_name} {{")
    lines.append(f"  std::uint32_t cp;")
    lines.append(f"  std::uint16_t advance;")
    lines.append(f"  std::uint16_t width;")
    lines.append(f"  std::uint16_t height;")
    lines.append(f"  std::uint16_t bpr;")
    lines.append(f"  std::uint32_t offset;")
    lines.append(f"  std::int16_t  x_off;")
    lines.append(f"  std::int16_t  y_off;")
    lines.append(f"}};")
    lines.append(f"static const {glyph_struct_name} {glyph_table_name}[] = {{")
    for cp in CODEPOINTS:
        w, rows, bpr, _, x_off, y_off = glyph_data[cp]
        off = offsets[cp]
        adv = glyph_data[cp][0]  # advance stored at index 0 of our tuple? No: see below
        safe = {0x5c: "backslash", 0x2f: "slash", 0x2a: "asterisk", 0x3f: "question"}
        if cp in safe:
            ch_disp = safe[cp]
        elif 0x21 <= cp < 0x80:
            ch_disp = chr(cp)
        else:
            ch_disp = f"U+{cp:04X}"
        lines.append(f"  {{ 0x{cp:04x}u, {adv}u, {w}u, {rows}u, {bpr}u, {off}u, {x_off}, {y_off} }}, "
                     f"// {ch_disp}")
    lines.append("};")
    lines.append(f"static constexpr int {glyph_count_name} = {len(CODEPOINTS)};")
    lines.append(f"static constexpr int {height_name} = {cap_h};")
    lines.append("")


# ---------------------------------------------------------------------------
# Main

def main():
    # ------------------------------------------------------------------
    # Generate the mono header (oled_fonts_gen.h)
    # ------------------------------------------------------------------
    mono_lines = []
    mono_lines.append("#pragma once")
    mono_lines.append("")
    mono_lines.append("// Monochrome bitmap fonts for the SmartPanel OLED renderer.")
    mono_lines.append("// Generated by scripts/gen/smartpanel_oled_fonts.py - do not edit by hand.")
    mono_lines.append("//")
    mono_lines.append("// Source fonts: DejaVuSans.ttf (sizes 1, 2), DejaVuSans-Bold.ttf (size 3),")
    mono_lines.append("// narrowed to the 7.0.6 metrics.")
    mono_lines.append("// Three sizes matching PrintText / PrintFloat font_size parameter")
    mono_lines.append('// (SmartPanel manual ch. XII.5 "Print Text"):')
    mono_lines.append("//   kOledFont1 - size 1 - ~10 px cap-height")
    mono_lines.append("//   kOledFont2 - size 2 - ~14 px cap-height")
    mono_lines.append("//   kOledFont3 - size 3 - ~28 px cap-height")
    mono_lines.append("//")
    mono_lines.append("// Glyph set: ASCII 0x20-0x7E + Polish letters + degree sign (see script).")
    mono_lines.append("// Bitmap encoding: 1 bit per pixel, MSB = leftmost pixel of each byte group,")
    mono_lines.append("// white (lit) = 1, black (background) = 0, rows top-to-bottom.")
    mono_lines.append("//")
    mono_lines.append("// Included by oled_fonts.h; do not include directly.")
    mono_lines.append("")
    mono_lines.append("#include <cstdint>")
    mono_lines.append("")
    mono_lines.append("namespace smartpanel_oled")
    mono_lines.append("{")
    mono_lines.append("")

    mono_adv = {}  # (api_idx, cp) -> logical advance, reused by the hi-res sizes
    for (const_name, api_idx, target_h) in MONO_FONT_CONFIGS:
        font_path = SIZE_FONT[api_idx]
        pil_size = find_pil_size(font_path, target_h)
        font = ImageFont.truetype(font_path, size=pil_size)
        scale = x_scale(font, api_idx)
        hbbox = font.getbbox("H")
        cap_h = hbbox[3] - hbbox[1] if hbbox else target_h
        cap_top = hbbox[1] if hbbox else 0

        mono_lines.append(f"// Font size {api_idx} - cap-height ~{cap_h} px (PIL size {pil_size})")
        mono_lines.append(f"// API font_size parameter: {api_idx}  (1=small, 2=medium, 3=large)")
        mono_lines.append("")

        # Collect all glyph data: tuple (w, rows, bpr, data, x_off, y_off) + advance
        glyph_raw = {}
        for cp in CODEPOINTS:
            w, rows, bpr, data, x_off, y_off, adv = render_glyph_mono(font, cp, cap_h, cap_top, api_idx, scale)
            glyph_raw[cp] = (adv, w, rows, bpr, data, x_off, y_off)
            mono_adv[(api_idx, cp)] = adv

        # Build the flat data array and offset map.
        offsets = {}
        offset = 0
        glyph_for_emit = {}  # cp → (w, rows, bpr, data, x_off, y_off)
        for cp in CODEPOINTS:
            adv, w, rows, bpr, data, x_off, y_off = glyph_raw[cp]
            offsets[cp] = offset
            glyph_for_emit[cp] = (adv, w, rows, bpr, x_off, y_off)
            offset += len(data)

        # Emit raw data array manually (different tuple layout).
        mono_lines.append(f"// Raw bitmap data for all glyphs of font size {api_idx}.")
        mono_lines.append(f"// Order: ascending codepoint order (see kFont{api_idx}Glyphs[]).")
        mono_lines.append(f"static const std::uint8_t kFont{api_idx}Data[] = {{")
        for cp in CODEPOINTS:
            adv, w, rows, bpr, data, x_off, y_off = glyph_raw[cp]
            hex_vals = ", ".join(f"0x{b:02x}" for b in data)
            disp_safe = {0x2f: "slash", 0x2a: "asterisk", 0x5c: "backslash"}
            ch_disp = disp_safe.get(cp, chr(cp) if 0x21 <= cp < 0x80 else "?")
            prefix = f"  /* U+{cp:04X} ({ch_disp}) {w}x{rows}px bpr={bpr} */"
            if hex_vals:
                mono_lines.append(f"{prefix} {hex_vals},")
            else:
                mono_lines.append(f"  /* U+{cp:04X} ({ch_disp}) {w}x{rows}px bpr={bpr} no-data */")
        mono_lines.append("};")
        mono_lines.append("")

        # Glyph descriptor struct and table.
        mono_lines.append(f"// Glyph descriptors for font size {api_idx}.")
        mono_lines.append(f"// Fields: codepoint, advance_px, glyph_width, glyph_height,")
        mono_lines.append(f"//         bytes_per_row, data_offset_in_kFont{api_idx}Data[],")
        mono_lines.append(f"//         x_off (ink box from the pen x), y_off (ink box from the cap top of 'H').")
        mono_lines.append(f"struct Font{api_idx}GlyphDesc {{")
        mono_lines.append(f"  std::uint32_t cp;")
        mono_lines.append(f"  std::uint8_t  advance;")
        mono_lines.append(f"  std::uint8_t  width;")
        mono_lines.append(f"  std::uint8_t  height;")
        mono_lines.append(f"  std::uint8_t  bpr;")
        mono_lines.append(f"  std::uint32_t offset;")
        mono_lines.append(f"  std::int8_t   x_off;")
        mono_lines.append(f"  std::int8_t   y_off;")
        mono_lines.append(f"}};")
        mono_lines.append(f"static const Font{api_idx}GlyphDesc kFont{api_idx}Glyphs[] = {{")
        for cp in CODEPOINTS:
            adv, w, rows, bpr, x_off, y_off = glyph_for_emit[cp]
            off = offsets[cp]
            safe = {0x5c: "backslash", 0x2f: "slash", 0x2a: "asterisk", 0x3f: "question"}
            if cp in safe:
                ch_disp = safe[cp]
            elif 0x21 <= cp < 0x80:
                ch_disp = chr(cp)
            else:
                ch_disp = f"U+{cp:04X}"
            mono_lines.append(f"  {{ 0x{cp:04x}u, {adv}u, {w}u, {rows}u, {bpr}u, {off}u, {x_off}, {y_off} }}, "
                               f"// {ch_disp}")
        mono_lines.append("};")
        mono_lines.append(f"static constexpr int kFont{api_idx}GlyphCount = "
                          f"{len(CODEPOINTS)};")
        mono_lines.append(f"static constexpr int kFont{api_idx}Height = {cap_h};")
        mono_lines.append("")

    mono_lines.append("} // namespace smartpanel_oled")
    mono_lines.append("")

    with open(MONO_PATH, "w", encoding="utf-8") as f:
        f.write("\n".join(mono_lines))
    print(f"Generated {MONO_PATH}")

    # ------------------------------------------------------------------
    # Generate the hi-res header (oled_fonts_hires_gen.h)
    # ------------------------------------------------------------------
    hires_lines = []
    hires_lines.append("#pragma once")
    hires_lines.append("")
    hires_lines.append("// Antialiased 4-bit-per-pixel fonts for the SmartPanel hi-res OLED renderer.")
    hires_lines.append("// Generated by scripts/gen/smartpanel_oled_fonts.py - do not edit by hand.")
    hires_lines.append("//")
    hires_lines.append("// Source fonts: DejaVuSans.ttf (sizes 1, 2), DejaVuSans-Bold.ttf (size 3),")
    hires_lines.append("// narrowed to the 7.0.6 metrics.")
    hires_lines.append("// Three sizes at 3x the mono cap-heights (30/42/84 px) for the 384x192 buffer:")
    hires_lines.append("//   kHiResFont1 - size 1 - ~30 px cap-height (3x mono size 1)")
    hires_lines.append("//   kHiResFont2 - size 2 - ~42 px cap-height (3x mono size 2)")
    hires_lines.append("//   kHiResFont3 - size 3 - ~84 px cap-height (3x mono size 3)")
    hires_lines.append("//")
    hires_lines.append("// Bitmap encoding: 4 bits per pixel (alpha 0=transparent, 15=opaque),")
    hires_lines.append("// two pixels per byte: high nibble = left pixel, low nibble = right pixel.")
    hires_lines.append("// Rows top-to-bottom; bpr = ceil(width / 2).")
    hires_lines.append("//")
    hires_lines.append("// x_off and y_off are in hi-res pixels (= 3x the mono values).")
    hires_lines.append("// The advance in this table is 3x the logical advance so that:")
    hires_lines.append("//   hires_pen += glyph.advance  gives the next 3x-scaled pen position.")
    hires_lines.append("//")
    hires_lines.append("// The bitmaps are not here: they are entries of the asset image (D-47), handed to the")
    hires_lines.append("// library at start by set_hires_font_data().")
    hires_lines.append("//")
    hires_lines.append("// Included by oled_fonts_hires.h; do not include directly.")
    hires_lines.append("")
    hires_lines.append("#include <cstdint>")
    hires_lines.append("")
    hires_lines.append("namespace smartpanel_oled")
    hires_lines.append("{")
    hires_lines.append("")

    total_hires_bytes = 0
    for (const_name, api_idx, target_h) in HIRES_FONT_CONFIGS:
        font_path = SIZE_FONT[api_idx]
        pil_size = find_pil_size(font_path, target_h)
        font = ImageFont.truetype(font_path, size=pil_size)
        scale = x_scale(font, api_idx, 3)
        hbbox = font.getbbox("H")
        cap_h = hbbox[3] - hbbox[1] if hbbox else target_h
        cap_top = hbbox[1] if hbbox else 0

        hires_lines.append(f"// Hi-res font size {api_idx} - cap-height ~{cap_h} px (PIL size {pil_size})")
        hires_lines.append(f"// Corresponds to 3x API font_size {api_idx}.")
        hires_lines.append("")

        glyph_raw = {}
        for cp in CODEPOINTS:
            w, rows, bpr, data, x_off, y_off, adv = render_glyph_hires(font, cp, cap_h, cap_top,
                                                                       mono_adv[(api_idx, cp)], scale)
            glyph_raw[cp] = (adv, w, rows, bpr, data, x_off, y_off)

        offsets = {}
        offset = 0
        for cp in CODEPOINTS:
            offsets[cp] = offset
            offset += len(glyph_raw[cp][4])
        total_hires_bytes += offset

        # The bitmaps go to the asset image (scripts/build/build_assets.py packs assets/gen/ into bin/assets.bin,
        # flashed to the "assets" partition, D-47): the firmware keeps only the descriptors and the size the
        # blob must have, so a blob from another generator run is refused instead of drawn with wrong offsets.
        blob = b"".join(glyph_raw[cp][4] for cp in CODEPOINTS)
        os.makedirs(ASSET_DIR, exist_ok=True)
        with open(os.path.join(ASSET_DIR, f"hires_font{api_idx}.bin"), "wb") as f:
            f.write(blob)
        hires_lines.append(f"// Raw 4-bit-per-pixel bitmap data of hi-res font size {api_idx}: asset entry")
        hires_lines.append(f"// \"font/hires{api_idx}\" (assets/gen/hires_font{api_idx}.bin),")
        hires_lines.append("// ascending codepoint order.")
        hires_lines.append(f"static constexpr const char *kHiResFont{api_idx}Asset = \"font/hires{api_idx}\";")
        hires_lines.append(f"static constexpr std::uint32_t kHiResFont{api_idx}DataSize = {len(blob)}u;")
        hires_lines.append("")

        # Glyph descriptor struct and table.
        hires_lines.append(f"// Glyph descriptors for hi-res font size {api_idx}.")
        hires_lines.append(f"// advance is in hi-res pixels; x_off/y_off are in hi-res pixels.")
        hires_lines.append(f"struct HiResFont{api_idx}GlyphDesc {{")
        hires_lines.append(f"  std::uint32_t cp;")
        hires_lines.append(f"  std::uint16_t advance;  // hi-res pixels (= 3x logical advance)")
        hires_lines.append(f"  std::uint16_t width;    // glyph bitmap width in hi-res pixels")
        hires_lines.append(f"  std::uint16_t height;   // glyph bitmap height in hi-res pixels")
        hires_lines.append(f"  std::uint16_t bpr;      // bytes per row = ceil(width / 2)")
        hires_lines.append(f"  std::uint32_t offset;   // byte offset into the asset blob of this size")
        hires_lines.append(f"  std::int16_t  x_off;    // ink box offset from hi-res pen x")
        hires_lines.append(f"  std::int16_t  y_off;    // ink box offset from hi-res cap top")
        hires_lines.append(f"}};")
        hires_lines.append(f"static const HiResFont{api_idx}GlyphDesc kHiResFont{api_idx}Glyphs[] = {{")
        for cp in CODEPOINTS:
            adv, w, rows, bpr, data, x_off, y_off = glyph_raw[cp]
            off = offsets[cp]
            safe = {0x5c: "backslash", 0x2f: "slash", 0x2a: "asterisk", 0x3f: "question"}
            if cp in safe:
                ch_disp = safe[cp]
            elif 0x21 <= cp < 0x80:
                ch_disp = chr(cp)
            else:
                ch_disp = f"U+{cp:04X}"
            hires_lines.append(
                f"  {{ 0x{cp:04x}u, {adv}u, {w}u, {rows}u, {bpr}u, {off}u, {x_off}, {y_off} }}, "
                f"// {ch_disp}"
            )
        hires_lines.append("};")
        hires_lines.append(f"static constexpr int kHiResFont{api_idx}GlyphCount = {len(CODEPOINTS)};")
        hires_lines.append(f"static constexpr int kHiResFont{api_idx}Height = {cap_h};")
        hires_lines.append("")

    hires_lines.append("} // namespace smartpanel_oled")
    hires_lines.append("")

    with open(HIRES_PATH, "w", encoding="utf-8") as f:
        f.write("\n".join(hires_lines))
    print(f"Generated {HIRES_PATH}")
    print(f"  Hi-res total bitmap bytes (all 3 sizes): {total_hires_bytes:,}")
    print(f"  Hi-res font sizes: {[c[2] for c in HIRES_FONT_CONFIGS]} px cap-height targets")
    print(f"  Glyphs: {len(CODEPOINTS)} per font")


if __name__ == "__main__":
    main()
