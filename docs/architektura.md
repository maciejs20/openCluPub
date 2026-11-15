# Architektura firmware

The product was called Panel until 0.11.0 (renamed in 0.12.0, Z-934); the stable internal ids NVS namespace
`panel_boot`, product id `panel`, cookie `panelSession` and the SDK tag line `panel.<n>` keep the old name
(op. 2026-11-06, D4 = A).

## Struktura katalogów

```
.
├── CLAUDE.md                 zasady pisania kodu w projekcie (obowiązujące)
├── README.md                 start, budowanie, wgrywanie
├── HARDWARE.md               every supported target and what the firmware drives on it (capability listing)
├── CHANGELOG.md              historia zmian – PIERWSZY nagłówek = wersja firmware
├── platformio.ini            shared sections (chip_common, esp32s3_base), native env;
│                             board envs come from src/bsp/boards/*/board.ini (0.2.29, see "Build targets")
├── assets/fonts/             źródła czcionek (Montserrat, FontAwesome) + licencja
├── assets/skins/            skin CC0 source textures + 800x480.png (carbon, concrete, dark-wood, leather, titanium): scripts/gen/skin_textures.py, smartpanel_skins.py
├── assets/gen/               asset image sources (hi-res OLED font bitmaps, skin JPEGs; generated, committed, D-47)
├── docs/                     architektura, API, testy; targets.md (build targets), boards/<board>.md (board notes)
├── include/                  lv_conf.h, lv_port_mem_pool.h; gen/ = build-time generated headers (not in the repo)
├── lib/                      HARDWARE-FREE LOGIC grouped by functional area: lib/<area>/<library>/ (built and tested on PC)
│   ├── vendor/lua/           unmodified Lua 5.3.6 sources (lib_dir of platformio.ini)
│   ├── core/                 log_ring, settings_model, mem_registry (with heap_regions), psram_health, status_hold,
│   │                         board_base (facts every product shares: pin table, chip, PSRAM type, network interfaces,
│   │                         VariantBase, pin_of/console_of/net_offer over any spec, concepts PlatformFeatures, PlatformSpec),
│   │                         board_spec (board types, lookups, validate, boot checks, stack plan, display block,
│   │                         board status JSON), crash_escalation (crash-loop escalation decisions), crash_parts (its lists),
│   │                         core_heap_page (one page of the internal heap walk, Z-742), core_clock (clock bound, time source names,
│   │                         board RTC store and restore decisions, 0.5.15), core_rtc_time (shared RTC fields and BCD),
│   │                         core_rtc_pcf85063 and core_rtc_ds3231 (chip registers, one per RtcChip, 0.5.17),
│   │                         clu_watchdog_log (crash log format and write decision), time_zones (zone table),
│   │                         cpu_stats (CPU load from task run-time counters)
│   ├── power/                power_policy (Active/ScreenOff/DeepSleep state machine)
│   ├── net/                  net_bind (port 24 address binding), wifi_scan_list (one entry per SSID),
│   │                         net_uplink (uplink, AP mode, service mode and Ethernet retry decisions; 0.2.45),
│   │                         net_socket_budget (lwIP socket budget), net_text (IPv4 and MAC address texts,
│   │                         broker URL parser), net_wifi_ps (Wi-Fi power save mode and tracker),
│   │                         net_phy (PHY register state at a link change, Z-724), net_portal_reg (startupPortal
│   │                         registration contract and heartbeat schedule, 0.5.23)
│   ├── web/                  captive_host (Host/Origin checks), web_session (shared login, 0.11.0), stream_scan (OTA marker),
│   │                         web_load (httpd idle floor pacing, status reply cache, Z-726; reply peak, Z-743),
│   │                         web_json_stream (streamed JSON replies: chunk writer, section composer, element
│   │                         finder of stored JSON, Z-743)
│   ├── ui/                   grenton_screen, status_text, screen_capture, touch_replay, frame_stats, ui_lvgl_pool,
│   │                         ui_display_state (display state of the status)
│   ├── assets/               asset_image (assets partition: header, entry table, CRC32, D-47)
│   ├── clu/                  grenton_runtime (Lua host, class catalog), clu_objects (CLU object classes),
│   │                         clu_registry (class registration), object_table, grenton_task_loop, clu_emergency,
│   │                         openclu_start (start step of Grenton and plugins, Grenton after the plugins),
│   │                         clu_number (saturating CLU number conversions),
│   │                         clu_lua_stack_guard (Lua C-stack guard), gate_objects (CLU_GATE_MODBUS objects),
│   │                         clu_static_script (om.lua/main.lua parser of the static engine, boards without Lua)
│   │                         clu_engine_core (Lua-free core of both engines: event ring, object timer, text
│   │                         builder, message fit, client table, ReadableResult formatter, CLU status reads and
│   │                         timer, Storage space), clu_static_engine (executor of the static engine, boards
│   │                         without Lua), clu_xml_tables (OM XML index tables, every board)
│   ├── proto/                grenton_proto (frames, crypto, keys, descriptors), grenton_ip, tftp_server,
│   │                         telnet_log (port 23, NVT), telnet_shell (port 24 commands)
│   │                         modbus_rtu (Modbus RTU master: frames, codec, transaction, bus queue; 0.2.53),
│   │                         mfs_name (MFS long file name rule of the TFTP server and the port 24 shell)
│   ├── modules/              grenton_devices (devices.json), button_timing, din_module_filter, value_events,
│   │                         module_logic (Lua-free CLU behaviour of the module objects, FeatureHost),
│   │                         modules_objects (DIN8, value IO object classes: Lua adapters)
│   ├── smartpanel/           smartpanel_{button,page,panel,sensor,snap} (model), smartpanel_objects (CLU classes),
│   │                         smartpanel_oled (gen/ fonts), smartpanel_ui, smartpanel_background, smartpanel_skins
│   └── plugins/              plugins_model (board.json, esp32.json, bus files, resource allocation, PCF857x model,
│                             I2C owner, ADC value, output policy), mqtt_model (with the port mirror), mqtt_text,
│                             onewire_model (several buses), modbus_model (Modbus channels; 0.2.55)
├── scripts/                  project scripts by purpose:
│   ├── build/                PlatformIO hooks (secrets, glyphs, version, web embed, stack frames, bins) + assets image
│   ├── gen/                  code/data generators by area (ui_fonts, clu_tables, smartpanel_{oled_fonts,icons,skins})
│   ├── flash/                flash_mac.sh: says what to do with an empty platform/, else runs the shared script
│   ├── web/                  web page preview, screenshots, screen check
│   ├── dev/                  cloud session hook
│   └── git-hooks/            pre-commit, pre-push (core.hooksPath, set by platform/scripts/build/check_secrets.py)
├── tools/
│   ├── grenton-sim/          OM simulator and probe (Node.js)
│   └── fw-analysis/          firmware reverse-engineering pipelines (decompile_*.sh, *_fw_to_img.py, name porting);
│       └── ghidra/           Ghidra headless scripts (ghidra_*.java)
├── src/
│   ├── main.cpp              tylko setup()/loop() -> app
│   ├── app/                  kompozycja: kolejność startu, pętla, stałe (app_config.h)
│   ├── assets/               assets partition: mapping, check, font hand-over (smartpanel/), find() for the skins
│   ├── core/                 dziennik, nadzór/watchdog, ustawienia NVS, wersja, blokady
│   │   ├── supervisor/       supervisor parts: boot, watchdog, coredump, heap, OTA check, state
│   │   └── fs/               montowanie LittleFS pod /grenton (D-25): katalogi /a, /m, /plugins, /panel
│   ├── bsp/                  sprzęt płytki: piny, I2C, CH422G, GT911, LCD RGB, 1-Wire bus on RMT (onewire_bus);
│   │   ├── ch422g/ gt911/ display/ onewire_bus/  one driver per directory (0.2.30; a feature leaves its out)
│   │   └── boards/           board_select.h; waveshare_s3_lcd43/, esp32s3_devkit/ (board_spec.h +
│   │                         board.ini each); partitions/ (shared tables) – docs/targets.md
│   ├── power/                zarządca zasilania (wykonuje decyzje power_policy)
│   ├── net/                  uplink, SNTP; link/ (wifi_sta, wifi_ap; an Ethernet driver per chip); internal/
│   ├── web/                  serwer HTTP, API, OTA, zasoby WWW
│   ├── grenton/              emulacja CLU: UDP, TFTP, klucze, Lua, lista modułów (task.cpp, grenton.cpp, internal/)
│   │   ├── clu/              CLU log and time, forget, emergency/, files/ (file store, cloud cert, watchdog log)
│   │   ├── proto/            udp/ (frame handlers), tcp/ (TCP channel, 0.2.25), telnet/, crypto/, keys/, identity.cpp
│   │   ├── modules/          catalog.cpp (devices.json), names/ (element names)
│   │   ├── gate/             CLU_GATE_MODBUS identity (gate_identity), Modbus RTU and TCP of the GATE objects
│   │   │                     (gate_modbus, gate_modbus_tcp)
│   │   └── smartpanel/       SmartPanel snapshot build and thermostat page (grenton task)
│   ├── plugins/              wtyczki podpięć (esp32/: pins, backlight, ADC; mqtt/ with the mirror;
│   │                         onewire/; pcf857x/ with own I2C buses; rs485/; modbus/; host/ with the pin sample
│   │                         clock) and the tasks cluplug, cluio
│   ├── ui/                   LVGL: port, motyw, ekrany, czcionki (fonts/)
│   │   ├── service/          service screen (Start, Grenton, Diagnostyka, System), overlays (ui::service)
│   │   └── smartpanel/       SmartPanel screen, skin background (ui::smartpanel)
│   └── diag/                 autotest (WWW i ekran)
├── test/
│   ├── native/<area>/test_*/ logic tests of lib/ on PC (Unity), grouped like lib/<area>/
│   ├── board/test_*/         testy sprzętowe na płytce (Unity)
│   └── web/fixtures/         sample API answers for the web page preview (scripts/web/)
└── web/                      strona WWW (HTML/CSS/JS) – wbudowywana w firmware gzipem
```

Integracja z Grentonem jest w `src/grenton/` (zadanie `grenton`), logika bez sprzętu
w `lib/clu/`, `lib/proto/`, `lib/modules/` and `lib/smartpanel/`; wtyczki podpięć w `src/plugins/` (zadanie `cluplug`).

## Shared tree `platform/` (0.5.71, submodule since 0.9.0, Z-927)

Since 0.9.0 `platform/` is a git submodule of `maciejs20/espPlatform` (0.9.1: tag v0.9.1), clone, worktree and
change flow: `docs/git-workflow.md`. Object paths are unchanged. The device reports openClu commit only, which pins the
platform through the pointer. Products change the tree only through the tree (op. 2026-11-01). In the tree since v0.9.1: the
board platform and SDK package lines (`platform/platformio_common.ini`, read here as `${platform_common.*}`), the record of
`platform_commit` in a version set and its `target.json`, the refusal to overwrite a set of another commit
(`platform/scripts/build/bin_layout.py`, `copy_bins.py`). In the product, because they must run when the tree is missing:
- `scripts/build/check_platform.py`, first pre script of every env: stops on an empty `platform/` (`check_platform:` message,
  script exit 2, `pio run` itself returns 1), and in firmware envs on changes in the tree and, before the compile, on a
  version set of another commit. Logic: `scripts/build/platform_state.py`. `scripts/build/platform_absent.ini` gives
  `[platform_common]` values, so PlatformIO can read the project file and reach that script when
  `platform/platformio_common.ini` is missing; its platform line is no pin, a build never gets past the script.
- Product-supplied points of the tree: `src/web/ota_product.h` (OTA hooks, Polish refusal texts `web::kOtaTexts`), the
  section table and the sections of the web page for the shell of `platform/web/js/shell.js`
  (`platform/docs/contract.md` section 12; `web/style.css` holds only product components, no token).
- `scripts/flash/flash_mac.sh`: the entry that can run with an empty `platform/`.

Code meant for sharing with another product, moved unchanged: `platform/lib/{core,net,web}`, `platform/src/{core,net,web}`,
the TF-Bus analysis and receiver (0.9.19, `platform/lib/diag/diag_tfbus_analysis`, `platform/src/diag/tfbus_rx`,
contract section 20; not linked into any openClu image, only the line hold `tfbus_hold.h` is used by the tfbus image),
`platform/web/js/{util,log,ota,memory}.js`, `platform/partitions/16mb_ota*.csv`, `platform/sdk`, `platform/scripts/{build,test,flash,web}`,
`platform/test/scripts`, `platform/platformio_common.ini`. Older text in this repository may name such a file by its old
path (`src/core/log.cpp` is now `platform/src/core/log.cpp`). Stay in the product: `lib/core/{board_spec,crash_parts,settings_model}`,
`lib/net/net_connect_queue`, `src/core/{config_store,board_status}.*`, `src/net/{volatile_bind,connect_requests,product_*}.*`,
the other `src/web` files, `scripts/build/{project_config,features,build_assets,check_glyphs,stack_budget}.py`.
Include roots: `-I src`, then `-I platform/src`; `core` includes `app/platform_lists.h` and `app/app_config.h` of the
product. The firmware sources come in through `project_config.EXTRA_SRC_FILTER`, the web page from `project_config.WEB_DIRS`.
Python tests in `platform/` run as `python3 platform/scripts/build/test_x.py`, not with `-m unittest <path>`: that form
names the package `platform`.

`platform/` is its own PlatformIO project (stage P10): `platform/platformio.ini` with `native`, `native_cov` and the
ESP32-S3 env `fixture-s3-n16r8`. Tests of libraries of the tree live in `platform/test/native/{core,net,web}` and run with
`test.sh --platform`; `test/native` keeps the suites that use openClu's lists, board specs or settings, also
`test_crash_escalation`, `test_board_base`, `test_settings_contract`. `platform/fixture` is the smallest product: its
board, settings, lists, hooks and `scripts/build/project_config.py`, read with `PLATFORM_FIXTURE=1` or when the tree has no
product above it. `platform/docs/contract.md` states what a product supplies. `check_targets.py` runs
`platform/scripts/build/check_platform_clean.py` (includes, product names against a shrinking per-file baseline, the seven
board fields, addresses). Product data moved out of the shared scripts: the preview routes to `scripts/web/preview_routes.py`,
the `check_symbols` self-test files to `test/scripts/check_symbols`.

The library finder of PlatformIO follows headers only inside `src/` and `include/` and does not search `-I` paths, so
libraries reached only through a header of `platform/src` are named in `lib_deps` of `platform/platformio_common.ini`
(by the name in their `library.json`). A new include of a library in such a header adds it there.

## Functional areas

One area name is used for the library directory (`lib/<area>/`) and, in later layout steps, for the source,
test and script directories. Every library lives in `lib/<area>/<library>/` and has a `library.json`
(`srcDir`/`includeDir` = `src`). PlatformIO finds only direct children of a library storage, so
`platformio.ini` sets `lib_dir = lib/vendor` and lists every area in `lib_extra_dirs` of `[env]`; `verify.sh`
reports an area directory missing from that list. Library names stay unique across areas (no `#include` names an
area). New libraries are named `<area>_<function>`.

| Area | Responsibility | lib/ |
|---|---|---|
| core | log, supervisor, settings model + NVS, build info, FS, PSRAM/memory registry, board spec (`board_base`, `board_spec`) | `lib/core/` |
| power | power policy and manager | `lib/power/` |
| net | uplink (Wi-Fi, Ethernet), configuration AP, service mode, SNTP, IP, port-24 binding, scan list, startupPortal registration | `lib/net/` |
| web | HTTP server, API, OTA, login, captive host, page | `lib/web/` |
| ui | LVGL service screen, theme, fonts; screen capture, touch replay, frame statistics | `lib/ui/` |
| diag | self-test (the CPU load is espPlatform `core/cpu_load` since 0.9.9) | `lib/diag/` |
| assets | assets partition | `lib/assets/` |
| clu | Lua runtime, class catalog, CLU objects, object memory, task loop, emergency, watchdog log, time zones, static engine project parser, Lua-free engine core | `lib/clu/` |
| proto | UDP frames, crypto/keys, descriptors, IP set, TFTP, telnet 23/24, Modbus RTU | `lib/proto/` |
| modules | TF-Bus/1-Wire module emulation: module list, DIN8, value IO, button timing | `lib/modules/` |
| smartpanel | SMART_PANEL_FM_4: objects, model, snapshot, OLED renderer, skins, background | `lib/smartpanel/` |
| plugins | CLU connection plugins: board/esp32 config and buses, ESP32 (pins, ADC value), MQTT (channels, mirror), 1-Wire (several buses), PCF857x and own I2C, RS485, Modbus channels | `lib/plugins/` |
| tfbus | openClu as one TF-Bus module: `tfbus_link` (framers per module flavor, XOR, records, reply builders, SEEK slots, link rules), `tfbus_guard`, `tfbus_stats`, `tfbus_status`, `tfbus_smartpanel` (SMART_PANEL_FM_4 7.0.6 module model: status blocks, requests, pages, keys, LEDs, free draw, thermostat glue, sensors, NO CLU, DistributedLogic, flash copy, SmartPanelSnap fill); later IO_MODULE_DIN_8 and DIGITAL_INPUT_MINI_FM (docs/tfbus-spec.md 5.1) | `lib/tfbus/` |
| vendor | unmodified third-party code (Lua 5.3.6) | `lib/vendor/` |

Native test suites follow the same areas: `test/native/<area>/test_<topic>/` (shared `support/` and `fixtures/`
stay in `test/native/`).

## Warstwy i zależności

```
           app  (kolejność startu, pętla)
            │
   ┌────────┬────────┼─────────┬─────────┬────────┬──────────┐
   ui      web     net      power     diag    grenton   plugins      moduły funkcjonalne
   │        │       │         │         │        │          │
   └────────┴───────┴────┬────┴─────────┴────────┴──────────┘
                core  (log, supervisor, config_store)       usługi wspólne
                 │
                bsp   (board, i2c_bus, onewire_bus; ch422g, gt911, display only on a display board)   sprzęt
                 │
                lib/  (czysta logika, bez Arduino/IDF)
```

Zasady:
- zależności tylko w dół; `bsp` nie zna `ui`, `core` nie zna modułów funkcjonalnych,
- wyjątki są jawne i wąskie: `power` woła `ui::set_active()` i `net::shutdown()`
  (wykonuje decyzję o uśpieniu), `web` woła API modułów, którymi steruje,
- logika, którą da się oddzielić od sprzętu, idzie do `lib/` i ma testy natywne.

## CPU clock (0.9.3, Z-233)

The CPU clock changes only through `cpu_clock::set` of the shared tree (ESP-IDF power management); `check_targets.py`
refuses any other way. openClu's clocks (`power_manager`, `lib/power/power_policy`): screen on and script load = fixed
active clock (SDK start-up clock); screen off = `auto`, 80-240 MHz, no light sleep (op. 2026-11-01). Boards without a
display stay on the active state and never call the function. `auto` is not used at the active pixel clock: the RGB
driver holds only the no-light-sleep lock (`esp_lcd_panel_rgb.c:863`), so the clock would fall while bounce buffers
fill; unmeasured.

## Podział na rdzenie i zadania

