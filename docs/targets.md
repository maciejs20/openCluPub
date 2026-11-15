# Build targets

Every board the firmware builds for. The board spec `src/bsp/boards/<dir>/board_spec.h` is the only place for pins,
chips, flash sizes and limits; `board.ini` next to it holds the envs. Build rules, feature gating (G1–G7) and the
image set: [architektura.md](architektura.md#build-targets-0229-multi-board). Board notes:
[boards/esp32s3_devkit.md](boards/esp32s3_devkit.md), [boards/kc868_a8.md](boards/kc868_a8.md),
[boards/waveshare_s3_rs485can.md](boards/waveshare_s3_rs485can.md), [boards/kc868_a2v3.md](boards/kc868_a2v3.md). [HARDWARE.md](../HARDWARE.md) is the capability listing of every target (what the firmware drives on it);
this file is the build and variant table.

**PSRAM is a project requirement (operator 2026-10-17, 0.3.37), except LITE targets (operator 2026-10-18).**
Every variant of every board with `kFeatures.psram` has PSRAM (`validate()` rule 8); the boot check reports
`psram_missing` (error) when the chip has none. A board with `kFeatures.psram` false is allowed only as a LITE board
(no Lua, no display, no SmartPanel, no assets; `docs/architektura.md` "LITE variant", backlog Z-700–Z-714). The
Kincony KC868-A8 (ESP32 without PSRAM, 0.2.48–0.3.36, dropped in 0.3.37 because 0.3.36 held the Lua heap at the
internal reserve) is back as the LITE target, env `kc868a8-n4` (board spec 0.5.2; since stage 5 its sources include no
Lua header, `check_targets.py`; it links only when the static engine implements `src/grenton/engine.h`, stage 10).
Operator 2026-10-17: the Waveshare ESP32-S3-POE-ETH-8DI-8RO
will not be built. The Kincony KC868-A2v3 is a target since 0.5.17, env `kc868-a2v3-n16r8` (ch. 2,
[HARDWARE.md](../HARDWARE.md) ch. 6; ESP32-S3-WROOM-1 N16R8 = full target with PSRAM, confirmed on the board at its
first boot, Z-788; only compiled, not run on the board yet; the OLED service screen since 0.5.28).
The Waveshare ESP32-S3-RS485-CAN (operator
2026-10-18) is a target since 0.5.14, env `waveshare-s3-rs485can-n16r8` (ch. 2, [HARDWARE.md](../HARDWARE.md) ch. 5;
only compiled, not run on the board yet).

## 1. Target table

Image size (PlatformIO Flash) and app-slot use from the 0.2.57 build (`firmware.elf` of the set).

Class = the firmware class of the env's module variant (`Firmware` of `kVariant_<id>`, 0.5.19; `docs/architektura.md`
"Build targets"): `full` (CLU emulation, Lua), `lite` (CLU emulation, static engine), `tfbus` (one TF-Bus module).

| Env | Class | Board | Chip | Flash / PSRAM | Display | Network | OTA | Partition table | Image | App slot use |
|---|---|---|---|---|---|---|---|---|---|---|
| `waveshare-s3-lcd43-n16r8` (`-ota`, `-test`; the default env) | full | Waveshare ESP32-S3-Touch-LCD-4.3 | ESP32-S3 | 16 MB / 8 MB octal | 800×480 RGB, GT911 touch | Wi-Fi | yes | `16mb_ota_assets.csv` | 3 148 594 B (0.5.21, stage 1d-3; static DRAM 67 756 B; earlier: 3 030 418 B, `-final` 3 029 386 B) | 60.1 % of 5 MB |
| `esp32s3-devkit-n16r8` | full | ESP32-S3-DevKitC-1 N16R8 | ESP32-S3 | 16 MB / 8 MB octal | none | Wi-Fi | yes | `16mb_ota.csv` | 2 495 406 B | 47.6 % of 5 MB |
| `waveshare-s3-rs485can-n16r8` (`-ota`) | full | Waveshare ESP32-S3-RS485-CAN | ESP32-S3R8 | 16 MB / 8 MB octal | none | Wi-Fi | yes | `16mb_ota.csv` | 2 607 854 B (0.5.21, stage 1d-3; static DRAM 65 196 B; stage 1d-2: 2 607 726 B / 65 196 B; 0.5.20: 2 606 358 B / 65 180 B) | 49.7 % of 5 MB |
| `waveshare-s3-rs485can-n16r8-tfbus` (0.5.19) | tfbus | Waveshare ESP32-S3-RS485-CAN (TF-Bus on the board transceiver, UART1 TX 17 / RX 18 / DE 21; module type DIGITAL_INPUT_MINI_FM) | ESP32-S3R8 | 16 MB / 8 MB octal | none | Wi-Fi | yes | `16mb_ota.csv` | 1 512 606 B (0.5.21, stage 1d-3; static DRAM 55 288 B; stage 1d-2: 1 512 326 B / 55 280 B; 0.5.20: 1 506 942 B / 55 248 B; 0.5.19: 1 483 066 B / 55 176 B) | 28.9 % of 5 MB |
| `waveshare-s3-lcd43-n16r8-tfbus` (0.5.21) | tfbus | Waveshare ESP32-S3-Touch-LCD-4.3 (TF-Bus on the board SP3485, UART1 TX 15 / RX 16, automatic direction, no DE; module type SMART_PANEL_FM_4; the SmartPanel screen fed by the module model, service screens as the fallback) | ESP32-S3 | 16 MB / 8 MB octal | 800×480 RGB, GT911 touch (SmartPanel screen, service screens) | Wi-Fi | yes | `16mb_ota_assets.csv` | 2 047 482 B (0.5.21, stage 1d-3; static DRAM 57 384 B; stage 1d-2 without the SmartPanel screen: 1 946 322 B / 56 720 B) | 39.1 % of 5 MB |
| `kc868a8-n4` (LITE) | lite | Kincony KC868-A8 V1.4, original flash | ESP32 (WROOM-32) | 4 MB / none | none | Ethernet LAN8720 (RMII), DHCP only, no Wi-Fi | yes (0.5.10) | `4mb_ota.csv` (storage 128 KB) | 1 736 094 B (0.16.0, public variant; static DRAM 49 296 B; 0.5.21, stage 1d-3: 1 682 826 B; static DRAM 43 552 B; stage 1d-2: 1 682 698 B; 0.5.20: 1 681 390 B / 43 552 B; 0.5.10: 1 738 522 B) | 88.3 % of 1 920 KB |
| `kc868-a2v3-n16r8` (`-ota`) | full | Kincony KC868-A2v3 (v3.1 layout) | ESP32-S3 (WROOM-1 N16R8) | 16 MB / 8 MB octal | 128×64 OLED SSD1306: service screen for 5 min after start (`oled_service`, 0.5.28) | Ethernet W5500 (SPI), DHCP; no Wi-Fi | yes | `16mb_ota.csv` | not built yet | – |

