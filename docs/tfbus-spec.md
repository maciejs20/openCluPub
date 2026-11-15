# Firmware variant `tfbus` – openClu as a TF-Bus module (technical specification)

Status: draft for the operator, 2026-10-23 (main 0.5.18); stages 1a–1d-3 built since (§9). Verified against the CLU
code on 2026-10-25 (change log at the end). Sources cited as `file:function` or `file §`. Marks used in this file:

- **CONFIRMED**: two or more independent sources agree. This includes two module code bases, or module code plus
  CLU code.
- **FROM SOURCES ONLY**: read in one source (module or CLU code), never seen on a wire.
- **NEEDS CAPTURE**: open until the TF-Bus sniffer (the sniffer description (removed with the sniffer in 0.16.0)) records a real bus.
- **hypothesis**: our inference.
- **C** / **H** (sections written in the 2026-10-25 verification): C = read in the CLU asm or in a capture
  (certain), H = hypothesis (hipoteza). Every control-flow statement about the CLU was read in the asm of the dump,
  not in the `code/*.c` source lines, which lose `else`, `return` and `case` labels
  (`docs/clu-firmware/verification/10-decompiler-pitfalls.md` on op/decomp-audit).

Main sources (cited by their short name below):

| Short name | File |
|---|---|
| TF2 | `docs/module-firmware/reference/tfbus2-protocol.md` |
| IO8 | `docs/module-firmware/reference/io-module-din-8.md` |
| DFM | `docs/module-firmware/reference/digital-in-fm.md` |
| SPP | `docs/smartpanel-firmware/reference/tfbus-protocol.md` |
| DISC | `docs/clu-firmware/reference/discovery-tfbus-wifi.md` (CLU 5.13.02 master side) |
| HWA | `docs/module-firmware/hardware-architecture.md` |
| CONC | `docs/module-firmware/conclusions.md` |
| CLU code | `docs/non-free/clu-firmware/code/topics/zwave-tfbus.c`, `docs/non-free/clu-firmware/code/objects/smartpanel.c` (source lines only; control flow from DUMP) |
| DUMP | `docs/non-free/clu-firmware/dump/dump_CLU_ZWAVE_2-19-1-3-5.13.02-2419` (IAR listing with asm; "dump N" = line N) |
| N12 | `docs/non-free/clu-firmware/CLU-versionHistory-for-SRC/CLU_ZWAVE_2-19-1-3-5.15.12-2607.named.c` (CLU 5.15.12 export, Ghidra C; "N12:N" = line N; not the production version) |
| N24 | `docs/non-free/clu-firmware/CLU-versionHistory-for-SRC/CLU_ZWAVE_2-19-1-3-5.15.24-2635.annotated.c` + `.recovered.c` (production CLU 5.15.24, Ghidra C, flow not asm-checked; "ann:N" = line N of `annotated.c`, search rules `docs/clu-firmware/changes/annotations.md`) |
| CAP | `docs/tf-bus/README.md` (house-bus captures of CLU 5.15.24, series 1, 2, 4, 5) |

**5.13.02 vs 5.15.24:** the house CLU runs 5.15.24 (operator 2026-10-25: production runs 5.15.24; OM read
`FirmwareVersion` `05.15.24-2635` on 2026-10-08, `docs/grenton-pomiary.md` P-19b), so N24 is the production
reference and every capture (CAP) is 5.15.24; earlier text of this spec that named 5.15.12 as production was
corrected on 2026-10-25. The TF-Bus core (`TFBus_DoTaskSendStage`, `TFBus_DoTaskReceiveStage`, `TFBus_ModulePoll`,
`TFBus_KillModule`) exists only in the recovered part of N24 (ann:152724-153600): its constants match DUMP, its flow
is Ghidra's and not asm-checked (Z-835), so the control flow of these rules is read in DUMP and checked against CAP.
The record handlers (`TFBus_2_0_ActionDIN`, `_ActionDOUT`, `_ActionAin`, `_Action_one_wire_value`,
`_Action_state_report`), openClu status dispatch (`TFBus_ActionPanel` ann:151948), the 1-Wire discovery store
(ann:152380), the SmartPanel object requests (`page_object_command` ann:140134) and `TFBus_SendReqItem` (ann:151210)
were re-read in N24 on 2026-10-25 (results in §2.2, §3.4, §3.5, §4.1.3, §4.3.2). N12 (5.15.12; its core is unmatched,
N12:188206-188220) stays cited as a code source where it was read. Changed TF-Bus functions between the versions:
`docs/clu-firmware/changes/CHANGE-AREAS.md` (5.12.01 → 5.15.12: `TFBus_SendReqItem`, openClu commands,
`TFBus_ver_request`, update code; then the 5.15.12 → 5.15.24 steps).

No non-free code is copied here; behaviour only.

## 1. Scope and variant definition

### 1.1 What `tfbus` is

openClu is a **TF-Bus end device (slave)** on the RS-485 bus of a real Grenton CLU. To the CLU and to Object
Manager (OM) it is one original module, with the same identity, frames, timing class and behaviour. The modules are
taken in the operator's order:

| # | Operator name | Grenton module | hwType / fwType / fwApiVer | OM interface |
|---|---|---|---|---|
| 1 | SmartPanel over TF-Bus | `SMART_PANEL_FM_4`, firmware 7.0.6-2345 | 0x03 / 0x03 / 0x07 | `module_SMART_PANEL_FM_4_fv07_03.xml` |
| 2 | IO8 | **`IO_MODULE_DIN_8`** (8 DIN, 8 DOUT, PowerSupplyVoltage) | 0x1E / 0x02 / 0x02 | `module_2_0_IO_MODULE_DIN_8_fv02_02.xml` |
| 3 | mini digital IN 2 | **`DIGITAL_INPUT_MINI_FM`** (2 DIN, PowerSupplyVoltage, 1-Wire hub) | 0x37 / 0x02 / 0x01 | `module_2_0_DIGITAL_INPUT_MINI_FM_fv01_02.xml` |

**Module identification and evidence:**

- **"IO8" = `IO_MODULE_DIN_8` (hwType 0x1E).**
  - The project's module docs use "IO8" as the short name of IO_MODULE_DIN_8 throughout (IO8 title, TF2
    "Sources", CONC §1 "IO8 / IO_MODULE_FM" kept apart).
  - Its OM interface has exactly 8 DIN and 8 DOUT.
  - `IO_MODULE_FM` is a different module. Its OM name is `RELAY_FM`, hwType 0x1F, with 2 DIN and 2 DOUT (DISC §5.1,
    CONC §4).
  - The operator's production installation has a 0x1E module (DISC §5.1, config.txt of CLU220000001). A real
    IO_MODULE_DIN_8 reports hwVer 1 and fwVer 2.0.2 (`docs/grenton.md` F-08).
  - The operator already named this same pair of modules as the target set on 2026-10-16: "one IO_MODULE_DIN_8, one
    DIGITAL_INPUT_MINI" (`docs/odstepstwa.md` A-59, A-105).
- **"mini digital IN 2" = `DIGITAL_INPUT_MINI_FM` (hwType 0x37, "DIN×2").**
  - Its OM interface has 2 DIN and PowerSupplyVoltage. Its XML equals the DIGITAL_IN_FM XML except for typeId and
    the DIN count (DFM §7).
  - Production module SN 100000006 reports hwVer 2, fw 2/1, fwVer `1.1.10` (`docs/grenton.md` F-83).
  - In production it is the hub of the 1-Wire sensors (`docs/api.md` ONE_WIRE `hub`, `docs/targets.md` KC868 fixed
    set).
  - **Caveat:** the 1.1.10 image is not available. The behaviour comes from **DIGITAL_IN_FM 1.1.4**, the stand-in
    (DFM, Z-505). `DIGITAL_IN_FM` (0x33, 4 DIN) is not the operator's module.
- No operator question is needed for the identification. The deviations that follow from the stand-in are in §7 and
  Q15.

### 1.2 What the variant drops

The CLU itself runs the project logic. The original modules have no Lua, no OM project, no UDP, no telnet and no
discovery on IP (TF2, IO8, DFM, SPP: the only interface is RS-485). So `tfbus` compiles all of the following out:

| Area | full (S3 + PSRAM) | lite (ESP32, no PSRAM) | tfbus |
|---|---|---|---|
| Lua VM, `om.lua` / user.lua, CLU objects (`src/grenton/script/`) | yes | – (static om.lua engine `src/grenton/lite/`) | **out** |
| Static engine (`clu_static_*`) | – | yes | **out** |
| CLU UDP 1234 (discovery, `req:`/`resp:`, AES), TFTP, port 24 telnet, config.txt/CONFIG.JSON, clientReport | yes | yes | **out** |
| Module emulation for a CLU we are (`lib/modules/grenton_devices`, plugins binding modules to pins/MQTT) | yes | yes (fixed set) | **out** (replaced by the slave module model) |
| MQTT, Modbus gate, plugin host, 1-Wire plugin as data source | yes | yes | **out** (1-Wire reused only as the MINI hub driver, §4.3) |
| Ethernet | per board | yes (KC868-A8) | **out** (operator: this device class has no Ethernet) |
| Wi-Fi STA/AP, web page, JSON API, settings, OTA, log, supervisor | yes | Ethernet instead | **yes** (configuration and monitoring only) |
| Display / LVGL | per board | – | only for the SmartPanel module on a display board |
| TF-Bus slave (`src/tfbus/`, `lib/tfbus/*`) | – | – | **yes** |

Rules that stay:

- **G6:** settings fields and JSON API are identical wherever a feature exists. Settings of absent features
  (Grenton identity, MQTT, …) stay in the struct and JSON, but their routes and forms are not registered or shown.
- **Operator rule 2026-10-23:** unused code is never in flash or RAM. Every excluded area above is removed by
  `scripts/build/features.py` entries, never by run-time `if`s.

### 1.3 How the variant is expressed in the build (decided, operator 2026-10-23, Q1)

Operator: "the same way as the lite/full flags: every board can have lite, full and tfbus. Boards without PSRAM can
have only lite and tfbus. If a board has no native RS485, the tfbus version needs an external converter."

**Today:**

- Each board has one feature set (`kFeatures`).
- `bin_layout.py` derives the image class from it: `full` with `Features::lua`, otherwise `lite`.
- So there is one class per board.

**Design (built in stage 1a):**

- **Firmware class enum** `board_model::Firmware { Full, Lite, Tfbus }`.
- **One feature set per class.** A board spec holds one feature set for each class it offers, named
  `kFeatures_full`, `kFeatures_lite` and `kFeatures_tfbus`. Each block is positional with the full field count, like
  `kFeatures` today. A board without PSRAM offers no `full` (validated).
- **Variant field.** The module variant `Variant` (`kVariant_<id>`, picked by the existing `-DOPENCLU_VARIANT=<id>`)
  gains a `Firmware firmware` field.
  - A board lists one variant per class it builds, e.g. `kVariant_n16r8` (Full) and `kVariant_n16r8_tfbus` (Tfbus).
  - Partition sizes may differ per class. That is a legitimate variant fact.
  - `board_select.h` picks the feature set of `kVariant.firmware`.
  - `board::kFeatures` keeps its name and meaning: the features of the image being built.
- **No new macro.** The env selects the class only through `OPENCLU_VARIANT`, whose value `check_targets.py` already
  checks against the spec. The 2026-10-23 rule ("variant build flags only in `*-sniff` envs") stays: the variant
  selector is the allowed mechanism. `docs/architektura.md` says so in stage 1a.
- **Image class in `bin_layout.py`** = `kVariant.firmware` (`full` / `lite` / `tfbus`), no longer `Features::lua`.
  The images land in `bin/tfbus/<env>/`.
- **Env names:** `<board env prefix>-<variant id with "_" as "-">`, e.g. `waveshare-s3-rs485can-n16r8-tfbus`
  (`-DOPENCLU_VARIANT=n16r8_tfbus`).
- **New `Features` fields:**
  - `clu`: the whole CLU emulation (`src/grenton/`, `lib/clu/*`, `lib/proto/grenton_*`, telnet, TFTP, the plugin
    host);
  - `tfbus_slave`;
  - `mqtt`.
- **Field values per class:**

  | Field | full / lite sets | tfbus set |
  |---|---|---|
  | `clu` | true | false |
  | `tfbus_slave` | false | true |
  | `mqtt` | as today | false |

- **RS-485 of the tfbus class** is a board fact in the new `kTfbus` block: UART unit, TX, RX, DE.
  - On a board with a native transceiver these are its pins.
  - On a board without one they are the pins of the **external converter** the tfbus build expects.

    | Board | Native RS-485 | `kTfbus` pins |
    |---|---|---|
    | KC868-A8 | no | the converter's pins |
    | DevKitC | no | the converter's pins: the default UART1 17/18, DE 16 |

    Both are still to be chosen in the board files.
- **First tfbus env:** `waveshare-s3-rs485can-n16r8-tfbus` (native RS-485, UART1 TX 17 / RX 18 / DE 21, bench board).

## 2. Physical and link layer

| # | Item | Value | Status | Source |
|---|---|---|---|---|
| L1 | Medium | RS-485, half duplex, one master (CLU), modules are slaves | CONFIRMED | TF2 §1, SPP §1, DISC §2.1 |
| L2 | Wiring and supply | **Hypothesis:** 4 wires (A, B, +24 V, GND). The FM modules are powered from the bus: their PowerSupplyVoltage reads 23.88–24.35 V in production (DFM §3.2, IO8 §3.4). No source in the repo states the pinout | hypothesis, Q9 | – |
| L3 | Line rate | 115200 baud, 8N1: 0 XOR errors and no framing or parity flag in 1365 s of the house bus. Module clocks are −0.8 … +0.6 % off (114 286 … 115 942) | **CONFIRMED (capture)** F-108, Z-804 closed | HWA §2.1, TF2 §1, `docs/tf-bus/README.md` |
| L4 | Direction | DE high = transmit; low in idle and from reset. IO8 keeps DE ≈ 1.6 characters after the last byte; DFM drops it ≈ 1 character early (hypothesis); SmartPanel waits for TX done, then flushes its own echo from the RX FIFO | FROM SOURCES ONLY | TF2 §1, DFM §2.1, SPP §1 (`tfb_send` 0xa278) |
| L5 | Own echo | An echo of a **reply** (addressed to 0x00) is dropped by every module parser. An echo of the module's **own 0xFF broadcast** (DL `F1`) is not: IO8 applies received F1 frames in DL mode, so an echoed event 2 would toggle twice. The SmartPanel avoids it by flushing its echo | FROM SOURCES ONLY | TF2 §2.1, IO8 §4.2, SPP §1 |
| L6 | Master frame | `AA addr code payload[n] XOR`. No length byte: `n` is fixed per code. Record frames (0xF0; DFM also 0x10) carry `dataCount` in byte 3. XOR covers every earlier byte, AA included. The CLU builds at most 28 payload bytes, so ≤ 32 B (`create_master_packet` `len < 29`, dump 347199); IO8/DFM drop frames > 30 B; the longest frames the CLU sends to our three types are 26 B (PANEL_30/31) and 11 B (one-record 0xF0) | CONFIRMED (module code + CLU `create_master_packet`) | TF2 §2.1, DISC §2.1 |
| L7 | Slave frame | `AA 00 L data[L-1] XOR`. ACK `AA 00 01 AB`, NACK `AA 00 00 AA`. L = 0/1 are reserved. At most 32 B (CLU `tfbus_frx_parse_frame`: frame length 3 + L must be < 33, else the buffer is dropped, dump 381865, **C**), so L ≤ 29; a module reply is at most 30 B (DFM `txbuf_add_record`/`txbuf_add_raw`: a part is added only while the frame stays < 31 B, 2026-10-24). The CLU parser drops 1 byte when byte 0 ≠ `AA` and 2 bytes when byte 1 ≠ 0x00 (dump 381806-381850, **C**), so module broadcasts (`AA FF F1 …`) and echoes of master frames never reach `TFBus_FrameAction` | CONFIRMED | TF2 §2.2, DISC §2.1 |
| L8 | Broadcast from a module | `AA FF F1 g_lo g_hi ev XOR`, only in Distributed Logic (DL) mode | CONFIRMED (IO8, DFM, SPP) | TF2 §6, SPP §6 |
| L9 | Addressing | 0xFF = broadcast, 1..66 = local address (CLU pool index + 1, `TFB_MODULES_COUNT` 66), 0x00 = master. A module dispatches frames to its own address **and 0xFF to its handlers**, which reply as they always do (IO8 `TfBus__dispatch` 0x3758) | CONFIRMED | DISC §2.1, §2.4; TF2 §2.1 |
| L10 | Length table | 22 codes known for framing (`07 02 08 2A 04 F9 FA FB FC FE FD 30 31 01 05 06 0A 26 27 16 0B F1`). Payload lengths: 02→5, 16→4, 26/27/F1/FD/FE→3, 30/31→22, FB→21, others 0. The SmartPanel's own table differs: 03→8, 11/12→1, 17/18→3 | CONFIRMED (IO8 and DFM code bases agree); SP table from SP code only | TF2 §2.1, SPP §2.1 |
| L11 | Parser resync | Drop bytes up to the next `AA`. A bad XOR shifts the buffer by one byte. IO8 has no inter-byte timeout; SP drops a half frame after 1000 ms; DFM needs `AA` followed by a byte ≠ `AA`. **Real frames have pauses inside them** (Z-808): dimmer replies with 0.65–2.2 ms gaps, one master STATUS cut by 9 + 4 ms (≈ 12 ms inside the frame) during a configuration upload, answered normally by the module; **series 5 (C, CAP §13.3):** four master STATUS frames split ≈ 175–190 ms after their first 2–3 bytes (CLU pauses, Z-809), each answered normally by the addressed SmartPanel, IO8 or dimmer. **CLU side (C):** no inter-byte time-out either; the CLU clears its parse buffer only at the start of each receive window (`tfbus_frx_reset_internal_ptr`, dump 354170, 382019), not the UART driver queue (`rs485_write` only waits for TX complete, `rs485_flush` dump 378091) | resync FROM SOURCES ONLY; pauses **CONFIRMED (capture)** Z-808 | TF2 §2.1, SPP §1, `docs/tf-bus/README.md` §5 |
| L12 | Reply latency of the originals | Parsed and answered **inside the UART ISR**. Reply start 0.30–0.43 ms after the request's XOR byte; dimmers up to 4.7 ms (series 5: 4.86 ms). **Series 5 (C, cause H, Z-928):** the types whose reply starts inside the request's UART chunk (< 0.35 ms: SmartPanel, touch panels, MINI, LED_RGBW_FM) lose the first 1–4 bytes of ≈ 3 in 100 000 replies and the CLU replays those polls; types starting at 0.30–0.43 ms (IO8, rollers, LED_RGBW_DIN, ANALOG_IN_DIN, IO_MODULE_FM) and the dimmers never did in 27.8 h | code CONFIRMED; time **CONFIRMED (capture)** F-109, Z-808 | TF2 §5, HWA §2.1, `docs/tf-bus/README.md` §4 |
| L13 | Master time-out, retries and detach | 20 ms (`TFB_REQ_TIME_OUT`), measured from the end of the request (the write waits for TX complete). No reply → the same frame again 21 ms later, further retries 33 ms apart, at most 3, then the next address (capture; a corrupted reply is retried the same way). The retry is a byte-for-byte replay of the last frame of any kind (STATUS, REQ_2_0, PANEL_31, FORCEASK, SETLOCADDR); after the 4th missed window of one transaction the module is detached. Full state machine in §2.2 | retries **CONFIRMED (capture)** F-110; replay and detach **C** (DUMP, §2.2), no detach seen in the capture. **Series 5 (C, CAP §13.3):** replays 21.0 / 33.0 ms; no fourth missed window in 27.8 h, although the dimmers were answered only at the third replay 131 × in 9.6 h; after a CLU pause the first replay came 1.11–1.13 s after the request (3 ×, Z-809) | DISC §2.4, F-037, F-110, §2.2 |
| L14 | Poll cycle and gap | STATUS round robin over addresses 1 → 24, one request in flight; each address every 131 ms with 24 modules; the next STATUS 3–7 ms after a reply (whole ms), 15.3–15.9 ms pause after address 24; no FORCE_GET_STATUS, PING or broadcast in steady state. CLU code: FORCE_GET_STATUS (0x0B) is sent only by a telnet shell command, PING (0x01) by no code path (§2.2) | **CONFIRMED (capture)** F-109; senders **C** (DUMP) | `docs/tf-bus/README.md` §4, §2.2 |
| L15 | Collisions | No collision handling on either side. SEEK replies are spread by a random delay. **Broadcasts answered by every module collide by design:** FORCEASK `AA FF 2A 7F` (CLU 5.13.02 code: once, at the first poll pass without anything to send, dump 353899; CLU 5.15.12 capture: not after an OM discovery, but first at every start of a configured CLU and repeated 20 ms later until one clean ACK, `docs/tf-bus/README.md` §8, §12; the repeat is the generic time-out replay of §2.2: collided ACKs fail the XOR, so no valid frame ends the window) is ACKed by IO8 (`proto_req_forceask` 0x22EE) and DFM (`proto_h_forceask` 0x2e0e); the SmartPanel does not answer it. SETLOCADDR is broadcast (`AA FF 02 SN …`) but only the module with that SN answers | CONFIRMED | DISC §2.3, TF2 §2.4, §3 |
| L16 | Line errors | Not handled by the modules (DFM). A frame with a framing error simply fails the XOR | FROM SOURCES ONLY | DFM §2.1 |