| Zadanie | Rdzeń | Priorytet | Stos | Watchdog | Rola |
|---|---|---|---|---|---|
| `ui` | 1 | 4 | 9 KB SRAM | tak | LVGL, dotyk, ekrany (only with the display feature) |
| `loopTask` (Arduino) | 1 | 1 | 8 KB SRAM | tak (App) | zasilanie, nadzór; the SSD1306 service screen on a board with `oled_service` (KC868-A2v3, 0.5.28, Z-793): once a second for the first 5 minutes and 5 minutes after a press of the board key S2 (`Role::Button`, sampled every loop, 0.5.35), a frame only on change (about 25 ms of board I2C), then off; stage `oled` |
| `net` | 0 | 3 | 6 KB SRAM | tak | uplink links (Wi-Fi, Ethernet), AP, service mode, SNTP, startupPortal registration schedule (0.5.23; the exchange itself runs in `portal` since 0.5.26, Z-853, so the task never waits for the portal host); the TCP `connect()` calls posted by `grenton` (0.5.48, Z-878, woken by a task notification) |
| `portal` | 0 | 1 | 4 KB SRAM on every board (`board::kStacks.portal`; 0.5.26-0.5.46 6 KB PSRAM on the ESP32-S3 boards, moved for Z-878) | yes | startupPortal exchange (0.5.26, Z-853): created by the net task at the first due exchange and kept; waits for a job (at most 1 s between watchdog feeds), then resolves the host and runs the ping or the registration (stage `net_portal`, at most 5 s), see „startupPortal registration” below |
| `grenton` | 0 (1 without a display) | 2 | 24 KB PSRAM | tak | emulacja CLU: UDP, TFTP, Lua |
| `cluplug` | 0 | 6 (long work 1) | 6 KB PSRAM | tak | wtyczki podpięć (piny ESP32, podświetlenie, PCF857x expanders and own I2C buses), zapis plików wtyczek; pass every 10 ms on the tick grid, every input pin sampled on every pass (10 ms, rule below, 0.5.10); priority 6 above httpd since 0.5.10 (Z-770), file reads and writes, configuration from the page, I2C start/stop/scan and the task start at priority 1 (`plugins/host/long_work.h`) |
| `cluio` | 0 | 1 | 6 KB PSRAM | yes | Lane::Slow plugins: MQTT (events, inputs, outputs, client life cycle), 0.1.250; 1-Wire (one bus operation per loop on the RMT driver, stage `cluio_onewire`), 0.1.251; RS485 / Modbus RTU transport (at most one non-blocking UART call per bus per loop, stage `cluio_rs485`), 0.2.53; Modbus channels (results, values, at most one request per bus per loop, stage `cluio_modbus`), 0.2.55 |
| `mqtt_task` | any (SDK) | 1 | 6 KB SRAM | no | esp-mqtt client task, created by `esp_mqtt_client_start()` while MQTT runs; its handler only queues |
| `logcon` | 0 | 1 | 4 KB PSRAM | tak | log output to the board's console `board::kConsole` (`board_model::console_of()`): UART0 on boards whose spec has the console pins; the native USB-Serial-JTAG port on a board with the `usb_console` feature (KC868-A2v3 since 0.5.27, op. 2026-10-27, Z-792: no UART0 pins, no Wi-Fi; `core/log_usb.cpp`, built only there, non-blocking writes, lines without a connected host skipped and counted); no task and no console code on a board with neither (the web log, telnet 23 and `/api/logs` read the ring directly; op. 2026-10-23); starts its console itself, so the driver interrupt runs on core 0 (0.2.6, Z-200) |
| `httpd` | 0 | 5 | 8 KB SRAM (since 0.3.25) | per zapytanie | serwer WWW, API, OTA; with `ws_push` (0.9.7) also every frame of the WebSocket status push: the handshake, the client frames and the push work item (`http_ws` guard), see „WebSocket status push” below |
| `tfbus` | 1 | 12 | 4 KB SRAM (`board::kStacks.tfbus`, never PSRAM) | yes | tfbus image only (0.5.20, `docs/tfbus-spec.md` §5.2): installs the TF-Bus UART on core 1 (its interrupt follows), blocks on the UART event queue until the next link deadline (at most 100 ms), feeds the bytes through the owner rules (`tfbus_owner.h`) to the TF-Bus link and the type model (the SmartPanel model in PSRAM when the type is SmartPanel and the image has it, 0.5.21; else listen only), sends their frames through the transmit guard (A-119), hands a new SmartPanel flash copy to the app loop for NVS (stage `tfb_store` there, A-118), publishes a status snapshot every 250 ms into a double buffer (httpd never takes its state); stages `tfb_rx`, `tfb_tx`, `tfb_idle`. The only reader and writer of the TF-Bus UART and the only task that touches the model |
| Wi-Fi/lwIP (system) | 0 | 18–23 | – | – | stos sieciowy |
| IDLE0, IDLE1 | 0, 1 | 0 | – | tak | wykrywa zagłodzenie rdzenia |

**Pin sampling (operator 2026-10-19, Z-752; 10 ms and the tolerance 2026-10-20, Z-770):** every GPIO input pin (ESP32
channels with or without a module filter, PCF857x expander ports) is sampled every 10 ms on every board (`board_spec.h` limit `pin_sample_ms`, rule 19;
`cfg::kPinSampleMs`).  The `cluplug` pass does it itself (`lib/plugins/plugins_model` `pin_clock`); the `dinsamp` task
(0.2.22–0.5.4, priority 5, the 2 / 5 ms module grids) is gone.  The module Inertion filters run their windows on the
10 ms grid (`lib/modules/din_module_filter` `grid_window`, A-108).  A late pass takes the sample at once; up to 3
periods past the due sample (`cfg::kPinSampleLateTolerance`, at most 40 ms between two reads) is normal, a longer gap
is counted once (`/api/status` `plugins.sampler.missed`) and logged.

**Supervisor slots (0.5.20, spec Q2):** `supervisor::Task` has eight entries in every image (`Tfbus` after `CluIo`,
registered only in the tfbus image, so other images never list it); the
RTC crash record keeps ten task slots (`kMaxTasks` 10, layout version 10: the stored crash report of the old layout is
dropped once at the update).  New stages are appended after `FsUsage`, so the production stage numbers stay. Stage `services` (0.10.4, espPlatform 0.9.29) is marked by the app loop while it starts the plugins and
Grenton, so a hang there is reported as `services`, not as the stage before it. Stage `admin_migrate` (0.11.0, Z-915) covers the
start migration of a clear admin password to its hash (after the settings load, before the web server).

The table is the Waveshare layout. Per board (`app_config.h`, `board_model::stack_plan`): without a display there is
no `ui` task and `grenton` runs on core 1 (net 6, mqtt_task 6 KB on every board).  Every board has PSRAM (0.3.37).

Waveshare: interfejs ma najwyższy priorytet aplikacyjny na rdzeniu 1, a cały ruch sieciowy jest na
rdzeniu 0 – obciążenie sieci nie spowalnia reakcji na dotyk. LVGL musi działać na tym samym
rdzeniu co inicjalizacja ekranu RGB (przerwanie sterownika) – zalecenie Waveshare; na
rdzeniu 0 obraz skakał (0.1.11). Wszystkie wartości:
[src/app/app_config.h](../src/app/app_config.h).

Core 1 also runs the RGB bounce-buffer interrupt, which has well under a millisecond of slack per refill.
Periodic work that masks interrupts (kernel critical sections, long heap walks) does not belong on core 1:
since 0.2.5 the CPU-load sample (`uxTaskGetSystemState()`, a critical section over all task lists) runs every
2 s in the `esp_timer` task on core 0 (`core/cpu_load` of espPlatform since 0.9.9, before `diag/cpu_load`;
Z-200). Since 0.3.43 the boot memory report
(`core/mem_report`, largest block and region walk) runs there too, the boot stage waits for it (up to 200 ms).

## Komunikacja między zadaniami

- **Network link layer** (0.2.45): openClu has one uplink, the interface that carries it like the single
  interface of the CLU (the Wi-Fi station on Wi-Fi boards, Ethernet on boards with it). `src/net/link/` holds one
  driver per link (`link.h`: `init`, `start`, `stop`, `deinit`, `poll`, `netif`; `wifi_sta.cpp`, `wifi_ap.cpp`;
  an Ethernet chip driver with the `ethernet` feature: `eth_rmii.cpp` (RMII, 0.2.51–0.3.36 and the KC868-A8) or
  `eth_w5500.cpp` (W5500 on SPI, feature `eth_spi`, 0.5.17), both on the shared `eth_common.cpp`; its start is tried 3
  times, 5 s apart, before `phy_not_found`). The decisions are pure logic in `lib/net/net_uplink` (`Planner`): which link is the
  uplink (`net_uplink`, `auto` decided once at boot), when the configuration AP runs (`ap_mode`) and service mode at
  boot. The net task makes the uplink's netif the default route (`esp_netif_set_default_netif`; IDF's route priority
  would prefer the station over Ethernet). `net::Status` carries `uplink`, `uplink_up`, `service_mode` and `links[]`;
  the port 24 `ipconfig` binds and `req_set_clu_ip` act on the uplink netif. A board with Ethernet uses only
  Ethernet as uplink (`board_model::net_offer`: Wi-Fi uplink only on a board without Ethernet; `auto` is kept for a
  future board with both); its Wi-Fi is the service-mode AP. Service mode (`ap_mode` `service`, A-61): factory
  settings and no Ethernet IPv4 60 s after start → AP + web only; `loopTask` then never starts Grenton, the plugins
  and MQTT (`step_services_start` in `app.cpp`); saving the network settings restarts the panel. The configuration AP
  is always open (`ap_secret()` empty in `src/net/product_net.h`, op. 2026-11-02); with `fallback` it stays on until
  the admin password is set (`admin_set()`, `net_uplink::Input::admin_set`) and goes off `cfg::kApShutdownGraceMs`
  (120 s) after both the admin password is set and the uplink is up, not while a client uses it. Rule: Wi-Fi, Ethernet and esp_netif
  APIs only from the `net` task; the drivers' event callbacks only set atomics.
- **Wi-Fi reconnect** (0.9.8, espPlatform 0.9.8, contract section 17): `cfg::kWifiReconnectByScan` is on
  (op. 2026-11-02). Arduino's automatic reconnect is off; after a lost link, a failed attempt or an attempt without a
  connection after `cfg::kWifiConnectTimeoutMs` (20 s) the net task scans every channel for the configured SSID and
  joins the strongest access point with a fitting security by BSSID and channel (`platform/src/net/link/wifi_roam.cpp`,
  decisions in `platform/lib/net/net_wifi_roam`). The first scan follows a lost link at once, after failures the wait
  is `cfg::kWifiReconnectBackoffMs` (5 s) doubled up to `cfg::kWifiRetryPeriodMs` (60 s); no scan while a client uses
  the configuration AP or the settings page scan runs. Until 0.9.7 a drop reason outside Arduino's retry list (34
  `MISSING_ACKS`) waited for the next 60 s retry. Roaming (`cfg::kWifiRoamEnabled`) is off (op. 2026-11-02); the scan
  times stay 100 ms shortest dwell per channel and 30 ms back on the home channel (`cfg::kWifiScanActiveMinMs`,
  `cfg::kWifiScanHomeDwellMs`), as before. A scan takes about 1.6 s of the net task (13 channels, at most 120 ms each).

- **startupPortal registration** (0.5.23, rule "startup-portal.md" ESP32 devices; `src/net/startup_portal/`,
  `lib/net/net_portal_reg`; since 0.16.0 only in a private build with `PLATFORM_STARTUP_PORTAL`, platform contract
  section 21, Z-932: without it the settings group `portal_*` (`settings::FieldSet::portal`, from
  `build_switch::kStartupPortal` in `config_store::kFields`), the `/api/status` fields, the page parts
  (`[data-portal]`, shown only when `/api/status` has `portalState`), the screen row and the portal socket
  (`cfg::kPortalSockets` 0) are left out): the net task registers openClu at startupPortal (slug and name = host name, target
  `http://<own uplink address>:80`, health `/health/live` without login). The registry is the `portal_url` setting or
  the portal found by `GET /api/register/ping` at the address of a one-shot mDNS answer for `_startup-portal._tcp.local`
  (0.9.17: the platform hook `net::portal_discovery_host()` in `src/net/product_net.h` returns "", no host name is
  compiled in, Z-931; never the MQTT
  broker host, op. 2026-11-02). The schedule (first attempt 2 s after the uplink address, heartbeat 300 s ±10 %, backoff
  5 s·2^(n−1) up to 300 s, permanent 400/401/403/503, rediscovery after 3 failures, at once on a new own address) is
  `portal_reg::Scheduler`, tested natively. One step per snapshot pass (about 1 s), after the snapshot and outside the
  net lock; the result is published as `net::portal_status()` under the net lock. Settings: the listener flags
  `kChangedPortal` and `kChangedNetwork` (host name = slug); the net task refreshes its settings copy and restarts the
  schedule. **Tasks (0.5.26, Z-853):** the net task keeps the schedule, the uplink decision and the snapshot; a due
  attempt becomes one job (host, port, token and body copied into one work block) handed to the `portal` task through an
  SRAM atomic phase (Idle → Queued → Done → Idle), and the net task collects the result on its next snapshot pass. While
  the job of the current schedule runs, the schedule is not polled (`portal_reg::Handoff`), so it sees the same order as
  before (poll, action, result, poll) and keeps its semantics (first attempt 2 s after the uplink address, heartbeat,
  backoff, rediscovery, at once on a new address, none in AP or service mode); the result time is the end of the
  exchange. A settings change restarts the schedule at once; a job started before it is dropped when it ends, and a new
  one waits until the portal task is free. The portal task resolves a host name with the lwIP DNS client started in the
  tcpip thread and waited for at most 2 s (an IPv4 address at once; `getaddrinfo()` could block beyond the watchdog),
  then runs the ping (one deadline of 1.5 s for connect, send and read) or the registration (3 s), with
  `esp_http_client` (plain http, no keep-alive). Against a reachable portal this takes milliseconds; against a host that
  does not answer the full deadline, at most 5 s per attempt – after a failure the backoff spaces such attempts 5, 10,
  20 … 300 s apart. Only the portal task waits: the net task, Object Manager and port 24 binds, the deep sleep shutdown
  confirmation, MQTT, the web server, Grenton and the screen do not. The watchdog is fed before every blocking step
  (stage `net_portal`, limit 10 s). A discovery sends one mDNS query
  from an ephemeral UDP port and reads the answers for 1.5 s (`cfg::kPortalMdnsTimeoutMs`) before pinging the address
  they name: at most 3 s. The UDP socket is the portal's one and is closed before the ping. The connection borrows a
  free socket of the Modbus TCP reserve (`socket_budget::portal_socket_allowed`, service `portal` in `net.sockets`).
  Memory: about 300 B of static snapshot; per attempt one work block from `psram::make_array` (PSRAM first, internal RAM
  on a board without PSRAM): the job (about 250 B) plus body 512 B and answer 1536 B for a registration, answer 1536 B
  for a discovery (one mDNS message, then the ping answer), plus the client's two 512 B buffers, all freed after it; the
  portal task stack (`kStacks.portal`) from its first job on.

- **LVGL wyłącznie w zadaniu `ui`.** Inne moduły nie dotykają obiektów LVGL.
- **Migawki stanu**: moduł trzyma stan pod muteksem i udostępnia kopię (`net::status()`,
  `power_manager::status()`, `config_store::get()`). UI odczytuje je raz na sekundę.
- **Zdarzenia**: zmienne atomowe (`ui::ota_progress()`, `power_manager::note_activity()`)
  albo flagi przetwarzane we własnym rytmie zadania (`net::request_reconnect()`).
- **Ekrany Grenton**: zakładka „Grenton” czyta `grenton::status()` (blokada z limitem czasu;
  pusta kopia po przekroczeniu nie zastępuje pokazanej) i liczy nieprawidłowości jak pulpit WWW
  (`lib/ui/grenton_screen`). Secret Key bierze z kopii ustawień, nie z migawki modułu.
  Ekran ESP to serwisowe minimum (CLAUDE.md §8): zakładki Start, Grenton, Diagnostyka i System.
  Since 0.1.220 Diagnostyka has only the self-test, colour and touch tests, and System only the IP address
  mode and restart; screen-off and deep sleep are on the web page, and the screen has no tuning controls (pixel
  clock, Wi-Fi transmit power, screen cost measurement).
  Zakładka „Moduł” (przyciski DIN i wskaźniki DOUT `IO_MODULE_DIN_8`) została usunięta w 0.1.200;
  wejścia modułów zasilają tylko wtyczki (`grenton::post_port_input()` z zadania `cluplug`).
- **Value channels** (0.1.249, plan step 4.2): numeric ports of the module list (`ANALOG_DIN` ain/aout,
  the 1-Wire sensor port `temp`) carry a value kind, unit and range (`devices::value_info`). Lua
  objects of these ports live in the `value_io` plugin (grenton task; class 12 picks AnalogIN on
  ANALOG_DIN through `runtime::register_variant`); their field logic is `lib/modules/value_events`. An AnalogOUT
  change goes through the injected callback to `internal::update_output_level()` into the port-outputs
  snapshot (`Outputs::level`, under `port_outputs_mu`). Input reports enter through
  `value_io::apply_analog_input()` / `apply_one_wire_*()`.  Since 0.1.250 the MQTT plugin (task `cluio`)
  is a data source: `grenton::post_port_value()` (queue in PSRAM) → `step_drain_port_value` →
  `internal::take_value_report()` (sets `Outputs::reported` through `devices::set_value_reported`, chooses
  the sink with `devices::value_report`) → `apply_analog_input` / `apply_one_wire_reading` /
  `smartpanel::set_sensor_value` (the SmartPanel ports `temp`/`light`).  A timeout of the source posts
  "no data" (reported false).  Ports without data are listed in `/api/status`
  (`grenton::copy_value_port_issues`, httpd task, same mutex).  MQTT plugin: docs/clu-plugins.md 12.
  Since 0.1.251 the 1-Wire plugin (task `cluio`, docs/clu-plugins.md 13) is the bus source of the
  `ONEW_SENSOR` objects: the same queue carries its readings, the disconnect of a lost sensor
  (`PortValueEvent::lost` → `value_io::apply_one_wire_link(false)` after "no data") and the identity
  (`has_ident` → `apply_one_wire_ident()` before the value).  The RMT driver is
  `src/bsp/onewire_bus/onewire_bus.{h,cpp}` (open-drain TX with loop-back and RX on the same pin, no DMA, no interrupt disabled; why it does not
  disturb the RGB screen: docs/clu-plugins.md 13.2).
- **Grenton task loop** (`src/grenton/task.cpp` `task()`, 0.1.221): one pass calls named steps in
  this order – `step_feed_and_mark`, `step_apply_configs`, `step_poll_devices`,
  `step_handle_operator_requests`, `step_note_ip`, `step_send_discovery`, `step_send_refresh_modules`,
  `step_drain_sockets`, `step_telnet`, `step_drain_port_input`, `step_drain_port_value`, `step_advance_lua`,
  `step_send_client_reports`, `step_save_storage_snapshot`, `step_save_object_settings`,
  `step_tftp_tick_and_close`, `step_log_lua_heap_denied`, `step_publish_status`,
  `step_compute_delay_and_sleep`. Decisions without hardware (loop delay, operator request priority,
  discovery and refresh timing, settings save interval) are in `lib/clu/grenton_task_loop` with
  `test_grenton_task_loop`; the TFTP close rule stays `tftp::close_due()`.
