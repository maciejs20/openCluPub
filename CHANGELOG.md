# Changelog

Format: Keep a Changelog, SemVer. The first `## [x.y.z]` header is the firmware version number (read by
`platform/scripts/build/gen_common.py`).

## History

The full entries of 0.1–0.3 and of the 51 versions 1.9.0–1.34.2 (2026-11-15 to 2026-11-28) are kept unchanged in the
internal archive (`docs/archiwum/`), which is not part of the public copy. Below is a short summary of each version.

openClu 1.34.2 is firmware for ESP32-S3 boards that behaves towards the Object Manager and other CLUs like the CLU
of a Grenton-compatible installation (model `CLU_ZWAVE_2`). It takes the project over TFTP, runs it in Lua 5.3 with
the CLU libraries and virtual objects, keeps files on `a:` and `m:` and has the telnet service console on port 24.
The CLU side sees simulated TF-Bus modules (`IO_MODULE_DIN_8`, `ANALOG_DIN`, `DIGITAL_INPUT_MINI_FM`,
`SMART_PANEL_FM_4`, `ONEW_SENSOR` on a 1-Wire hub; at most 48 modules and 160 1-Wire sensors). On the web page each
module port is bound to an ESP32 pin or ADC input, a PCF857x expander, a 1-Wire thermometer or an MQTT topic. At
1.9.0 the CLU compliance table covered 81 % of 267 elements.

Five boards have images: Waveshare ESP32-S3-Touch-LCD-4.3 (its screen works as the `SMART_PANEL_FM_4` touch panel),
ESP32-S3-DevKitC-1 N16R8, Waveshare ESP32-S3-RS485-CAN, Kincony KC868-A2v3 (Ethernet, OLED service screen) and
Kincony KC868-A8 (classic ESP32, Ethernet). Nine build targets fall into four image classes: `full` (the CLU with Lua,
needs PSRAM), `lite` (static engine without Lua for the KC868-A8; to be removed), `tfbus` (openClu as a TF-Bus module
next to a real CLU; untested) and `gatealarm` (a CLU_GATE_ALARM gate fed by a beWave alarm panel over MQTT). The user
manual leaves out `tfbus` and `gatealarm` until they are tested. Every image version is a flash set with `upload.sh`.

The web page is in Polish; everything read-only is open and changes need the admin password. It runs OTA updates
with return to the previous version, and settings backup and restore. The firmware checks its own faults once per
second against a catalogue of 202 codes; the overview, `/health/ready` and the MQTT fault notifier (every image except
the KC868-A8) read that one list. Public images have no RS485 bus, Modbus channels, GATE MODBUS identity or zteBridge
notifier format. The sources are published under PolyForm Noncommercial 1.0.0. Hardware checks: 1.9.0 on the
KC868-A2v3 and the Touch-LCD-4.3, 1.33.4 on the Touch-LCD-4.3; the other versions were checked by automated tests
or changed only documentation.

### 1.34 (2026-11-27 to 2026-11-28)

- 1.34.2 (2026-11-28): manual update; chapter 6 compares openClu with vclu (github.com/Domktorymysli/vclu).
- 1.34.1 (2026-11-27): documentation; the public copy leaves out the GATE MODBUS specification.
- 1.34.0 (2026-11-27): public images have no RS485 bus, Modbus channels or Modbus gateway identity; only an
  experimental build keeps them. A device that ran the gateway identity starts as the CLU with modules (Z-991).

### 1.33 (2026-11-27)

- 1.33.7 (2026-11-27): manual updates.
- 1.33.6 (2026-11-27): manual updates and language review.
- 1.33.5 (2026-11-27): manual updates: board photos, the minimum for a new board (flash 8 MB, PSRAM 2 MB, preferably
  ESP32-S3), the KC868-A8 marked as the discontinued LITE line, `gatealarm` and `tfbus` hidden until tested.