**What our link must do** (requirements):

- **R-L1:** 115200 8N1 (the rate is a setting until Z-804 is closed). ESP32 UART in `UART_MODE_RS485_HALF_DUPLEX`,
  with RTS as DE on boards with a DE pin. Collision detection off. Boards with automatic direction need no DE
  (Touch-LCD-4.3; KC868-A2v3 U8, Z-789).
  - In that mode the RTS (DE) release after the last stop bit is done by the UART ISR. This is better than DFM and
    within one character of IO8 (A-112, §7).
  - **Confirmed 2026-10-24 (ESP-IDF v5.4 source, read once):** `uart_enable_tx_write_fifo` (`uart.c` lines 978–991)
    sets RTS active (`uart_hal_set_rts(…, 0)`) and enables `UART_INTR_TX_DONE` on every TX FIFO write; the ISR's
    `UART_INTR_TX_DONE` branch (lines 1281–1300) waits for `uart_hal_is_tx_idle`, then resets the RX FIFO and
    releases RTS (`uart_hal_set_rts(…, 1)`); in RS-485 half-duplex mode `sw_rts = 1` drives the RTS pin low
    (`hal/esp32s3/include/hal/uart_ll.h` `uart_ll_set_mode_rs485_half_duplex`).
  - Because of this, DE is only safe while that ISR runs, see §5.4 risk 1.
- **R-L2:** a byte-wise parser with the master length table of the emulated module type (L10). Records are framed by
  byte 3. Resync as the emulated module does. The table and resync rule are per module type: SP vs TF-Bus 2.0.
  - **A frame ends by its header length and XOR, never by an idle gap** (Z-808, capture): no 3.5-character or other
    inter-byte time-out ends or drops a frame. A pause inside a frame is tolerated with no time limit of our own: the
    house CLU paused ≈ 175–190 ms inside a master STATUS (series 5, CAP §13.3; corrected 2026-11-02, the earlier
    figure "at least 13 ms" came from the 12 ms pause of series 1 and was too low). A half frame is dropped only
    by resync (a bad XOR, a new `AA` that cannot continue the frame) or by the emulated type's own limit (SP
    1000 ms; IO8 and DFM none).
