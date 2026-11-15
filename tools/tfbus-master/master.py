#!/usr/bin/env python3
# PC master of the TF-Bus bench bus (docs/tfbus-spec.md §8.2, docs/testy.md 167): drives a USB-RS485 adapter like a
# CLU and checks the replies of the panel's tfbus image.  Bench bus only: never the house bus.
#
#   python3 tools/tfbus-master/master.py --port /dev/ttyUSB0 discovery --type din_mini
#   python3 tools/tfbus-master/master.py --port /dev/ttyUSB0 restart --module 575056320:1 --polls 100
#   python3 tools/tfbus-master/master.py --port /dev/ttyUSB0 poll --addr 1 --polls 100000
#   python3 tools/tfbus-master/master.py --port /dev/ttyUSB0 replay capture.txt
#   python3 tools/tfbus-master/master.py --port /dev/ttyUSB0 --type smartpanel replay capture.txt \
#       --window 1137.0 1149.0 --addr 5 --sn-map 250006139:575056320 --compare
#
# Sequences (the CLU timing of docs/tf-bus/README.md §4, §8):
#   - restart: RESET broadcast, 4.06 s silence, FORCEASK broadcast (repeated 20 ms later until one clean ACK, at most
#     3 sends), broadcast SETLOCADDR per given SN:address in address order, then STATUS polling;
#   - discovery: RESET, 230 ms, SEEK, 1016 ms collecting SEEK replies, SETLOCADDR per reply, SEEK again until a round
#     brings no reply (at most 3 rounds), GET_VER of every addressed module;
#   - poll: STATUS round robin, each address every 131 ms; a missing reply is retried 21 ms later, then every 33 ms,
#     at most 3 retries (CLU time-out 20 ms);
#   - replay: the master frames of a decoded capture (tools/tfbus-sniff/decode.py output) at their recorded times;
#     options: --window START END (capture seconds, START <= t < END), --addr N (only frames to N and broadcast),
#     --sn-map OLD:NEW (the SN in SETLOCADDR 0x02 / serial 0x03 requests and their recorded replies rewritten, XOR
#     recomputed: the bench panel has its own SN), --compare (each reply against the recorded one: the reply of the
#     recorded module is the `AA 00 ...` frame after the request in the same record or the first frame of the next
#     record within 20 ms; the exclusions of docs/tfbus-spec.md §8.1 are counted by name, see COMPARE_EXCLUSIONS).
# Every reply is split into frames and checked: the XOR, and the expected ACK, SEEK reply, GET_VER reply or 1-Wire hub
# record of the module type (the bytes of the lib/tfbus test vectors V3, V10, V11, V13).
#
# The PC cannot time sub-millisecond replies through USB (adapter latency 1-16 ms): the authoritative timing is the
# sniffer board on the same pair (decode.py --stats).  This tool reports counts and the failures it sees.
#
# Python 3 stdlib plus pyserial (imported only by open_port(), so the tests run without it).

import argparse
import re
import sys
import time

START = 0xAA
MASTER = 0x00
BROADCAST = 0xFF
ACK = bytes([0xAA, 0x00, 0x01, 0xAB])
NACK = bytes([0xAA, 0x00, 0x00, 0xAA])
MAX_FRAME = 32

CODE_PING = 0x01
CODE_SETLOCADDR = 0x02
CODE_SERIAL = 0x03
CODE_STATUS = 0x04
CODE_RESET = 0x07
CODE_SEEK = 0x08
CODE_FORCEASK = 0x2A
CODE_GET_VER = 0xF9

# CLU timing in seconds (docs/tf-bus/README.md §4, §8; F-109, F-110, F-116, F-117).
RESET_SILENCE_S = 4.06
FORCEASK_REPEAT_S = 0.020
FORCEASK_SENDS = 3
SETLOCADDR_GAP_S = 0.009
DISCOVERY_SEEK_DELAY_S = 0.230
SEEK_COLLECT_S = 1.016
SEEK_ROUNDS = 3
POLL_PERIOD_S = 0.131
REPLY_TIMEOUT_S = 0.020
RETRY_DELAYS_S = (0.021, 0.033, 0.033)