- **Telnet port 23** (CLU log stream, grenton task only, 0.1.253): `step_telnet` calls
  `telnet_step()` (`src/grenton/proto/telnet/telnet_server.cpp`), which only moves bytes through non-blocking
  lwIP sockets. The listener is open only while telnet logging is on and no client is connected, like the CLU
  (0.3.2, A-62; `telnet_server.cpp`), so a second client is refused (`telnetlog::accept_decision`). The session (`telnetlog::Nvt`, `lib/proto/telnet_log/src/telnet_nvt.cpp`)
  sends the CLU option offers, encodes log entries like the CLU telnet device (CR LF, CR NUL, 0xFF and 8-bit
  bytes by the BINARY option), answers negotiation and echo, and reports lines of the output-only log shell;
  after a line with logging off the server sends the closing text and closes. The log queue
  (`telnetlog::Queue`, `telnet_log.cpp`) holds the level filters, the telnet logging flag (levels, forced
  on in emergency mode), the date and the overflow window. Output waits in `Workspace::telnet_out` (PSRAM).
  Facts: `docs/grenton.md` F-57–F-62, F-67, F-85–F-88. Port 24 (CLU service shell) is implemented by
  `src/grenton/script/shell/telnet_shell_server.cpp` with the commands of `lib/proto/telnet_shell` and their data
  source `shell_provider.cpp` (built only with Lua; the thin header stays
  `src/grenton/proto/telnet/telnet_shell_server.h`).
- **Ramki UDP Grentona** (port 1234, wyłącznie zadanie `grenton`): `handle_udp()`
  (`src/grenton/proto/udp/dispatch.cpp`) sprawdza, czy integracja działa, otwiera datagram kluczem
  projektu albo urządzenia, odrzuca ramkę zabronioną w bieżącej fazie klucza albo oznaczoną jako
  pomijana i przez tabelę „rodzaj ramki → obsługa” przekazuje ją jednej funkcji obsługi
  (`src/grenton/proto/udp/frame_handlers.h`): ramki sesji (`session_frames.cpp`), discovery, klucz
  i `refresh_modules` (`key_frames.cpp`), TFTP i reset (`tftp_frames.cpp`), `set_clu_ip`
  (`set_clu_ip.cpp`) i `req:` (`req.cpp`). Odpowiedzi odroczone (discovery, `refresh_modules`)
  wysyła pętla zadania (`deferred_replies.cpp`), odroczone `req:` – sloty `deferred_req`.
  Decyzje bez sprzętu (przyjęcie ramki, tabela, teksty odpowiedzi, kiedy openClu milczy, droga
  `req:`) są w `lib/proto/grenton_proto/src/udp_dispatch.h` z testem `test_udp_dispatch`.
- **TCP frame channel 2001 and QoS link** (0.2.25, grenton task only): `src/grenton/proto/tcp/` – the listener and
  its client slots (`listener.cpp`), the outgoing QoS link (`qos_link.cpp`) and the shared frame read and
  non-blocking send (`tcp_io.cpp`); a frame goes to `handle_frame()` like a datagram with the route `TcpIn` (slot) or
  `TcpOut`. Connection state is taken from PSRAM on accept/open and freed on close, frame buffers only while the
  frame is handled. The loop sleeps in `select()` on the UDP, TFTP and TCP sockets (Z-217). lwIP socket table:
  `docs/odstepstwa.md` I-21. Decisions in `lib/proto/grenton_proto/src/tcp_channel.h` (`test_tcp_channel`).
- **Obraz ekranu dla strony WWW** (`GET /api/screen`, opis formatu w `docs/api.md`): patrz
  rozdział niżej.
- **Zmiany ustawień**: `config_store` powiadamia słuchaczy bitami grup (`kChangedNetwork`,
  `kChangedPower`, ...); słuchacz tylko ustawia flagę, pracę wykonuje własne zadanie.
- **Wspólny sprzęt**: magistrala I2C płytki ma jeden muteks (`i2c_bus`), kolejność blokad
  `ch422g` → `i2c_bus` jest stała (CH422G only on Waveshare). Each own I2C bus of the PCF857x plugin (`own_i2c`,
  Arduino `Wire`/`Wire1`) has its own mutex with a timeout (docs/clu-plugins.md 14.1); RS485 buses have one lock
  (`cfg::kRs485LockWaitMs`, docs/clu-plugins.md 15).

## Obraz ekranu dla strony WWW

Strona pokazuje na „Przeglądzie” to, co ekran openClu pokazuje teraz, tylko na żądanie
użytkownika (przyciski „Pokaż ekran”/„Odśwież obraz” i „Zapisz PNG”; decyzja operatora
2026-10-10, bez samoczynnego odświeżania). Droga obrazu: `ui` (ramka) → `httpd` (pakowanie do
migawki, potem wysyłka) → przeglądarka (rozpakowanie, PNG).

- **Dlaczego migawka.** Surowa ramka ma 750 KB, a Wi-Fi openClu daje ok. 100 KB/s (pomiar
  0.1.129: obraz wysyłany wprost z przypiętej ramki nie mieścił się w 3 s przytrzymania
  i nigdy nie dochodził). Ramka jest więc przypięta tylko na czas szybkiego pakowania do
  migawki w PSRAM, a wolna wysyłka idzie już z migawki.
- **Frames (0.2.4, Z-200; DIRECT removed in 0.2.17, history).** LVGL rendered in DIRECT mode alternately into the two RGB driver frames
  (PSRAM): only the invalidated areas are redrawn; before the next frame LVGL 9.2 copies the previous
  frame's areas from the shown frame into the new draw buffer (minus what it redraws), so both frames stay
  complete. At the last area `flush_cb` switches openClu to the drawn frame at the frame boundary; from
  then on that frame is "shown" and the next one is built in the other. Nobody changes the shown frame
  until LVGL starts the frame after next in it (its sync copy included). `flush_cb` zapisuje wskaźnik pokazanej ramki
  i zwiększa licznik klatek (`ui::frame_seq()`, w `/api/status` jako `display.frame`).
- **Render (0.2.5, Z-200; the only path since 0.2.17, operator decision K7).** `setup_render_mode()` in `ui/ui.cpp`
  sets up PARTIAL: ONE panel frame and two PSRAM draw buffers of `cfg::kUiPartialBufLines` (24) lines. LVGL renders the invalidated
  areas chunk by chunk; `flush_partial_cb` copies each chunk into the shown frame at once (`display::draw()`,
  no vsync wait – tearing inside a changed area is possible for one frame) and releases the buffer at once.
  The shown frame is always the same; the last chunk of a refresh moves `ui::frame_seq()`. The screen image is
  read in slices and a render waits only while a slice is read (0.2.8), at most `cfg::kUiFrameHoldMaxMs` in a row;
  the frame statistics count a refresh as a frame, include the copies in the render time and leave `switch_late`
  at 0.
- **Przypięcie.** Handler `httpd` woła `ui::capture_begin()`: zmienna atomowa stanu w SRAM
  przechodzi `Idle → Requested` (compare-exchange; drugi transfer dostaje „zajęte”). Zadanie
  `ui` na początku każdego obiegu pętli, czyli między dwoma wywołaniami `lv_timer_handler()`,
  gdy żadna klatka nie jest w połowie rysowania, przypina pokazaną ramkę (`Pinned`)
  z jej numerem. Działa to też przy wygaszonym ekranie: pętla `ui` dalej odpytuje dotyk.
  Handler czeka na przypięcie najwyżej `cfg::kScreenPinWaitMs`.
- **Pakowanie.** Handler pakuje przypiętą ramkę bezstratnym kodem długości serii
  (`lib/ui/screen_capture`, `rle_encode()`; format w `docs/api.md`) do migawki w PSRAM, po
  `cfg::kScreenEncodeLines` wierszy, z pauzą `cfg::kScreenEncodePauseMs` po każdej porcji.
  Płaski ekran LVGL to długie serie jednego koloru: wiersz jednego koloru zajmuje 4 bajty,
  a cały ekran zwykle kilkadziesiąt KB. Since 0.1.247 (Z-160, operator decision 2026-10-12) every
  chunk is first downscaled to half size (2 × 2 mean per channel, `downscale_2x2()`) into a chunk
  room at the end of the snapshot, then packed; the image is 400 × 240 and the page scales it up.
  The worst case (noise) grows by 1 byte per 128 pixels; the snapshot holds that worst case of the
  preview plus the chunk room (`half_snapshot_bytes()`, 196 086 B, checked at compile time against
  `cfg::kScreenSnapshotMaxBytes`), is allocated in PSRAM on the first image and stays (`core/psram`). Używa jej tylko
  zadanie `httpd`, które obsługuje zapytania po kolei. Ramka jest czytana z PSRAM raz,
  a zapisywane jest tylko kilkadziesiąt KB kodu. Hipoteza: porcje z pauzami nie zabierają DMA
  ekranu przepustowości PSRAM, a całe pakowanie trwa poniżej 0,1 s (60 porcji; pomiar:
  wpis `screen: image N packed: ... in X ms`, `docs/testy.md` 11.2).
- **Rysowanie w czasie pakowania.** Przed rysowaniem `ui` sprawdza, do której ramki LVGL
  narysuje następną klatkę (`lv_display_get_buf_active()`). Do drugiej ramki rysuje normalnie.
  Tylko klatka, która trafiłaby do ramki przypiętej, czeka (etap nadzoru `ui_frame_hold`, bez
  obsługi dotyku) do końca pakowania, najwyżej `cfg::kUiFrameHoldMaxMs`. Po tym czasie `ui`
  odbiera ramkę (`Pinned → Revoked`) i rysuje. Wysyłka migawki niczego nie wstrzymuje.
- **Bez klatek z dwóch obrazów.** Kontrola po każdej porcji pakowania działa jak odczyt
  seqlocka: odczyt porcji, bariera, odczyt stanu. `ui` po odebraniu ramki stawia barierę przed
  pierwszym pikselem nowej klatki. Gdy stan po porcji nie jest już `Pinned`, porcja mogła się
  porwać: handler odpowiada `503` i nic nie wysyła. `ui::capture_end()` (także na każdej
  ścieżce błędu) przywraca `Idle` jeszcze przed wysyłką.
- **Paced capture and a pin per slice (0.2.8, Z-200).** The 0.2.7 board showed a short artefact exactly while the
  preview captured the frame: slices of 8 rows (12.8 KB) read at full speed competed with the LCD bounce-buffer
  refills (20 lines = 32 KB about every 1 ms) on the one PSRAM bus. Since 0.2.8 a slice is 2 rows (3.2 KB) and a
  block follows it (`cfg::kScreenEncodeLines`, `cfg::kScreenEncodePauseMs`; 240 slices; 1 ms = about 266 ms per
  capture up to 0.2.17, 6 ms = about 1.45 s since 0.2.18 because the capture still made the image jump). A
  whole-frame hold would freeze the screen for that time, so the pin
  covers one slice: `ui::capture_slice_begin()` sets a slice flag and gives up when the `ui` task announced a
  render; the `ui` task announces a render before it checks the flag (Dekker handshake of two seq_cst atomics in
  SRAM) and skips one loop while a slice is open (decisions `screen_capture::slice_start`, `pin_step`). An
  image may therefore combine two consecutive states, but no slice is torn; the frame number and ETag are those
  at the capture start.
- **Wysyłka.** Nagłówek i kod idą z migawki porcjami `cfg::kScreenSendChunkBytes`
  (`httpd_resp_send_chunk`, limit każdej porcji `cfg::kHttpSendTimeoutS`), z karmieniem
  watchdoga zapytania (`WdtRequestGuard`) po każdej porcji i limitem całości
  `cfg::kScreenSendMaxMs`. Przy 50 KB/s płaski ekran przychodzi w ok. 1 s (atrapa:
  `scripts/web/web_screen_check.py`).
- **Blokady.** Brak muteksów: tylko zmienne atomowe w SRAM (compare-exchange nie działa na
  PSRAM), LVGL wyłącznie w `ui`. Logika (nagłówek, kod długości serii, plan porcji, ETag,
  `If-None-Match`, stan ekranu, decyzja o wstrzymaniu klatki) jest w `lib/ui/screen_capture`
  z testami natywnymi.
- **Ekran a stan panelu.** `display.state`: `none` on a board without the display feature,
  `ok`, `failed`, gdy sterownik ekranu albo zadanie `ui` nie działa (też tryb awaryjny).

## Kolejność startu

1. `mem_registry::init()`, `applog::init()` – log ring in PSRAM (internal RAM when PSRAM has no block); the log tail
   of the previous run kept in RTC memory by a software restart is replayed as "previous boot:" lines
   (`lib/core/core_log_tail`, board `BufferLimits::log_tail_bytes`, Z-881), then
   `board_status::init()`
   (boot checks of flash, partitions and PSRAM against the variant, before the core dump and LittleFS are touched) (UART0 is started by the `logcon` task on core 0, 0.2.6); zadanie `logcon` startuje po nadzorze,
2. `supervisor::early_init()` – analiza poprzedniego resetu, licznik awarii, TWDT 60 s; zaraz potem zadanie `logcon`;
   0.3.16: the crash-loop escalation decision of this boot (see "Crash-loop escalation" below),
3. `config_store::init()` – ustawienia z NVS albo domyślne (0.3.16: the defaults without reading NVS after 2 crashes
   during start),
4. `power_manager::init()` – przyczyna wybudzenia (zwalnia GPIO4 z domeny RTC),
5. `bsp::init()` – I2C → CH422G → LCD → GT911 (w trybie awaryjnym bez LCD i dotyku),
   then `assets::init()` – maps and checks the `assets` partition, hands the hi-res fonts to the OLED renderer (D-47),
6. `ui::start()` – LVGL i zadanie `ui` (pominięte w trybie awaryjnym),
7. `core_fs::init()` – LittleFS: montowanie partycji `storage` pod `/grenton`, katalogi `/a`, `/m` i `/plugins` (D-25;
   katalog `/panel` po usuniętym układzie ekranu nie jest czytany); a failed mount formats only a blank or corrupt
   partition (no littlefs name in blocks 0 and 1, `lib/core/core_fs_recovery`, Z-870), any other error leaves it
   unmounted (`device.storage_fault`); existence and size of stored files come from `stat()` (`core_fs::probe`,
   `lib/core/core_fs_probe`, Z-881), never from an open; then `product_switch::check()` (espPlatform 0.9.13,
   op. 2026-11-02, `platform/docs/contract.md` section 19): after an OTA from espCluBridge it erases that product's
   NVS namespaces and `/cfg` (each logged at error level) and stores the product id `panel` in the NVS namespace
   `plat_id`; on an update within openClu it changes nothing (the settings read in step 4 live in a namespace the other
   product never uses); then `boot_marker::check()` reads the NVS marker (namespace `panel_boot`) and
   the file `/boot.mark` (`lib/core/core_boot_mark`, Z-870: an NVS erased under existing files), written again by
   `boot_marker::mark_started()` after `supervisor::setup_done()`,
8. `net::start()` – synchronicznie stos TCP/IP (`Network.begin()`), potem zadanie `net`;
   `web::start()` dopiero na gotowym stosie (gniazdo przed `tcpip_init()` = asercja lwIP),
   then `loop()` starts `plugins::start()` (zadania `cluplug` i `cluio`) and, once they finished their start (at most
   `cfg::kGrentonAfterPluginsMaxMs`), `grenton::start()` (0.3.33, Z-515: the plugins' fixed state before the Lua
   heap) once the net task has decided service mode (at once on boards without Ethernet; never in service mode,
   0.2.51), each unless the crash escalation left it out; the web server only the rescue routes or not at all, the
   network with factory settings or only the access point when the escalation says so (0.3.16),
9. `supervisor::setup_done()` – TWDT 10 s, początek oceny nowego firmware.

## Niezawodność

| Mechanizm | Działanie |
|---|---|
| Watchdog zadań (TWDT, 10 s, panic) | `app`, `ui`, `net`, `grenton`, `cluplug`, `cluio`, `logcon`, IDLE0/1; każde długie zapytanie HTTP jako osobny „użytkownik” |
| Watchdog przerwań | systemowy (300 ms) |
| Okruszki w RTC | etap i czas ostatniego karmienia każdego zadania → po resecie wiadomo, kto utknął i gdzie |
| Tryb awaryjny | 4 awarie z rzędu → bez LCD/UI; sieć, WWW i OTA działają (0.3.16: one case of the crash-loop escalation) |
| Crash-loop escalation (0.3.16, Z-542) | the crashed task is named and counted per part; 2 crashes of one part switch it off, Rescue after 8 crashes or 6 fault restarts in a row; see below |
| Rollback OTA | nowy obraz w stanie „do weryfikacji”; potwierdzenie po 60 s poprawnej pracy, inaczej powrót |
| Pamięć | RAM wewnętrzny poniżej progu przez 5 min → kontrolowany restart |
| Zrzut pamięci | coredump w flash po panic/watchdogu, pobieranie przez WWW |
| Reply send (0.9.2, Z-232) | every web reply goes through one bounded send (`platform/src/web/reply_send.cpp`): a client or link that takes nothing for `cfg::kHttpSendTimeoutS` cuts the reply and closes its session; the request watchdog is fed when a send begins and when bytes are taken, never during a wait |
| Sieć | utrata łącza (Wi-Fi albo Ethernet) nie restartuje openClu; ponawianie co 60 s; AP per `ap_mode`: `fallback` (Wi-Fi boards), `service` (Ethernet boards, A-61), `off` |

### Crash-loop escalation (0.3.16, Z-542)

Operator 2026-10-16: openClu must never reset in a loop.  Design: docs/stack-audit.md section 3; decision logic
`lib/core/crash_escalation` (native tests), applied by `src/core/supervisor/` and the start code.

Product lists (0.5.64, Z-927): the generic supervisor and socket code expands lists the product supplies, each list
whole, in `src/app/platform_lists.h` (tasks with priority, stages, restart reasons with escalation class, socket
services with planned maximum; enums in `core/supervisor_lists.h` and `core/sockets.h`), and `lib/core/crash_parts`
(subsystems, task table, what can be left out, the product's fault restarts) is included by name by
`crash_escalation`.  Not a base list plus a product list: numbers are kept in RTC memory and base and product values
alternate.  `test_platform_lists` holds the literal table of numbers and names.  `RtcDiag::crash_by` is padded
(`crash_escalation::padded_slots`), so a product with up to seven parts has the same layout.

Product data and hooks (0.5.66, Z-927): shared code reads product facts as data and calls product actions at link time,
never through a table set at run time, so a hook needed before `setup()` works and a missing one is a build error.
- Data in `src/app/app_config.h`: `cfg::kFsDirs`, `cfg::kBootMarkNvsNamespace`, `cfg::kBootMarkFsPath`,
  `cfg::kRtcDiagMagic` (differs per product: the restart reason in the RTC header is read before the image hash is
  checked).  `lib/core/crash_parts` also lists the routes of the minimal web mode.
- Link-time hooks: `src/web/hooks.h` declares `upload_progress`, `upload_finished`, `upload_inhibit_sleep`,
  `memory_extra_pool`, `memory_extra_objects`; `src/web/product_hooks.cpp` defines them for Panel.
  `web::register_all_routes` (`src/web/routes_product.cpp`) registers every route in the product's order, and
  `src/web/routes_product.h` holds `kRouteCount`; `src/web/routes.h` keeps the routes any product has.
  `api_openclu_system.cpp` holds `/api/power` and `/api/selftest`, `api_system.cpp` the rest.
- Login (0.11.0, Z-915): the shared session login of espPlatform (`platform/src/web/auth.{h,cpp}`, logic in
  `platform/lib/web/web_session`, contract section 4.1) defines `require_auth`, `require_everyday`,
  `require_session_read`, `has_session` and the five routes `/api/auth`, `/api/setup`, `/api/login`, `/api/logout`,
  `/api/password` (`register_auth()` in `register_all_routes`). openClu supplies only `src/web/auth_store.cpp`:
  `web::auth_backend()` (the PBKDF2 hash `admin_hash` in the settings record through `config_store`, read and write
  decisions in `lib/core/settings_model` `settings_admin.h`), an empty `web::auth_extra()` and
  `web::migrate_admin_password()`, which the start order calls after `config_store::init()` (stage `admin_migrate`) to
  hash a clear password of firmware up to 0.10.x. Backup restore of the password: `src/web/api_config.cpp` through
  `web::replace_password_hash()`.
- Inline product headers, under fixed names: `src/web/ota_product.h` (`ota_hook_chunk` per received chunk,
  `ota_hook_accept` once after the board check and before the image is finished; empty in openClu, no code),
  `src/net/product_net.h` (`kWifiModeUnused`, `ap_secret`, `kApSecretBytes`, `admin_set`, `portal_discovery_host`).
- Net extensions (0.5.68): `src/net/product_state.h` holds the product's fields of the net task state (`Ctx::product`,
  same fields in the same order, `s_ctx` the same size), the hooks `volatile_step`, `volatile_reapply`, `volatile_drop`,
  `volatile_active`, `om_bind_covers_saved`, `volatile_unbound`, `net_task_wait`, `product_status_fill` and the
  constants `kPhyPeriodicRead`, `kNetShutdown`; `src/net/product_status.h` the product's
  fields of `net::Status` (`Status::product`, included by `net.h`, so plain types only). openClu's implementation stays
  in `src/net/volatile_bind.cpp` and `src/net/connect_requests.cpp`; their public requests are in
  `src/net/volatile_bind.h` (callers `set_clu_ip.cpp`, `shell_provider.cpp`) and `src/net/connect_requests.h` (callers
  `qos_link.cpp`, `gate_modbus_tcp.cpp`). Another product supplies the two product headers with inline no-ops.