- **R-L3:** answer **exactly as the emulated type's handler does**: every handled request to the own address or to
  0xFF is answered as the original answers it (e.g. FORCEASK broadcast → ACK on IO8 and MINI, nothing on SP; RESET
  broadcast → nothing).
  - Unsolicited frames are limited to the delayed SEEK reply and DL broadcasts.
  - **At most one reply per CLU request frame (C, §2.2):** the CLU takes the first valid `AA 00 …` frame of its
    window as the reply of the module it addressed, without any sender check, and leaves later bytes in its UART
    queue, where the next window parses them as the reply of the next request (another module). A second reply to
    one request therefore shifts the replies of the bus by one transaction. The CLU sends the IO8 and MINI types only
    one-record 0xF0 frames (§3.5), so the per-record replies of the original modules (TF2 §2.3) are always one reply.
  - A retried request (byte-equal replay, §2.2) is answered and applied again: there is no sequence number, and the
    originals re-apply it too (e.g. a replayed BLINK with mode 2 toggles once more). A replay is not tied to the
    21/33 ms rhythm: after a CLU pause it came 1.11–1.13 s after the request (series 5, 3 ×, CAP §13.3).
  - The expected FORCEASK collision is counted on the dashboard (`broadcast_replies`) and is not an error.
  - At most 32 B per frame. A transmit guard drops DE and stops the module if a transmission lasts longer than 32
    characters plus 1 ms (bus safety on the operator's house bus, A-119).
- **R-L4:** reply start ≤ 2 ms after the request's last byte at the 99.9th percentile, and never ≥ 15 ms
  (§5.4). The originals start 0.30–0.43 ms after the XOR byte, dimmers up to 4.7 ms (capture, L12); the CLU retries
  after 21 ms (L13).
  - **Hard CLU limit (C):** the whole reply, XOR byte included, must be received within the 20 ms window that starts
    after the request's TX complete (receive loop of 1 ms steps, ends at `waited_ms ≥ 20`, dump 354295-354310). A
    32-byte reply lasts 2.8 ms, so its start must be ≤ 17 ms; a reply that ends later is parsed in the next window as
    the reply of the next request (R-L3).
  - **Series 5 (C; cause H, Z-928):** the originals that answer inside the request's UART chunk (< 0.35 ms) lose
    the head of ≈ 3 in 100 000 replies (the CLU replays the poll); those starting at 0.30–0.43 ms never did. A start
    earlier than ≈ 0.3 ms is therefore no goal; the task path of A-122 (≈ 0.2–2 ms) is not worse than the originals.
  - Gaps inside our reply are allowed by the CLU (no inter-byte time-out, L11) as long as the reply ends in the
    window; the transmit guard (R-L3) keeps them short anyway.
- **R-L5:** ignore received bytes from the start of an own transmission until TX done plus one character, on every
  board (L5: no own F1 echo may reach the model). The TX done wait is bounded by the transmission limit at the
  configured line rate, rounded up to ms plus 1 ms (0.14.4); a wait that fails within the limit closes the
  transmission and counts `tx_wait_timeouts`, so blanking never stays on.
- **R-L6 (hardware):** DE must be low from power-on, before the firmware runs. On the Waveshare RS485-CAN, R22 pulls
  DE up (Z-778, Z-805). A tfbus openClu transmits, so that board is **not allowed on a live bus before the pull-down
  fix** (Q8). The firmware also drives DE low as its first step and keeps it with `gpio_hold_en` through restarts,
  as the sniffer does (Z-805). On a plain ESP32, choose a DE GPIO that is neither a strapping pin nor one that
  glitches at boot.

### 2.1 Bus-side facts of the candidate boards

| Board | Connector | Termination / bias | Isolation | Supply from a 24 V bus |
|---|---|---|---|---|
| Waveshare RS485-CAN | J6: A, B, SGND | 120 Ω on H2 (off by default); 4.7 kΩ bias on A (R27) and B (R24); 4.7 kΩ DE pull-up R22 (`HARDWARE.md` §5.6) | yes (B0505LS + π163E31) | 7–36 V input, so yes |
| Waveshare Touch-LCD-4.3 | HY2.0 2P: **A and B only, no GND** | 120 Ω on jumper J1 (`HARDWARE.md` ch. 2 connector table) | **no** | **no**: USB-C 5 V or a Li-ion cell only (`HARDWARE.md` ch. 2), so a DC-DC converter is needed |
| KC868-A2v3 | RS-485 terminals, U8 automatic direction (Z-789) | not documented in the repo | not documented | not documented |
| KC868-A8 | no transceiver | – | – | input range not stated in the repo |

Notes:

- A mid-bus node keeps its termination **off**. Extra bias resistors load the bus
  (sniffer removed in 0.16.0).
- Wiring (Q9 decided):
  - Every tfbus board is powered from the bus 24 V (through a 24 → 5 V converter where needed), with a common
    ground, termination off.
  - On the Touch-LCD-4.3 the ground reaches the board through the converter's supply ground, because its connector
    has only A/B.
  - It is not isolated: never connect its USB to a mains-powered PC while it is on the bus. Use a battery-powered
    computer or an isolated USB adapter for the console.
- **Hypothesis:** automatic-direction transceivers (Touch-LCD-4.3, A2v3 U8) actively drive only the 0 bits. The 1
  bits rely on the bus fail-safe bias, and whether a Grenton bus has fail-safe bias is unknown. Needs a bench check
  (`docs/testy.md` 171).

### 2.2 CLU transaction, retry, detach and re-attach (code-verified 2026-10-25)

What the module sees from the CLU's TF-Bus task, read in the asm of DUMP (5.13.02). The capture rows say where the
production 5.15.24 was seen to behave the same. The 5.15.24 export (N24, recovered part, Ghidra flow, not asm-checked)
has the same constants, re-read 2026-10-25: `TFBus_DoTaskSendStage` `errors < 3` → `rs485_replay` (ann:153282-153289),
else `DS_DETACHED` + `TFBus_KillModule` (ann:153299); `TFBus_DoTaskReceiveStage` 1 ms steps, SEEK window `< 0x3f7`
(1015 ms), else 20 ms (ann:153464, 153471), SEEK without data ends the discovery (mode 5, ann:153495-153497);
`TFBus_ModulePoll` 3000 ms ban, uptime > 59 999 ms, `errors > 4` (ann:152746-152747); `TFBus_KillModule`
ann:152796. The rules below are therefore taken as valid for production: constants **C** (5.15.24), control flow
**C** for 5.13.02 (asm) and **H** for 5.15.24 until its asm is read (Z-835). Differences of 5.15.x: the task is created
once and switched by mode mails, an idle mode 5 replaces
`_task_block()`; telnet `forceAsk` sends FORCE_GET_STATUS 0x0B; a new 2.0 status record 0x1A (8-byte value, no
5.13.02 counterpart) exists – none of our three types sends it.

**Task loop** (`TFBus_Task`, dump 355175-355190, **C**): send stage; if a reply is awaited, receive stage, at once
the next send stage; if nothing was sent, 10 ms pause. One request in flight.

**Receive window** (`TFBus_DoTaskReceiveStage`, dump 354162-354423, **C**):

| Item | Rule | Dump |
|---|---|---|
| Start | parse buffer cleared (UART queue kept, L11) | 354170 |
| Loop | `_time_delay(1)`, read all bytes, parse | 354179-354244 |
| End, request ≠ SEEK | at the first valid frame (`AA 00`, length rule, XOR) or after 20 loop steps | 354301-354310 |
| End, SEEK | after 1015 steps; every valid frame is handled as a SEEK reply | 354295-354299 |
| Sender check | none: any valid frame clears `waitForResp` and goes to `TFBus_FrameAction` for the addressed slot `moduleSent` | 354262-354273 |
| Bad XOR | `TFBus: Wrong checksum`, the window goes on (a later valid frame can still end it) | 354129-354133 |

**Reply handling** (`TFBus_FrameAction`, dump 352212-352597, **C**):

| Reply | CLU action |
|---|---|
| any, request ≠ SEEK | `communicates = TRUE` (352244) |
| NACK `AA 00 00 AA` | log "got NACK", nothing else, no retry (352269-352280); after 1WIRE_DISC: 20 ms pause and `errors++` (352254-352262) |
| to STATUS (0x04, also 0x1E, 0x21) | if data byte 0 = 0xFF **and** data bytes 1..4 = the module's SN → module marked in bootloader, frame dropped (352448-352453); else, if `reconnect` is set: `D_EV_RECONNECTED` once (352467-352474); then, unless ACK, the records go to the objects (352481) |
| to SETLOCADDR | see §3.2 step 3 |
| to GET_VER 0xF9 | major/minor/fix from data 0..2; data 3 = hwVer only when the frame is ≥ 8 B, else hwVer 1 (352516-352551) |
| to request 0xFF (bootloader) | data 0..3 = SN → module in bootloader (352552-352593) |

**Time-out and retry** (`TFBus_DoTaskSendStage`, normal mode, dump 353749-353843, **C**): at the next send stage
after a window without a valid frame:

1. `errors < 3` (`CMP #3`, 353760): `errors++`, `total_errors++`, `rs485_replay()` = the last written frame again,
   byte-equal (377921). Exception: a module marked in bootloader during the first 10 s of CLU uptime gets no retry
   (353772-353784).
2. `errors ≥ 3`: state `DS_DETACHED`, no retry; if the module had an address: `TFBus_KillModule` (353823-353841).

So one transaction = the request plus up to 3 replays; the 4th missed window detaches. `errors` is cleared when the
next STATUS for that module is built (`TFBus_ModulePoll`, 352646), so the count never spans two transactions. Capture
(5.15.24): first replay 21 ms, later ones 33 ms apart, at most 3 replays seen, no detach in 20.9 h (CAP §4, §11.5);
series 5: no detach in 27.8 h, the dimmers answered only at the third replay 131 × in 9.6 h, never a fourth missed
window (CAP §13.3).

**Detach** (`TFBus_KillModule`, dump 352781-352849, **C**): `hasLocalAddress = FALSE`, `hasFirstResponse = FALSE`;
Lua `D_EV_DISCONNECTED` → module event OnDisconnect only in normal mode with Lua started (352803-352814);
the hub's 1-Wire sensors get state 3 "hub unreachable" (352825); LED "module missing" (352846). No frame is sent.

**Polling and re-attach** (`TFBus_ModulePoll`, dump 352607-352741, **C**):

| Module state | Frame |
|---|---|
| addressed | STATUS `AA idx 04 XOR` (also when the 1-Wire time-out set `force_retrive_status`: the flag is only cleared, 352621-352628) |
| unaddressed (after a detach, or every module of the stored list at a configured start) | SETLOCADDR `AA FF 02 SN idx XOR` with the old SN and index **when** CLU uptime < 60 000 ms, **or** `errors < 5`, **or** 3000 ms since the last attempt (352665-352711); `errors++` per attempt; otherwise no frame for this slot in this round (352724) |

- After a detach `errors` is 3: the next two rounds send SETLOCADDR (errors 4, 5), then one attempt every 3 s; in
  the first 60 s of CLU uptime every round. A SETLOCADDR without reply is not replayed once `errors ≥ 3`.
- Re-attach: an ACK (or MODULE_HUB record) to that SETLOCADDR sets the address and, outside discovery, `reconnect`
  (352399-352402). The next STATUS reply raises `D_EV_RECONNECTED` (352467): module event OnConnect, then
  `D_EV_RECONNECTED` to every item of the module, item index 528 down to 0 (`lModuleClass_Isr`, dump 276419-276471).
  The items re-send their settings (DIN: Inertion, `lDinClass_Isr` 277016-277124; SmartPanel buttons:
  `lButtClass_Reconnected` 282757-282897). The first STATUS reply after a (re)connect is a first update: SmartPanel
  keys raise no click events from it (`TFBus_ActionKeyboardBtn` `hasFirstUpdate`, 350319).
- Configured start (CAP §8.1, F-116): the SETLOCADDR × 24 from the stored list, the STATUS round and then the
  configuration are exactly this path (uptime < 60 s, `reconnect`, `D_EV_RECONNECTED`). **H:** of the two SmartPanel
  configuration passes (CAP §8.1) the one in reverse key order is the item loop 528 → 0 of `lModuleClass_Isr`.

**Scheduling of commands** (dump 353847-353937, **C** for 5.13.02): commands come from a mail queue
(`TFBus_ReqSender`, one frame per pass, `WriteAndWait`); a full STATUS round is forced at least every 500 ms
(`TFBUS_QUERY_FOR_STATUS_TIEMOUT`, 353870), during which commands wait. Capture (5.15.24): a command follows the
current STATUS transaction and polling goes on with the next address (CAP §4.1).

**Requests the CLU never sends in normal operation (C):** FORCE_GET_STATUS 0x0B only from the telnet command
(`TFBus_ForceGetStusReq` callers: dump 462000, 462020 only; `ModulePoll` always sends 0x04); PING 0x01: no sender in
DUMP. The module answers both as its type does (§4), but no CLU behaviour depends on them.

## 3. Network layer (all three modules)

### 3.1 Identity

| Field | Size | IO_MODULE_DIN_8 | DIGITAL_INPUT_MINI_FM | SMART_PANEL_FM_4 | Source |
|---|---|---|---|---|---|
| SN | u32 LE | factory value | factory value | factory value | TF2 §3, SPP §4 |
| hwType (mclass) | u8 | 0x1E | 0x37 | 0x03 | OM XML, DISC §5.1 |
| fwType (mtype) | u8 | 0x02 | 0x02 | 0x03 | same |
| fwApiVer | u8 | 0x02 | 0x01 | 0x07 (production panel: 6, P-3) | same, SPP §4 |
| GET_VER 0xF9 reply | – | `AA 00 04 02 00 02 XOR` (2.0.2, no hwVer) | DFM form `AA 00 05 maj min fix hwVer XOR`. For the production MINI: `01 01 0A 02` (1.1.10, hwVer 2 per CONFIG.JSON; hypothesis) | `AA 00 04 07 00 06 XOR` (7.0.6) | IO8 §2.1, DFM §2.3, SPP §2.1, F-83 |

- **OM matching rule:** OM accepts a module only with an exact `hwType` + `fwType/fwApiVer` match against its XML
  (DISC §2.6). The CLU puts these three bytes from the SEEK reply into config.txt (DISC §2.5). Each is
  **CONFIRMED** by the production config.txt for 0x1E and 0x03 (03/06).
- **SN:** a settings field (§5.5). It must be unique on the bus and must never equal a real module's SN. Two modules
  with one SN both answer SETLOCADDR and corrupt each other's replies (Q7).

### 3.2 Discovery and address assignment (CLU side, CLU code `TFBus_DoTaskSendStage`, DISC §2.3)

1. The CLU sends `AA FF 07 52` (RESET broadcast). Every module resets **with no reply**. Our action: protocol reset
   (§3.7), not a chip reset.
2. After 230 ms the CLU sends `AA FF 08 5D` (SEEK) and collects frames for 1016 ms (**CONFIRMED (capture)** OM
   discovery, F-117: RESET, 230 ms, SEEK, 1016 ms collection, SETLOCADDR).
   - Only an **unaddressed** module answers: `AA 00 08 SN0..SN3 hwType fwType fwApiVer XOR`.
   - The reply comes from the main loop after a pseudo-random delay:

     | Module | Delay rule | Range | Source |
     |---|---|---|---|
     | IO8 | slot = (tick + SN0) mod 80 + SN[i] mod 20, +1 if slot mod 10 = 0; delay = slot × 10 ms; i cycles 1, 2, 3, 0 over successive SEEKs | 10–980 ms (IO8 ref: 982 with the 2 ms timer granularity), never a multiple of 100 | IO8 `proto_req_seek` 0x2170, `tfb_poll` 0x2458 |
     | SmartPanel | the same slot formula, but **always SN byte 1** (no cycling) | 10–980 ms | SP `tfb_req08_seek` 0xd6ce |
     | DFM | (SN0 mod 80) + (SN[i] mod 20) ms; i cycles 1, 2, 3, 0 | 0–98 ms | DFM `proto_h_seek` 0x37d6 |

     The maximum slot is 79 + 19 = 98, so 980 ms. SPP §4 says 990, which is wrong.
3. For each collected SN the CLU broadcasts SETLOCADDR `AA FF 02 SN0..SN3 idx XOR`. Only the module with that SN
   reacts; another SN gets silence.

   | Module | idx 0 or 0xFF | Valid idx |
   |---|---|---|
   | IO8 | NACK | address taken, ACK |
   | DFM | NACK | address taken, hub record `AA 00 0A 01 0C 05 00 SN0..SN3 01 XOR` (13 B: L = 0x0A, count 1, type 0x0C MODULE_HUB, byte_nr 5, bit_nr 0, SN, 01; `proto_h_setlocaddr` 0x455c with `txbuf_new_records` / `txbuf_add_record`) |
   | SmartPanel | **ACK**, address unchanged (never NACKs) | address taken, ACK |

   The SmartPanel source is `tfb_req02_setlocaddr` 0xda24 with `tfb_set_local_addr` 0x667e. The CLU accepts ACK or
   a first record of type 0x0C (DISC §2.3).

   **CLU evaluation of the SETLOCADDR reply** (`TFBus_FrameAction` case 2, dump 352302-352410, **C**):

   | Reply | CLU |
   |---|---|
   | ACK | address taken: `DS_OK`, `hasLocalAddress`, ban cleared (352387-352394) |
   | data whose first record is type 0x0C | record data `SN0..SN3 hub_id`: SN = module SN → `module_hub = hub_id` and hub bit set (1-Wire discovery follows only for `hub_id` 1); SN ≠ module SN → "Hub_sn is wrong", **address still taken**, no hub (352331-352387) |
   | data whose first record is another type | "OneWireHUB is not recognized", return: **address not taken** (352331-352338) |
   | NACK | address not taken (generic NACK path, §2.2) |
   | none in 20 ms | address not taken |

   - Discovery (SEEK mode): a module still without an address after the window gets the SETLOCADDR again, up to 3
     windows (`errors > 2` → `communicates = FALSE`, dropped from this discovery; receive stage dump 354319-354379),
     one module per send pass in slot order (dump 353964-354001).
   - Outside discovery (normal mode, `TFBus_ModulePoll`) the accepted SETLOCADDR also sets `reconnect` (§2.2).
4. **SEEK rounds (C, dump 353940-354056, 354391-354411):** the first SEEK is preceded by RESET and 230 ms; every
   later round is SEEK only, sent after all collected modules were addressed. A round whose 1015 ms window received
   **no byte at all** ends the discovery (`seekAnyData` is set by any byte, garbage included, dump 354095-354100); a
   window with replies or collision garbage leads to the next round. At most 17 SEEK frames (`seek_req_cnt ≥ 16`
   after the 17th, 354046). 5.15.24 has the same end rule (recovered `TFBus_DoTaskReceiveStage`, Ghidra flow, op/
   clu-annotate). **Capture (Z-812):** 3 SEEK rounds (SETLOCADDR after each, the last round without a reply), then
   1WIRE_DISC, GET_VER × 24 and polling; no FORCEASK after an OM discovery. The 3 rounds are this rule: round 2
   collected the 3 modules lost in collisions, round 3 heard nothing.
   After the discovery (5.13.02 code order in normal mode):
   - GET_VER (0xF9) is sent once to every enabled module of the 2.0 path, and to SmartPanels with fwApiVer 5..8
     (`check_if_get_version_is_supported`, dump 353317-353341; DISC §2.2, F-105);
   - FORCEASK `AA FF 2A 7F` is broadcast once, at the first pass with nothing to send (dump 353893-353899; expected
     collision, L15). The capture of 5.15.24 has no FORCEASK after an OM discovery (Z-812);
   - then round-robin STATUS `AA idx 04 XOR`.
5. **Re-attach (C, §2.2):** detach happens on the 4th missed window of one transaction (L13). `TFBus_ModulePoll`
   then re-sends SETLOCADDR with the old SN/idx: in the next two rounds, afterwards every 3000 ms (every round during
   the first 60 s of CLU uptime). So a module that lost its address returns without a new SEEK, ≤ 3.2 s after it can
   answer again. `D_EV_RECONNECTED` follows the next status reply, and the CLU objects re-send their settings (§3.6).

**CLU restart (CONFIRMED (capture), F-116):** polling stops; RESET `AA FF 07 52` → 4.06 s silence → FORCEASK
`AA FF 2A 7F` (every module ACKs at once; repeated 20 ms later until one clean ACK) → SETLOCADDR, one per module
(24 frames, 7–15 ms apart) from the CLU's stored list in address order, **no SEEK** (ACK, or the MODULE_HUB record of a hub) → one STATUS round
→ 1WIRE_DISC per hub → REQ_2_0 configuration of every module (0xF0 records, one ACK per frame) → GET_VER → SmartPanel
configuration twice → 131 ms polling 11.1–11.4 s after RESET. The bus address equals the slot of the CLU module list
(F-115), so our module gets the same address at every start. Our module must be listening within 4 s of the RESET.

- **Mechanism (C, DUMP §2.2):** the SETLOCADDR frames are `TFBus_ModulePoll` for unaddressed modules of the stored
  list (uptime < 60 s → every round), not a discovery; each accepted one sets `reconnect`, the next STATUS reply raises
  `D_EV_RECONNECTED`, and the objects re-send their settings – that is the "REQ_2_0 configuration" step. The FORCEASK
  repeat is the time-out replay (L15). **H:** the 4.06 s silence is the CLU start before the TF-Bus task runs; from
  5.15.01 the task is created once and driven by mode mails (5.15.24 recovered `TFBus_CreateTask`, op/clu-annotate),
  not read further (Z-812).
- Consequence for our module: after a RESET it must ACK the FORCEASK (IO8, MINI) or stay silent (SP), accept the
  SETLOCADDR with its SN without any SEEK before it, and then accept the whole configuration (§3.6), one reply per
  frame.

The CLU only polls modules that are on the bus **and** created by `om.lua` (`TFBus_CreateModule`, F-91). The
operator must therefore add the discovered module to the OM project and send it to the CLU (§8.3).

### 3.3 Keep-alive, poll cycle and CLU contact

- **Poll period (CONFIRMED (capture), F-109):** STATUS round robin over addresses 1 → 24, one request in flight;
  each address every 131 ms with the 24 modules of the installation; retries 21 ms, then 33 ms, at most 3 (L13).
  Series 5: 131.4 ms mean over 27.8 h (CAP §13.2).
- **Reporting (operator 2026-10-23, Z-811):** in tfbus mode openClu reports its state only when the real CLU polls
  it (STATUS reply), exactly like a real module; no other timing or push.
- **CLU contact** (input to the DL mode and NO-CLU timers):

  | Module | What counts as contact |
  |---|---|
  | IO8 | a STATUS/FORCE_GET_STATUS reply sent, a SEEK, or its own SETLOCADDR (IO8 §4.2) |
  | DFM | any valid frame except 0xF1, to anyone (DFM §4.2) |
  | SP | 0x01, own SETLOCADDR, 0x04, 0x08 addressed to it (SPP §6) |

- **Address loss:**

  | Module | Behaviour |
  |---|---|
  | IO8 | drops its address more than 10 000 ms after the last dispatched frame (`sys_tick_elapsed`: now − last > 10000; 10 000 keeps it) (own or broadcast, F1 included) and answers SEEK again |
  | DFM | never drops it |
  | SP | reboots when the CLU returns after NO CLU (§4.1.6) |

### 3.4 Events (module → CLU)

- **No unsolicited events.** Changes travel only in the reply to STATUS (0x04) or FORCE_GET_STATUS (0x0B).
  **CONFIRMED** in all three code bases.
- The CLU derives OnClick, OnShortPress, OnLongPress and OnHold from level timing (`lButtClass_SendOnChangeEvents`,
  `lDinClass_SendOnChangeEvents`, CONC §0).
- A module therefore needs no click or hold timing. It needs only the **change latch** of its type, so that no edge
  between two polls is lost (§4.2 and §4.3 differ).
- **How the CLU reads the TF-Bus 2.0 status records (C)** – rules our IO8 and MINI replies must keep
  (`TFBus_2_0_status_handler` dump 379221, handlers below; the same in N12:149687-149990 and in the production
  5.15.24, re-read 2026-10-25: dispatcher ann:167223 with the same type pairs, handlers in the last column):

  | Record | CLU check and use | Dump / N12 / N24 |
  |---|---|---|
  | 0x00 DI | `byte_nr` bytes copied as the mask; per DIN item: event when the bit differs from the last report, so the record is a **level** mask, not a change mask | 378209-378265, N12:149687, ann:166781 (byte-identical to 5.13.02) |
  | 0x01 DO | `byte_nr` must be ≤ 1 (else "Unsupported mask > 1 byte", ignored); per DOUT item event when the bit differs | 378266-378330, N12:149705, ann:166799-166816 |
  | 0x02 ANALOG_IN (supply) | `bit_nr` must be ≥ 8 (else logged and ignored, asm 0xc4d4e-0xc4d5c, dump 378474-378480); a `bit_nr` that is not a multiple of 8 and more than 8 channels are **only logged, the record is still used** (asm 0xc4d2a-0xc4d4a, dump 378455-378473; corrected 2026-10-25, Z-850); channels = 8·byte_nr / bit_nr; the last channel also becomes the module voltage. IO8/MINI: `02 02 10 lo hi` | 378414-378691, N12:149773, ann:166868-166904 (same checks) |
  | 0x0B 1-Wire value | **`byte_nr` must be 3**, else the CLU stops (`ASSERT` → `CPSID f`, `BKPT` loop, dump 378700-378712; N12:149894 and ann:166993-166998 the same): `idx`, int16 LE 0.1 °C; unknown idx → ignored; first value of a sensor also sends its ROM identity to Lua | 378692-378785, N12:149888, ann:166983 |
  | 0x0D state | **`byte_nr` must be 2**, else the CLU stops (same `ASSERT`, dump 378794-378806; N12:149932, ann:167028-167033): `idx`, state → sensor event 9 (§4.3.2) | 378786-378831, N12:149926, ann:167021 |
  | other types | handled only for the item types that own them; unknown types are skipped | 379221-379600 |

  A malformed 0x0B/0x0D record halts the whole house CLU (watchdog reset), so the MINI model gets native tests
  for these two `byte_nr` values (§8.1). A status reply must never start with data byte 0xFF followed by the own SN
  (CLU bootloader rule, §2.2); none of our record replies can (byte 0 is the record count ≤ 6). A SmartPanel status
  block cannot start that way in practice either: it would need keys 1..8 all changed (byte 0xFF) and bytes 1..4
  equal to the module's own SN, the same as on the original module.

### 3.5 Commands (CLU → module)

- **Plain requests:** the table in TF2 §2.4 (IO8, DFM) and SPP §2.1 (SP).
- **TF-Bus 2.0 records:** `AA addr F0 dataCount cnt {type byte_nr bit_nr data}… XOR`.
  - Each record type has a handler.
  - IO8 and DFM ACK/NACK **each record**, so n records produce n replies (TF2 §2.3). Capture: the CLU sends IO8,
    IO_MODULE_FM, ANALOG_IN_DIN and the MINI only one-record frames (series 1, 2, 4, 5), so both rules give one reply
    there; multi-record frames (rollers, LED) get one ACK per frame (TF2 §2.3).
  - **CONFIRMED (capture), Z-504 closed (F-111):** CLU 5.15.24 (production) sends every module command and the start-up
    configuration as 0xF0 record frames, one ACK per frame also with 2–4 records. Our parser accepts records in
    0xF0 frames (DFM also 0x10, as its code); the set of record-carrying codes stays one table.
  - **One record per frame for IO8 and MINI objects (C):** every 5.13.02 sender of the records our two types get
    clears the buffer, adds one record and sends (`TFBus_SendReqItem` 2.0 cases dump 348872-349100,
    `TFBus2_SendReq` 349878 region, `_lDinClass_SetInertion` 276537-276594); 5.15.12 `TFBus_SendReqItem` the same
    with code 0xF0 (N12:137516-137600, e.g. SETOUT → record 8) and the production 5.15.24 too (re-read 2026-10-25,
    ann:151281-151423: every 2.0 case clears the buffer, adds one record and sends 0xF0; 0x11 → record 8, 0x12 → 9,
    0x13 → 0x0A, 0x19 → 0x0B; only reqID 0x1C, not used for our types, sends two frames of two records). Frame:
    `dataCount` = 2 + 3 + byte_nr (the bytes
    from `dataCount` to the last record byte, `TFBus_2_0_SendReq` dump 347678), `cnt` = 1. 5.13.02 used the request
    id (0x11, 0x12, 0x13, 0x19) as the frame code for DOUT commands; 5.15.12 and 5.15.24 send 0xF0 (TF2 §7, F-111).
  - **Records as the CLU writes them** (record = `type byte_nr bit_nr data`; full frame `AA idx F0 dc 01 <record>
    XOR`):

    | Type | Record bytes | From | Dump |
    |---|---|---|---|
    | 0x04 SET_INERTIA | `04 03 00 00 ch v`, v = (uint8)(Inertion / 10) (truncated to 8 bits) | DIN Inertion, re-sent on reconnect | 276537-276594 |
    | 0x08 / 0x09 SET_OUT_ON / OFF | `08 01 01 m` / `09 01 01 m`, m = 1 << channel | DOUT Value/Switch/SwitchOn/Off without time | 348942-348977 |
    | 0x0A BLINK | `0A 05 01 m t0 t1 t2 mode` (§4.2.2) | DOUT Switch(t), SwitchOff(t) | 349010-349017 |
    | 0x0B SET_VOLTAGE_TYPE | `0B 02 00 ch type` | DOUT VoltageType | 349032-349039 |
    | 0x0F SET_SM_GROUP | `0F 04 00 ch kind g_lo g_hi`, kind 0 = input (DIN), 1 = output (DOUT) | DistributedLogicGroup | 276670-276681, 277893-277899 |
    | 0x10 SET_FREQUENCY | `10 01 00 hz`, only when ≠ 50, once per module (item index 0) | module voltage settings | 364085-364092 |
    | 0x11 SET_VOLTAGE_VALUE | `11 02 00 ch volts`, only when ≠ 0 and ≠ 230 | DOUT voltage value | 364056-364063 |

    `byte_nr` of 0x10 and 0x11 is the size of their structs (1 and 2 B: one field written each, `STRB`, dump
    364067-364090; **H** for the size, check in the first IO8 capture with these records).

### 3.6 Feature get/set, configuration download

- **No feature reads over the bus.** Every OM feature (Value, Inertion, HoldDelay, …) lives in the CLU object. The
  module only gets the settings it needs:
  - Inertion (record 0x04);
  - DL group (0x0F);
  - mains frequency (0x10);
  - voltage type and value (0x0B, 0x11);
  - for SP: 0x16/0x17/0x18/0x30/0x31.
- The CLU re-sends them on `D_EV_RECONNECTED`:
  - `lDinClass_Isr` re-sends Inertion (F-92);
  - `lButtClass_Reconnected` re-sends key mode, LED mode, texts and icons (CLU code `smartpanel.c`).
- So **nothing the CLU configures needs to survive a reset**, except:
  - the DL groups (flash);
  - for SP, the flash copy of the button/page configuration (§4.1.6).

  This is read in the code of IO8 (IO8 §4.3) and DFM (DFM §4.3), two code bases, so it is CONFIRMED for the TF-Bus
  2.0 modules. For SP it is FROM SOURCES ONLY (SPP §6, behaviour.md §6). HWA §3 is only a summary of those.

### 3.7 Error and reset behaviour

| Event | Original | tfbus |
|---|---|---|
| RESET 0x07 (own or broadcast) | immediate CPU reset, no reply, address 0xFF | protocol reset to the exact power-on state of the type: address 0xFF, latches cleared, RAM-only settings to defaults, IO8 outputs off (§4.2), SP block A pending (§4.1.3). No chip restart, so Wi-Fi stays up (A-113) |
| Bad XOR, unknown code | silently dropped (buffer cleared) | same |
| Unknown record type | skipped silently (IO8) / no reply (DFM) | per module type, same |
| HardFault / crash | reset (IO8, DFM) | the supervisor restarts the ESP; the address is lost as on a module power cycle |
| Watchdog | none in any module | ours has the supervisor watchdog (allowed: a restart = a power cycle of the module) |

**Restart recovery:** after any ESP restart the module is unaddressed. The CLU detaches it on the 4th missed window
and re-addresses it through `TFBus_ModulePoll` (§3.2 step 5), not through SEEK: within ≈ 3.2 s of the module
listening again when the CLU has run > 60 s, at the next poll round before that (§2.2). The target "bus-ready" is therefore:

- UART and model listening before that SETLOCADDR arrives: ≤ 1 s from reset (hypothesis, measured in 8.2);
- DE low and RX ignored from the first instruction of `setup()` (R-L6).

The CLU sees `D_EV_DISCONNECTED` / `D_EV_RECONNECTED`, as for a real module that lost power.

### 3.8 Firmware update over the bus

- **What the originals do:** IO8 and DFM handle `0xFD hwType fwType hwVer`. On a match they set a flash boot flag,
  reset and give no reply. The bootloader then speaks FA/FB/FC/FE. That protocol is **not** in the application
  images (TF2 §7).
- **CLU side:** `update` from port 24 or OM uses `TFBUS_UPDATE.FW` (F-105).
- **SmartPanel:** updates from its SD card, not over the bus (smartpanel README "Image").
- **tfbus:** **out of scope.**
  - Our firmware updates by OTA over Wi-Fi.
  - On 0xFD we stay silent, as the original does, but we do not enter a boot mode.
  - FA–FE are framed and ignored, as by the application.
  - Effect: a CLU-driven update of "this module" fails at the bootloader stage, and the CLU waits and then detaches
    it. Deviation **I-33** (impossible: the Grenton images are for LPC/PSoC hardware).

## 4. Per module type

### 4.1 SMART_PANEL_FM_4 (7.0.6-2345) – stage 1

#### 4.1.1 Object model as the CLU sees it

OM `fv07_03`:

- `PANEL_BUTTON` ×16;
- `PANEL`;
- `PANEL_PAGE` ×4;
- `PANELSENSLIGHT`;
- `PANELSENSTEMP`.

Feature and method tables: `lib/grenton_runtime/gen/module_SMART_PANEL_FM_4_fv07_03.h`. CLU code: `smartpanel.c`
(`lButtClass_*`, `l_panel_isr`, `send_panel_cmd`, `make_request_from_panel`). The CLU runs every event and the
thermostat-page Lua calls (`make_request_from_panel` builds `OBJ:get(n)` / `set(n,v/10)` / `execute(n)`, also
`CLUx->OBJ` remote). The module only reports and draws.

#### 4.1.2 Requests handled (SPP §2.1, `tfb_rx_dispatch`)

| Code | n | Reply | Notes |
|---|---|---|---|
| 0x01 | 0 | ACK | contact |
| 0x02 | 5 | ACK whenever the SN matches; address taken only if ∉ {0, FF}; **never NACK** (`tfb_req02_setlocaddr` 0xda24) | contact |
| 0x03 | 8 | `AA 00 05 SN XOR` if bytes 0..3 = SN | purpose unknown |
| 0x04 | 0 | status block or ACK (§4.1.3) | contact |
| 0x05 | 0 | `AA 00 05 SN XOR` | |
| 0x06 | 0 | none | |
| 0x07 | 0 | reset, none | |
| 0x08 | 0 | delayed SEEK reply, only unaddressed | contact |
| 0x11/0x12 | 1 | ACK | set/clear bits of the generic output mask; the original drives shift-register bits 5–7 (P2.6 inverted). We store the mask but have no such outputs (I-35) |
| 0x16 | 4 | ACK / ACK 0 | sensor sensitivity: temperature (0) or light (1), sensitivity ×100 ms, threshold u16 |
| 0x17 | 3 | ACK | key mode per mask: 0 momentary / 1 bistable / 2 locked |
| 0x18 | 3 | ACK | key LED per mask: 0 ShowOK, 1 ShowError, 2 green, 4 off, 0x10 red |
| 0x30 | 22 | ACK | button 0..15, id (0 IconA, 1 IconB, 2–5 gesture icons, 10 Label), 20 B text. Label 15 characters, icons 9 + `.bmp` |
| 0x31 | 22 | ACK / ACK 0 | sub-commands 0x00–0x1E (SPP §2.2). Free-draw subs ACK 0 when the 16-entry queue is full or the page is not free draw |
| 0xF9 | 0 | `AA 00 04 07 00 06 XOR` | identity per Q12 |
| 0x0B, 0x2A (also broadcast), other | – | **no reply** | |

#### 4.1.3 STATUS reply

There are three pending blocks of 13 B. One goes out per poll, priority C > B > A, as `AA 00 0E <13 B> XOR`
(17 B). With nothing pending the reply is ACK. Byte 10 bits 7..5 hold the type (SPP §3).

| Block | Type | Content |
|---|---|---|
| A | 0 | LE16 changed-key mask, LE16 key values, temperature 0.1 °C (≥ 0, with Calibration), light 0.1 %, 2 B unknown (send 0, NEEDS CAPTURE), bit flags proximity/UP/DOWN/LEFT/RIGHT, ProximityValue. Mask, values and gesture bits are cleared after sending; sensors stay |
| B | 1/2/5 | page shown / OnDraw request / thermostat mode click: page, previous page or object |
| C | 3 | thermostat object request: obj, idx, code, u32 value. A new C is refused while one is pending |
| C | 4 | display on (1) / off (0) |

- Key values are 0/1 only. The CLU does the click timing.
- **At boot block A is already pending:** `tfb_init` 0x6602 sets the A-pending flag (0x20001730 = 1). So the first
  STATUS after power-on returns block A, not ACK.
- The protocol reset of §3.7 must reproduce this.

**How the CLU uses the SmartPanel replies (C, code-verified 2026-10-25):**

- The SmartPanel (hwType 3, fwType 3) runs on the CLU's TF-Bus 1.0 path: `check_tfbus_version` is true only for
  hwType 9 or (fwType 2 and hwType ≥ 10) (dump 347407-347420, N12:136723; 5.15.24 ann:150380, byte-identical to
  5.13.02). Status replies go to
  `TFBus_FrameActionInvoke` → per item `TFBus_ActionKeyboardBtn` / `TFBus_ActionKeyboardSensor` / `TFBus_ActionPanel`
  (dump 350913-351520).
- **Keys** (`TFBus_ActionKeyboardBtn`, dump 350283-350330): only from a block with type 0 (byte 10 bits 7..5 = 0); a
  key with its bit set in the changed mask (bytes 0..1) gets its value bit (bytes 2..3); the first reply after a
  (re)connect is a first update (stores the value, no click events), later ones are state changes. A key whose bit
  is not in the mask is not touched, so the mask must carry every change since the last reply.
- **Sensors** (`TFBus_ActionKeyboardSensor`, dump 350340-350365): PANELSENSTEMP reads bytes 4..5, PANELSENSLIGHT
  bytes 6..7 of every type-0 block (no change check in this function; the objects filter).
- **Blocks with type ≠ 0** (`TFBus_ActionPanel`, dump 350433-350688; 5.15.12 `FUN_000b9b82` N12:138071 and the
  production 5.15.24 ann:151948-152021 the same types, re-read 2026-10-25): 1 page shown → page close/open events; 2
  OnDraw request for the page `byte 0`; 3 object request for the page item `byte 2 − 1` (10 bytes 0..9 passed on); 4
  display on/off (`byte 0`); 5 thermostat mode button (5.13.02: configuration-changed event; 5.15.12 and 5.15.24:
  event 7 for the page `LE16 bytes 0..1 − 1`, ann:152007-152011).
- **Object request answers** (`page_object_command`, dump 321102-321221, asm 321137-321176; 5.15.12
  `FUN_000ad210` N12:127657; 5.15.24 ann:140134): kind 1 get → after the Lua `OBJ:get(feature)` a PANEL_31 sub 0x13 with
  the 10 request
  bytes and the value × 10 in bytes 6..9 (`TFBus_SendReqItem_panel_cmd_send_parameter`, dump 348461:
  payload `13 01 00 page obj f_lo f_hi v0 v1 v2 v3 …`); kind 2 set and 3 execute → no reply; other kinds → no
  reply. A failed Lua call → no reply (`page_call_complete`, dump 377099-377181).
- **Group get 0xFE:** 5.15.12 (N12:127657-127810) and the production 5.15.24 (`page_object_command` ann:140169-140216,
  collector `FUN_000af8d0` ann:140075-140128, send `FUN_000bb5a4` = `send_panel_cmd(sub 0x13)` ann:150998; re-read
  2026-10-25) answer it: for get with feature 0xFE the CLU runs 7 internal gets and, when all have completed, sends
  one PANEL_31 sub 0x13: payload `13 13 00 page obj FE 00 07 v0 v1 … v6` (vi = LE16, value × 10; v_i at request
  byte 7 + 2i, **C**; the length passed to `send_panel_cmd` comes from the completion call, **H** 21 B + sub). Value
  order (**C**, 5.15.24 image: literal 0xb0088 → table 0x21b3c = 8, 6, 14, 12, 3, 13, 7): Mode, State, CurrentTemp,
  TargetTemp, PointValue, ControlOutValue, ControlDirection; when v5 and v6 are both 10 the CLU sends v5 = 20
  (cooling), otherwise v5 as read: the 7.0.6 order of SPP §5 (heat/cool code 10/20 in byte 11). Objects whose
  request text contains `COO` (string at 0xafda8) take a 4-get table instead (0x21b4c = 7, 6, 11, 8) with rewrites
  (Mode + 70, PointValue = TargetTemp, code 0; a `nil` State → State 1, Mode 70), and their single gets are remapped
  (3 → 8, 6 → 6, 8 → 7, 12 → 8, 14 → 11, ann:140217-140234; set/execute of feature 8 first runs a get of feature 2,
  ann:140242-140260); which object class this is is open (Z-851). 5.13.02 has no special case: `OBJ:get(254)` →
  `lBaseClass_Get` index ≥
  count → nil (dump 271567-271635) → **H:** "nil" is not "error", so a 0x13 reply with value 0 and byte 7 ≠ 7 follows
  and openClu falls back at once. Our module model (`sp_therm.cpp` `therm_on_value`) reads exactly the 5.15.24 layout
  (feature at payload 5, marker 7 at 7, values from 8) and treats every other group reply as failed (SPP §5).
- **Configuration frames** (0x16, 0x17, 0x18, 0x30, 0x31) and GET_VER are sent through the mail queue with a reply
  wait (`TFBus_SendReq` dump 347317, `send_panel_cmd` 22-byte payload, sub at byte 0, dump 347904-347960): no reply
  → replay up to 3 times, then detach (§2.2); ACK 0 (NACK) → logged, no retry (the free-draw "queue full" answer of
  SPP §2.2 therefore simply drops that draw command, as on the original).
- **Runtime traffic to a SmartPanel (series 5, C, CAP §13.2):** after the start-up configuration the CLU sends the
  three house panels only STATUS, PANEL_31 0x10 SetPageNr (189 × in 27.8 h, trigger open, Z-823) and PANEL_31 0x13
  (359 replies to the 359 type 3 blocks of panel 5); no PANEL_30, 0x16, 0x17, 0x18 or other 0x31 sub at runtime.
  Block types seen: 0, 1, 3, 4; never 2 or 5.

#### 4.1.4 Timing and defaults

All from SPP and `docs/smartpanel-firmware/reference/behaviour.md`:

- Replies come from the ISR. SEEK is delayed 10–980 ms (SN byte 1 only, §3.2).
- Thermostat cycle: group get 0xFE, wait 300 ms, next poll after 3000 ms, single-get fallback (SPP §5). Reuse
  `lib/smartpanel/smartpanel_page/therm_page` (already the 7.0.6 module-side state machine).
- 0x31 defaults:

  | Setting | Default |
  |---|---|
  | ProximitySens | 8 |
  | ProximityTimeout | 5000 ms |
  | BuzzerValue | 1 |
  | GestureMode | 2 |
  | GestureSens | 2 |
  | PageDisplayMode | 1 |
  | ButtonsLEDMode | 1 |
  | PageControlMode | 1 |
  | GestureDisplayMode | 0 |

  Values the house CLU sent to panel 5 at its start (series 5, page examples; OM settings, not module defaults):
  ProximitySens 5, ProximityTimeout 5000, BuzzerValue 1, GestureMode 3, GestureSens 2, SetPageNr 1,
  PageDisplayMode 0, ButtonsLEDMode 1, PageControlMode 1, GestureDisplayMode 1, Calibration 0.

- Power-on state:
  - unaddressed;
  - block A pending;
  - the "waiting for configuration" screen, until all 4 pages have a type ≠ 4 (`page_set_obj`).

#### 4.1.5 What the existing stage-4 simulation gives

| Reused unchanged (pure `lib/`) | Changed | Not used |
|---|---|---|
| `smartpanel_oled` renderer (`render(snap, icons, canvas)`, 1-bit `MonoCanvas` and 384×192 hi-res), fonts, 138 open icons (≈ 32.8 KB) | **New snapshot producer**: today `src/grenton/script/smartpanel/smartpanel_snap.cpp` fills `smartpanel::SmartPanelSnap` from the Lua VM every 50 ms. In tfbus a module-side model (`lib/tfbus/tfbus_smartpanel`) fills the same struct from 0x30/0x31/0x16–0x18 frames | `smartpanel_objects` (Lua bindings), `panel_req_queue` and `smartpanel_therm.cpp` (CLU side), `panel_hooks` |
| `smartpanel_panel` (`DrawCmdList`, 512 commands), `smartpanel_button` (LED/blink), `smartpanel_ui` (touch → key), `smartpanel_page/therm_page` (module side) | **Input path**: `post_smartpanel_button/gesture/touch_presence` stays the UI API. The consumer becomes the tfbus model, which turns the inputs into block A/B/C instead of Lua events | – |
| `smartpanel_skins`, `smartpanel_background` (LCD boards) | Page navigation, hint, FreeDraw window timers and the page events: today in `objects_panel.cpp` (Lua-bound, CLU-side code). In the module they are module behaviour, so a module-side copy is needed, following SPP §2.2 / screens.md, not the CLU code | – |
| `src/ui/smartpanel/smartpanel_screen.cpp` (LVGL) | The no-CLU sign is now driven by `grenton::status()`. In tfbus it is driven by the module's NO CLU state (§4.1.6) | – |

#### 4.1.6 NO CLU, DistributedLogic, persistence (SPP §6)

- **NO CLU state:** after 5000 ms without contact openClu enters NO CLU (`link_poll` 0x8a8a every 100 ms with
  `sys_elapsed` = now − t0 > ms, so 5001–5100 ms; `link_init` 0x8a40 sets the contact time at boot, so NO CLU also
  starts 5 s after power-on without any contact). It:
  - resets the settings to defaults;
  - reloads the button/page configuration from its flash copy;
  - sets all keys momentary;
  - shows the blinking crossed "CLU".
- **CLU return:** the original openClu **reboots** and then waits for the configuration again. Our module does a
  protocol reset to the power-on state instead (A-113).
  - The reset happens inside the request handler (`link_set_state` 0x8990 on the change to "ok", called from
    `link_on_clu_frame` 0x89e4). So on the first contact after NO CLU: PING gets no ACK, STATUS no reply, an own
    SETLOCADDR its ACK and then the reset (address FF again), SEEK no reply (timer cleared by the reset).
- **DistributedLogic:** only in NO CLU, on a buttons page with object DL groups:
  - release < 200 ms → value 2;
  - hold → value 1 at 200 ms, then 0 on release;
  - group 1 → id 0xFF00 + quarter;
  - group 0 → nothing.
- **Flash copy:** layout in behaviour.md §6: a **452 B** image (`cfg_pack_backup` 0x6c28; per button one 10-char
  string, per page type, name and 4 × {object id, name, DL group}; names over 10 characters as 9 + "..").
  IconB, CustomIcons, gesture icons and the PANEL settings are not saved. It is used in NO CLU and when no
  configuration arrives within 11 s of boot. In tfbus it is an NVS blob of the same 452 B (A-118), written with the
  change-compare rule of `cfg_save_flash` 0x6cf4 (corrected 2026-10-24: the earlier 1.2 KB estimate is replaced by
  the code size).

#### 4.1.7 Hardware needed

| Part | Original | tfbus option A: LCD board | tfbus option B: OLED board |
|---|---|---|---|
| Display | OLED 128×64 1-bit (SH1106/SSD1306) | Waveshare Touch-LCD-4.3 (800×480, GT911): the stage-4 UI as today | an S3 + PSRAM board with an SSD1306 on I2C, e.g. KC868-A2v3 (its SSD1306 display stage is not built yet). The `MonoCanvas` output goes 1:1 to the OLED, **without LVGL** (hypothesis, Q13) |
| Keys | 4 CapSense + bi-colour LEDs | 4 touch fields (`smartpanel_ui`) | 4 GPIO keys; LEDs optional (2 GPIO each) |
| RS-485 | PSoC SCB, DE P2.4 | board SP3485, automatic direction, TX15/RX16; A/B only, no GND, not isolated, no 24 V input (§2.1) | A2v3 U8, automatic direction (Z-789) |
| Temperature, light, proximity, gestures | LMT85, ADC light, IR front | none on the boards: operator values or an optional I2C sensor; proximity = touch presence | same |
| Buzzer | PWM 30–5700 Hz | none | a GPIO piezo would allow the original beep (Q13) |

### 4.2 IO_MODULE_DIN_8 2.0.2 – stage 2

#### 4.2.1 Object model

OM `fv02_02`:

| Object | Features | Methods | Events |
|---|---|---|---|
| DIN ×8 | Value, Inertion (0–500 ms), HoldDelay, HoldInterval, StatisticState, Load, DistributedLogicGroup | – | OnValueChange, OnSwitchOn, OnSwitchOff, OnShortPress, OnLongPress, OnHold, OnClick |
| DOUT ×8 | Value, StatisticState, Load, DistributedLogicGroup | SetValue, Switch(t), SwitchOn(t), SwitchOff(t) | OnValueChange, OnSwitchOn, OnSwitchOff |
| PowerSupplyVoltage | Value, Value%, Sensitivity, MinValue, MaxValue | – | Value / range events |

Everything except DIN filtering, output switching, BLINK, voltage sampling and DL runs in the CLU.

#### 4.2.2 Requests

IO8 §2.1 (13 plain codes, 7 record types):

| Code | Payload | Reply |
|---|---|---|
| 01 | – | ACK |
| 02 | SN, addr | ACK / NACK / silent |
| 03 | – | never answers in practice |
| 04 | – | status, always (never a bare ACK) |
| 05 | – | `AA 00 05 SN XOR` |
| 07 | – | reset, none |
| 08 | – | delayed SEEK reply `… 1E 02 02` |
| 0B | – | status with voltage forced |
| 19 | – | ACK |
| 2A | – | ACK only, also to the broadcast `AA FF 2A 7F` (L15) |
| F1 | group, event | none; applied only in DL mode |
| F9 | – | 2.0.2 |
| FD | – | silent (§3.8) |

Record types:

| Type | Name | Data | Action |
|---|---|---|---|
| 04 | SET_INERTIA | `00 ch v` (v = Inertion/10) | N = ⌊v/5⌋ samples of 5 ms, v = 0 → N = 2; **v 1–4 → stuck at 1 (bug, A-42 decision applies)**; Inertion ≥ 1100 ms (Lua only) → 21-sample window as I-12 (`din_module_filter`) |
| 08 / 09 | SET_OUT_ON / OFF | mask | timers cancelled |
| 0A | BLINK | mask (the CLU sends 1 << channel; the module uses only the lowest set bit), time LE24 in 10 ms (the CLU sends `(t / 10) & 0xFFFFFF`, so t 1–9 ms → 0), mode 0 off / 1 on / ≥ 2 toggle (the IO8 DOUT sends 0 for SwitchOff(t), 2 for Switch(t), never 1) | apply now like SET_OUT_ON/OFF; time ≠ 0 → one toggle at now + time × 10 ms (ms resolution, max ≈ 46.6 h); time 0 → no deadline (permanent); a new SET_OUT_ON/OFF or BLINK on that output cancels/replaces the deadline; both changes in the next STATUS DOUT record; one ACK per record (`proto_obj_blink` 0x2352, `dout_blink` 0x3032, `dout_poll` 0x3148; `io-module-din-8.md` §3.3; CLU dump 348989–349003, closed Z-825). `SwitchOff(t)` ends ON: tfbus reproduces this on purpose; the full firmware follows the operator's 2026-10-12 choice instead (Z-501) |
| 0B | SET_VOLTAGE_TYPE | ch, type | ≠ 0 → direct write |
| 0F | SET_SM_GROUP | ch, kind, u16 group | flash 500 ms after the last change |
| 10 | SET_FREQUENCY | Hz | 50/60 |
| 11 | SET_VOLTAGE_VALUE | ch, volts | ACK, ignored |

Each record gets its own ACK/NACK.

#### 4.2.3 STATUS reply

`AA 00 L cnt` followed by these records:

1. DIN `00 01 01 m`: latched mask; the first change after a reply is latched, later ones wait.
2. DOUT `01 01 01 m`: commanded mask.
3. Voltage `02 02 10 lo hi`: unit 10 mV; only on change, or always for 0x0B.

Length: 13 B without the voltage, 18 B with it (IO8 §2.2). After reset the first reply shows DIN = 0.

#### 4.2.4 Timing and behaviour

IO8 §3, §4:

- **DIN:** sampled every 5 ms. Rise after N active samples; fall at the first inactive sample.
- **DOUT:**
  - zero-cross sync per group of 4;
  - with no zero-cross edge for 100 ms, outputs are written directly in every pass;
  - on our boards (no ZC input) the original's **fallback behaviour** applies exactly. I-34 covers only the missing
    mains sync.
- **Voltage:** sampled every ≈ 101 ms.
- **DL mode:** starts after 5000 ms without contact. In DL mode the module also does the following, all in the
  model:
  - hold ≥ 200 ms → event 1 at 200 ms, then 0 on release; release < 200 ms → event 2;
  - group 1 drives the own DOUT with the same number **only if that DOUT also has group 1** (`dl_apply_local`
    0x2A3A);
  - group ≥ 2 → F1 broadcast, plus own DOUTs of that group only for 2 ≤ g < 0xFF00 (`dl_apply_group` 0x29B8);
  - event 2 toggles a **separate DL state byte** per output, not the real output state (may disagree after CLU
    commands; reproduced);
  - received F1 frames act only while this module is in DL mode, with the same group range;
  - the DIN latch is re-armed every 11 ms, so the reported mask follows the inputs.
- **Address loss:** more than 10 000 ms (now − last > 10000, `tfb_poll` 0x2458) without a dispatched frame (F1 from other modules counts).
- **Power-on:** all outputs off, Inertion N = 2, 50 Hz.

#### 4.2.5 Hardware needed

Boards offering IO8 (Q5, §6 table): **KC868-A8** and **DevKitC N16R8** (to confirm in stage 5).

| Part | Need | Boards |
|---|---|---|
| DIN | 8 opto inputs | KC868-A8 DI1–DI8 (PCF8574); DevKitC 8 GPIO + external opto inputs |
| DOUT | 8 relays | KC868-A8 K1–K8 (PCF8574); DevKitC 8 GPIO + external relays |
| Supply voltage | ADC of the bus 24 V | none on the boards: operator value 24.0 V (A-114) |
| RS-485 | yes | external converter on both (DevKitC UART1 17/18, DE 16; KC868-A8 pins chosen in stage 5) |

KC868-A8 has all 16 I/O on PCF8574. It is a plain ESP32 without PSRAM and without a transceiver, which is allowed
for tfbus (Q3 decided):

- an external RS-485 converter, whose pins are in its `kTfbus` block;
- the IRAM UART ISR and the IRAM transmit guard are mandatory (§5.4).

### 4.3 DIGITAL_INPUT_MINI_FM (1.1.10; behaviour from DIGITAL_IN_FM 1.1.4) – stage 3

#### 4.3.1 Object model

| Object | Contents |
|---|---|
| DIN ×2 | as IO8 DIN |
| PowerSupplyVoltage | as IO8 |
| Hub role | its SN is the `hub` of `ONEW_SENSOR` objects (separate OM objects, hwType 0xFF lines in config.txt) |

#### 4.3.2 Requests

DFM §2.3:

| Code | Reply |
|---|---|
| 01 | ACK |
| 02 | idx 0/0xFF → NACK; otherwise **hub record `AA 00 0A 01 0C 05 00 SN 01 XOR`** instead of ACK (always, even with no 1-Wire chip; §3.2) |
| 04 | records: DIN `00 01 01 bitmap`; at most one sensor per reply, round robin: `0B 03 00 idx v16` (only state 1, moved > 0.09 °C from the last reported value) before `0D 02 00 idx state` (only when the state changed; 0 lost, 1 OK, 2 = 85.00 °C); no sensor → no 1-Wire record; voltage `02 02 10 v16` when \|Δ\| ≥ 10 |
| 05 | SN |
| 07 | reset |
| 08 | SEEK after 0–98 ms |
| 0A | 1WIRE_DISC: next `idx 03 ROM0..7`, after the last `count 03 00×8`; NACK while scanning |
| 0B | DIN + voltage with bit_nr 0, no 1-Wire |
| 2A | marks every DIN changed, resets every sensor to the unreported state 3 (so the next replies send each state once – seen live after every CLU start, Z-824), ACK (also to the broadcast, L15) |
| F9 | version |
| FD | silent |

Record types:

| Type | Name | Rule |
|---|---|---|
| 04 | SET_INERTIA | t = (k·10) & 0xFF, > 100 → 100, 0 → 50; N = t/2 samples of 2 ms; N mod 8 = 0 bug → A-42. Replies: byte_nr ≠ 3 → NACK but processing continues; data[0] ≠ 0 → NACK; otherwise ACK (`proto_o_set_inertia` 0x330c) |
| 0F | SET_SM_GROUP | needs type = 0, ch < input count (4 in 1.1.4, 2 for MINI: hypothesis) and group ≤ 10000, else NACK; byte_nr < 4 → an extra NACK first; stores the low byte only; flash 500 ms later (`proto_o_set_dl_group` 0x2f74) |

Records are accepted in 0xF0 **and 0x10**.

**CLU side of the hub, the 1-Wire discovery and the sensor records (C, code-verified 2026-10-25):**

- **Hub record at SETLOCADDR:** `AA 00 0A 01 0C 05 00 SN0..SN3 01 XOR`; the CLU needs record type 0x0C first and
  the module's own SN in it, `hub_id` 1 = 1-Wire hub (§3.2 step 3). Without it no 1WIRE_DISC is ever sent.
- **1WIRE_DISC** `AA idx 0A XOR` (`one_wire_discovery` dump 353073-353120, `TFBus_OWRDiscoveryReq` dump 349960-349985):
  per hub at most **24** requests (`MAX_OW_REQUESTS`, `MOVS #24` dump 353104), one per send pass with the 20 ms
  window; the hub ends early with a reply whose ROM serial bytes 1..6 are all zero (`TFBus_2_0_HandleOneWireDiscovery`
  dump 351654-351690; 5.15.12 `FUN_000ba45c` N12:138193 and 5.15.24 ann:152396 the same test, re-read 2026-10-25;
  5.15.24 `one_wire_discovery` loads 24 requests per hub, ann:152924). Reply data: `idx type ROM0..ROM7`
  (L = 0x0B); the CLU stores ROM, family = ROM0, type = data 1, and keys the sensor by ROM1..ROM4 (LE32); 160 sensors
  per CLU. A NACK ("still scanning") costs one of the 24 requests and a 20 ms pause (§2.2). So up to 23 sensors plus
  the end reply, or 24 sensors, fit one hub: the tfbus limit of 20 (Q15) is inside it.
- **0x0B value** and **0x0D state:** `byte_nr` 3 and 2 exactly, or the CLU halts (§3.4). The CLU does not ask for
  values: the 60 s readout check only sets `force_retrive_status` (dump 374701-374745), which `TFBus_ModulePoll`
  clears without sending 0x0B (§2.2). So every value change must come in a STATUS reply.
- **CLU reaction to 0x0D** (`l1WireClass_Isr` vector 9, dump 313077-313106): state equal to the stored one →
  nothing; stored state 1 (connected) → OnDisconnect; else state 1 → OnConnect; then the state is stored. The
  detach of the hub stores state 3 (unreachable, §2.2), so after a re-attach the first `0D … 01` raises OnConnect
  again; this fits the MINI rule that resets every sensor to "unreported" on FORCEASK and at start (§4.3.2 row 2A,
  Z-824).

#### 4.3.3 Change replay and timing

DFM §2.5, §3, §4:

- **Change replay:** each input has a counter of edges.
  - c ≤ 1 → current level;
  - c = 2 → opposite of the last report;
  - c ≥ 3 → opposite, and c = 2.
- **DIN sampling:** 2 ms in the original; **5 ms in tfbus mode** (Q14, operator 2026-10-23: a deviation, entered in
  `docs/odstepstwa.md` in stage 3a).
- **Voltage:** 100 ms.
  - **Series 5 (C, CAP §13.2):** the production MINI 23 (1.1.10) sent **no supply record** in 27.8 h (none in the
    737 s of series 1 either) and its 1-Wire value 29 × (H: on change only); DFM 1.1.4 reports the voltage on a
    change ≥ 10 raw units (DFM: hypothesis 0.10 V). Which rule 1.1.10 follows is open (Z-929); A-114 (reported
    once) is the closer one if 1.1.10 never reports it.
- **1-Wire:**
  - one sensor read per second;
  - scan once at boot; at most 2 sensors in 1.1.4 (MINI 1.1.10 unknown); the tfbus MINI takes up to 20 per hub
    (Q15, operator 2026-10-23);
  - state 0 lost / 1 OK / 2 = 85.0 °C;
  - on return, the value is sent before state 1 in the same frame;
  - state and value change rules as `lib/modules/value_events` `hub_report.h` (`HubKind::DigitalInFm`); stage 3a
    reuses that logic for the records (keep the library dependency downward, or move the shared part to a `lib/`
    library both use – decide in 3a).
- **DL:**
  - starts after 5000 ms with no valid frame (except F1) on the bus;
  - while the CLU is lost, input changes are **not queued** (change counter forced to 0), so after the return the CLU
    sees only current levels;
  - group byte 1 → id 0xFF00 + input index; other groups are truncated to their low byte;
  - the address is never dropped.

#### 4.3.4 Hardware needed

| Part | Need | Board candidates |
|---|---|---|
| DIN | 2 inputs | **KC868-A2v3** (ESP32-S3 N16R8): DI1/DI2 (GPIO16/17, opto) |
| 1-Wire | 1-Wire bus | A2v3 free pin (e.g. GPIO 4–6) with `src/bsp/onewire_bus` in its own task (§5.2). The DS2482 bridge is not needed: it is transparent to the CLU |
| RS-485 | yes | A2v3 on board (U8, TX 7 / RX 15, automatic direction, Z-789; bias unknown, §2.1) |
| Relays | – | the A2v3 relays stay unused |

The A2v3 board spec has Wi-Fi off (Ethernet only). The tfbus variant turns Wi-Fi on and Ethernet off (Q5).

## 5. Firmware architecture

### 5.1 Directories and libraries

| Place | Content | Deps |
|---|---|---|
| `lib/tfbus/tfbus_link/` | frame codec: XOR, master parser per length table (SP table, 2.0 table), resync rules, record iterator, reply builder (≤ 32 B), SEEK slot calculators (IO8/SP and DFM forms), link state: address, contact timers, address-loss timer, DL-mode timer | std only |
| `lib/tfbus/tfbus_io8/` | IO_MODULE_DIN_8 model: request/record dispatch → replies, DIN window filter (reuse `lib/modules/din_module_filter` IO8 mode), report latch, DOUT mask + BLINK + fallback writes, voltage change rule, DL edges/F1 | `tfbus_link`, `din_module_filter` |
| `lib/tfbus/tfbus_din_mini/` | DIGITAL_INPUT_MINI_FM model: DFM filter (reuse `din_module_filter` DFM mode), edge replay, 1-Wire hub records and state machine (no driver), DL | `tfbus_link`, `din_module_filter` |
| `lib/tfbus/tfbus_smartpanel/` | SMART_PANEL_FM_4 model: 0x30/0x31/0x16–0x18 → `smartpanel::SmartPanelSnap` + `DrawCmdList`; blocks A/B/C queue; page navigation and events; NO CLU; DL; flash-copy codec | `tfbus_link`, `smartpanel_snap`, `smartpanel_panel`, `smartpanel_page` |
| `src/tfbus/tfbus.h` | **one public header**: `start()`, `status()` snapshot, `post_input()` (SP keys), `restart_link()` | – |
| `src/tfbus/link/` | UART driver, RS-485 mode, RX event task, TX, transmit guard | bsp, core |
| `src/tfbus/io/` | pin sampling at the module period, relay writes, ADC, 1-Wire driver glue | bsp, `src/bsp/onewire_bus` |
| `src/tfbus/store/` | NVS: DL groups, SP flash copy | core/config |
| `src/web/api_tfbus.cpp` | `GET /api/tfbus` (status), `POST /api/tfbus/reset_link` (`require_auth`) | tfbus |
| `web/` | dashboard card "Magistrala TF-Bus" + settings form section | – |

- **One tfbus image per board** (Q4 decided). The module type (SmartPanel / IO8 / MINI) is the setting
  `tfbus_module`, changed on the web or through the API, with a restart after the change.
  - The board limits the offered types (`kTfbus.module_types`): SmartPanel only with a display; IO8 / MINI only when
    the board has enough inputs and outputs.
  - Every type model the board offers is compiled into its tfbus image. A model the board can never offer is left
    out by a `features.py` entry on `kTfbus.module_types` (rule "unused code never in flash").
- `tfbus` is a new lib area. It goes in the "Functional areas" table of `docs/architektura.md` and in `[env]`
  `lib_extra_dirs` (`lib/tfbus`; checked by `verify.sh`).

### 5.2 Tasks

The rows below are new entries in `cfg::kTask*` (`app_config.h`). Board-dependent stack sizes go in `kStacks` (G8).

| Task | Core | Prio | Stack | Placement | Work |
|---|---|---|---|---|---|
| `tfbus` | 1 (0 is Wi-Fi/net) | **12**: above ui 4, cluplug 6, httpd 5 | `kStacks.tfbus` (4 KB) | **internal SRAM** (latency path; must not map flash, `check_flash_map` rule) | installs the UART driver (on core 1, so the UART ISR runs on core 1); blocks on the UART event queue; parses; builds and sends replies; **the only writer of the UART** |
| `tfmod` | 1 | 7 | `kStacks.tfmod` (4 KB) | internal | 1 ms tick (`vTaskDelayUntil`): DIN samples every 5 ms for every module type (Q14), BLINK deadlines, the DL 10 ms work, SEEK reply timer, voltage 100 ms, SP timers (thermostat 300/3000 ms, NO CLU 5000 ms, FreeDraw) |
| `tfow` | 0 | 2 | `kStacks.tfow` (3 KB) | PSRAM allowed (no flash mapping) | MINI only: 1-Wire scan at boot and one sensor per second through `src/bsp/onewire_bus`. Its RMT operations block for a whole transaction (reset ≈ 1 ms, scratchpad several ms), which would break 2 ms sampling in `tfmod`. Results go to the model under the lock |
| `ui` | as now | 4 | 9 KB | – | SP on a display board only |

**Transmit hand-off:**

- `tfmod` never touches the UART. A SEEK reply or a DL F1 frame is put into a 2-entry TX queue (≤ 32 B each), and
  `tfbus` is woken with a task notification.
- `tfbus` sends queued frames only when no request is being parsed and no reply is in progress. Replies to requests
  always win.
- The queue is `lib/tfbus/tfbus_guard` `tfbus_tx_queue` (with native tests); no `src/` code uses it before `tfmod`
  exists. It is kept for the IO8 and MINI stages (2b, 3), which create `tfmod` (2026-10-25).
- A SEEK reply is sent when its timer expires even if the address was set meanwhile: IO8 `tfb_poll` 0x2458, DFM
  `proto_seek_reply` 0x4734 and SP `tfb_send_seek_reply` 0x68d4 do not check the address at send time (2026-10-24).
- RX is ignored from TX start to TX done plus one character (R-L5).

**Shared state:**

- The model state is shared by `tfbus`, `tfmod` and `tfow` under one `rtos::MutexLock` with a 2 ms time-out.
  Critical sections are short: no I/O and no logging inside.
- The reply is built under the lock and sent after it.
- Lock order: model → none (the UART is touched only by `tfbus`).
- **Status for the web (core 0)** never takes the model lock. `tfbus` and `tfmod` publish a snapshot into a double
  buffer (sequence counter, atomics in SRAM), and `tfbus::status()` copies the stable half.

### 5.3 Watchdog

- New tasks `Tfbus`, `TfMod` and `TfOw`. Their stages are appended at the end of `supervisor::Stage`, never
  inserted, so existing numbers stay: `tfb_rx`, `tfb_tx`, `tfm_tick`, `tfo_scan`, `tfo_read`.
  - `tfbus` feeds on every event and on the 100 ms queue time-out.
  - `tfmod` feeds every tick.
  - `tfow` calls `mark()` per device.
- **Task slots (Q2 decided, operator 2026-10-23: option a):**
  - `supervisor::Task` has 7 entries in every production image (`src/core/supervisor.h:40-55`); only `TfbusSniff`
    is under `#if`.
  - `kMaxTasks` = 8 (`src/core/supervisor/state.h:40`).
  - Stage 1c raises `kMaxTasks` to 10 and bumps `RtcDiag` `kVersion` (9 → 10) for every image. The stored crash
    report of the old layout is dropped once at the update.
  - New `Task` entries and stages are appended, never inserted.
- No restart on bus silence: a silent bus is normal (no CLU means DL mode).

### 5.4 Real-time path (reply deadline)

- **Deadline:**

  | Bound | Value |
  |---|---|
  | Hard | 20 ms CLU time-out |
  | Target | ≤ 2 ms at p99.9 |
  | Original | ≈ 0.35 ms |

- **UART set-up:**
  - RX FIFO full threshold 32 (> longest master frame of 30 B);
  - `rx_timeout_thresh` = 2 symbols (time-out event ≈ 174 µs after the last byte): **only a wake-up** of `tfbus`,
    which then feeds the received bytes to the parser; it never marks the end of a frame (Z-808).
  - The frame end is the header length and the XOR (R-L2). A pause inside a frame (seen up to ≈ 190 ms in series 5,
    CAP §13.3; no time limit of our own) only produces a further wake-up with the rest of the frame.
  - A complete request is therefore seen ≈ 174 µs after its last byte, inside the originals' 0.30–0.43 ms (L12),
    so no per-byte interrupts are needed.
  - `uart_driver_install` runs inside `tfbus` on core 1.
- **Stale request (A-119 extension, operator 2026-10-25, Z-837):** a request frame that is complete while further
  received bytes already wait behind it (in the same read chunk or the driver's ring) is neither applied nor answered
  and counted in `stale_requests`: the CLU has moved on (replay or next frame), a reply would land in the next
  window (R-L3). Never happens while the task keeps up.
- **Arrival bound (Z-838):** an event already queued when the task asks for it is dated back to the start of the
  task's previous loop pass (`guard::arrival_upper_bound`); the reply window and the latency count from there.
  `loop_busy_max_us` shows the longest pass. The task's log lines wait until no byte and no event is waiting.
- **Read and wake (Z-839):** each data event reads every byte buffered in the driver (at least the event's size,
  at most the ring per call); the screen's wake is a semaphore in a queue set with the UART event queue, never an
  entry of that queue.
- **Measured budget for the task path:** not measured. Hypothesis: 50–200 µs ISR→task on an idle core 1, plus TX
  start.
- **Risk 1 – flash operations (Q3 decided):**
  - The UART ISR is in flash: `CONFIG_UART_ISR_IN_IRAM` is off in both prebuilt SDKs
    (`framework-arduinoespressif32-libs/esp32/sdkconfig:1148`, `esp32s3/sdkconfig:1781`), and the project cannot set
    it.
  - In RS485 half-duplex mode the DE (RTS) release after TX done happens in that ISR (R-L1, to confirm in `uart.c`).
  - **Plain ESP32 (no XIP from PSRAM):** every flash erase or write freezes the cache and every non-IRAM ISR and
    task. That covers OTA writes, NVS writes (settings save, Wi-Fi driver NVS, DL groups, SP copy) and LittleFS. If
    it happens while a reply is on the wire:
    - **DE stays high** for tens to hundreds of ms and jams the whole bus;
    - the `tfbus` task and the transmit guard freeze too.
  - **ESP32-S3 with PSRAM XIP (`qio_opi`):** the flash functions of this SDK do not disable the caches or the
    non-IRAM interrupts (Z-806, hypothesis until 166.10/166.11 pass), so the ISR keeps running.
  - **Rule (operator 2026-10-23, Q3):** plain ESP32 boards without PSRAM are allowed for tfbus. On them our own
    UART ISR **and** the transmit guard in IRAM are **mandatory**, not a fallback, so DE is released even while the
    cache is off. S3 + PSRAM (XIP) boards may use the driver/task path first and switch to the IRAM ISR only if
    R-L4 fails (Q10).
  - Even on S3, NVS writes happen only where the original writes flash (DL group change + 500 ms, SP config copy);
    the overflow counter shows any loss.
- **Risk 2:** Wi-Fi bursts run on core 0 and do not touch core 1.
- **Risk 3:** LVGL on core 1 (SP on LCD) runs below the `tfbus` priority and is pre-empted.
- **IRAM ISR** (mandatory without PSRAM; on S3 only if R-L4 fails, Q10): our own UART ISR in IRAM (`esp_intr_alloc` with `ESP_INTR_FLAG_IRAM`,
  `uart_ll`) parsing and replying in the ISR, like the originals.
  - CLAUDE.md §2 forbids locks in ISRs. The model then needs a lock-free design: ISR-owned link state, a
    `portMUX` spinlock for the few fields `tfmod` writes, and RMW atomics only in SRAM. This is a listed rule
    exception for operator approval.
- **Boot to bus-ready:** UART and model start before Wi-Fi and the web server, ≤ 1 s from reset (hypothesis). This is
  well inside the CLU's re-addressing path (§3.7).

### 5.5 Settings (`lib/core/settings_model`)

New group `tfbus_*`: fields, defaults, validation and JSON in the flat struct, plus `validate_tfbus(s, TfbusChoices)`
with board choices as a parameter (G5). Same fields on every board (G6); the form is shown only with
`tfbus_slave`.

| Key | Type | Default | Validation |
|---|---|---|---|
| `tfbus_module` | enum (`smartpanel`, `io_din8`, `din_mini`) | first type of `kTfbus.module_types` | must be offered by the board (validation gets the board mask as a parameter, G5); change → restart (Q4) |
| `tfbus_sn` | u32 | derived from the MAC (low 32 bits, Q7) | ≠ 0, ≠ 0xFFFFFFFF |
| `tfbus_baud` | u32 | 115200 | 9600…250000 (Z-804; hidden "advanced") |
| `tfbus_supply_v` | u16 (0.01 V) | 2400 | 0…3000; used when the board has no supply ADC (operator value, D-38 precedent) |
| `tfbus_temp_c`, `tfbus_light` (SP) | i16 0.1 °C / u16 0.1 % | 210 / 0 | only without a sensor (A-12 precedent, Q13) |

- Not settings:
  - pins: board spec;
  - DL groups and SP copy: module state in NVS, not user settings; shown read-only.
- Wi-Fi, admin password, OTA and log stay as today.

### 5.6 Web dashboard and log

`GET /api/tfbus` returns:

- `module` (type, hwType/fwType/fwApiVer, fwVer reported, SN);
- `link`: address or `null`, `clu_seen` (ms since last contact), `mode` (`addressed`, `unaddressed`, `dl`, `no_clu`
  for SP), baud;
- `counters`: frames ok, own frames, replies, ACK/NACK sent, broadcast replies (FORCEASK, expected), XOR errors, framing errors, FIFO overflows, SEEK
  replies, resets, F1 sent/received, transmit-guard trips;
- reply latency min/avg/max (µs, measured from the RX time-out event to TX start);
- `last_frame` (hex, ≤ 32 B, time);
- `io` (DIN raw/filtered/latched, DOUT mask, voltage, Inertion per channel, DL groups);
- SP: page, configured pages, pending blocks.

Dashboard rules:

- The dashboard shows every anomaly (CLAUDE.md §7): no CLU seen > 5 s, address lost, XOR errors rising, transmit
  guard trip, deadline > 15 ms.
- Polish UI texts.
- Logs (`kTag = "tfbus"`): state changes only (addressed with idx, address lost, DL on/off, NO CLU, reset request,
  transmit-guard trip). No per-frame logs.

### 5.7 Board spec additions

The tfbus class of a board (§1.3): a `kVariant_<id>_tfbus` with `Firmware::Tfbus` and the feature set
`kFeatures_tfbus`.

- `kFeatures_tfbus`: `clu=false`, `tfbus_slave=true`, `lua=false`, `mqtt=false`, `ethernet=false`, `wifi=true`,
  `psram` as the board (PSRAM first where present), `display` per board, `smartpanel` only with a display;
  `rs485` and `onewire` false until the stage that builds their code (1c, 3b), so `/api/status` lists no feature
  without code and routes. In every class `mqtt` and `modbus` need `clu`, `mqtt_tls` needs `mqtt` (rule 25).
- New `TfbusSpec kTfbus`:
  - UART unit, TX, RX, DE (0xFF = auto direction): the native transceiver, or the external converter on a board
    without one;
  - `module_types` (bools io_din8 / din_mini / smartpanel): the types this board may offer (§5.1);
  - DIN sources (pin or expander port, active level), DOUT sinks, 1-Wire pin, optional supply ADC channel + divider,
    SP key pins/LED pins;
  - `din_sample_ms` per module (5 / 2).
- `kStacks`: new members `tfbus`, `tfmod` and `tfow` (G8).

Every full/lite feature set gets `tfbus_slave=false`, `clu=true` and `mqtt` as today. A board that offers no tfbus
class has an empty `kTfbus` (`check_spec_fields`).

### 5.8 Compiled out (new `features.py` entries)

| Entry | Excludes |
|---|---|
| `clu` (requires clu) | `src/grenton/` (all), `src/plugins/` (host, esp32, pcf857x as plugin, rs485 plugin, modbus, onewire plugin), `src/web/api_grenton*.cpp`, `api_plugins.cpp`, `api_modules*.cpp`, `api_modbus.cpp`; libs `lib/clu/*`, `lib/proto/grenton_*`, `telnet_*`, `tftp_server`, `mfs_name`, `modules/grenton_devices`, `module_logic`, `modules_objects`, `button_timing`, `value_events`, `plugins_*`, `smartpanel_objects` |
| `mqtt` (requires mqtt) | MQTT client, `mqtt_task` |
| `tfbus_slave` (requires tfbus_slave) | `src/tfbus/`, `src/web/api_tfbus.cpp`, `lib/tfbus/tfbus_link` |
| `tfbus_io8` / `tfbus_din_mini` / `tfbus_smartpanel` (require `tfbus_slave` and `tfbus_types.<type>` from `kTfbus.module_types`) | the module libs a board can never offer |

- The PCF8574 and 1-Wire drivers are needed as plain bsp drivers (`src/bsp/onewire_bus`, a `src/bsp/pcf857x` split
  out of the plugin; hypothesis about its current structure, check before stage 2).
- `check_symbols.py` gets two more checks: no `lua_*` and no `grenton::` symbols in a tfbus image.

## 6. Hardware requirements

**Memory alone does not need PSRAM** (module state < 1 KB, SP model ≈ 45 KB). The operator allows tfbus on boards
without PSRAM (2026-10-23, Q1/Q3): every board may offer lite and tfbus, and boards with PSRAM also full.

- On S3 + PSRAM, XIP keeps the UART ISR running during flash writes, and PSRAM is used first as everywhere.
- Without PSRAM, the IRAM UART ISR and IRAM transmit guard are mandatory (§5.4).
- `validate()` rule 8 (`!psram` → `!lua && !display && !smartpanel && !assets`) holds for the tfbus sets as it is: a
  SmartPanel needs a display board, and every display board has PSRAM.

**Measured (0.5.19, stage 1a skeleton, `waveshare-s3-rs485can-n16r8-tfbus`, operator build 2026-10-23):** image
1 483 066 B after the review fixes and the settings cut (first build 1 507 706 B; 28.3 % of the 5 MB app slot; full
image of the same board 2 602 994 B), static internal RAM 55 176 B (`.data` 26 472 B + `.bss` 28 704 B of the first
build; full 65 132 B), IRAM 83 455 B (first build). `check_symbols.py`: OK, no Lua, `grenton::`, `plugins::`,
`modbus_model::`, `onewire_model::`, `mqtt_model::` symbols and no CLU statics; the Grenton and MQTT settings groups
and the `mqtt.js`/`modbus.js` page scripts are left out. Still linked through the shared core: `time_zones`
(`net/time.cpp`, `config_store`, `settings_model`) and `clu_watchdog_log` (`core/supervisor/boot.cpp`, `wdt.cpp`).
**Measured (0.5.20, stage 1c, operator build order 2026-10-24):** image 1 506 942 B (+23 876 B over 0.5.19: the
`tfbus` task, UART driver use, link, guard, statistics, status JSON and the API routes; 28.7 % of the 5 MB app slot),
static internal RAM 55 248 B (+72 B); full image of the same board 2 606 358 B / 65 180 B (+3 364 B / +48 B), lite
`kc868a8-n4` 1 681 390 B / 43 552 B (+3 104 B / +48 B; 1 678 286 B / 43 504 B at 0.5.19). Zero warnings in project
code, `check_symbols.py --env` OK for all three.
**Measured (0.5.21, stage 1d-2, standing build order for tfbus stages):** Touch-LCD-4.3 tfbus
(`waveshare-s3-lcd43-n16r8-tfbus`, SmartPanel model, service screens, no SmartPanel screen yet) 1 946 322 B (37.1 % of
the 5 MB app slot), static internal RAM 56 720 B; RS485-CAN tfbus 1 512 326 B / 55 280 B (+5 384 B / +32 B over 0.5.20:
the owner rules, the per-type transmit rule, the copy store and the new status fields; the SmartPanel model is not in
this image); full RS485-CAN 2 606 358 → 2 607 726 B / 65 180 → 65 196 B; lite `kc868a8-n4` 1 681 390 → 1 682 698 B /
43 552 → 43 552 B. Zero warnings in project code, `check_symbols.py --env` OK for all four.
**Measured (0.5.21, stage 1d-3, standing build order for tfbus stages):** Touch-LCD-4.3 tfbus with the SmartPanel
screen fed by the module model 1 946 322 → 2 047 482 B (+101 160 B: the stage-4 screen, its page and panel libraries,
the snapshot hand-off and the touch input; 39.1 % of the 5 MB app slot), static internal RAM 56 720 → 57 384 B;
the snapshot (`SmartPanelSnap`) is 16 116 B, four of them in one PSRAM block (64 464 B: the two halves, the
`tfbus` task's staging copy, the `ui` task's scratch copy). RS485-CAN tfbus 1 512 606 B / 55 288 B; full RS485-CAN 2 607 854 B / 65 196 B; full Touch-LCD-4.3
(`waveshare-s3-lcd43-n16r8`, screen source adapter) 3 148 594 B / 67 756 B; lite `kc868a8-n4` 1 682 826 B /
43 552 B. Zero warnings in project code, `check_symbols.py --env` OK for all five.
The figures below for the skeleton are replaced by these measurements; the per-module
rows stay estimates until stages 2–4.

The estimates below were made before that measurement. They come from:

- `docs/targets.md`: the LITE kc868a8 image is 1.74 MB (with Ethernet, lwIP, MQTT, static engine, plugins); the
  DevKitC full image is 2.5 MB;
- S3 static RAM ≈ 63–65 KB;
- web page 174 KB gzip;
- the SP figures in §4.1.

| Item | IO8 | MINI (+1-Wire) | SP on OLED 128×64 | SP on LCD 800×480 | full (today) | lite (today) |
|---|---|---|---|---|---|---|
| CPU | ESP32 (IRAM ISR mandatory) or ESP32-S3 + PSRAM | same | same | ESP32-S3 + PSRAM (RGB LCD) | ESP32-S3 | ESP32 |
| App image | ≈ 1.1–1.4 MB (Wi-Fi ≈ +0.5 MB vs Ethernet; no Lua, no CLU stack) | ≈ 1.1–1.4 MB | ≈ 1.3–1.6 MB (icons 33 KB, 1-bit fonts, no LVGL) | ≈ 2.0–2.5 MB + 2 MB assets partition | 2.5–3.0 MB | 1.74 MB |
| Flash needed | 4 MB would do (2 OTA slots of ≈ 1.9 MB); candidate boards have 16 MB | same | same | 16 MB | 16 MB | 4 MB |
| Internal RAM, firmware use | ≈ 120–160 KB: Wi-Fi + lwIP + httpd ≈ 90–110 KB, tasks ≈ 30 KB | same | same; SP model in PSRAM | as stage 4 | ≈ 65 KB static + heap | 328 KB DRAM, 24 KB reserve |
| PSRAM | not needed; a few KB used where present | same | not needed (≈ 45 KB used where present) | 8 MB (LVGL pool, 0.75 MB framebuffers, 147 + 74 KB OLED buffers) | required | none |
| RS-485 | transceiver with DE (pull-down at power-on) or automatic direction (bias check, §2.1) | same | same | board SP3485 (automatic direction, A/B only) | – | – |
| I/O | 8 DIN + 8 relays | 2 DIN + 1-Wire pin (up to 20 sensors per hub, Q15: ≈ 20 × 16 B sensor records, under 1 KB) | 4 keys (+ LEDs, buzzer optional) | touch | – | – |

**Candidate boards:**

**Boards and offered module types (Q5 decided).** Every board gets one tfbus env; the RS485-CAN is first (stage 1a),
the Touch-LCD-4.3 comes in stage 1d-2, the others in stage 5. The offered types follow from the board facts below (`kTfbus.module_types`); a row
marked "to confirm" is checked against the board files in stage 5.

| Board | RS-485 | PSRAM | SmartPanel | IO8 (8 DIN + 8 DOUT) | MINI (2 DIN + 1-Wire) |
|---|---|---|---|---|---|
| Waveshare RS485-CAN (bench) | native, DE GPIO21 (R22 → pull-down, Q8) | yes | no (no display) | no (14 free GPIO, no expander) | **yes** (GPIO 1–14) |
| Waveshare Touch-LCD-4.3 | native, automatic direction, A/B only | yes | **yes** | no (only GPIO6 free) | no (only GPIO6 free) |
| DevKitC N16R8 | external converter (UART1 17/18, DE 16) | yes | no | **yes** (26 header pins, to confirm) | **yes** |
| KC868-A2v3 | native U8, automatic direction (Z-789) | yes | later: OLED SSD1306 build (Q13) | no (2 relays, 2 DI) | **yes** (DI1/DI2 + a free pin for 1-Wire) |
| KC868-A8 | **external converter**, pins to choose among the free GPIO (board fact, stage 5) | **no**: IRAM ISR mandatory | no | **yes** (DI1–DI8, K1–K8 on PCF8574) | **yes** (2 expander inputs + 1-Wire `ow1` GPIO14) |

**Reduction against full:**

- no Lua heap (2 MB);
- no CLU stack, about half the image;
- internal RAM well below today's;
- PSRAM stays only as the XIP platform.

The hardware requirement itself (I/O, flash size) would fit a 4 MB plain ESP32 once the IRAM ISR exists.

## 7. Deviations from the original modules (candidates for `docs/odstepstwa.md`)

- Numbers continue the register: highest today A-110 and I-32. The numbers below are proposals and are fixed when
  entered.
- **Process:** each stage enters its own deviations in `docs/odstepstwa.md` (ch. 1 for operator approval, ch. 2 for
  "impossible" with proof). It adds the `CHANGELOG.md` deviation lines and the `docs/zgodnosc.md` rows **before its
  commit** (CLAUDE.md §9.6). The "Stage" column says where each one is entered first.

| # | Deviation | Register | Stage |
|---|---|---|---|
| I-33 | No firmware update over the bus. 0xFD → silent, no boot mode; FA–FE ignored; update by OTA | ch. 2 (images are for LPC/PSoC; bootloader protocol unknown) | 1c |
| A-122 | Reply latency ≈ 0.2–2 ms (task path) instead of ≈ 0.35 ms from the ISR, until measured; always < 20 ms | ch. 1 (drop it if measured equal) | 1c |
| A-112 | DE released after the last stop bit (hardware RS-485 mode), not 1 character early (DFM) or 1.6 characters late (IO8) | ch. 1 | 1c |
| A-113 | RESET 0x07 and a crash-free protocol reset: power-on state of the type without a chip restart, so Wi-Fi and web stay up. 1c covers the TF-Bus 2.0 reset; 1d extends it to the SP "reboot when the CLU returns" | ch. 1 | 1c, 1d |
| A-119 | Transmit guard (bus-safety stop), an addition that never triggers in normal use | ch. 1 | 1c |
| A-120 | Wi-Fi configuration and monitoring interface (web page, JSON API, OTA, log): the original modules have only RS-485 | ch. 1 | 1c |
| A-121 | Configurable line rate (default 115200, Z-804) | ch. 1 | 1c |
| A-123 | (not approved, operator 2026-10-24: no bench mode; until a type model exists the tfbus image only listens) Bench mode: link-only answers while a setting is on | – | 1c (dropped) |
| A-116 | SP sensors and buzzer: temperature/light = operator values (settings `tfbus_temp_c`, `tfbus_light`) through the original sampling and report rule; no buzzer on the LCD board (a GPIO piezo is possible) (precedents A-12, A-31, I-9, I-10; approved by Q13). Swipes as gestures are a separate entry of stage 1d-3, proximity = touch presence one of stage 1e | ch. 1 (optional hardware exists, so not "impossible") | 1d-1 (swipes: 1d-3; proximity: 1e; new numbers) |
| A-117 | SP display: 800×480 LCD with ×3 rendering and skin (as stage 4, A-40 fonts), or a real 128×64 OLED; touch fields = the four CapSense keys, the key LEDs drawn on screen (approved 2026-10-24, Q9) | ch. 1 (extends A-40) | 1d-3 |
| A-127 | SP gestures: LEFT/RIGHT finger swipes enter the model as the classified IR gestures; UP/DOWN not posted (approved 2026-10-24 for left/right, Q11) | ch. 1 (precedent A-39) | 1d-3 |
| A-118 | SP flash copy and DL groups in NVS: same contents, other medium | ch. 1 | 1d |
| I-35 | SP 0x11/0x12: the generic output bits 5–7 (shift register) are stored, but there are no such outputs | ch. 2 (no hardware) | 1d |
| I-34 | IO8: no mains zero-cross sync (the boards have no ZC input). The original's own no-ZC fallback (direct write) applies; SET_FREQUENCY is stored only | ch. 2 (no ZC hardware) | 2b |
| A-114 | PowerSupplyVoltage = operator value (default 24.00 V) where the board has no supply divider. Reported once, then on FORCE_GET_STATUS (original: on every raw change) | ch. 1 (precedent D-38/P-2) | 2a |
| A-115 | MINI behaviour from DIGITAL_IN_FM 1.1.4 (stand-in); the 1.1.10 fixes are unknown (A-42 decision: do not reproduce dead or stuck inputs; sensor limit per Q15) | ch. 1 (extends A-42, Z-505) | 3a |
| (MINI 5 ms) | MINI inputs sampled every 5 ms instead of 2 ms (Q14, approved by the operator 2026-10-23) | ch. 1 | 3a |

Capture series 5 (2026-11-02, CAP §13) adds no new candidate. It supports A-122 (the fastest originals lose a reply
head now and then, Z-928) and, if MINI 1.1.10 never reports its supply, A-114 (Z-929).

Not deviations, listed so nobody "harmonises" them:

- IO8 address timeout 10 s, DFM none, SP reboot (reproduced as A-113);
- `SwitchOff(t)` ends ON in tfbus (original), unlike full (Z-501).

## 8. Test plan

### 8.1 Native tests

New `test/native/tfbus/test_*`. Changed lines ≥ 90 % line and ≥ 80 % branch coverage
(`platform/scripts/test/coverage.sh --diff`).

- **`tfbus_link`:**
  - XOR, both length tables, record framing, 30/32 B limits;
  - resync cases: garbage, `AA AA`, bad XOR mid-stream, half frame, own echo `AA 00 …`;
  - SEEK slot formulas against hand-computed tables (never multiple of 100 ms; 0–98 ms);
  - address set/NACK rules, contact rules per type, 10 s address loss (IO8), 5 s DL entry;
  - CLU-driven sequences of §2.2 (from DUMP, 2026-10-25): a byte-equal replay of the last request is answered
    again; a configured start (RESET, FORCEASK replayed after a collision, SETLOCADDR without SEEK, STATUS, the
    configuration) gives exactly one reply per request frame; every reply ≤ 32 B;
  - stale requests (§5.4, Z-837; `test_tfbus_owner`): `test_stale_status_replay_answered_once`,
    `test_stale_status_then_other_module`, `test_single_frame_not_stale`, `test_stale_setlocaddr_not_applied`;
    `test_tfbus_guard` `test_request_is_stale`;
  - arrival bound and loop pass (§5.4, Z-838): `test_tfbus_guard` `test_arrival_upper_bound`,
    `test_window_from_arrival_bound`; `test_tfbus_stats` `test_loop_busy_max`.
- **`tfbus_io8`:**
  - every request/record → exact reply bytes;
  - Inertion table of IO8 §3.1 (incl. v 1–4 per A-42);
  - latch "first change latched";
  - BLINK toggle-once incl. `SwitchOff(t)` → ON;
  - per-record ACK count;
  - voltage on change / forced;
  - DL events 0/1/2 at 200 ms, F1 apply only in DL mode.
- **`tfbus_din_mini`:**
  - hub record on SETLOCADDR, edge replay c = 0..4, filter table of DFM §3.1;
  - 1-Wire records (value before state, one sensor per reply, round robin), 1WIRE_DISC sequence;
  - every 0x0B record has `byte_nr` 3 and every 0x0D record `byte_nr` 2 (the CLU halts on any other value, §3.4;
    `RecordReply::add` refuses others, `test_tfbus_link` `test_records_onewire_rules`,
    `test_records_output_analog_rules`, `test_records_full_frame_unchanged`, Z-840);
    hub record SN = own SN; 1WIRE_DISC with 20 sensors ends with the all-zero reply within 21 requests (CLU limit
    24, §4.3.2);
  - 0x10 records.
- **`tfbus_smartpanel`:**
  - each 0x31 sub → snapshot/draw list;
  - block A/B/C priority and clearing, ACK when idle;
  - C refused while pending;
  - configuration-complete rule, NO CLU entry/exit, DL;
  - thermostat cycle via `therm_page`; group reply in the 5.15.24 layout `13 13 00 page obj FE 00 07 v0..v6`
    (§4.1.3) and the 5.13.02 form (value 0, no marker) → single gets at once.
- **Trace replay:** every capture the sniffer produces (`tools/tfbus-sniff/decode.py` output) becomes a fixture.
  This is the main conformance test. The model is fed the CLU frames sent to a real module's address and its replies
  are compared with the real ones:
  - **IO8 (2.0.2 on both sides, F-08): byte-equal**, except the voltage value (A-114) and fields that depend on
    input timing.
  - **SmartPanel** (production 6.1.8 / fwApiVer 6, P-3; model 7.0.6):
    - excluded frames: the GET_VER reply, the SEEK reply (fwApiVer byte);
    - excluded content: the thermostat traffic that differs between 6.x and 7.0.6 (group read 0xFE), sensor values in
      block A (A-116), block A bytes 8–9;
    - every other reply must be byte-equal.
  - **MINI** (production 1.1.10; model DFM 1.1.4):
    - excluded frames: the GET_VER reply;
    - excluded content: the voltage value, 1-Wire records beyond the model's sensor limit, records that depend on the
      1.1.10 fixes (A-115);
    - every other reply must be byte-equal.
  - The exclusions are listed in the fixture file, one line each with its reason.

### 8.2 Bench test (PC master + sniffer)

Bench bus: no real CLU is needed. The set-up:

- the board running the tfbus image;
- a **PC master**: `tools/tfbus-master/` (Python, created in stage 1c) drives a USB-RS485 adapter and replays CLU
  frames from captures (RESET, SEEK, SETLOCADDR, STATUS cycle, records, FORCEASK broadcast);
- the sniffer board on the same pair to time the replies.

A PC adapter is preferred over a second ESP board: it needs no firmware, and the captures replay directly.

Pass criteria:

- reply bytes equal to the trace (exclusions of §8.1);
- reply start p99.9 ≤ 2 ms, max < 15 ms over 100 000 polls while the web page is open;
- also during an OTA download and repeated settings saves: on S3 + PSRAM (XIP) boards with the task path, and on
  boards without PSRAM with the mandatory IRAM ISR and transmit guard;
- no transmission without a request, except the SEEK reply, DL frames and the broadcast answers of R-L3;
- no own F1 echo reaches the model (R-L5);
- DE low through power-on, EN, OTA and crash restart (scope or the sniffer's line-error counters);
- on automatic-direction boards: 1 bits readable by the sniffer with the bench bias removed and fitted (§2.1).

### 8.3 Real-CLU acceptance (operator steps)

**Acceptance on the house bus with the house CLU (operator 2026-10-23, Q11).**

- `CLU100000002` / `test.omp` is the **openClu's own emulated CLU identity** (`docs/grenton.md` start), not hardware.
- The tests run on the house TF-Bus with the house CLU 220000001. The operator sends the OM configuration himself,
  at his own risk. Agents never send OM configuration and never use TFTP to the real CLU.

Steps (operator):

1. Bench (8.2) passed. DE pull-down fix on the board (Q8). Termination off, bias per §2.1.
2. Connect openClu to the house TF-Bus with the CLU off. Wiring and supply per Q9.
3. Power the CLU. The dashboard shows: addressed (idx), CLU seen < 1 s, XOR errors 0, one broadcast reply counted
   (FORCEASK).
4. In OM: discover modules on the house CLU. Expected: the new module with the configured SN, the type per §3.1, and
   fwVer as in §3.1.
5. The operator adds a small script to the house project (DIN OnClick → DOUT Switch; SP pages) and sends it.
6. Per module, the checklist of §4.x:
   - every DIN event (Click/Short/Long/Hold) at Inertion 0/100/500;
   - every DOUT method incl. `Switch(t)` / `SwitchOff(t)`;
   - PowerSupplyVoltage;
   - 1-Wire sensor connect/disconnect;
   - SP: all page types, texts, icons, FreeDraw, thermostat page, LED modes, beep.
7. Pull A/B for 6 s: DL mode starts, and F1 broadcasts show on the sniffer.
   - IO8 drops its address after 10 s.
   - Reconnect: the CLU re-addresses through `TFBus_ModulePoll`, and the sniffer shows Inertion being re-sent.
     Expected (§2.2): 3 replays of the missed STATUS, then SETLOCADDR with the old index in the next two rounds and
     every 3 s after that; after the ACK one STATUS reply, then the settings of every object of the module.
   - Also restart openClu (OTA): the same re-address path.
8. CLU reset from OM: RESET broadcast, rediscovery, same address order.

### 8.4 `docs/testy.md` sections to add

The highest section today is 166. New sections:

| Section | Content |
|---|---|
| 167 | tfbus bench link (8.2) |
| 168 | SmartPanel on the house CLU (Q11) |
| 169 | IO_MODULE_DIN_8 on the house CLU (Q11) |
| 170 | DIGITAL_INPUT_MINI_FM + 1-Wire on the house CLU (Q11) |
| 171 | DE at power-on and bus bias per tfbus board (R-L6, §2.1) |
| 172 | SmartPanel module on the bench, Touch-LCD-4.3: part A bus (8.2; the transmit part of 167, stage 1d-2), part B screen (stage 1d-3) |

## 9. Staged implementation plan

Rules for every stage:

- Each stage is one executor task.
- Native tests and lizard are part of every stage.
- **Firmware builds run only on the operator's order:** the acceptance items that need an image (1a, 1c, 1e, 2b, 3b)
  wait for that order.
- Each stage enters its own deviations (§7, column "Stage") with `CHANGELOG.md` and `docs/zgodnosc.md` rows
  before its commit.

| Stage | Content | Acceptance |
|---|---|---|
| 0 | Captures (operator, sniffer 0.5.18): house bus ≥ 1 h including a CLU restart (RESET/SEEK/SETLOCADDR/FORCEASK), OM "send configuration" (by the operator on the house project, as done anyway), SmartPanel page changes and thermostat, IO8 outputs switched (Z-504), MINI with 1-Wire. Decoder summary per §10.2 | Z-804 and Z-504 answered in `docs/grenton.md` (F entries) and TF2 §7; timing table filled (poll period, reply latency of the originals, inter-frame gap) |
| 1a – **done 2026-10-23, 0.5.19** (commits on `op/tfbus`: `0679e8b7`–`c925aaa5` the stage, `5fd9986a` build fix, `041cc971` measured image, `dda88ab9`–`8d3e218f` and the CHANGELOG/spec housekeeping after it: review fixes) | Variant mechanism per Q1 (§1.3): `Firmware` enum, per-class feature sets, `Variant::firmware`, `board_select.h`, `bin_layout.py`/`copy_bins.py`, `board_features.py`, `check_targets.py`, `check_symbols.py`; new `Features` fields `clu`, `mqtt`, `tfbus_slave`; `kTfbus` block; `features.py` entries `clu`, `mqtt`, `tfbus_slave`; first env `waveshare-s3-rs485can-n16r8-tfbus`; skeleton `src/tfbus/` (public header; `start()` drives and holds DE low, R-L6); lib area `tfbus`; `docs/architektura.md`, `docs/targets.md`. | native tests, lizard, `check_targets.py`, `board_features.py --check-all` green. **With an operator build order:** tfbus image without `lua_*`/`grenton::` symbols; size and free internal heap measured into `docs/targets.md` (§6 estimates replaced) |
| 1b – **done 2026-10-24** (commits on `op/tfbus`: `ac4d4b80`–`f03cf64b`, docs in the commit after them) | `lib/tfbus/tfbus_link` (framers per module flavor, XOR, records, reply builder, SEEK slots, link rules for SETLOCADDR / RESET / FORCEASK / broadcast / contact / address loss, type reply interface) + native tests with capture vectors; `lib/tfbus` in `lib_extra_dirs`; capture vectors from `tools/tfbus-sniff/make_vectors.py` | coverage ≥ 90/80 %; every capture vector passes (V31, CLU restart window 1137.0–1143.0 s of `c000013.bin`: 3 STATUS frames to the MINI at 23, not 10) |
| 1c – **code done 2026-10-24, 0.5.20** (commits on `op/tfbus` after `3776b37d`; the build, testy 167 and 171 wait for the operator) | `src/tfbus/`: UART on core 1 (TfbusSpec pins; the `rs485` feature stays off: it gates the CLU's RS485 plugin), `tfbus` task, RX blanking, transmit guard, latency statistics, supervisor slots (`kMaxTasks` 10, `RtcDiag` version bump, Q2), `tfbus` block in `/api/status` + `GET /api/tfbus` + `POST /api/tfbus/reset_guard`, dashboard card, settings `tfbus_module` / `tfbus_sn` / `tfbus_baud` (Q4, Q7, A-121); the TX hand-off queue for `tfmod` as a tested library (`lib/tfbus/tfbus_guard`, wired with stage 2b). **Listen only** until a type model exists (operator 2026-10-24: bench mode A-123 not approved; the guard refuses every frame, TX and DE are not routed to the UART); `tools/tfbus-master/` (PC master, used from stage 1d); deviations I-33, A-112, A-113, A-119, A-120, A-121, A-122. The IRAM ISR mandatory without PSRAM comes with the first such env (stage 5, KC868-A8) | native tests. **With a build order:** testy 167 (receive-only bench check: frames decoded, nothing transmitted), 171 |
| 1d-1 – **done 2026-10-24, 0.5.21** (commits on `op/tfbus`: `f5d6317a`–the CHANGELOG commit after it; lib only, no build) | `lib/tfbus/tfbus_smartpanel` model (requests, blocks incl. boot block A, NO CLU and the reboot on CLU return, DL, page/key/display/free-draw logic, operator sensor values, flash-copy codec, `SmartPanelSnap` fill) + tests; two `tfbus_link` hooks: `Module::on_rx_activity()` (the `prox_invalidate()` call that SP `tfb_rx_byte` 0x64d8 makes on every byte from the 4th of a frame to the own address or broadcast) and `Module::on_contact()` (reboot on CLU return); deviations A-113 (SP part), A-116 (sensors, buzzer), A-118, I-35 | native: every SPP row covered; trace replay of the stage-0 SP captures (exclusions of §8.1); coverage ≥ 90/80 % |
| 1d-2 – **code done 2026-10-24, 0.5.21** (commits on `op/tfbus`: `47db521d`–the CHANGELOG commit after `f1830372`; built, bench tests wait for the operator) | transmitting per type (SmartPanel only; other types stay listen-only), the model in the `tfbus` task (no `tfmod` yet; `link.poll()` skipped while the model's main loop is blocked, Z-820), NVS store of the flash copy, settings `tfbus_temp_c`/`tfbus_light`, SP status/API/dashboard, the Touch-LCD-4.3 tfbus env (moved from stage 5) with the service UI, PC master replay options | **Build (standing order for tfbus stages):** LCD-4.3 tfbus, RS485-CAN tfbus and full, lite KC868-A8, `check_symbols`. **Operator:** testy 172 part A (the transmit part of 167: bench 8.2 with the PC master, latency criteria on the sniffer) and 171.2 (bias, C13) |
| 1d-3 – **code done 2026-10-24, 0.5.21** (commits on `op/tfbus`: `069577d8`–the close commit after `95ddfc88`; built, bench tests wait for the operator) (same task; operator 2026-10-24: the real SmartPanel screen already in 1d) | the stage-4 SmartPanel screen in the tfbus image: rule 17 allows `smartpanel` with `tfbus_slave` and no `lua`, `features.py` screen entry split from the CLU glue, `assets` on; snapshot hand-off model → `ui` (PSRAM double buffer, atomic sequence in SRAM; the model never touched from `ui`); touch → model through a queue to the `tfbus` task (quarters, swipes as gestures, touch, thermostat icon width); service UI fallback; deviations A-117 and swipes | native tests of the rule, the hand-off and the input codec. **Build:** as 1d-2 plus the full LCD-4.3 image. **Operator:** testy 172 part B (screen) |
| 1e | proximity from touch presence through the module's averaging and detection rule (`proximity_measure_start`/`proximity_sample`), and the IR gesture classifier path (`gest_classify`) for a board with an IR sensor; their deviation entry | **With a build order:** testy 168 on the house bus with the house CLU (Q11; OM configuration sent by the operator) |
| 2a | `lib/tfbus/tfbus_io8` + tests (reuse `din_module_filter`, all §4.2.4 DL details); deviation A-114 | native as §8.1; IO8 trace replay byte-equal; 0x0A vectors (record `type byte_nr bit_nr data`, the CLU writes bit_nr 1, dump 349010–349017): `0A 05 01 02 1E 00 00 00` (SwitchOff(300) on ch 1 → off now, on after 300 ms), `0A 05 01 10 14 00 00 02` (Switch(200) on ch 4 → toggle now and back after 200 ms), time 0 permanent, a SET_OUT cancels, one ACK per record |
| 2b | `src/tfbus/io` for IO8: sampling every 5 ms (Q14), relay writes (direct), DL group NVS, the IO8 board variant; deviation I-34 | **With a build order:** testy 169 on the house bus (Q11) |
| 3a | `lib/tfbus/tfbus_din_mini` + tests (DFM filter, replay, no queuing in DL, NACK rules, hub records); deviations A-115, MINI 5 ms sampling (Q14) | native; trace replay with exclusions; 1-Wire vectors from `docs/tf-bus/seria4/e000001.bin`: `AA 00 16 04 00 01 01 00 0B 03 00 00 EE 00 0D 02 00 00 01 …` (value 23.8 °C then state 1 in one reply after FORCEASK); sensor loss → `0D idx 00` only; return → value then state 1 in one reply; FORCE_GET_STATUS without 1-Wire records |
| 3b | MINI glue, `tfow` 1-Wire task, A2v3 tfbus variant (Wi-Fi on) | **With a build order:** testy 170 on the house bus (Q11) |
| 4 | Final pass: `docs/zgodnosc.md` ratio table, `docs/api.md`, register check that every deviation is entered | supervisor review |
| 5 | tfbus envs of the other boards (Q5), including the IRAM UART ISR + IRAM transmit guard for KC868-A8 (mandatory without PSRAM, Q3): DevKitC (IO8, MINI; external converter), KC868-A2v3 (MINI; Wi-Fi on), KC868-A8 (IO8, MINI; external converter pins in its board files; IRAM ISR mandatory, so after the 1c ISR work) – each a `kVariant_<id>_tfbus`, `ClassSpec`, `TfbusSpec` and env | per board: `check_targets.py` green; with a build order: image size into `docs/targets.md` |

## 10. Open questions and capture list

### 10.1 Operator questions

The questions are ordered by what blocks stage 1a first. The recommended answer is in bold. Q1–Q4, Q6, Q7, Q11, Q12,
All questions Q1–Q15 are answered (2026-10-23).

1. **Q1 – how the variant is built. ANSWERED 2026-10-23:**
   - every board can offer the classes lite, full and tfbus;
   - a board without PSRAM offers only lite and tfbus;
   - a board without native RS-485 needs an external converter for tfbus.

   Design: per-class feature sets selected through `OPENCLU_VARIANT` (§1.3). Built in stage 1a.
2. **Q2 – supervisor task slots. ANSWERED 2026-10-23:** option (a). Raise `kMaxTasks` and bump the `RtcDiag`
   version, append-only (§5.3). Done in stage 1c.
3. **Q3 – chip class. ANSWERED 2026-10-23 (follows from Q1):** plain ESP32 without PSRAM is allowed. On it the IRAM
   UART ISR and the IRAM transmit guard are mandatory. S3 + PSRAM boards may use the task path first (§5.4).
4. **Q4 – module type selection. ANSWERED 2026-10-23:**
   - one tfbus image per board;
   - the module type is the setting `tfbus_module` (web/API, restart after a change);
   - the board limits the offered types (SmartPanel only with a display, IO8/MINI only with enough I/O);
   - all offered models are compiled in (§5.1, §5.5).
5. **Q5 – boards. ANSWERED 2026-10-23 (operator):** tfbus is built on **all** boards, one tfbus env per board
   (Q1/Q4).
   - Each board offers the module types its hardware allows:
     - SmartPanel needs a display;
     - IO8 needs 8 DIN + 8 DOUT (e.g. KC868-A8 through its expanders);
     - MINI needs 2 DIN + 1-Wire.
   - A board without native RS-485 needs an external converter, whose pins are board facts.
   - On ESP32 without PSRAM the IRAM ISR is mandatory.
   - The per-board table is in §6. The tfbus envs of the boards other than the RS485-CAN are stage 5 (§9).
6. **Q6 – additions to approve (ch. 1). APPROVED 2026-10-23 (operator):** the Wi-Fi web/API/OTA interface (A-120),
   the configurable line rate (A-121) and the transmit guard (A-119). Their `docs/odstepstwa.md` ch. 1 entries are
   written in the stage that introduces each feature.
7. **Q7 – serial number. ANSWERED 2026-10-23 (operator):** a settings field; the default is the low 32 bits of the
   MAC; it is never a real module's SN. Shown on the dashboard.
8. **Q8 – DE at power-on. ANSWERED 2026-10-23 (operator):**
   - The operator replaces R22 on the RS485-CAN with a pull-down to GND (about 10 kΩ) before any live-bus test.
   - The firmware keeps the early DE drive-low and `gpio_hold_en` anyway (R-L6, stage 1a `tfbus::start()`).
   - On boards with automatic direction, the idle state at power-on is checked in testy 171.
9. **Q9 – wiring, supply and termination. ANSWERED 2026-10-23 (operator):**
   - The module is powered from the TF-Bus 24 V through a 24 → 5 V converter, like the original. It shares a common
     ground with the CLU, and its termination is off.
   - A board that takes 24 V directly (RS485-CAN: 7–36 V on J2) needs no converter. Its isolated RS-485 side gets
     the bus GND on SGND.
   - **Touch-LCD-4.3:** its RS-485 connector has only A/B, so the common ground comes through the converter's
     supply ground.
   - **The Touch-LCD-4.3 is not isolated:** while it is on the bus, its USB must not be connected to a mains-powered
     PC. Use a battery-powered computer or an isolated USB adapter for the console.
10. **Q10 – fast reply path. ANSWERED 2026-10-23 (operator):** approved as the fallback on S3 + PSRAM.
    - The high-priority `tfbus` task on core 1 comes first.
    - The IRAM UART ISR that parses and replies, with a `portMUX` spinlock instead of a mutex, is used only if the
      bench measurement (§8.2) exceeds p99.9 ≤ 2 ms.
    - On ESP32 without PSRAM the IRAM ISR is mandatory (Q3).
    - When the ISR path is used, the exception to CLAUDE.md §2 "no locks in ISRs" is written into
      `docs/architektura.md` in the same change.
11. **Q11 – a real CLU for acceptance. ANSWERED 2026-10-23 (operator):** the acceptance tests run on the house bus
    with the house CLU. The operator sends the OM configuration himself, at his own risk. Agents never send OM
    configuration and never use TFTP to the real CLU (`CLU100000002` stays openClu's emulated identity only).
12. **Q12 – SmartPanel identity. ANSWERED 2026-10-23 (operator):** report 7.0.6 / fwApiVer 7 (OM has `fv07_03`),
    so identity and behaviour match. This reverses P-3 (operator 2026-10-13: hwVer 1, fw 6.1.8, fwApiVer 6) for the
    tfbus image only; the full image keeps P-3. The operator re-discovers the module in OM.
13. **Q13 – SmartPanel display, sensors and buzzer. ANSWERED 2026-10-23 (operator):**
    - The Touch-LCD-4.3 comes first (existing UI).
    - Temperature and light are operator values in the settings (`tfbus_temp_c`, `tfbus_light`).
    - No buzzer. This is a deviation, entered with A-116 in stage 1d-1 (operator 2026-10-24: "in this stage").
    - The OLED 128×64 + piezo build comes later.
14. **Q14 – input sampling period. ANSWERED 2026-10-23 (operator):** every 5 ms in tfbus mode for every module type
    (`tfmod`). IO8 is unchanged (its own 5 ms); MINI goes from 2 ms to 5 ms, a deviation approved by the operator and
    entered in `docs/odstepstwa.md` in stage 3a. A-108 (10 ms grid) does not extend to tfbus.
15. **Q15 – MINI identity and sensors. ANSWERED 2026-10-23 (operator):** report fwVer 1.1.10 / hwVer 2 as the
    production module does, with the 1.1.4 behaviour (A-115), and up to 20 1-Wire sensors per hub (as A-30; the
    original 1.1.4 takes 2 – a deviation entered with A-115 in stage 3a).

### 10.2 Protocol facts the RS-485 captures must settle

Use sniffer 0.5.18, `docs/testy.md` 166. First house-bus capture 2026-10-23: `docs/tf-bus/README.md`, F-108 … F-117.

**Closed by the capture:**

| # | Fact | Result |
|---|---|---|
| C1 | Line rate and format (Z-804) | 115200 8N1, 0 XOR errors (F-108, L3) |
| C2 | Record command byte (Z-504) | every command and the configuration in 0xF0 record frames, one ACK per frame (F-111, §3.5) |
| C3 | Reply latency of the originals | 0.30–0.43 ms, dimmers up to 4.7 ms; pauses inside frames (Z-808, L11, L12); framer tests V28 and the split dimmer reply |
| C4 | Poll period and gap | round robin 1 → 24, 131 ms per address, retries 21 / 33 ms, at most 3 (F-109, F-110, L13, L14) |
| C5 | Start-up sequence | restart and OM discovery sequences (F-116, F-117, §3.2); differences from the 5.13.02 code in Z-812 |
| C11 | Unsolicited frames while the CLU runs | none in 1105 s (F-109), none in the 20.9 h series 2 run (README §11.5) and in the 27.8 h series 5 run (its 5 orphan replies are the capture start and the 4 split master frames, README §13.4) |
| C12 | FORCEASK collision | all modules ACK at once; the CLU repeats FORCEASK 20 ms later until one clean ACK (F-116) |

**Still open:**

| # | Fact | Why |
|---|---|---|
| C6 | SmartPanel (the house panels run 6.1.8): real block A bytes 8–9, the use of 0x03/0x05/0x06/0x11/0x12 and 0x31 sub 0x1D; the CLU's answer to the group read 0xFE: **answered from the code 2026-10-25** (5.15.12 and the production 5.15.24 send one 0x13 with marker 7 and 7 LE16 values; value order read in the 5.15.24 image: Mode, State, CurrentTemp, TargetTemp, PointValue, ControlOutValue, ControlDirection; §4.1.3; `COO` objects Z-851), still not seen on the bus (the house panels never send 0xFE); object request and 0x13 layout: get answered, set/execute not (code, §4.1.3; Z-810) | §4.1 |
| C7 | MINI: SETLOCADDR hub record and 1WIRE_DISC seen on the hubs (F-116); state record `0D 02 00 idx state` seen (MINI 23 state 1 with its sensor, LED_RGBW_FM 24 state 0 without one, only after a start; README §12, Z-824); still open: record order on a sensor return, voltage threshold, the MINI's 0xF9 reply bytes (Z-813: production versions differ from the analysed images); state record rules explained from DFM 1.1.4 and the start-up FORCEASK (Z-824 closed); still open: MINI 1.1.10 with no sensor (DFM 1.1.4 sends nothing, LED_RGBW_FM sends state 0) | §4.3, Q7 |
| C8 | IO8: BLINK record bytes for `Switch(t)` / `SwitchOff(t)` (STATUS with DI + DO, supply only on change: F-112); record 0x0A seen live twice (ACKed) but its bytes were not kept (Z-825); requirement entered in §4.2.2 and the stage 2a acceptance (2026-10-25) | §4.2 |
| C9 | DL: F1 broadcasts when the CLU is off (groups, values, timing 200 ms); not in the capture | §4.2.4, §4.3 |
| C10 | DE timing of the originals: last byte complete or cut (DFM early release, hypothesis) | A-112 |
| C13 | Bus idle level and bias without an active driver (automatic-direction boards) | §2.1 |
| C14 | Module loss and re-attach: **rules read in the CLU asm 2026-10-25** (§2.2: replay up to 3, detach on the 4th missed window, SETLOCADDR re-attach next two rounds then every 3 s, `D_EV_RECONNECTED` and the settings re-sent; FORCE_GET_STATUS only from telnet, no PING); still to be seen on 5.15.24: a detach and a re-attach (bench 8.2 or house bus 8.3 step 7; Z-835); series 5: no detach in 27.8 h | §2.2, §3.2 step 5, L13 |

## Change log of this verification (2026-10-25)

Checked against DUMP (asm), N12, the recovered 5.15.24 export (op/clu-annotate) and CAP; C/H marks as in the header.

- Header: sources DUMP, N12, CAP; 5.13.02 vs 5.15.12 coverage note (core not in N12, Z-835). Corrected the same day:
  production is 5.15.24 (N24 added, captures relabelled; re-check of §2.2, §3.4, §3.5, §4.1.3, §4.3.2 in N24).
- §2 L6, L7, L11, L13, L14, L15: CLU frame limits (master ≤ 32 B, reply ≤ 32 B, dump 347199, 381865), CLU parser
  drops, no CLU inter-byte time-out and no RX queue flush, retry = replay of the last frame, FORCEASK repeat
  explained, FORCE_GET_STATUS/PING senders.
- R-L3: one reply per request frame (CLU has no sender check), replayed requests re-applied. R-L4: hard limit = reply
  complete within 20 ms of the request's TX end.
- New §2.2: CLU task loop, receive window, reply handling, retry/detach, re-attach, `D_EV_RECONNECTED`, command
  scheduling (dump 347317-355190, 276419-276471).
- §3.2: SETLOCADDR reply evaluation (ACK / hub record / other data / NACK), discovery SETLOCADDR retries, SEEK round
  end rule (explains the 3 captured rounds, Z-812), GET_VER filter, FORCEASK point; re-attach timing; mechanism of
  the configured start (Z-812).
- §3.4: CLU checks of the 2.0 status records; 0x0B/0x0D `byte_nr` ASSERT halts the CLU (dump 378700, 378794,
  N12:149894, 149932); bootloader rule of a status reply.
- §3.5: one record per frame for IO8/MINI objects (5.13.02, 5.15.12 and 5.15.24), record bytes as the CLU writes them.
- §4.1.3: SmartPanel on the 1.0 path, key/sensor/block dispatch, object request answers, 5.15.12 / 5.15.24
  group-read reply layout and value order (N12:127598-127810, ann:140075-140234), reply need of the configuration
  frames.
- §4.3.2: hub record check, 1WIRE_DISC limit 24 per hub and end rule, no CLU value request, CLU reaction to 0x0D.
- §3.7, §8.1, §8.3: re-attach timing, new native test items, expected re-attach sequence.
- §10.2 C6 and C14 answered from the code (bus sightings still open).

## Change log: capture series 5 (2026-11-02)

House-bus capture `docs/tf-bus/seria5/` (README §13): start-up configuration, then 27.8 h steady state.

- Header: CAP covers series 5.
- §2 L11, L12, L13: CLU pauses of ≈ 175–190 ms inside a master frame, answered by the modules; reply head damage
  of the fastest originals (Z-928); replays 21.0 / 33.0 ms, late replays 1.1 s after a CLU pause, no detach.
- R-L2 corrected (no 13 ms limit: pauses up to ≈ 190 ms seen), R-L3 late replays, R-L4 no benefit below ≈ 0.3 ms;
  §5.4 pause figure corrected.
- §2.2, §3.3, §3.5: detach margin, poll period over 27.8 h, one-record frames to IO8/MINI again.
- §4.1.3: runtime traffic to a SmartPanel; §4.1.4: configured values of panel 5.
- §4.3.3: MINI 1.1.10 sent no supply record (Z-929).
- §7: no new candidate; §10.2 C11, C14 updated.
