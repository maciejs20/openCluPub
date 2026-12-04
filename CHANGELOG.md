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

## [2.0.4] - 2026-12-04

### Summary

Documentation for the public release; the image carries only this documentation change compared with 2.0.3, so the
2.0.3 hardware checks on the KC868-A8 and the POE-8DI-8DO apply to it. The new screenshots were taken from the two
running boards in view-only mode.

### Documentation

- README and user manual brought up to date for 2.0.x: board status (KC868-A8 checked on hardware, POE-8DI-8DO run
  without a fault), power and cable needs per board, 1-Wire pins of the POE-8DI-8DO and KC868-A8, the roaming switch
  as a Wi-Fi remedy, default network name `openclu-xy`, 25 thermometers per hub, the full hardware test in the
  service chapter, the build tiers and the release image list (six full images).
- Three screenshots: Zasoby with the pin refresh and the tasks grouped per core, Serwis with the full hardware test,
  Ustawienia → Procesor with „auto”.
- Hardware and target documents: the KC868-A8 task stacks (CLU stack in PSRAM, `flash_io` task), the POE-8DI-8DO
  output level confirmed and the board run on hardware, stale statements about unchecked boards and unfinished
  Wi-Fi plans removed.
- The GATE ALARM and TF-Bus module images are no longer described in the README, the manual, the target list, the
  hardware document and the board documents; internal backlog numbers and links to files outside the public copy
  were removed.

## [2.0.3] - 2026-12-04

### Summary

Tested on the KC868-A8 (139918d5, operator 2026-12-04): project upload from Object Manager twice, Storage, the port
24 shell, key change and CLU IP from OM, the hardware test (docs/testy.md 258, 259); a saved „auto” became 240 MHz
at the first start; internal RAM free 129 KB. POE-8DI-8DO runs it without a fault.

### Fixed

- The full hardware test no longer raises the fault „Malo wolnej pamieci RAM” (`sys.heapLow`) with its own internal
  RAM step, during the test and 10 s after it. `/api/status` `memory` and `/api/memory` show
  `internal_min_by_hwtest`: the lowest free internal RAM since start was set by the test and cannot be reset until
  the next restart (Z-1026).
- The hardware test on the KC868-A8 no longer logs about 30 „pin samples missed” warnings: late pin samples while the
  test runs (its flash reads stop both cores of a plain ESP32) are neither counted nor warned, like those of a flash
  write. Outside the test a run of late samples logs one warning with its context, and again only after 60 s without
  one (Z-1031).
- The fault „Odrzucone ramki CLU” counts dropped CLU frames only within one burst: a burst ends at the next handled
  frame or after 60 s without a dropped frame, so single dropped frames hours apart no longer add up to 20 (Z-1027).

### Documentation

- Z-1025: the Ethernet (W5500) receive task has priority 15 and no core pinning, so it can run on core 1 above the
  TF-Bus task; the fix needs an espPlatform change and stays open.

## [2.0.2] - 2026-12-04

### Summary

Only built and checked by automated tests.

### Changed

- KC868-A8: the CPU clock setting offers 80, 160 and 240 MHz without „auto”, default 240 MHz; a saved „auto”
  becomes 240 MHz at the first start. On this board the Ethernet driver keeps the bus at full speed, so „auto” stayed
  at 240 MHz anyway. The board list in `/api/status` names the allowed values (`board.cpu_clocks`) and the settings
  page shows only those. Other boards keep „auto” as the default (Z-1014).
- The CPU clock option „240 MHz” no longer says „(domyślnie)”: the default is „auto” on every board except the
  KC868-A8, where it is 240 MHz.

## [2.0.1] - 2026-12-04

### Summary

The KC868-A8 and the POE-8DI-8DO run 2.0.1 (62568733): on the A8 internal RAM free went from 109 948 B to 129 268 B,
the clock rows are shown, no fault (Z-1014). The KC868-A8 steps of docs/testy.md 258 are not run yet.

### Added

- KC868-A8: the stack of the CLU emulation task (24 KB) is in PSRAM, which leaves about 19 KB more internal RAM
  (estimate). Its flash reads and writes (project files, Storage, settings, keys) run on a small new task with an
  internal stack; if such a call does not finish in 2 s, the device restarts with the reason `flash_io`. The other
  task stacks stay in internal RAM. Other boards are unchanged (Z-1014).
- KC868-A8: the „Taktowanie od startu” rows (time per CPU clock) are shown, as on the other boards.