- Board features: shared code reads only the seven fields of `board_model::PlatformFeatures`. Other answers are product
  constants or inline hooks: the net constants above, `cfg::kTaskUiBuilt`, `cfg::kTaskTfbusBuilt`,
  `src/web/memory_product.h` (`memory_moved_rodata_bytes`, `memory_fill_partition`, `memory_extra_flash`: the assets
  partition in `GET /api/memory`).
- Settings contract: the product keeps the names `settings::Settings`, `settings_model.h` and `core/config_store.h`;
  `settings_contract::PlatformSettings` (`lib/core/settings_contract`) checks the fields below at compile time in
  `src/net/internal/state.h`, with `settings::parse_ipv4(const char *, uint32_t &)`. Text fields are `char` arrays,
  openClu's sizes in bytes with the end mark: `hostname` 33, `wifi_ssid` 33, `wifi_pass` 65, `net_uplink` 5, `ap_mode` 9,
  `ip_mode` 8, `ip_addr` `ip_mask` `ip_gw` `ip_dns1` `ip_dns2` 16 each, `ntp_server` 100, `portal_url` 97, `portal_token`
  65, `mqtt_url` 97; `time_zone` `uint32_t`, `portal_enabled` `bool`. Functions: `effective_ip(const Settings &)` with
  `dhcp addr mask gw`, `copy_network_fields(Settings &, const Settings &)`. Store: `config_store::get`, `get_into`,
  `factory_network_into`, `loaded_from_nvs`, `add_listener`, change bits `kChangedNetwork`, `kChangedIpOnly`,
  `kChangedTime`, `kChangedPortal`, `kChangedMqtt`, `kChangedAuth`.
- Board support used by shared code: `bsp/board.h`, and from `bsp/bsp.h` only `bsp::status().rtc_time_set` and
  `bsp::rtc_store_now()`.
- `supervisor::register_phase_handler()` registers the restart phase shutdown handler: `early_init()` calls it and
  reports a failure; a product may call it earlier from a static constructor.  It logs nothing and a repeat is not an
  error.

- Culprit: after a task watchdog reset the name the watchdog interrupt caught; after a panic the task of the core dump
  summary (`esp_core_dump_get_summary`, `exc_task`).  The last word of the dump image (its CRC32) is kept in the RTC
  header: the same checksum at the next crash = a stale dump, task unknown.  Task → part: `grenton` → Grenton;
  `cluplug`, `cluio`, `mqtt_task` → plugins; `ui` → UI; `httpd` and the `http_*` request users → web; `net`,
  `tiT`, `sys_evt`, `wifi`, `arduino_events` → net; `loopTask` before `setup_done()` → boot; anything else → unknown.
- RTC header (CRC protected, `kVersion` 8): `crash_streak`, `crash_by[part]`, `sw_restart_streak` (planned restarts
  `heap_low` and `lua_panic`, counted against unknown and Grenton), `level`, `in_setup`, `last_dump_crc`.  Cleared by
  new firmware (ELF SHA), the reset button, power on and `cfg::kCrashStreakResetAfterMs` (10 min) of stable run; the
  dump checksum is kept until power on.
- Decision (thresholds `cfg::kCrashPartThreshold` 2, `kCrashWebOffThreshold` 4, `kSafeModeCrashThreshold` 4,
  `kCrashRescueThreshold` 8, `kSwRestartRescueThreshold` 6): Grenton / plugins / UI off at 2 crashes of their own; UI
  off at any 4 crashes in a row; web `minimal` at 2, `off` with the access point only at 4; net `factory_ap` at 2;
  settings from the defaults at 2 boot crashes; Rescue at 8 crashes or 6 fault restarts in a row (Grenton, plugins
  and UI off, web `minimal`, net `factory_ap`, and `restart_now` / `restart_later` refuse every reason but `user`,
  `ota` and `ota_rollback`: logged once per reason and counted on the dashboard).
- Applied by `app::setup()` / `step_services_start()` (`supervisor::disabled()`), `config_store::init()`
  (`settings_defaults()`), `net` (`net_mode()`: factory network fields and the access point request, or the
  access-point-only actions of `net_uplink::ap_only`) and the route registration of `web` (`web_mode()`,
  `crash_escalation::web_route_allowed`).  Visible in `/api/status` `device.safe_mode`, on the dashboard and on the
  service screen line „Tryb awaryjny”.
- Lua (Z-543): the coroutine of a job and the event arguments are prepared under `lua_pcall`; without Lua memory the
  event is refused and counted (`grenton.events_no_memory`).  `lua_atpanic` logs the text and restarts with
  `lua_panic`, so a repeating panic switches Grenton off.
- Not covered: a crash before `supervisor::early_init()` (memory registry, log, board check in `setup()`, static
  constructors).

## Pamięć

The figures below are the Waveshare board (8 MB PSRAM, RGB screen). Without a display there are no frame, draw or
bounce buffers.  Every board has PSRAM (project requirement, operator 2026-10-17, 0.3.37): the Lua heap is in PSRAM
only; per-object blocks that fall back to internal RAM stop at the board reserve `script_reserve_internal`
(`board_model::internal_grant`, Z-515), so the network keeps its memory; every start step's internal RAM is measured
(`core/mem_steps`, `/api/memory` `boot_steps`).

- **PSRAM (8 MB, 80 MHz)**: one LCD frame (750 KB) and two LVGL draw buffers of 24 lines (2 × 38 400 B) of the
  PARTIAL render path (the only one since 0.2.17; the DIRECT variant with two frames was removed), obiekty LVGL (own PSRAM pool `cfg::kLvglPool*` since 0.2.14), bufor
  dziennika (1000 entries, about 216 KB since 0.1.265, D-48), duże bufory (domyślny `malloc` > 4 KB; since 0.2.7
  > 1 KB, see below). `core/psram` trzyma bufory robocze i dokumenty JSON w PSRAM.
- **SRAM wewnętrzny**: bufory odbijające LCD (2 × 32 KB, DMA), bufor OTA, porcja coredump,
  stack of the tasks `ui`, `net`, `loopTask`, `mqtt_task` and (since 0.3.25) `httpd`, Wi-Fi, atomics shared
  between tasks.

### Memory placement since 0.2.7 (operator decision 2026-10-14: radical SRAM reduction)

Board 0.2.6: internal free about 44.9 KB, minimum 38 KB, largest block 31.7 KB (hipoteza: the separate SRAM2
region; the main heap had about 13 KB free in small blocks), and Wi-Fi refused UDP sends with ENOMEM (Z-203).

| Change | Where | Expected internal RAM gain |
|---|---|---|
| A. Stacks of `grenton` (24 KB), `httpd` (8 KB; back to internal RAM in 0.3.25, see below), `cluio` (6 KB), `cluplug` (6 KB), `logcon` (4 KB) in PSRAM (0.2.22–0.5.4 also `dinsamp`, 3 KB) | `cfg::TaskSpec::psram_stack`, `core/task_start` (`xTaskCreatePinnedToCoreWithCaps`), `httpd_config_t::task_caps` | 49 152 B of heap (stack and TCB) |
| B. Plain `malloc`/`new` above 1 KB from PSRAM first | `heap_caps_malloc_extmem_enable(cfg::kMallocExtmemThreshold)`, first call of `setup()` | blocks of 1–4 KB of the SDK and libraries; measured on the board only (boot stage lines) |
| C. UART0 TX ring 4096 → 1024 B | `core/log.cpp` | 3 072 B of heap |
| D. Task-state table of the CPU load (1 280 B) and class table of the Lua catalogue (1 392 B) in PSRAM, allocated once | `core/cpu_load` (espPlatform since 0.9.9), `class_catalog` (host allocator) | 2 672 B of `.bss` (build RAM line 67 308 → 64 660 B) |

No flash mapping on a PSRAM stack (0.3.25, operator 2026-10-16): while ESP-IDF maps flash (`esp_partition_mmap`,
the otadata read of `esp_ota_get_state_partition`, image verification of OTA and the partition list, core dump
reads) the cache and PSRAM are off, and a task whose stack is in PSRAM hits the assert
`esp_task_stack_is_sane_cache_disabled()` (0.3.24: self-test from the web page crashed `httpd`).  Flash reads and
writes through the flash driver (LittleFS, NVS, `esp_partition_read`) do not map and work on PSRAM stacks.  So the
`httpd` stack is internal on every board (`StackPlan::httpd_psram` false, `cfg::kHttpdStackInPsram`), and the
mapping calls stay in code that runs on internal stacks: `setup()`/app loop, `ui`, `httpd`.
`platform/scripts/build/check_targets.py` fails when a mapping function is called outside its allow-list of such files or
when a board sets `httpd_psram`.

No active TCP open on a PSRAM stack (0.5.47, Z-878): with `CONFIG_LWIP_TCPIP_CORE_LOCKING` a socket `connect()` (also
inside `esp_http_client_open` and esp-tls) runs `tcp_connect` in the calling task, and the ESP-IDF sequence number
hook `lwip_hook_tcp_isn` (`components/lwip/port/hooks/tcp_isn_default.c:176-179`) asserts
`!esp_ptr_external_ram(esp_cpu_get_sp())` when stacks may be in external RAM: the firmware aborts.  A passive open is
safe (the sequence number of an accepted connection is computed in `tcp_listen_input`, in the tcpip task).  So every
task that opens a TCP connection has an internal stack: `portal` (static_assert on `cfg::kTaskPortal`) and
`mqtt_task` (esp-mqtt).  Tasks with a PSRAM stack post their connects to the net task (0.5.48, Z-878, op. 2026-10-29
option C): the QoS link (`grenton/proto/tcp/qos_link.cpp`) and the Modbus TCP client
(`grenton/script/gate/gate_modbus_tcp.cpp`) create their non-blocking socket in the `grenton` task, post the connect
with `net::request_connect()` and follow it with `net::connect_progress()`, then the socket itself (writable +
`SO_ERROR`) as before.

**Net task connect requests (0.5.48, Z-878):** `src/net/connect_requests.cpp` (API `src/net/connect_requests.h`) with
the slots of
`lib/net/net_connect_queue` (`cfg::kNetConnectQueueMax` = 6: the QoS link, one per Modbus TCP client socket, one
held by a request released while its connect runs).  A slot is one atomic word (generation, state: Free → Filling →
Queued → Running → Started/Failed → Free; Queued → Free and Running → Abandoned on release), static in internal RAM.
`request_connect()` wakes the net task with a task notification; between its 250 ms passes the net task sleeps on
that notification and runs every queued `connect()` at once (only CLU images; without the emulation the plain
wait).  Ownership: the socket stays the poster's, but while posted the poster closes it only when
`connect_release()` returns true; for a request released during its `connect()` the net task closes the socket.
Rule: only `src/net/connect_requests.cpp` calls socket `connect()` in `src/`; `platform/scripts/build/check_targets.py`
(`_TCP_CONNECT_ALLOWED`) rejects any other call.

Kept internal: stacks of `ui` (RGB screen task), `net` (Wi-Fi API task), `loopTask` and (since 0.3.25) `httpd`; `mqtt_task` (the esp-mqtt
configuration of this SDK has no memory caps for its task); the Grenton `Runtime` object (1 700 B in the 0.10.3
images, `nm -S`: it holds `StaticSemaphore_t`/`StaticQueue_t` buffers and atomics with read-modify-write, which must
not be in PSRAM);
`net` scan result (712 B) – under 1 KB and every reader would need a no-memory path; every mutex object.
The settings copy of `config_store` (1 052 B in 0.10.3) is a heap block since 0.10.4 (K-01): `init()` allocates it
once, PSRAM first, internal RAM only when PSRAM has no block; without any memory the readers get the firmware defaults
and saving is refused.  Writers change it under the settings mutex through a sequence counter (`lib/core/core_seq_copy`,
counter in internal RAM); a reader whose lock wait times out gets the last committed copy through the counter, never a
torn one (K-16).

Why a PSRAM stack is safe for the moved tasks:

- The SDK allows it (`CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM=1` in `qio_opi/include/sdkconfig.h`).
- Flash writes (NVS, LittleFS, OTA, Grenton files) keep the cache on in this SDK: `spi1_start`/`spi1_end` of
  `libspi_flash.a` only take the SPI1 mutex and never call `spi_flash_disable_interrupts_caches_and_other_cpu`
  (Z-188), so a task whose stack is in PSRAM may write flash. The flash driver copies a source buffer that is not
  in internal RAM through its own internal bounce buffer.
- None of the moved tasks keeps a `StaticSemaphore_t`, `StaticQueue_t`, `portMUX` or DMA buffer on its stack (all
  are module statics), and no interrupt reads or writes their stacks: the RMT buffers of 1-Wire (`cluio`) are
  static arrays in internal RAM, the UART driver of `logcon` copies the line into its own ring, lwIP copies a
  datagram into a pbuf, hardware AES (`grenton`) bounces buffers its DMA cannot reach.
- Overflow detection is unchanged: the canary check (`CONFIG_FREERTOS_CHECK_STACKOVERFLOW_CANARY`) and the
  end-of-stack watchpoint (`CONFIG_FREERTOS_WATCHPOINT_END_OF_STACK`) work on any data address. Coredump
  (`CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH`): IDF 5.4 accepts stacks in external RAM when task creation in external
  memory is enabled; hipoteza until a coredump of a moved task is read on the board (docs/testy.md 62).
- Cost: a PSRAM stack is slower (cache misses); the moved tasks are not timing-critical for the screen.
- None of the tasks deletes itself, so `vTaskDeleteWithCaps()` is never needed; `httpd_stop()` frees its own task.

Threshold of B: 1024 B. The SDK driver objects that interrupts and atomic compare-and-swap touch are smaller and stay
internal: RGB panel 316 B, I2C master bus 744 B, RMT channel 132 B, UART driver 124 B (allocation sizes read from
the SDK libraries). Wi-Fi allocates its TX/RX buffers with explicit caps; lwIP already prefers PSRAM
(`CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP`). Our drivers request DMA/ISR memory with explicit caps (LCD bounce
buffers, RMT buffers as internal statics).

Measurement: one log line per boot stage (`mem: <stage>: internal free … largest … min …; PSRAM free …` and one
`mem: <stage>: region …` line per internal heap region) at start, display, ui, setup done, wifi up, grenton loaded,
plugins and mqtt connected (`core/mem_report`, app loop); the memory page lists every task stack with its memory
and least free bytes (`GET /api/memory` → `stacks`).

Per-object state of the Grenton script (0.2.38, Z-510): the feature cells of every object with an XML table, the
texts of its string features and its event lists come from one allocator pair injected into `lib/clu/grenton_runtime`
(`set_object_allocator`); the same pair serves `lib/clu/object_table` (value-object state, thermostats, calendars,
SmartPanel objects). The firmware passes PSRAM first, internal RAM only as a fallback (logged once per run, its bytes
counted). A number or flag cell is 16 B; text storage (48 B) exists only for string features. None of these blocks
holds a `std::atomic`. The IO_MODULE_DIN_8 per-slot arrays are sized from `board::kLimits.object_slots`. The bytes of
all per-object state and the internal-RAM part are in `GET /api/memory` → `objects`.

### Stack budget (scripts/build/stack_budget.py)

Worst stack path of every task from the compiler's own data, for one env at a time. Build the env with the stack data
(the flags are only in the environment, nothing is committed), then run the script from the project root right
after that build (PlatformIO may clear the build directory of another env):
`PLATFORMIO_BUILD_FLAGS="-fstack-usage -fcallgraph-info=su" pio run -e <env>`, then
`python3 scripts/build/stack_budget.py --env <env>` (`-q`: one line per task; `--exclude-root REGEX`, `--min-margin B`;
about 20 s). It reads the `.ci` call graphs of the build, disassembles the precompiled SDK archives for the frames of
lwIP, the HTTP server and newlib, takes the stack sizes from `app_config.h`, the board's `kStacks` and the SDK
`sdkconfig.h`, and prints per task the stack, the worst path, the margin and the path, plus the Lua recursion levels
that fit into the grenton stack. Indirect calls without a rule and recursion are explicit assumptions in the output;
exit code 1 when a margin is below `--min-margin` (default 0). Results and findings: docs/stack-audit.md.  The chunk
sink of a streamed web reply (0.5.4, Z-743: `json_stream::ChunkWriter::flush` → `web::JsonReply::sink`, which sends
through lwIP while the reply is still being serialised) is resolved by a rule of `kIndirectRules`; on the KC868-A8
the httpd worst case of 0.5.4 is 5 728 B of 6 144 B (`GET /api/config` through the login check and a log line; the
streamed routes stay below it: `/api/status` 5 088 B).

Complexity check (0.3.17): `python3 platform/scripts/build/check_complexity.py` runs lizard on `src/` and `lib/` (without
`lib/vendor/` and `*/gen/*`), prints every function above the hard limit CCN 18 (CLAUDE.md §4) with file:line and
the count of functions at 15–18, and exits 1 when any function is above 18. Without lizard (`pip install lizard`) it
prints „lizard not installed – skipped” and exits 0. `platform/scripts/build/build_all.sh` runs it once after the builds; its
failure fails the summary like the stack frame check.

## SDK package (0.5.46, Z-877; Arduino 3.3.8 since 0.5.62, Z-921)

