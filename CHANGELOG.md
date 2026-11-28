# Historia zmian

Format: Keep a Changelog, SemVer. Pierwszy nagłówek `## [x.y.z]` to numer wersji firmware (czyta go
`platform/scripts/build/gen_common.py`). Historia wersji testowych sprzed 1.9.0 nie jest publikowana.

## [1.34.2] - 2026-11-28

### Documentation

- Manual: chapter 6 compares openClu with vclu (github.com/Domktorymysli/vclu), the project the author meant; the
  earlier text described an unrelated project (OpenGr8on). Facts about vclu come from its README.

### Plan

Stage closed: manual review of 2026-11-27. Remaining: public release after the operator declares a stable version.

## [1.34.1] - 2026-11-27

### Documentation

- The public copy leaves out the GATE MODBUS specification (`docs/gate-modbus/`). Technical docs that stay name it
  without a link and state that RS485, Modbus channels and the GATE MODBUS identity exist only in an experimental
  build (Z-991).

### Plan

Stage closed: public copy without the GATE MODBUS spec. Remaining: public release after the operator declares a stable
version.

## [1.34.0] - 2026-11-27

### Changed

- Public images have no RS485 bus, Modbus channels or Modbus gateway identity: the page, the settings and the API
  behave as on a board without them. Only an experimental build (a local build flag) still has them. A device that
  ran the gateway identity starts as the CLU with modules after the update and the overview says so until the
  settings are saved (Z-991).

### Documentation

- Manual and README: Modbus, RS485 use and the Modbus gateway identity are removed. HARDWARE.md and the API reference
  mark them as experimental-build only; the build guide names the experimental build flag next to the portal flag.
- Manual: the screenshots of the Sources tab (desktop and phone), the „Podłącz…” dialog, the CLU settings and the
  Board tab are re-shot on the 1.34.0 public image, without Modbus, RS485 or the gateway identity; the CLU settings
  caption no longer names the identity.

### Plan

Stage closed: manual review of 2026-11-27. Remaining: public release after the operator declares a stable version.

## [1.33.7] - 2026-11-27

### Documentation

- Manual: the author's own edits. Chapter 1 opens with a note that product and maker names only illustrate the topic,
  recommends the original system for production use, says the project is not meant to replace it and is good for
  learning; the paragraph on trusting the home network is removed. Chapter 3: the safety and power section and the
  KC868-A8 rework plan are removed, the RS485-CAN entry says RS485 is not used by the project at present, the DevKitC
  entry says it has no ready connectors. Chapter 5 no longer lists Modbus devices.

### Plan

Stage closed: manual review of 2026-11-27. Remaining: public release after the operator declares a stable version.

## [1.33.6] - 2026-11-27

### Documentation

- Manual and README: the touch-screen board is described as working as the SmartPanel touch panel (`SMART_PANEL_FM_4`),
  not as a simulation or imitation; the chapter on the panel states what Object Manager sees and what the screen does.
- Manual: "szafka" is "rozdzielnica" everywhere.
- Manual: the sentences "nobody has run this image on a real board" and "an A8v3 image only on request" are removed;
  the section "Co kupić oprócz płytki" is removed; the advice "use the web page for daily diagnostics" and the "check
  the power supply headroom" hint are cut. The Ethernet recommendation, the RS485-CAN DIN-rail and shared 24 V supply
  sentence, the vClu / openClu "when to use which" lines and the KC868-A8 note (image still in 1.33.x, LITE line to
  be removed) stay, as the operator ordered.
- Manual: "udaje", "symulowane", "pokazuje" and "obsługuje" are replaced by what the device does (virtual modules,
  panel on the screen, the service screen, the input and output module).
- Manual: chapter 5 lists per-thermometer 1-Wire calibration (y = a · x + b) and links the section, which is now a
  heading ("Korekta wskazań termometrów 1-Wire"); the thermometer walkthrough in chapter 9 links it too.
- Manual and README: language review. Calques and passive or colloquial phrasing are rewritten in plain Polish, "openClu"
  and "CLU" are masculine throughout, and commas, capitals after colons and list endings are corrected. Page labels
  are quoted as on the page.
- Manual: chapter 6 opens with a statement that vClu (OpenGr8on) is an unrelated project with no shared code, and why
  openClu exists, followed by one sentence of the author's opinion recommending vClu.

### Plan

Stage closed: manual review of 2026-11-27. Remaining: public release after the operator declares a stable version.

## [1.33.5] - 2026-11-27

### Documentation

- Manual: photos of the five supported boards added (from the board makers, with the source under each; they are not
  covered by the project licence). The DevKitC is named "or a compatible clone" with a hint to check N16R8.
- Manual: the four Object Manager screenshots are removed; the steps are written without pictures. The ESP Tool
  screenshot is added.
- Manual: the Waveshare RS485-CAN can run from the 24 V DC supply of the CLU cabinet (7–36 V on J2, DIN-rail housing);
  stated in the board list, the shopping list and the safety section.
- Manual: network line per board, a recommendation of an Ethernet board (KC868-A2v3) for permanent use, and a FAQ entry
  on Wi-Fi dropouts.
- Manual: review fixes. The 1-Wire step says to switch the bus on; the MQTT gesture table names the Object Manager
  event of each command; the dialog button is named "Podłącz"; the RS485-CAN supply is stated once as 7–36 V DC (24 V
  fits) or USB-C 5 V; the old access-point screenshot is removed; esptool 5 syntax is explained; a FAQ entry covers a
  changed router or Wi-Fi password; long lines are rewrapped and repeated facts shortened.
- Manual: chapter 4 gives the minimum for a new board (flash 8 MB, PSRAM 2 MB, preferably ESP32-S3; no boards without
  PSRAM, no ESP32-P4). The KC868-A8 is marked as the discontinued LITE line (to be removed, Z-987); its successor
  KC868-A8v3 has no image and is added only on request with a board to test (Z-988). The old A8 is no longer
  recommended in the shopping list.
- Manual and README: the gate-alarm and TF-Bus module images are no longer described (hidden until tested, Z-989); the
  chapters after "Bramka alarmowa" are renumbered. `docs/gate-alarm/` and `docs/tfbus-spec.md` are left out of the
  public copy, and the documents that stay public no longer link to them.
- Backlog: Z-987 (remove the LITE line), Z-988 (KC868-A8v3 on request), Z-989 (images hidden until tested), Z-990 (KC868-A8
  schematic and the GPIO16 interrupt in the board files).

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–248).

## [1.33.4] - 2026-11-27

### Summary

Page fix, built for the Waveshare Touch-LCD-4.3 and checked on that board (result in the report).

### Fixed

- Źródła: the hint with the accepted press gestures (click, short, long, hold) under the key of an MQTT input bound to
  a binary input now shows on the first load of the page, not only after switching to another tab and back.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–248).

## [1.33.3] - 2026-11-27

### Summary

Documentation only: the screenshots of the user manual are shot again on a Waveshare Touch-LCD-4.3 running 1.33.2, and
new ones are added. No firmware change; nothing built.

### Documentation

- Manual screenshots re-shot from the live page (light theme, one dark example, phone shots 390 px wide). Addresses,
  network names, MAC addresses, serial numbers, topic prefixes and the broker address in them are replaced with
  example values.
- New screenshots: login window, add module, connect window (desktop and phone), 1-Wire thermometer list, MQTT channel
  with the press-gesture hint, topic listening window, Settings network list, firmware update panel, notification
  categories; phone shots of Modules, Sources, Settings and Service. Captions say what each image shows.
- Two unused phone screenshots removed.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–248).

## [1.33.2] - 2026-11-27

### Summary

Pins espPlatform v0.53.2, which only rewords comments and changelog lines. Same behaviour as 1.33.1.

### Changed

- espPlatform v0.53.2: product names removed from its comments and changelog; no code change.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–248).

## [1.33.1] - 2026-11-27

### Summary

Documentation only: the user manual is rewritten for ordinary users and revised after six reviews. The manual covers
1.33.x, including the button press messages of 1.33.0. No firmware change; nothing built, nothing tried on hardware.

### Documentation

- User manual `docs/instrukcja.md` rewritten in two parts: part I for a home owner (what openClu is and is not, the
  honest recommendation of the original system, the supported boards with places for their photos, what to send when a
  board is missing from the list, power and mains safety, a plain list of features and limits, a comparison with the
  vClu project, first start step by step, first button, thermometer, MQTT and SmartPanel examples, update, backup,
  factory reset, going back to the original CLU, what the overview messages mean, FAQ); part II keeps the detailed
  reference, now with the MQTT and Modbus channel fields. Terms are explained at first use. Section numbers changed;
  README and the other documents point to the new ones.