### Changed

- espPlatform 0.63.0 and SDK package panel.10 (on the KC868-A8: task stacks in PSRAM allowed, a core dump stack for
  a crash on such a stack, CPU clock time statistics).

## [2.0.0] - 2026-12-04

### Summary

Major version on operator order (2026-12-02). The KC868-A8 and the POE-8DI-8DO run 2.0.0 builds; on the KC868-A8 the
image of commit ff0d14be was measured on 2026-12-04 through `/api/memory` and `/api/status` (Z-1014). Everything else
is only built and checked by automated tests.

### Added

- A full hardware test on the „Serwis” page („Pełny test sprzętu”, admin login): it tests all free internal RAM and
  PSRAM with three patterns, reads the whole flash, verifies the running firmware image and every partition, and
  checks the I2C bus, the RTC, the Ethernet PHY and the 1-Wire buses the board has. It takes tens of seconds; the CLU
  emulation is paused for that time and Object Manager sees the CLU unavailable; input changes during the pause are
  not replayed: each input whose last value differs from the one the project had reaches it once at the end. It
  writes no flash and switches no output. The quick „Autotest” stays as it was (Z-1016).

- A TF-Bus module image for the Waveshare ESP32-S3-POE-ETH-8DI-8DO (`waveshare-s3-poe-8di8do-n16r8-tfbus`, built
  only on order): openClu is one IO_MODULE_DIN_8 on a real CLU's TF-Bus, with DI1–DI8 as its inputs, DO1–DO8 as its
  outputs and Ethernet as its network. It reports inputs, outputs and 24.0 V, runs BLINK and distributed logic
  without the CLU and keeps the distributed-logic groups across restarts. The „Moduł TF-Bus” card shows the inputs,
  outputs and distributed-logic mode; a failed output write is a fault („TF-Bus: wyjscia modulu niezapisane”). Not yet
  tried on a real bus (Z-992).

- Settings → „Sieć” has „Przechodzenie między punktami dostępu” (boards with Wi-Fi, default off): the station moves
  to a stronger access point of the same network, with 802.11r fast transition where the access points offer it;
  applied at once, no restart (Z-1023).
- Settings → „Sieć” has „Uśpienie przy bezczynności” (boards with Wi-Fi and without Ethernet, default off):
  automatic light sleep while idle, applied at once; a refusal by the board shows under the switch and in
  `/api/status` (Z-1018). Light sleep can delay input sampling, so it is meant for boards without fast inputs.

### Changed

- The 1-Wire bus no longer logs every automatic scan: a normal pass writes nothing, a new problem (empty bus, bus
  error, full table) is logged once until it changes, and a changed number of devices is noted (Z-1006).
- The CPU clock setting defaults to „auto” (80–240 MHz by load). A board that kept the former default „240” moves
  to „auto” once with this update; another clock chosen by the user, or „240” chosen later, stays (Z-1012).
- The „Procesor” card (on the „Zasoby” page from 960 px) shows the measured pin refresh: period, longest pass,
  last late read against the tolerance and missed samples (Z-1007).
- The „Procesor” card lists the tasks under the core they run on („Rdzeń 0”, „Rdzeń 1”, „Dowolny rdzeń”); before,
  one list flowed across both columns and put tasks under the wrong core header (Z-1011).
- KC868-A8: memory blocks above 512 B (before: above 1024 B) are taken from PSRAM first, among them the MQTT client
  buffers and the web server header buffer, so more internal RAM stays free. The other boards keep 1024 B (Z-1014).
- A Secret Key that openClu generates or derives uses only the characters 0–9 and A–F, so it is easy to type into
  Object Manager; a key already stored on the board stays as it is (Z-1003).
- The default network name is „openclu-xy” (xy = the last byte of the MAC address in hex), so several boards can
  be told apart on the network and in startupPortal; a board still using the former shared name „openclu” moves
  to its own name once with this update, a name chosen by the user stays (Z-1009).
- The browser tab icon has a transparent background instead of a black square (Z-1008).
- „Odrzucone ramki CLU” warns only while at least 20 frames in a row are dropped and clears as soon as Object
  Manager talks with the right key again; a re-key during a normal discovery or a single frame no longer warns.
  „Błędne hasła administratora” appears from 3 failed logins, with the right Polish word form (Z-1002).
- On the KC868-A8 own modules can be added after the fixed ones, as on the other boards with fixed inputs and
  outputs; the fixed modules stay locked (Z-1010).
