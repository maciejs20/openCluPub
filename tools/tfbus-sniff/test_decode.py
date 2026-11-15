# Unit tests of tools/tfbus-sniff/decode.py (stdlib unittest): the file header and record walk of the capture format
# (the byte layout of the former firmware sniffer, removed in 0.16.0), the TF-Bus frame split and the decoding of
# requests,
# replies, status records, damaged frames and the special records (wall clock, lost frames, time gap); the frames of
# the house bus capture docs/tf-bus/ (record names and value readings, SmartPanel blocks and PANEL_31, a reply split
# across records, STATUS retries) and the --stats table; format 2 (firmware 0.5.21): header with the capture mode,
# Frame records of one part each, Transaction, Error, KeyStats and ErrorStats records, the summary and --stats.
# Run: python3 -m unittest tools/tfbus-sniff/test_decode.py
"""Tests of decode."""

import contextlib
import io
import os
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import decode  # noqa: E402


def header(seq=1, t_base=0, wall=0, baud=115200, parity=0, stop=1, gap=35):
    """The 40-byte file header as sniff_format.cpp encode_header writes it."""
    return (b"TFBSNIF1" + struct.pack("<HHIQQI", 1, 40, seq, t_base, wall, baud) + bytes([parity, stop, 8, gap]))


def header_v2(seq=1, t_base=0, wall=0, capture=1, version=2):
    """The 40-byte file header of format 2 or 3 (fixed 115200 8N1, byte 39 = capture mode)."""
    return (b"TFBSNIF1" + struct.pack("<HHIQQI", version, 40, seq, t_base, wall, 115200) + bytes([0, 1, 8, capture]))


def record(rtype, dt, payload=b"", flags=0):
    """One record: u8 type, u8 flags, u16 len, u32 dt, payload."""
    return struct.pack("<BBHI", rtype, flags, len(payload), dt) + payload


def frame(*body):
    """A TF-Bus frame: the bytes and their XOR."""
    x = 0
    for b in body:
        x ^= b
    return bytes(body) + bytes([x])


class HeaderTests(unittest.TestCase):
    """File header parsing."""

    def test_fields(self):
        """Every field of a known header comes back."""
        h = decode.parse_header(header(seq=7, t_base=5, wall=1761200000000000, baud=57600, parity=1, stop=2, gap=50))
        self.assertEqual(h, {"seq": 7, "t_base_us": 5, "wall_t0_us": 1761200000000000, "baud": 57600,
                             "parity": "even", "stop": 2, "data_bits": 8, "gap_tenths": 50})

    def test_rejects(self):
        """Another magic, version or a short file is refused."""
        with self.assertRaises(decode.FormatError):
            decode.parse_header(b"XFBSNIF1" + header()[8:])
        with self.assertRaises(decode.FormatError):
            decode.parse_header(header()[:39])
        bad = bytearray(header())
        bad[8] = 4
        with self.assertRaises(decode.FormatError):
            decode.parse_header(bytes(bad))


class RecordTests(unittest.TestCase):
    """Record walk and time chain."""

    def test_time_chain_and_cut_record(self):
        """dt adds up from t_base; a record cut at the end of the file ends the walk."""
        data = header(t_base=1000) + record(1, 10, b"\x01") + record(3, 0xFFFFFFFF) + record(1, 5, b"\x02\x03")
        data += record(1, 1, b"\x04\x05\x06")[:-1]
        got = list(decode.iter_records(data, decode.parse_header(data)))
        self.assertEqual(got, [(1, 0, 1010, b"\x01"), (3, 0, 1010 + 0xFFFFFFFF, b""),
                               (1, 0, 1015 + 0xFFFFFFFF, b"\x02\x03")])