- Five diagrams in `docs/img/diagrams/`: where openClu sits in the installation, port and source, 1-Wire wiring per
  board, button to a digital input, timing of the MQTT button messages. The overview screenshot with a private-looking
  address and an old version is removed.
- Backlog Z-986: firmware texts shown without Polish letters.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–248).

## [1.33.0] - 2026-11-27

### Summary

Press gestures for binary inputs fed from MQTT. Checked by native tests only; no firmware built, not tried on
hardware.

### Added

- An MQTT input bound to a DIN or a SmartPanel button takes the messages `click`, `short`, `long` and
  `hold:<seconds>` (1 to 600). openClu presses the input and releases it after 0.2 s, 1.2 s, 2.6 s or the given
  seconds with its own clock, so the module gets OnClick, OnShortPress, OnLongPress or OnHold whatever the network
  delay. `0` and `1` work as before.
- A gesture that arrives while another runs waits (at most two); more are refused and counted. A `0` or `1` stops a
  running gesture. A paused channel, a lost broker connection, a changed channel file or a Lua reload releases a
  pressed input at once.
- A binary input left at 1 by its channel being changed or removed in the channel file is released too.
- The MQTT channel editor shows the accepted messages for such an input.

### Documentation

- API description of the gestures and their overlap rules; hardware test section 251.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–248).

## [1.32.7] - 2026-11-27

### Summary

Release candidate of the first public release: the public copy passes its strict checks. espPlatform 0.53.1.
Checked by native and page tests and built for every target as public images; not tried on hardware.

### Changed

- The local settings template for builds shows a documentation address as the upload address of the board
  instead of a private one.

### Documentation

- Public release instructions: the public copy runs with the test fixture paths that may keep neutral private
  addresses.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–248).

## [1.32.6] - 2026-11-27

### Summary

Release candidate of the first public release. Two page texts no longer mention the CA certificate upload that
1.29.0 removed from the page. Checked by native and page tests and built for every target as public images;
not tried on hardware.

### Fixed

- „Ustawienia”: the hint under the title says only the admin password is saved separately, at its field; it no
  longer names a CA certificate.
- „MQTT”: with an `mqtts://` address in CA mode and no CA certificate, the error now says to save an `mqtt://`
  address in „Ustawienia” › „MQTT” instead of asking to upload the certificate there.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–248).

## [1.32.5] - 2026-11-27

### Summary

Documentation only, for the public release: no firmware change. README, user manual, hardware and target docs checked
against the code of 1.32.4; all web page screenshots replaced.

### Documentation

- User manual: settings groups as sub-tabs, CLU serial number choice, MQTT without TLS choice, new chapter for the
  „Powiadomienia” page, gate alarm and flash set (`upload.sh`, `flash_args`) in the install chapters, example
  addresses from the documentation range 192.0.2.0/24.
- README and `docs/targets.md`: gate alarm images in the board table, nine build targets, flash set files.
- New screenshots taken from the web page of two boards (light, dark and phone views; settings CLU and MQTT groups,
  notifier page added), private values masked.
- Internal backlog and test numbers removed from the user-facing docs; gate alarm status corrected to implemented.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–248).

## [1.32.4] - 2026-11-27

### Summary

The public image passes the release scan: no backlog numbers in log texts, the page names the vendor only as a
compatibility statement, and no page class matches the build machine's name. espPlatform 0.53.0. Checked by native
tests, the script self-tests and a public build of kc868-a2v3-n16r8 scanned in public mode; not tried on hardware.

### Changed

- Log lines of the RTC write check, the fixed module migration and the hostname migration no longer carry internal
  backlog numbers.
- „Dziennik”: the toolbar uses the renamed shared class of espPlatform 0.53.0; the look is unchanged.

### Fixed

- The firmware of 1.32.3 did not build: the route count used by the shared web server code was not found by the
  build. It is now named as a dependency of every firmware env.

### Documentation

- Public release instructions: the public image scan runs with `--allow-word grenton`, as the public copy does.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–248).

## [1.32.3] - 2026-11-27

### Summary

Fixes from the review before the public release. Checked by native and page tests only; not built and not tried on
hardware.

### Fixed

- MQTT and 1-Wire after 24.8 days of uptime: switching MQTT on, changing the broker, or changing a 1-Wire bus no
  longer leaves the client or the bus stopped until the uptime counter wraps (up to another 24.8 days).
- MQTT prefix or client id change: „offline” now goes to the old status topic, where „online” was retained, instead
  of the new one; the old topic no longer shows „online” for good.
- MQTT prefix change: input and output channels without their own topic move to the new prefix at once; before,
  they kept the old topics until the next change of a module output.
- GATE ALARM: a failed save of the zone and scene table (also after a restore from a backup) is tried again every
  10 s until it succeeds; before, the table stayed unsaved until the next change and a restart lost it. The fault
  „Tabela bramki nie zapisuje sie” also clears when the table returns to the saved content.
- Web server start: the expected route count matches the routes the image registers (GATE ALARM image without
  1-Wire, images with the fault notifier), so the start no longer logs a false route count error.
- Restoring a GATE ALARM settings backup: when the zone and scene table cannot be written but the plugin files
  changed the board function modes, openClu now restarts as it does after a full success; before, the old modes
  stayed in use until some other restart.
- GATE ALARM gateway: alarm commands queued before a broker disconnection are never sent after the reconnection,
  also when the outbox was busy at the moment of the disconnection.
- GATE ALARM image with the fault notifier: a burst of alarm commands no longer makes the notifier miss the
  broker's confirmation of its message and send it twice.
- Fault notifier: a fault that appears while the notifier reads the list no longer gets a start time about 49.7 days
  in the past, and a fault list that could not be read (busy) is no longer taken as „no faults”.
- GATE ALARM objects: while the broker connection has a problem, LastError 2 is set once; a command error (1, 5
  or 6) that follows stays visible to the script and its OnError is no longer covered by a repeated 2.
- Settings page opened by an address such as `#settings/mqtt`: the tab „MQTT” (also „Zasilanie”, „CLU”, „Bramka
  alarmowa”, „Moduł TF-Bus”, „Portal”) now opens once the page knows the board; before, „Sieć” stayed open.
- Overview page: a fault explanation that cannot be built (a status without the section it reads) no longer stops
  the page refresh; the fault shows with its title, source and age.
- Fault notifier (espPlatform 0.52.0): the page keeps its sub-tab „Kategorie” in the address; „Zapisz” with an
  invalid field on the other sub-tab opens that sub-tab and shows the message instead of doing nothing; a test
  notification the page gave up on is never sent later; a save that could not be applied at once says it takes
  effect after a restart.

### Documentation

- API description of the GATE ALARM status field `map_save_failed`: retry and clearing.
- Architecture: library core_route_count.
- API description of the settings restore: restart also after a failed table restore.
- GATE ALARM description 5.3: when LastError 2 is set.
- API description of the GATE ALARM status field `map_damaged`: set until the next restart.
- Backlog Z-985: the remote acceptance suite still logs in with HTTP Basic.
- API description of the notifier settings save and test notification (espPlatform 0.52.0).

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–248).

## [1.32.2] - 2026-11-27

### Summary

Public images send only the generic notifier message; the zteBridge format and its setting stay in private builds
(Z-983). espPlatform 0.51.0. Checked by native and page tests and built for kc868-a2v3-n16r8 as a public and a
private image; not tried on hardware.

### Changed

- „Powiadomienia”: a public image (built without the private-build flag) has no „Format wiadomości MQTT” select,
  always publishes on `<prefix>/notify`, and holds no zteBridge topic or text. A format stored by a private image is
  ignored once with a log line. Private images keep the select and the zteBridge format as before.
- „Powiadomienia”: the help of „Format wiadomości MQTT” no longer names the formats; the options of the select
  name them.

### Fixed

- „Powiadomienia”: with the zteBridge format chosen and no recipient, messages now wait with the warning
  „Powiadomienia nieskonfigurowane: brak odbiorcy …” instead of going out without a recipient and ending in a configuration fault.

### Documentation

