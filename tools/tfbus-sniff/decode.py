#!/usr/bin/env python3
# Offline decoder of the TF-Bus sniffer capture files (sniffer removed from the firmware in 0.16.0; this decoder is
# now the format reference).
#
#   python3 tools/tfbus-sniff/decode.py [--raw | --stats] c000001.bin [c000002.bin ...]
#
# Prints the file header, then one line per record: capture time (seconds since the capture started), wall clock when
# known (UTC), the estimated start of the frame, the line error flags and the bytes in hex.  Unless --raw is given,
# each frame record is split into TF-Bus frames and every frame is decoded where its layout is known from the sources:
#   - master -> module `AA addr code payload XOR`, module -> master `AA 00 L data XOR` (ACK `AA 00 01 AB`, NACK
#     `AA 00 00 AA`): docs/clu-firmware/reference/discovery-tfbus-wifi.md:66-85,
#     docs/module-firmware/reference/tfbus2-protocol.md:26-62;
#   - request codes and their payload lengths: tfbus2-protocol.md:33-38 and the table at :64-84;
#   - record frames (0xF0) and status records: tfbus2-protocol.md:53-62, :86-99, :115-128;
#   - SEEK reply (SN, hwType, fwType, fwApiVer): tfbus2-protocol.md:105; GET_VER reply: :81.
#   - status record ids of the CLU (TFBus_2_0_status_handler): docs/clu-firmware/reference/discovery-tfbus-wifi.md:179;
#     record ids master -> module per module type: docs/module-firmware/reference/led-rgbw-din.md:74-78,
#     analog-din.md:87-89, dimmer-mosfet-hw1.md:114-118, roller-shutter.md:88-97, touch-panel.md:86-90;
#   - SmartPanel status blocks and PANEL_31 sub-commands: docs/smartpanel-firmware/reference/tfbus-protocol.md §2.2,
#     §3; the object request block and the sub 0x13 reply as seen on the house bus (docs/tf-bus/README.md).
# The XOR byte is checked for every frame; unknown codes and parts are printed as hex.  A frame that a pause longer
# than the gap cut into two records (seen on DIMMER_MOSFET_DIN hw 1 replies) is joined again and the pause printed.
# A STATUS repeated to the same address without a reply in between is marked as a retry.  --stats prints a per
# address table (requests, replies, retries, reply latency, poll period, split replies).
#
# Format version 2 (firmware 0.5.21): the line is the fixed 115200 8N1, header
# byte 39 is the capture mode (raw / dedup); a Frame record is one part the firmware already cut by length and XOR
# (flags 0x40 bad XOR, 0x10 truncated, 0x80 garbage), and the analysis records are decoded too: Transaction (a
# catalogue example: request, reply, latency), Error (a bus error with its context request), KeyStats (counters of
# one catalogue key) and ErrorStats (error counts per kind).  The last KeyStats / ErrorStats set is printed as the
# catalogue and error summary after the records, and with --stats.  Version 1 files decode as before.  Python 3
# stdlib only.
#
# Format version 3 (0.5.21, module view): an Error record names the bus address, hwType and inferred family of its
# request, a KeyStats record carries the address set of the key, ModuleStats records (type 9) give type, SN and counts
# per address, and Transaction flag bit 1 marks a reply in the same UART chunk as the request (latency below the
# receive time-out, not measured).  The summary adds the module table and the errors grouped by kind, address and
# detail (retry numbers in one group).

import argparse
import collections
import datetime
import os
import re
import struct
import subprocess
import sys

MAGIC = b"TFBSNIF1"
HEADER_BYTES = 40
RECORD_HEADER_BYTES = 8
FRAME, WALL_SYNC, TIME_GAP, LOST = 1, 2, 3, 4
TRANSACTION, ERROR, KEY_STATS, ERROR_STATS, MODULE_STATS = 5, 6, 7, 8, 9
# Module families of format 3 (sniff_modules.h Family) and the hwType names of the house bus (docs/tf-bus/README.md §2).
FAMILY_NAMES = ("", "SMART_PANEL", "TOUCH_PANEL", "ROLLER_SHUTTER", "DIMMER", "LED_RGBW", "ANALOG_IN_DIN", "DALI_MASTER")
HW_NAMES = {0x03: "SMART_PANEL", 0x18: "LED_RGBW_DIN", 0x19: "ANALOG_IN_DIN", 0x1A: "DIMMER_MOSFET_DIN",
            0x1B: "TOUCH_PANEL_FM_8", 0x1C: "TOUCH_PANEL_FM_4", 0x1D: "LED_RGBW_FM", 0x1E: "IO_MODULE_DIN_8",
            0x1F: "IO_MODULE_FM", 0x2A: "ROLLER_SH_DIN_3", 0x37: "DIGITAL_INPUT_MINI_FM"}
FLAG_NAMES = ((0x01, "framing"), (0x02, "parity"), (0x04, "fifo-overflow"), (0x08, "buffer-full"),
              (0x10, "truncated"), (0x20, "break"), (0x40, "idle-end"))
# Frame record flags of format 2: line errors and the part kind (sniff_events.h flag::).
FLAG_NAMES_V2 = ((0x01, "framing"), (0x04, "fifo-overflow"), (0x08, "buffer-full"), (0x10, "truncated"),
                 (0x20, "break"), (0x40, "bad-xor"), (0x80, "garbage"))
FLAG_BAD_XOR, FLAG_TRUNCATED, FLAG_GARBAGE = 0x40, 0x10, 0x80
CAPTURE_NAMES = {0: "raw", 1: "dedup"}
# Error kinds of format 2 in their enum order (sniff_events.h ErrorKind, names of error_name()).
ERROR_KINDS = ("framing", "break", "fifo_overflow", "buffer_full", "bad_xor", "truncated", "garbage", "collision",
               "missing_reply", "late_reply", "retry", "orphan_reply", "extra_reply", "bad_length", "nack",
               "onewire_error", "onewire_85", "dali_power")
# Error kinds whose detail byte is a request code, a retry number, a 1-Wire sensor index or a DALI gear count.
DETAIL_CODE = ("missing_reply", "late_reply", "bad_length", "extra_reply", "nack")
# Catalogue key kinds and reply kinds (sniff_catalog.h KeyKind, sniff_proto.h ReplyKind).
KEY_KINDS = ("addressed", "broadcast", "module")
REPLY_KINDS = ("none", "ack", "nack", "data", "records", "block", "damaged")
PARITY_NAMES = {0: "none", 1: "even", 2: "odd"}

START = 0xAA
MASTER_ADDR = 0x00
BROADCAST = 0xFF
# Code of the Distributed Logic event a module broadcasts to all (tfbus2-protocol.md:50).
DL_EVENT = 0xF1
MAX_FRAME = 32
MIN_FRAME = 4