class FrameTests(unittest.TestCase):
    """TF-Bus frame split and decoding."""

    def test_split_request_and_reply(self):
        """A STATUS request followed by its reply in one record, with stray bytes around them."""
        req = frame(0xAA, 0x05, 0x04)
        rep = frame(0xAA, 0x00, 0x06, 0x01, 0x00, 0x01, 0x01, 0x05)
        parts = decode.split_frames(b"\x13" + req + rep + b"\x55")
        self.assertEqual(parts, [(b"\x13", "unknown"), (req, "ok"), (rep, "ok"), (b"\x55", "unknown")])

    def test_known_frames(self):
        """Reset and SEEK broadcasts, ACK, NACK and a SETLOCADDR decode by their tables."""
        ctx = {}
        self.assertEqual(decode.decode_frame(bytes([0xAA, 0xFF, 0x07, 0x52]), ctx), "M->all RESET")
        self.assertEqual(decode.decode_frame(bytes([0xAA, 0x00, 0x01, 0xAB]), ctx), "S->M ACK")
        self.assertEqual(decode.decode_frame(bytes([0xAA, 0x00, 0x00, 0xAA]), ctx), "S->M NACK")
        setaddr = frame(0xAA, 0xFF, 0x02, 0x78, 0x56, 0x34, 0x12, 0x03)
        self.assertEqual(decode.frame_length(setaddr), (9, True))
        self.assertEqual(decode.decode_frame(setaddr, ctx), "M->all SETLOCADDR SN 305419896 addr 3")

    def test_seek_reply_and_version(self):
        """The reply is decoded from the request before it: SEEK identity, GET_VER version, GET_SN number."""
        ctx = {}
        decode.decode_frame(bytes([0xAA, 0xFF, 0x08, 0x5D]), ctx)
        seek = frame(0xAA, 0x00, 0x08, 0x01, 0x02, 0x03, 0x04, 0x19, 0x02, 0x01)
        self.assertEqual(decode.decode_frame(seek, ctx),
                         "S->M SEEK reply SN 67305985 hwType 25 fwType 2 fwApiVer 1")
        decode.decode_frame(frame(0xAA, 0x02, 0xF9), ctx)
        self.assertEqual(decode.decode_frame(frame(0xAA, 0x00, 0x04, 0x02, 0x00, 0x02), ctx), "S->M version 2.0.2")
        decode.decode_frame(frame(0xAA, 0x02, 0x05), ctx)
        self.assertEqual(decode.decode_frame(frame(0xAA, 0x00, 0x05, 0x01, 0x00, 0x00, 0x00), ctx), "S->M SN 1")

    def test_status_records(self):
        """A STATUS reply with a DI mask and a voltage record; records that do not fill the data stay hex."""
        ctx = {"request": 0x04}
        rep = frame(0xAA, 0x00, 0x0B, 0x02, 0x00, 0x01, 0x01, 0x05, 0x02, 0x02, 0x10, 0x60, 0x09)
        self.assertEqual(decode.decode_frame(rep, ctx),
                         "S->M status [DI(bits 1) 05; ANALOG_IN(bits 16) 60 09 (24.00 V)]")
        odd = frame(0xAA, 0x00, 0x04, 0x02, 0x00, 0x01)
        self.assertEqual(decode.decode_frame(odd, ctx), "S->M data 02 00 01")

    def test_record_request(self):
        """A 0xF0 request with a SET_INERTIA record; its length comes from byte 3."""
        req = frame(0xAA, 0x01, 0xF0, 0x08, 0x01, 0x04, 0x03, 0x00, 0x00, 0x02, 0x0A)
        self.assertEqual(decode.frame_length(req), (len(req), True))
        self.assertEqual(decode.decode_frame(req, {}), "M->1 REQ_2_0 [SET_INERTIA(bits 0) 00 02 0A]")

    def test_bad_xor_and_unknown_code(self):
        """A known frame with a wrong XOR is kept as bad-xor; an unknown code is found by its XOR; noise is unknown."""
        bad = bytes([0xAA, 0x00, 0x01, 0xAC])
        self.assertEqual(decode.split_frames(bad), [(bad, "bad-xor")])
        unknown = frame(0xAA, 0x03, 0x77, 0x01)
        self.assertEqual(decode.frame_length(unknown), (5, True))
        self.assertEqual(decode.decode_frame(unknown, {}), "M->3 code_77 01")
        self.assertEqual(decode.split_frames(bytes([0xAA, 0x01, 0x77, 0x00])), [(bytes([0xAA, 0x01, 0x77, 0x00]),
                                                                              "unknown")])
        self.assertEqual(decode.frame_length(bytes([0xAA, 0x00, 0x40, 0x00])), (0, False))

    def test_wrong_table_length_does_not_swallow_the_next_frame(self):
        """0x03 is 8 payload bytes in the table (SmartPanel) but 0 on an IO8: when the table length fails the XOR, the
        XOR-shortest length wins, also when the table length would still fit the record."""
        short = frame(0xAA, 0x01, 0x03)
        ack = bytes([0xAA, 0x00, 0x01, 0xAB])
        self.assertEqual(decode.split_frames(short + ack), [(short, "ok"), (ack, "ok")])
        damaged = bytes([0xAA, 0x01, 0x04, 0x00])
        data = short + ack + damaged
        self.assertEqual(len(data), 12)
        self.assertEqual(decode.split_frames(data), [(short, "ok"), (ack, "ok"), (damaged, "bad-xor")])

    def test_damaged_known_frame_keeps_its_length(self):
        """A known code with a wrong XOR and no shorter match stays one bad-xor frame of the table length."""
        bad = bytes([0xAA, 0x01, 0x04, 0x00])
        self.assertEqual(decode.frame_length(bad), (4, False))
        self.assertEqual(decode.split_frames(bad), [(bad, "bad-xor")])

    def test_dl_event_broadcast_is_a_module_frame(self):
        """AA FF F1 g_lo g_hi ev XOR is a module's broadcast, and it does not replace the request a reply belongs to."""
        ctx = {}
        decode.decode_frame(frame(0xAA, 0x02, 0x05), ctx)
        dl = frame(0xAA, 0xFF, 0xF1, 0x02, 0x01, 0x02)
        self.assertEqual(decode.frame_length(dl), (7, True))
        self.assertEqual(decode.decode_frame(dl, ctx), "S->all DL_EVENT group 258 event 2")
        self.assertEqual(decode.decode_frame(frame(0xAA, 0x00, 0x05, 0x01, 0x00, 0x00, 0x00), ctx), "S->M SN 1")
        self.assertEqual(decode.decode_request(bytes([0xAA, 0xFF, 0xF1, 0x01, 0x00])), "S->all DL_EVENT 01")

    def test_idle_end_flag_name(self):
        """The idle-end flag of the firmware (0x40) has its name."""
        self.assertEqual(decode.flag_text(0x41), "framing,idle-end")


