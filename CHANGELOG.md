# Historia zmian
Format: Keep a Changelog, SemVer. The first `## [x.y.z]` header is the firmware version
(read by platform/scripts/build/gen_common.py). The history of the test versions before 1.9.0 is kept privately.
<!-- history: docs/archiwum/changelog-0.1-0.3.md, docs/archiwum/changelog-0.5.md, docs/archiwum/changelog-0.9-0.16.md -->

## [1.9.0] - 2026-11-15

### Summary
First public, source-available release of openClu (licence PolyForm Noncommercial 1.0.0). openClu is firmware for
ESP32-S3 boards (and, as LITE, the classic ESP32) that behaves towards Object Manager and other CLUs like a CLU of a
Grenton-compatible installation (model `CLU_ZWAVE_2`); its simulated TF-Bus modules are bound on the web page to
board pins, ADC, I2C expanders, 1-Wire sensors, RS485/Modbus RTU channels and MQTT topics.
- Tested on hardware: Kincony KC868-A2v3 and Waveshare ESP32-S3-Touch-LCD-4.3. Only built and covered by the
  automated tests: ESP32-S3-DevKitC-1, Waveshare ESP32-S3-RS485-CAN, Kincony KC868-A8 (LITE).
- Preceded by 470 private test versions, 0.1.0 (2026-10-04) to 0.16.0 (2026-11-15).
- Code size (lines of tracked text files): openClu 321 824 – firmware `src/` 73 328, libraries `lib/` 110 834 (without
  third-party code and generated tables), web page 15 261, scripts 7 186, tests 115 215; shared platform 73 358 –
  `src/` 16 883, `lib/` 17 146, web 3 560, scripts 14 130, tests 21 639.
- Tests: 3421 native test cases (3418 passed, 3 skipped), 125 page tests.
- Image sizes (`firmware.bin`, bytes): esp32s3-devkit-n16r8 2 656 213, kc868-a2v3-n16r8 2 417 121, kc868a8-n4
  1 736 094, waveshare-s3-lcd43-n16r8 3 217 609, waveshare-s3-lcd43-n16r8-tfbus 2 111 269,
  waveshare-s3-rs485can-n16r8 2 662 429, waveshare-s3-rs485can-n16r8-tfbus 1 566 345 (measured on the 0.16.0 build,
  same code).

### Added
- CLU emulation towards Object Manager: discovery, address and keys (factory, private from the Secret Key, project),
  TFTP upload of the project, feature monitoring, calls between CLUs, the telnet service console (port 24), files on
  `a:` and `m:` (`m:` kept in flash). Overall compliance with the CLU 81 % (267 elements in scope): network services
  and protocol 96 %, console 71 %, CLU object 99 %, Lua environment 98 %, virtual objects 83 %, TF-Bus modules 13 %,
  files 94 %, behaviour and limits 98 %.
- Lua 5.3 with the CLU libraries, every CLU virtual object class, and a static engine without Lua for LITE.
- Simulated TF-Bus modules: `IO_MODULE_DIN_8` (DIN×8, DOUT×8), `ANALOG_DIN`, `DIGITAL_INPUT_MINI_FM`,
  `SMART_PANEL_FM_4` (one per device, boards with a display), `ONEW_SENSOR` on a 1-Wire hub; up to 48 modules and
  160 1-Wire sensors.
- SmartPanel simulation on the 4.3" touch screen (buttons, thermostat and free-draw pages, LEDs, gestures, skins).
- Sources bound to module ports: ESP32 pins and ADC, PCF857x expanders, 1-Wire, RS485/Modbus RTU, MQTT (with TLS) with
  a port mirror; on boards with fixed I/O the first IO module is mapped 1:1 to the board terminals.
- Web page (Polish): overview with the module and Lua state and every anomaly, modules, sources, settings, board,
  screen, memory, service; admin password with login only for changes; settings backup.
- OTA update from the web page with automatic rollback when the new firmware fails within 60 s; watchdog; core dump.
- On-board display: service screens (start, diagnostics, basic settings) on the touch screen and the KC868-A2v3 OLED.
- Boards: Waveshare ESP32-S3-Touch-LCD-4.3, ESP32-S3-DevKitC-1 N16R8, Waveshare ESP32-S3-RS485-CAN, Kincony
  KC868-A2v3 (Ethernet W5500), Kincony KC868-A8 (LITE, Ethernet LAN8720); Wi-Fi with an open configuration access
  point on first start.
- Firmware classes: `full` (CLU with Lua, PSRAM), `lite` (static engine, no PSRAM), `tfbus` (experimental: openClu as
  a TF-Bus module `DIGITAL_INPUT_MINI_FM` or `SMART_PANEL_FM_4` on a real CLU).

### Documentation
- User manual, hardware listing, build targets, API, architecture, CLU compliance and deviation register.

### Plan
TF-Bus modules first (relays, digital inputs, roller shutters, dimmers and LED, touch panels), then the port 24
console gaps, GATE classes, datagrams above 1472 B and confirmation on real modules and boards.