- API description: `notifyMqttFormat` and `mqttFormats` only in private builds; backlog Z-983 closed.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–248).

## [1.32.1] - 2026-11-26

### Summary

The CPU clock „auto” can scale again while 1-Wire thermometers are configured (Z-233); the lock list leaves the
page. Checked by native and page tests and built for kc868-a2v3-n16r8 only; not tried on hardware.

### Fixed

- CPU clock „auto” is no longer held at 240 MHz by the 1-Wire bus: its signal channels now stay switched on only
  while the bus talks to the thermometers (search, conversion start, reading), not for the whole time the bus is
  configured.

### Removed

- „Stan”, card „Procesor”: the part „Blokady taktowania aktywne teraz” added in 1.32.0 is gone; the lock table
  stays in the status reply under `cpu.clock.locks`.

### Documentation

- Hardware test section 250, backlog Z-233 cause and fix.
- Hardware test section 249 and the API description of `cpu.clock.locks`: the locks are read by the status reply
  only.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–248).

## [1.32.0] - 2026-11-26

### Summary

The power-management lock table from espPlatform 0.50.0, to find what keeps the CPU clock „auto” at 240 MHz while
the CLU runs (Z-233). Checked by native and page tests and built for kc868-a2v3-n16r8 only; not tried in a browser
or on hardware.

### Added

- „Stan”, card „Procesor”: under „Taktowanie od startu” the part „Blokady taktowania aktywne teraz” lists the
  power-management locks held now with name, type and share of the time since start; it is absent when none is
  held.
- The status reply has the lock table under `cpu.clock.locks`.

### Documentation

- API description of `cpu.clock.locks`, hardware test section 249, backlog Z-233 next step.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–248).

## [1.31.0] - 2026-11-26

### Summary

Page only: the module list heading names the virtual CLU, the browser tab gets the green icon. Checked by page tests
only; nothing tried in a browser or on hardware. The image is built for kc868-a2v3-n16r8 only. The CPU clock „auto”
that stays at 240 MHz while the CLU runs is not fixed: its cause is narrowed down in the backlog (Z-233) and needs
the lock table from the shared platform code first.

### Changed

- „Moduły”: the heading „Moduły na magistrali” is now „Moduły na magistrali wirtualnego CLU”; the user manual uses
  the same name.

### Fixed

- The browser tab showed the old amber icon; it now shows the green icon that the page header has had since
  1.28.1.

### Removed

- The old amber icon file of the page.

### Documentation

- Backlog Z-233: what holds the CPU at 240 MHz under „auto” with the CLU running, from the device readings and the
  image, and the next step.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–248).

## [1.30.0] - 2026-11-26

### Summary

Settings page: groups as sub-tabs and a new CLU serial number choice (one new field in the settings answer). Checked by
native and page tests only; not tried in a browser or on hardware. The image is built for kc868-a2v3-n16r8 only.

### Changed

- „Ustawienia”: the groups (Sieć, Zasilanie, Procesor, CLU, MQTT, Bramka alarmowa, Moduł TF-Bus, Portal, Dostęp) are
  sub-tabs; only one group is shown at a time. The address is `#settings/<group>`, e.g. `#settings/mqtt`. A tab of a
  group the board does not have is not shown. The dot on a tab marks unsaved changes of its group; one „Zapisz zmiany”
  still saves all groups. A refused field in another tab opens that tab and gets the focus.
- The CLU serial number is one field with a choice „Z adresu MAC” | „Własny” instead of the 1.29.0 switch. „Z adresu
  MAC” shows the number as text, „Własny” gives an input that starts with the MAC number. The hint says the number
  must match the Object Manager project and that the controller must be searched again after a change.

- `GET /api/config` also returns `clu_sn_mac`, the number derived from the MAC, so „Z adresu MAC” shows it also when an
  own number is stored.

### Fixed

- A serial number typed with „Ustaw sam z MAC” on was dropped silently and 0 (from the MAC) was saved. The input is
  now only there in „Własny” mode and its number is what the save sends.

### Documentation

- Test steps 248 for the sub-tabs and the serial number choice; design record decision for the sub-tabs.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–248).

## [1.29.0] - 2026-11-26

### Summary

Web page clean-up after the operator's test on KC868-A2v3. Built only for kc868-a2v3-n16r8 and checked by native and
page tests; not tried in a browser or on hardware.

### Added

- „Ustaw sam z MAC” switch for the CLU serial number: on, the number comes from the MAC and the field is greyed;
  off, the typed number must be 1–2 147 483 647. The settings answer tells the page which one is stored.

### Changed

- The CLU settings section is called „Widoczność sterownika w Object Manager”, without a subtitle and without the
  link to the 1-Wire thermometer correction.
- „Sprzęt i zadania” lists every component at once, faults first, without the summary line and „Pokaż listę”.
- Module cards no longer show the supply voltage (a fixed value); Object Manager still reads the same value. A
  built-in module shows one line „Moduł wbudowany, bez możliwości modyfikacji.” and no add hint; „Edytuj nazwę i
  numer” of an added module sits on its header bar.
- The modules page hint asks to search the modules again in Object Manager after each change.
- Duration hints show one unit („1 min”, not „60 s · 1 min”).
- The Secret Key hint says „Dokładnie 8 znaków”.
- The page no longer offers MQTT over TLS: only `mqtt://` addresses, no certificate choice or CA upload. A stored
  `mqtts://` address is shown as `mqtt://` with a warning, and saving turns TLS off. The firmware keeps TLS support.

### Removed

- The lines „Usypianie wstrzymane: …”, „Stan portów odświeżany co 5 s…”, the „po restarcie” tag of „Łącze
  sieciowe” and the „Teraz: …” hint under the CPU clock.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–247).

## [1.28.1] - 2026-11-26

### Summary

New header icon. Built only for kc868-a2v3-n16r8 and checked by page tests; not tried in a browser or on hardware.

### Changed

- The icon in the top-left corner of the web page is now the green cluBridge icon (smaller on a phone). The old
  drawn screen icon, which lit amber while the panel was busy, is gone. The browser tab icon stays the same.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–246).

## [1.28.0] - 2026-11-26

### Summary

Notifier MQTT format from espPlatform 0.49.0. Built for all images and checked by native and page tests; not tried in
a browser or on hardware.

### Added

- „Format wiadomości MQTT” among the MQTT fields of „Powiadomienia”: „Ogólny (<prefix>/notify)” (default) or
  „zteBridge (<prefix>/sms/send)”.

### Fixed

- Fault notifications never reached a zteBridge SMS gateway: openClu sent only the generic `<prefix>/notify`
  message. Choosing the zteBridge format sends the SMS order `{to, text, ref}` on `<prefix>/sms/send` and waits for
  the answer on `<prefix>/sms/sent`.

### Documentation

- API of the format setting; hardware test section 246.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–246).

## [1.27.0] - 2026-11-26

### Summary

Notifier page fixes and a new layout from espPlatform 0.48.1. Built for all images and checked by native tests; not
tried in a browser or on hardware.

### Changed

- The page „Powiadomienia” has two sub-tabs, „Ustawienia” and „Kategorie powiadamiania”. The fault selection is on the
  second one, as three tables by default severity (critical, error, warning), each sorted on its own, by name by
  default. The severity filter is gone. One save covers both sub-tabs.

### Fixed

- Saving the notifier settings failed with 413 („zbyt duże zapytanie”, once a reset connection): the page sent every
  fault row. It now sends only changed rows, and the device accepts a body with every selectable code changed.
- A fault code that is off by default is shown off in the fault selection.

### Documentation

- API of the notifier catalogue and save; hardware test section 245.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243–245).

## [1.26.0] - 2026-11-26

### Summary

The page „Powiadomienia” has one recipient for every message and one allowed-hours window per severity (espPlatform
0.47.0, operator order 2026-11-26). Built for all images and checked by native tests; not tried in a browser or on
hardware.

### Changed

- One recipient for all severities and the test notification, set in the general card („Odbiorca”).
- One allowed-hours window per severity instead of four.
- An update from 1.24.0 or 1.25.0 keeps the first window of each severity and takes the first set recipient (critical,
  then error, then warning); the other notifier settings stay.

### Documentation

- API of the notifier settings and the test request; hardware test section 244 for the update.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcje 243 i 244).

## [1.25.0] - 2026-11-26

### Summary

The fault selection of the page „Powiadomienia” sorts by any column (espPlatform 0.46.0). Built for all images and
checked by page and native tests; not tried in a browser or on hardware.

