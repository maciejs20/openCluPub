# smartpanel_skins.py – convert the skin PNG files in assets/skins/<name>/800x480.png into the JPEG blobs of the asset
# image (assets/gen/skin_<name>.jpg, JPEG quality 95, 4:4:4).
# Usage: python3 scripts/gen/smartpanel_skins.py [<skins-dir>] [<output-dir>]
# Exit codes: 0 written, 1 on an error (uncaught exception).
"""
smartpanel_skins.py – convert the skin PNG files in assets/skins/<name>/800x480.png into
assets/gen/skin_<name>.jpg.

Usage:
    python3 scripts/gen/smartpanel_skins.py [<skins-dir>] [<output-dir>]

Output: one JPEG per skin (quality 95, 4:4:4 chroma sub-sampling). scripts/build/build_assets.py packs them as
    entries "skin/<name>" into bin/assets.bin, which is flashed to the "assets" partition and read in place by
    the firmware (decision D-47, docs/grenton.md); the skin images are no longer compiled into the firmware.
    A file is written only when its bytes change. The blobs are committed; a plain build does not need this
    script (nor Pillow).

Dependencies: stdlib only + Pillow (PIL) for PNG→JPEG conversion.

Licence: the skin images are made by scripts/gen/skin_textures.py from CC0 1.0 photo textures (ambientCG), carbon
procedurally; source and licence per skin in assets/skins/<name>/ (LICENSE-CC0.txt, carbon ORIGIN.txt) and
assets/skins/README.md.
"""

import io
import os
import sys


# ---------------------------------------------------------------------------
# Image conversion

def _png_to_jpeg_bytes(png_path: str) -> bytes:
    """Convert `png_path` to JPEG (quality 95, 4:4:4) and return the bytes."""
    from PIL import Image  # noqa: PLC0415
    img = Image.open(png_path).convert("RGB")
    buf = io.BytesIO()
    # subsampling=0 → 4:4:4; quality=95.
    img.save(buf, format="JPEG", quality=95, subsampling=0)
    return buf.getvalue()


def _write_if_changed(path: str, data: bytes) -> bool:
    """Write `data` to `path` only when the bytes differ (no needless asset image change).

    Returns True when the file was written.
    """
    if os.path.isfile(path):
        with open(path, "rb") as f:
            if f.read() == data:
                return False
    with open(path, "wb") as f:
        f.write(data)
    return True


# ---------------------------------------------------------------------------
# Generation

def generate(skins_dir: str, out_dir: str) -> int:
    """Convert every skins_dir/<name>/800x480.png into out_dir/skin_<name>.jpg (name in lower case).

    Returns the number of skins; raises ValueError when no skin image is found.
    """
    os.makedirs(out_dir, exist_ok=True)
    count = 0
    total = 0
    for entry in sorted(os.listdir(skins_dir)) if os.path.isdir(skins_dir) else []:
        png = os.path.join(skins_dir, entry, "800x480.png")
        if not os.path.isfile(png):
            continue
        name = entry.lower()
        jpeg_bytes = _png_to_jpeg_bytes(png)
        path = os.path.join(out_dir, f"skin_{name}.jpg")
        state = "written" if _write_if_changed(path, jpeg_bytes) else "unchanged"
        print(f"  [smartpanel_skins] {name}: {len(jpeg_bytes) / 1024:.1f} KB ({state})")
        count += 1
        total += len(jpeg_bytes)
    if count == 0:
        raise ValueError(f"no 800x480.png found under {skins_dir!r}")
    print(f"[smartpanel_skins] {count} skins, {total / 1024:.0f} KB total in {out_dir}")
    return count


# ---------------------------------------------------------------------------
# Command-line entry point

if __name__ == "__main__":
    _base = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    _src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(_base, "assets", "skins")
    _out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(_base, "assets", "gen")
    generate(_src, _out)