- A pin sample delayed by a flash write or erase (deleting the core dump, OTA, saving settings) is expected and no
  longer counted as a missed sample or warned about; espPlatform 0.61.2 records the core dump erase and OTA as flash
  writes (Z-1019).
- Build: a version set or its ELF archive entry deleted by hand is written again by the next build (espPlatform
  0.61.3, Z-998).
- espPlatform 0.62.0 (from 0.61.3): SDK package `esp32-3.3.8-h-panel.8` with 802.11r fast transition and tickless
  idle, both inert until a setting turns them on; run-time switches for Wi-Fi roaming, 802.11r and light sleep.
- espPlatform 0.62.1: the Ethernet PHY registers are read only on demand and a busy read is retried, so the
  driver's `phy is busy` error on the KC868-A8 should be rare (Z-1024).
- espPlatform 0.62.2 with SDK package panel.9: on the KC868-A8 (plain ESP32) the network stack and Wi-Fi buffers
  are allocated in PSRAM first, which frees internal RAM (Z-1014); the ESP32-S3 boards are unchanged.
- Build: a TF-Bus module image uses the board's own network, Wi-Fi, Ethernet or both; before, the board check
  allowed only Wi-Fi (op. 2026-12-04, Z-992).
- Build: the GATE ALARM class no longer bans the display, analog inputs, 1-Wire, RS-485 and I2C expanders in the
  board check; it leaves out only modules, SmartPanel and Modbus (op. 2026-12-04). No image changes.
- The expander plugin source is split into four files, each under the 600-line limit; behaviour is unchanged (Z-994).

### Fixed

- A TF-Bus module image links again: the full hardware test no longer calls the CLU emulation in an image
  without it (the link of every `-tfbus` image failed since the hardware test came in 2.0.0).
- A 1-Wire thermometer reports its whole 48-bit serial number as SensorSerialNumber, a positive number as on a real
  CLU; before, Object Manager showed a negative or cut value (Z-1004).

### Documentation

- Backlog Z-1014: openClu's own small allocations are already in PSRAM; the remaining internal RAM on the
  KC868-A8 belongs to the web server, network, Ethernet, MQTT client and task stacks (measured per boot step).
- Hardware test 256: the IO_MODULE_DIN_8 image on a real TF-Bus. Deviations A-132 to A-134 of the IO_MODULE_DIN_8
  model. The TF-Bus specification describes the model and the board's own network for every TF-Bus image.

## [1.39.0] - 2026-12-02

### Summary

1-Wire thermometers no longer need a manual scan. Only built and checked by automated tests; nothing was run on a
board.

### Added

- Every running 1-Wire bus is scanned automatically once a minute. A thermometer that appears is bound at once to the
  first hub module (`DIGITAL_INPUT_MINI_FM` or `ANALOG_DIN`) with room, and the module list is saved (A-131).
- The overview warns „Nowy termometr <ROM> podłączony – wykonaj discovery w projekcie Grenton (Object Manager)” for
  every bound thermometer the loaded project has no `ONEW_SENSOR` object for. The warning goes away when Object
  Manager sends a project with that sensor.
- The overview warns about a new thermometer that could not be bound, with the reason: no hub module, every hub
  full, or 160 sensors on the list. `/api/status` has the new fields `onewire.new_sensors`,
  `onewire.new_sensors_total`, `onewire.new_hubs` and `onewire.unbound_new`; `/api/plugins/state` has
  `onewire.awaiting_sensors`.

### Changed

- A hub module takes up to 25 thermometers (was 20), and one 1-Wire bus holds up to 25 (A-30).
- A bound thermometer that a scan does not see stays bound; it is reported lost only after three failed read cycles
  (about 180 s), as before.
- When the module list has no 1-Wire hub module at all, openClu adds a `DIGITAL_INPUT_MINI_FM` for a new
  thermometer and warns „Nowy moduł 1-Wire <SN> dodany – wykonaj discovery w projekcie Grenton (Object Manager)”.
  With every hub full (25) no hub is added.
- Saving a module list that removes a 1-Wire thermometer which answers on the bus (alone or with its hub) is refused
  with „termometr 1-Wire <ROM> odpowiada: odłącz go przed usunięciem”. A lost thermometer can be removed,
  which clears its fault. „Odepnij” is shown only for lost bus thermometers and MQTT sensors.
