#!/usr/bin/env python3
# Generator of the TF-Bus capture vectors of the native link tests (test/native/tfbus/test_tfbus_link/
# capture_vectors.h): runs the capture decoder (tools/tfbus-sniff/decode.py --raw) on a capture file of docs/tf-bus/,
# keeps the frame records of a time window and writes them as C++ byte arrays with their record times (ms since the
# capture start), one array set per vector.
#
#   python3 -I tools/tfbus-sniff/make_vectors.py            (from the project root; rewrites the header)
#   python3 -I tools/tfbus-sniff/make_vectors.py --sanitize --out <file>
#                                                           the same vectors with the module serials replaced, for a
#                                                           fixture outside this project (espPlatform test/native/
#                                                           fixtures/tfbus_capture_vectors.h)
#
# Record lines of the decoder: `<t> [<wall>] start~<t> len <n> <flags> <hex…>`.  Records with line error flags or a
# byte count that differs from `len` stop the generator.  --sanitize: every serial a SETLOCADDR frame names
# (`AA FF 02 sn0..sn3 addr XOR`) is replaced everywhere in the vector's bytes by a made-up serial whose four bytes have
# the same XOR, so every frame keeps a valid XOR byte and its length (testing.md: no personal data in fixtures); the
# header then names no project path.  Exit codes: 0 written, 1 malformed record, 2 usage.  Python 3 stdlib only.

import argparse
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DECODER = os.path.join(ROOT, "tools", "tfbus-sniff", "decode.py")
OUT = os.path.join(ROOT, "test", "native", "tfbus", "test_tfbus_link", "capture_vectors.h")

# (C++ name, capture file, window start s, window end s, description); the window is start <= t < end.
VECTORS = (
    ("kV30", "docs/tf-bus/seria1/c000001.bin", 0.0, 1.0, "steady polling of 24 modules"),
    ("kV31", "docs/tf-bus/seria1/c000013.bin", 1137.0, 1143.0, "CLU restart: RESET, FORCEASK, SETLOCADDR, configuration"),
)

# A SETLOCADDR frame: broadcast, code 0x02, serial (LE32), address, XOR.
SETLOCADDR = re.compile(rb"\xAA\xFF\x02(.{4})(.)(.)", re.S)
# Neutral descriptions of the sanitised vectors (no project names or paths).
SANITIZED_DESC = {
    "kV30": "1 s of steady polling of a 24-module bus (capture of 2026-10-23)",
    "kV31": "6 s of a controller restart: RESET, FORCEASK, SETLOCADDR, configuration",
}

RECORD = re.compile(r"^\s*(\d+\.\d+)\s+(?:\S+\s+)?start~\d+\.\d+\s+len\s+(\d+)\s+(\S+)\s+((?:[0-9A-F]{2}\s*)+)$")


# Returns the (time ms, bytes) of every frame record of the file inside the window; stops on a malformed record.
def records(path, start, end):
    text = subprocess.run([sys.executable, "-I", DECODER, "--raw", os.path.join(ROOT, path)], check=True,
                          capture_output=True, text=True).stdout
    out = []
    for line in text.splitlines():
        m = RECORD.match(line)
        if not m:
            continue
        t = float(m.group(1))
        if not start <= t < end:
            continue
        data = bytes.fromhex(m.group(4))
        if m.group(3) != "-" or len(data) != int(m.group(2)):
            sys.exit("make_vectors: bad record at t=%s in %s" % (m.group(1), path))
        out.append((round(t * 1000), data))
    return out


# XOR of the bytes of `b`.
def xor_of(b):
    acc = 0
    for x in b:
        acc ^= x
    return acc


# Returns `flat` with every serial of a SETLOCADDR frame replaced by a made-up one of the same byte XOR: serial number
# k (in order of first appearance, from 1) becomes the LE bytes k, 0x5A, 0x00, x with x chosen to keep the XOR.
def sanitize(flat):
    serials = []
    for m in SETLOCADDR.finditer(flat):
        if m.group(1) not in serials:
            serials.append(m.group(1))
    out = flat
    for k, sn in enumerate(serials, 1):
        fake = bytes([k, 0x5A, 0x00, xor_of(sn) ^ k ^ 0x5A])
        if fake in serials:
            sys.exit("make_vectors: made-up serial %s equals a real one" % fake.hex())
        out = out.replace(sn, fake)
    return out