### Added

- Fault selection sorted by notification text by default; a click on a column header sorts by that column, a second
  click reverses the order; unsaved choices and the severity filter stay.

### Fixed

- Allowed-hours fields on a 360 px phone were too narrow for `HH:MM-HH:MM` (Z-979).
- A focused control of the notifier tables could stop under the sticky page header or behind the save bar (Z-979,
  unconfirmed cause).

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcja 243).

## [1.24.0] - 2026-11-25

### Summary

The page „Powiadomienia” for the fault notifications on every image except the KC868-A8 (LITE). Built for the
DevKitC, KC868-A8 (LITE) and RS485-CAN TF-Bus images without warnings and checked by native and page tests and
screenshots of the preview; not tested on hardware and not tried against a real broker.

### Added

- Page „Powiadomienia” under „Więcej”: notification path state, general settings, severities with up to four allowed
  time windows, fault selection, queue, log and a test notification; an "i" button explains each setting.
- The overview shows notifier warnings as one warning with a link to the page; the menu entry shows their count.

### Documentation

- API description of the page facts in the notifier status and of the test reply; architecture: data flow of the
  notifier from the fault list to the broker, owner task per image, the page.
- The fault catalogue table lists whether a code is sent by default.
- Hardware list: notifier limits per image.
- Hardware test section 243: test notification on a PSRAM board and on the TF-Bus module, a real fault reaching the
  broker, counters kept over a restart, broker down, no notifier page on LITE.
- Backlog: Z-976 (the notifier), Z-977 and Z-978 (TF-Bus image), Z-979 (page layout in the shared styles).

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: test na sprzęcie, sekcja 243).

## [1.23.0] - 2026-11-25

### Summary

Fault notifications over MQTT (the shared notifier of the platform) on every image except the KC868-A8 (LITE): the
admin picks which faults are sent, openClu publishes them to the MQTT broker, with a daily limit and an optional
answer. The TF-Bus module image gets its own broker connection used only for these notifications. Checked by native
and page tests and built for the DevKitC, DevKitC gatealarm, RS485-CAN, RS485-CAN tfbus and KC868-A8 images; not run
on a board and not tried against a real broker.

### Added

- Notifications of faults over MQTT: settings (on/off, name, topic prefix, daily limit, message parts, severities,
  chosen fault codes, waiting for an answer), a test message, the notification state and the list of codes, on every
  image except the KC868-A8 (LITE), whose memory cannot hold them.
- The TF-Bus module image connects to an MQTT broker for the notifications only: the MQTT settings group shows the
  broker fields with the text "Broker MQTT; używany tylko do powiadomień", without channels, mirror or temperatures.
  The broker faults (wrong settings, no broker, broker dropping the connection) appear on the overview and can be
  notified.
- A health warning when notifications are on but cannot be sent.

### Changed

- The MQTT channel fields and the topic example of the settings page are shown only on images with MQTT channels.

### Documentation

- API: notification routes and status, the "mqtt" status section of the TF-Bus module image, the derived board
  feature "mqtt_channels"; architecture: the mqttio task; hardware table: MQTT (notifications) on the TF-Bus module
  image; regenerated fault catalogue table.

### Plan

Lista usterek z firmware jest kompletna, powiadomienia o usterkach wysyłane (w toku: strona „Powiadomienia”).
Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.22.0] - 2026-11-25

### Summary

Fault model, part 2: every fault on the overview, including the CLU emulation, plugin, MQTT, 1-Wire, RS485,
Modbus, TF-Bus module and gateway faults, comes from the firmware's own fault list. Checked by native and page tests
and built for the DevKitC gatealarm, RS485-CAN tfbus and KC868-A8 images; not run on a board.

### Added

- Three CLU faults that had no overview item: no memory for the values of the data sources, the port 24 service
  console closed, and the SmartPanel thermostat page without memory.
- The status reply gives the number of objects without an openClu plugin and of module objects missing from the
  module list (instead of reading them from the Lua state text).
- Plugin faults that only the log showed: the ESP32 plugin without memory, no memory for a copy of the saved board,
  ESP32 or Modbus configuration, a plugin task that did not start, MQTT or 1-Wire switched off for lack of memory.
- A TF-Bus module fault when the module runs but its state got no memory (the module card then shows no data).

### Changed

- The overview takes its CLU items from the firmware fault list, titled with the catalogue texts; the page no longer
  derives them from the status fields. Formatted storage, low PSRAM and an address setting error show once, in the
  device part of the list.
- Item levels follow the catalogue: "no project running" and "CLU in emergency mode" are now critical (red) items,
  as are the other critical faults.
- The overview takes its plugin, MQTT, 1-Wire, RS485 and Modbus items from the firmware fault list. "RS485: no
  reply" now means the bus had unanswered requests within the last 5 seconds, measured by the firmware instead of
  between two page refreshes; transmission errors younger than 10 minutes stay a warning, older ones information.
- The overview takes its TF-Bus module and gateway items (GATE MODBUS bus, register map and float objects, every
  alarm gateway item) from the firmware fault list; the page no longer has fault rules of its own, it only explains
  the faults the firmware lists.
- The Grenton tab of the screen and the OLED service screen count the CLU and GATE faults of the fault list, so
  their number equals the CLU items of the overview.

### Plan

Lista usterek z firmware jest kompletna; w toku powiadomienia o usterkach (wybór kodów i wysyłka). Najpierw moduły
TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.21.0] - 2026-11-25

### Summary

Fault model, part 1: the firmware evaluates its faults itself once per second. Native-tested only: not built, not
run on a board.

### Added

- The status reply lists the active faults (code, source, severity, since when) and the faults left out by the
  board limits; a new open route serves the fault catalogue of the image (code, text, severity, source kind,
  whether it can be chosen for notifications).
- The overview takes its device, storage, network, portal, screen and board fault items from that list, titled with
  the catalogue texts; new items: settings without memory, a setting change that needs a restart, the SmartPanel
  screen without memory, no admin password, the OLED display not answering or switched off without memory.

### Changed

- The readiness check (`/health/ready`) now comes from the firmware's own fault evaluation, done once per second
  instead of at each request. Its answer is unchanged: the same checks, reasons, order and status codes; "not
  ready" still only for a failed display or touch panel, "degraded" for every other failed check.
- Every fault openClu knows has a code, a short Polish text, a default severity and a source (one catalogue of 202
  codes); each image carries only the codes of its board features. A firmware update waiting for confirmation and a
  font upload in progress are no longer counted as faults.
- Clock: one fault when neither the board clock nor the network time is valid five minutes after start, and one
  when the board clock has no valid time while the network time works.
- Board limits gain two values: how many instances of one fault and how many in total are listed (8 and 64 on
  boards with PSRAM, 2 and 24 on KC868-A8).

### Fixed

- The firmware is built with the C++ language version the project requires (the SDK flags had lowered it).

### Documentation

- Architecture: section "Fault model (1.21.0)" with the catalogue table generated from the firmware catalogue.
- Backlog Z-975: plugin backup parts left out with only a log line.

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.20.1] - 2026-11-23

### Summary

Audit fixes; checked by native tests and builds only, not on a board.

### Changed

- Tuning values (lock waits, a reply poll step, the telnet keepalive idle time) moved to the configuration; no
  behaviour change.
- The health check decision moved to a tested library and its own source file; the screen preview compares its
  cache tag with the shared platform check; no change of the replies. Podgląd ekranu porównuje znacznik ETag
  sprawdzeniem z espPlatform: błędna lista w nagłówku If-None-Match już nie pasuje, nagłówek do 127 znaków.
- Page clean-up: styles with the same rules joined, the memory alerts print sizes through one helper, screen timing
  comments name the firmware settings; no visible change.
- Web API reply helpers shared (file write errors, binding issues, analog fit, I2C scan, restore writers); the
  board routes live in their own source file; no change of the replies.
- Plugin code shared: one bounded list of binding irregularities, one configuration file reader, one file header
  and size check, one RS485 bus entry reader, one table of the PCF857x expander chips; no change of the files,
  replies or logs.
- The board pins reply now also gives the most expanders the board accepts (GET /api/board/pins zwraca nowe
  pole `buses.max.expanders`: limit ekspanderów płytki, z którego korzysta strona); the board page and the 1-Wire
  correction form take their limits from the firmware instead of own copies.
