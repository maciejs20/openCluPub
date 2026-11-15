# PSRAM probe (KC868-A8)

Stand-alone diagnostic image: tells whether the ESP32 module on the board has working PSRAM, without opening the
case. 10 boots in a row (software restarts), on each: the Arduino core's PSRAM detection and an own pattern test of
the whole detected PSRAM; then a summary with a verdict. After it, the Ethernet starts with the panel's values and
every link and DHCP event is printed with a time stamp (link flapping vs. no lease). Not panel firmware.

Build (Linux): `~/.platformio/penv/bin/pio run -d tools/psram-probe`, then copy
`~/pio-build/psram-probe/probe/firmware.bin` to `bin/psram-probe/psram-probe.bin` (app only: flashed into the panel's
factory slot at 0x10000, bootloader and partition table stay).

Flash (Mac) and read:
```
esptool.py --chip esp32 --port /dev/cu.wchusbserial2110 --baud 460800 write_flash 0x10000 bin/psram-probe/psram-probe.bin
screen /dev/cu.wchusbserial2110 115200        # press RST (EN) on the board; leave with Ctrl-A then K
```
Afterwards flash the panel firmware again (`platform/scripts/flash/flash_mac.sh`). Settings and files stay (the probe replaces
only the app).