Static internal RAM (`.data` + `.bss`, 0.3.37 build): Waveshare 64 956 B, DevKitC 62 508 B.
Web page embedded: 174 381 B gzip (Z-525). Images only in `bin/<lite|full|tfbus>/<env>/<version>/` (op. 2026-10-20);
the alias env `board` and the legacy `bin/` root files were removed in 0.5.0 (Z-508).

## 2. Per target

Features (`kFeatures`, on/off) and limits (`kLimits`) as in the specs.

| Feature | Waveshare | DevKitC | RS485-CAN | KC868-A8 | KC868-A2v3 |
|---|---|---|---|---|---|
| display, touch, SmartPanel, assets, deep sleep, backlight channel | on | off | off | off | off |
| Wi-Fi | on | on | on | off | off (Ethernet only, op. 2026-10-23) |
| Ethernet | off | off | off | on (RMII driver: LITE stage 3) | on (W5500 on SPI, 0.5.17) |
| MQTT over TLS | on | on | on | off | on |
| 1-Wire, I2C expander | on | on | on | on | on |
| RS485, Modbus, ADC value | on | on | on | off | on |
| Lua engine (`lua`; off = static engine, `scripts/build/features.py` entries `lua` / `static_engine`) | on | on | on | off | on |
| PSRAM on every variant (`psram`, rule 8) | on | on | on | off | on |
| Ethernet chip on SPI (`eth_spi`, 0.5.17: W5500 driver instead of the RMII EMAC) | off | off | off | off | on |
| board RTC (`rtc`, 0.5.14: time restored at start, written after SNTP and `SetDateTime`; A-110) | off | off | on | off | on (DS3231, 0.5.17, Z-791) |

Module families (`kModuleTypes`, `ModuleTypes`): the TF-Bus module types the build compiles (IO_MODULE_DIN_8,
DIGITAL_INPUT_MINI_FM, ANALOG_DIN, ONE_WIRE hub with its sensors, SMART_PANEL_FM_4); every type of a fixed module set
must be compiled (rule 15). Waveshare, DevKitC, RS485-CAN and KC868-A2v3: all on. KC868-A8: IO_MODULE_DIN_8,
DIGITAL_INPUT_MINI_FM and
ONE_WIRE (operator 2026-10-18, Z-702).

The CLU service console on telnet port 24 runs on every Lua board; on a board without `lua` its library
`telnet_shell` is in the `lua` entry of `scripts/build/features.py` (A-71).

| Bus maximum (`BusMax`) | Waveshare | DevKitC | RS485-CAN | KC868-A8 | KC868-A2v3 |
|---|---|---|---|---|---|
| UART (RS485) | 2 (one is the board transceiver) | 2 | 2 (one is the board transceiver) | 0 | 2 (one is the board transceiver) |
| 1-Wire buses | 1 | 4 | 4 | 1 | 4 |
| own I2C buses | 1 | 2 | 1 | 0 | 1 |

| Limit | Waveshare | DevKitC | RS485-CAN | KC868-A8 | KC868-A2v3 | CLU |
|---|---|---|---|---|---|---|
| TF-Bus modules | 48 | 48 | 48 | 2 (fixed set) | 48 | 48 |
| SmartPanels | 1 | 0 | 0 | 0 | 0 | – |
| 1-Wire sensors / per hub module | 160 / 20 | 160 / 20 | 160 / 20 | 20 / 20 (A-105) | 160 / 20 | 160 / – |
| object slots | 400 | 400 | 400 | 64 | 400 | 400 |
| Lua heap | 2 MB | 2 MB | 2 MB | 0 (no Lua) | 2 MB | 2 MB |
| script reserve of internal RAM (`script_reserve_internal`; `lua_reserve_internal` to 0.5.1) | 24 KB | 24 KB | 24 KB | 24 KB | 24 KB | – |
| static engine line buffer / anomaly list / waiting bodies (`script_line_bytes` / `static_anomalies` / `static_waits`, rule 14; the program tables are sized by each load) | 0 / 0 / 0 | 0 / 0 / 0 | 0 / 0 / 0 | 512 B / 64 / 8 | 0 / 0 / 0 | – |
| static engine text bound of a user variable or waiting body (`static_text_max`, rule 14; buffers grow in 64 B steps up to it, P-45) | 0 | 0 | 0 | 700 B | 0 | – |
| req: answers waiting at once (`req_answer_slots`, 0.3.33) | 4 | 4 | 4 | 1 | 4 | – |
| pin sample period of every input pin (`pin_sample_ms`, rule 19; operator 2026-10-19, Z-752; 10 ms 2026-10-20, Z-770) | 10 ms | 10 ms | 10 ms | 10 ms | 10 ms | IO8 5 ms, DFM 2 ms (A-108) |
| coroutines | 256 | 256 | 256 | 0 (no Lua) | 256 | 256 |
| ESP32 pin channels (`esp32_channels` = `ESP32_MODEL_CHANNEL_CAP`, the first free pins of the table; at most 16 since 0.5.17; rule 22: every fixed ESP32 binding has one) | 8 | 8 | 8 | 6 | 12 (every free pin, relays GPIO39/40 included) | – |
| MQTT channels / Modbus channels | 16 / 32 | 16 / 32 | 16 / 32 | 4 / 0 | 16 / 32 | – |
| log slots | 1000 | 1000 | 1000 | 8 | 1000 | – |
| `devices.json` / client report / `POST /api/config` body | 64 / 16 / 36 KB | 64 / 16 / 36 KB | 64 / 16 / 36 KB | 6 / 4 / 6 KB | 64 / 16 / 36 KB | – |
| internal heap min free / min block | 24 / 8 KB | 24 / 8 KB | 24 / 8 KB | 12 / 4 KB | 24 / 8 KB | – |
| file store per file / total (TFTP, CLU logs; variant `tftp_file_bytes` / `tftp_store_bytes`, rule 20) | 512 KB / 2 MB | 512 KB / 2 MB | 512 KB / 2 MB | 24 / 36 KB (0.5.10, 128 KB partition) | 512 KB / 2 MB | – |