- A thermometer whose binding could not be saved is listed on the overview with the reason.

### Fixed

- „Źródła”: the state of a 1-Wire bus pin is one short word with the full sentence in the tooltip, so it no longer
  runs under the „Termometry” link (Z-1000).
- „Źródła”: an empty bus that waits for its first thermometer shows „brak czujników” with the LED off instead of a
  yellow warning (Z-1001).

### Documentation

- Deviation A-131 (automatic scan and binding, accepted op. 2026-12-02) and A-30 (25 per hub); the 1-Wire row of the
  compliance table; plugin description 12.1 and 12.4; API fields; manual; hardware test section 254; Z-1000 and
  Z-1001 closed.

## [1.38.1] - 2026-12-02

### Summary

espPlatform pin moves from 0.61.0 to 0.61.1. Only built and checked by automated tests; nothing was run on a board.

### Fixed

- A core dump in an older format left on the board by other firmware (for example the factory demo of the
  POE-8DI-8DO) is now recognised as foreign and raises no fault: the summary that ESP-IDF reads from such a dump has
  an empty app SHA, so the SHA now comes from the dump's ELF note in that case too (Z-997).

## [1.38.0] - 2026-12-02

### Summary

Only built; nothing was run on a board. The platform component moves to espPlatform 0.61.0, whose build script
selects build targets by tier. The six `full` images were built with `build_all.sh --tier 2`.

### Changed

- Every build target has a build tier: tier 1 (KC868-A2v3, KC868-A8, Waveshare RS485-CAN, Waveshare POE-8DI-8DO,
  class `full`) is built for every release, tier 2 (ESP32-S3-DevKitC-1 and Waveshare Touch-LCD-4.3, class `full`) for
  an x.y.0 release, tier 3 (the `gatealarm` and `tfbus` images) only on order.

### Removed

- The `gatealarm` images of the Kincony KC868-A2v3 and the Waveshare POE-8DI-8DO. The `gatealarm` class stays on the
  ESP32-S3-DevKitC-1 and the Waveshare RS485-CAN.

### Documentation

- Build instructions name the tier command `build_all.sh --tier 1|2|3` (Z-999).

## [1.37.2] - 2026-12-02

### Summary

Only built; nothing was run on a board. The platform component moves to 0.60.2.

### Fixed

- A stored crash dump in an older format, such as the one left by the factory demo of the Waveshare POE-8DI-8DO
  board, is now recognised as coming from other software. Before, the overview still showed it as a crash of
  openClu (Z-997).

## [1.37.1] - 2026-12-02

### Summary

Internal cleanup with no visible change: openClu no longer carries a memory model for boards without PSRAM. Only
built and checked by automated tests; nothing was run on a board.

### Removed

- The code path for a board without PSRAM: internal RAM in place of PSRAM, the internal RAM budget of the start
  blocks and the board rules that allowed such a board. Every board needs PSRAM, and a board description without it
  stops the build with a message saying so (Z-995).

### Documentation

- Architecture, build targets, API, CLU plugins and TF-Bus spec: every board needs PSRAM; a board description
  without it does not compile.

## [1.37.0] - 2026-12-02

### Summary

espPlatform pin moves from 0.53.2 to 0.60.1. First-run setup now shows only the setup card, and a core dump left by
another firmware (for example the factory demo of a board) is no longer reported as an openClu crash. Only built and
checked by automated tests; nothing was run on a board.

### Added

- `/api/status` field `coredump.foreign` (Z-997).

### Changed

- espPlatform 0.60.1 (from 0.53.2): SDK package `esp32-3.3.8-h-panel.7`, whose idle task of each core has 1536 B of
  stack instead of 1024 B (1 KB more internal RAM on a dual-core chip); every build keeps the firmware.elf of its
  version under `bin/elf/`; the zteBridge order format of the notifier (private builds only) uses the fixed topics
  `/internet/mc889/sms/send` and `/internet/mc889/sms/sent`; a notifier fault that returns after a restart with repeat
  „never” sends no second message.
- Before the admin password is set, the page hides the navigation, the bottom bar and the header access text and
  login button; only the setup card shows (Z-961).
- A stored core dump written by an image that never ran on this device as openClu (a factory demo, another product)
  raises no `sys.coredump` fault and no notification. The service section shows it as „Zrzut z innego
  oprogramowania” with the same download and delete buttons (Z-997).

### Documentation