# Returns the C++ text of one vector: byte array, record table and counts; `sanitized` replaces the serials and names
# no project path.
def vector_text(name, path, start, end, desc, sanitized=False):
    recs = records(path, start, end)
    total = sum(len(d) for _, d in recs)
    flat = b"".join(d for _, d in recs)
    if sanitized:
        flat = sanitize(flat)
        head = ["// %s: %s; %d records, %d bytes." % (name, SANITIZED_DESC[name], len(recs), total)]
    else:
        head = ["// %s: %s, %s <= t < %s s: %d records, %d bytes." % (name, path, start, end, len(recs), total),
                "// %s." % desc]
    lines = head + ["inline constexpr uint8_t %sBytes[%d] = {" % (name, total)]
    for i in range(0, len(flat), 16):
        lines.append("    " + ", ".join("0x%02X" % b for b in flat[i:i + 16]) + ",")
    lines.append("};")
    lines.append("inline constexpr CaptureRecord %sRecords[%d] = {" % (name, len(recs)))
    offset = 0
    for t_ms, d in recs:
        lines.append("    {%d, %d, %d}," % (t_ms, offset, len(d)))
        offset += len(d)
    lines.append("};")
    return "\n".join(lines)


# Header comment of the project's own vectors.
OWN_COMMENT = [
    "// Generated by tools/tfbus-sniff/make_vectors.py from the house bus capture docs/tf-bus/ (do not edit; to",
    "// regenerate run `python3 -I tools/tfbus-sniff/make_vectors.py` from the project root).  Each vector: the",
    "// bytes of every frame record of a capture window in order, and per record its time (ms since the capture",
    "// start, from the decoder's first column), its offset in the byte array and its length.",
]
# Header comment of the sanitised vectors.
SANITIZED_COMMENT = [
    "// TF-Bus capture vectors with the module serials replaced by made-up ones of the same byte XOR (every frame keeps",
    "// its XOR and length); generated by the capture tools of the product the capture comes from (do not edit).  Each",
    "// vector: the bytes of every frame record (one UART chunk of a passive receiver) of a capture window in order,",
    "// and per record its time (ms since the capture start), its offset in the byte array and its length.",
]


# Parses the command line (see the file header); exits 2 on a usage error.
def parse_args(argv):
    p = argparse.ArgumentParser(description="TF-Bus capture vectors for native tests")
    p.add_argument("--sanitize", action="store_true", help="replace module serials, neutral header")
    p.add_argument("--out", help="output file (default: the project's capture_vectors.h)")
    args = p.parse_args(argv)
    if args.sanitize and not args.out:
        p.error("--sanitize needs --out")
    return args


# Writes the header.
def main(argv=None):
    args = parse_args(sys.argv[1:] if argv is None else argv)
    out = args.out or OUT
    parts = [
        "#pragma once",
        "",
    ] + (SANITIZED_COMMENT if args.sanitize else OWN_COMMENT) + [
        "",
        "#include <cstdint>",
        "",
        "namespace capture",
        "{",
        "",
        "// One frame record of the capture.",
        "struct CaptureRecord",
        "{",
        "  uint32_t t_ms;",
        "  uint16_t offset;",
        "  uint8_t len;",
        "};",
        "",
    ]
    for v in VECTORS:
        parts.append(vector_text(*v, sanitized=args.sanitize))
        parts.append("")
    parts.append("}  // namespace capture")
    text = "\n".join(parts) + "\n"
    if os.path.isfile(out):
        with open(out) as f:
            if f.read() == text:
                return
    with open(out + ".tmp", "w") as f:
        f.write(text)
    os.replace(out + ".tmp", out)


if __name__ == "__main__":
    main()