# Identities of the module types (lib/tfbus/tfbus_link tfbus_identity.h): SEEK bytes hwType, fwType, fwApiVer, GET_VER
# version and the optional hardware version.
IDENTITIES = {
    "smartpanel": {"hw": 0x03, "fw": 0x03, "api": 0x07, "ver": (7, 0, 6), "hw_ver": None, "hub": False},
    "io_din8": {"hw": 0x1E, "fw": 0x02, "api": 0x02, "ver": (2, 0, 2), "hw_ver": None, "hub": False},
    "din_mini": {"hw": 0x37, "fw": 0x02, "api": 0x01, "ver": (1, 1, 10), "hw_ver": 2, "hub": True},
}


def xor_of(data):
    """XOR of every byte of `data`."""
    x = 0
    for b in data:
        x ^= b
    return x


def master_frame(addr, code, payload=b""):
    """A master frame `AA addr code payload XOR`."""
    head = bytes([START, addr, code]) + bytes(payload)
    return head + bytes([xor_of(head)])


def reply_frame(data):
    """A module reply `AA 00 L data XOR` with L = len(data) + 1 (ACK: no data)."""
    head = bytes([START, MASTER, len(data) + 1]) + bytes(data)
    return head + bytes([xor_of(head)])


def sn_bytes(sn):
    """The serial number as 4 little-endian bytes."""
    return bytes([(sn >> (8 * i)) & 0xFF for i in range(4)])


def setlocaddr(sn, addr):
    """Broadcast SETLOCADDR `AA FF 02 SN LE32 addr XOR`."""
    return master_frame(BROADCAST, CODE_SETLOCADDR, sn_bytes(sn) + bytes([addr]))


def expected_seek_reply(sn, kind):
    """SEEK reply `AA 00 08 SN hwType fwType fwApiVer XOR` of the type (V11)."""
    i = IDENTITIES[kind]
    return reply_frame(sn_bytes(sn) + bytes([i["hw"], i["fw"], i["api"]]))


def expected_version(kind):
    """GET_VER reply `AA 00 04 maj min fix XOR`, with the hardware version `AA 00 05 … hwVer XOR` (V13)."""
    i = IDENTITIES[kind]
    data = bytes(i["ver"]) + (bytes([i["hw_ver"]]) if i["hw_ver"] is not None else b"")
    return reply_frame(data)


def expected_setlocaddr_reply(sn, kind):
    """ACK (V3), or the MODULE_HUB record `AA 00 0A 01 0C 05 00 SN 01 XOR` of a 1-Wire hub (V10)."""
    if IDENTITIES[kind]["hub"]:
        return reply_frame(bytes([0x01, 0x0C, 0x05, 0x00]) + sn_bytes(sn) + bytes([0x01]))
    return ACK


def split_replies(data):
    """Splits received bytes into (frame, ok) parts: a reply frame by its L byte (ok = XOR right) and junk bytes
    (ok = False, a collision or noise)."""
    parts, junk, i = [], bytearray(), 0
    while i < len(data):
        if data[i] == START and i + 2 < len(data) and data[i + 1] == MASTER:
            length = 4 if data[i + 2] <= 1 else data[i + 2] + 3
            if length <= MAX_FRAME and i + length <= len(data):
                if junk:
                    parts.append((bytes(junk), False))
                    junk = bytearray()
                frame = bytes(data[i:i + length])
                parts.append((frame, xor_of(frame[:-1]) == frame[-1]))
                i += length
                continue
        junk.append(data[i])
        i += 1
    if junk:
        parts.append((bytes(junk), False))
    return parts


class Report:
    """Counts of one run and the failures it saw (printed at the end)."""

    def __init__(self):
        """Empty report."""
        self.counts = {}
        self.failures = []

    def count(self, key, n=1):
        """Adds `n` to the counter `key`."""
        self.counts[key] = self.counts.get(key, 0) + n

    def fail(self, text):
        """Records one failure."""
        self.failures.append(text)
        self.count("failures")

    def lines(self):
        """The report as text lines: counters sorted by name, then the first 20 failures."""
        out = ["%s: %d" % (k, self.counts[k]) for k in sorted(self.counts)]
        out += ["FAIL " + f for f in self.failures[:20]]
        if len(self.failures) > 20:
            out.append("... %d more failures" % (len(self.failures) - 20))
        return out


