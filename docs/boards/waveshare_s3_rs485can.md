# Waveshare ESP32-S3-RS485-CAN

Target `waveshare-s3-rs485can-n16r8` ([targets.md](../targets.md)); spec
`src/bsp/boards/waveshare_s3_rs485can/board_spec.h`; hardware facts [HARDWARE.md](../../HARDWARE.md) ch. 5. Since
0.5.14 only compiled, not run on the board yet (first flash: `docs/testy.md` 162).

## Hardware

- ESP32-S3R8 (8 MB octal PSRAM in the chip) + W25Q128JVSI 16 MB flash; power 7–36 V on J2 or 5 V on USB-C.
- Pins for plugins: GPIO1/2 on J4, GPIO3–14 on P1 (2×10, 2.0 mm); GPIO3 is a strapping pin (input only); GPIO11–14
  have only ADC2 (no analog input with Wi-Fi). Pin table with connectors: [targets.md](../targets.md).
- Console UART0 only on P1-5 (TXD, GPIO43) / P1-7 (RXD, GPIO44), 3.3 V, no USB-UART bridge.
- USB-C is the native USB only (USB-Serial-JTAG, GPIO19/20): flashing works over it; on the Mac the port is
  `/dev/cu.usbmodem*`.
- RS485: isolated SP3485 on J6 (A, B, SGND), TX GPIO17 / RX GPIO18 / DE GPIO21; 120 Ω terminator by jumper H2 (off by
  default). CAN (TJA1051, J5, jumper H1) is not used.
- RTC PCF85063 (0x51) on the internal I2C bus GPIO38/39, INT GPIO40; backup cell on J7 – only a rechargeable cell (the
  board charges it from 3.3 V without a limit).

## Firmware on this board

- No display: no `ui` task, `grenton` runs on core 1; no SMART_PANEL_FM_4 module (I-28).
- Network: Wi-Fi station uplink, configuration AP as fallback.
- RS485: plugin bus `rs485-1` `"uart":"board"` (UART1 with DE GPIO21), off in the factory configuration.
- Test env `waveshare-s3-rs485can-n16r8-sniff` (0.5.18, passive TF-Bus sniffer): removed in 0.16.0 (op. 2026-11-15).
  The production RS485 driver still releases a DE pad hold left by it.
- RTC used (operator 2026-10-22, Z-776, `docs/odstepstwa.md` A-110): the system time is restored from the RTC at
  start and written after every SNTP sync and `SetDateTime`; `/api/status` `time.source`, `hw.rtc`, `/health/ready`
  check `rtc`.
- Limits and stacks: the DevKitC values, provisional until the first board run.

## Open hardware questions

- Z-778: GPIO21 (DE) is undriven while the board RS485 bus is off; whether the transceiver then holds the line is to
  be measured (`docs/testy.md` 162.4).