- API docs: `coredump.foreign`. Architecture and user manual: SDK package `panel.7`. Build targets: the ELF
  archive `bin/elf/` and how to decode a dump of a version whose set was pruned.

## [1.36.1] - 2026-12-01

### Summary

Remarks from the first run of 1.35.0 on the Waveshare ESP32-S3-POE-ETH-8DI-8DO. A new board without a project is no
longer shown as a fault, nor is an empty 1-Wire bus that never had a sensor, the overview headline names a single
fault, and the board documents record the traced input and output circuits and the board components. Only built and
checked by automated tests; nothing was run on a board.

### Changed

- A board that has no project yet (no `MAIN.LUA`, no `BAD_M.LUA` and no project key from Object Manager) shows the
  information „CLU czeka na konfigurację z Object Managera” instead of the fault „CLU w trybie awaryjnym”: no fault,
  no notification, and `/health/ready` is not degraded for it. Object Manager still gets the same answers as from a
  CLU without a project (deviation A-130). A project that was sent and does not load is still a fault.
- `/api/status` gives the emergency cause `no_project` and the new field `awaiting_project`; `/health/ready` gives
  `script.load_error` `no_project` for the same state.
- With exactly one fault the overview headline names it („openClu ma usterkę: <title>.”).
- 1-Wire on every board: when no sensor was seen since start and none is configured or bound, an empty bus shows
  the information „1-Wire: brak czujników” instead of the fault „Magistrala 1-Wire nie działa”; no notification, and
  `/health/ready` is not degraded for it (new field `onewire.awaiting_sensors`). A configured or bound sensor, or one
  seen since start, keeps an empty bus a fault. After a restart, sensors only found by a scan (not in the
  configuration, not bound) are forgotten, so the bus shows „brak czujników” until a scan finds them again.
- Before the admin password is set, the navigation lists no openClu sections; after setup it shows the list for the
  board. The header access text and login button still show (Z-961, needs espPlatform).

### Fixed

- The overview no longer shows a lone „–” under the headline on a board without a screen.

### Documentation

- Waveshare ESP32-S3-POE-ETH-8DI-8DO: the active-low outputs and the dry-contact inputs are confirmed by the circuit
  the operator traced (no longer a hypothesis); the board components (RS485 and CAN transceivers, protection,
  optocouplers, isolated converters, jumpers) are listed in the board spec and `HARDWARE.md`; the user manual
  describes the inputs as dry contacts; test section 252 drops the level measurements.
- KC868-A8 with the ESP32-WROOM-32E-N16R2 module: the INT output of the input expander is wired to GPIO16, the PSRAM
  chip select of this module, so an input change corrupts PSRAM reads (on 1.36.0 a DI1 short crashed the board and
  PSRAM was missing after the reboot). Besides removing U17 the INT pin must be lifted (or its trace cut) and left
  unconnected; with the pin lifted the operator saw no reboot and PSRAM stayed found while toggling an input. The
  board documents, the user manual, the flash note and test section 253 (precondition and an input step) say so.
  Z-990 closed.
- Backlog: Z-997 (core dump of another application, needs espPlatform); Z-961 updated with the exact espPlatform
  change for the setup screen.

## [1.36.0] - 2026-12-01

### Summary

The Kincony KC868-A8 now runs the full image, but only on a board whose module was replaced by an
ESP32-WROOM-32E-N16R2 (16 MB flash, 2 MB PSRAM) and whose 433 MHz receiver buffer U17 was removed. The LITE line for
the stock 4 MB module is removed. Only built and checked by automated tests; nothing was run on a board (test
section 253).

### Changed

- Kincony KC868-A8: image `kc868a8-n16r2` (with an OTA upload env) replaces the LITE image. It runs the CLU emulation
  with Lua (1 MB Lua heap in PSRAM), the port 24 console, MQTT with TLS, the fault notifier and the live status
  push, with the CLU limits of the other full boards. Ethernet only, as before; the fixed set of
  `INTERNAL_IO_MODULE_DIN_8` (relays K1–K8, inputs DI1–DI8) and the 1-Wire hub stay locked.
- On this board every task stack is in internal RAM, because the plain ESP32 turns its cache off for every flash
  access and then needs an internal stack; PSRAM holds the Lua heap and the large buffers.
- GPIO16 is the PSRAM chip select of the new module and is reserved; the input expander has no interrupt line and
  its inputs are read by the 10 ms pin sampling.