- CLU facts kept in one place and checked by tests: the default serial number, the CLU firmware version texts, the
  module feature tables against the Object Manager interface files, the TF-Bus code tables, the Modbus TCP socket
  pool choices; no change seen by Object Manager or the CLU side.
- Internal duplicates in SmartPanel, OLED, static engine and telnet code removed; no change of behaviour.
- Settings keys and limits kept in one place: one named constant per settings key and per default, the page
  limits named after their firmware values; no change of stored settings or of the texts of the page.
- The shared platform part moves to espPlatform 0.39.0: its common helpers (text checks, millisecond compares,
  settings storage handle, file replace, checksum, reply security headers, uptime and a few small modules) replace
  the product's own copies; no change of replies, files or CLU behaviour.
- Page icons are outline icons (espPlatform 0.38.0) instead of solid ones.

### Fixed

- File writes of the CLU store, the volume owner marker, volume labels and shell copies now check that the file
  was fully written before it replaces the old one (Z-920).
- The board page offered up to eight I2C expanders also on KC868-A8, whose firmware accepts one; it now offers
  only what the board accepts.

### Documentation

- The CLU object tests share one helper to open a test VM with a script and one to check a Lua answer.
- A check script compares the limits of the settings page (form attributes and checks) with the firmware
  constants, with its own self-test.
- Internal library folders and names now follow one naming rule (area prefix, folder name equal to the library
  name); the OLED service view belongs to the diagnostics area.
- Developer scripts moved into the standard folders: the web page checks to `scripts/test/web/`, the preview routes
  and the 1-Wire calibration upload to `scripts/dev/`; the script tests sit in `test/scripts/` with one runner each.
- New self-tests for the glyph, platform and stack budget checks, the two web page checks (without a browser), the
  pin table, module table and font generators and the asset image builder; one command runs every script self-test.
- The module table generator rewrites a header only when its text changes; the pin table and font generators and the
  stack budget report a wrong option with exit code 2; the asset image numbers are checked against the firmware and
  the board of the asset partition comes from the board files; the TF-Bus capture tools share one record reader.
- The architecture document is brought up to date (library and script trees, functional areas, layer exceptions,
  public headers and calls between modules); code comments use the product name openClu for the device.
- Script self-tests all pass again (25): expectations follow the shared startupPortal switch, the eight copied rule
  files and the CSRF check of the page preview; the two browser checks of the page start again on the current
  screenshot tool and stop with a clear message without a browser; the screen preview check passes, the check of
  board-dependent views (web_fixed_check.py) still
  follows the old page in 38 of its 225 checks (Z-599).
- The shared coding rules are a git submodule (`docs/coding-rules`, rule set 1.34.0) instead of a copied set; the
  copy script and its self-test are removed.

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.20.0] - 2026-11-22

### Podsumowanie

Obraz bramki alarmowej GATE ALARM sprawdzony tylko testami natywnymi i kompilacją; nic nie było uruchomione na
płytce, z brokerem, centralą beWave ani z Object Managerem.

### Dodane

- Osobny obraz bramki alarmowej GATE ALARM dla płytek ESP32-S3-DevKitC-1, Waveshare ESP32-S3-RS485-CAN
  i Kincony KC868-A2v3: Object Manager widzi CLU_GATE_ALARM, działają skrypty Lua, funkcje użytkownika
  i GATE Timer, są obiekty Satel (na razie bez połączenia z centralą) i obiekty Jablotron jako nieobsługiwane
  atrapy. Obraz nie ma modułów TF-Bus, SmartPanelu, RS485, Modbus, 1-Wire ani ekspanderów; nie ma też
  ustawienia tożsamości w Object Managerze, bo jest stała. Sprawdzone tylko kompilacją i testami, bez płytki.
- Obraz GATE ALARM łączy się z brokerem według ustawień MQTT (bez kanałów, luster i temperatur, bez TLS) i odbiera
  wiadomości centrali beWave do pamięci ostatnich stanów, gotowych dla obiektów Satel w następnym kroku. Nowa karta
  ustawień „Bramka alarmowa”: prefiksy tematów centrali, zgody na uzbrajanie, rozbrajanie i sterowanie wyjściami,
  sceny jako wyjścia oraz kod; zmiany działają bez restartu. Sprawdzone tylko kompilacją i testami, bez brokera
  i centrali.
- Obiekty Satel obrazu GATE ALARM śledzą centralę beWave: strefy to profile uzbrojenia, wejścia i wyjścia to
  urządzenia centrali, sceny opcjonalnie jako wyjścia 201–256. Polecenia z Lua przechodzą przez zgody z ustawień
  i sprawdzenie kodu na miejscu, z kolejką i limitem dwóch poleceń na cel na sekundę. Tabela numerów jest zapisana
  w pamięci flash i w kopii ustawień (przywracana razem z nią); uszkodzony plik jest odkładany na bok, a odkrywanie
  zaczyna się od pustej tabeli. Sprawdzone tylko kompilacją i testami na nagranych wiadomościach centrali, bez
  brokera, centrali i Object Managera.
- Strona „Alarm” w obrazie GATE ALARM: połączenie z centralą (nazwa, firmware, MAC, ostatnia wiadomość i stan
  pełny, liczniki), strefy, sceny, wejścia i wyjścia z numerami Nr do przepisania w Object Managerze, filtr,
  problemy, nieobsługiwane obiekty Jablotron i włączone zgody; „Zapomnij” brakujący wpis i „Potwierdź tę centralę”
  po zalogowaniu. Przegląd pokazuje każdą nieprawidłowość bramki (brak MQTT, prefiksów lub brokera, milcząca albo
  inna centrala, uszkodzona tabela, nieznane wartości, odrzucone, porzucone i niepotwierdzone polecenia, za długie
  wiadomości, pełna tabela, obiekty Jablotron). Nowe trasy API: odczyt tabeli bez logowania, „zapomnij” i
  potwierdzenie centrali z logowaniem, sekcja stanu bramki w stanie urządzenia. Strony „Moduły” i „Źródła” oraz
  magistrale, których obraz nie ma, są w nim ukryte. Sprawdzone tylko testami i kompilacją.

### Zmienione

- Kod klas obiektów jest podzielony tak, aby dało się zbudować osobny obraz GATE ALARM; bez zmian w działaniu.
- Połączenie z brokerem MQTT jest wydzielone z wtyczki kanałów MQTT, aby korzystał z niego też obraz GATE ALARM;
  bez zmian w działaniu pozostałych obrazów.

### Dokumentacja

- Opis API bramki alarmowej z kodami LastError, rozdział bramki alarmowej w instrukcji, osobna tabela zgodności
  obrazu GATE ALARM i kroki testu sprzętowego 240 dla operatora.
- Więcej testów obiektu CLU bramki (data i godzina, strefa czasowa, poziom logów telnet, granice zakresów,
  ponowna rejestracja); kod obrazu bez zmian.

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.19.2] - 2026-11-21

### Podsumowanie

Wspólna część espPlatform 0.37.2: płytki bez Wi-Fi nie zawierają już sterownika Wi-Fi. Sprawdzone próbnymi
kompilacjami obu środowisk KC868 i testami; obraz nie był uruchamiany na sprzęcie.

### Poprawione

- KC868-A8 (tylko Ethernet, 4 MB) znów mieści się w swojej partycji; z 1.19.1 obraz był za duży o około 193 KB.
  Płytki bez Wi-Fi nie zawierają już sterownika Wi-Fi: KC868-A8 1 754 750 B (było 2 159 018 B), KC868-A2v3
  2 441 833 B (było 2 834 157 B).

### Dokumentacja

- Projekt nowej tożsamości: openClu jako bramka alarmowa GATE ALARM (obiekty Satel), zasilana z trybu MQTT
  centrali beWave, z automatycznym wykrywaniem urządzeń i tabelą numerów na stronie (`docs/gate-alarm/`), z
  decyzjami operatora; implementacja w toku.

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.19.1] - 2026-11-21

### Podsumowanie

Wspólna część espPlatform 0.37.1: płytki KC868 znów się budują; kod tabeli 1-Wire podzielony bez widocznej
zmiany. Sprawdzone tylko testami i zrzutami strony na makiecie API; obraz nie
był budowany ani uruchamiany na sprzęcie.

### Zmienione

- Kod rysujący wiersze tabeli termometrów 1-Wire podzielony na mniejsze części; tabela wygląda i działa tak samo.