The firmware builds on pioarduino 55.03.38 (Arduino 3.3.8, ESP-IDF 5.5.4; op. 2026-10-31).  The precompiled ESP-IDF
libraries come from the own package `esp32-3.3.8-h-panel.3`, pinned in `platformio.ini` `[chip_common]`
`platform_packages` (release `sdk-esp32-3.3.8-h-panel.3` of the public repo `maciejs20/idf-sdk-openclu`).  Espressif
publishes no high_perf package after `esp32-3.2.0-h`, so this one is the plain Arduino 3.3.8 libraries package rebuilt
with esp32-arduino-lib-builder at the base's pins, with the high_perf setup reproduced as overrides: XIP from PSRAM
(`sdk/panel-sdkconfig.opi_ram`, needed by the RGB display under Wi-Fi), -O2, 16 KB instruction and 32 KB data cache,
`CONFIG_LCD_RGB_RESTART_IN_VSYNC` off (`sdk/panel-sdkconfig.esp32s3`), plus the lwIP limits (sockets and active TCP
connections 48 instead of 16; op. 2026-10-29, `sdk/panel-sdkconfig.<chip>`).  Only the chips and memory variants of our
envs are kept (esp32 `qio_qspi`, esp32s3 `qio_opi`): an env with another chip or variant fails at build time.
`cfg::kLwipMaxSockets` reads `CONFIG_LWIP_MAX_SOCKETS` from `sdkconfig.h`.  `lib_archive = yes` is required: platform 55
otherwise links every library object, which puts Wi-Fi on boards without it.

- **Rebuild:** `platform/scripts/build/build_sdk.sh` (Docker; builder, ESP-IDF and the base download in `~/pio-build/sdk`,
  about 25 min).  It reads the base URL from the `; sdk-base:` line of `platformio.ini`, checks the built `versions.txt`
  against the pins taken from the base and writes the zip, its sha256 and a comparison report with the base
  (`<package>.compare.txt`: sdkconfig keys, lib file names, `dependencies.lock`, `pioarduino-build.py`,
  `versions.txt`).  Differences never block the package; the operator accepts it from the report.
- **New SDK option:** add it to both `sdk/panel-sdkconfig.<chip>` files, rebuild, upload as a new release
  (`-panel.<n+1>`), change the URL in `platformio.ini`.

## Build cache (2026-10-29)

PlatformIO hashes the paths of every source file of `src/`, `include/` and `lib/vendor/`; adding or removing one file
changes that checksum and cleans the build dir of every env, so each such change used to recompile all objects of all
nine envs (`build_all.sh` ≈ 11–12 min, lcd43 897 objects).

- **ccache.** `platform/scripts/build/ccache_setup.py` (pre script of every env) runs the C, C++ and `.S` compiles through
  ccache when it is found (PATH, then `~/.local/bin`) and `CCACHE_DISABLE` is not set; without it (cloud sessions)
  the build is unchanged. Cache `~/pio-build/ccache`, limit 5 GB, cwd not hashed, compiler checked by content (the
  constants of the script). `scripts/dev/install_ccache.sh` installs the pinned ccache 4.12.1 release binary into
  `~/.local/bin` (SHA-256 checked, no root). `build_all.sh` prints the hits and misses per env and in total.
- **Board flags only for `src/`.** `-DOPENCLU_BOARD`, `-DOPENCLU_VARIANT` (board.ini
  `build_src_flags`) and `OPENCLU_ENV` (`board_features.py`) reach only the project sources, so the framework, LVGL and
  `lib/` objects have the same command line on every env of a chip and hit the cache across envs. Flags a library or
  the framework reads stay in `build_flags`: `BOARD_HAS_PSRAM`, `CORE_DEBUG_LEVEL`, `ARDUINO_USB_CDC_ON_BOOT`,
  `LV_CONF_INCLUDE_SIMPLE`, `ARDUINO_NETWORK_EVENT_TASK_STACK_SIZE` (Arduino core) and the channel and bus bounds
  `*_MODEL_CHANNEL_CAP`, `BOARD_MODEL_*_CAP` (struct sizes in `lib/plugins` headers; a src-only bound would give
  `src/` and `lib/` different layouts of one struct). `check_targets.py` refuses the three board macros in
  `build_flags`; the flag readers (`board_features.Ini.flags`, `project_flags`) join both options.
- **Not shared.** LVGL is a `lib_deps` package installed per env (`libdeps/<env>/lvgl`), so its 363 objects are
  compiled once per env; `src/` objects differ per env by `OPENCLU_ENV`. Two framework files embed `__DATE__`/`__TIME__`
  (`chip-debug-report.cpp`, `firmware_msc_fat.c`) and are compiled on every build.
- **Measured** (2026-10-29, 10 cores, all nine envs; wall time of `build_all.sh`):

| Case | Time | Compiles (hits / misses) |
|---|---|---|
| (a) cold cache, clean build dirs | 720 s | 1902 / 3174 |
| (b) after adding an empty file to `src/` (every build dir cleaned) | 296 s | 5058 / 27 |
| (b) after removing it again | 293 s | 5058 / 18 |
| (c) one code line changed in `src/app/app.cpp` (no clean) | 238 s | 2 / 16 |

  Per env (b): lcd43 47 s (897 objects), devkit, A2v3, RS485-CAN 29–32 s, A8 22 s, tfbus 16–28 s; per env (c):
  13–38 s for two compiles (`app.cpp`, `build_info.cpp`). Most of the remaining time is not compiling: library
  dependency scan, archives, link, image and the pre and post scripts run on every build.

- **Same image.** A cache hit gives the object the compiler would write: `firmware.bin` of lcd43 built with and
  without the cache differs only in the `__TIME__` string of `chip-debug-report.cpp` and the image digests that
  cover it, as two builds without the cache do.

## Build targets (0.2.29, multi-board)

Targets (Waveshare, DevKitC), their features, limits, pin tables and the checklist for a new
board: [targets.md](targets.md). Pin tables there are generated by `scripts/gen/board_docs.py` and checked by
`check_targets.py`.

- **Envs.** `platformio.ini` holds `[chip_common]` (platform, SDK, common flags, libraries, scripts) and
  `[esp32s3_base]` (ESP32-S3 module: board, memory type, flash mode, `-DBOARD_HAS_PSRAM`; the classic ESP32 base
  without PSRAM left with the KC868-A8 in 0.3.37). Every board directory
  `src/bsp/boards/<board>/` has a `board.ini` (read through `extra_configs`) with `[<board>]` (`-DOPENCLU_BOARD=<board>`
  in `build_src_flags`; flags a library reads, e.g. the `*_CAP` channel bounds, in `build_flags`; "Build cache" below)
  and the envs `<board>-<variant>` (`-DOPENCLU_VARIANT` in `build_src_flags`, flash size, app size, partition
  table) plus `-ota` (upload over the web API) and `-test` (Unity tests on the board); `-final` was removed on
  2026-10-29 (identical to the main env since 0.5.43). `board` is an alias of `waveshare-s3-lcd43-n16r8` (the
  measurement env `board-nodisp` was removed in 0.2.34).
- **Firmware classes (0.5.19, operator 2026-10-23, docs/tfbus-spec.md 1.3).** Every board may offer the classes
  `full` (CLU emulation with the Lua engine), `lite` (CLU emulation with the static engine) and `tfbus` (openClu as
  one TF-Bus module, no CLU emulation); a board without PSRAM offers only `lite` and `tfbus`. The board spec writes the
  shared facts once (`BoardDef kBoard`: pins, functions, devices, netifs, buses, variants, RTC, `TfbusSpec kTfbus`)
  and one `ClassSpec` per class in `kClasses[]` with that class's `kFeatures_<class>`, `kLimits_<class>`,
  `kModuleTypes_<class>` and module set (positional blocks with every field, parsed by `board_features.py`). Each
  module variant `kVariant_<id>` names its class (`Firmware::Full|Lite|Tfbus`); the env selects the variant with
  `-DOPENCLU_VARIANT=<id>` and so the class: `board_select.h` finds the `ClassSpec` of `kVariant.firmware`
  (`static_assert` that it exists) and builds `board::kSpec` (a `BoardSpec` = the board with that class);
  `board::kFeatures`, `kLimits`, `kModuleTypes` and `kModuleSet` read that class. `validate_board()` checks rules
  23–27 (one class per variant firmware, no `full` without PSRAM, the class features: full `lua && clu &&
  !tfbus_slave`, lite `!lua && clu && !tfbus_slave`, tfbus `!lua && !clu && tfbus_slave && !mqtt && !ethernet &&
  wifi`, the tfbus UART/TX/RX, SmartPanel type only with a display) and rules 1–22 on every class;
  `validate_board_stacks()` the stack rules on every class. Class facts in `Features`: `clu` (the CLU emulation:
  `src/grenton/`, `src/plugins/`, their web API and libraries, `features.py` entry `clu`; always-built code calls it
  under `if constexpr (board::kFeatures.clu)` through the thin headers `grenton.h` and `plugins.h`), `tfbus_slave`
  (`src/tfbus/`, entry `tfbus_slave`), `mqtt` (the MQTT plugin, entry `mqtt`). Env names of the tfbus class end with
  `-tfbus` (`check_targets.py`). First tfbus env: `waveshare-s3-rs485can-n16r8-tfbus` (0.5.19; DIGITAL_INPUT_MINI_FM,
  listen only until its model exists); `waveshare-s3-lcd43-n16r8-tfbus` (0.5.21: SMART_PANEL_FM_4 with its model,
  transmitting; display and touch on with the service screens, `smartpanel` and `assets` off until stage 1d-3; the
  UI includes the SmartPanel screen only through the thin headers `smartpanel_screen.h` and `background.h`).
- **PSRAM required.** Every variant has PSRAM (`validate()` rule 8, 0.3.37); a chip that comes up without it is
  reported by the boot check `psram_missing` (error) and the scripts do not load (the Lua heap is PSRAM only).
  Never `#if CONFIG_SPIRAM`.
- **Partition tables** in `src/bsp/boards/partitions/`: `16mb_ota_assets.csv` (Waveshare), `16mb_ota.csv` (DevKitC), `4mb_ota.csv` (KC868-A8 n4: two 1 920 KB OTA slots, 128 KB storage; 0.5.10).
- **Data survives updates (operator 2026-10-20).** OTA and a normal USB update change only the code, never the data:
  the partitions nvs and storage keep their place and content.  A change of a released target's partition layout
  that moves or resizes nvs or storage is a one-time, explicit, operator-approved step: the USB flash script refuses
  it unless the operator gives `--move-storage` (storage; its files are reset once, restored from the settings backup)
  or `--erase-all` (everything); `docs/boards/<board>.md` and the set's `FLASH_USB.txt` (`custom_flash_note` of
  `board.ini`) describe the procedure.  First case: the KC868-A8 0.5.10 (`docs/boards/kc868_a8.md`).
- **Features.** `scripts/build/features.py` maps each board feature to its source directories and libraries; the entries
  every product shares (`wifi`, `ethernet`, `eth_rmii`, `eth_spi`, `usb_console`) and the functions that read a table are
  in `platform/scripts/build/features_base.py`.
- **Product data of the scripts.** `scripts/build/project_config.py` holds what the build scripts know about this product:
  board directory and macros, the blocks the parser reads, firmware classes, source trees (`SOURCE_ROOTS`, `LIB_ROOTS`,
  `INCLUDE_ROOTS`) and allow-lists of `check_targets.py`, symbol rules of `check_symbols.py`, source lists of
  `version_info.py`, `json_os.py` and `stack_frame_check.py`, page file rules, coverage paths. A script resolves its own
  files and fixtures from its file and the data from the project directory: `platform/scripts/build/project_paths.py` (variable
  `PROJECT_DIR`, else the nearest directory upward with `scripts/build/project_config.py`); extra scripts, which have no
  `__file__`, import `project_config` through `$PROJECT_DIR`, and it names the directory of the shared scripts.
  `board_features.src_filter_entry()` maps `src/x` to `-<x>` and any other tree, `platform/src/x`, to
  `-<../platform/src/x>`.
  `platform/scripts/build/board_features.py` (first pre script) reads the `kFeatures_<class>` of the class of the env's variant
  in the selected `board_spec.h` (and the `tfbus_types.<field>` of `kTfbus`), leaves the directories of switched-off features out of the source filter and stops the build when
  the env's `lib_ignore` differs from their libraries (it prints the expected list).
- **Service OLED (0.5.28, op. 2026-10-23 and 2026-10-27, Z-793).** Feature `oled_service` (only the KC868-A2v3;
  address `DisplayPlan::oled_addr`, `kNoDisplayLine` on every other board, a `static_assert` per spec): features.py
  entry `oled_service` with the driver `src/bsp/ssd1306/` and the app-loop glue `src/diag/oled_service/` (thin headers
  `ssd1306.h`, `oled_service.h`; `bsp.cpp` and `app.cpp` call them under `if constexpr`), the library
  `lib/ui/oled_service_view` (lines, layout, SSD1306 bytes, lit window, wake key debounce, native tests) and, shared through `libs_any`,
  `smartpanel_oled` (1-bit framebuffer, canvas, fonts; with `smartpanel_snap` its renderer compiles against) and
  `grenton_screen` (the Grenton issue count; also `libs_any` of `clu`, because `src/grenton/screen_input.h` fills
  its input for the display tab and the OLED). Not the `display` feature: no LVGL, no `ui` task.
- **WebSocket status push (0.9.7, op. 2026-11-02).** Feature `ws_push` (every full and tfbus class; rule 25 forbids
  it in a lite class): features.py entry `ws_push` with the shared `platform/src/web/ws_push.cpp` (thin header
  `platform/src/web/ws_push.h`, built everywhere; `routes_product.cpp` and `app.cpp` call it under `if constexpr`), its
  library `web_ws_push` (decisions, native tests) reached only through that file, and the page scripts `js/push.js`
  and `js/status_push.js` (`WEB_FEATURE_FILES`). openClu's constants are in `src/web/ws_product.h` (from `cfg::`).
  Threads: the app loop decides when a push is due (`web::ws_push_step()`, every pass) and queues a work item; the
  `httpd` task builds the `/api/status` document once (the same builder as the GET, `web::ws_push_status()`), pings
  silent pages, drops dead and slow ones and sends one text frame per page with the bounded send (`cfg::kHttpSendTimeoutS`
  per page, its watchdog guard fed before each page). Sockets: at most `cfg::kWsMaxClients` = 2 of the
  `cfg::kHttpMaxOpenSockets` = 6 web client sockets (5 in the TFTP window); a push session counts in that limit but
  is never closed as idle or overdue (Z-894), never taken for a new session in the TFTP window (Z-584) or for its limit,
  and is raised in the server's own LRU order whenever a session opens or a request ends, so the server's purge of a
  full table takes a plain session (two plain sessions always remain, `ws_push::cap_fits`). No extra lwIP socket.
- **Images.** `platform/scripts/build/copy_bins.py` writes the set `bin/<lite|full|tfbus>/<env>/<version>/` (the firmware
  class of the env's module variant, 0.5.19; before it `Features::lua` of the board spec; version from the first `CHANGELOG.md` header; layout helper
  `platform/scripts/build/bin_layout.py`): `firmware.bin`, `firmware.elf`, `bootloader.bin`,
  `partitions.bin`, `boot_app0.bin` (OTA tables), `assets.bin` and `assets_version` (boards with assets),
  `partitions.csv`, `flash_args`, `FLASH_USB.txt`, `target.json` (env, board, variant, chip, flash/PSRAM bytes, OTA,
  bootloader/app offsets, firmware version, SHA-256 of the table). A rebuild overwrites only its own version
  directory and only when built from the same commit: the file `commit` in it holds `git rev-parse HEAD` (plus
  `-dirty` with tracked changes); another commit fails the build with one line (bump the version or remove the dir),
  a directory without the file (before Z-855) is overwritten and gets one; `bin/<variant>/<env>/current` (relative symlink) and `CURRENT.txt` then name the highest version
  present. Consumers take `--version`, else `current`, else the highest version (`flash_mac.sh` reads `CURRENT.txt`).
  No other copies (the legacy `bin/` root files and the alias env `board` were removed in 0.5.0, Z-508).
- **Checks.** `python3 platform/scripts/build/check_targets.py` (envs vs board specs and variants, `lib_ignore`, table paths,
  no always-built file including a header of a feature library gated on some board);
  `bash platform/scripts/build/build_all.sh` builds every target env one after another.
  `check_targets.py --report-includes` lists the always-built files that still include an LVGL, UI, SmartPanel or
  asset header (work list of the gating stages).
- **Gating rules (0.2.30).** G1: one switch, `board::kFeatures` (constexpr); `#if` on a feature only in
  `src/bsp/boards/board_select.h`, `include/lv_conf.h` and `app_config.h` where a type differs. G2: optional code
  sits in its own directories, left out by `board_features.py` through `features.py` (bsp drivers: `ch422g/`,
  `gt911/`, `display/`, `onewire_bus/`); a feature with several chips has one entry per chip, so a board
  builds only the driver of its own (RTC: `rtc_pcf85063` / `rtc_ds3231` on the spec's `RtcChip`, checked by
  `check_targets.py`; Ethernet: `eth_rmii` / `eth_spi`). Op. 2026-10-23: code a board does not use never reaches its
  flash or RAM (drivers, tables, buffers, stacks, routes); single bytes of RAM are acceptable. G3: always-built code calls an optional module only through its public
  header inside `if constexpr (board::kFeatures.<f>)`; a forgotten guard is an undefined-reference link error.
  G4: a public header of an optional module includes no header of an excluded library (`lvgl.h`, `smartpanel_*`).
  G5: `lib/` never sees the board; board-dependent behaviour enters as parameters (`clu_registry::register_all()`
  takes the extra registrations such as SmartPanel, the module list takes the allowed-type mask). G6 (refined by the
  operator 2026-10-23): settings fields and API JSON stay identical on every board where their feature exists; a field
  group of an absent feature (the Grenton fields with `clu`, the MQTT fields with `mqtt`) is neither read, checked,
  stored as JSON nor shown, and its code is not linked – the image passes its `settings::FieldSet`
  (`config_store::kFields`) as a template argument to `settings::to_json`/`validate`/`apply_*` (lib/ never sees the
  board); routes of an absent feature are not registered
  (`web::kRouteCount` in `src/web/routes_product.h` sums the route groups of the board, checked against
  `cfg::kHttpMaxUriHandlers` 51 with `cfg::kHttpUriSpare` 6 free slots; 0.2.57: Waveshare 39 routes, DevKitC 36; a
  tfbus image registers no Grenton, plugin, 1-Wire or MQTT group, 0.5.19).
  G7: every board spec is compiled and validated by the native `test_board_spec`, and
  `platform/scripts/build/check_targets.py` checks envs, `lib_ignore`, the feature table and gated includes. The firmware class
  of an image (full, lite, tfbus) is chosen only by the variant selector `-DOPENCLU_VARIANT=<id>` (the class is a fact of
  the variant in the board spec, 0.5.19); no other build flag selects a class; board differences stay only in `board_spec.h`/`board.ini`. G8 (0.3.20,
  operator 2026-10-16): every target fact lives in the board description – `src/bsp/boards/<dir>/board_spec.h`,
  `board.ini` and its partition table – never in a rule elsewhere („PSRAM → 24 KB”, a chip, board or variant test);
  code reads the value from the spec (e.g. the task stack table `kStacks`, `docs/targets.md`). Outside
  `src/bsp/boards/`, `lib/core/board_spec/` and `lib/core/board_base/` only the files listed in `check_targets.py` may test the PSRAM type or
  the chip (they choose a code path from the fact, no value), and `check_targets.py` fails on any other. The feature table
  also gates the plugins: `onewire` (`src/plugins/onewire/`, `src/bsp/onewire_bus/`, `onewire_model`),
  `i2c_expander` (`src/plugins/pcf857x/`, `src/web/api_expanders.cpp`), `rs485_modbus` (both features:
  `src/plugins/rs485/`, `src/plugins/modbus/`, `src/web/api_modbus.cpp`, `src/grenton/script/gate/` (also needs `lua`),
  `gate_objects`; since
  0.3.35 `modbus_rtu` and `modbus_model` stay built for the types of the always-declared API, nothing of them is
  referenced), `adc_value` (0.3.35: `src/plugins/esp32/adc_cal.cpp`; the analog reads under `if constexpr`), `ethernet`
  (the Ethernet chip driver of a board; none since 0.3.37; the `service_console` switch of 0.3.33–0.3.36 is gone, the
  port 24 console is built on every board with Lua, 0.5.2). A capacity that follows a board limit inside a
  library structure enters as a build flag of the board's `board.ini` (`MQTT_MODEL_CHANNEL_CAP`,
  `MODBUS_MODEL_CHANNEL_CAP`, default 32; since 0.3.35 `ESP32_MODEL_CHANNEL_CAP` = `esp32_channels`, default 8, and the
  bus list storage `BOARD_MODEL_ONEWIRE_BUS_CAP` / `_RS485_BUS_CAP` / `_I2C_BUS_CAP` / `_EXPANDER_CAP` = `bus_max` and
  the operator expanders, at least 1, defaults 4 / 2 / 2 / 8), checked against `kLimits` at compile time. The fixed
  module set of a board (`module_set` of the spec, 0.3.35: modules, their names, their bindings and a lock) is read by
  the generic module list code (`grenton_devices` `module_set.cpp`); no board name test. The lock (0.14.0, Z-936)
  fixes the built-in modules only: name, every port (an unlisted port stays empty, every binding counts as locked,
  `board_model::binding_locked`); an open set keeps the user's further modules configurable.