- The plugin files of this board may be 12 KB, so the 1-Wire correction table of 160 sensors fits; a settings backup
  may be up to 48.5 KB.
- The project engine report in `/api/status` and `/health/ready` keeps only the Lua engine fields.
- Partition table change on the KC868-A8: the new image uses the 16 MB table (two 5 MB app slots), so the first
  install is a USB flash with `flash.py kc868a8-n16r2`; OTA from a LITE image is not possible. The replaced module
  is new and holds no data, so nothing is migrated; settings come back only from a backup file made on the old
  board (Serwis › Kopia ustawień).

### Fixed

- The `-ota` upload envs of every board pointed at a missing `scripts/flash/ota_upload.py`; they now call
  `platform/scripts/flash/ota_upload.py`.

### Removed

- The LITE line: the KC868-A8 4 MB image `kc868a8-n4`, the static project engine, its limits, its four fault codes,
  the „Projekt LITE” block of the overview and the LITE rows of the remote acceptance suite.

### Documentation

- Targets list, hardware description, board notes, manual and README: the KC868-A8 needs the module swap and U17
  removed; the operator decisions of 2026-12-01 are recorded with the ESP-IDF sources.
- Test section 253: first run of the KC868-A8 with the new module, with the free internal memory and stack margins
  read after the start and after a project upload; the LITE test sections moved to the archive.
- Deviations A-59, A-60, A-71, A-72, A-82 and A-100 to A-107 withdrawn with the LITE line.
- Backlog: Z-987 closed, the LITE entries closed, Z-990 updated, new Z-995 (memory model without PSRAM has no board)
  and Z-996 (stack and limit sizes of the KC868-A8 to measure).

## [1.35.0] - 2026-12-01

### Summary

New target Waveshare ESP32-S3-POE-ETH-8DI-8DO with the image classes `full` and `gatealarm`. Only built and checked by
automated tests; nothing was run on the board. The active level of the outputs DO1–DO8 is not measured yet: check it
on the first board before the built-in module drives a load (test section 252).

### Added

- Target Waveshare ESP32-S3-POE-ETH-8DI-8DO (ESP32-S3-WROOM-1U N16R8): images `waveshare-s3-poe-8di8do-n16r8`
  (with an OTA upload env) and `waveshare-s3-poe-8di8do-n16r8-gatealarm`. Ethernet on the W5500 with PoE only; Wi-Fi
  stays off for now (Z-993). The built-in module `INTERNAL_IO_MODULE_DIN_8` binds DI1–DI8 to its inputs and DO1–DO8 to
  its outputs and is locked; further modules may follow it. RS485 with direction control, the PCF85063 clock, the UART0
  console on the header pins. A TF-Bus module image for this board comes later (Z-992).
- Safety: the outputs DO1–DO8 are DC transistor switches up to 40 V DC. Never connect 230 V AC or any AC voltage to
  the board; switch mains loads only through an external relay or contactor wired by a qualified electrician with the
  power off.
- The TCA9554 expander drives the outputs: it is switched off at start in every image, written register by register,
  and checked once per second, so outputs that the chip lost after a brief power dip are written again at once (one
  warning line in the log).
- `/api/status` `board.fixed_outputs` names what the board's fixed outputs switch (`relay`, `transistor`, `none`); the
  web page shows „Wyjście DO1” on this board and keeps „Przekaźnik K1” on the KC868 boards. The built-in module card
  of a board with transistor outputs shows the DC/230 V warning.
- The expander entries of `/api/plugins/state` carry the `chip` of a board device; the page names the TCA9554
  correctly instead of guessing a PCF8574 from the address.

### Documentation

- The board spec of the Waveshare ESP32-S3-POE-ETH-8DI-8DO records the decisions of 2026-11-29 and 2026-12-01;
  the targets list, the hardware description, the user manual, the README and the built-in module description cover
  the board with the safety warning; the API description gives the new status field and chip values.
- Test section 252: first run of the board, the output level measured before any load.
- Backlog: Z-992 (TF-Bus module image for this board), Z-993 (Wi-Fi with Ethernet on this board) and Z-994 (expander
  plugin source file above the size limit); Z-599 has the current count of the stale page checks.

## [1.34.3] - 2026-11-28

### Documentation

- CHANGELOG: every entry is in English, the Plan section is removed, and the history up to 1.34.2 moved to the
  archive; this file starts with a summary of those versions.
- Project rules: a public release also builds the internal images of every target into the internal image directory.
