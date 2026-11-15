# ESP32-S3-DevKitC-1 N16R8

Target `esp32s3-devkit-n16r8` ([targets.md](../targets.md)); spec `src/bsp/boards/esp32s3_devkit/board_spec.h`.

## Hardware

- Module ESP32-S3-WROOM-1 N16R8: 16 MB flash, 8 MB octal PSRAM (GPIO26–32 flash, GPIO35–37 PSRAM – not for plugins).
- No display, touch, SD card or RS485 transceiver; every free GPIO is on the pin headers.
- USB: USB-Serial-JTAG on GPIO19/20, UART0 (GPIO43/44) through the USB-UART bridge.
- Strapping pins: GPIO0 (BOOT button), GPIO3 (JTAG, input only), GPIO45, GPIO46.
- GPIO1–10 have ADC1 (analog with Wi-Fi); GPIO11–20 only ADC2, which Wi-Fi takes.
- RGB LED on GPIO38 (v1.1) or GPIO48 (v1.0) loads that line.

## Firmware on this board

- No display: no `ui` task, `grenton` runs on core 1; no SMART_PANEL_FM_4 module (I-28).
- Network: Wi-Fi station uplink, configuration AP as fallback.
- RS485 needs an external 3.3 V transceiver (wiring: [targets.md](../targets.md) §3). Default buses (all off) and
  the pins offered to plugins: [targets.md](../targets.md).
- GPIO0 carries the role „przycisk BOOT – tryb serwisowy” in the spec, but no code reads the button (Z-524).

## Sources

ESP32-S3 datasheet and ESP32-S3-DevKitC-1 user guide (Espressif); the header of `board_spec.h`.

## Open hardware questions

- Board revision (v1.0 / v1.1) decides which GPIO carries the RGB LED.
- First-flash checks: `docs/archiwum/testy-archiwum.md` chapter 79 (archived; board acceptance checklist 0.5, AC-1, in `docs/testy.md`).