- **Test env switches.** None (since 0.16.0): `features.py` has no `build.*` name; its entry `tfbus_rx_unused` keeps espPlatform's TF-Bus receiver and bus analysis out of every env.
- **Web page sources 0.5.69 (Z-927).** `embed_web.py` and the preview take the page from `project_config.WEB_DIRS`; a
  path present in two directories stops the build.  `web/js/util.js` holds no login flow: `web/js/auth.js` registers
  with `setRequestAuth()` while loading (header value, refusal call, 401 text), so it loads right after `util.js`.
- **Product page script 0.5.70 (Z-927).** `web/js/openclu_page.js` holds openClu's page list, page switch and loaders, the
  fixed module set, the quick navigation and the names of restart reasons, inhibits, power results and memory owners
  (`setPageNames()` in `util.js`); `activeTab` stays in `util.js`, because the shared log and memory pages read it.
  The stack list of the memory page is `PLATFORM_KNOWN_STACKS` in `src/app/platform_lists.h`.
- **Shared page shell 0.13.0 (Z-935, op. 2026-11-07).** espPlatform 0.10.0 owns the look and the shell of the page:
  `platform/web/platform.css` (tokens, dark default, base rules, shared components) loads before `web/style.css`
  (openClu components only, on the shared tokens), `platform/web/js/shell.js` loads right after `util.js` and builds
  the header, the tab bar (below 960 px), the side navigation (from 960 px), the bottom sheet, hash routing and the
  session lock (one mode: a tap on a `.needs-auth` control without a session opens the login sheet; `.everyday`
  controls never ask).  `web/js/openclu_page.js` declares `OPENCLU_SECTIONS` at page start (`startSections()` from
  `boot.js`, after every script loaded) with the hooks `beforeLeave` (unsaved changes), `onShow` (section loaders),
  `login`/`logout` (`web/js/auth.js`, which hands each state to `setAccess()`); `selectTab(name)` only sets the
  address.  Sections: Przegląd `#status`, Moduły `#modules` (clu), Źródła `#plugins` (clu), Ustawienia `#settings`
  as tabs; Płytka `#board` (clu), SmartPanel `#screen` (display), Pamięć `#memory`, Serwis `#system` under
  „Więcej”; `shown()` drops a section of an absent board feature after the first status (`refreshSections()` in
  `applyBoard`).  Design record: `platform/web/design.md`, product patterns `.interface-design/system.md`.
- **Compile-out 0.5.45 (Z-796, Z-801, Z-802, Z-525).** `web/js/screen.js` is a page script of the `display` feature
  (`web_files.FEATURE_FILES`, like `mqtt.js`/`modbus.js`): left out of an image without a display and out of its
  script list; `status.js`/`boot.js` call it only when it is loaded.  The port 24 shell part of the file store
  (reader, build buffer, copy, `del`/`ren`/`mkdir`/`rmdir`/`mem`/`format`) lives in
  `src/grenton/script/shell/file_store_shell.cpp` (lua entry); `FileStore` keeps its shell state in a member that is
  an empty struct without Lua.  The fixed module set rules of `grenton_devices` (`check_module_set`,
  `build_module_set`, `check_sensors_kept`) are reached through `ModuleSetHooks` (G5: the library never sees the
  board); `src/grenton/grenton.cpp` installs `kFixedSetHooks` only on a board whose `module_set.count > 0`.  The
  embedded page is stripped of comments and indentation before gzip (`platform/scripts/build/web_strip.py`, ETag over the
  unstripped files).  The references to its CSS and JS files carry `?v=<that hash>`; every file revalidates because
  `cfg::kAssetMaxAgeS` is 0 (0.9.5).
- **SmartPanel hook header (0.2.31; 0.5.2 under the Lua engine).** The Lua engine (`src/grenton/script/`: start,
  load, loop and status files) reaches the SmartPanel only through `src/grenton/script/smartpanel/panel_hooks.h` (a
  thin header of the `smartpanel` entry: plain types and forward declarations, every call under
  `if constexpr (board::kFeatures.smartpanel)`): start, init, register_hooks, on_unload / on_load / on_load_failed,
  tick, after_lua, drain_input, handle_reply, apply_sensor, log_freedraw_overflow, build_snapshot. The snapshot store
  (`src/grenton/script/smartpanel/smartpanel_snap.cpp`), its mutex and the input queue
  (`src/grenton/smartpanel/smartpanel_input.cpp`) are private to the SmartPanel code (`Runtime` has no SmartPanel
  member). The ui uses `src/grenton/smartpanel/smartpanel_api.h` (snapshot copy, input posting; a thin header since 0.5.21,
  the snapshot type only declared), included only by `src/ui/smartpanel/`. The `smartpanel` entry also requires `lua`
  (its PANEL objects are Lua classes); the screen is the `smartpanel_screen` entry (`smartpanel` and `display`), so
  the tfbus image of a display board shows it fed by the SMART_PANEL_FM_4 module model (stage 1d-3): the source
  adapter `src/ui/smartpanel/snap_source.cpp` picks `grenton::` or `tfbus::` under `if constexpr`.
- **SmartPanel on a board without the feature (0.2.32).** The class catalogue (`smartpanel_objects` with
  `smartpanel_button`, `_page`, `_panel`, `_sensor`) is built and registered on every board with Lua, the hooks are
  not: a
  project with PANEL objects loads like on a CLU whose SmartPanel module is off the bus (module object
  `Connected = false`, A-10). Only `smartpanel_background`, `_oled`, `_snap`, `_ui` are gated (`smartpanel_skins` stays for the settings
  validation, G6). The status
  JSON is the exception to G6: the SmartPanel keys of `/api/status` (`skin_bg`, `grenton.smartpanel_*`) come from
  `src/grenton/smartpanel/smartpanel_status.h` and are absent without the feature.
- **Display gating and the devkit target (0.2.33).** Without `display` there is no `ui` task
  (`supervisor::Task::Ui` stays in the enum, never registered), no LVGL, no `src/ui/`, `src/bsp/display/`,
  `src/web/api_screen.cpp` (`/api/screen*` not registered) and no `src/diag/selftest_screen.cpp` (self-test without the
  CH422G, GT911, LCD and LCD PSRAM checks); `power_manager` makes no display, backlight or ui call and never turns the
  screen off. Without `touch` no `src/bsp/gt911/` and no touch wake. Without `assets` no `src/assets/` and
  `src/web/api_assets_json.cpp` (`/api/status.assets` and `/api/memory flash.assets` absent). `bsp::init()` brings up
  the board I2C only when the spec has its pins and the CH422G, LCD and GT911 only with `display`/`touch`; absent parts
  are left out of `/api/status.hw`. The display state of the page (`none`, `ok`, `failed`) is the always-built library
  `ui_display_state`; `ui/ui.h` and `assets/assets.h` include no gated library (G4; the asset check result is in
  `assets/assets_status.h`). `smartpanel_skins` is built on every board (settings validation, G6).
  Target `esp32s3-devkit-n16r8` (`src/bsp/boards/esp32s3_devkit/`, ESP32-S3-DevKitC-1 N16R8): no display, touch,
  SmartPanel, assets, deep sleep or backlight channel; partition table `16mb_ota.csv`. Target
  `waveshare-s3-rs485can-n16r8` (`src/bsp/boards/waveshare_s3_rs485can/`, Waveshare ESP32-S3-RS485-CAN, 0.5.14): the
  DevKitC feature set plus the board RTC (`rtc`, `src/bsp/pcf85063/`) and the board RS485 transceiver with DE.

## LITE variant (planned, operator 2026-10-18)

Since 0.5.19 LITE is the firmware class `lite` of a board (section "Build targets", firmware classes): the
KC868-A8 variant `n4` names `Firmware::Lite` and its features, limits and module set are the board's `lite` class.

Backlog Z-700–Z-717 (`docs/zaleglosci.md`), deviations A-100–A-106 (`docs/odstepstwa.md`). Target: Kincony
KC868-A8 (ESP32, 4 MB, no PSRAM), env `kc868a8-n4`. G8: every difference comes from `board_spec.h`/`board.ini` at
compile time; code reads only `board::kFeatures`/`kLimits`/`kStacks` under `if constexpr`; excluded code is removed by
`scripts/build/features.py` (`lib_ignore`), and a symbol check (`platform/scripts/build/check_symbols.py`) enforces it.

- **Board (0.5.2).** `src/bsp/boards/kc868_a8/` (env `kc868a8-n4`, `4mb_ota.csv` since 0.5.10, `[esp32_classic_base]`): no
  `lua`/`psram`/display/SmartPanel, Ethernet RMII facts (`NetKind::EthRmii`, PHY, clock, `Role::Eth` pins by
  `kEthLine*`; driver in the Ethernet stage), fixed set IO_MODULE_DIN_8 + DIGITAL_INPUT_MINI_FM (the ONE_WIRE hub,
  20 sensors), MDI inputs on the spec list `kFreeInputs` in order (`board_model::in_order_bindings()`); `lib_ignore`
  = the features.py list. Not linkable until the static engine implements `src/grenton/engine.h` (stage 10).
  `validate_stacks()` rules 2–3 ask a Lua
  C-stack reserve only with `lua` (0 otherwise).
- **Spec fields (every board).** `Features::lua` (false on LITE; the static engine is gated by `!lua`),
  `Features::psram`. Rule 8: `psram` ⇒ every variant has PSRAM; `!psram` ⇒ no variant has it and `!lua && !display &&
  !smartpanel && !assets`, `kStacks.psram` and `httpd_psram` false. New `ModuleTypes` block (compiled module
  families; every `kFixedModules` type in a compiled family). `Limits`: `sensors`/`sensors_per_hub` 20,
  `lua_heap_bytes`/`coroutines` 0 only with `!lua`, `script_line_bytes` (512), `static_anomalies`, `static_waits`, `static_text_max` (700, P-45),
  `script_reserve_internal` (both engines). PSRAM placement (`psram::allocate()`, malloc threshold, task stacks) one
  path per board under `if constexpr`, from `board::kPlacement` (`board_model::placement()` of `Features::psram` and
  `kStacks`); `MALLOC_CAP_SPIRAM` only in `src/core/psram.{h,cpp}` (`check_targets.py`), other code takes
  `psram::kCaps`, `psram::kHeapCaps` or `psram::try_allocate()`.
- **Compiled out on `!lua`.** `lib/vendor/lua`, `clu_lua_compat`, `clu_lua_stack_guard`, `grenton_runtime` (Lua part),
  `clu_objects`, `clu_registry`, `gate_objects`, `smartpanel_objects`, Lua adapters of `modules_objects`,
  `telnet_shell`, `src/grenton/script/`; `display`/`touch`/`assets` entries unchanged, `smartpanel` also needs `lua`;
  module families off in `ModuleTypes`. New `requires_off: [lua]` entries: `lib/clu/clu_static_script`,
  `lib/clu/clu_static_engine`, `src/grenton/lite/`.
- **Engine facade (stage 5, 0.5.2).** `src/grenton/engine.h` (namespace `grenton::engine`, no engine library
  included) is the one interface of the always-built Grenton code to the engine: start (`prepare`, `attach_task`,
  `install_hooks`, `open`), project (`reload`, `forget`, `apply_settings`), loop pass (`step_port_io`, `step_gate`,
  `step`, `send_client_reports`, `step_persist`, `step_logs`, `fill_loop_delay`, `add_wait_fds`), frames
  (`handle_req`, `handle_resp`, `measurement_key`, `qos_peer_count`/`qos_peer`, `forget_client`) and status
  (`fill_status`, `publish_memory`, `kReqResultCap`). The Lua engine implements it in `src/grenton/script/`
  (`start.cpp`, `vm_host.cpp`, `load.cpp`, `loop.cpp`, `req.cpp`, `remote.cpp`, `status.cpp`, `memory_report.cpp`,
  with its state in `script.h`: the Vm, its heap budget and one `lua_vm` block with the client reports and the
  deferred `req:` senders), together with the Lua glue of the CLU object (`clu/`), the module objects (`modules/`),
  the port 24 shell (`shell/`), the GATE identity (`gate/`) and the SmartPanel (`smartpanel/`); the static engine
  implements it in `src/grenton/lite/` (stage 10; `requires_off: [lua]`). `internal/runtime.h` is
  engine-neutral. Lua-only results reached from always-built code sit under `if constexpr (board::kFeatures.lua)`
  against declarations of thin headers (port 24 `telnet_shell_server.h`, `grenton::object_memory()`, the old object
  settings file of `FileStore`); `grenton::kGateAvailable` includes `lua`. The MFS current directory type moved to
  `lib/proto/mfs_name` (`mfs_dirs.h`), so the file store needs no shell header.
- **Shared Lua-free logic.** Reused: `lib/proto/*`, `src/grenton/proto/` crypto/keys, `lib/core/*`, `lib/plugins/*`,
  `lib/modules/{button_timing,din_module_filter,grenton_devices}`, gen XML tables. New `lib/modules/module_logic`
  (IO8 DOUT/DIN/PSV, ONEW, MDI, CLU and remote CLU objects) behind a `FeatureHost` interface, driven by the Lua
  adapter and the static executor. `lib/clu/clu_engine_core` (stage 6, 0.5.2, built on every board, includes no Lua
  header – the include check proves it): `EventRing` (the FIFO of the event queue), `ObjectTimer` and
  `kLuaTimerStepMs`, `TextBuilder`, `fit_message()`, `ClientTable` (clients, life, garbage collector bound, report
  copies, `client_report_head()`), `format_readable_value()` (ReadableResult of F-32 on a `ReadableValue`, with the
  computed text bounds and `kFetchPieceCap`), all blocks through a `BlockAlloc` (the `lua_Alloc` signature); the Lua
  engine (`grenton_runtime`) and `clu_static_script` use it; it also holds the slot bound `kVmSlotCap` and the
  one-shot `StepCountdown` of the module objects. `lib/modules/module_logic` (stage 7a, built on every board, no Lua
  header): `FeatureHost` (read/write integer and number features, raise an event with no, int or number argument,
  host clock, module SN and element number of a slot, element lookup, CLU object feature), `io8` (DOUT and DIN of
  IO_MODULE_DIN_8 with their per-slot state and output/Inertion hooks), `analog_in` (AnalogIN / PowerSupplyVoltage
  feature map and report), `raise_plan()` (value_events plans); `modules_objects` implements the host on the Vm
  (`LuaFeatureHost`) and keeps only argument checks, cell seeds and class registration.
- **Static engine.** `clu_static_script` (stage 8 parser and stage 9 `req:` grammar done, 0.5.2; arguments, user
  variables and slots 2026-10-19): streaming line parser of om.lua/main.lua into a `Program` on the caller's tables
  (objects, user variables with their `_type`, OnInit = the body of CLU event 0, actions `Execute`/`Set`/
  `RemoteExecute`/`SetVar`/`Assign`, arguments literal, `Get` (also of the CLU object), `Var` (`getVar("x")` or the
  bare name) and `Remote` (`CLUr:execute(m, "<lua>")`, a value of another CLU), the load list of om.lua's top level
  with the Storage registrations; the forms with their OM evidence in Z-740); unsupported → `Anomaly{file, line, kind}`;
  user.lua
  content check (one UserScript anomaly when it has statements, A-101); `req:` grammar (`req_grammar.h`: literal,
  `checkAlive()`, `OBJ:get/set/execute`, `SYSTEM:clientRegister/clientDestroy/fetchValues`) parsed into a `ReqCall`
  and answered through a host interface (`req_answer.h`, the executor's object reads, writes and client table) with
  the Lua engine's texts (shared vectors `test/native/support/req_vectors.txt`, run against both engines), anything
  else no answer + counter (`ReqStats`).
- **Static executor (stage 10, 0.5.2).** `lib/clu/clu_static_engine` (gated with `clu_static_script`, test
  `test_static_engine`): `Engine` loads main.lua, user.lua and om.lua in the CLU order through a `Platform` of
  firmware hooks (files, clock, memory within the script reserve, module list, compiled module families, remote send,
  CLU status inputs, settings, telnet levels, log, SetDateTime, SYSTEM.Init check); the blocks of the RAM layout below
  are taken per load, the object state (cells typed from the class tables of `module_logic` `feature_tables.h` and
  `clu_xml_tables`, AnalogIN and ONEW_SENSOR fields) too; a missing block or required file refuses the project
  (`LoadFailure`; the anomaly counts stay, the list needs the pool).
  The engine is the `FeatureHost` of `module_logic` (slots = program objects, `din_construct` for every DIN,
  `hub_accepts` for a new sensor), runs the CLU object through the core (`clu_status.h` reads, `clu_timer.h` 100 ms
  timer, OnInit gate), runs the load list and the actions of the event slots from its queue (vector below 16), keeps
  the user variables (setVar with the conversion of the OM helper; registered ones in the Storage store
  `clu_engine_core` `storage_store.h`, shared with the Lua engine, polled on the CLU poll tick and saved to
  `/user-storage.txt` by `src/grenton/clu/files/user_storage_file.cpp`), parks a body at a remote CLU call, also one
  that is an argument, until its `resp:` (its value: true, false, nil, a number or the text) or the session life
  (then OnNoResponse and "error"), answers `req:` with
  `req_answer.h` and keeps the clients with their entry lists (the core `ClientTable`, the CLU poll and garbage
  collector).  `src/grenton/lite/` implements `engine.h` over it (the Lua engine's failed-start path, the default
  emergency script check of `clu_emergency::DefaultScriptCheck`, the supply reports after the first pass) and
  publishes `grenton::ScriptReport` (`internal/script_report.cpp`, built on every board) for `/api/status`
  `grenton.script` and `/health/ready` `script`.  Shared by both engines since stage 10: the remote send
  (`proto/udp/remote_send.cpp`), the client report frame (`proto/udp/client_reports.cpp`), the module list check
  (`module_on_list`), the CLU settings and log file (`clu/clu_host.cpp`), the CLU XML tables (`lib/clu/clu_xml_tables`,
  ungated).  Boot order: the network, then the plugins, then Grenton (`app.cpp` `start_grenton_after_plugins`, Z-515)
  on every board already, so the static engine's blocks are taken after the network's and the plugins' (no spec field
  needed).