KC868-A8 sizes are the 0.3.36 budget (A-59) with the LITE changes (20 sensors, no Lua, static engine sizes); the SRAM
budget measurement on the board is Z-706.

Task stacks (`kStacks` of each board spec, 0.3.20; checked by `validate_stacks()`: every stack ≥ 3 KB, Lua reserve
above the 8 436 B `require` gap of Z-557 and below the grenton stack, PSRAM stacks only when every variant has PSRAM).
The ui (9 KB), net (6 KB) and mqtt_task (6 KB) stacks are the same internal stacks on every board (`app_config.h`).

| Stack (`kStacks`) | Waveshare | DevKitC | RS485-CAN | KC868-A8 | KC868-A2v3 |
|---|---|---|---|---|---|
| grenton | 24 KB | 24 KB | 24 KB | 20 KB | 24 KB |
| httpd | 8 KB | 8 KB | 8 KB | 6 KB | 8 KB |
| loopTask | 8 KB | 8 KB | 8 KB | 4 KB | 8 KB |
| logcon | 4 KB | 4 KB | 4 KB | 3 KB | 4 KB |
| cluplug | 6 KB | 6 KB | 6 KB | 6 KB | 6 KB |
| cluio | 6 KB | 6 KB | 6 KB | 6 KB | 6 KB |
| tfbus (0.5.20; the task exists only in a tfbus image, always internal RAM) | 4 KB | 4 KB | 4 KB | 4 KB | 4 KB |
| portal (0.5.26, Z-853; startupPortal exchange, started at the first exchange, only in a private build with `PLATFORM_STARTUP_PORTAL`; always internal RAM since 0.5.47, Z-878) | 4 KB | 4 KB | 4 KB | 4 KB | 4 KB |
| in PSRAM (grenton, logcon, cluplug, cluio; `psram`) | yes | yes | yes | no | yes |
| httpd in PSRAM (`httpd_psram`; its handlers map flash, 0.3.25) | no | no | no | no | no |
| Lua C-stack reserve (0 without `lua`, `validate_stacks()` rule 3) | 10 KB | 10 KB | 10 KB | 0 | 10 KB |

### Waveshare ESP32-S3-Touch-LCD-4.3

Hardware: [HARDWARE.md](../HARDWARE.md) ch. 2. Display, touch, CH422G expander, SD card slot, RS485 on GPIO15/16 (board
SP3485; not a plugin pin, but usable as the RS485 bus `"uart":"board"`, docs/clu-plugins.md 15.1), I2C on GPIO8/9. Default bus: 1-Wire `ow1` on GPIO6 (off).
Pins offered to plugins:

<!-- board-pins:waveshare_s3_lcd43 begin -->
| GPIO | Złącze | Możliwości | Uwagi |
|---|---|---|---|
| 6 | Sensor (HY2.0 3P) | we, wy, analog, 1-Wire | – |
<!-- board-pins:waveshare_s3_lcd43 end -->

### ESP32-S3-DevKitC-1 N16R8

Hardware: [boards/esp32s3_devkit.md](boards/esp32s3_devkit.md). No display: no SmartPanel module (I-28). Default
buses (all off): 1-Wire `ow1` GPIO4, RS485 `rs485` UART1 TX 17 / RX 18 / DE 16, I2C `i2c1` SDA 8 / SCL 9.
Pins offered to plugins:

<!-- board-pins:esp32s3_devkit begin -->
| GPIO | Złącze | Możliwości | Uwagi |
|---|---|---|---|
| 1 | – | we, wy, analog, 1-Wire, UART, I2C | – |
| 2 | – | we, wy, analog, 1-Wire, UART, I2C | – |
| 3 | – | we, analog, UART | pin rozruchowy |
| 4 | – | we, wy, analog, 1-Wire, UART, I2C | – |
| 5 | – | we, wy, analog, 1-Wire, UART, I2C | – |
| 6 | – | we, wy, analog, 1-Wire, UART, I2C | – |
| 7 | – | we, wy, analog, 1-Wire, UART, I2C | – |
| 8 | – | we, wy, analog, 1-Wire, UART, I2C | – |
| 9 | – | we, wy, analog, 1-Wire, UART, I2C | – |
| 10 | – | we, wy, analog, 1-Wire, UART, I2C | – |
| 11 | – | we, wy, 1-Wire, UART, I2C | – |
| 12 | – | we, wy, 1-Wire, UART, I2C | – |
| 13 | – | we, wy, 1-Wire, UART, I2C | – |
| 14 | – | we, wy, 1-Wire, UART, I2C | – |
| 15 | – | we, wy, 1-Wire, UART, I2C | – |
| 16 | – | we, wy, 1-Wire, UART, I2C | – |
| 17 | – | we, wy, 1-Wire, UART, I2C | – |
| 18 | – | we, wy, 1-Wire, UART, I2C | – |
| 21 | – | we, wy, 1-Wire, UART, I2C | – |
| 38 | dioda RGB (v1.1: 38, v1.0: 48) obciąża linię | we, wy, 1-Wire, UART, I2C | – |
| 39 | – | we, wy, 1-Wire, UART, I2C | – |
| 40 | – | we, wy, 1-Wire, UART, I2C | – |
| 41 | – | we, wy, 1-Wire, UART, I2C | – |
| 42 | – | we, wy, 1-Wire, UART, I2C | – |
| 47 | – | we, wy, 1-Wire, UART, I2C | – |
| 48 | dioda RGB (v1.1: 38, v1.0: 48) obciąża linię | we, wy, 1-Wire, UART, I2C | – |
<!-- board-pins:esp32s3_devkit end -->

### Kincony KC868-A8 (LITE)

