# smartpanel_icons.py – optional manual tool: convert the original Grenton SmartPanel icons (monochrome .bmp files in
# a directory or zip, e.g. the SD-card image in docs/non-free/) to docs/non-free/generated/panel_icons_original.h.
# Nothing in the build uses it: the firmware uses the open icons from scripts/gen/open_panel_icons.py (Z-529).
# It also provides build_header(), the C++ header format shared with open_panel_icons.py.
# Usage: python3 scripts/gen/smartpanel_icons.py <source-dir-or-zip> [<output-header>]
# Exit codes: 0 written, 1 missing argument or an error.
"""
smartpanel_icons.py – convert a directory or zip of monochrome .bmp icon files to a C++ header.

Usage (by hand only, never from the build):
    python3 scripts/gen/smartpanel_icons.py <source-dir-or-zip> [<output-header>]
    default output: docs/non-free/generated/panel_icons_original.h

Output: a C++ header implementing smartpanel_oled::IconTable as a static flat-table look-up over all icons found in
    the source, written only when the content changes (write_if_changed from gen_common.py).

Encoding: 1 bit per pixel, MSB-first (bit 7 of byte 0 = pixel x=0), rows top-to-bottom.  BMP rows are bottom-up by
default; the script flips them.  BMP row stride is padded to 4 bytes; that padding is removed in the output.
Polarity: BMP bit 0 = lit pixel, the palette is ignored (as the module does).

Licence notice: the original icons are (c) Grenton and NOT open-source; the generated file stays in docs/non-free/
(docs/non-free/README.md).
"""

import os
import struct
import sys
import zipfile

_BUILD_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build")
_PROJECT_DIR = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


# ---------------------------------------------------------------------------
# BMP reading