# Request codes (master -> module) with their CLU names (tfbus2-protocol.md:64-84, discovery-tfbus-wifi.md 2.2).
REQUEST_NAMES = {
    0x01: "PING", 0x02: "SETLOCADDR", 0x03: "GET_SN_IF(panel)", 0x04: "STATUS", 0x05: "GET_SN", 0x06: "REQ_06",
    0x07: "RESET", 0x08: "SEEK", 0x0A: "1WIRE_DISC", 0x0B: "FORCE_GET_STATUS", 0x10: "RECORDS_10", 0x11: "SETOUT",
    0x12: "CLROUT", 0x13: "BLINK", 0x16: "SETSENSITIVITY", 0x17: "SETKEYBOARDMODE", 0x18: "TESTKEYBOARD",
    0x19: "VOLTAGE_TYPE", 0x26: "REQ_26", 0x27: "REQ_27",
    0x2A: "FORCEASK", 0x30: "PANEL_30", 0x31: "PANEL_31", 0xF0: "REQ_2_0", 0xF1: "DL_EVENT", 0xF9: "GET_VER",
    0xFA: "BOOT_ERASE_APP", 0xFB: "BOOT_DATA", 0xFC: "BOOT_JUMP_APP", 0xFD: "APP_TO_BOOT", 0xFE: "BOOT_START",
}
# Payload length per request code, from the module parser's length list (tfbus2-protocol.md:36-37: 02 -> 5, 16 -> 4,
# 26/27/F1/FD/FE -> 3, 30/31 -> 22, FB -> 21, the other listed codes 0) and the SmartPanel's 0x03 (8 bytes,
# docs/smartpanel-firmware/reference/tfbus-protocol.md:37) and 0x17/0x18 (3 bytes, the same table; seen on the house
# bus).  0xF0 and 0x10 carry their length in byte 3 (records).
PAYLOAD_LEN = {
    0x01: 0, 0x02: 5, 0x03: 8, 0x04: 0, 0x05: 0, 0x06: 0, 0x07: 0, 0x08: 0, 0x0A: 0, 0x0B: 0, 0x16: 4, 0x17: 3,
    0x18: 3, 0x26: 3,
    0x27: 3, 0x2A: 0, 0x30: 22, 0x31: 22, 0xF1: 3, 0xF9: 0, 0xFA: 0, 0xFB: 21, 0xFC: 0, 0xFD: 3, 0xFE: 3,
}
RECORD_CODES = (0xF0, 0x10)
# Record types master -> module (tfbus2-protocol.md:86-99) and module -> master (:118-128).
# Record types master -> module.  The ids depend on the module type, but no two modules seen use one id with another
# meaning: tfbus2-protocol.md:86-99 (IO8), led-rgbw-din.md:74-78 (LED), analog-din.md:87-89 (ANALOG_DIN),
# dimmer-mosfet-hw1.md:114-118 (dimmer), roller-shutter.md:88-97 (rollers), touch-panel.md:86-90 (touch panels).
REQUEST_RECORDS = {0x00: "SET_SENSITIVITY", 0x01: "SET_KEYBOARD_MODE", 0x02: "SET_KEYBOARD_LED_MODE",
                   0x03: "SET_BUZZER_VALUE", 0x04: "SET_INERTIA", 0x05: "SET_RGB", 0x06: "SET_RAMP",
                   0x07: "SET_WHITE_BALANCE", 0x08: "SET_OUT_ON", 0x09: "SET_OUT_OFF", 0x0A: "BLINK",
                   0x0B: "SET_VOLTAGE_TYPE", 0x0C: "SET_PERCENT", 0x0D: "SET_VALUE", 0x0E: "SET_TRESHOLD",
                   0x0F: "SET_SM_GROUP", 0x10: "SET_FREQUENCY", 0x11: "SET_VOLTAGE_VALUE", 0x13: "SET_HOLD",
                   0x16: "SET_ROLLER_POSITION", 0x17: "SET_TIMEOUT", 0x1C: "SET_REVERSE_CONNECTION"}
# Record types module -> master: the hw_obj_type_id branches of the CLU TFBus_2_0_status_handler
# (discovery-tfbus-wifi.md:179) and tfbus2-protocol.md:118-128 (0x0C MODULE_HUB in the SETLOCADDR reply).
STATUS_RECORDS = {0x00: "DI", 0x01: "DO", 0x02: "ANALOG_IN", 0x04: "RGBW", 0x05: "POWER", 0x06: "BUTTON",
                  0x07: "TEMPERATURE", 0x08: "LIGHT", 0x09: "HUMIDITY", 0x0B: "ONEWIRE_VALUE", 0x0C: "MODULE_HUB",
                  0x0D: "STATE_REPORT", 0x0E: "DALI_STATE", 0x11: "PRESSURE", 0x12: "CO2", 0x13: "VOC",
                  0x14: "SOUND", 0x15: "IR", 0x16: "ROLLER_POSITION", 0x18: "RS232_CHARS", 0x19: "RS232_STATUS"}
# SmartPanel: PANEL_31 sub-commands (docs/smartpanel-firmware/reference/tfbus-protocol.md §2.2).
PANEL31_NAMES = {0x00: "SwitchOnDisplay", 0x01: "ProximitySens", 0x02: "ProximityTimeout", 0x03: "FreeDrawMode",
                 0x04: "ClearScreen", 0x05: "PrintText", 0x06: "DrawLine", 0x07: "DrawPoint", 0x08: "DrawIcon",
                 0x09: "DisplayContent", 0x0A: "PrintTextFont", 0x0B: "Vibra", 0x0C: "BuzzerValue",
                 0x0D: "GestureMode", 0x0E: "GestureSens", 0x0F: "SetBeep", 0x10: "SetPageNr",
                 0x11: "PageDisplayMode", 0x12: "PageField", 0x13: "ObjectReply", 0x14: "ButtonsLEDMode",
                 0x15: "PageControlMode", 0x16: "GestureDisplayMode", 0x17: "SetNextPage", 0x18: "SetPrevPage",
                 0x19: "Draw", 0x1A: "DistributedLogicGroup", 0x1B: "DrawBox", 0x1C: "Calibration",
                 0x1D: "StatusScreen", 0x1E: "StartCleaningMode"}
# SmartPanel status block: 13 data bytes after `AA 00 0E`; bits 7..5 of byte 10 are the block type (§3).
SP_BLOCK_LEN = 13
SP_PAGE_EVENTS = {1: "page shown", 2: "OnDraw request", 5: "mode button click"}
SP_REQUEST_KINDS = {1: "get", 2: "set", 3: "execute"}
# PANEL_30 text ids and PANEL_31 sub 0x12 page fields (tfbus-protocol.md §2.1, §2.2).
PANEL30_IDS = {0: "IconA", 1: "IconB", 2: "GestureLeft", 3: "GestureRight", 4: "GestureUp", 5: "GestureDown",
               10: "Label"}
PAGE_FIELDS = {0: "PageType", 1: "PageName", 3: "ButtonId", 4: "ObjectName", 5: "DistributedLogicGroup",
               6: "CustomIcon"}


class FormatError(Exception):
    """A capture file the decoder cannot read (message names the problem)."""


def xor_ok(frame):
    """True when the last byte of `frame` is the XOR of every byte before it."""
    x = 0
    for b in frame[:-1]:
        x ^= b
    return x == frame[-1]


def parse_header(data):
    """dict of the 40-byte file header at the start of `data`; raises FormatError.  Version 1 has the gap at byte 39,
    version 2 the capture mode (key "capture"; "version" is set only for version 2)."""
    if len(data) < HEADER_BYTES or data[:8] != MAGIC:
        raise FormatError("not a TF-Bus sniffer file (magic)")
    version, size, seq, t_base, wall_t0, baud = struct.unpack_from("<HHIQQI", data, 8)
    if version not in (1, 2, 3) or size != HEADER_BYTES:
        raise FormatError("unknown format version %d / header size %d" % (version, size))
    parity, stop, data_bits, last = data[36], data[37], data[38], data[39]
    header = {"seq": seq, "t_base_us": t_base, "wall_t0_us": wall_t0, "baud": baud,
              "parity": PARITY_NAMES.get(parity, str(parity)), "stop": stop, "data_bits": data_bits}
    if version == 1:
        header["gap_tenths"] = last
    else:
        header["version"] = version
        header["capture"] = CAPTURE_NAMES.get(last, str(last))
    return header