### Poprawione

- Płytki KC868 (tylko Ethernet) znów się budują; z espPlatform 0.37.0 kompilacja się nie udawała.

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.19.0] - 2026-11-21

### Podsumowanie

Strona przejmuje wygląd espPlatform 0.37.0. Sprawdzone tylko testami; obraz nie był budowany ani uruchamiany na
sprzęcie.

### Dodane

- Szósty motyw strony „Kryształ” w arkuszu motywów; zapamiętany wybór obowiązuje już przy pierwszym wyświetleniu.

### Zmienione

- Wspólna część strony espPlatform 0.37.0: okrągłe przełączniki, ramki motywu „Tusz” i przyciski okien
  „Potwierdź” albo „Zamknij” zamiast „OK”.

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.18.0] - 2026-11-21

### Podsumowanie

Przegląd tekstów i wyglądu strony pod kątem treści i ozdobników, które nic nie mówią o stanie urządzenia. Sprawdzone
tylko testami strony i zrzutami ekranu z danymi testowymi; obraz nie był budowany ani uruchamiany na sprzęcie.

### Dodane

- Przegląd: gdy wszystko w obszarze działa, karta CLU, „Stan źródeł” i „Sprzęt i zadania” pokazują jedną linię, np.
  „Wszystkie 15 źródeł działa”, a pełna lista jest pod „Pokaż listę”. Ostrzeżenia i usterki są zawsze widoczne bez
  rozwijania i stoją na początku; elementy wyłączone są liczone osobno (decyzja operatora 2026-11-21).

### Zmienione

- Jedno słownictwo na stronie: odwołania do stron mają postać „na stronie „Płytka”” albo „Ustawienia” › „CLU”,
  dziennik to „dziennik”, korekta termometrów to „Korekta wskazań termometrów 1-Wire”, a stan emulacji w karcie CLU
  to „Emulacja działa / nie wystartowała”.
- Krótsze podpowiedzi ustawień bez powtórzeń i sprzeczności (Procesor, Secret Key, certyfikat i prefiks MQTT, adres
  portalu); szczegóły taktowania procesora są pod przyciskiem „i”.
- Usunięte zdania, które tylko wyliczały zawartość: wstępy stron „Płytka”, „Serwis” i „Ekran” oraz opisy grup Sieć,
  Zasilanie i Tryb ekranu (decyzja operatora 2026-11-21); krótsze wstępy stron „Ustawienia” i „Pamięć”.
- Pola haseł Wi-Fi i MQTT oraz tokenu portalu: „Bez zmian…” zostaje tylko w polu, bez powtórzenia w podpowiedzi
  (decyzja operatora 2026-11-21).
- Teksty dla instalatora zamiast nazw technicznych: w karcie CLU „Ostatnie nadanie adresu przez OM” zamiast
  „Ostatnie req_set_clu_ip”, w aktualizacji „Plik firmware (.bin) tego urządzenia” (decyzja operatora 2026-11-21).
- Płytka: tabliczka zaczyna się od nazwy płytki bez nadpisu „Płytka”, a skrót do niej nazywa się „Wariant” (decyzja
  operatora 2026-11-21).
- Siła sygnału Wi-Fi wszędzie jako „−50 dBm”; zakresy i liczniki usterek w poprawnych polskich formach („1 port
  wskazuje”, „3 kanały”, „5 czujników”), nagłówek kolumny kanałów „Podpięcie” zamiast „Podpięty?”.
- Opis wbudowanych wtyczek w liście typów: 1-Wire „magistrale włączasz na stronie „Płytka”” (strony „Wtyczki” już
  nie ma), MQTT „włączana w „Ustawienia” › „MQTT””.

### Poprawione

- Teksty wskazywały przycisk „Zapisz moduły”, którego strona nie ma; teraz „Zapisz”.
- Wiersz korekty termometrów 1-Wire w Ustawienia › CLU nie miał wyglądu etykiety.
- Błąd tła skórki odsyłał do ustawień; skórkę wybiera się na stronie „Ekran”.
- Linia trybu serwisowego zaczynała zdanie małą literą; dwa komunikaty nazywały urządzenie „panel”.

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.17.0] - 2026-11-21

### Podsumowanie

Wspólna platforma espPlatform 0.36.0: kreator sieci Wi-Fi w sieci konfiguracyjnej, wybór spokojnego kanału, nowy
wygląd strony z pięcioma motywami i otwarte ustawienie hasła, gdy zapisane hasło jest nieczytelne. Sprawdzone tylko
testami natywnymi, testami strony i kontrolami statycznymi; obrazy nie były budowane ani uruchamiane na sprzęcie.

### Dodane

- Kreator sieci Wi-Fi: strona otwarta przez sieć konfiguracyjną openClu pokazuje na Przeglądzie kartę „Połącz openClu
  z siecią Wi-Fi” z listą sieci. openClu próbuje połączyć się z wybraną siecią, zapisuje ją dopiero po udanej próbie
  i uruchamia się w niej ponownie; złe hasło, brak sieci, brak adresu i przekroczenie czasu są pokazane osobno,
  a poprzednie ustawienia zostają (decyzja operatora 2026-11-21, jak w espCluBridge). Kreator zapisuje tryb adresu
  `clu`: bez adresu z Object Managera to DHCP, a adres stały nadany wcześniej przez OM zostaje (A-129).
- Sieć konfiguracyjna startuje na najmniej zajętym z kanałów 1, 6 i 11, a skan przed jej startem zapamiętuje sieci
  w zasięgu (płytki z PSRAM), więc lista sieci nie wymaga nowego skanu, który zrywał połączenie telefonu.
- Dziennik: każdy klient sieci konfiguracyjnej (połączenie, adres, odejście, złe hasło, siła sygnału, zapytania
  strony) i co minutę statystyka klientów oraz radia, gdy ktoś jest podłączony.
- Wygląd strony: spokojny wygląd (płaskie karty bez poświaty i rozmycia, mniejsze zaokrąglenia) i przycisk motywu
  z pięcioma motywami: ciemny (domyślny), jasny, systemowy, Grafit i Tusz – podobnie jak w espCluBridge (decyzja
  operatora 2026-11-21).

### Zmienione

- Logowanie: nieczytelne zapisane hasło administratora nie blokuje już urządzenia – strona otwiera ustawienie hasła,
  a nowe hasło zastępuje uszkodzone (decyzja operatora 2026-11-21: nieczytelne hasło nie może blokować urządzenia).
  Chwilowy błąd odczytu też otwiera ustawienie hasła do restartu – ryzyko przyjęte przez operatora (Z-974).
- Strona: błąd bez opisu pokazuje „urządzenie zgłosiło błąd (HTTP n)”, a po wgraniu firmware strona pisze tylko, że
  czeka na restart, bez licznika sekund.
- Zestaw obrazów każdej wersji zawiera `upload.sh`, którym operator wgrywa go przez USB z dowolnego katalogu
  (`upload.sh --port <port>`).

### Dokumentacja

- `docs/public-release.md`: skan obrazów w trybie publicznym i eksport w trybie ścisłym.

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.16.1] - 2026-11-17

### Podsumowanie

Wspólna platforma espPlatform 0.23.1: mniej zbędnych wpisów w dzienniku. Sprawdzone testami natywnymi. Obrazy
zbudowane dla wszystkich płytek, nie uruchamiane na sprzęcie.

### Zmienione

- Dziennik: zamknięcie nieużywanego połączenia przeglądarki nie zapisuje już linii `http: overdue client fd N shut`.
  Zostaje tylko ostrzeżenie, gdy zamknięcie się nie uda.

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.16.0] - 2026-11-17

### Podsumowanie

Emulacja CLU startuje dopiero po połączeniu z siecią, a spóźnione odczyty pinów sprzed jej startu nie są już
ostrzeżeniem. Sprawdzone testami natywnymi. Obrazy zbudowane dla wszystkich płytek, nie uruchamiane na sprzęcie.

### Zmienione

- Emulacja CLU (projekt z OM, skrypty, porty) startuje, gdy Wi-Fi albo LAN ma adres, najpóźniej 30 s po starcie
  wtyczek. Bez sieci po tym czasie startuje mimo to, z ostrzeżeniem `no network after 30000 ms` w dzienniku.
  Wcześniej startowała zaraz po wtyczkach, zanim sieć była gotowa.