class FileTests(unittest.TestCase):
    """Whole file output and the command line."""

    def test_decode_file_lines(self):
        """Header line, a decoded frame with wall clock and flags, the wall sync and lost records."""
        data = header(wall=1761200000000000)
        data += record(1, 1000, bytes([0xAA, 0xFF, 0x07, 0x52]), flags=0x02)
        data += record(2, 10, struct.pack("<Q", 1761200000002010))
        data += record(4, 0, struct.pack("<II", 3, 40))
        lines = decode.decode_file(data)
        self.assertTrue(lines[0].startswith("# file 000001: 115200 baud, 8 data bits, parity none, 1 stop, gap 3.5"))
        self.assertIn("2025-10-23T06:13:20.001000Z", lines[1])
        self.assertIn("parity", lines[1])
        self.assertIn("AA FF 07 52", lines[1])
        self.assertEqual(lines[2], "      M->all RESET  xor ok  AA FF 07 52")
        self.assertIn("# wall clock 2025-10-23T06:13:20.002010Z", lines[3])
        self.assertIn("# LOST 3 frames, 40 bytes", lines[4])
        self.assertEqual(len(decode.decode_file(data, raw=True)), 4)
        # 1000 us end less 4 + 4 characters of 86.8 us.
        self.assertIn("start~0.000306", lines[1])

    def test_main_reads_files(self):
        """The command line decodes a file and reports an unreadable one with exit code 1."""
        with tempfile.TemporaryDirectory() as tmp:
            good = os.path.join(tmp, "c000001.bin")
            with open(good, "wb") as f:
                f.write(header() + record(1, 5, bytes([0xAA, 0x00, 0x01, 0xAB])))
            bad = os.path.join(tmp, "x.bin")
            with open(bad, "wb") as f:
                f.write(b"nothing")
            out, err = io.StringIO(), io.StringIO()
            with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                self.assertEqual(decode.main([good]), 0)
                self.assertEqual(decode.main([good, bad]), 1)
            self.assertIn("S->M ACK  xor ok  AA 00 01 AB", out.getvalue())
            # An estimated start before capture time 0 is shown as 0.
            self.assertIn("start~0.000000", out.getvalue())
            self.assertIn("x.bin: not a TF-Bus sniffer file (magic)", err.getvalue())