def iter_records(data, header):
    """Yields (type, flags, t_us, payload) of every record after the header; the time chain starts at the header's
    t_base_us.  A record cut at the end of the file (a capture still being written) ends the walk."""
    pos = HEADER_BYTES
    t_us = header["t_base_us"]
    while pos + RECORD_HEADER_BYTES <= len(data):
        rtype, flags, length, dt = struct.unpack_from("<BBHI", data, pos)
        end = pos + RECORD_HEADER_BYTES + length
        if end > len(data):
            return
        t_us += dt
        yield rtype, flags, t_us, bytes(data[pos + RECORD_HEADER_BYTES:end])
        pos = end


def xor_shortest(data):
    """Shortest length (MIN_FRAME .. MAX_FRAME, within `data`) whose last byte is the XOR of the bytes before it; 0 when
    none."""
    for length in range(MIN_FRAME, min(MAX_FRAME, len(data)) + 1):
        if xor_ok(data[:length]):
            return length
    return 0


def table_length(data):
    """Length of the master frame at data[0] from its code: record frames by byte 3, other known codes by the payload
    length list; None for a code without a known length."""
    if data[2] in RECORD_CODES:
        return data[3] + 4
    if data[2] in PAYLOAD_LEN:
        return PAYLOAD_LEN[data[2]] + 4
    return None


def frame_length(data):
    """(length, xor_ok) of the TF-Bus frame starting at data[0] (0xAA); (0, False) when none starts there.  A reply's
    length comes from its L byte and is returned also with a wrong XOR (a damaged frame).  A master frame takes the
    length of its code when the XOR matches there; otherwise (a wrong table entry, e.g. 0x03 with IO8 length 0 against
    the SmartPanel's 8, or an unknown code) the shortest length whose XOR matches, so one wrong entry does not swallow
    the next frame; without any, the table length as a damaged frame."""
    if len(data) < MIN_FRAME or data[0] != START:
        return 0, False
    if data[1] == MASTER_ADDR:
        length = MIN_FRAME if data[2] <= 1 else data[2] + 3
        if length > len(data) or length > MAX_FRAME:
            return 0, False
        return length, xor_ok(data[:length])
    length = table_length(data)
    fits = length is not None and length <= min(len(data), MAX_FRAME)
    if fits and xor_ok(data[:length]):
        return length, True
    shortest = xor_shortest(data)
    if shortest:
        return shortest, True
    return (length, False) if fits else (0, False)


def split_frames(data):
    """Splits the bytes of one record into (bytes, kind) parts: kind "ok" (a valid TF-Bus frame), "bad-xor" (a frame
    of known length whose XOR byte is wrong) or "unknown" (bytes between frames)."""
    parts, junk, i = [], bytearray(), 0
    while i < len(data):
        n, ok = frame_length(data[i:])
        if n == 0:
            junk.append(data[i])
            i += 1
            continue
        if junk:
            parts.append((bytes(junk), "unknown"))
            junk = bytearray()
        parts.append((bytes(data[i:i + n]), "ok" if ok else "bad-xor"))
        i += n
    if junk:
        parts.append((bytes(junk), "unknown"))
    return parts


def hexs(data):
    """Bytes as upper-case hex separated by spaces."""
    return " ".join("%02X" % b for b in data)


def u16(data, pos):
    """Little-endian u16 at data[pos]."""
    return data[pos] | (data[pos + 1] << 8)


def s16(data, pos):
    """Little-endian int16 at data[pos]."""
    value = u16(data, pos)
    return value - 0x10000 if value & 0x8000 else value


def status_hint(rtype, value):
    """Plain reading of a status record value whose layout the sources give, or "" (layouts: discovery-tfbus-wifi.md
    :179, roller-shutter.md:101-110, led-rgbw-din.md:89-95, touch-panel.md:99-102, digital-in-fm.md:128, F-81: supply
    and AnalogIN in 1/100 V; ANALOG_DIN sends its 7 inputs in one record, the last one = supply,
    analog-din.md:97-108)."""
    n = len(value)
    if rtype == 0x02 and n >= 2 and n % 2 == 0:
        return " (%s V)" % " ".join("%.2f" % (u16(value, i) / 100.0) for i in range(0, n, 2))
    if rtype == 0x16 and n == 3:
        return " (shutter %d: %d %%, slats %d deg)" % (value[0], value[1], value[2])
    if rtype == 0x04 and n == 2:
        return " (ch %d = %d)" % (value[0], value[1])
    if rtype == 0x0B and n == 3:
        return " (sensor %d: %.1f C)" % (value[0], s16(value, 1) / 10.0)
    if rtype == 0x07 and n == 2:
        return " (%.1f C)" % (s16(value, 0) / 10.0)
    if rtype == 0x08 and n == 2:
        return " (%.1f %%)" % (u16(value, 0) / 10.0)
    return ""


def request_hint(rtype, value):
    """Plain reading of a master -> module record whose layout the sources give, or "" (led-rgbw-din.md:74-75,
    roller-shutter.md:95, analog-din.md:87-88)."""
    n = len(value)
    if rtype == 0x05 and n == 2:
        return " (ch %d -> %d)" % (value[0], value[1])
    if rtype == 0x06 and n == 5:
        return " (ch %d time %d)" % (value[0], struct.unpack_from("<I", value, 1)[0])
    if rtype == 0x06 and n == 3:
        return " (ch %d ramp %d)" % (value[0], u16(value, 1))
    if rtype == 0x0D and n == 3:
        return " (ch %d value %d)" % (value[0], u16(value, 1))
    if rtype == 0x16 and n == 3:
        what = {0: "position %d %%" % value[2], 1: "slats %d deg" % value[2],
                2: "calibration %s" % ("up" if value[2] else "down")}.get(value[0], "t%d %d" % (value[0], value[2]))
        return " (shutter %d %s)" % (value[1], what)
    return ""


def decode_records(data, names, hint=None):
    """Text of `count {type byte_nr bit_nr data[byte_nr]}` records in `data`, or None when they do not fill it.
    `hint(type, value)` adds a plain reading of the value."""
    if not data:
        return None
    count, pos, out = data[0], 1, []
    for _ in range(count):
        if pos + 3 > len(data):
            return None
        rtype, byte_nr, bit_nr = data[pos], data[pos + 1], data[pos + 2]
        value = data[pos + 3:pos + 3 + byte_nr]
        if len(value) != byte_nr:
            return None
        out.append("%s(bits %d) %s%s" % (names.get(rtype, "type_%02X" % rtype), bit_nr, hexs(value) or "-",
                                         hint(rtype, value) if hint else ""))
        pos += 3 + byte_nr
    return "; ".join(out) if pos == len(data) else None


def texts(data, base):
    """The printable runs of `data` as `'text'@offset` (offset counted from `base`), NUL bytes between them."""
    out, run, start = [], "", 0
    for i, b in enumerate(bytes(data) + b"\0"):
        if 0x20 <= b < 0x7F:
            if not run:
                start = i
            run += chr(b)
        elif run:
            out.append("'%s'@%d" % (run, base + start))
            run = ""
    return " ".join(out) or "''"