def _read_bmp_1bpp(data: bytes) -> tuple[int, int, bytes]:
    """Parse a 1-bpp Windows BMP and return (width, height, pixels).

    pixels is packed 1-bpp, MSB-first, row-major, top-to-bottom,
    bytes_per_row = ceil(width / 8) (no BMP row padding).
    Output 1 = lit pixel = BMP bit 0, as the module draws it (palette ignored).
    """
    if len(data) < 54 or data[:2] != b"BM":
        raise ValueError("not a BMP file")

    data_offset = struct.unpack_from("<I", data, 10)[0]
    width = struct.unpack_from("<i", data, 18)[0]
    height = struct.unpack_from("<i", data, 22)[0]
    bpp = struct.unpack_from("<H", data, 28)[0]

    if bpp != 1:
        raise ValueError(f"expected 1-bpp BMP, got {bpp} bpp")
    if width <= 0 or width > 255 or abs(height) > 255:
        raise ValueError(f"icon dimensions out of range: {width}×{height}")

    # BMP row stride is padded to 4 bytes.
    bmp_bpr = ((width + 31) // 32) * 4  # bytes per row in BMP (padded)
    out_bpr = (width + 7) // 8          # bytes per row in output (no padding)

    top_down = height < 0
    rows = abs(height)
    pixel_data = data[data_offset:]

    # The SmartPanel module (firmware 7.0.6, BMP draw 0xA3FC) does not read the palette: it reverses the bits
    # of each byte and draws them as XBM with draw colour 0, so a pixel whose bit is 0 is lit and a bit 1 is
    # dark, whatever the palette says (build/spec-smartpanel-thermostat-page.md 1.4).

    out_rows = []
    for r in range(rows):
        # BMP rows are bottom-up unless height is negative.
        bmp_row = (rows - 1 - r) if not top_down else r
        row_start = bmp_row * bmp_bpr
        row_bytes = pixel_data[row_start: row_start + bmp_bpr]

        out_row = bytearray(out_bpr)
        for x in range(width):
            byte_idx = x // 8
            bit = 7 - (x % 8)
            src_byte = row_bytes[byte_idx]
            src_bit = (src_byte >> (7 - (x % 8))) & 1
            # Bit 0 = lit pixel (module rule above).
            if src_bit == 0:
                out_row[x // 8] |= 1 << (7 - (x % 8))
        out_rows.append(bytes(out_row))

    return width, abs(height), b"".join(out_rows)


# ---------------------------------------------------------------------------
# Source reading (directory or zip)


def _collect_icons(src: str) -> list[tuple[str, bytes]]:
    """Return a sorted list of (lower_name_no_ext, pixel_bytes, width, height).

    Actually returns (name, raw_bmp_bytes) – parsing is done by the caller.
    """
    entries: list[tuple[str, bytes]] = []
    if zipfile.is_zipfile(src):
        with zipfile.ZipFile(src) as zf:
            for info in zf.infolist():
                if info.filename.lower().endswith(".bmp"):
                    name = os.path.splitext(
                        os.path.basename(info.filename))[0].lower()
                    with zf.open(info) as f:
                        entries.append((name, f.read()))
    elif os.path.isdir(src):
        for fname in os.listdir(src):
            if fname.lower().endswith(".bmp"):
                name = os.path.splitext(fname)[0].lower()
                with open(os.path.join(src, fname), "rb") as f:
                    entries.append((name, f.read()))
    else:
        raise FileNotFoundError(f"source not found: {src!r}")
    entries.sort(key=lambda e: e[0])
    return entries


# ---------------------------------------------------------------------------
# Header generation

_HEADER_TMPL = """\
{preamble}
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "icon_table.h"

namespace smartpanel_oled
{{

{bitmaps}
// ---------------------------------------------------------------------------
// Icon table entries

struct _PanelIconEntry
{{
  const char         *name;
  const std::uint8_t *data;
  std::uint8_t        width;
  std::uint8_t        height;
  std::uint8_t        bpr;
}};

static const _PanelIconEntry kPanelIconEntries[{count}] = {{
{entries}
}};

// ---------------------------------------------------------------------------
// PanelIconTable – implements IconTable for the generated bitmaps.
// Binary-searches the sorted kPanelIconEntries array (O(log n)).
// Non-allocating; callable from any context.
class PanelIconTable final : public IconTable
{{
public:
  // Returns true when `name` is found and fills `out`.
  bool find(const char *name, IconBitmap &out) const override
  {{
    if (name == nullptr)
    {{
      return false;
    }}
    int lo = 0;
    int hi = {count} - 1;
    while (lo <= hi)
    {{
      const int mid = lo + (hi - lo) / 2;
      const int cmp = std::strcmp(name, kPanelIconEntries[mid].name);
      if (cmp == 0)
      {{
        out.data   = kPanelIconEntries[mid].data;
        out.width  = kPanelIconEntries[mid].width;
        out.height = kPanelIconEntries[mid].height;
        out.bpr    = kPanelIconEntries[mid].bpr;
        return true;
      }}
      if (cmp < 0) {{ hi = mid - 1; }}
      else         {{ lo = mid + 1; }}
    }}
    return false;
  }}
}};

}} // namespace smartpanel_oled
"""


def _bytes_literal_24(data: bytes) -> str:
    """Format bytes as a C array initialiser body, 24 per line."""
    lines = []
    for i in range(0, len(data), 24):
        chunk = data[i: i + 24]
        lines.append("  " + ", ".join(f"0x{b:02x}" for b in chunk))
    return ",\n".join(lines)


def build_header(icons: list[tuple[str, int, int, bytes]], preamble: str) -> str:
    """Return the C++ header text for `icons` = sorted (name, width, height, packed pixels).

    `preamble` is the comment block placed at the top (generator, source, licence).
    """
    bitmaps_parts = []
    entry_lines = []
    for name, w, h, pixels in icons:
        bpr = (w + 7) // 8
        # Sanitise variable name (replace non-alphanumeric with _).
        safe_var = "kPanelIcon_" + "".join(c if c.isalnum() else "_" for c in name)
        bitmaps_parts.append(
            f"// Icon '{name}': {w}×{h} px, {bpr} bpr, {len(pixels)} bytes\n"
            f"static const std::uint8_t {safe_var}[{len(pixels)}] = {{\n"
            f"{_bytes_literal_24(pixels)}\n"
            f"}};\n"
        )
        entry_lines.append(f'  {{ "{name}", {safe_var}, {w}, {h}, {bpr} }},')
    return _HEADER_TMPL.format(preamble=preamble, count=len(entry_lines), bitmaps="\n".join(bitmaps_parts),
                               entries="\n".join(entry_lines))


def write_header(out_path: str, header: str, count: int, total_bytes: int, tag: str) -> bool:
    """Write `header` to `out_path` when its content changed; print a summary. Returns True when written."""
    sys.path.insert(0, _BUILD_DIR)
    import project_config  # noqa: F401,PLC0415 (names the shared scripts)
    from gen_common import write_if_changed  # noqa: PLC0415

    changed = write_if_changed(out_path, header)
    state = "wrote" if changed else "unchanged"
    print(f"[{tag}] {state} {out_path} ({count} icons, {total_bytes / 1024:.1f} KB in Flash)")
    return changed


def generate(src: str, out_path: str) -> bool:
    """Parse the original .bmp icons from `src` and write the header to `out_path`.

    Returns True when the file was written (content changed); a .bmp that cannot be parsed is skipped with a message.
    """
    entries_raw = _collect_icons(src)
    if not entries_raw:
        raise ValueError(f"no .bmp files found in {src!r}")
    icons = []
    for name, raw in entries_raw:
        try:
            w, h, pixels = _read_bmp_1bpp(raw)
        except ValueError as exc:
            print(f"  [skip] {name}.bmp: {exc}", file=sys.stderr)
            continue
        icons.append((name, w, h, pixels))
    if not icons:
        raise ValueError("no icons could be parsed")
    preamble = ("// AUTO-GENERATED by scripts/gen/smartpanel_icons.py – do not edit by hand.\n"
                f"// Source: {os.path.basename(src)}; {len(icons)} icons; re-run the script to regenerate.\n"
                "//\n"
                "// LICENCE: original icons from the SmartPanel SD-card firmware image (Grenton), NOT open-source.\n"
                "// Kept only in docs/non-free/ (docs/non-free/README.md); the firmware uses the open icons.")
    return write_header(out_path, build_header(icons, preamble), len(icons), sum(len(i[3]) for i in icons),
                        "smartpanel_icons")


# ---------------------------------------------------------------------------
# Command-line entry point

if __name__ == "__main__":
    if len(sys.argv) < 2:
        print(f"Usage: {sys.argv[0]} <source-dir-or-zip> [<output-header>]", file=sys.stderr)
        sys.exit(1)
    out_arg = sys.argv[2] if len(sys.argv) > 2 else os.path.join(
        _PROJECT_DIR, "docs", "non-free", "generated", "panel_icons_original.h")
    generate(sys.argv[1], out_arg)