class CaptureFrameTests(unittest.TestCase):
    """Frame layouts seen on the house bus (docs/tf-bus/README.md)."""

    def test_module_records_have_names_and_readings(self):
        """Roller position, LED channel, 1-Wire and supply records of status replies; LED and roller commands."""
        ctx = {"request": 0x04}
        roller = frame(0xAA, 0x00, 0x0B, 0x02, 0x01, 0x01, 0x02, 0x02, 0x16, 0x03, 0x00, 0x01, 0x32, 0x5A)
        self.assertEqual(decode.decode_frame(roller, ctx), "S->M status [DO(bits 2) 02; ROLLER_POSITION(bits 0) "
                         "01 32 5A (shutter 1: 50 %, slats 90 deg)]")
        led = frame(0xAA, 0x00, 0x06, 0x01, 0x04, 0x02, 0x08, 0x00, 0x80)
        self.assertEqual(decode.decode_frame(led, ctx), "S->M status [RGBW(bits 8) 00 80 (ch 0 = 128)]")
        onewire = frame(0xAA, 0x00, 0x07, 0x01, 0x0B, 0x03, 0x00, 0x00, 0xE9, 0x00)
        self.assertEqual(decode.decode_frame(onewire, ctx),
                         "S->M status [ONEWIRE_VALUE(bits 0) 00 E9 00 (sensor 0: 23.3 C)]")
        panel = frame(0xAA, 0x00, 0x0B, 0x02, 0x06, 0x01, 0x01, 0x00, 0x07, 0x02, 0x10, 0xEB, 0x00)
        self.assertEqual(decode.decode_frame(panel, ctx), "S->M status [BUTTON(bits 1) 00; TEMPERATURE(bits 16) "
                         "EB 00 (23.5 C)]")
        rgb = frame(0xAA, 0x15, 0xF0, 0x0F, 0x02, 0x06, 0x05, 0x00, 0x00, 0x64, 0x00, 0x00, 0x00, 0x05, 0x02, 0x10,
                    0x00, 0x80)
        self.assertEqual(decode.decode_frame(rgb, {}), "M->21 REQ_2_0 [SET_RAMP(bits 0) 00 64 00 00 00 (ch 0 time "
                         "100); SET_RGB(bits 16) 00 80 (ch 0 -> 128)]")
        pos = frame(0xAA, 0x03, 0xF0, 0x0E, 0x02, 0x16, 0x03, 0x00, 0x00, 0x01, 0x32, 0x16, 0x03, 0x00, 0x01, 0x01,
                    0x5A)
        self.assertEqual(decode.decode_frame(pos, {}), "M->3 REQ_2_0 [SET_ROLLER_POSITION(bits 0) 00 01 32 (shutter 1 "
                         "position 50 %); SET_ROLLER_POSITION(bits 0) 01 01 5A (shutter 1 slats 90 deg)]")
        aout = frame(0xAA, 0x11, 0xF0, 0x0A, 0x02, 0x06, 0x03, 0x00, 0x00, 0x0A, 0x00, 0x0D, 0x03, 0x00, 0x00, 0x90,
                     0x01)
        self.assertIn("SET_RAMP(bits 0) 00 0A 00 (ch 0 ramp 10); SET_VALUE(bits 0) 00 90 01 (ch 0 value 400)",
                      decode.decode_frame(aout, {}))
        self.assertEqual(decode.request_hint(0x16, b"\x02\x01\x01"), " (shutter 1 calibration up)")
        self.assertEqual(decode.status_hint(0x08, b"\x12\x00"), " (1.8 %)")
        self.assertEqual(decode.status_hint(0x02, bytes(12) + b"\x88\x09"),
                         " (0.00 0.00 0.00 0.00 0.00 0.00 24.40 V)")

    def test_smartpanel_blocks(self):
        """The 13-byte status blocks of a SmartPanel: keys and sensors, page event, object request, display."""
        ctx = {"request": 0x04}
        keys = frame(0xAA, 0x00, 0x0E, 0x10, 0x00, 0x10, 0x00, 0xE2, 0x00, 0x0F, 0x00, 0x00, 0x00, 0x00, 0xA0, 0x04)
        self.assertEqual(decode.decode_frame(keys, ctx), "S->M SP keys changed 0010 values 0010 temp 22.6 C light "
                         "1.5 % b8-9 0000 gestures 00 proximity 1184")
        page = frame(0xAA, 0x00, 0x0E, 0x02, 0x00, 0x03, 0, 0, 0, 0, 0, 0, 0, 0x20, 0, 0)
        self.assertEqual(decode.decode_frame(page, ctx), "S->M SP page shown page 2 prev 3")
        get = frame(0xAA, 0x00, 0x0E, 0x01, 0x00, 0x02, 0x01, 0x08, 0x00, 0x04, 0, 0, 0, 0x60, 0xFF, 0xFF)
        self.assertEqual(decode.decode_frame(get, ctx), "S->M SP object request get page 2 obj 1 feature 8 value 4")
        off = frame(0xAA, 0x00, 0x0E, 0x00, 0x00, 0x02, 0x01, 0x0C, 0x00, 0x02, 0, 0, 0, 0x80, 0xFF, 0xFF)
        self.assertEqual(decode.decode_frame(off, ctx), "S->M SP display off")
        odd = frame(0xAA, 0x00, 0x0E, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0)
        self.assertTrue(decode.decode_frame(odd, ctx).startswith("S->M SP block type 6"))

    def test_panel31(self):
        """PANEL_31 sub 0x13 answers an object request; another sub-command shows its name and bytes."""
        body = [0x13, 0x01, 0x00, 0x02, 0x01, 0x0E, 0x00, 0xE5, 0x00, 0x00, 0x00, 0x02] + [0] * 10
        req = frame(0xAA, 0x05, 0x31, *body)
        self.assertEqual(decode.frame_length(req), (26, True))
        self.assertEqual(decode.decode_frame(req, {}), "M->5 PANEL_31 ObjectReply(0x13) get page 2 obj 1 feature 14 "
                         "value 229, byte 11 = 2")
        page = frame(0xAA, 0x05, 0x31, 0x10, 0x02, *([0] * 20))
        self.assertTrue(decode.decode_frame(page, {}).startswith("M->5 PANEL_31 SetPageNr(0x10) 02 00"))

    def test_status_retry(self):
        """A STATUS repeated without a reply is a retry; after a reply the same STATUS is a new poll."""
        ctx = {}
        poll = frame(0xAA, 0x0C, 0x04)
        self.assertEqual(decode.decode_frame(poll, ctx), "M->12 STATUS")
        self.assertEqual(decode.decode_frame(poll, ctx), "M->12 STATUS (retry)")
        decode.decode_frame(bytes([0xAA, 0x00, 0x01, 0xAB]), ctx)
        self.assertEqual(decode.decode_frame(poll, ctx), "M->12 STATUS")

    def test_start_sequence_frames(self):
        """Frames of the CLU start and discovery on the house bus: SEEK reply with hwVer, SETLOCADDR hub reply, 1-Wire
        discovery reply, SmartPanel configuration (SETSENSITIVITY, SETKEYBOARDMODE, TESTKEYBOARD, PANEL_30, page
        fields)."""
        ctx = {}
        decode.decode_frame(bytes([0xAA, 0xFF, 0x08, 0x5D]), ctx)
        seek = frame(0xAA, 0x00, 0x09, 0x93, 0xF4, 0x17, 0x19, 0x1D, 0x02, 0x03, 0x01)
        self.assertEqual(decode.decode_frame(seek, ctx),
                         "S->M SEEK reply SN 421000339 hwType 29 fwType 2 fwApiVer 3 hwVer 1")
        decode.decode_frame(frame(0xAA, 0xFF, 0x02, 0x53, 0x5B, 0x7A, 0x1B, 0x11), ctx)
        hub = frame(0xAA, 0x00, 0x0A, 0x01, 0x0C, 0x05, 0x00, 0x53, 0x5B, 0x7A, 0x1B, 0x01)
        self.assertEqual(decode.decode_frame(hub, ctx), "S->M address taken [MODULE_HUB(bits 0) 53 5B 7A 1B 01]")
        decode.decode_frame(frame(0xAA, 0x11, 0x0A), ctx)
        rom = frame(0xAA, 0x00, 0x0B, 0x00, 0x03, 0x28, 0x2A, 0x7C, 0x31, 0xB2, 0x22, 0x07, 0xCC)
        self.assertEqual(decode.decode_frame(rom, ctx), "S->M 1-Wire sensor 0 type 3 ROM 28 2A 7C 31 B2 22 07 CC")
        none = frame(0xAA, 0x00, 0x0B, 0x01, 0x03, 0, 0, 0, 0, 0, 0, 0, 0)
        self.assertEqual(decode.decode_frame(none, ctx),
                         "S->M 1-Wire sensor 1 type 3 ROM 00 00 00 00 00 00 00 00 (none)")
        sens = frame(0xAA, 0x05, 0x16, 0x00, 0x32, 0x02, 0x00)
        self.assertEqual(decode.split_frames(sens + bytes([0xAA, 0x00, 0x01, 0xAB]))[0], (sens, "ok"))
        self.assertEqual(decode.decode_frame(sens, ctx), "M->5 SETSENSITIVITY temperature sensitivity 50 threshold 2")
        self.assertEqual(decode.decode_frame(frame(0xAA, 0x05, 0x17, 0x00, 0x80, 0x00), ctx),
                         "M->5 SETKEYBOARDMODE mask 8000 mode 0")
        self.assertEqual(decode.decode_frame(frame(0xAA, 0x05, 0x18, 0x00, 0x00, 0x02), ctx),
                         "M->5 TESTKEYBOARD mask 0000 led 2")
        icon = frame(0xAA, 0x05, 0x30, 0x00, 0x01, *([0] * 10 + [0x55, 0x50] + [0] * 8))
        self.assertEqual(decode.decode_frame(icon, ctx), "M->5 PANEL_30 button 0 IconB 'UP'@10")
        name = frame(0xAA, 0x05, 0x31, 0x12, 0x01, 0x01, 0x00, *(list(b"Rolety") + [0] * 12))
        self.assertEqual(decode.decode_frame(name, ctx), "M->5 PANEL_31 PageField(0x12) page 1 PageName obj 0 "
                         "'Rolety'@0")
        kind = frame(0xAA, 0x05, 0x31, 0x12, 0x01, 0x00, 0x00, 0x01, *([0] * 17))
        self.assertEqual(decode.decode_frame(kind, ctx), "M->5 PANEL_31 PageField(0x12) page 1 PageType obj 0 "
                         "01 00 00 00")
        self.assertEqual(decode.texts(b"\0\0", 0), "''")

    def test_partial_lengths(self):
        """A frame start is partial while shorter than its header length; noise and whole frames are not."""
        self.assertTrue(decode.is_partial(b"\xAA"))
        self.assertTrue(decode.is_partial(b"\xAA\x00"))
        self.assertTrue(decode.is_partial(b"\xAA\x00\x07\x01"))
        self.assertTrue(decode.is_partial(b"\xAA\x01\xF0"))
        self.assertTrue(decode.is_partial(b"\xAA\x01\xF0\x08\x01"))
        self.assertFalse(decode.is_partial(b"\xAA\x00\x40\x00"))
        self.assertFalse(decode.is_partial(b"\xAA\x01\x77\x00"))
        self.assertFalse(decode.is_partial(b"\x13\x00"))
        self.assertEqual(decode.needed_length(b"\xAA\x01\x04"), 4)


