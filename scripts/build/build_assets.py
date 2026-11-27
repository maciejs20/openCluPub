#!/usr/bin/env python3
# build_assets.py – builds the asset image assets.bin of a set in bin/ for the "assets" flash partition (D-47).
# Usage: python3 scripts/build/build_assets.py --help (argparse lists every option)
# Exit codes: 0 built, 1 a blob missing or the image over its limit, 2 usage error (argparse) or not exactly one
# env owning the partition table (run without --out).
"""
build_assets.py – pack the committed asset blobs of assets/gen/ into the asset image that the firmware reads in
place from the "assets" flash partition (lib/assets/asset_image, src/assets/).

Inputs (generated and committed; a build needs neither Pillow nor the fonts):
    assets/gen/hires_font{1,2,3}.bin – hi-res OLED font bitmaps (scripts/gen/smartpanel_oled_fonts.py)
                                       -> "font/hires{N}"
    assets/gen/skin_<name>.jpg       – skin JPEGs (scripts/gen/smartpanel_skins.py) -> "skin/<name>"

Layout (little endian, must match lib/assets/asset_image/src/asset_image.h):
    header 32 B:  u32 magic "PGAS", u16 version, u16 count, u32 header bytes, u32 image bytes,
                  u32 CRC32 of the entry table, 12 reserved zero bytes
    table:        count x 40 B: name[28] (NUL padded), u32 offset, u32 size, u32 CRC32 (zlib)
    data:         each entry at a 16-byte aligned offset

Usage:
    python3 scripts/build/build_assets.py [--out <file>] [--partitions platform/partitions/16mb_ota_assets.csv]
        default --out: bin/<variant>/<env>/<CHANGELOG version>/assets.bin of the one env whose own board.ini section
        sets board_build.partitions to the --partitions file (platform/scripts/build/bin_layout.py)
    python3 scripts/build/build_assets.py --out <file> --entry <name>=<path> [...]   (explicit entries, test fixtures)
copy_bins.py (PlatformIO post script) calls build() after every firmware build. A failure (missing blob, name
too long, image larger than the partition) raises AssetError and fails the build.
"""

import argparse
import os
import re
import struct
import sys
import zlib

# Image format facts, the same numbers as lib/assets/asset_image/src/asset_image.h (each comment names its constant;
# test/scripts/build_assets checks every pair).
MAGIC = 0x53414750           # asset_image::kMagic ("PGAS" as little-endian u32)
VERSION = 1                  # asset_image::kVersion
HEADER_BYTES = 32            # asset_image::kHeaderBytes
ENTRY_BYTES = 40             # asset_image::kEntryBytes
NAME_BYTES = 28              # asset_image::kNameBytes
MAX_ENTRIES = 32             # asset_image::kMaxEntries
DATA_ALIGN = 16              # asset_image::kDataAlign
PARTITION_LABEL = "assets"
# Option of a board.ini env section that names its partition table.
PARTITIONS_OPTION = "board_build.partitions"
HIRES_FONT_SIZES = (1, 2, 3)


class AssetError(Exception):
    """Asset image cannot be built (missing input, bad name, too large)."""


class EnvError(AssetError):
    """No single env owns the assets partition table, so a run without --out has no set to write to (exit 2)."""


def firmware_version(project_dir):
    """asset_image::kVersion parsed from lib/assets/asset_image/src/asset_image.h (the version the firmware expects)."""
    path = os.path.join(project_dir, "lib", "assets", "asset_image", "src", "asset_image.h")
    with open(path, encoding="utf-8") as f:
        m = re.search(r"kVersion\s*=\s*(\d+)\s*;", f.read())
    if m is None:
        raise AssetError("kVersion not found in %s" % path)
    return int(m.group(1))


def default_entries(project_dir):
    """Entries (name, path) from assets/gen: the three hi-res fonts (all required) and every skin JPEG."""
    gen = os.path.join(project_dir, "assets", "gen")
    entries = []
    for n in HIRES_FONT_SIZES:
        path = os.path.join(gen, "hires_font%d.bin" % n)
        if not os.path.isfile(path):
            raise AssetError("missing %s (run scripts/gen/smartpanel_oled_fonts.py)" % path)
        entries.append(("font/hires%d" % n, path))
    skins = sorted(f for f in os.listdir(gen) if f.startswith("skin_") and f.endswith(".jpg"))
    if not skins:
        raise AssetError("no assets/gen/skin_*.jpg (run scripts/gen/smartpanel_skins.py)")
    for f in skins:
        entries.append(("skin/" + f[len("skin_"):-len(".jpg")], os.path.join(gen, f)))
    return entries