- 1.33.4 (2026-11-27): fixed: the press-gesture hint on the sources page shows on the first page load; checked on a
  Touch-LCD-4.3.
- 1.33.3 (2026-11-27): manual screenshots re-shot.
- 1.33.2 (2026-11-27): shared platform update without a code change.
- 1.33.1 (2026-11-27): user manual rewritten in two parts, one for the home owner and one reference, with diagrams.
- 1.33.0 (2026-11-27): an MQTT input bound to a DIN or a SmartPanel button takes `click`, `short`, `long` and
  `hold:<seconds>`, so the module gets OnClick, OnShortPress, OnLongPress or OnHold whatever the network delay.

### 1.32 (2026-11-26 to 2026-11-27)

- 1.32.7 (2026-11-27): release candidate for the public release; no user-visible change.
- 1.32.6 (2026-11-27): release candidate; two page texts no longer mention the removed CA certificate upload.
- 1.32.5 (2026-11-27): documentation checked against the code; all screenshots replaced.
- 1.32.4 (2026-11-27): the public image passes the release scan; fixed: the 1.32.3 firmware did not build.
- 1.32.3 (2026-11-27): review fixes: MQTT and 1-Wire no longer stay stopped after 24.8 days of uptime, an MQTT
  prefix change takes effect at once, the notifier no longer sends twice, GATE ALARM table saves are retried.
- 1.32.2 (2026-11-27): public images send only the generic notifier message on `<prefix>/notify`; the zteBridge
  format stays in private builds.
- 1.32.1 (2026-11-26): fixed: the 1-Wire bus held the CPU clock "auto" at 240 MHz; the lock list left the page.
- 1.32.0 (2026-11-26): the status reply and the "Procesor" card list the power-management locks that hold the clock.

### 1.31 (2026-11-26)

- 1.31.0 (2026-11-26): web page fixes: the module list heading names the virtual CLU; green browser tab icon.

### 1.30 (2026-11-26)

- 1.30.0 (2026-11-26): settings groups are sub-tabs, one "Zapisz zmiany" saves all; CLU serial number "Z adresu MAC"
  or "Własny". Fixed: a typed serial number was dropped and 0 saved.

### 1.29 (2026-11-26)

- 1.29.0 (2026-11-26): web page clean-up; the page no longer offers MQTT over TLS (the firmware keeps it); a switch
  takes the CLU serial number from the MAC.

### 1.28 (2026-11-26)

- 1.28.1 (2026-11-26): green header icon.
- 1.28.0 (2026-11-26): notifier message format: generic `<prefix>/notify` or the zteBridge SMS gateway
  (`<prefix>/sms/send`); before, notifications never reached such a gateway.

### 1.27 (2026-11-26)

- 1.27.0 (2026-11-26): "Powiadomienia" has two sub-tabs and the fault selection three tables by severity. Fixed:
  saving the notifier settings failed with 413.

### 1.26 (2026-11-26)

- 1.26.0 (2026-11-26): one notification recipient for every severity, one allowed-hours window per severity; an
  update keeps the first window and the first set recipient.

### 1.25 (2026-11-26)

- 1.25.0 (2026-11-26): the fault selection sorts by any column; web page layout fixes on phones.

### 1.24 (2026-11-25)

- 1.24.0 (2026-11-25): page "Powiadomienia" under "Więcej": notifier state, settings, allowed time windows, fault
  selection, queue, log and a test notification.

### 1.23 (2026-11-25)

- 1.23.0 (2026-11-25): fault notifications over MQTT on every image except the KC868-A8, with chosen fault codes, a
  daily limit and a test message; the TF-Bus module image gets a broker connection for them.

### 1.22 (2026-11-25)

- 1.22.0 (2026-11-25): fault model, part 2: every overview item comes from the firmware fault list; new items for faults
  only the log showed; "No project running" and "CLU in emergency mode" are critical.

### 1.21 (2026-11-25)

