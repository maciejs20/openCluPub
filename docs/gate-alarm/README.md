# CLU_GATE_ALARM identity fed from beWave MQTT

Status: implemented in 1.20.0 (native tests and builds only; not checked with OM or a hub).

A separate openClu firmware image (class `gatealarm`) presents itself to Object Manager as a GATE ALARM gateway
(hwType 0x12, hwVer 2, fwType 2, fwApiVer 0x578, firmware 1.4.2-2346). Like every GATE it is a CLU without modules:
it runs Lua scripts and events and has user features. It offers the Satel part of the gateway (Satel, SatelZone,
SatelInput, SatelOutput) and the GATE Timer; the Jablotron objects exist as stubs. Where the real gateway talks to a
Satel Integra panel through an ETHM-1 module, openClu takes the state from the native MQTT mode of a beWave alarm
hub and sends commands back the same way. The device finds the hub's objects in the retained MQTT messages, assigns
the `Nr` numbers itself and shows the resulting table on its web page, so the user knows which `Nr` to type in
Object Manager. The specification is [alarm.md](alarm.md); the operator's decisions D1–D13 are in its chapter 10.

## Sources

The interface XML files lie outside the repository, in the Object Manager 1.13.1 installation, directory
`configuration/com.grenton.om/device-interfaces/`. The manual is "Grenton 2 – User Manual", chapter XIII
(`docs/non-free/manual/grenton2-user-manual-en.md`). Both are copyrighted: `alarm.md` describes them in its own
words and copies no sentence or table. The GATE ALARM firmware images (`docs/non-free/all-firmware/
CLU_GATE_ALARM-18-2-2-*.fw`) are encrypted and were not analysed.

| Tag | Source |
|---|---|
| `A578` | `clu_GATE_ALARM_ft00000002_fv00000578_ht00000012_hv00000002.xml` (current) |
| `A3e8`, `A44c`, `A456`, `A514` | the same file for fwApiVer 0x3e8, 0x44c, 0x456, 0x514 (older versions) |
| `SAT` | `object_satel_v1.xml` (Satel, class 103) |
| `SZ` | `object_satel_zone_v1.xml` (SatelZone, class 100) |
| `SI` | `object_satel_input_v1.xml` (SatelInput, class 101) |
| `SO` | `object_satel_output_v1.xml` (SatelOutput, class 102) |
| `TMR2` | `object_gate_timer_v2.xml` (GATE Timer, class 6) |
| `JAB` | `object_jablotron*_v1.xml` (Jablotron 150, JablotronSection 151, JablotronOutput 152, JablotronDevice 153) |
| `FWJ` | `docs/non-free/all-firmware/CLU_GATE_ALARM-18-2-2-1.4.2-2346.json` (metadata of the newest image) |
| `M` | user manual, chapter XIII |
| `BW` | beWave hub in MQTT mode, observed on a live system on 2026-11-22 (message capture and command tests) |
| `GM` | the GATE MODBUS specification [../gate-modbus/modbus.md](../gate-modbus/modbus.md) |

The `BW` capture is not in the repository: it holds names of a real installation. `alarm.md` uses neutral
examples only (`<P>`, `devices/12`, profile "Night").

## How to read `alarm.md`

- A reference `[SZ:Nr/1]` means the element `Nr` with index 1 in the file tagged `SZ`; `setN` and `execN` are the
  set or execute method with index N, `evN` the event with address N. `[A578:objects]` and `[A578:options]` point
  to a whole XML section. `[M]` is the manual, `[BW]` the live observation.
- A sentence without the word *hypothesis* states what the source says. *Hypothesis* marks our interpretation.
  **Undetermined** means no source says it; only a test on a real GATE ALARM (or, for beWave, on the hub) can
  settle it. Each such point says what openClu does.
- Chapter 2 maps every OM object element to its beWave source or command. Chapter 6 states why the existing MQTT
  receive path cannot carry the hub traffic and what replaces it. Chapter 8 lists the deviations this
  identity adds to `docs/odstepstwa.md` (accepted op. 2026-11-22); they are entered there with the implementation.
- Chapter 10 records the decisions D1–D13 with the chosen option (`op. 2026-11-22`) and the options not taken.
  Chapter 11 lists the open questions.

## Open questions (summary)

| Topic | Chapter |
|---|---|
| UDP answers, first line of `config.txt` of a real GATE ALARM; checks Object Manager makes before it accepts it | 1 |
| `LastError` codes beyond 0 and 1, whether `OnArm` fires on an arm from outside; persistent user features | 1, 5 |
| beWave: device ids after re-enrolment, an acknowledgement or error topic, payloads for arming with bypasses | 3, 4 |
| beWave: end of the retained snapshot, unknown `input_state`, `violation` or `arming_status` values | 2, 3 |
| beWave: disarm of a non-active profile, scene `sn` after a rename, order of stale retained duplicates | 2, 3 |
| beWave: button versus condition scenes, virtual output switched on an alarm | 2, 10 |