Hardware: [boards/kc868_a8.md](boards/kc868_a8.md) (DI1–DI8 and K1–K8 on PCF8574, LAN8720 Ethernet). The PCF8574
chips are the built-in PCF857x instances `din` and `rel` (bound as `din/di1`, `rel/k1`; docs/clu-plugins.md 14).
Default bus: 1-Wire `ow1` GPIO14 (on), the only 1-Wire bus (no bus on TEM/HUMI 2#, GPIO13 is a free pin; operator
2026-10-17, Z-568); no RS485 bus (the board has no RS485 transceiver).
Known problem: after an EN reset (USB flash or the RST button) Ethernet flaps until the board is power-cycled
(Z-747, [boards/kc868_a8.md](boards/kc868_a8.md) "Known problems").

Fixed module set (`kFixedModules`, locked; operator 2026-10-18, Z-702, A-105): `IO_MODULE_DIN_8` in slot 1 –
`dout0`–`dout7` on the relays `rel/k1`–`rel/k8`, `din0`–`din7` on the inputs `din/di1`–`din/di8` – and
`DIGITAL_INPUT_MINI_FM` in slot 2, the ONE_WIRE hub of up to 20 ONEW_SENSOR on `ow1`. Its inputs take the free board
inputs of the spec list `kFreeInputs` in order (operator 2026-10-18, Z-703): `din0` → `esp32/gpio13` (TEM/HUMI 2#),
`din1` → `esp32/gpio32` (TEM/HUMI 3#); GPIO33, 34 and 35 stay free.
Pins offered to plugins:

<!-- board-pins:kc868_a8 begin -->
| GPIO | Złącze | Możliwości | Uwagi |
|---|---|---|---|
| 13 | TEM/HUMI 2# | we, wy, 1-Wire, UART | – |
| 14 | TEM/HUMI 1# | we, wy, 1-Wire, UART | – |
| 32 | TEM/HUMI 3# | we, wy, 1-Wire, UART | – |
| 33 | TEM/HUMI 4# | we, wy, 1-Wire, UART | – |
| 34 | A1 0–5 V | we, analog, UART | bez podciągania |
| 35 | A2 0–5 V | we, analog, UART | bez podciągania |
<!-- board-pins:kc868_a8 end -->

### Waveshare ESP32-S3-RS485-CAN

Hardware: [HARDWARE.md](../HARDWARE.md) ch. 5, board note [boards/waveshare_s3_rs485can.md](boards/waveshare_s3_rs485can.md).
Spec `src/bsp/boards/waveshare_s3_rs485can/board_spec.h` (id `waveshare-s3-rs485can`, variant `n16r8`), envs
`waveshare-s3-rs485can-n16r8` and `-ota` (no `-test`, like the DevKitC); image set
`bin/full/waveshare-s3-rs485can-n16r8/<version>/`. Since 0.5.14, only compiled (not run on the board yet,
`docs/testy.md` 162).

**Variant.** ESP32-S3R8 + W25Q128JVSI: 16 MB flash, 8 MB octal PSRAM in the chip, OTA, the DevKitC variant values
and `16mb_ota.csv` (no display, no assets partition); chip base `esp32s3_base` unchanged.

**Features, module families, limits, stacks**: the DevKitC set plus `rtc` (tables above); no `ui` task, `grenton` on
core 1; SMART_PANEL_FM_4 refused without a display (I-28); the SSD1306 service screen (`oled_service`, address
`kDisplay.oled_addr` 0x3C, 0.5.28, Z-793) from the app loop. Limits and stacks are the DevKitC values, provisional until
the first board run.

**Bus maximum**: UART 2 (UART1 = the board transceiver, `kBoardUartUnit`; UART2 free for an own RS485 bus on header
pins), 1-Wire 4, own I2C 1 (I2C0 is the board bus of the RTC).

**Pins.** Board lines: GPIO0 BOOT, 15/16 CAN TXD/RXD (TJA1051, unused, `UsbCan`), 17/18/21 RS485 TXD/RXD/DE (SP3485,
isolated; `Rs485Tx`/`Rs485Rx`/`Rs485De`), 19/20 USB-Serial-JTAG (USB-C), 38/39 board I2C SCL/SDA, 40 PCF85063 INT
(`RtcInt`), 43/44 console UART0 on P1-5/P1-7 (no USB-UART bridge). Not in the table: 22–25 absent, 26–32 flash, 33–37
octal PSRAM, 41, 42, 45–48 not connected (45/46 strapping with internal pull-downs). P1 and J4 are fitted and
reachable (operator 2026-10-22, Z-777 closed). GPIO11–14 have only ADC2 (Wi-Fi), no analog input.

**I2C (`kI2cReserved`)**: `{0x51, 0x51, "PCF85063 (zegar RTC płytki)"}`. The board bus (GPIO39 SDA / 38 SCL) is brought
up by `bsp::init()` (the start scan must find 0x51); it reaches no header, so an expander on bus `"board"` cannot be
wired (the bus stays offered like on every board with a board bus, no board branch).

**Network**: `{ NetKind::WifiNative }`. **Display block**: absent. **Devices**: none.

**Default buses (`kDefaultBuses`)**, all off: `rs485` on the board transceiver (unit `kDefaultBusBoardUart` 0xFE, pins
0xFF, bus file `"uart":"board"`; rule 7 accepts it when the spec has the `Rs485Tx`/`Rs485Rx` roles), `ow1` GPIO4
(P1-11), `i2c1` SDA 8 (P1-19) / SCL 9 (P1-20) on controller 1.

Pins offered to plugins:

<!-- board-pins:waveshare_s3_rs485can begin -->
| GPIO | Złącze | Możliwości | Uwagi |
|---|---|---|---|
| 1 | J4 pin 1 | we, wy, analog, 1-Wire, UART, I2C | – |
| 2 | J4 pin 2 | we, wy, analog, 1-Wire, UART, I2C | – |
| 3 | P1 pin 9 | we, analog, UART | pin rozruchowy |
| 4 | P1 pin 11 | we, wy, analog, 1-Wire, UART, I2C | – |
| 5 | P1 pin 13 | we, wy, analog, 1-Wire, UART, I2C | – |
| 6 | P1 pin 15 | we, wy, analog, 1-Wire, UART, I2C | – |
| 7 | P1 pin 17 | we, wy, analog, 1-Wire, UART, I2C | – |
| 8 | P1 pin 19 | we, wy, analog, 1-Wire, UART, I2C | – |
| 9 | P1 pin 20 | we, wy, analog, 1-Wire, UART, I2C | – |
| 10 | P1 pin 18 | we, wy, analog, 1-Wire, UART, I2C | – |
| 11 | P1 pin 16 | we, wy, 1-Wire, UART, I2C | – |
| 12 | P1 pin 14 | we, wy, 1-Wire, UART, I2C | – |
| 13 | P1 pin 12 | we, wy, 1-Wire, UART, I2C | – |
| 14 | P1 pin 10 | we, wy, 1-Wire, UART, I2C | – |
<!-- board-pins:waveshare_s3_rs485can end -->

**RS485 board UART with DE.** Role `Role::Rs485De` (after `Rf433`, JSON `rs485_de`), `board::kRs485De`
in `src/bsp/board.h`, `pins_of()` in `src/plugins/rs485/rs485_plugin.cpp` passes it as DE (RTS) for the board UART
(`-1` when the spec has no such pin, so the Touch-LCD keeps its automatic-direction transceiver). Half-duplex mode and
the RTS polarity are those of the DevKitC DE 16 bus (same ESP-IDF call; Waveshare's demo uses the same mode).

**RTC** (operator 2026-10-22, Z-776, `docs/odstepstwa.md` A-110). Board feature `Features::rtc` (appended after
`psram`, present in every board spec: true here, false on the Touch-LCD-4.3, the DevKitC and the KC868-A8 – none of
them has an RTC chip, `HARDWARE.md` ch. 2–4). Driver `src/bsp/pcf85063/` (gated by `rtc` in
`scripts/build/features.py`, thin header) on the board I2C bus (`i2c_bus`, GPIO39 SDA / 38 SCL, address 0x51 from a
`constexpr` of the driver, checked against `kI2cReserved`); INT GPIO40 unused (role `RtcInt` only reserves it). The
register/BCD conversion and the validity rule (OS flag of the seconds register clear, every field in range, result
≥ `kMinValidEpoch` 1 700 000 000) are hardware-free: new library `lib/core/core_rtc_time/` with native tests.
Behaviour, the same on every board with `rtc`: `bsp::init()` reads the chip after the I2C bring-up; a valid time is
set as the system time (UTC, `settimeofday`) before `net` starts SNTP; after every SNTP sync (`net` sets a flag in
`on_time_sync`, the write runs outside the callback) and after `SetDateTime` (`platform.cpp`, `vm_host.cpp`) the
system time is written to the chip (clearing OS). Chip missing, I2C error or invalid time: no system time from it, a
warning in the log, `bsp::status()` and the dashboard. Since 0.5.16 (operator 2026-10-23, Z-786) „chip answers”
(`hw.rtc`, hardware fault, `/health/ready` degraded) is split from „time valid” (`hw.rtc_time_valid`): a working chip
without a valid time (first boot, no cell, untrusted time) is only a dashboard warning, cleared by SNTP or
`SetDateTime`. A clock kept across a software restart without an RTC restore reports `time.source` `"kept"`. No new setting. `/api/status` `time` gets the key `source`
(`"none"`, `"rtc"`, `"ntp"`, `"set"` after `SetDateTime`) on every board (G6), so `synced` from the RTC is not
shown as NTP (`selftest.cpp` „zsynchronizowany (NTP)”).

**CAN.** Not used (the CLU has no CAN); GPIO15/16 reserved (`UsbCan`).

**Settings.** No new field and no changed default: `settings_model` takes the board facts it needs from the spec
(`net_uplink` "wifi" and `ap_mode` "fallback" on a board without Ethernet; `screen_mode` ignored without a display;
`grenton_identity` `gate-modbus` allowed because `modbus` is on). The RS485 bus, its DE pin and the RTC are board-spec
facts and bus files, so the settings and the JSON API stay identical to every other board (G-rules); the new keys
(feature `rtc` in `board.features`, `time.source`, roles `rs485_de` / `rtc_int`) exist on every board.

**Env (`board.ini`)**: `[waveshare_s3_rs485can]` extends `esp32s3_base`, `-DOPENCLU_BOARD=waveshare_s3_rs485can`;
`[env:waveshare-s3-rs485can-n16r8]` flash 16MB, `board_upload.maximum_size = 5242880`, partitions
`platform/partitions/16mb_ota.csv`, `-DOPENCLU_VARIANT=n16r8`, `lib_ignore` = the DevKitC list (same features);
`[env:waveshare-s3-rs485can-n16r8-ota]` like the Touch-LCD `-ota` env.

### Kincony KC868-A2v3

Hardware: [HARDWARE.md](../HARDWARE.md) ch. 6, board note [boards/kc868_a2v3.md](boards/kc868_a2v3.md).
Spec `src/bsp/boards/kc868_a2v3/board_spec.h` (id `kc868-a2v3`, title `Kincony KC868-A2v3`, variant `n16r8`), envs
`kc868-a2v3-n16r8` and `-ota` (no `-test`, like the DevKitC); image set
`bin/full/kc868-a2v3-n16r8/<version>/`. Since 0.5.17, only compiled (not run on the board yet, `docs/testy.md` 165).
Open: Z-788 (revision, PSRAM, USB power), Z-789 (RS485 direction) – board in transit, open until its inspection and
first boot (op. 2026-10-23); Z-791 (DS3231), Z-792 (no serial console), Z-793 (OLED service screen, 0.5.28, board check open), Z-794
(factory IO_MODULE_DIN_8). Z-790 closed: Ethernet only (op. 2026-10-23).

**Variant.** ESP32-S3-WROOM-1 N16R8: 16 MB QIO flash, 8 MB octal PSRAM, OTA, the DevKitC variant values (5 MB app
slots, LittleFS 0x5E0000, file store 512 KB / 2 MB) and `16mb_ota.csv`; chip base `esp32s3_base` unchanged. A board
that boots without PSRAM reports `psram_missing` (Z-788).

**Features, module families, limits, stacks**: tables above. Wi-Fi off (Ethernet only, like the KC868-A8, op.
2026-10-23), Ethernet on the W5500 (`eth_spi`), RTC DS3231 (`rtc`, `RtcChip::Ds3231`); no `ui` task, `grenton` on
core 1; SMART_PANEL_FM_4 refused without a display (I-28). Limits and stacks are the DevKitC values, provisional until
the first board run (the W5500 driver adds its own receive task in internal RAM, measured at the first boot).

**Bus maximum**: UART 2 (UART1 = the board transceiver; UART2 free for an own RS485 bus on header pins), 1-Wire 4,
own I2C 1 (I2C0 is the board bus).

**Pins.** Board lines: GPIO0 button S2, 1/2 W5500 RST/INT, 41/42/43/44 W5500 CS/SCLK/MOSI/MISO (`Eth`, lines
`kEthLineRst`/`kEthLineInt`/`kEthLineSpi*`), 3/45/46 strapping, 7/15 RS485 TXD/RXD (board transceiver, no DE),
11–14/21 microSD (unused, `SdSpi` lines CS/MOSI/SCK/MISO/CD), 19/20 USB-Serial-JTAG (USB-C), 35–37 octal PSRAM, 47/48
board I2C SCL/SDA (header P8). Left out: 22–25 absent, 26–32 flash, 33/34 not on the WROOM-1 pins. No `Uart0Tx` /
`Uart0Rx` pin: GPIO43/44 carry the W5500, the board has no serial console (Z-792; the console task drains the log ring
for the web log, telnet 23 and `/api/logs` without a UART). Relays K1/K2 (GPIO40/39) are active high; DI1/DI2
(GPIO16/17) read low with the contact closed (cap flag `kCapActiveLow`, „aktywne niskim”). GPIO9/10 carry a fitted
GSM module's UART (socket P4; offered as free pins, Z-793).

**I2C (`kI2cReserved`)**: `{0x3C, 0x3C, "wyświetlacz OLED SSD1306 (ekran serwisowy)"}`, `{0x50, 0x50, "EEPROM płytki
(24C64)"}`, `{0x68, 0x68, "DS3231 (zegar RTC płytki)"}`. Header P8 brings the board bus out, so a PCF857x expander on
bus `"board"` works (any address but 0x3C, also the PCF8574A address A2 A1 A0 = 1 1 0).

**Network (`kNetifs`)**: `{ NetKind::EthSpiW5500, … spi_mhz 20 }`, `{ NetKind::WifiNative }` (radio unused: `wifi`
off). Uplink `eth` only, AP mode `service` only (`net_offer()` unchanged); the first setup is over Ethernet (DHCP).
Driver `src/net/link/eth_w5500.cpp` (feature `eth_spi`; `ETH.begin(ETH_PHY_W5500, 1, CS, INT, RST, SPI2_HOST, SCLK,
MISO, MOSI, spi_mhz)` with every pin from the `Eth` lines), the part shared with the RMII driver in
`src/net/link/eth_common.cpp` (feature `ethernet`). **Display block**: absent. **Devices**: none.

**Default buses (`kDefaultBuses`)**, all off: `rs485` on the board transceiver (unit `kDefaultBusBoardUart` 0xFE, bus
file `"uart":"board"`, no DE pin), `ow1` GPIO18 (P6 TMP1), `ow2` GPIO8 (P6 TMP2). No default own I2C bus.

**Module set (op. 2026-10-23, Z-794).** One fixed factory `IO_MODULE_DIN_8` at slot 1 with the default SN; its four
factory bindings are the board wiring and locked (`FixedBinding::locked`, op. 2026-10-23): `dout0` → `esp32/gpio40`
(K1), `dout1` → `esp32/gpio39` (K2), `din0` → `esp32/gpio16` (DI1), `din1` → `esp32/gpio17` (DI2). A write that
changes or removes one is refused (`FixedBinding` on `PUT /api/grenton/devices`; the ESP32 channels of the four
keep their mode – `dout` / `din` – and invert – DI1/DI2 inverted, closed = 1 – `PUT /api/plugins/config?id=esp32`
and a backup restore are refused with „kanał jest na stałe podpięty do modułu płytki – nie można zmienić trybu ani
odwrócenia”); a hand-edited file is brought back at start. The set is open and not locked: the name and every other
port of the module, further modules after it and every other pin stay configurable on the web page; the page shows
the four bindings and channels read-only („stałe podpięcie płytki”).

**RTC DS3231 (Z-791, A-110 extended by op. 2026-10-23).** Same behaviour as the PCF85063 of the RS485-CAN, including
the 0.5.16 split (a working chip without a valid time is a warning, `/health/ready` not degraded). Codec
`lib/core/core_rtc_ds3231` `ds3231_time.h` (registers 0x00–0x06, control 0x0E EOSC, status 0x0F OSF; decode refuses 12 h
mode, the century bit, a day of week outside 1–7, non-BCD or out-of-range fields and epochs below `kMinValidEpoch`;
the start check clears EOSC and writes `kRefusedBlock` when OSF, EOSC or 12 h mode made the time untrusted; a write
clears OSF). Driver `src/bsp/ds3231/` (address 0x68), picked by `bsp.cpp` from `kSpec.rtc_chip`; only the chip of the spec is
built (features.py entries `rtc_pcf85063` / `rtc_ds3231`, op. 2026-10-23).

**Settings.** No new field and no changed rule (`net_uplink` `eth`, `ap_mode` `service` as on the KC868-A8); the JSON
API keys stay the same on every board (`board.features` gets `eth_spi`, `board.module_set` and
`GET /api/grenton/devices` get `open`, the latter also `fixed_count` and `locked_bindings`, on every board).

**Env (`board.ini`)**: `[kc868_a2v3]` extends `esp32s3_base`, `-DOPENCLU_BOARD=kc868_a2v3`; `[env:kc868-a2v3-n16r8]`
flash 16MB, `board_upload.maximum_size = 5242880`, partitions `platform/partitions/16mb_ota.csv`,
`-DOPENCLU_VARIANT=n16r8`, `lib_ignore` = the DevKitC list without `core_rtc_time` and `core_rtc_ds3231` (15 libraries, with
`core_rtc_pcf85063`);
`[env:kc868-a2v3-n16r8-ota]` like the RS485-CAN `-ota` env.

**OLED service screen (stage 3, op. 2026-10-23, Z-793).** Read-only: IP address, firmware version, Grenton state,
faults; lit only for the first 5 minutes after start, then off for good (burn-in). Own board feature and driver, not
built yet.

**CLU deviations.** None new: Ethernet, relays, inputs, 1-Wire and the IO_MODULE_DIN_8 are the CLU's own functions;
the RTC is A-110 (extended to the DS3231 by op. 2026-10-23); the OLED, microSD and modem are not CLU elements.

Pins offered to plugins:

<!-- board-pins:kc868_a2v3 begin -->
| GPIO | Złącze | Możliwości | Uwagi |
|---|---|---|---|
| 4 | P7 pin 1 (FIO1) | we, wy, analog, 1-Wire, UART, I2C | – |
| 5 | P7 pin 2 (FIO2) | we, wy, analog, 1-Wire, UART, I2C | – |
| 6 | P7 pin 3 (FIO3) | we, wy, analog, 1-Wire, UART, I2C | – |
| 8 | P6 TMP2 (1-Wire) | we, wy, 1-Wire, UART | – |
| 9 | P4 pin 4 (gniazdo GSM, RXD) | we, wy, analog, 1-Wire, UART, I2C | – |
| 10 | P4 pin 3 (gniazdo GSM, TXD) | we, wy, analog, 1-Wire, UART, I2C | – |
| 16 | P6 DI1 (transoptor) | we, aktywne niskim | – |
| 17 | P6 DI2 (transoptor) | we, aktywne niskim | – |
| 18 | P6 TMP1 (1-Wire) | we, wy, 1-Wire, UART | – |
| 38 | P7 pin 4 (FIO4) | we, wy, 1-Wire, UART, I2C | – |
| 39 | P12 przekaźnik K2 | wy | – |
| 40 | P11 przekaźnik K1 | wy | – |
<!-- board-pins:kc868_a2v3 end -->

### Flashing and first boot

Build, flash, the OTA update and the core dump: chapter 6 „Build and flash”.  First-boot checks: the boot log `mem:`
lines (H0 at `setup()`, after net); flash size and PSRAM as in the target table; `/health/ready` and the dashboard
show the board, variant and firmware; every enabled default bus passes its test on the „Płytka” page.

## 3. Wiring notes

- **RS485.** A 3.3 V transceiver (MAX3485, SP3485), with automatic direction or a DE pin; 120 Ω termination at both
  ends of the line; common ground between the devices; a 5 V transceiver needs a level shifter on RX.
- **1-Wire.** Pull-up 4.7 kΩ from data to 3.3 V.
- **DevKitC.** ADC2 pins and the RGB LED: [boards/esp32s3_devkit.md](boards/esp32s3_devkit.md).

## 4. What the operator sees in OM per target

- The CLU limits, except the SmartPanel module (at most one, I-8; none on DevKitC, I-28); beyond the object-slot limit
  `OBJECT:new` returns nil like the CLU at 400 (Z-516).
- Ethernet boards: service mode (Wi-Fi AP, no Lua) with factory settings and no Ethernet address after 60 s (A-61).
- Boards without a display take no SMART_PANEL_FM_4 (I-28). Telnet `phyinfo` on Wi-Fi boards: I-3.
- Modbus: RTU transport and register channels on module ports (M-D) are done. The GATE identity is the setting
  `grenton_identity` = `gate-modbus` (boards with the feature `modbus`): identity and GATE CLU object 0.3.11,
  `ModbusRTU` 0.3.13, slave RTU 0.3.14, Modbus TCP `ModbusClient`/`ModbusServer` 0.3.15 (`docs/zgodnosc.md` 3.5); not
  verified on a real GATE (Z-531…Z-539, Z-550, Z-554, Z-555).

## 5. Adding a board

1. **Spec** `src/bsp/boards/<dir>/board_spec.h`: every exposed GPIO in `kPins` (one entry per line, role and caps;
   flash/PSRAM pins omitted), board functions, reserved I2C addresses, devices, netifs, bus maximums, default buses,
   `kFeatures` and `kModuleTypes` (one line or continued lines), `kLimits` (every field, counted by
   `platform/scripts/build/check_targets.py`) from the arithmetic of a comparable board marked provisional, variants, the task
   stack table `kStacks` (section 2); sources in the header comment. `validate()` and `validate_stacks()` must pass.
   Every other target fact goes here too, never into a rule elsewhere (G8).
2. **`board.ini`**: one env per variant `<board>-n<flash>[r<psram>]`, chip base `esp32s3_base` (the
   only one since 0.3.37), `-DOPENCLU_BOARD=<dir>`, `-DOPENCLU_VARIANT=<id>`, partitions, flash size, memory type, and the
   `lib_ignore` that `platform/scripts/build/board_features.py` prints.
3. **Partition table** in `src/bsp/boards/partitions/` only if none fits.
4. **Driver**: a new bsp driver and a feature row in `scripts/build/features.py` if needed.
5. **Test**: a case in the native `test_board_spec`.
6. **Docs**: a section here with marker comments `<!-- board-pins:<dir> begin/end -->`, then
   `python3 scripts/gen/board_docs.py`; `docs/boards/<dir>.md`.
7. **Build**: `python3 platform/scripts/build/check_targets.py`, `bash platform/scripts/build/build_all.sh` without project warnings.
8. **First flash** steps in `docs/testy.md`: `mem:` lines, flash/PSRAM check, a bus test per default bus.

## 6. Build and flash

For the operator: the build runs on Linux (project directory on the network share, build output in the local
`workspace_dir` of `platformio_local.ini`), flashing from any machine that sees the project directory with
`platform/scripts/flash/flash.py`.  Board test steps: `docs/testy.md` (maintainer repository).

### Build (Linux)

| What | Command |
|---|---|
| every board | `bash platform/scripts/build/build_all.sh` |
| one board (Waveshare) | `bash .claude/skills/openclu-coding/build.sh --env waveshare-s3-lcd43-n16r8` |
| one board (another) | `bash .claude/skills/openclu-coding/build.sh --env esp32s3-devkit-n16r8` |

- Images go to `bin/<lite|full>/<env>/<version>/` (`firmware.bin`, bootloader, partitions, `assets.bin`,
  `target.json`, `FLASH_USB.txt`, `firmware.elf`), e.g. `bin/full/waveshare-s3-lcd43-n16r8/0.5.10/`,
  `bin/lite/kc868a8-n4/0.5.10/`. The variant comes from the board spec (`full` with `Features::lua`, `lite`
  without), the version from the first `CHANGELOG.md` header; helper `platform/scripts/build/bin_layout.py`.
- `build_all.sh` prints one line per target (OK/FAIL, RAM, Flash) and the stack frame check.
- A rebuild of the same version overwrites only its own directory; other versions stay.
  `bin/<variant>/<env>/current` (relative symlink) and `CURRENT.txt` name the highest version present, so
  rebuilding an older version does not move them back. Scripts take `--version`, else `current`, else the highest
  version; `flash.py` reads `CURRENT.txt` (symlinks may not work on the share).
- Never two builds at once in the same directory.

### Private build flags (startupPortal registration)

The startupPortal self-registration is compiled in only with `-DPLATFORM_STARTUP_PORTAL=1` (platform contract
section 21, Z-932); a public image and a fresh clone build without it (no portal settings, `/api/status` fields, page
parts or screen row).  Every board section of `src/bsp/boards/*/board.ini` appends `${private_build.src_flags}` to its
`build_src_flags`; `platformio.ini` defines it empty, and the gitignored `platformio_local.ini` (read after
`platformio.ini`) may redefine it, so every build through the project scripts (`build.sh`, `build_all.sh`) and plain
`pio run` picks it up:
```
[private_build]
src_flags = -DPLATFORM_STARTUP_PORTAL=1
```
`check_targets.py` reads only the tracked ini files and rejects the flag there.  Check the result with
`pio project config --json-output` (the `build_src_flags` of an env then hold the flag between the board and variant
flags).  A plain `[env] build_src_flags` in the local file has no effect: every env sets its own.

Another version (commit, tag, branch):
```
git log --oneline --grep '^0.3.5'                          # commit of the version
git worktree add ~/pio-build/wt-0.3.5 <commit or tag>
cd ~/pio-build/wt-0.3.5 && bash platform/scripts/build/build_all.sh
# to flash with --version 0.3.5; a tree older than this layout writes bin/waveshare-s3-lcd43-n16r8/
cp -r ~/pio-build/wt-0.3.5/bin/waveshare-s3-lcd43-n16r8 <project>/bin/full/waveshare-s3-lcd43-n16r8/0.3.5
git worktree remove --force ~/pio-build/wt-0.3.5
```

### Flash (USB or OTA)

`python3 platform/scripts/flash/flash.py` does every check (esptool on `PATH`, e.g. `pip install esptool` or
`brew install esptool`; USB port with `--port`, e.g. from `ls /dev/cu.*` or `ls /dev/ttyUSB*`).  The first argument is the env, required since 0.14.9
(shared platform 0.10.6, R10-09: no default board; an image of another board than the one on the device is refused
unless confirmed); `--version` picks a kept version, `--dir` a set directory.

| What | Command |
|---|---|
| targets and versions in `bin/` | `python3 platform/scripts/flash/flash.py --list` |
| USB, current Waveshare build | `python3 platform/scripts/flash/flash.py waveshare-s3-lcd43-n16r8 --port /dev/cu.usbmodemXXXX` |
| USB, a kept version | `python3 platform/scripts/flash/flash.py waveshare-s3-lcd43-n16r8 --version 0.5.9 --port /dev/cu.usbmodemXXXX --no-assets` |
| USB, another board | `python3 platform/scripts/flash/flash.py esp32s3-devkit-n16r8 --port /dev/ttyUSB0` |
| network (OTA, OTA envs only) | `OPENCLU_ADMIN_PASSWORD=<password> python3 platform/scripts/flash/flash.py <env> --ota <panel address>` |
| network, KC868-A8 | `OPENCLU_ADMIN_PASSWORD=<password> python3 platform/scripts/flash/flash.py kc868a8-n4 --ota <panel address>` |
| check without flashing | add `--dry-run` |

| Option | Meaning |
|---|---|
| `--no-assets` | without the assets partition (fonts, skins): USB leaves it unchanged; OTA (0.3.26) skips the `assets.bin` upload even when openClu's assets differ |
| `--dry-run` | only the checks and the esptool commands |
| `--erase-all` | also erases the settings and the user files (nvs, storage) – normally not needed |
| `--move-storage` | (0.5.10) consent to a new table that moves the storage partition: the script erases the new storage region (its files are lost, restore them from the backup), nvs and the settings stay; without it such a flash stops.  Needed once for the KC868-A8 0.5.10 USB flash (`docs/boards/kc868_a8.md`) |
| `--force` | OTA: first update from a version ≤ 0.2.34 |

- Before flashing the script checks: chip and flash size against the image, the partition table in the device, the
  board marker in the image; without `--erase-all` the settings and files stay.  It also writes `assets.bin` (fonts
  and skins, D-47) and checks its version and the offsets (`flash_args`, `partitions.csv`, `assets_version` of the
  set), so access to the project directory (e.g. the network share) is enough.
- OTA (0.3.26) replaces `firmware.bin` and also `assets.bin` when openClu's assets differ from the set (format
  version and checksum from `/api/status`): before the firmware when the running firmware takes it, else after the
  restart.  The assets are put into use without a restart.  Only a partition table change needs USB.  On the page:
  Serwis → Aktualizacja firmware → „Grafika i czcionki (assets.bin)”.  The new firmware is confirmed after 60 s of
  correct work; a crash before that rolls back to the previous version.

### After a crash – core dump (`platform/scripts/flash/coredump.py`)

Fetch with the same esptool as `flash.py`, `--version` = the version that ran on openClu (default
`current`, else the highest):
```
python3 platform/scripts/flash/coredump.py waveshare-s3-lcd43-n16r8 --version 0.5.9 --port /dev/cu.usbmodemXXXX   # USB
OPENCLU_ADMIN_PASSWORD=<password> python3 platform/scripts/flash/coredump.py waveshare-s3-lcd43-n16r8 --version 0.5.9 \
    --ota <address>                                                                                    # network
```
The file `coredump.bin` lands in the project directory (not in git).  Analysis on Linux (PlatformIO tools):
```
python3 platform/scripts/flash/coredump.py waveshare-s3-lcd43-n16r8 --version 0.5.9 --analyze-only coredump.bin
```
- Without the `firmware.elf` of that version the analysis gives no function names: a copied set has it in
  `bin/<variant>/<env>/<version>/firmware.elf`, older kept versions in `~/pio-build/<version>-waveshare-firmware.elf` (`--elf <file>`).
- `--ignore-sha` analyses with an ELF rebuilt from the same commit (a warning; names may not match when the code
  differs).
- The result shows `Crashed task`, `CURRENT THREAD STACK` (the trace) and the table of task stacks.
- After 4 crashes in a row openClu starts in safe mode (no screen; network, web and OTA work): flash a fixed image
  by OTA or USB.
