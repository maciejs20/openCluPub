#!/usr/bin/env python3
# Tests of the serial sanitising of tools/tfbus-sniff/make_vectors.py (--sanitize): every serial of a SETLOCADDR frame
# is replaced everywhere, the made-up serials differ, every frame keeps its length and XOR.  Python 3 stdlib only.
#
#   python3 -m unittest tools/tfbus-sniff/test_make_vectors.py      (from the project root)

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_vectors  # noqa: E402


def frame(*body):
    """A TF-Bus frame of `body` with its XOR byte."""
    data = bytes(body)
    return data + bytes([make_vectors.xor_of(data)])


SN_A = bytes([0x48, 0x75, 0xAB, 0x13])
SN_B = bytes([0x1B, 0x5D, 0xC8, 0x20])


class SanitizeTest(unittest.TestCase):
    """One requirement per test."""

    def test_serials_replaced_everywhere(self):
        """Both SETLOCADDR serials and a reply quoting one of them are replaced; no real byte run remains."""
        stream = (frame(0xAA, 0xFF, 0x02, *SN_A, 0x09) + frame(0xAA, 0x00, 0x01)
                  + frame(0xAA, 0xFF, 0x02, *SN_B, 0x0A) + frame(0xAA, 0x00, 0x0A, 0x01, 0x0C, 0x05, 0x00, *SN_A, 0x01))
        out = make_vectors.sanitize(stream)
        self.assertEqual(len(out), len(stream))
        self.assertNotIn(SN_A, out)
        self.assertNotIn(SN_B, out)
        self.assertIn(bytes([0x01, 0x5A, 0x00]), out)
        self.assertIn(bytes([0x02, 0x5A, 0x00]), out)

    def test_xor_kept(self):
        """Every frame of the sanitised stream still ends with its XOR."""
        frames = [frame(0xAA, 0xFF, 0x02, *SN_A, 0x09), frame(0xAA, 0x00, 0x0A, 0x01, 0x0C, 0x05, 0x00, *SN_A, 0x01)]
        out = make_vectors.sanitize(b"".join(frames))
        pos = 0
        for f in frames:
            part = out[pos:pos + len(f)]
            self.assertEqual(part[-1], make_vectors.xor_of(part[:-1]))
            pos += len(f)

    def test_no_setlocaddr_unchanged(self):
        """A stream without SETLOCADDR frames is returned as it is."""
        stream = frame(0xAA, 0x0B, 0x04) + frame(0xAA, 0x00, 0x01)
        self.assertEqual(make_vectors.sanitize(stream), stream)

    def test_sanitize_needs_out(self):
        """--sanitize without --out is a usage error (exit 2)."""
        with self.assertRaises(SystemExit) as ctx:
            make_vectors.parse_args(["--sanitize"])
        self.assertEqual(ctx.exception.code, 2)


if __name__ == "__main__":
    unittest.main()