- 1.21.0 (2026-11-25): fault model, part 1: the firmware checks its faults once per second against a catalogue of 202
  codes; the status reply lists the active faults and an open route serves the catalogue.

### 1.20 (2026-11-22 to 2026-11-23)

- 1.20.1 (2026-11-23): internal clean-up without a visible change; fixed: CLU store file writes are checked before
  they replace the old file, the KC868-A8 board page offers only one I2C expander.
- 1.20.0 (2026-11-22): new `gatealarm` image for DevKitC, RS485-CAN and KC868-A2v3: CLU_GATE_ALARM with Satel objects
  that follow a beWave alarm panel over MQTT, an "Alarm" page and a settings card. Not tried on hardware.

### 1.19 (2026-11-21)

- 1.19.2 (2026-11-21): boards without Wi-Fi drop the Wi-Fi driver; the KC868-A8 image fits its partition again.
- 1.19.1 (2026-11-21): fixed: the Ethernet-only KC868 boards build again.
- 1.19.0 (2026-11-21): web page look: a sixth theme "Kryształ", round switches, new dialog buttons.

### 1.18 (2026-11-21)

- 1.18.0 (2026-11-21): web page text review; an overview area where everything works shows one line, warnings and
  faults come first.

### 1.17 (2026-11-21)

- 1.17.0 (2026-11-21): Wi-Fi wizard in the configuration network; calm page look with five themes; an unreadable
  stored admin password opens the password setup instead of blocking the device; `upload.sh` in every image version.

### 1.16 (2026-11-17)

- 1.16.1 (2026-11-17): fewer needless log lines.
- 1.16.0 (2026-11-17): the CLU emulation starts when the network has an address, at the latest 30 s after the
  plugins; pin reading gaps before that are no longer warnings.

### 1.15 (2026-11-17)

- 1.15.0 (2026-11-17): a 1-Wire thermometer can feed the temperature port of a `SMART_PANEL_FM_4`.

### 1.14 (2026-11-16)

- 1.14.1 (2026-11-16): thermometers fed from MQTT are labelled on the sources page and counted on the hub module.
- 1.14.0 (2026-11-16): simpler web pages; the settings group "Czas" is removed (the Object Manager sets the time zone
  and NTP server); documentation audited against the code.

### 1.13 (2026-11-15 to 2026-11-16)

- 1.13.2 (2026-11-16): web page fix in the memory tab.
- 1.13.1 (2026-11-16): fixed: the device could hang on the interrupt watchdog at start and during operation.
- 1.13.0 (2026-11-15): flash write counter on the overview; late pin sample diagnostics in the log; flashing openClu
  over the garage e-paper display product erases that product's data.

### 1.12 (2026-11-15)

- 1.12.0 (2026-11-15): the TF-Bus module image for the Touch-LCD-4.3 is removed; only the RS485-CAN has it.

### 1.11 (2026-11-15)

- 1.11.0 (2026-11-15): CPU clock setting 80, 160, 240 MHz or auto, applied without a restart; default 240 MHz.

### 1.10 (2026-11-15)

- 1.10.1 (2026-11-15): build fixes without a behaviour change.
- 1.10.0 (2026-11-15): the "Procesor" card shows the run time at each CPU clock since start (ESP32-S3 boards).

### 1.9 (2026-11-15)

- 1.9.0 (2026-11-15): first public release with sources (PolyForm Noncommercial 1.0.0), after 470 private versions:
  CLU emulation, simulated TF-Bus modules, SmartPanel, sources, web page, OTA; checked on KC868-A2v3 and Touch-LCD-4.3.

## [1.34.3] - 2026-11-28

### Documentation

- CHANGELOG: every entry is in English, the Plan section is removed, and the history up to 1.34.2 moved to the
  archive; this file starts with a summary of those versions.
- Project rules: a public release also builds the internal images of every target into the internal image directory.