class Bus:
    """The adapter with a clock: `port` has write(bytes), read(n) and in_waiting like pyserial; `clock` has now() and
    sleep(s).  Bytes the master sends are its own; the adapter may echo them, so an echo of the sent frame is dropped."""

    def __init__(self, port, clock):
        """Bus over `port` timed by `clock`."""
        self.port = port
        self.clock = clock

    def send(self, frame):
        """Writes one frame."""
        self.port.write(bytes(frame))

    def collect(self, seconds, sent=b""):
        """Bytes received within `seconds`, without a leading echo of `sent`."""
        end = self.clock.now() + seconds
        data = bytearray()
        while self.clock.now() < end:
            n = self.port.in_waiting
            if n:
                data += self.port.read(n)
            else:
                self.clock.sleep(0.001)
        if sent and data.startswith(sent):
            del data[:len(sent)]
        return bytes(data)

    def request(self, frame, timeout=REPLY_TIMEOUT_S):
        """Sends `frame` and returns the reply parts received within `timeout`."""
        self.send(frame)
        return split_replies(self.collect(timeout, frame))


def check_one(report, parts, want, what):
    """Counts a reply check: exactly one part, XOR right, equal to `want` (or any valid frame when want is None)."""
    if len(parts) == 1 and parts[0][1] and (want is None or parts[0][0] == want):
        report.count(what + "_ok")
        return True
    got = " | ".join(p.hex(" ").upper() for p, _ in parts) or "none"
    report.fail("%s: got %s, want %s" % (what, got, want.hex(" ").upper() if want else "a valid frame"))
    return False


def forceask(bus, report):
    """FORCEASK broadcast, repeated 20 ms later until one clean ACK (collisions are expected), at most 3 sends."""
    for _ in range(FORCEASK_SENDS):
        report.count("forceask_sent")
        parts = bus.request(master_frame(BROADCAST, CODE_FORCEASK), FORCEASK_REPEAT_S)
        if any(ok and p == ACK for p, ok in parts):
            report.count("forceask_ack")
            return True
    report.fail("FORCEASK: no clean ACK after %d sends" % FORCEASK_SENDS)
    return False


def poll(bus, report, addrs, polls):
    """STATUS round robin: each address every 131 ms; a missing or bad reply retried 21 ms later, then every 33 ms, at
    most 3 retries.  `polls` STATUS cycles of one address each."""
    step = POLL_PERIOD_S / max(1, len(addrs))
    for n in range(polls):
        addr = addrs[n % len(addrs)]
        start = bus.clock.now()
        frame = master_frame(addr, CODE_STATUS)
        parts = bus.request(frame)
        report.count("status_sent")
        tries = 0
        while not (len(parts) == 1 and parts[0][1]) and tries < len(RETRY_DELAYS_S):
            bus.clock.sleep(max(0.0, RETRY_DELAYS_S[tries] - REPLY_TIMEOUT_S))
            tries += 1
            report.count("status_retries")
            parts = bus.request(frame)
        if len(parts) == 1 and parts[0][1]:
            report.count("status_ok")
        else:
            report.fail("STATUS to %d: no valid reply after %d retries" % (addr, tries))
        rest = step - (bus.clock.now() - start)
        if rest > 0:
            bus.clock.sleep(rest)


def restart(bus, report, modules, kind, polls):
    """CLU restart: RESET, 4.06 s, FORCEASK, SETLOCADDR per (sn, addr) in address order, then STATUS polling."""
    bus.send(master_frame(BROADCAST, CODE_RESET))
    report.count("reset_sent")
    stray = split_replies(bus.collect(RESET_SILENCE_S, master_frame(BROADCAST, CODE_RESET)))
    if stray:
        report.fail("RESET: %d frames in the silence" % len(stray))
    forceask(bus, report)
    for sn, addr in sorted(modules, key=lambda m: m[1]):
        parts = bus.request(setlocaddr(sn, addr))
        check_one(report, parts, expected_setlocaddr_reply(sn, kind), "setlocaddr")
        bus.clock.sleep(SETLOCADDR_GAP_S)
    poll(bus, report, [a for _, a in sorted(modules, key=lambda m: m[1])], polls)


