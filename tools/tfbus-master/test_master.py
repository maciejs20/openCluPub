# Unit tests of tools/tfbus-master/master.py (stdlib unittest, no hardware): frame building and the expected replies
# against the lib/tfbus test vectors (V1, V3, V9, V10, V11, V13), the reply split, and the sequences restart,
# discovery, poll (with its retries) and replay against a fake adapter with a fake clock.
# Run: python3 -I -m unittest discover -s tools/tfbus-master -p 'test_*.py'
"""Tests of master."""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import master  # noqa: E402

SN_MINI = 537000145  # D1 F8 01 20 (capture)
SN_IO8 = 330003784   # 48 75 AB 13 (capture)


def hx(text):
    """Bytes of a hex text with spaces."""
    return bytes.fromhex(text)


class FakeClock:
    """Clock that only moves when slept."""

    def __init__(self):
        """Starts at 0 s."""
        self.t = 0.0

    def now(self):
        """Current fake time."""
        return self.t

    def sleep(self, s):
        """Advances the fake time."""
        self.t += s


class FakePort:
    """Adapter whose module answers each written frame through `responder(frame)` (bytes, possibly empty)."""

    def __init__(self, responder):
        """Port with a responder and an empty receive buffer."""
        self.responder = responder
        self.rx = bytearray()
        self.written = []

    def write(self, data):
        """Stores the frame and queues the module's answer."""
        self.written.append(bytes(data))
        self.rx += self.responder(bytes(data))

    @property
    def in_waiting(self):
        """Bytes waiting."""
        return len(self.rx)

    def read(self, n):
        """Takes n bytes."""
        out = bytes(self.rx[:n])
        del self.rx[:n]
        return out


def mini_module(drop_status=0, forceask_garbage=0):
    """Responder of a DIGITAL_INPUT_MINI_FM with the capture SN: SEEK reply, hub record on SETLOCADDR, GET_VER, ACK
    of STATUS; the first `drop_status` STATUS frames and `forceask_garbage` FORCEASK frames get no clean answer."""
    state = {"drop": drop_status, "garbage": forceask_garbage, "addr": None}

    def respond(frame):
        """The module's answer to one frame."""
        code = frame[2]
        if code == master.CODE_SEEK and state["addr"] is None:
            return master.expected_seek_reply(SN_MINI, "din_mini")
        if code == master.CODE_SETLOCADDR and frame[3:7] == master.sn_bytes(SN_MINI):
            state["addr"] = frame[7]
            return master.expected_setlocaddr_reply(SN_MINI, "din_mini")
        if code == master.CODE_FORCEASK:
            if state["garbage"]:
                state["garbage"] -= 1
                return hx("AA 00 01 FF 13")
            return master.ACK
        if frame[1] != state["addr"]:
            return b""
        if code == master.CODE_GET_VER:
            return master.expected_version("din_mini")
        if code == master.CODE_STATUS:
            if state["drop"]:
                state["drop"] -= 1
                return b""
            return master.ACK
        return b""

    return respond


class FrameTest(unittest.TestCase):
    """Frame building and expected replies against the test vectors."""

    def test_master_frames(self):
        """V1 STATUS to 11, V9 SETLOCADDR of the MINI to 23, RESET, SEEK and FORCEASK broadcasts."""
        self.assertEqual(master.master_frame(0x0B, master.CODE_STATUS), hx("AA 0B 04 A5"))
        self.assertEqual(master.setlocaddr(SN_MINI, 0x17), hx("AA FF 02 D1 F8 01 20 17 48"))
        self.assertEqual(master.master_frame(0xFF, master.CODE_RESET), hx("AA FF 07 52"))
        self.assertEqual(master.master_frame(0xFF, master.CODE_SEEK), hx("AA FF 08 5D"))
        self.assertEqual(master.master_frame(0xFF, master.CODE_FORCEASK), hx("AA FF 2A 7F"))

    def test_expected_replies(self):
        """V3 ACK/NACK, V10 hub record, V11 SEEK replies, V13 GET_VER replies."""
        self.assertEqual(master.ACK, hx("AA 00 01 AB"))
        self.assertEqual(master.NACK, hx("AA 00 00 AA"))
        self.assertEqual(master.expected_setlocaddr_reply(SN_MINI, "din_mini"),
                         hx("AA 00 0A 01 0C 05 00 D1 F8 01 20 01 A1"))
        self.assertEqual(master.expected_setlocaddr_reply(SN_IO8, "io_din8"), master.ACK)
        self.assertEqual(master.expected_seek_reply(SN_MINI, "din_mini"), hx("AA 00 08 D1 F8 01 20 37 02 01 9E"))
        self.assertEqual(master.expected_seek_reply(SN_IO8, "io_din8"), hx("AA 00 08 48 75 AB 13 1E 02 02 39"))
        self.assertEqual(master.expected_version("io_din8"), hx("AA 00 04 02 00 02 AE"))
        self.assertEqual(master.expected_version("din_mini"), hx("AA 00 05 01 01 0A 02 A7"))
        self.assertEqual(master.expected_version("smartpanel"), hx("AA 00 04 07 00 06 AF"))

    def test_split_replies(self):
        """Two frames, a bad XOR and junk between them."""
        parts = master.split_replies(hx("AA 00 01 AB 13 37 AA 00 00 AA AA 00 01 AC"))
        self.assertEqual(parts, [(hx("AA 00 01 AB"), True), (hx("13 37"), False), (hx("AA 00 00 AA"), True),
                                 (hx("AA 00 01 AC"), False)])
        self.assertEqual(master.split_replies(hx("AA 00 0A 01")), [(hx("AA 00 0A 01"), False)])
        self.assertEqual(master.split_replies(b""), [])