def decode_panel30(payload):
    """Text of a PANEL_30 payload: button 0..15, text id and the text (tfbus-protocol.md §2.1); the house bus also
    carries the IconB name at text offset 10."""
    return "button %d %s %s" % (payload[0], PANEL30_IDS.get(payload[1], "id %d" % payload[1]), texts(payload[2:], 0))


def decode_panel31(payload):
    """Text of a PANEL_31 payload (22 bytes: sub-command and arguments, smartpanel tfbus-protocol.md §2.2).  Sub 0x13
    answers an object request of the panel: bytes 1..6 repeat block bytes 0..5 (kind, 0, page, object, feature LE16),
    bytes 7..10 the value LE32 (house bus capture, docs/tf-bus/README.md)."""
    sub = payload[0]
    text = "%s(0x%02X)" % (PANEL31_NAMES.get(sub, "sub"), sub)
    if sub == 0x13 and len(payload) >= 12:
        return text + " %s page %d obj %d feature %d value %d, byte 11 = %d" % (
            SP_REQUEST_KINDS.get(payload[1], "kind %d" % payload[1]), payload[3], payload[4], u16(payload, 5),
            struct.unpack_from("<I", payload, 7)[0], payload[11])
    if sub == 0x12:
        field = payload[2]
        value = texts(payload[4:], 0) if field in (1, 4, 6) else hexs(payload[4:8])
        return text + " page %d %s obj %d %s" % (payload[1], PAGE_FIELDS.get(field, "field %d" % field), payload[3],
                                                 value)
    return text + " " + hexs(payload[1:])


def decode_request(frame, retry=False):
    """Text of a master -> module frame (address, code, payload); `AA FF F1 group_lo group_hi event XOR` is the
    Distributed Logic broadcast of a module (docs/module-firmware/reference/tfbus2-protocol.md:50, :148).  `retry`
    marks a STATUS repeated without a reply in between."""
    addr, code, payload = frame[1], frame[2], frame[3:-1]
    if addr == BROADCAST and code == DL_EVENT:
        if len(payload) == 3:
            return "S->all DL_EVENT group %d event %d" % (payload[0] | (payload[1] << 8), payload[2])
        return "S->all DL_EVENT " + hexs(payload)
    to = "all" if addr == BROADCAST else "%d" % addr
    text = "M->%s %s%s" % (to, REQUEST_NAMES.get(code, "code_%02X" % code), " (retry)" if retry else "")
    if code in RECORD_CODES and payload:
        recs = decode_records(payload[1:], REQUEST_RECORDS, request_hint)
        return text + (" [%s]" % recs if recs is not None else " " + hexs(payload))
    if code == 0x02 and len(payload) == 5:
        return text + " SN %d addr %d" % (struct.unpack_from("<I", payload)[0], payload[4])
    if code == 0x31 and len(payload) == 22:
        return text + " " + decode_panel31(payload)
    if code == 0x30 and len(payload) == 22:
        return text + " " + decode_panel30(payload)
    if code == 0x16 and len(payload) == 4:
        return text + " %s sensitivity %d threshold %d" % ({0: "temperature", 1: "light"}.get(payload[0], "type %d"
                                                                                                  % payload[0]),
                                                           payload[1], u16(payload, 2))
    if code in (0x17, 0x18) and len(payload) == 3:
        return text + " mask %04X %s %d" % (u16(payload, 0), "mode" if code == 0x17 else "led", payload[2])
    return text + (" " + hexs(payload) if payload else "")


def decode_sp_block(data):
    """Text of a 13-byte SmartPanel status block (smartpanel tfbus-protocol.md §3).  Type 3 (object request) as seen
    on the house bus: [0] kind 1 get / 2 set, [2] page, [3] object, [4..5] feature LE16, [6..9] value LE32."""
    kind = data[10] >> 5
    if kind == 0:
        return "SP keys changed %04X values %04X temp %.1f C light %.1f %% b8-9 %04X gestures %02X proximity %d" % (
            u16(data, 0), u16(data, 2), s16(data, 4) / 10.0, u16(data, 6) / 10.0, u16(data, 8), data[10] & 0x1F,
            u16(data, 11))
    if kind in SP_PAGE_EVENTS:
        return "SP %s page %d prev %d" % (SP_PAGE_EVENTS[kind], data[0], data[2])
    if kind == 3:
        return "SP object request %s page %d obj %d feature %d value %d" % (
            SP_REQUEST_KINDS.get(data[0], "kind %d" % data[0]), data[2], data[3], u16(data, 4),
            struct.unpack_from("<I", data, 6)[0])
    if kind == 4:
        return "SP display %s" % ("on" if data[0] else "off")
    return "SP block type %d %s" % (kind, hexs(data))


def decode_reply(frame, request_code):
    """Text of a module -> master frame; `request_code` = code of the last request seen (None = unknown).  The 1-Wire
    discovery reply `AA 00 0B idx 03 ROM0..7 XOR` is analog-din.md:71; the hub record of a SETLOCADDR reply is
    tfbus2-protocol.md:69."""
    length = frame[2]
    if length == 0:
        return "S->M NACK"
    if length == 1:
        return "S->M ACK"
    data = frame[3:-1]
    if request_code == 0x08 and len(data) in (7, 8):
        sn = struct.unpack_from("<I", data)[0]
        return "S->M SEEK reply SN %d hwType %d fwType %d fwApiVer %d%s" % (
            sn, data[4], data[5], data[6], " hwVer %d" % data[7] if len(data) == 8 else "")
    if request_code == 0x0A and len(data) == 10:
        return "S->M 1-Wire sensor %d type %d ROM %s%s" % (data[0], data[1], hexs(data[2:]),
                                                         " (none)" if not any(data[2:]) else "")
    if request_code == 0x02:
        recs = decode_records(data, STATUS_RECORDS)
        if recs is not None:
            return "S->M address taken [%s]" % recs
    if request_code in (0x03, 0x05) and len(data) == 4:
        return "S->M SN %d" % struct.unpack_from("<I", data)[0]
    if request_code == 0xF9 and len(data) >= 3:
        return "S->M version %d.%d.%d%s" % (data[0], data[1], data[2], (" " + hexs(data[3:])) if len(data) > 3 else "")
    if request_code in (0x04, 0x0B):
        recs = decode_records(data, STATUS_RECORDS, status_hint)
        if recs is not None:
            return "S->M status [%s]" % recs
        if len(data) == SP_BLOCK_LEN:
            return "S->M " + decode_sp_block(data)
    return "S->M data " + hexs(data)


def decode_frame(frame, context):
    """Text of one valid frame; `context` (dict) keeps the last request for the reply and the retry mark."""
    if frame[1] == MASTER_ADDR:
        context["replied"] = True
        return decode_reply(frame, context.get("request"))
    if frame[1] == BROADCAST and frame[2] == DL_EVENT:
        return decode_request(frame)  # a module's DL broadcast is no request a reply belongs to
    retry = frame[2] == 0x04 and context.get("last") == bytes(frame) and not context.get("replied", True)
    context["request"], context["last"], context["replied"] = frame[2], bytes(frame), False
    return decode_request(frame, retry)


def flag_text(flags):
    """Names of the line error flags, "-" for none."""
    names = [n for bit, n in FLAG_NAMES if flags & bit]
    return ",".join(names) if names else "-"