- Przerwy w odczycie pinów przed startem emulacji CLU (zwykle w trakcie łączenia z Wi-Fi) nie liczą się do
  „Pominięte próbki wejść pinów” i nie dają ostrzeżenia. Dziennik dostaje po starcie jedną linię informacyjną
  z ich liczbą i najdłuższym opóźnieniem. Przerwy w czasie pracy liczą się jak dotąd.

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.15.0] - 2026-11-17

### Podsumowanie

Termometr można podpiąć także do portu temperatury panelu SmartPanel. Sprawdzone testami natywnymi i testami
strony WWW. Obrazy zbudowane dla wszystkich płytek, nie uruchamiane na sprzęcie.

### Dodane

- Źródła, termometry: „Podepnij” pyta „Gdzie”, gdy jest wybór: moduł-hub (nowy obiekt czujnika, jak dotąd) albo
  port temperatury innego modułu, np. „TEMP” panelu `SMART_PANEL_FM_4`. Wiersz termometru na porcie pokazuje ten
  port w kolumnie „Obiekt w OM”, a „Odepnij” odłącza go bez pytania (obiekt panelu zostaje).
- Termometr z magistrali 1-Wire może zasilać port `temp` panelu SmartPanel (wcześniej tylko obiekt czujnika
  `ONE_WIRE`). Panel dostaje samą temperaturę, bez tożsamości czujnika; po zgubieniu czujnika zostaje ostatnia
  wartość. Ten sam termometr da się też wybrać w oknie „Podłącz” portu „TEMP” na stronie Moduły.

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.14.1] - 2026-11-16

### Podsumowanie

Termometry symulowane z MQTT są wyraźnie opisane na stronie. Sprawdzone testami natywnymi i testami strony WWW.
Obrazy zbudowane dla wszystkich płytek, nie uruchamiane na sprzęcie.

### Zmienione

- Źródła: część „Termometry 1-Wire” nazywa się „Termometry 1-Wire i symulowane z MQTT”. Termometr z kanału MQTT
  ma przy numerze ROM znacznik „MQTT: <kanał>” (temat w podpowiedzi), a bez wiadomości na temacie zamiast „—”
  pokazuje „brak wiadomości MQTT”. Przy wyłączonej magistrali linia pod nagłówkiem mówi, że termometry na liście
  przychodzą z kanałów MQTT; przy włączonej dodaje ich liczbę.
- Moduły: linia modułu-huba to „Termometry: n z 20” (liczy też termometry z MQTT).

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.14.0] - 2026-11-16

### Podsumowanie

Prostsze strony WWW i wspólna platforma v0.23.0. Sprawdzone testami natywnymi i testami strony WWW. Obrazy
zbudowane dla wszystkich płytek, nie uruchamiane na sprzęcie i nie oglądane w przeglądarce.

### Zmienione

- Moduły, moduł wbudowany płytki: podłączone porty są tabelą z kolumnami „Element CLU”, „Stan”, „Nazwa
  w projekcie”, odnośnikiem „Źródło” i „Pin płytki”.
- Płytka, pasek pinów: szersze komórki; opis taki jak „P7 PIN 4” nie jest już ucinany, dłuższy zajmuje dwie linie.
- Przegląd: nagłówek podaje tylko stan ogólny („openClu działa, ale wymaga uwagi.”, „openClu ma usterkę.”); samo
  ostrzeżenie jest opisane raz, na liście obok.
- Pamięć (wspólna platforma v0.23.0): RAM i PSRAM wymieniają 12 największych bloków, mniejsze są w jednym wierszu
  „Pozostałe zgłoszone (mniejsze)”; karty „Flash” i „Pamięć zajęta przy starcie” są przy otwarciu zwinięte.
- Ostrzeżenie „Zegar nie jest zsynchronizowany” wskazuje serwer NTP w projekcie Object Managera.

### Usunięte

- Ustawienia: grupa „Czas” (strefa czasowa i serwer NTP). Oba ustawia Object Manager przy wczytaniu projektu
  (cechy CLU `TimeZone` i `NTPServer`); API nadal je przyjmuje.
- Źródła, zaciski ESP32: „Ustawienia zacisków” z nazwą zacisków i przyciskiem „Wczytaj ponownie” (nazwa zostaje
  w API; niezapisane zmiany odrzuca „Anuluj” na pasku zapisu).
- Termometry: pole „Czujnik spoza magistrali”. Wiersz korekty ma każdy termometr znaleziony na magistrali.

### Dokumentacja

- Cała dokumentacja po polsku, poprawiona według audytu z kodem.
- README i instrukcja (rozdz. 5.1, 5.2, 5.8): gotowe obrazy każdej płytki do pobrania ze strony Releases na GitHubie
  i ich wgranie przez `esptool` albo w przeglądarce, bez kompilowania.

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.13.2] - 2026-11-16

### Podsumowanie

Wspólna platforma v0.22.1. Sprawdzone testami natywnymi i testami strony WWW. Obrazy zbudowane dla wszystkich
płytek, nie uruchamiane na sprzęcie.

### Usunięte

- Zakładka Pamięć: uwaga „Część bloków nie trafiła do rejestru (…) – są w „Pozostałe”.”. Te bloki nadal są
  liczone w „Pozostałe”.

### Plan

Najpierw moduły TF-Bus (przekaźniki, wejścia cyfrowe, rolety, ściemniacze i LED, panele dotykowe), potem braki
konsoli na porcie 24, klasy GATE, datagramy powyżej 1472 B i potwierdzenie działania na prawdziwych modułach
i płytkach.

## [1.13.1] - 2026-11-16

### Podsumowanie

Wspólna platforma v0.21.0 z pakietem SDK panel.6. Sprawdzone testami natywnymi i testami strony WWW. Obrazy
zbudowane dla wszystkich płytek, nie uruchamiane na sprzęcie.

### Poprawione

- Pakiet SDK nie śledzi już zużycia sterty na zadanie. To śledzenie mogło zawiesić urządzenie (watchdog przerwań
  przy starcie i w czasie pracy). openClu nigdy nie korzystał z tych danych.

## [1.13.0] - 2026-11-15

### Podsumowanie

Diagnostyka spóźnionych próbek pinów i licznik zapisów na flash. Sprawdzone testami natywnymi i testami strony
WWW. Obraz zbudowany dla `kc868-a2v3-n16r8`, nie uruchamiany na sprzęcie.

### Dodane

- Licznik zapisów na flash: ile razy i ile bajtów zapisała od startu każda część firmware (ustawienia, pliki CLU,
  klucze, pliki wtyczek, konsola, pamięć modułu TF-Bus). Jest w odpowiedzi `/api/status` i na stronie Przegląd
  w karcie pamięci („Zapisy na flash: N op., X kB od startu”, po jednym wierszu na źródło).
- Po każdym ostrzeżeniu o spóźnionej próbce pinów druga linia dziennika podaje zapis na flash, który skończył się
  w tej przerwie, oraz najbardziej obciążone zadanie rdzenia 0 w ostatnim oknie pomiaru.
- Zmiana produktu: wgranie openClu na wyświetlacz e-papierowy do garażu kasuje przy pierwszym starcie ustawienia
  i pliki tamtego produktu, tak jak wcześniej dla espCluBridge.

### Zmienione

- Kod wspólnej platformy 0.19.0. Dodatki do roamingu Wi-Fi są w openClu wyłączone.

### Dokumentacja

- Wspólna platforma v0.20.0 (tylko skrypty kompilacji, firmware bez zmian): po udanej kompilacji każda płytka
  zachowuje 3 najnowsze wersje obrazu, wersję bieżącą i wersje wymienione w `keep.txt`. Starsze są usuwane.

## [1.12.0] - 2026-11-15

### Podsumowanie

Płytka Waveshare 4,3" buduje tylko obraz pełny. Sprawdzone testami natywnymi, testami strony WWW i kontrolą
celów. Obraz zbudowany dla `waveshare-s3-lcd43-n16r8`, nie uruchamiany na sprzęcie.

### Usunięte

- Obraz modułu TF-Bus dla płytki Waveshare 4,3". Obraz modułu TF-Bus jest budowany tylko dla płytki RS485-CAN.

## [1.11.0] - 2026-11-15

### Podsumowanie

Ustawienie taktowania procesora na każdej płytce. Sprawdzone testami natywnymi i testami strony WWW. Obrazy
zbudowane dla `kc868-a2v3-n16r8` i `waveshare-s3-lcd43-n16r8`, nie uruchamiane na sprzęcie. Nie zmierzono
taktowania pod obciążeniem ani czasów CLU i TF-Bus przy 80 MHz.