class SequenceTest(unittest.TestCase):
    """Sequences against the fake MINI."""

    def bus(self, responder):
        """A bus over a fake port and clock."""
        return master.Bus(FakePort(responder), FakeClock())

    def test_discovery(self):
        """RESET, 230 ms, SEEK: one reply, SETLOCADDR 1 with the hub record, an empty second SEEK, GET_VER right."""
        bus = self.bus(mini_module())
        report = master.Report()
        modules = master.discovery(bus, report, "din_mini")
        self.assertEqual(modules, [(SN_MINI, 1)])
        self.assertEqual(report.failures, [])
        self.assertEqual(report.counts["seek_sent"], 2)
        self.assertEqual(report.counts["get_ver_ok"], 1)
        self.assertEqual(bus.port.written[0], hx("AA FF 07 52"))
        self.assertEqual(bus.port.written[1], hx("AA FF 08 5D"))

    def test_discovery_wrong_type(self):
        """The MINI checked as an IO8: the SEEK reply does not match, nothing is addressed."""
        report = master.Report()
        self.assertEqual(master.discovery(self.bus(mini_module()), report, "io_din8"), [])
        self.assertTrue(any("does not match" in f for f in report.failures))
        self.assertTrue(any("no module answered" in f for f in report.failures))

    def test_restart(self):
        """RESET, silence, FORCEASK twice (the first collides), SETLOCADDR, then 5 STATUS polls all answered."""
        bus = self.bus(mini_module(forceask_garbage=1))
        report = master.Report()
        master.restart(bus, report, [(SN_MINI, 23)], "din_mini", 5)
        self.assertEqual(report.failures, [])
        self.assertEqual(report.counts["forceask_sent"], 2)
        self.assertEqual(report.counts["setlocaddr_ok"], 1)
        self.assertEqual(report.counts["status_ok"], 5)
        self.assertGreaterEqual(bus.clock.now(), master.RESET_SILENCE_S)

    def test_forceask_never_clean(self):
        """Three collided FORCEASK sends are a failure."""
        report = master.Report()
        self.assertFalse(master.forceask(self.bus(mini_module(forceask_garbage=5)), report))
        self.assertEqual(report.counts["forceask_sent"], 3)

    def test_poll_retry(self):
        """Two dropped STATUS replies: retried 21 and 33 ms later, then answered; the poll period is 131 ms."""
        bus = self.bus(mini_module(drop_status=2))
        master.restart(bus, master.Report(), [(SN_MINI, 1)], "din_mini", 0)
        report = master.Report()
        t0 = bus.clock.now()
        master.poll(bus, report, [1], 2)
        self.assertEqual(report.counts["status_retries"], 2)
        self.assertEqual(report.counts["status_ok"], 2)
        self.assertEqual(report.failures, [])
        self.assertAlmostEqual(bus.clock.now() - t0, 2 * master.POLL_PERIOD_S, delta=0.01)

    def test_poll_failure(self):
        """No reply at all: 3 retries, then one failure per poll."""
        bus = self.bus(lambda frame: b"")
        report = master.Report()
        master.poll(bus, report, [5], 1)
        self.assertEqual(report.counts["status_retries"], 3)
        self.assertEqual(report.counts["failures"], 1)

    def test_replay(self):
        """Decoder lines: the master frames of a record (a reply in the same record left out) are sent in order."""
        lines = [
            "# file 000001: 115200 baud, 8 data bits, parity none, 1 stop, gap 3.5 chars, t_base 0.000000 s",
            "      0.100000  start~0.099000  len   8  -        AA 0B 04 A5 AA 00 01 AB",
            "      STATUS to 11  xor ok  AA 0B 04 A5",
            "      0.231000  start~0.230000  len   4  -        AA FF 08 5D",
        ]
        frames = master.master_frames_of(lines)
        self.assertEqual(frames, [(0.1, hx("AA 0B 04 A5")), (0.231, hx("AA FF 08 5D"))])
        bus = self.bus(lambda frame: master.ACK if frame[1] == 0x0B else b"")
        report = master.Report()
        master.replay(bus, report, frames)
        self.assertEqual(bus.port.written, [hx("AA 0B 04 A5"), hx("AA FF 08 5D")])
        self.assertEqual(report.counts["replay_sent"], 2)
        self.assertEqual(report.counts["replay_reply_ok"], 1)

    def test_pairs_with_recorded_reply(self):
        """A reply in the same record and one in the next record within 20 ms belong to the request; one 25 ms later
        does not; a broadcast without a reply gets b""."""
        lines = [
            "      0.100000  start~0.099000  len   8  -        AA 05 04 AB AA 00 01 AB",
            "      0.200000  start~0.199000  len   4  -        AA 05 04 AB",
            "      0.215000  start~0.214000  len   4  -        AA 00 01 AB",
            "      0.300000  start~0.299000  len   4  -        AA 05 04 AB",
            "      0.325000  start~0.324000  len   4  -        AA 00 01 AB",
            "      0.400000  start~0.399000  len   4  -        AA FF 08 5D",
        ]
        pairs = master.master_pairs_of(lines)
        self.assertEqual(pairs, [(0.1, hx("AA 05 04 AB"), master.ACK), (0.2, hx("AA 05 04 AB"), master.ACK),
                                 (0.3, hx("AA 05 04 AB"), b""), (0.4, hx("AA FF 08 5D"), b"")])

    def test_sn_map(self):
        """SETLOCADDR and 0x03 of the old SN get the new SN and a new XOR (request and recorded reply); other frames and
        other SNs stay."""
        old, new = 250006139, SN_MINI
        setl = master.setlocaddr(old, 5)
        serial = master.master_frame(0x05, master.CODE_SERIAL, master.sn_bytes(old) + bytes(4))
        status = master.master_frame(0x05, master.CODE_STATUS)
        other = master.setlocaddr(SN_IO8, 6)
        reply = master.reply_frame(master.sn_bytes(old))
        pairs = master.map_sn([(1.0, setl, master.ACK), (2.0, serial, reply), (3.0, status, master.ACK),
                               (4.0, other, master.ACK)], master.parse_sn_map("250006139:%d" % new))
        self.assertEqual(pairs[0][1], master.setlocaddr(new, 5))
        self.assertEqual(pairs[1][1], master.master_frame(0x05, master.CODE_SERIAL, master.sn_bytes(new) + bytes(4)))
        self.assertEqual(pairs[1][2], master.reply_frame(master.sn_bytes(new)))
        self.assertEqual(pairs[2], (3.0, status, master.ACK))
        self.assertEqual(pairs[3], (4.0, other, master.ACK))
        self.assertIs(master.map_sn(pairs, None), pairs)
        self.assertEqual(master.parse_sn_map("1:2"), (1, 2))

    def test_select_window_and_addr(self):
        """Window start included, end excluded; --addr keeps the own address and broadcast."""
        pairs = [(1.0, hx("AA 05 04 AB"), b""), (1.5, hx("AA 06 04 A8"), b""), (2.0, hx("AA FF 08 5D"), b"")]
        self.assertEqual([p[0] for p in master.select_pairs(pairs, (1.0, 2.0))], [1.0, 1.5])
        self.assertEqual([p[0] for p in master.select_pairs(pairs, None, 5)], [1.0, 2.0])
        self.assertEqual(master.select_pairs(pairs), pairs)

    def block(self, data):
        """SmartPanel status block reply with 13 data bytes."""
        return master.reply_frame(bytes(data))

    def test_compare(self):
        """Equal replies, equal block A apart from sensors and bytes 8-9, each exclusion by name, and mismatches (wrong
        reply, missing reply, two replies)."""
        report = master.Report()
        st = master.master_frame(0x05, master.CODE_STATUS)
        a_rec = self.block([1, 0, 1, 0, 0xD2, 0, 0x10, 0, 5, 5, 0x01, 0x20, 0])
        a_got = self.block([1, 0, 1, 0, 0xCC, 0, 0x00, 0, 0, 0, 0x00, 0x00, 0])
        sensors = self.block([0, 0, 0, 0, 0xD2, 0, 0, 0, 0, 0, 0, 0, 0])
        c3 = self.block([1, 0, 2, 1, 0x20, 0, 0, 0, 0, 0, 0x60, 0xFF, 0xFF])
        master.compare_reply(report, st, master.ACK, [(master.ACK, True)])
        master.compare_reply(report, st, a_rec, [(a_got, True)])
        master.compare_reply(report, master.master_frame(0xFF, master.CODE_SEEK), hx("AA 00 01 AB"), [])
        master.compare_reply(report, master.master_frame(0x05, master.CODE_GET_VER), master.ACK, [])
        master.compare_reply(report, st, c3, [(master.ACK, True)])
        master.compare_reply(report, master.master_frame(0x05, 0x31, bytes([0x13]) + bytes(21)), master.ACK, [])
        master.compare_reply(report, st, sensors, [(master.ACK, True)])
        master.compare_reply(report, st, master.ACK, [])
        self.assertEqual(report.counts["compare_equal"], 2)
        self.assertEqual(report.counts["compare_excluded_get_ver_seek"], 2)
        self.assertEqual(report.counts["compare_excluded_thermostat"], 2)
        self.assertEqual(report.counts["compare_excluded_sensor_values"], 1)
        self.assertEqual(report.counts["failures"], 1)
        master.compare_reply(report, st, master.ACK, [(master.NACK, True)])
        master.compare_reply(report, st, master.ACK, [(master.ACK, True), (master.ACK, True)])
        master.compare_reply(report, st, a_rec, [(self.block([2, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]), True)])
        self.assertEqual(report.counts["failures"], 4)
        self.assertIn("want aa 00 01 ab got -", report.failures[0])

    def test_replay_compare(self):
        """replay with compare: the recorded reply of each pair is checked; a pair without one expects silence."""
        bus = self.bus(lambda frame: master.ACK if frame[2] == master.CODE_STATUS else b"")
        report = master.Report()
        st = master.master_frame(0x05, master.CODE_STATUS)
        ping = master.master_frame(0x05, master.CODE_PING)
        master.replay(bus, report, [(0.0, st, master.ACK), (0.1, ping, b""), (0.2, st, master.NACK)], compare=True)
        self.assertEqual(report.counts["compare_equal"], 2)
        self.assertEqual(report.counts["failures"], 1)

    def test_main_replay_options(self):
        """The replay options parse and reach the replay (fake port through a patched open_port)."""
        import tempfile
        lines = ["      0.100000  start~0.099000  len   8  -        AA 05 04 AB AA 00 01 AB",
                 "      5.000000  start~4.999000  len   8  -        AA 05 04 AB AA 00 01 AB"]
        with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False) as f:
            f.write("\n".join(lines) + "\n")
            path = f.name
        port = FakePort(lambda frame: master.ACK)
        saved = (master.open_port, master.RealClock)
        master.open_port = lambda name, baud: port
        master.RealClock = FakeClock
        try:
            rc = master.main(["--port", "x", "--type", "smartpanel", "replay", path, "--window", "0", "1",
                              "--addr", "5", "--sn-map", "1:2", "--compare"])
        finally:
            master.open_port, master.RealClock = saved
            os.unlink(path)
        self.assertEqual(rc, 0)
        self.assertEqual(port.written, [hx("AA 05 04 AB")])

    def test_report_lines(self):
        """Counters sorted, at most 20 failures listed."""
        report = master.Report()
        for i in range(22):
            report.fail("f%d" % i)
        lines = report.lines()
        self.assertEqual(lines[0], "failures: 22")
        self.assertEqual(lines[-1], "... 2 more failures")

    def test_parse_module(self):
        """SN:address."""
        self.assertEqual(master.parse_module("575056320:1"), (575056320, 1))


if __name__ == "__main__":
    unittest.main()