def seek_round(bus, report, kind):
    """One SEEK broadcast and its 1016 ms collection; returns the serial numbers of the valid SEEK replies."""
    frame = master_frame(BROADCAST, CODE_SEEK)
    bus.send(frame)
    report.count("seek_sent")
    found = []
    for part, ok in split_replies(bus.collect(SEEK_COLLECT_S, frame)):
        if not ok or len(part) != 11:
            report.count("seek_garbled")
            continue
        sn = int.from_bytes(part[3:7], "little")
        if part == expected_seek_reply(sn, kind):
            report.count("seek_reply_ok")
            found.append(sn)
        else:
            report.fail("SEEK reply %s does not match type %s" % (part.hex(" ").upper(), kind))
    return found


def discovery(bus, report, kind, first_addr=1):
    """OM discovery: RESET, 230 ms, SEEK rounds with SETLOCADDR per reply until a round is empty (at most 3), then
    GET_VER of every addressed module.  Returns the list of (sn, addr)."""
    bus.send(master_frame(BROADCAST, CODE_RESET))
    report.count("reset_sent")
    bus.clock.sleep(DISCOVERY_SEEK_DELAY_S)
    modules, addr = [], first_addr
    for _ in range(SEEK_ROUNDS):
        found = [sn for sn in seek_round(bus, report, kind) if sn not in [m[0] for m in modules]]
        if not found:
            break
        for sn in sorted(found):
            check_one(report, bus.request(setlocaddr(sn, addr)), expected_setlocaddr_reply(sn, kind), "setlocaddr")
            modules.append((sn, addr))
            addr += 1
    for _, a in modules:
        check_one(report, bus.request(master_frame(a, CODE_GET_VER)), expected_version(kind), "get_ver")
    if not modules:
        report.fail("discovery: no module answered SEEK")
    return modules


# One record line of decode.py: `<t> [<wall>] start~<t> len <n> <flags or -> <hex…>` (as make_vectors.py reads it).
RECORD_RE = re.compile(r"^\s*(\d+\.\d+)\s+(?:\S+\s+)?start~\d+\.\d+\s+len\s+(\d+)\s+(\S+)\s+((?:[0-9A-F]{2}\s*)+)$")


# A recorded reply belongs to the request when it starts within this time after the request's record (the CLU waits
# 20 ms, spec L13).
RECORDED_REPLY_WINDOW_S = 0.020


def load_decoder():
    """tools/tfbus-sniff/decode.py, loaded from the sibling directory."""
    import importlib.util
    import os
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tfbus-sniff", "decode.py")
    spec = importlib.util.spec_from_file_location("tfbus_decode", path)
    decode = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(decode)
    return decode


def records_of(lines):
    """(t, [valid frames]) of every record line of the decoder, split by frame length and XOR."""
    decode = load_decoder()
    out = []
    for line in lines:
        m = RECORD_RE.match(line)
        if not m:
            continue
        data = bytes.fromhex(m.group(4))
        out.append((float(m.group(1)), [part for part, kind in decode.split_frames(data) if kind == "ok"]))
    return out


def master_pairs_of(lines):
    """(t, frame, recorded reply or b"") of every master frame (address byte not 0): the reply is the module frame
    right after it in the same record, else the first frame of the next record when that is a module frame within
    RECORDED_REPLY_WINDOW_S."""
    recs = records_of(lines)
    out = []
    for i, (t, frames) in enumerate(recs):
        for j, part in enumerate(frames):
            if len(part) < 4 or part[1] == MASTER:
                continue
            reply = b""
            if j + 1 < len(frames) and frames[j + 1][1] == MASTER:
                reply = frames[j + 1]
            elif j + 1 == len(frames) and i + 1 < len(recs) and recs[i + 1][1] and \
                    recs[i + 1][0] - t <= RECORDED_REPLY_WINDOW_S and recs[i + 1][1][0][1] == MASTER:
                reply = recs[i + 1][1][0]
            out.append((t, part, reply))
    return out


def master_frames_of(lines):
    """(t, frame) of every master frame (address byte not 0) of the decoder's record lines."""
    return [(t, frame) for t, frame, _ in master_pairs_of(lines)]


def parse_sn_map(text):
    """`OLD:NEW` (decimal SNs) as (old, new)."""
    old, new = text.split(":")
    return int(old), int(new)