def wall_text(header, t_us):
    """UTC wall clock of capture time `t_us` (ISO, microseconds), or "" when the file has none."""
    if not header["wall_t0_us"]:
        return ""
    stamp = datetime.datetime.fromtimestamp((header["wall_t0_us"] + t_us) / 1e6, datetime.timezone.utc)
    return stamp.strftime("%Y-%m-%dT%H:%M:%S.%fZ")


def char_us(header):
    """Time of one character in microseconds (start, data, parity and stop bits)."""
    bits = 1 + header["data_bits"] + (0 if header["parity"] == "none" else 1) + header["stop"]
    return bits * 1e6 / header["baud"] if header["baud"] else 0.0


def needed_length(data):
    """Length of the frame data[0..] starts, from its header bytes; None while too few bytes are there to tell, 0 when
    no frame starts there."""
    if not data or data[0] != START:
        return 0
    if len(data) < 3:
        return None
    if data[1] == MASTER_ADDR:
        return MIN_FRAME if data[2] <= 1 else data[2] + 3
    if data[2] in RECORD_CODES:
        return data[3] + 4 if len(data) > 3 else None
    return PAYLOAD_LEN[data[2]] + 4 if data[2] in PAYLOAD_LEN else 0


def is_partial(data):
    """True when `data` (the bytes after the last frame of a record) is the start of a frame that a later record
    completes: it starts with 0xAA and is shorter than the length its header gives (at most MAX_FRAME)."""
    need = needed_length(data)
    if need is None:
        return len(data) < MIN_FRAME
    return len(data) < need <= MAX_FRAME


def record_parts(header, t_us, payload, context):
    """Frames of one frame record as dicts: bytes, kind ("ok", "bad-xor", "unknown", "partial" for a frame start the
    next record completes), estimated start and end (µs) and `pause_us` when the frame was joined with the partial
    frame of the previous record(s) (the sum of the pauses inside the frame).  The end of a frame is the record time
    less the gap and the characters after it."""
    c = char_us(header)
    gap = (header["gap_tenths"] + 9) // 10
    first_start = t_us - (gap + len(payload)) * c
    carry = context.pop("carry", None)
    data, lead = payload, 0
    if carry is not None and is_partial(carry["bytes"] + payload):
        # Still not complete (the master paused twice inside one frame): the record extends the carried start.
        context["carry"] = dict(carry, bytes=carry["bytes"] + payload, end=t_us - gap * c,
                                pause_us=(carry.get("pause_us") or 0) + first_start - carry["end"])
        return [{"bytes": payload, "kind": "partial", "end": t_us - gap * c, "start": first_start, "pause_us": None}]
    if carry is not None:
        joined = split_frames(carry["bytes"] + payload)
        if joined and joined[0][1] == "ok" and len(joined[0][0]) > len(carry["bytes"]):
            data, lead = carry["bytes"] + payload, len(carry["bytes"])
    parts, off = [], 0
    for part, kind in split_frames(data):
        new_after = len(data) - off - len(part)
        end = t_us - (gap + new_after) * c
        item = {"bytes": part, "kind": kind, "end": end, "start": end - len(part) * c, "pause_us": None}
        if lead and off == 0:
            item["start"] = carry["start"]
            item["pause_us"] = (carry.get("pause_us") or 0) + first_start - carry["end"]
        parts.append(item)
        off += len(part)
    if carry is not None and not lead:
        parts.insert(0, {"bytes": carry["bytes"], "kind": "unknown", "end": carry["end"], "start": carry["start"],
                         "pause_us": None, "orphan": True})
    if parts and parts[-1]["kind"] == "unknown" and is_partial(parts[-1]["bytes"]):
        parts[-1]["kind"] = "partial"
        context["carry"] = parts[-1]
    return parts


def part_text(part, context):
    """Output text of one frame part (see record_parts)."""
    kind, data = part["kind"], part["bytes"]
    if kind == "partial":
        return "-- frame start, continues in the next record"
    if kind == "unknown":
        return "?? %s" % ("partial frame not completed by the next record" if part.get("orphan") else "unknown")
    text = "%s  xor %s" % (decode_frame(data, context), "ok" if kind == "ok" else "BAD")
    if part["pause_us"] is not None:
        text += "  (joined across records, pause ~%.0f us)" % part["pause_us"]
    return text


def frame_lines(header, t_us, flags, payload, context, raw):
    """Output lines of one frame record.  The start is estimated as the end time less the frame's characters and the
    gap the UART waited (whole characters), not before capture time 0."""
    gap_chars = (header["gap_tenths"] + 9) // 10
    start = max(0.0, t_us - (len(payload) + gap_chars) * char_us(header))
    wall = wall_text(header, t_us)
    head = "%14.6f  %s%sstart~%.6f  len %3d  %-8s %s" % (
        t_us / 1e6, wall, "  " if wall else "", start / 1e6, len(payload), flag_text(flags), hexs(payload))
    lines = [head]
    if raw:
        return lines
    for part in record_parts(header, t_us, payload, context):
        lines.append("      %s  %s" % (part_text(part, context), hexs(part["bytes"])))
    return lines


def walk_file(data, context, on_frame, on_other):
    """Walks one capture file: header, then each record; frame records go to on_frame(header, t_us, flags, payload),
    the others to on_other(header, rtype, t_us, payload).  A WallSync record updates the header's wall clock."""
    header = parse_header(data)
    for rtype, flags, t_us, payload in iter_records(data, header):
        if rtype == FRAME:
            on_frame(header, t_us, flags, payload)
            continue
        if rtype == WALL_SYNC and len(payload) == 8:
            header["wall_t0_us"] = struct.unpack("<Q", payload)[0] - t_us
        on_other(header, rtype, t_us, payload)
    return header


def decode_file(data, raw=False, context=None):
    """Output lines of one capture file (header, records); `context` carries the last request across files."""
    context = {} if context is None else context
    header = parse_header(data)
    if header.get("version", 1) >= 2:
        head = "# file %06d: format %d, %d baud 8N1, capture %s, t_base %.6f s" % (
            header["seq"], header["version"], header["baud"], header["capture"], header["t_base_us"] / 1e6)
    else:
        head = "# file %06d: %d baud, %d data bits, parity %s, %d stop, gap %.1f chars, t_base %.6f s" % (
            header["seq"], header["baud"], header["data_bits"], header["parity"], header["stop"],
            header["gap_tenths"] / 10.0, header["t_base_us"] / 1e6)
    lines = [head + ((", wall at t=0 " + wall_text(header, 0)) if header["wall_t0_us"] else ", wall clock unknown")]

    def on_frame(hdr, t_us, flags, payload):
        """Lines of a frame record."""
        if hdr.get("version", 1) >= 2:
            lines.extend(frame_lines_v2(hdr, t_us, flags, payload, context, raw))
        else:
            lines.extend(frame_lines(hdr, t_us, flags, payload, context, raw))

    def on_other(hdr, rtype, t_us, payload):
        """Lines of a wall clock, lost, analysis or unknown record (a time gap prints nothing)."""
        if rtype == WALL_SYNC and len(payload) == 8:
            lines.append("%14.6f  # wall clock %s" % (t_us / 1e6, wall_text(hdr, t_us)))
        elif rtype == LOST and len(payload) == 8:
            records, nbytes = struct.unpack("<II", payload)
            what = "records" if hdr.get("version", 1) >= 2 else "frames"
            lines.append("%14.6f  # LOST %d %s, %d bytes (capture ring full)" % (t_us / 1e6, records, what, nbytes))
        elif hdr.get("version", 1) >= 2 and rtype in (TRANSACTION, ERROR, KEY_STATS, ERROR_STATS, MODULE_STATS):
            lines.extend(other_lines_v2(rtype, t_us, payload, context, hdr["version"]))
        elif rtype not in (TIME_GAP, WALL_SYNC):
            lines.append("%14.6f  # unknown record type %d: %s" % (t_us / 1e6, rtype, hexs(payload)))

    walk_file(data, context, on_frame, on_other)
    return lines