def pack(entries):
    """Asset image bytes of `entries` [(name, path)]; raises AssetError on a bad name or count."""
    if not 0 < len(entries) <= MAX_ENTRIES:
        raise AssetError("entry count %d outside 1..%d" % (len(entries), MAX_ENTRIES))
    header_bytes = HEADER_BYTES + len(entries) * ENTRY_BYTES
    table = b""
    data = b""
    offset = header_bytes
    for name, path in entries:
        raw_name = name.encode("ascii")
        if not 0 < len(raw_name) < NAME_BYTES:
            raise AssetError("entry name %r must have 1..%d characters" % (name, NAME_BYTES - 1))
        with open(path, "rb") as f:
            blob = f.read()
        pad = (-offset) % DATA_ALIGN
        data += b"\0" * pad
        offset += pad
        table += struct.pack("<%dsIII" % NAME_BYTES, raw_name, offset, len(blob), zlib.crc32(blob))
        data += blob
        offset += len(blob)
    header = struct.pack("<IHHIII12x", MAGIC, VERSION, len(entries), header_bytes, offset, zlib.crc32(table))
    return header + table + data


def partition(csv_path, label):
    """(offset, size) of partition `label` in a partition CSV; None when it is not there."""
    with open(csv_path, encoding="utf-8") as f:
        for line in f:
            cols = [c.strip() for c in line.split("#", 1)[0].split(",")]
            if len(cols) >= 5 and cols[0] == label:
                return int(cols[3], 0), int(cols[4], 0)
    return None


def write_if_changed(path, data):
    """Writes `data` to `path` only when the bytes differ; True when written."""
    if os.path.isfile(path):
        with open(path, "rb") as f:
            if f.read() == data:
                return False
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, path)
    return True


def build(project_dir, out_path, csv_path):
    """Builds the image from assets/gen into `out_path`, checked against the "assets" partition of `csv_path` and
    the format version of the firmware (asset_image::kVersion).

    Returns (offset, image bytes, partition size); raises AssetError when the partition is missing or too small.
    """
    if firmware_version(project_dir) != VERSION:
        raise AssetError("VERSION %d differs from asset_image::kVersion %d" % (VERSION, firmware_version(project_dir)))
    part = partition(csv_path, PARTITION_LABEL)
    if part is None:
        raise AssetError("no %r partition in %s" % (PARTITION_LABEL, csv_path))
    image = pack(default_entries(project_dir))
    if len(image) > part[1]:
        raise AssetError("asset image %d B larger than the %r partition (%d B)" % (len(image), PARTITION_LABEL,
                                                                                  part[1]))
    state = "written" if write_if_changed(out_path, image) else "unchanged"
    print("[assets] %s: %d B of %d B partition at 0x%x (%s)" % (out_path, len(image), part[1], part[0], state))
    return part[0], len(image), part[1]


def default_env(root, partitions):
    """The env of project `root` whose own board.ini section (not one it extends) sets its partition table to the file
    `partitions` (compared by file name): the owner of the assets table.  Raises EnvError unless exactly one env
    does (the -ota and -test envs inherit the table, so they do not count)."""
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import project_config  # noqa: F401,PLC0415 (names the shared scripts)
    import board_features  # Imported here: the build path (copy_bins.py -> build()) does not need it.
    ini = board_features.Ini(root)
    name = os.path.basename(partitions)
    owners = [env for env in ini.envs() if ini.parser.has_option("env:" + env, PARTITIONS_OPTION)
              and os.path.basename(ini.get("env:" + env, PARTITIONS_OPTION)) == name]
    if len(owners) != 1:
        raise EnvError("%d envs set %s = %s in their board.ini (%s); exactly one must own the assets table"
                       % (len(owners), PARTITIONS_OPTION, name, ", ".join(owners) or "none"))
    return owners[0]


def _default_out(root, partitions):
    """assets.bin of the set of the env that owns the partition table `partitions` (default_env) at the firmware
    version of CHANGELOG.md: bin/<variant>/<env>/<version>/assets.bin (bin_layout)."""
    env = default_env(root, partitions)
    import bin_layout  # Imported here: the build path (copy_bins.py -> build()) does not need it.
    try:
        return os.path.join(bin_layout.version_dir(root, env, bin_layout.firmware_version(root)), "assets.bin")
    except bin_layout.LayoutError as exc:
        raise AssetError(str(exc)) from None


def main():
    """Command line: default entries checked against the partition table, or explicit --entry items."""
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", help="output file (default: assets.bin of the set of this version of the env that "
                    "owns the partition table)")
    ap.add_argument("--partitions",
                    default=os.path.join(root, "platform", "partitions", "16mb_ota_assets.csv"))
    ap.add_argument("--entry", action="append", default=[], help="name=path (explicit entries, no partition check)")
    args = ap.parse_args()
    try:
        if args.out is None:
            args.out = _default_out(root, args.partitions)
        if args.entry:
            image = pack([tuple(e.split("=", 1)) for e in args.entry])
            write_if_changed(args.out, image)
            print("[assets] %s: %d B" % (args.out, len(image)))
        else:
            build(root, args.out, args.partitions)
    except EnvError as exc:
        print("[assets] error: %s" % exc, file=sys.stderr)
        return 2
    except (AssetError, OSError, ValueError) as exc:
        print("[assets] error: %s" % exc, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