def with_sn(frame, old, new):
    """`frame` with every little-endian copy of SN `old` after the code byte replaced by `new` and the XOR
    recomputed; unchanged when it holds none."""
    old_b, new_b = sn_bytes(old), sn_bytes(new)
    body = bytearray(frame[:-1])
    i, hit = 3, False
    while i + 4 <= len(body):
        if bytes(body[i:i + 4]) == old_b:
            body[i:i + 4] = new_b
            hit = True
            i += 4
        else:
            i += 1
    return bytes(body) + bytes([xor_of(body)]) if hit else frame


def map_sn(pairs, sn_map):
    """The pairs with the SN of SETLOCADDR 0x02 and serial 0x03 requests and of their recorded replies rewritten
    (`sn_map` (old, new) or None)."""
    if sn_map is None:
        return pairs
    old, new = sn_map
    out = []
    for t, frame, reply in pairs:
        if frame[2] in (CODE_SETLOCADDR, CODE_SERIAL):
            frame, reply = with_sn(frame, old, new), (with_sn(reply, old, new) if reply else reply)
        out.append((t, frame, reply))
    return out


def select_pairs(pairs, window=None, addr=None):
    """The pairs inside `window` (start, end; start <= t < end) and, with `addr`, only those to `addr` or broadcast."""
    out = []
    for t, frame, reply in pairs:
        if window is not None and not window[0] <= t < window[1]:
            continue
        if addr is not None and frame[1] not in (addr, BROADCAST):
            continue
        out.append((t, frame, reply))
    return out


def status_block(frame):
    """Type (bits 7..5 of byte 10) of a SmartPanel status block reply `AA 00 0E <13 B> XOR`, None for another frame."""
    return frame[13] >> 5 if len(frame) == 17 and frame[2] == 0x0E else None


def block_a_sensors_only(frame):
    """True for a block A whose only content is sensor data (no button change, no gesture bit): the sensor values
    are operator values on the bench (A-116)."""
    return status_block(frame) == 0 and frame[3] == 0 and frame[4] == 0 and frame[13] & 0x1E == 0


def block_a_equal(want, got):
    """Two block A replies equal in the compared bytes: the button changes and values [0..3] and the gesture bits of
    [10] without the proximity bit; the sensor values [4..7] and [11..12] (A-116) and the unused [8..9] left out."""
    return want[3:7] == got[3:7] and (want[13] & 0xFE) == (got[13] & 0xFE)


# The §8.1 exclusions of the SmartPanel replay (docs/tfbus-spec.md §8.1, the native replay of
# test_tfbus_smartpanel_replay), by name: (name, test(request, recorded reply, reply)).
COMPARE_EXCLUSIONS = (
    # GET_VER and SEEK replies: the house panels run 6.1.8 with fwApiVer 6, the tfbus image reports 7.0.6 / 7 (Q12).
    ("get_ver_seek", lambda req, want, got: req[2] in (CODE_GET_VER, CODE_SEEK)),
    # Thermostat traffic: 6.1.8 polls single features, 7.0.6 reads the group 0xFE (Z-810): the 0x31 sub 0x13 values
    # and the block C type 3 requests.
    ("thermostat", lambda req, want, got: (req[2] == 0x31 and len(req) > 4 and req[3] == 0x13)
     or status_block(want) == 3 or status_block(got) == 3),
    # Sensor values in block A (operator values on the bench, A-116): a block A of sensor data only, or none where the
    # recorded one had only sensor data.
    ("sensor_values", lambda req, want, got: block_a_sensors_only(want) and (got == ACK or block_a_sensors_only(got))),
)


def single_reply(got_parts):
    """The one valid reply frame of the parts, b"" for no part, None for several parts or a bad one."""
    if not got_parts:
        return b""
    return got_parts[0][0] if len(got_parts) == 1 and got_parts[0][1] else None


def replies_equal(want, got):
    """Equal replies; two block A replies compared without their sensor bytes and bytes 8-9."""
    if got is None:
        return False
    return got == want or (status_block(want) == 0 and status_block(got) == 0 and block_a_equal(want, got))