def flag_text_v2(flags):
    """Names of the flags of a format 2 Frame record, "-" for none."""
    names = [n for bit, n in FLAG_NAMES_V2 if flags & bit]
    return ",".join(names) if names else "-"


def part_kind_v2(flags):
    """Part kind of a format 2 Frame record: "ok", "bad-xor" or "unknown" (truncated frame start or garbage)."""
    if flags & FLAG_BAD_XOR:
        return "bad-xor"
    if flags & (FLAG_TRUNCATED | FLAG_GARBAGE):
        return "unknown"
    return "ok"


def frame_text_v2(flags, data, context):
    """Decoded text of the part of a format 2 Frame record."""
    if flags & FLAG_GARBAGE:
        return "?? garbage (no frame)"
    if flags & FLAG_TRUNCATED:
        return "?? truncated frame start"
    if len(data) < MIN_FRAME:
        return "?? short part"
    return "%s  xor %s" % (decode_frame(data, context), "BAD" if flags & FLAG_BAD_XOR else "ok")


def parse_transaction(payload):
    """dict of a Transaction payload (sniff_format.h encode_transaction), None when it is too short."""
    if len(payload) < 24:
        return None
    key, example, replies, flags, module, req_len, rep_len, req_end, latency, pause = struct.unpack_from(
        "<HBBBBBBQII", payload)
    req = payload[24:24 + req_len]
    rep = payload[24 + req_len:24 + req_len + rep_len]
    return {"key": key, "example": example, "replies": replies, "damaged": bool(flags & 1), "fast": bool(flags & 2),
            "module": module,
            "req_end_us": req_end, "latency_us": None if latency == 0xFFFFFFFF else latency, "pause_us": pause,
            "req": req, "rep": rep}


def parse_error(payload, version=2):
    """dict of an Error payload (sniff_format.h encode_error; format 3 adds address, hwType and family), None when it
    is too short."""
    if version >= 3:
        if len(payload) < 24:
            return None
        kind, detail, length, req_len, addr, hw, family, _, t_us, req_end = struct.unpack_from("<BBBBBBBBQQ", payload)
        fixed = 24
    else:
        if len(payload) < 20:
            return None
        kind, detail, length, req_len, t_us, req_end = struct.unpack_from("<BBBBQQ", payload)
        hw = family = 0
        fixed = 20
        # Format 2 has no address field: the address of an addressed request before the error.
        req = payload[fixed + length:fixed + length + req_len]
        addr = req[1] if len(req) >= MIN_FRAME and req[1] not in (MASTER_ADDR, BROADCAST) else 0
    return {"kind": ERROR_KINDS[kind] if kind < len(ERROR_KINDS) else "kind_%d" % kind, "detail": detail,
            "t_us": t_us, "req_end_us": req_end, "bytes": payload[fixed:fixed + length],
            "req": payload[fixed + length:fixed + length + req_len], "addr": addr, "hw": hw, "family": family}


def module_text(addr, hw, family):
    """The module of an address as text: "12 DIMMER_MOSFET_DIN", "12 DIMMER (inferred)", "12 unknown type"; "" for
    no address."""
    if not addr:
        return ""
    if hw:
        return "%d %s" % (addr, HW_NAMES.get(hw, "hw 0x%02X" % hw))
    if 0 < family < len(FAMILY_NAMES):
        return "%d %s (inferred)" % (addr, FAMILY_NAMES[family])
    return "%d unknown type" % addr


def parse_module_stats(payload):
    """dict of a ModuleStats payload (sniff_format.h encode_module_stats), None when it is too short."""
    if len(payload) < 28:
        return None
    addr, hw, family, flags, sn, polls, replies, missed, retries, errors = struct.unpack_from("<BBBBIIIIII", payload)
    return {"addr": addr, "hw": hw, "family": family, "sn": sn if flags & 1 else None, "polls": polls,
            "replies": replies, "missed": missed, "retries": retries, "errors": errors}