- **RAM layout of the static program (operator decision 2026-10-19; a dated operator exception to the rule "no
  max-size arrays" of CLAUDE.md §4 Memory, which the supervisor records there).** Every object has, per event index up
  to its highest bound one, four action slots: an empty slot is a null reference (2 B, `kNone`), a full one the byte
  offset of a packed action record in the pool (`static_program.h`, layout in `action_record.cpp`: a 4 B head of kind,
  argument count, method or feature index and target, then each argument as a tag and its payload, 1–9 B for a number,
  length + text + NUL for a string or a remote call text); the first three actions of a body take one slot each, the
  fourth slot holds the fourth action and every further one as a run (OnInit).  Each load reads om.lua three times:
  `NameScan` counts the objects and user variables (the names block: `Object` 56 B each, `Variable` 32 B and its
  name), a counting parse sizes the action pool exactly (`pool_sizes()`: slot references, load list, records,
  variable string buffers, anomaly list; then the event queue and the waiting bodies of the board), a fill parse writes
  it (`prepare_fill()`, `program_layout.h`).  User variables keep their values in the names block; a string value
  lives in a buffer of the variable sized at load (the longest string literal om.lua stores into it with its NUL,
  rounded up to `cfg::kGrentonStaticTextStep` 64 B); a longer one grows it in 64 B steps into its own block up to the
  board's `static_text_max` (KC868-A8 700 B) and never shrinks it, above that (or without memory for the growth) it is
  cut and counted (`text_cut`; operator 2026-10-19, P-45); the waiting bodies' texts grow the same way.  Globals om.lua
  does not declare are created by setVar in blocks of their own (P-46); `memory.texts` counts these blocks.  At run time nothing is read from the
  project files or LittleFS; without a project (no main.lua, a failed start, forget, emergency) no block exists.
  Measured in the native tests before the 64 B step of P-45 (variable minimum 16 B then): the synthetic KC868 project
  (66 objects, 2 variables, 40 records of 349 B) takes names 3 784 B + pool 2 280 B (about 1 660 B of it the 8
  waiting places of the board) + objects 5 832 B; the production
  om.lua (385 objects, 23 variables, 1 763 records of 14 608 B) a names block of 22 624 B and a pool of 19 688 B with a
  391-entry anomaly list (it does not fit the 80 object slots of the KC868-A8).
- **Checks.** `validate()` rule 8 (above), rule 11 reserve for both engines; `check_targets.py` (no new allow-list
  entries; `requires_off` dirs absent on lua boards, present on `!lua`; every spec has the new fields; since stage 5
  the include check covers `src/` and `lib/`: an include is an error when some board builds the including file but
  leaves the header out – a gated library or a file of a gated path – except the thin headers listed in an entry's
  `headers`, which are checked as always-built files);
  `check_symbols.py` fails on `lua_*`/`luaL_*`/`luaopen_*` (or a C++ symbol with `lua_State`) in a `!lua` image or
  `lv_*` in a `!display` image; it reads `firmware.map` or `firmware.elf` of the set (`current`, else the highest version) (toolchain `nm`), and
  `check_targets.py` (so `verify.sh`) runs it with its self-test for every env that has a build output. Spec rules:
  8 (psram), 14 (script sizes per engine: line buffer, anomaly list and waiting places), 15 (fixed module types in compiled families), 17 (`smartpanel` needs
  `lua`, or `tfbus_slave` with the SmartPanel among the board's `kTfbus.module_types` – the screen then shows the
  SMART_PANEL_FM_4 module model, operator 2026-10-24 –, `SmartpanelWithoutLua`; also the `requires` of the features.py
  entries: `smartpanel` is the CLU glue and needs `lua`, `smartpanel_screen` is the screen and needs `smartpanel` and
  `display`).  The header index of the include check
  covers `.h` and `.hpp` (`lua.hpp`).

## Board plugins (multi-board, 0.2.41–0.2.56)

Physical IO of every board reaches module ports through plugins and `devices.json` bindings (one editor per datum:
buses and expanders on the „Płytka” page, bindings on „Moduły”). Run-time bus configuration lives in plugin files on
LittleFS, validated by `lib/plugins/plugins_model` (`check_resources`) against the board spec's pins, capabilities
and bus maximums; `PUT /api/board/buses` replaces the whole set at once, live.

| Plugin | Task | What | Details |
|---|---|---|---|
| `esp32` | cluplug | pins as DIN/DOUT, analog threshold, **ADC value channel** → AnalogIN (quantised to the ANALOG_DIN 10-bit grid, `scale_mv`, A-57) | docs/clu-plugins.md 4.8 |
| `onewire` | cluio | **several buses** (`/plugins/onewire.json` schema 2, up to `bus_max.onewire`), one RMT pair each, round-robin | docs/clu-plugins.md 13 |
| `pcf857x` | cluplug | PCF8574/8574A/8575 expanders on the board bus or on **own I2C buses** (`/plugins/i2c.json`); board devices as built-in instances | docs/clu-plugins.md 14 |
| `rs485` | cluio | UART buses (`/plugins/rs485-<n>.json`; Waveshare board transceiver `"uart":"board"`), RS485 half duplex, one non-blocking step per loop | docs/clu-plugins.md 15 |
| `modbus` | cluio | Modbus RTU register channels bound to module ports (M-D, `/plugins/modbus.json`, ≤ `limits.modbus_channels`) | docs/clu-plugins.md 16 |
| `mqtt` | cluio | channels, plus the **port mirror** `<prefix>/in/<port>`, `<prefix>/out/<port>` and kc868-v3 temperatures `<prefix>/temp/<rom>` (one prefix, 0.5.8) | docs/clu-plugins.md 12.7 |

Every output channel follows the IO_MODULE_DIN_8 rule (off at ESP start, kept on a Lua unload, every Lua write reaches
it; docs/clu-plugins.md 4.6). The GATE identity is built as the setting `grenton_identity` = `gate-modbus` (boards
with the feature `modbus`): identity and GATE CLU object 0.3.11, `ModbusRTU` 0.3.13, slave RTU 0.3.14, Modbus TCP
`ModbusClient`/`ModbusServer` 0.3.15 (`docs/zgodnosc.md` 3.5); not verified on a real GATE (Z-531…Z-539, Z-550, Z-554,
Z-555).

## Assets partition (0.1.265, D-47)

The SDK „high_perf” runs code and constants from PSRAM: at boot `.flash.text` and `.flash.rodata` are copied into
PSRAM in 64 KB pages, before the heap exists. Large read-only data therefore costs PSRAM. The hi-res OLED fonts and
the skin JPEGs (about 1.06 MB) are not compiled in; they live in the flash partition `assets` (2 MB at 0xA10000).

- **Build.** `scripts/gen/smartpanel_oled_fonts.py` and `scripts/gen/smartpanel_skins.py` write the blobs to `assets/gen/` (committed with
  the glyph descriptors in `oled_fonts_hires_gen.h`). After every firmware build `platform/scripts/build/copy_bins.py` calls
  `scripts/build/build_assets.py`, which packs them into `assets.bin` of the set (header `PGAS`, version, entry table with name,
  offset, size, CRC32), checks it against the partition size and adds it to `flash_args` and
  `FLASH_USB.txt` of the set. The same script stops the build when `firmware.bin` exceeds the app partition (5 MB).
- **Start.** `assets::init()` (setup, before the `ui` task) finds the partition, maps it whole with
  `esp_partition_mmap(…, ESP_PARTITION_MMAP_DATA)`, checks it with `lib/assets/asset_image` (magic, version, table CRC,
  bounds, every entry CRC) and hands the three font blobs to `smartpanel_oled::set_hires_font_data()`, which
  accepts only the size generated with the descriptors. The data stays in flash and is read through the cache:
  by the `ui` task (OLED text) and the `app` task (TJpgDec reads the skin JPEG). No PSRAM, no copy.
- **Failure.** No partition, mapping failure, no or another image, bad entries or a font of another size: the
  openClu starts normally; OLED text of a size without its bitmaps is the low-res font upscaled 3×, a skin without its
  JPEG gets its plain colour. The state is in `/api/status` `assets` (dashboard warning) and `/api/memory`.
- **Limit (Z-188).** In this SDK a flash erase/write does not disable the cache (it only takes a mutex, XIP from
  PSRAM) and flash auto-suspend is off; a cache miss on the mapped assets while another task writes flash (NVS,
  LittleFS, OTA) is not stalled by the hardware – hypothesis: such a read can return wrong bytes.

## Trwałość ustawień obiektów wirtualnych

Obiekty wirtualne modyfikowane w czasie działania openClu (Calendar, Thermostat, Scheduler) utrwalają swój stan w pamięci nieulotnej:
- **Plik i format**: `/object-settings.txt` (zapis atomowy przez plik tymczasowy `/object-settings.txt.tmp`), format tekstowy linia po linii: `CLASS_ID NAME BASELINE_HASH STATE PAYLOAD`.
- **Reguła zapisu (save rule)**: Pętla zadania `grenton` co 15 sekund sprawdza stan `is_dirty()` wtyczek. Jeśli jakikolwiek obiekt uległ zmianie, wykonywany jest pełny snapshot wszystkich zarejestrowanych klas do bufora 256 KB w PSRAM i atomowy zapis na LittleFS.
- **Reguła łączenia (merge rule)**: Przy wgrywaniu nowego projektu z Object Managera (`om.lua`), jeśli konfiguracja bazowa obiektu uległa zmianie (inny `BASELINE_HASH`), nowa konfiguracja z projektu wygrywa nad starymi zapisanymi ustawieniami; jeśli `BASELINE_HASH` jest zgodny, nastawy zmienione przez użytkownika zostają zachowane.
- **Odzyskiwanie**: W przypadku awarii zasilania podczas zapisu plik `.tmp` jest automatycznie wykorzystywany do odtworzenia stanu.

## Ścieżka SmartPanel (OLED, LED, ekran openClu)

The SmartPanel module (`SMART_PANEL_FM_4`) connects the Grenton CLU objects, the 128×64 OLED
renderer and the panel LCD screen through a snapshot pipeline:

1. **Objects** (`lib/smartpanel/smartpanel_objects/`, namespace `smartpanel`): the `PANEL`, `PANEL_BUTTON`,
   `PANEL_PAGE`, `PANELSENSTEMP`, `PANELSENSLIGHT` plugin classes receive CLU commands (set
   feature, execute method) and update their internal state.  `tick_panel_display()` is called from
   the `grenton` task on every tick with the current LCD active state; `OnDisplayOn` / `OnDisplayOff`
   are raised when the state changes.  `SwitchOnDisplay` (`execute(0)`) calls a hook registered by
   `src/grenton/task.cpp` that drives `power_manager::request(Wake)`; the module has no "switch off".

2. **Snapshot** (`lib/smartpanel/smartpanel_snap/`, `src/grenton/script/smartpanel/smartpanel_snap.cpp`): on every
   `grenton` task cycle, `build_smart_panel_snap()` assembles a `SmartPanelSnap` struct in PSRAM
   from all registered objects (PANEL features, button labels/icons/LEDs, page types/object_ids,
   thermostat poll results) in a staging buffer, which keeps the FreeDraw list and `freedraw_gen`
   between builds (`panel_snap_reset_keep_draw()`).  When it differs from the held copy, the task
   copies it into the held snapshot under `smart_panel_snap_mu` and bumps the sequence number
   (`smart_panel_snap_seq()`); the UI task sees the change through the number and copies the
   snapshot under the same mutex (`copy_smart_panel_snap()`, bounded wait).

3. **Canvas abstraction** (`lib/smartpanel/smartpanel_oled/src/oled_canvas.{h,cpp}`): the abstract base `Canvas`
   exposes `clear`, `point`, `line`, `box`, `text` (returns logical pen x), and `icon` (with `~`
   inversion) in logical 128×64 coordinates.  Two concrete backends:
   - `MonoCanvas`: wraps `Framebuffer128x64`; all operations map directly to 1-bit pixels —
     identical output to the original renderer primitives (regression baseline for existing tests).
   - `HiResCanvas`: renders into a 384×192 8-bit intensity buffer (73 728 B PSRAM, allocated once
     by the screen): points and boxes are 3×3 blocks; lines have a 3-px-wide solid core plus
     antialiased fringe (perpendicular-distance coverage); text uses 4-bit-per-pixel antialiased
     fonts at 3× cap-height; icons are upscaled 3× with Scale3x (EPX) edge smoothing.
     The icon set (`panel_icons.h`, 138 names and sizes of SmartPanel 7.0.6) is drawn once from Font Awesome Free 5.9.0 Solid by `scripts/gen/open_panel_icons.py`
     and committed; the build does not generate it and needs nothing from `docs/non-free/`.

4. **Renderer and FreeDraw graphics memory** (`lib/smartpanel/smartpanel_oled/`, `lib/smartpanel/smartpanel_objects/`):
   - FreeDraw graphics memory represents recorded vector drawing commands replayed onto `Canvas`
     at full screen resolution.
   - Dual command list buffers per PANEL slot in PSRAM (`kDrawCmdCapacity = 512` entries
     each, ~20 KB per list): `drawing_list` for live script drawing, and `shown_list` for the
     currently displayed screen.
   - `ClearScreen` empties `drawing_list`. `DisplayContent` copies `drawing_list` → `shown_list`,
     increments `freedraw_gen`, and disarms the 2000 ms TIMEOUT timer.
   - Snapshot copying optimizes PSRAM bus bandwidth: `snap_should_publish()` compares
     `freedraw_gen` instead of the list, and `snap_copy()` (publish and `copy_smart_panel_snap`)
     copies the used part of the list only when `freedraw_gen` changed. The counter keeps running
     across a script reload (the reload empties the list), so a copy never keeps an old picture.
   - A script reload reuses the PANEL slot and both lists (PSRAM blocks are allocated once).
   - Pure view dispatch (`select_display_view()`): `no_clu_sign` → `hint_kind` → `PageType`
     (3=FreeDraw, 1=Buttons, 2=Thermostats, 0=by `display_mode` for backward compatibility, Z-147).
   - `OnDraw` (PANEL_PAGE event 2) fires strictly for `PageType` 3 (page enter, `Draw` method,
     LCD wake, script load when page 1 is FreeDraw and LCD is on), arming a 2000 ms TIMEOUT window
     that renders a 2-line error message (`page: <Name> free draw!`, `TIMEOUT !`) if `DisplayContent`
     is not called in time (manual 5.8).
   - Fonts: DejaVu Sans Regular; 1-bit at 10/14/32 px cap-height for `MonoCanvas`
     (`lib/smartpanel/smartpanel_oled/src/gen/oled_fonts_gen.h`); 4-bit antialiased at 30/42/96 px cap-height for `HiResCanvas`
     (`lib/smartpanel/smartpanel_oled/src/gen/oled_fonts_hires_gen.h`). Both generated by `scripts/gen/smartpanel_oled_fonts.py`.

5. **Screen** (`src/ui/smartpanel/smartpanel_screen.cpp`, namespace `ui::smartpanel`): `smartpanel_screen_tick()` runs on every
   UI loop pass (5–30 ms) in the `ui` task.  It checks `smart_panel_snap_seq()` and on a change
   renders into the `HiResCanvas` (intensity buffer, PSRAM), converts intensity to RGB565 via a
   256-entry lookup table (`to_rgb565()`), copies to the LVGL canvas (384×192) and updates the four
   LED LVGL objects (only when the colour actually changed, to avoid LVGL
   invalidations per pass).  The first render after screen creation is logged once (LOGI) with its
   duration for hardware verification.  The slower `smartpanel_screen_refresh()` (every 1 s) handles
   the skin, separators and the full LVGL-object rebuild.

Tasks involved: `grenton` writes the snapshot; `ui` reads it.  Both sides hold `smart_panel_snap_mu`
(bounded wait) while copying; the sequence number only tells the reader that a new copy is worth taking.  `power_manager` is safe from both tasks (internal bounded-wait lock).

## Appendix: old → new paths

Source layout refactor (0.2.10 onwards). Old CHANGELOG entries (`docs/archiwum/changelog-0.1-0.3.md`) and closed backlog entries keep the
old paths; this table maps them. Later layout steps extend it.

| Old path | New path | Version |
|---|---|---|
| `lib/lua/` | `lib/vendor/lua/` | 0.2.10 |
| `lib/log_ring/` | `lib/core/log_ring/` | 0.2.10 |
| `lib/settings_model/` | `lib/core/settings_model/` | 0.2.10 |
| `lib/mem_registry/` | `lib/core/mem_registry/` | 0.2.10 |
| `lib/psram_health/` | `lib/core/psram_health/` | 0.2.10 |
| `lib/status_hold/` | `lib/core/status_hold/` | 0.2.10 |
| `lib/power_policy/` | `lib/power/power_policy/` | 0.2.10 |
| `lib/net_bind/` | `lib/net/net_bind/` | 0.2.10 |
| `lib/wifi_scan_list/` | `lib/net/wifi_scan_list/` | 0.2.10 |
| `lib/captive_host/` | `lib/web/captive_host/` | 0.2.10 |
| `lib/web_auth/` | `lib/web/web_auth/` | 0.2.10 |
| `lib/stream_scan/` | `lib/web/stream_scan/` | 0.2.10 |
| `lib/grenton_screen/` | `lib/ui/grenton_screen/` | 0.2.10 |
| `lib/status_text/` | `lib/ui/status_text/` | 0.2.10 |
| `lib/screen_capture/` | `lib/ui/screen_capture/` | 0.2.10 |
| `lib/touch_replay/` | `lib/ui/touch_replay/` | 0.2.10 |
| `lib/frame_stats/` | `lib/ui/frame_stats/` | 0.2.10 |
| `lib/cpu_stats/` | `lib/diag/cpu_stats/` | 0.2.10 |
| `lib/asset_image/` | `lib/assets/asset_image/` | 0.2.10 |
| `lib/grenton_runtime/` | `lib/clu/grenton_runtime/` | 0.2.10 |
| `lib/object_table/` | `lib/clu/object_table/` | 0.2.10 |
| `lib/grenton_task_loop/` | `lib/clu/grenton_task_loop/` | 0.2.10 |
| `lib/clu_emergency/` | `lib/clu/clu_emergency/` | 0.2.10 |
| `lib/clu_watchdog_log/` | `lib/clu/clu_watchdog_log/` | 0.2.10 |
| `lib/time_zones/` | `lib/clu/time_zones/` | 0.2.10 |
| `lib/clu/clu_watchdog_log/` | `lib/core/clu_watchdog_log/` | 0.5.63 |
| `lib/clu/time_zones/` | `lib/core/time_zones/` | 0.5.63 |
| `lib/diag/cpu_stats/` | `lib/core/cpu_stats/` | 0.5.63 |
| `lib/lua_p22/` | `lib/clu/lua_p22/` | 0.2.10 |
| `lib/grenton_plugins/` | `lib/clu/grenton_plugins/` | 0.2.10 |
| `lib/grenton_proto/` | `lib/proto/grenton_proto/` | 0.2.10 |
| `lib/grenton_ip/` | `lib/proto/grenton_ip/` | 0.2.10 |
| `lib/tftp_server/` | `lib/proto/tftp_server/` | 0.2.10 |
| `lib/telnet_log/` | `lib/proto/telnet_log/` | 0.2.10 |
| `lib/telnet_shell/` | `lib/proto/telnet_shell/` | 0.2.10 |
| `lib/grenton_devices/` | `lib/modules/grenton_devices/` | 0.2.10 |
| `lib/button_timing/` | `lib/modules/button_timing/` | 0.2.10 |
| `lib/din_inertion/` | `lib/modules/din_inertion/` (removed in 0.2.22, replaced by `lib/modules/din_module_filter/`) | 0.2.10 |
| `lib/value_events/` | `lib/modules/value_events/` | 0.2.10 |
| `lib/smart_panel_button/` | `lib/smartpanel/smart_panel_button/` | 0.2.10 |
| `lib/smart_panel_page/` | `lib/smartpanel/smart_panel_page/` | 0.2.10 |
| `lib/smart_panel_panel/` | `lib/smartpanel/smart_panel_panel/` | 0.2.10 |
| `lib/smart_panel_sensor/` | `lib/smartpanel/smart_panel_sensor/` | 0.2.10 |
| `lib/smart_panel_snap/` | `lib/smartpanel/smart_panel_snap/` | 0.2.10 |
| `lib/smartpanel_oled/` | `lib/smartpanel/smartpanel_oled/` | 0.2.10 |
| `lib/smartpanel_ui/` | `lib/smartpanel/smartpanel_ui/` | 0.2.10 |
| `lib/smartpanel_background/` | `lib/smartpanel/smartpanel_background/` | 0.2.10 |
| `lib/panel_skins/` | `lib/smartpanel/panel_skins/` | 0.2.10 |
| `lib/clu_plugin_model/` | `lib/plugins/clu_plugin_model/` | 0.2.10 |
| `lib/mqtt_model/` | `lib/plugins/mqtt_model/` | 0.2.10 |
| `lib/mqtt_text/` | `lib/plugins/mqtt_text/` | 0.2.10 |
| `lib/onewire_model/` | `lib/plugins/onewire_model/` | 0.2.10 |
| `test/native/test_log_ring/` | `test/native/core/test_log_ring/` | 0.2.10 (S2) |
| `test/native/test_settings/` | `test/native/core/test_settings/` | 0.2.10 (S2) |
| `test/native/test_mem_registry/` | `test/native/core/test_mem_registry/` | 0.2.10 (S2) |
| `test/native/test_psram_health/` | `test/native/core/test_psram_health/` | 0.2.10 (S2) |
| `test/native/test_status_hold/` | `test/native/core/test_status_hold/` | 0.2.10 (S2) |
| `test/native/test_power_policy/` | `test/native/power/test_power_policy/` | 0.2.10 (S2) |
| `test/native/test_net_bind/` | `test/native/net/test_net_bind/` | 0.2.10 (S2) |
| `test/native/test_wifi_scan_list/` | `test/native/net/test_wifi_scan_list/` | 0.2.10 (S2) |
| `test/native/test_captive_host/` | `test/native/web/test_captive_host/` | 0.2.10 (S2) |
| `test/native/test_web_auth/` | `test/native/web/test_web_auth/` | 0.2.10 (S2) |
| `test/native/test_stream_scanner/` | `test/native/web/test_stream_scanner/` | 0.2.10 (S2) |
| `test/native/test_grenton_screen/` | `test/native/ui/test_grenton_screen/` | 0.2.10 (S2) |
| `test/native/test_status_text/` | `test/native/ui/test_status_text/` | 0.2.10 (S2) |
| `test/native/test_screen_capture/` | `test/native/ui/test_screen_capture/` | 0.2.10 (S2) |
| `test/native/test_touch_replay/` | `test/native/ui/test_touch_replay/` | 0.2.10 (S2) |
| `test/native/test_frame_stats/` | `test/native/ui/test_frame_stats/` | 0.2.10 (S2) |
| `test/native/test_cpu_stats/` | `test/native/diag/test_cpu_stats/` | 0.2.10 (S2) |
| `test/native/test_asset_image/` | `test/native/assets/test_asset_image/` | 0.2.10 (S2) |
| `test/native/test_calendar/` | `test/native/clu/test_calendar/` | 0.2.10 (S2) |
| `test/native/test_class_catalog_storage/` | `test/native/clu/test_class_catalog_storage/` | 0.2.10 (S2) |
| `test/native/test_clu_emergency/` | `test/native/clu/test_clu_emergency/` | 0.2.10 (S2) |
| `test/native/test_clu_object/` | `test/native/clu/test_clu_object/` | 0.2.10 (S2) |
| `test/native/test_clu_watchdog_log/` | `test/native/clu/test_clu_watchdog_log/` | 0.2.10 (S2) |
| `test/native/test_event_sender/` | `test/native/clu/test_event_sender/` | 0.2.10 (S2) |
| `test/native/test_grenton_task_loop/` | `test/native/clu/test_grenton_task_loop/` | 0.2.10 (S2) |
| `test/native/test_lua_budget/` | `test/native/clu/test_lua_budget/` | 0.2.10 (S2) |
| `test/native/test_lua_env/` | `test/native/clu/test_lua_env/` | 0.2.10 (S2) |
| `test/native/test_lua_p22/` | `test/native/clu/test_lua_p22/` | 0.2.10 (S2) |
| `test/native/test_object_table/` | `test/native/clu/test_object_table/` | 0.2.10 (S2) |
| `test/native/test_plugin_memory/` | `test/native/clu/test_plugin_memory/` | 0.2.10 (S2) |
| `test/native/test_plugins/` | `test/native/clu/test_plugins/` | 0.2.10 (S2) |
| `test/native/test_readable_result/` | `test/native/clu/test_readable_result/` | 0.2.10 (S2) |
| `test/native/test_req_eval/` | `test/native/clu/test_req_eval/` | 0.2.10 (S2) |
| `test/native/test_save_retry/` | `test/native/clu/test_save_retry/` | 0.2.10 (S2) |
| `test/native/test_script_load/` | `test/native/clu/test_script_load/` | 0.2.10 (S2) |
| `test/native/test_send_failures/` | `test/native/clu/test_send_failures/` | 0.2.10 (S2) |
| `test/native/test_thermostat/` | `test/native/clu/test_thermostat/` | 0.2.10 (S2) |
| `test/native/test_volume_usage/` | `test/native/clu/test_volume_usage/` | 0.2.10 (S2) |
| `test/native/test_client_source/` | `test/native/proto/test_client_source/` | 0.2.10 (S2) |
| `test/native/test_grenton_descriptors/` | `test/native/proto/test_grenton_descriptors/` | 0.2.10 (S2) |
| `test/native/test_grenton_ip/` | `test/native/proto/test_grenton_ip/` | 0.2.10 (S2) |
| `test/native/test_grenton_keys/` | `test/native/proto/test_grenton_keys/` | 0.2.10 (S2) |
| `test/native/test_grenton_proto/` | `test/native/proto/test_grenton_proto/` | 0.2.10 (S2) |
| `test/native/test_telnet_log/` | `test/native/proto/test_telnet_log/` | 0.2.10 (S2) |
| `test/native/test_telnet_nvt/` | `test/native/proto/test_telnet_nvt/` | 0.2.10 (S2) |
| `test/native/test_telnet_shell/` | `test/native/proto/test_telnet_shell/` | 0.2.10 (S2) |
| `test/native/test_telnet_shell_cmds/` | `test/native/proto/test_telnet_shell_cmds/` | 0.2.10 (S2) |
| `test/native/test_tftp_server/` | `test/native/proto/test_tftp_server/` | 0.2.10 (S2) |
| `test/native/test_tftp_window/` | `test/native/proto/test_tftp_window/` | 0.2.10 (S2) |
| `test/native/test_udp_dispatch/` | `test/native/proto/test_udp_dispatch/` | 0.2.10 (S2) |
| `test/native/test_button_timing/` | `test/native/modules/test_button_timing/` | 0.2.10 (S2) |
| `test/native/test_din_inertion/` | `test/native/modules/test_din_inertion/` (removed in 0.2.22) | 0.2.10 (S2) |
| `test/native/test_grenton_devices/` | `test/native/modules/test_grenton_devices/` | 0.2.10 (S2) |
| `test/native/test_module_catalog/` | `test/native/modules/test_module_catalog/` | 0.2.10 (S2) |
| `test/native/test_module_voltage/` | `test/native/modules/test_module_voltage/` | 0.2.10 (S2) |
| `test/native/test_port_bridge/` | `test/native/modules/test_port_bridge/` | 0.2.10 (S2) |
| `test/native/test_tree_names/` | `test/native/modules/test_tree_names/` | 0.2.10 (S2) |
| `test/native/test_value_events/` | `test/native/modules/test_value_events/` | 0.2.10 (S2) |
| `test/native/test_value_io/` | `test/native/modules/test_value_io/` | 0.2.10 (S2) |
| `test/native/test_panel/` | `test/native/smartpanel/test_panel/` | 0.2.10 (S2) |
| `test/native/test_panel_skins/` | `test/native/smartpanel/test_panel_skins/` | 0.2.10 (S2) |
| `test/native/test_smart_panel/` | `test/native/smartpanel/test_smart_panel/` | 0.2.10 (S2) |
| `test/native/test_smartpanel_background/` | `test/native/smartpanel/test_smartpanel_background/` | 0.2.10 (S2) |
| `test/native/test_smartpanel_oled/` | `test/native/smartpanel/test_smartpanel_oled/` | 0.2.10 (S2) |
| `test/native/test_smartpanel_page/` | `test/native/smartpanel/test_smartpanel_page/` | 0.2.10 (S2) |
| `test/native/test_smartpanel_sensor/` | `test/native/smartpanel/test_smartpanel_sensor/` | 0.2.10 (S2) |
| `test/native/test_smartpanel_snap/` | `test/native/smartpanel/test_smartpanel_snap/` | 0.2.10 (S2) |
| `test/native/test_smartpanel_therm/` | `test/native/smartpanel/test_smartpanel_therm/` | 0.2.10 (S2) |
| `test/native/test_smartpanel_ui/` | `test/native/smartpanel/test_smartpanel_ui/` | 0.2.10 (S2) |
| `test/native/test_board_config/` | `test/native/plugins/test_board_config/` | 0.2.10 (S2) |
| `test/native/test_clu_plugin_model/` | `test/native/plugins/test_clu_plugin_model/` | 0.2.10 (S2) |
| `test/native/test_mqtt_model/` | `test/native/plugins/test_mqtt_model/` | 0.2.10 (S2) |
| `test/native/test_onewire_model/` | `test/native/plugins/test_onewire_model/` | 0.2.10 (S2) |
| `test/native/test_plugin_config/` | `test/native/plugins/test_plugin_config/` | 0.2.10 (S2) |
| `lib/smartpanel/smart_panel_button/` | `lib/smartpanel/smartpanel_button/` (header `smartpanel_button.h`) | 0.2.13 (S3) |
| `lib/smartpanel/smart_panel_page/` | `lib/smartpanel/smartpanel_page/` (header `smartpanel_page.h`) | 0.2.13 (S3) |
| `lib/smartpanel/smart_panel_panel/` | `lib/smartpanel/smartpanel_panel/` (header `smartpanel_panel.h`) | 0.2.13 (S3) |
| `lib/smartpanel/smart_panel_sensor/` | `lib/smartpanel/smartpanel_sensor/` (header `smartpanel_sensor.h`) | 0.2.13 (S3) |
| `lib/smartpanel/smart_panel_snap/` | `lib/smartpanel/smartpanel_snap/` (header `smartpanel_snap.h`) | 0.2.13 (S3) |
| `lib/smartpanel/panel_skins/` | `lib/smartpanel/smartpanel_skins/` (header `smartpanel_skins.h`) | 0.2.13 (S3) |
| `lib/clu/grenton_plugins/src/smart_panel/smart_panel.{h,cpp}` | `lib/smartpanel/smartpanel_objects/src/smartpanel_objects.{h,cpp}` | 0.2.13 (S3) |
| `lib/clu/grenton_plugins/src/smart_panel/{page,panel,sensors}.{h,cpp}` | `lib/smartpanel/smartpanel_objects/src/objects_{page,panel,sensors}.{h,cpp}` | 0.2.13 (S3) |
| `lib/smartpanel/smartpanel_oled/src/oled_fonts{,_hires}_gen.h` | `lib/smartpanel/smartpanel_oled/src/gen/oled_fonts{,_hires}_gen.h` | 0.2.13 (S3) |
| `src/grenton/smart_panel_snap.cpp` | `src/grenton/smartpanel/smartpanel_snap.cpp` | 0.2.13 (S3) |
| `src/grenton/smartpanel_therm/` | `src/grenton/smartpanel/` | 0.2.13 (S3) |
| `src/ui/screens/smartpanel_screen.{h,cpp}` | `src/ui/smartpanel/smartpanel_screen.{h,cpp}` | 0.2.13 (S3) |
| `src/ui/smartpanel_bg/` | `src/ui/smartpanel/` | 0.2.13 (S3) |
| `include/panel_icons_gen.h` | `src/ui/smartpanel/gen/panel_icons_gen.h` | 0.2.13 (S3) |
| `src/ui/smartpanel/gen/panel_icons_gen.h` | `include/gen/panel_icons_gen.h` (generated at build from `docs/non-free/`, git-ignored) | 0.2.58 (non-free audit) |
| `include/gen/panel_icons_gen.h` | `lib/smartpanel/smartpanel_oled/src/panel_icons.h` (open Font Awesome icons, committed, `scripts/gen/open_panel_icons.py`) | 0.3.1 (Z-529) |
| `src/assets/fonts/` | `src/assets/smartpanel/` | 0.2.13 (S3) |
| `test/native/smartpanel/test_smart_panel/` | `test/native/smartpanel/test_smartpanel_button/` | 0.2.13 (S3) |
| `test/native/smartpanel/test_panel/` | `test/native/smartpanel/test_smartpanel_panel/` | 0.2.13 (S3) |
| `test/native/smartpanel/test_panel_skins/` | `test/native/smartpanel/test_smartpanel_skins/` | 0.2.13 (S3) |
| `lib/clu/grenton_plugins/` | `lib/clu/clu_objects/` | 0.2.15 (S4) |
| `lib/clu/grenton_plugins/src/{io_din8,value_io}/` | `lib/modules/modules_objects/src/{io_din8,value_io}/` | 0.2.15 (S4) |
| `lib/clu/grenton_plugins/src/registry.cpp` | `lib/clu/clu_registry/src/clu_registry.cpp` | 0.2.15 (S4) |
| `lib/clu/grenton_plugins/src/grenton_plugins.h` | `lib/clu/clu_registry/src/clu_registry.h` | 0.2.15 (S4) |
| `test/native/clu/test_plugins/` | `test/native/clu/test_clu_objects/` | 0.2.15 (S4) |
| `test/native/clu/test_plugin_memory/` | `test/native/clu/test_object_memory/` | 0.2.15 (S4) |
| `lib/clu/lua_p22/`, `test/native/clu/test_lua_p22/`, `test/p22/`, env `board-lua-p22` | removed (closed P-22 prototype, K6) | 0.2.15 (S4) |
| `src/cluPlugins/` | `src/plugins/` | 0.2.16 (S5) |
| `src/cluPlugins/clu_plugins.h` | `src/plugins/plugins.h` | 0.2.16 (S5) |
| `lib/plugins/clu_plugin_model/` | `lib/plugins/plugins_model/` | 0.2.16 (S5) |
| `test/native/plugins/test_clu_plugin_model/` | `test/native/plugins/test_plugins_model/` | 0.2.16 (S5) |
| `test/native/plugins/test_plugin_config/` | `test/native/plugins/test_plugins_config/` | 0.2.16 (S5) |
| `src/grenton/{clu_log,clu_time,forget}.cpp` | `src/grenton/clu/{clu_log,clu_time,forget}.cpp` | 0.2.19 (S6) |
| `src/grenton/{emergency,files}/` | `src/grenton/clu/{emergency,files}/` | 0.2.19 (S6) |
| `src/grenton/{udp,telnet,crypto,keys}/` | `src/grenton/proto/{udp,telnet,crypto,keys}/` | 0.2.19 (S6) |
| `src/grenton/identity.cpp` | `src/grenton/proto/identity.cpp` | 0.2.19 (S6) |
| `src/grenton/catalog.cpp` | `src/grenton/modules/catalog.cpp` | 0.2.19 (S6) |
| `src/grenton/names/` | `src/grenton/modules/names/` | 0.2.19 (S6) |
| `src/ui/screens/` | `src/ui/service/` | 0.2.19 (S6) |
| `include/{build_info,web_assets}_gen.h` | `include/gen/{build_info,web_assets}_gen.h` | 0.2.19 (S6) |
| `scripts/{check_secrets,check_glyphs,version_info,embed_web,stack_frame_check,copy_bins,gen_common,build_assets}.py` | `scripts/build/` (same names) | 0.2.19 (S7) |
| `scripts/gen_fonts.py` | `scripts/gen/ui_fonts.py` | 0.2.19 (S7) |
| `scripts/gen_module_tables.py` | `scripts/gen/clu_tables.py` | 0.2.19 (S7) |
| `scripts/gen_oled_fonts.py` | `scripts/gen/smartpanel_oled_fonts.py` | 0.2.19 (S7) |
| `scripts/gen_panel_icons.py` | `scripts/gen/smartpanel_icons.py` | 0.2.19 (S7) |
| `scripts/gen_skins.py` | `scripts/gen/smartpanel_skins.py` | 0.2.19 (S7) |
| `scripts/{flash_mac.sh,ota_upload.py}` | `scripts/flash/` | 0.2.19 (S7) |
| `scripts/{web_preview,web_screen_check,web_shots}.py` | `scripts/web/` | 0.2.19 (S7) |
| `scripts/cloud_session_start.sh` | `scripts/dev/cloud_session_start.sh` | 0.2.19 (S7) |
| `scripts/decompile_{clu,module,smartpanel}.sh`, `scripts/{fw_to_img,mod_fw_to_img,sp_fw_to_img}.py` | `tools/fw-analysis/` | 0.2.19 (S7, R7) |
| `scripts/{fetch_grenton_firmware,diff_clu_versions,port_iar_names,propagate_names,mod_port_names,sp_split_topics}.py` | `tools/fw-analysis/` | 0.2.19 (S7, R7) |
| `scripts/ghidra_*.java` | `tools/fw-analysis/ghidra/` | 0.2.19 (S7, R7) |

Namespaces renamed in 0.2.13 (S3): `grenton::plugins::smart_panel` → `smartpanel`; the snapshot types of
`smartpanel_snap.h` (`SmartPanelSnap`, `PanelSnap`, `PanelLed`, …) `grenton` → `smartpanel`; `panel_skins` →
`smartpanel_skins`; `ui::smartpanel_bg` and the SmartPanel screen (`ui::screens`) → `ui::smartpanel`. The SmartPanel
code in `src/grenton/smartpanel/` stays in the module namespace `grenton::internal`.

Namespaces renamed in 0.2.15 (S4): `grenton::plugins::{clu,timer,calendar,thermostat,storage,remote,module_obj,
object_settings}` → `clu_objects::…`; `grenton::plugins::{io_din8,value_io}` → `modules_objects::…`;
`grenton::plugins` (`register_all`, `declared_clu_ip_u32`, `reset_declared_clu_ip`) → `clu_registry`.

Namespace renamed in 0.2.16 (S5): `clu_plugins` → `plugins` (firmware module `src/plugins/` with its nested
`plugins::{host,mqtt,onewire}` and the shared types of `lib/plugins/plugins_model`); `board_model`, `mqtt_model` and
`onewire_model` unchanged.

Namespace renamed in 0.2.19 (S6): the service screen `ui::screens` → `ui::service` (`src/ui/service/`). The code in
`src/grenton/{clu,proto,modules}/` stays in the module namespace `grenton::internal` (with its nested
`grenton::keys_nvs` and `grenton::internal::telnet_socket`), as the SmartPanel code in `src/grenton/smartpanel/` (S3).