def split_capture():
    """A capture whose dimmer reply is cut in two records 1.5 ms apart (dt 1934 = pause + 5 characters of 86.8 us; as
    on the house bus), then a reply cut by a record that does not complete it, and a STATUS that times out and is
    repeated."""
    req = frame(0xAA, 0x0C, 0x04)
    rep = frame(0xAA, 0x00, 0x07, 0x01, 0x01, 0x02, 0x10, 0x00, 0x00)
    data = header() + record(1, 1000, req) + record(1, 2500, rep[:5]) + record(1, 1934, rep[5:])
    data += record(1, 5000, req) + record(1, 1000, rep[:3]) + record(1, 3000, b"\x55" * 7)
    data += record(1, 4000, req) + record(1, 21000, req)
    return data


class SplitTests(unittest.TestCase):
    """Frames cut across records and the statistics."""

    def test_reply_joined_across_records(self):
        """The two parts become one reply with the pause; an uncompleted start is reported in the next record."""
        lines = decode.decode_file(split_capture())
        self.assertIn("      -- frame start, continues in the next record  AA 00 07 01 01", lines)
        joined = [line for line in lines if "joined across records" in line]
        self.assertEqual(len(joined), 1)
        self.assertIn("S->M status [DO(bits 16) 00 00]  xor ok  (joined across records, pause ~1500 us)", joined[0])
        self.assertIn("      ?? partial frame not completed by the next record  AA 00 07", lines)
        self.assertIn("      ?? unknown  55 55 55 55 55 55 55", lines)
        self.assertEqual(sum(1 for line in lines if line.endswith("(retry)  xor ok  AA 0C 04 A2")), 2)

    def test_master_frame_cut_twice(self):
        """A STATUS the master sent in three pieces (seen after the discovery) is one frame with the summed pause:
        (9566 - 653) + (13566 - 9653) us between the pieces."""
        data = header() + record(1, 1000, b"\xAA\x07") + record(1, 9000, b"\x04") + record(1, 4000, b"\xA9")
        lines = decode.decode_file(data)
        self.assertEqual(sum(1 for line in lines if "-- frame start, continues" in line), 2)
        joined = [line for line in lines if "joined across records" in line]
        self.assertEqual(len(joined), 1)
        self.assertIn("M->7 STATUS  xor ok  (joined across records, pause ~12826 us)  AA 07 04 A9", joined[0])

    def test_stats_table(self):
        """--stats counts requests, replies, the missing replies, latency and the split reply of the address."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "c000001.bin")
            with open(path, "wb") as f:
                f.write(split_capture())
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                self.assertEqual(decode.main(["--stats", path]), 0)
        text = out.getvalue()
        self.assertIn("unknown bytes 2", text)
        row = [line for line in text.splitlines() if line.startswith("   12  ")][0]
        self.assertIn("STATUS 4 | data 1, no reply 3 |", row)
        self.assertIn("| 1 1500/1500/1500/1500", row)
        stats = decode.Stats()
        stats.add([{"bytes": bytes([0xAA, 0x00, 0x01, 0xAB]), "kind": "ok", "start": 0, "end": 1, "pause_us": None},
                   {"bytes": bytes([0xAA, 0x00, 0x01, 0xAC]), "kind": "bad-xor", "start": 1, "end": 2,
                    "pause_us": None},
                   {"bytes": frame(0xAA, 0xFF, 0xF1, 0x02, 0x00, 0x01), "kind": "ok", "start": 2, "end": 3,
                    "pause_us": None}], 1)
        self.assertIn("DL_EVENT 1, bad xor 1, reply without request 1", stats.lines()[0])
        ack = {"bytes": bytes([0xAA, 0x00, 0x01, 0xAB]), "kind": "ok", "start": 5, "end": 6, "pause_us": None}
        stats.add([{"bytes": bytes([0xAA, 0xFF, 0x07, 0x52]), "kind": "ok", "start": 3, "end": 4, "pause_us": None},
                   {"bytes": bytes([0xAA, 0xFF, 0x08, 0x5D]), "kind": "ok", "start": 4, "end": 5, "pause_us": None},
                   dict(ack, bytes=frame(0xAA, 0x00, 0x08, 1, 2, 3, 4, 0x1E, 2, 2)),
                   dict(ack, bytes=frame(0xAA, 0x00, 0x08, 5, 6, 7, 8, 0x1E, 2, 2)),
                   {"bytes": bytes([0xAA, 0xFF, 0x2A, 0x7F]), "kind": "ok", "start": 6, "end": 7, "pause_us": None},
                   {"bytes": bytes([0xAA, 0x05, 0x31]), "kind": "partial", "start": 7, "end": 8, "pause_us": None}], 2)
        row = [line for line in stats.lines() if line.startswith("  255  ")][0]
        self.assertIn("FORCEASK 1, RESET 1, SEEK 1 | SEEK reply 2, no reply 1 |", row)


def transaction_payload(key, example, req, rep, req_end, latency=0xFFFFFFFF, pause=0, replies=1, damaged=0, module=0):
    """A Transaction payload as sniff_format.cpp encode_transaction writes it."""
    return (struct.pack("<HBBBBBBQII", key, example, replies, damaged, module, len(req), len(rep), req_end, latency,
                        pause) + req + rep)


def error_payload(kind, detail, t_us, data=b"", req=b"", req_end=0):
    """An Error payload as sniff_format.cpp encode_error writes it (kind = index in decode.ERROR_KINDS)."""
    return struct.pack("<BBBBQQ", kind, detail, len(data), len(req), t_us, req_end) + data + req


def key_stats_payload(key_id, examples, seen, first, last, kind, code, module, reply, reply_len=0, reply_sub=0,
                      req_types=0, rep_types=0, req_sub=0):
    """A KeyStats payload as sniff_format.cpp encode_key_stats writes it."""
    key = bytes([kind, code, module, req_sub, reply, reply_len, reply_sub, 0]) + struct.pack("<QQ", req_types,
                                                                                            rep_types)
    return struct.pack("<HBBIQQ", key_id, examples, 0, seen, first, last) + key


def v2_capture():
    """A format 2 file: raw parts (STATUS, ACK, garbage, truncated, bad XOR), an example, two errors and the stats."""
    status = frame(0xAA, 0x0B, 0x04)
    ack = bytes([0xAA, 0x00, 0x01, 0xAB])
    data = header_v2(capture=0)
    data += record(1, 1000, status) + record(1, 380 + 347, ack)
    data += record(1, 3000, bytes([0xA0, 0xAB]), flags=0x80)
    data += record(1, 1000, bytes([0xAA, 0x00, 0x07]), flags=0x10 | 0x01)
    data += record(1, 1000, bytes([0xAA, 0x0B, 0x04, 0xA6]), flags=0x40)
    data += record(5, 0, transaction_payload(0, 0, status, ack, 1000, latency=380, module=0x1E))
    data += record(6, 0, error_payload(6, 0, 4380, bytes([0xA0, 0xAB]), status, 1000))
    data += record(6, 0, error_payload(8, 0x04, 26000, b"", frame(0xAA, 0x0E, 0x04), 6000))
    data += record(7, 100, key_stats_payload(0, 1, 2400, 1000, 900000, 0, 0x04, 0x1E, 4, rep_types=0x7))
    data += record(7, 0, key_stats_payload(1, 2, 5, 2000, 800000, 1, 0x08, 0, 3, reply_len=8))
    counts = [0] * len(decode.ERROR_KINDS)
    counts[6] = 1
    counts[8] = 3
    data += record(8, 0, struct.pack("<%dI" % (len(counts) + 3), *(counts + [2, 0, 2405])))
    data += record(4, 0, struct.pack("<II", 2, 60))
    return data


class FormatV2Tests(unittest.TestCase):
    """Format 2 of the firmware 0.5.21: parts, analysis records, summary and statistics."""

    def test_header(self):
        """Version 2 header: fixed line, capture mode, no gap."""
        h = decode.parse_header(header_v2(seq=3, capture=0))
        self.assertEqual(h["version"], 2)
        self.assertEqual(h["capture"], "raw")
        self.assertEqual(h["baud"], 115200)
        self.assertNotIn("gap_tenths", h)
        self.assertEqual(decode.parse_header(header_v2(capture=1))["capture"], "dedup")
        self.assertEqual(decode.parse_header(header_v2(capture=9))["capture"], "9")

    def test_records(self):
        """Every record type of format 2 decodes; the summary lists the catalogue and the error counts."""
        lines = decode.decode_file(v2_capture())
        text = "\n".join(lines)
        self.assertTrue(lines[0].startswith("# file 000001: format 2, 115200 baud 8N1, capture raw, t_base 0.000000"))
        self.assertIn("      M->11 STATUS  xor ok", text)
        self.assertIn("      S->M ACK  xor ok", text)
        self.assertIn("garbage  A0 AB", text)
        self.assertIn("      ?? garbage (no frame)", text)
        self.assertIn("framing,truncated AA 00 07", text)
        self.assertIn("      ?? truncated frame start", text)
        self.assertIn("      M->11 STATUS  xor BAD", text)
        self.assertIn("# example key 0 #0, request end 0.001000, reply after 380 us", text)
        self.assertIn("! ERROR garbage  module 11 unknown type  bytes A0 AB", text)
        self.assertIn("      after M->11 STATUS  AA 0B 04 A5 (ended 0.001000)", text)
        self.assertIn("! ERROR missing_reply  module 14 unknown type code STATUS", text)
        self.assertIn("# LOST 2 records, 60 bytes", text)
        context = {}
        decode.decode_file(v2_capture(), context=context)
        summary = decode.summary_lines(context)
        self.assertEqual(summary[0], "# catalogue: 2 keys")
        self.assertIn("2400 x  1 ex  0.001-0.900 s  addressed STATUS hw 0x1E -> records [00,01,02]", summary[1])
        self.assertIn("broadcast SEEK -> data L=8", summary[2])
        self.assertEqual(summary[3], "# errors: garbage 1, missing_reply 3; transactions 2405, keys 2, catalogue "
                                     "overflow 0")
        self.assertEqual(len(decode.decode_file(v2_capture(), raw=True)), 14)

    def test_texts(self):
        """Key, detail and transaction texts for the other kinds."""
        k = decode.parse_key_stats(key_stats_payload(4, 1, 1, 0, 0, 0, 0x31, 0, 3, reply_len=4, req_sub=0x13))
        self.assertEqual(decode.key_text(k), "addressed PANEL_31 sub ObjectReply -> data L=4")
        k = decode.parse_key_stats(key_stats_payload(5, 1, 1, 0, 0, 0, 0xF0, 0x1E, 1, req_types=1 << 9))
        self.assertEqual(decode.key_text(k), "addressed REQ_2_0 hw 0x1E records [09] -> ack")
        k = decode.parse_key_stats(key_stats_payload(6, 1, 1, 0, 0, 0, 0x04, 0, 5, reply_sub=3))
        self.assertEqual(decode.key_text(k), "addressed STATUS -> block type 3")
        self.assertIsNone(decode.parse_key_stats(b"\x00" * 47))
        self.assertIsNone(decode.parse_error_stats(b"\x00" * 10))
        self.assertIsNone(decode.parse_transaction(b"\x00" * 23))
        self.assertIsNone(decode.parse_error(b"\x00" * 19))
        self.assertEqual(decode.detail_text({"kind": "retry", "detail": 2}), " retry 2")
        self.assertEqual(decode.detail_text({"kind": "onewire_error", "detail": 1}), " sensor 1")
        self.assertEqual(decode.detail_text({"kind": "dali_power", "detail": 5}), " gears 5")
        self.assertEqual(decode.detail_text({"kind": "framing", "detail": 0}), "")
        self.assertEqual(decode.parse_error(error_payload(99, 0, 0))["kind"], "kind_99")
        lines = decode.transaction_lines(5000, transaction_payload(3, 1, frame(0xAA, 0x0B, 0x04), b"", 4000,
                                                                   damaged=1, replies=0))
        self.assertIn("damaged reply", lines[0])
        self.assertEqual(lines[2], "      (no reply)")
        lines = decode.transaction_lines(5000, transaction_payload(3, 1, frame(0xAA, 0x0D, 0xF0, 0x06, 0x01, 0x09, 0x01,
                                                                                0x01, 0x01), b"\xAA\x00\x01\xAB",
                                                                   4000, latency=400, pause=1800, replies=2))
        self.assertIn("pause inside 1800 us, 2 replies", lines[0])
        self.assertIn("SET_OUT_OFF", lines[1])
        self.assertEqual(decode.transaction_lines(1, b"")[0].strip(), "0.000001  # short transaction record")
        self.assertEqual(decode.error_lines(1, b"")[0].strip(), "0.000001  ! short error record")
        self.assertEqual(decode.frame_text_v2(0, b"\xAA\x00", {}), "?? short part")
        self.assertEqual(decode.other_lines_v2(7, 0, b"", {}), [])
        self.assertEqual(decode.summary_lines({}), [])

    def test_main_summary_and_stats(self):
        """The command line prints the summary after the records and, with --stats, the per address table too."""
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "c000001.bin")
            with open(path, "wb") as f:
                f.write(v2_capture())
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                self.assertEqual(decode.main([path]), 0)
            self.assertIn("# catalogue: 2 keys", out.getvalue())
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                self.assertEqual(decode.main(["--stats", path]), 0)
            text = out.getvalue()
            self.assertIn("bad xor 1, unknown bytes 2", text)
            row = [line for line in text.splitlines() if line.startswith("   11  ")][0]
            self.assertIn("STATUS 1 | ACK 1 | 380/380/380/380 |", row)
            self.assertIn("# errors: garbage 1", text)
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                self.assertEqual(decode.main(["--raw", path]), 0)
            self.assertNotIn("# catalogue", out.getvalue())


class FormatV3Tests(unittest.TestCase):
    """Format 3 of 0.5.21 (module view): module of every error, address sets, module table, error groups."""

    def test_records_and_summary(self):
        """Errors name their module, the fast reply is marked, the summary has the module table and the groups."""
        status12 = frame(0xAA, 0x0C, 0x04)
        ack = bytes([0xAA, 0x00, 0x01, 0xAB])
        data = header_v2(version=3)
        data += record(5, 0, transaction_payload(0, 0, status12, ack, 1000, latency=0, damaged=2, module=0x1A))
        for i, t in enumerate((21000, 42000, 63000)):
            payload = struct.pack("<BBBBBBBBQQ", 8, 4, 0, 4, 12, 0x1A, 4, 0, t, t - 20000) + status12
            data += record(6, 0, payload)
            payload = struct.pack("<BBBBBBBBQQ", 10, i + 1, 4, 4, 12, 0x1A, 4, 0, t + 1, t - 20000) + status12 * 2
            data += record(6, 0, payload)
        mask = bytearray(32)
        mask[1] = 0x10
        data += record(7, 100, key_stats_payload(0, 1, 9, 1000, 63000, 0, 0x04, 0x1A, 1) + bytes(mask))
        data += record(9, 0, struct.pack("<BBBBIIIIII", 12, 0x1A, 4, 1, 0x1312DE33, 100, 97, 3, 3, 0))
        data += record(9, 0, struct.pack("<BBBBIIIIII", 7, 0, 2, 0, 0, 50, 50, 0, 0, 0))
        context = {}
        lines = decode.decode_file(data, context=context)
        text = "\n".join(lines)
        self.assertTrue(lines[0].startswith("# file 000001: format 3"))
        self.assertIn("reply in the same UART chunk (below the receive time-out)", text)
        self.assertIn("! ERROR missing_reply  module 12 DIMMER_MOSFET_DIN code STATUS", text)
        self.assertIn("! ERROR retry  module 12 DIMMER_MOSFET_DIN retry 3", text)
        summary = "\n".join(decode.summary_lines(context))
        self.assertIn("addressed STATUS hw 0x1A -> ack  addr 12", summary)
        self.assertIn("#  12 DIMMER_MOSFET_DIN | 320003635 | 100 97 3 3 0", summary)
        self.assertIn("#  7 TOUCH_PANEL (inferred) | - | 50 50 0 0 0", summary)
        self.assertIn("#  retry | 12 DIMMER_MOSFET_DIN | retry 3 | 3 | 0.021-0.063", summary)
        self.assertIn("#  missing_reply | 12 DIMMER_MOSFET_DIN | code STATUS | 3 | 0.021-0.063", summary)

    def test_module_text_and_short_records(self):
        """Module texts for every source; short format 3 records are refused."""
        self.assertEqual(decode.module_text(0, 0x1A, 0), "")
        self.assertEqual(decode.module_text(5, 0x77, 0), "5 hw 0x77")
        self.assertEqual(decode.module_text(5, 0, 9), "5 unknown type")
        self.assertIsNone(decode.parse_error(b"\x00" * 23, 3))
        self.assertIsNone(decode.parse_module_stats(b"\x00" * 27))
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "d000001.bin")
            with open(path, "wb") as f:
                f.write(header_v2(version=3) + record(6, 0, struct.pack("<BBBBBBBBQQ", 6, 0, 1, 0, 3, 0, 0, 0, 5, 0)
                                                     + b"\x13"))
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                self.assertEqual(decode.main(["--stats", path]), 0)
            self.assertIn("#  garbage | 3 unknown type |", out.getvalue())


if __name__ == "__main__":
    unittest.main()