def parse_key_stats(payload):
    """dict of a KeyStats payload (sniff_format.h encode_key_stats with the key of encode_key), None when short."""
    if len(payload) < 48:
        return None
    key_id, examples, _, seen, first, last = struct.unpack_from("<HBBIQQ", payload)
    k = payload[24:48]
    req_types, rep_types = struct.unpack_from("<QQ", k, 8)
    mask = payload[48:80]
    addrs = [a for a in range(len(mask) * 8) if mask[a // 8] >> (a % 8) & 1]
    return {"addresses": addrs, "id": key_id, "examples": examples, "seen": seen, "first_us": first, "last_us": last,
            "kind": KEY_KINDS[k[0]] if k[0] < len(KEY_KINDS) else "kind_%d" % k[0], "code": k[1], "module": k[2],
            "req_sub": k[3], "reply": REPLY_KINDS[k[4]] if k[4] < len(REPLY_KINDS) else "reply_%d" % k[4],
            "reply_len": k[5], "reply_sub": k[6], "req_types": req_types, "rep_types": rep_types}


def parse_error_stats(payload):
    """dict of an ErrorStats payload (sniff_format.h encode_error_stats), None when it is too short."""
    count = len(ERROR_KINDS)
    if len(payload) < 4 * count + 12:
        return None
    values = struct.unpack_from("<%dI" % (count + 3), payload)
    return {"errors": dict(zip(ERROR_KINDS, values[:count])), "keys": values[count], "overflow": values[count + 1],
            "transactions": values[count + 2]}


def types_text(mask):
    """Record types of a mask as hex ids ("00,01,02"), "-" for none."""
    ids = [i for i in range(64) if mask >> i & 1]
    return ",".join("%02X" % i for i in ids) if ids else "-"


def key_text(k):
    """One line describing a catalogue key."""
    text = "%s %s" % (k["kind"], REQUEST_NAMES.get(k["code"], "code_%02X" % k["code"]))
    if k["module"]:
        text += " hw 0x%02X" % k["module"]
    if k["req_types"]:
        text += " records [%s]" % types_text(k["req_types"])
    if k["code"] == 0x31:
        text += " sub %s" % PANEL31_NAMES.get(k["req_sub"], "0x%02X" % k["req_sub"])
    text += " -> %s" % k["reply"]
    if k["reply"] == "data":
        text += " L=%d" % k["reply_len"]
    elif k["reply"] == "block":
        text += " type %d" % k["reply_sub"]
    elif k["reply"] == "records":
        text += " [%s]" % types_text(k["rep_types"])
    return text


def detail_text(e):
    """The detail of an error as text (request code, retry number, sensor index, gear count), "" for none."""
    kind, detail = e["kind"], e["detail"]
    if kind in DETAIL_CODE:
        return " code %s" % REQUEST_NAMES.get(detail, "0x%02X" % detail)
    if kind == "retry":
        return " retry %d" % detail
    if kind in ("onewire_error", "onewire_85"):
        return " sensor %d" % detail
    if kind == "dali_power":
        return " gears %d" % detail
    return ""


def transaction_lines(t_us, payload):
    """Lines of a Transaction record: the example with its request and reply decoded."""
    x = parse_transaction(payload)
    if x is None:
        return ["%14.6f  # short transaction record" % (t_us / 1e6)]
    head = "%14.6f  # example key %d #%d, request end %.6f" % (t_us / 1e6, x["key"], x["example"],
                                                               x["req_end_us"] / 1e6)
    if x["fast"]:
        head += ", reply in the same UART chunk (below the receive time-out)"
    elif x["latency_us"] is not None:
        head += ", reply after %d us" % x["latency_us"]
    if x["pause_us"]:
        head += ", pause inside %d us" % x["pause_us"]
    if x["replies"] > 1:
        head += ", %d replies" % x["replies"]
    if x["damaged"]:
        head += ", damaged reply"
    lines = [head]
    sub = {}
    if len(x["req"]) >= MIN_FRAME:
        lines.append("      %s  %s" % (decode_frame(x["req"], sub), hexs(x["req"])))
    if len(x["rep"]) >= MIN_FRAME:
        lines.append("      %s  %s" % (decode_frame(x["rep"], sub), hexs(x["rep"])))
    elif len(x["req"]) >= MIN_FRAME and x["req"][1] != BROADCAST:
        lines.append("      (no reply)")
    return lines


def error_lines(t_us, payload, version=2, context=None):
    """Lines of an Error record: kind, module, detail, bytes and the request before it; the error is also kept in
    `context` for the grouped summary."""
    e = parse_error(payload, version)
    if e is None:
        return ["%14.6f  ! short error record" % (t_us / 1e6)]
    if context is not None:
        note_error_group(e, context)
    module = module_text(e["addr"], e["hw"], e["family"])
    lines = ["%14.6f  ! ERROR %s%s%s%s" % (e["t_us"] / 1e6, e["kind"], ("  module " + module) if module else "",
                                           detail_text(e), ("  bytes " + hexs(e["bytes"])) if e["bytes"] else "")]
    if e["req"]:
        text = decode_frame(e["req"], {}) if len(e["req"]) >= MIN_FRAME else "?"
        lines.append("      after %s  %s (ended %.6f)" % (text, hexs(e["req"]), e["req_end_us"] / 1e6))
    return lines


def note_error_group(e, context):
    """Adds error `e` to its group (kind, address, detail; a retry number does not split a group) in `context`."""
    key = (e["kind"], e["addr"], 0 if e["kind"] == "retry" else e["detail"])
    groups = context.setdefault("error_groups", {})
    g = groups.get(key)
    if g is None:
        g = groups[key] = {"count": 0, "first_us": e["t_us"], "detail": 0}
    g["count"] += 1
    g["last_us"] = e["t_us"]
    g["hw"], g["family"] = e["hw"], e["family"]
    g["detail"] = max(g["detail"], e["detail"]) if e["kind"] == "retry" else e["detail"]


def module_and_error_lines(context):
    """The module table (last ModuleStats set) and the error groups of the files read."""
    lines = []
    modules = context.get("modules")
    if modules:
        lines.append("# modules: address type | SN | polls replies missed retries other")
        for addr in sorted(modules):
            m = modules[addr]
            lines.append("#  %s | %s | %d %d %d %d %d" % (
                module_text(addr, m["hw"], m["family"]), "-" if m["sn"] is None else m["sn"], m["polls"],
                m["replies"], m["missed"], m["retries"], m["errors"]))
    groups = context.get("error_groups")
    if groups:
        lines.append("# error groups (latest first): kind | module | detail | count | first-last s")
        for key, g in sorted(groups.items(), key=lambda kv: -kv[1]["last_us"]):
            e = {"kind": key[0], "detail": g["detail"]}
            lines.append("#  %s | %s |%s | %d | %.3f-%.3f" % (key[0], module_text(key[1], g["hw"], g["family"]) or "-",
                                                             detail_text(e), g["count"], g["first_us"] / 1e6,
                                                             g["last_us"] / 1e6))
    return lines


def summary_lines(context):
    """The catalogue (last KeyStats set) and the error counts (last ErrorStats) of the files read, or none."""
    lines = []
    keys = context.get("keys")
    if keys:
        lines.append("# catalogue: %d keys" % len(keys))
        for key_id in sorted(keys):
            k = keys[key_id]
            lines.append("#  %4d  %8d x  %d ex  %.3f-%.3f s  %s%s" % (
                key_id, k["seen"], k["examples"], k["first_us"] / 1e6, k["last_us"] / 1e6, key_text(k),
                ("  addr " + ",".join(str(a) for a in k["addresses"])) if k["addresses"] else ""))
    stats = context.get("error_stats")
    if stats:
        errors = ", ".join("%s %d" % (n, v) for n, v in stats["errors"].items() if v) or "none"
        lines.append("# errors: %s; transactions %d, keys %d, catalogue overflow %d" % (
            errors, stats["transactions"], stats["keys"], stats["overflow"]))
    return lines + module_and_error_lines(context)


def note_stats(rtype, payload, context):
    """Keeps a KeyStats or ErrorStats record in `context` (a later set replaces the earlier values)."""
    if rtype == KEY_STATS:
        k = parse_key_stats(payload)
        if k is not None:
            context.setdefault("keys", {})[k["id"]] = k
    elif rtype == ERROR_STATS:
        stats = parse_error_stats(payload)
        if stats is not None:
            context["error_stats"] = stats
    elif rtype == MODULE_STATS:
        m = parse_module_stats(payload)
        if m is not None:
            context.setdefault("modules", {})[m["addr"]] = m


def frame_lines_v2(header, t_us, flags, payload, context, raw):
    """Output lines of a format 2 Frame record (one part)."""
    start = max(0.0, t_us - len(payload) * char_us(header))
    wall = wall_text(header, t_us)
    head = "%14.6f  %s%sstart~%.6f  len %3d  %-8s %s" % (
        t_us / 1e6, wall, "  " if wall else "", start / 1e6, len(payload), flag_text_v2(flags), hexs(payload))
    if raw:
        return [head]
    return [head, "      %s" % frame_text_v2(flags, payload, context)]


def other_lines_v2(rtype, t_us, payload, context, version=2):
    """Lines of the analysis records of format 2 and 3 (the stats records print nothing, they are kept for the
    summary)."""
    if rtype == TRANSACTION:
        return transaction_lines(t_us, payload)
    if rtype == ERROR:
        return error_lines(t_us, payload, version, context)
    note_stats(rtype, payload, context)
    return []


class Stats:
    """Per address counters of a capture: requests by code, replies (records, ACK, NACK, SEEK replies), requests
    without a reply (a STATUS is then followed by a retry or the next address; RESET never has one), reply latency
    (request end to reply start, only for a reply in its own record; in one record the gap was under the sniffer
    gap), poll period and split replies."""

    def __init__(self):
        """Empty counters."""
        self.req = collections.defaultdict(collections.Counter)
        self.rep = collections.defaultdict(collections.Counter)
        self.latency = collections.defaultdict(list)
        self.pause = collections.defaultdict(list)
        self.polls = collections.defaultdict(list)
        self.other = collections.Counter()
        self.pending = None
        self.t_first = self.t_last = None

    def master(self, part, rec):
        """A master frame: count it, close an unanswered STATUS, remember it for the reply."""
        data = part["bytes"]
        self.close_pending()
        addr, code = data[1], data[2]
        self.req[addr][REQUEST_NAMES.get(code, "code_%02X" % code)] += 1
        if code == 0x04:
            self.polls[addr].append(part["start"])
        self.pending = (addr, code, part["end"], rec)

    def close_pending(self):
        """The request before the next master frame got no reply."""
        if self.pending is not None:
            if self.pending[1] not in (0x07, 0x08):  # RESET has no reply, SEEK replies are counted on their own
                self.rep[self.pending[0]]["no reply"] += 1
            self.pending = None

    def reply(self, part, rec):
        """A module reply: kind and latency of the pending request."""
        if self.pending is None:
            self.other["reply without request"] += 1
            return
        addr, code, end, req_rec = self.pending
        if code == 0x08:
            self.rep[addr]["SEEK reply"] += 1  # every unaddressed module answers one SEEK
            return
        length = part["bytes"][2]
        self.rep[addr]["NACK" if length == 0 else "ACK" if length == 1 else "data"] += 1
        if req_rec == rec and part["pause_us"] is None:
            self.rep[addr]["in request record"] += 1
        else:
            self.latency[addr].append(part["start"] - end)
        if part["pause_us"] is not None:
            self.pause[addr].append(part["pause_us"])
        self.pending = None

    def add(self, parts, rec):
        """Counts the frames of one record."""
        for part in parts:
            data = part["bytes"]
            if part["kind"] in ("partial", "unknown"):
                if part["kind"] == "unknown":
                    self.other["unknown bytes"] += 1
                continue
            if part["kind"] == "bad-xor":
                self.other["bad xor"] += 1
                continue
            if self.t_first is None:
                self.t_first = part["start"]
            self.t_last = part["end"]
            if data[1] == MASTER_ADDR:
                self.reply(part, rec)
            elif data[1] == BROADCAST and data[2] == DL_EVENT:
                self.other["DL_EVENT"] += 1
            else:
                self.master(part, rec)

    def lines(self):
        """The statistics table as text lines."""
        def q(values, scale):
            """min/median/p95/max of `values` × `scale`, or "-"."""
            if not values:
                return "-"
            v = sorted(values)
            return "%.0f/%.0f/%.0f/%.0f" % tuple(x * scale for x in (v[0], v[len(v) // 2], v[int(len(v) * 0.95)],
                                                                     v[-1]))
        self.close_pending()
        out = ["# %.3f s of frames, %s" % (((self.t_last or 0) - (self.t_first or 0)) / 1e6,
                                          ", ".join("%s %d" % kv for kv in sorted(self.other.items())) or "-"),
               "# addr  requests | replies | latency us min/med/p95/max | poll period ms min/med/max | "
               "split replies, pause us min/med/p95/max"]
        for addr in sorted(set(self.req) | set(self.rep)):
            polls = self.polls[addr]
            period = [b - a for a, b in zip(polls, polls[1:])]
            per = "-" if not period else "%.1f/%.1f/%.1f" % (min(period) / 1e3, sorted(period)[len(period) // 2] / 1e3,
                                                           max(period) / 1e3)
            out.append("%5d  %s | %s | %s | %s | %d %s" % (
                addr, ", ".join("%s %d" % kv for kv in sorted(self.req[addr].items())),
                ", ".join("%s %d" % kv for kv in sorted(self.rep[addr].items())) or "-",
                q(self.latency[addr], 1), per, len(self.pause[addr]), q(self.pause[addr], 1)))
        return out


def stats_file(data, stats, context):
    """Adds the frames of one capture file to `stats` (the partial frame carry runs across files in `context`); a
    format 2 file adds its parts as they are and keeps its catalogue and error counts for the summary."""
    counter = {"rec": context.get("rec", 0)}

    def on_frame(hdr, t_us, flags, payload):
        """Counts one frame record."""
        counter["rec"] += 1
        if hdr.get("version", 1) >= 2:
            start = t_us - len(payload) * char_us(hdr)
            part = {"bytes": payload, "kind": part_kind_v2(flags), "end": t_us, "start": start, "pause_us": None}
            stats.add([part], counter["rec"])
            return
        stats.add(record_parts(hdr, t_us, payload, context), counter["rec"])

    def on_other(hdr, rtype, _t_us, payload):
        """Keeps the stats records and the error groups of a format 2 or 3 file."""
        if hdr.get("version", 1) >= 2:
            note_stats(rtype, payload, context)
            if rtype == ERROR:
                e = parse_error(payload, hdr["version"])
                if e is not None:
                    note_error_group(e, context)

    walk_file(data, context, on_frame, on_other)
    context["rec"] = counter["rec"]


def main(argv):
    """Command line: decodes every file given, in the order given; exit 1 when a file cannot be read."""
    parser = argparse.ArgumentParser(description="Decode TF-Bus sniffer capture files.")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--raw", action="store_true", help="hex dump only, no TF-Bus decoding")
    mode.add_argument("--stats", action="store_true", help="per address statistics instead of the frame list")
    parser.add_argument("files", nargs="+")
    args = parser.parse_args(argv)
    context, status, stats = {}, 0, Stats()
    for path in args.files:
        try:
            with open(path, "rb") as f:
                data = f.read()
            if args.stats:
                stats_file(data, stats, context)
                continue
            lines = decode_file(data, args.raw, context)
        except (OSError, FormatError) as exc:
            sys.stderr.write("%s: %s\n" % (path, exc))
            status = 1
            continue
        sys.stdout.write("\n".join(lines) + "\n")
    if args.stats:
        sys.stdout.write("\n".join(stats.lines()) + "\n")
    summary = summary_lines(context)
    if summary and not args.raw:
        sys.stdout.write("\n".join(summary) + "\n")
    return status


# Record line of the --raw output: `<t> [<wall>] start~<t> len <n> <flags> <hex…>` (groups: time, len, flags, bytes);
# read back by the vector generators make_vectors.py and make_sp_vectors.py.
RECORD = re.compile(r"^\s*(\d+\.\d+)\s+(?:\S+\s+)?start~\d+\.\d+\s+len\s+(\d+)\s+(\S+)\s+((?:[0-9A-F]{2}\s*)+)$")


class BadRecord(Exception):
    """A record with line error flags or a byte count that differs from its `len` (message: time and file)."""


def records(root, paths, start, end, strict):
    """(time ms, bytes) of every frame record of the capture files `paths` (relative to `root`, decoded in this
    order with --raw in a child process) whose time t is start <= t < end.  With `strict` a record with line error
    flags or a wrong byte count raises BadRecord; without it every record is kept as read."""
    out = []
    for path in paths:
        text = subprocess.run([sys.executable, "-I", os.path.abspath(__file__), "--raw", os.path.join(root, path)],
                              check=True, capture_output=True, text=True).stdout
        for line in text.splitlines():
            m = RECORD.match(line)
            if not m:
                continue
            t = float(m.group(1))
            if not start <= t < end:
                continue
            data = bytes.fromhex(m.group(4))
            if strict and (m.group(3) != "-" or len(data) != int(m.group(2))):
                raise BadRecord("bad record at t=%s in %s" % (m.group(1), path))
            out.append((round(t * 1000), data))
    return out


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