def compare_reply(report, req, want, got_parts):
    """Counts one compared reply: excluded by name (compare_excluded_<name>), equal (compare_equal; block A without
    its sensor bytes and bytes 8-9) or a mismatch (a failure with the request, the recorded and the received bytes)."""
    got = single_reply(got_parts)
    for name, test in COMPARE_EXCLUSIONS:
        if test(req, want, got if got is not None else b""):
            report.count("compare_excluded_" + name)
            return
    if replies_equal(want, got):
        report.count("compare_equal")
        return
    report.fail("compare: req %s want %s got %s" % (req.hex(" "), want.hex(" ") or "-",
                                                    " | ".join(p.hex(" ") for p, _ in got_parts) or "-"))


def replay(bus, report, frames, max_gap_s=5.0, compare=False):
    """Sends the frames ((t, frame) or (t, frame, recorded reply)) with their recorded gaps (a gap longer than
    `max_gap_s` is shortened to it; the time a request took counts against the next gap) and counts the valid and the
    bad reply parts; with `compare` each reply is checked against the recorded one (compare_reply)."""
    prev_t = None
    sent_at = bus.clock.now()
    for item in frames:
        t, frame = item[0], item[1]
        if prev_t is not None:
            wait = min(t - prev_t, max_gap_s) - (bus.clock.now() - sent_at)
            if wait > 0:
                bus.clock.sleep(wait)
        prev_t = t
        sent_at = bus.clock.now()
        report.count("replay_sent")
        parts = bus.request(frame)
        for _, ok in parts:
            report.count("replay_reply_ok" if ok else "replay_reply_bad")
        if compare:
            compare_reply(report, frame, item[2] if len(item) > 2 else b"", parts)


class RealClock:
    """Monotonic wall clock."""

    def now(self):
        """Seconds of the monotonic clock."""
        return time.monotonic()

    def sleep(self, s):
        """Sleeps `s` seconds."""
        time.sleep(s)


def open_port(name, baud):
    """The adapter at `name` (pyserial, 8N1, non-blocking reads)."""
    import serial  # pyserial
    return serial.Serial(name, baudrate=baud, bytesize=8, parity="N", stopbits=1, timeout=0)


def parse_module(text):
    """`SN:addr` (decimal SN) as (sn, addr)."""
    sn, addr = text.split(":")
    return int(sn), int(addr)


def main(argv=None):
    """Command line: --port, --baud, --type and a sequence; prints the report; exit code 1 on any failure."""
    p = argparse.ArgumentParser(description="TF-Bus PC master for the bench bus (never the house bus).")
    p.add_argument("--port", required=True, help="USB-RS485 adapter, e.g. /dev/ttyUSB0")
    p.add_argument("--baud", type=int, default=115200)
    p.add_argument("--type", choices=sorted(IDENTITIES), default="din_mini", help="module type of the panel")
    sub = p.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("restart")
    r.add_argument("--module", action="append", type=parse_module, required=True, help="SN:address, repeatable")
    r.add_argument("--polls", type=int, default=100)
    sub.add_parser("discovery")
    q = sub.add_parser("poll")
    q.add_argument("--addr", action="append", type=int, required=True)
    q.add_argument("--polls", type=int, default=1000)
    rp = sub.add_parser("replay")
    rp.add_argument("file", help="decode.py output of a capture")
    rp.add_argument("--window", nargs=2, type=float, metavar=("START", "END"), help="capture seconds, START <= t < END")
    rp.add_argument("--addr", type=int, help="only the frames to this address and broadcast")
    rp.add_argument("--sn-map", type=parse_sn_map, help="OLD:NEW serial number in SETLOCADDR / 0x03 frames")
    rp.add_argument("--compare", action="store_true", help="each reply against the recorded one (§8.1 exclusions)")
    args = p.parse_args(argv)
    bus = Bus(open_port(args.port, args.baud), RealClock())
    report = Report()
    if args.cmd == "restart":
        restart(bus, report, args.module, args.type, args.polls)
    elif args.cmd == "discovery":
        discovery(bus, report, args.type)
    elif args.cmd == "poll":
        poll(bus, report, args.addr, args.polls)
    else:
        with open(args.file, encoding="utf-8") as f:
            pairs = select_pairs(map_sn(master_pairs_of(f), args.sn_map), args.window, args.addr)
        replay(bus, report, pairs, compare=args.compare)
    print("\n".join(report.lines()))
    return 1 if report.failures else 0


if __name__ == "__main__":
    sys.exit(main())