### Dodane

- Ustawienia, grupa „Procesor”: taktowanie 80, 160, 240 MHz albo auto (80–240 MHz zależnie od obciążenia), na
  każdej płytce, stosowane od razu bez restartu. Podpowiedź pokazuje bieżące taktowanie. Domyślnie 240 MHz, więc
  aktualizacja niczego nie zmienia. Przy wygaszonym ekranie płytka z ekranem przechodzi w tryb auto jak
  dotychczas, a przy ustawieniu 80 zostaje na 80 MHz.

## [1.10.1] - 2026-11-15

### Podsumowanie

Sprawdzone testami natywnymi. Zbudowany jeden obraz (Waveshare 4,3" TF-Bus), nie uruchamiany na sprzęcie.

### Poprawione

- Obsługa klawiszy SmartPanelu TF-Bus czyta zmieniony klawisz raz. Kompilator nie ostrzega już o odczycie poza
  czterema klawiszami. Zachowanie się nie zmieniło, bo każde wywołanie już sprawdzało numer klawisza.
- Obrazy nie są już oznaczane jako zmodyfikowane z powodu pliku generowanego przez narzędzia kompilacji.

## [1.10.0] - 2026-11-15

### Podsumowanie

Karta „Procesor” pokazuje, jak długo procesor pracował z każdym taktowaniem od startu (płytki ESP32-S3).
Sprawdzone testami strony WWW i testami natywnymi. Zbudowane bez ostrzeżeń:

| Środowisko | Flash | RAM |
|---|---|---|
| `waveshare-s3-lcd43-n16r8` | 3 257 001 B | 57 760 B |
| `kc868-a2v3-n16r8` | 2 456 361 B | 46 536 B |
| `kc868a8-n4` | 1 762 690 B | 49 880 B |

Nie uruchamiane na sprzęcie.

### Dodane

- Karta „Procesor”: część „Taktowanie od startu” z udziałem i czasem pracy na każde taktowanie (MHz) od startu.
  Wspólna platforma v0.17.0. Nie jest pokazywana na klasycznym ESP32 (LITE).

### Zmienione

- Wspólna platforma v0.17.1.

### Dokumentacja

- Skrypty kompilacji i testów używają własnego PlatformIO (rdzeń i przypięty `pio` w katalogu użytkownika
  `pio-build/openclu`), niezależnego od instalacji PlatformIO w edytorze.

## [1.9.0] - 2026-11-15

### Podsumowanie

Pierwsze publiczne wydanie openClu ze źródłami (licencja PolyForm Noncommercial 1.0.0). openClu to firmware na
płytki ESP32-S3 (oraz, w odmianie LITE, na klasyczny ESP32), który wobec Object Managera i innych CLU zachowuje
się jak CLU instalacji zgodnej z Grentonem (model `CLU_ZWAVE_2`). Porty symulowanych modułów TF-Bus łączy się na
stronie WWW z pinami płytki, ADC, ekspanderami I2C, czujnikami 1-Wire, kanałami RS485/Modbus RTU i tematami MQTT.

- Sprawdzone na sprzęcie: Kincony KC868-A2v3 i Waveshare ESP32-S3-Touch-LCD-4.3. Tylko kompilowane i objęte
  testami automatycznymi: ESP32-S3-DevKitC-1, Waveshare ESP32-S3-RS485-CAN, Kincony KC868-A8 (LITE).
- Wydanie poprzedziło 470 prywatnych wersji testowych, od 0.1.0 (2026-10-04) do 0.16.0 (2026-11-15).
- Rozmiar kodu (linie śledzonych plików tekstowych): openClu 321 824, w tym firmware `src/` 73 328, biblioteki
  `lib/` 110 834 (bez kodu obcego i generowanych tabel), strona WWW 15 261, skrypty 7 186, testy 115 215. Wspólna
  platforma 73 358, w tym `src/` 16 883, `lib/` 17 146, strona WWW 3 560, skrypty 14 130, testy 21 639.
- Testy: 3421 przypadków testów natywnych (3418 zaliczonych, 3 pominięte), 125 testów strony WWW.
- Rozmiary obrazów (`firmware.bin`, w bajtach), zmierzone na kompilacji 0.16.0 z tym samym kodem:

  | Środowisko | Rozmiar |
  |---|---|
  | `esp32s3-devkit-n16r8` | 2 656 213 |
  | `kc868-a2v3-n16r8` | 2 417 121 |
  | `kc868a8-n4` | 1 736 094 |
  | `waveshare-s3-lcd43-n16r8` | 3 217 609 |
  | `waveshare-s3-lcd43-n16r8-tfbus` | 2 111 269 |
  | `waveshare-s3-rs485can-n16r8` | 2 662 429 |
  | `waveshare-s3-rs485can-n16r8-tfbus` | 1 566 345 |

### Dodane

- Emulacja CLU wobec Object Managera: wykrywanie, adres i klucze (fabryczny, prywatny z Secret Key, projektu),
  wysyłanie projektu przez TFTP, podgląd cech, wywołania między CLU, konsola serwisowa telnet (port 24), pliki na
  `a:` i `m:` (`m:` trzymany we flashu).
- Zgodność z CLU: 81 % z 267 elementów objętych projektem. Usługi sieciowe i protokół 96 %, konsola 71 %,
  obiekt CLU 99 %, środowisko Lua 98 %, obiekty wirtualne 83 %, moduły TF-Bus 13 %, pliki 94 %, zachowanie
  i limity 98 %.
- Lua 5.3 z bibliotekami CLU, wszystkie klasy obiektów wirtualnych CLU oraz silnik statyczny bez Lua dla LITE.
- Symulowane moduły TF-Bus: `IO_MODULE_DIN_8` (8 wejść, 8 wyjść), `ANALOG_DIN`, `DIGITAL_INPUT_MINI_FM`,
  `SMART_PANEL_FM_4` (jeden na urządzenie, płytki z ekranem), `ONEW_SENSOR` na hubie 1-Wire. Najwyżej 48 modułów
  i 160 czujników 1-Wire.
- Symulacja SmartPanelu na ekranie dotykowym 4,3": przyciski, strony termostatu i rysowania, diody, gesty, skórki.
- Źródła łączone z portami modułów: piny i ADC ESP32, ekspandery PCF857x, 1-Wire, RS485/Modbus RTU, MQTT (z TLS)
  z lustrem portów. Na płytkach ze stałymi zaciskami pierwszy moduł IO jest przypisany 1:1 do zacisków płytki.
- Korekta wskazań termometrów 1-Wire, osobno dla każdego czujnika: nachylenie i przesunięcie.
- Strona WWW po polsku: przegląd ze stanem modułów i Lua oraz wszystkimi nieprawidłowościami, moduły, źródła,
  ustawienia, płytka, ekran, pamięć, serwis. Hasło administratora, logowanie potrzebne tylko do zmian. Kopia
  ustawień.
- Aktualizacja OTA ze strony WWW z automatycznym powrotem do poprzedniej wersji, gdy nowy firmware nie potwierdzi
  poprawnej pracy. Watchdog. Zrzut pamięci.
- Ekran na płytce: ekrany serwisowe (start, diagnostyka, podstawowe ustawienia) na ekranie dotykowym i na OLED
  płytki KC868-A2v3.
- Płytki: Waveshare ESP32-S3-Touch-LCD-4.3, ESP32-S3-DevKitC-1 N16R8, Waveshare ESP32-S3-RS485-CAN, Kincony
  KC868-A2v3 (Ethernet W5500), Kincony KC868-A8 (LITE, Ethernet LAN8720). Na płytkach z Wi-Fi otwarty punkt
  dostępowy do konfiguracji przy pierwszym uruchomieniu.
- Klasy firmware: `full` (CLU z Lua, wymaga PSRAM), `lite` (silnik statyczny, bez PSRAM), `tfbus`
  (ALFA, wstępna i nietestowana: openClu jako moduł TF-Bus `DIGITAL_INPUT_MINI_FM` albo `SMART_PANEL_FM_4` przy prawdziwym CLU).

### Dokumentacja

- Instrukcja użytkownika, opis sprzętu, cele kompilacji, API, architektura, tabela zgodności z CLU i rejestr
  odstępstw.
