# TF-Bus PC master (`tools/tfbus-master/`)

A PC that plays the CLU on the **bench bus** (the TF-Bus design notes §8.2, `docs/testy.md` 167): it drives a
USB-RS485 adapter with the CLU's frames and timing and checks the replies of the panel's tfbus image. **Never connect
it to the house bus.**

A tfbus image transmits only for a module type whose model it has (0.5.21: SMART_PANEL_FM_4 on the Touch-LCD-4.3,
`docs/testy.md` 172); any other type only listens, so every sequence gets no reply from it (the receive-only check of
testy 167).

## Requirements

- Python 3 and `pyserial` (`pip install pyserial`); the tests need neither the adapter nor pyserial.
- A USB-RS485 adapter on the bench pair (A, B, GND common with the panel and the sniffer board; termination at the
  two ends only).

## Commands

```
python3 tools/tfbus-master/master.py --port /dev/ttyUSB0 [--baud 115200] [--type din_mini] <sequence>
```

`--type` is the module type of the panel (`smartpanel`, `io_din8`, `din_mini`; the `tfbus_module` setting); the
expected replies follow it.

| Sequence | What it sends (CLU timing, `docs/tf-bus/README.md` §4, §8) |
|---|---|
| `discovery` | RESET, 230 ms, SEEK, 1016 ms of SEEK replies, SETLOCADDR per reply (addresses from 1), SEEK again until a round is empty (at most 3 rounds), GET_VER of every addressed module |
| `restart --module SN:addr [--module …] [--polls N]` | RESET, 4.06 s silence, FORCEASK (repeated 20 ms later until one clean ACK, at most 3 sends), broadcast SETLOCADDR per module in address order, then N STATUS polls |
| `poll --addr A [--addr …] [--polls N]` | STATUS round robin, each address every 131 ms; a missing or bad reply is retried 21 ms later, then every 33 ms, at most 3 retries |
| `replay FILE [--window START END] [--addr N] [--sn-map OLD:NEW] [--compare]` | the master frames of a decoded capture (`python3 tools/tfbus-sniff/decode.py c000013.bin > FILE`) with their recorded gaps (gaps above 5 s shortened); `--window`: only capture seconds START ≤ t < END; `--addr`: only frames to address N and broadcast; `--sn-map`: the SN OLD in SETLOCADDR and 0x03 frames (and their recorded replies) becomes NEW, XOR recomputed (the bench panel has its own SN); `--compare`: each reply against the recorded one (the module frame after the request in the same record, or the first frame of the next record within 20 ms; none = silence expected) |

Checks: every reply is split into frames; the XOR, and the expected ACK, SEEK reply, GET_VER reply or 1-Wire hub
record of the type (the bytes of the `lib/tfbus` test vectors V3, V10, V11, V13). The tool prints counters
(`status_ok`, `status_retries`, `forceask_sent`, `seek_reply_ok`, `get_ver_ok`, …) and the first 20 failures; the
exit code is 1 when anything failed.

## Timing

The PC cannot time sub-millisecond replies through USB (adapter latency 1–16 ms). The reply start is measured by the
sniffer board on the same pair: `python3 tools/tfbus-sniff/decode.py --stats <capture>` (reply-start column,
`docs/tf-bus/README.md` §7). The panel's own statistics (`GET /api/tfbus` `latency_us`) are a second source.

## Tests

```
python3 -I -m unittest discover -s tools/tfbus-master -p 'test_*.py'
```

Frame building and the expected replies against the test vectors, the reply split, and the four sequences against a
fake adapter and a fake clock.

## Replay compare (`--compare`)

Counters `compare_equal`, `compare_excluded_<name>`; every other reply is a failure with the request, the recorded and
the received bytes. A SmartPanel block A is compared without its sensor bytes 4–7 and 11–12 and the unused bytes 8–9.
The exclusions of the TF-Bus design notes §8.1 (the same as the native replay `test_tfbus_smartpanel_replay`):

| Name | Excluded |
|---|---|
| `get_ver_seek` | GET_VER and SEEK replies (the house panels report 6.1.8 / fwApiVer 6, the tfbus image 7.0.6 / 7, Q12) |
| `thermostat` | 0x31 sub 0x13 and block C type 3 replies (6.1.8 reads single features, 7.0.6 the group 0xFE, Z-810) |
| `sensor_values` | a recorded block A with sensor data only, answered by an ACK or by sensor data only (operator values, A-116) |

Example (the V41 restart window of the house panel, SN 250006139 at address 5, on a bench panel with SN 575056320):

```
python3 tools/tfbus-sniff/decode.py docs/tf-bus/seria1/c000013.bin > /tmp/c13.txt
python3 tools/tfbus-master/master.py --port /dev/ttyUSB0 --type smartpanel replay /tmp/c13.txt \
    --window 1137.0 1149.0 --addr 5 --sn-map 250006139:575056320 --compare
```
