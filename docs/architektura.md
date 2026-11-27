# Architektura firmware

Dokument opisuje budowę firmware openClu (stan na 1.20.1): układ katalogów, zadania i rdzenie, komunikację między
zadaniami, kolejność startu, mechanizmy niezawodności, pamięć oraz zasady budowania obrazów dla różnych płytek.

Kilka stałych identyfikatorów zachowało dawną nazwę produktu „panel”: przestrzeń NVS `panel_boot`, identyfikator
produktu `panel`, ciasteczko `panelSession` i znacznik pakietu SDK `panel.<n>`.

## Struktura katalogów

Repozytorium składa się z dwóch części. Kod i dane openClu leżą w katalogu głównym. Kod wspólny z innymi produktami
(platforma espPlatform) leży w podmodule git `platform/`.

### Produkt

```
.
├── README.md                 start, budowanie, wgrywanie
├── HARDWARE.md               obsługiwane płytki i to, czym firmware na nich steruje
├── CHANGELOG.md              historia zmian; pierwszy nagłówek to wersja firmware
├── platformio.ini            sekcje wspólne (chip_common, esp32s3_base, esp32_classic_base), środowiska native;
│                             środowiska płytek są w src/bsp/boards/*/board.ini
├── assets/fonts/             źródła czcionek (Montserrat, DejaVu Sans, FontAwesome) i ich licencje
├── assets/skins/             tekstury skórek SmartPanelu (CC0) i gotowe tła 800×480
├── assets/gen/               źródła obrazu partycji assets (bitmapy czcionek OLED, JPEG skórek); generowane, w repo
├── docs/                     dokumentacja; targets.md (cele kompilacji), boards/<płytka>.md (uwagi do płytek)
├── include/                  lv_conf.h, lv_port_mem_pool.h; gen/ = nagłówki generowane przy kompilacji (poza repo)
├── lib/                      logika bez sprzętu, pogrupowana obszarami: lib/<obszar>/<biblioteka>/
│   ├── vendor/lua/           niezmienione źródła Lua 5.3.6
│   ├── core/                 board_spec (typy opisu płytki, walidacja, kontrole startowe, plan stosów, JSON stanu
│   │                         płytki), settings_model (settings model, settings_keys.h), core_crash_parts
│   │                         (crash escalation part lists; name kept for the espPlatform contract), core_route_count
│   │                         (HTTP route count of the image, R-3); core_seq_copy and
│   │                         core_retry_gate come from espPlatform since 0.39.0
│   ├── power/                power_policy (automat Active / ScreenOff / DeepSleep)
│   ├── ui/                   grenton_screen, status_text, screen_capture, touch_replay, frame_stats, ui_lvgl_pool,
│   │                         ui_display_state, log_repeat
│   ├── diag/                 diag_selftest_plan, diag_health_eval (/health/ready verdict), diag_oled_service_view
│   ├── assets/               asset_image (partycja assets: nagłówek, tabela wpisów, CRC32)
│   ├── clu/                  grenton_runtime (host Lua, katalog klas), clu_objects, clu_registry, clu_builtin
│   │                         (klasy wbudowane CLU_ZWAVE_2), object_table,
│   │                         grenton_task_loop, clu_emergency, clu_start, clu_number, clu_lua_compat,
│   │                         clu_lua_stack_guard, clu_volume_owner, gate_objects (obiekt CLU i Timer GATE),
│   │                         clu_gate_modbus_objects (Modbus classes of CLU_GATE_MODBUS),
│   │                         clu_gate_alarm_objects (Satel and Jablotron classes of CLU_GATE_ALARM),
│   │                         clu_gate_alarm_bridge (GATE ALARM object model to MQTT slot bridge),
│   │                         clu_bewave_map (beWave object map of GATE ALARM),
│   │                         clu_engine_core (wspólny rdzeń obu silników, bez Lua), clu_static_script
│   │                         i clu_static_engine (silnik statyczny), clu_xml_tables (tabele z XML Object Managera)
│   ├── proto/                grenton_proto (ramki, szyfrowanie, klucze, deskryptory), grenton_ip, tftp_server,
│   │                         telnet_log (port 23), telnet_shell (polecenia portu 24), modbus_rtu (master, slave,
│   │                         TCP), proto_mfs_name (MFS long file name rule)
│   ├── modules/              grenton_devices (devices.json), button_timing, din_module_filter, value_events,
│   │                         module_logic (zachowanie obiektów modułów bez Lua), modules_objects (adaptery Lua)
│   ├── smartpanel/           smartpanel_{button,page,panel,sensor,snap} (model), smartpanel_objects (klasy CLU),
│   │                         smartpanel_oled, smartpanel_ui, smartpanel_background, smartpanel_skins
│   ├── plugins/              plugins_model (pliki płytki i magistral, przydział zasobów, model PCF857x, wartość
│   │                         ADC, reguła wyjść), mqtt_model, mqtt_text, onewire_model, modbus_model,
│   │                         plugins_mqtt_slots (last received MQTT state slots of GATE ALARM)
│   └── tfbus/                tfbus_link, tfbus_guard, tfbus_stats, tfbus_status, tfbus_handoff, tfbus_smartpanel
├── scripts/
│   ├── build/                check_platform.py, platform_state.py, platform_absent.ini, project_config.py,
│   │                         features.py, build_assets.py, check_glyphs.py, stack_budget.py
│   ├── gen/                  generators: ui_fonts, clu_tables, board_docs, smartpanel_{oled_fonts,icons,skins},
│   │                         open_panel_icons, skin_textures, fault_catalog_doc
│   ├── test/                 script_selftests.sh (self-tests of checkers and generators), settings_limits.py,
│   │                         web/ (web page preview data and its checks)
│   ├── dev/                  install_ccache.sh, platform_use.sh, cloud_session_start.sh,
│   │                         preview_routes.py; provision/ (ow_calibration.py: 1-Wire correction table via the API)
│   ├── flash/                flash_mac.sh (operator flashing from the Mac)
│   └── git-hooks/            pre-commit, pre-push
├── tools/
│   ├── fw-analysis/          analysis of the original module firmware (decompile_module.sh, names.tsv)
│   ├── grenton-sim/          symulator i sonda Object Managera (Node.js)
│   ├── psram-probe/          próba PSRAM
│   ├── tfbus-master/         master TF-Bus do testów
│   └── tfbus-sniff/          decoder of stored TF-Bus captures and test-vector generator (name kept)
├── src/
│   ├── main.cpp              tylko setup()/loop() → app
│   ├── app/                  kolejność startu, pętla, stałe (app_config.h), listy dla platformy (platform_lists.h)
│   ├── assets/               partycja assets: mapowanie, kontrola, czcionki (smartpanel/), zapis obrazu (update/)
│   ├── core/                 config_store (ustawienia w NVS), board_status (file_close, uptime.h w espPlatform),
│   │                         product_switch_product.h (product id of the cross-product switch)
│   ├── bsp/                  sprzęt płytki: bsp, i2c_bus oraz po jednym sterowniku na katalog:
│   │   │                     ch422g/, gt911/, display/, onewire_bus/, pcf85063/, ds3231/, ssd1306/
│   │   └── boards/           board_select.h; katalog na płytkę (board_spec.h + board.ini): waveshare_s3_lcd43/,
│   │                         waveshare_s3_rs485can/, esp32s3_devkit/, kc868_a2v3/, kc868_a8/;
│   │                         partitions/4mb_ota.csv
│   ├── power/                zarządca zasilania (wykonuje decyzje power_policy), deep_sleep/
│   ├── net/                  część produktu w zadaniu net: connect_requests, volatile_bind, product_*.h
│   ├── web/                  API openClu, trasy produktu, pamięć haseł, zaczepy produktu
│   ├── grenton/              emulacja CLU (task.cpp, grenton.cpp, engine.h)
│   │   ├── clu/              clu_host, forget, emergency/, files/ (magazyn plików, Storage, WATCHDOG.LOG)
│   │   ├── proto/            udp/ (obsługa ramek), tcp/ (kanał TCP 2001, łącze QoS), telnet/, crypto/, keys/
│   │   ├── modules/          catalog.cpp (devices.json), names/ (nazwy elementów)
│   │   ├── script/           silnik Lua: start, load, loop, req, remote, status; clu/, modules/, shell/ (port 24),
│   │   │                     gate/ (GATE identity, Modbus RTU, Modbus TCP sockets), gate_alarm/ (GATE ALARM
│   │   │                     identity and runtime), smartpanel/; the Modbus TCP sockets (gate/gate_modbus_tcp.cpp)
│   │   │                     and the shell sendto socket (shell/shell_sendto.cpp) live here because they are Lua
│   │   │                     glue dropped together with the Lua entry (scripts/build/features.py)
│   │   ├── lite/             silnik statyczny (obrazy bez Lua)
│   │   ├── smartpanel/       SmartPanel input and state on the emulation side; smartpanel_api.h = public
│   │   │                     SmartPanel API for ui
│   │   └── internal/         wspólny stan obu silników (runtime.h)
│   ├── plugins/              wtyczki: esp32/, mqtt/, onewire/, pcf857x/, rs485/, modbus/; host/ (zadania cluplug
│   │                         i cluio, pliki wtyczek)
│   ├── tfbus/                obraz „moduł TF-Bus”: UART, zadanie, stan; smartpanel/, store/
│   ├── ui/                   LVGL: port, motyw, czcionki (fonts/); service/ (ekran serwisowy), smartpanel/
│   └── diag/                 self-test (web and screen, selftest.h), oled_service/ (OLED service view)
├── test/
│   ├── native/<obszar>/      testy logiki lib/ na komputerze (Unity), w układzie lib/<obszar>/
│   ├── board/                testy sprzętowe na płytce (Unity)
│   ├── scripts/              testy skryptów (check_symbols, verify, git_hooks i inne)
│   └── web/                  testy strony WWW; fixtures/ = przykładowe odpowiedzi API do podglądu
└── web/                      strona WWW (HTML/CSS/JS), wbudowywana w firmware po kompresji gzip
```

### Podmoduł `platform/`

```
platform/
├── platformio_common.ini     platforma PlatformIO, pakiet SDK z sumą sha256, wspólne biblioteki
├── partitions/               16mb_ota.csv, 16mb_ota_assets.csv
├── sdk/                      nadpisania sdkconfig własnego pakietu SDK
├── lib/
│   ├── core/                 log_ring, mem_registry, mem_health, psram_health, status_hold, board_base,
│   │                         crash_escalation, core_boot_mark, core_boot_wait, core_clock, core_cpu_clock,
│   │                         core_cpu_load, cpu_stats, core_fs_probe, core_fs_recovery, fs_usage, heap_page,
│   │                         core_log_tail, core_product_switch, core_rtc_time, core_rtc_pcf85063,
│   │                         core_rtc_ds3231, core_text, clu_watchdog_log, settings_contract, time_zones
│   ├── net/                  net_bind, net_uplink, net_socket_budget, net_text, net_wifi_ps, net_wifi_roam,
│   │                         net_phy, net_portal_reg, wifi_scan_list
│   ├── web/                  captive_host, web_session, stream_scan, web_load, json_stream, web_body, etag_match,
│   │                         asset_cache, web_ws_push
│   └── diag/                 diag_tfbus_analysis, diag_tfbus_monitor
├── src/
│   ├── core/                 log, supervisor/ (start, watchdog, coredump, sterta, ocena OTA, stan w RTC), fs/
│   │                         (LittleFS), psram, cpu_clock, cpu_load, mem_report, mem_steps, sockets, task_start,
│   │                         boot_marker, product_switch, build_info, log_usb
│   ├── net/                  net (zadanie net), link/ (wifi_sta, wifi_ap, wifi_roam, eth_rmii, eth_w5500,
│   │                         eth_common), internal/, startup_portal/, czas (SNTP), skan Wi-Fi
│   ├── web/                  serwer HTTP, logowanie, OTA, wysyłka odpowiedzi, WebSocket, trasy wspólne
│   └── diag/                 tfbus_rx
├── scripts/
│   ├── build/                zaczepy PlatformIO i kontrole: board_features, check_secrets, version_info, embed_web,
│   │                         copy_bins, bin_layout, check_targets, check_symbols, check_complexity,
│   │                         stack_frame_check, verify_sdk, ccache_setup, build_all.sh, build_sdk.sh
│   ├── flash/                flash.py, ota_upload.py, coredump.py
│   ├── test/                 pokrycie testami
│   └── web/                  web_preview.py, web_shots.py
├── web/                      platform.css i js/{util,shell,log,ota,memory,push}.js
├── fixture/                  najmniejszy produkt do testów platformy
├── test/                     testy bibliotek platformy
└── docs/                     contract.md (co dostarcza produkt), sdk-build.md, mobile-ui.md
```

Emulacja CLU jest w `src/grenton/` (zadanie `clu`), jej logika bez sprzętu w `lib/clu/`, `lib/proto/`, `lib/modules/`
i `lib/smartpanel/`. Wtyczki są w `src/plugins/` (zadania `cluplug` i `cluio`).

## Wspólne drzewo `platform/`

`platform/` jest podmodułem git z repozytorium espPlatform. Urządzenie zgłasza tylko commit openClu, który przez
wskaźnik podmodułu wyznacza wersję platformy. Zmiany w drzewie wprowadza się wyłącznie w repozytorium platformy.

W platformie są: wiersze platformy PlatformIO i pakietu SDK (`platform/platformio_common.ini`, czytane tu jako
`${platform_common.*}`), zapis `platform_commit` w zestawie wersji i jego `target.json` oraz odmowa nadpisania
zestawu zbudowanego z innego commita (`platform/scripts/build/bin_layout.py`, `copy_bins.py`).

W produkcie zostaje to, co musi działać także bez drzewa:

- `scripts/build/check_platform.py` – pierwszy skrypt każdego środowiska. Zatrzymuje kompilację, gdy `platform/` jest
  puste (komunikat `check_platform:`), a w środowiskach firmware także przy zmianach w drzewie i przy zestawie wersji
  z innego commita. Logika jest w `scripts/build/platform_state.py`. Plik `scripts/build/platform_absent.ini` podaje
  wartości `[platform_common]`, żeby PlatformIO mogło wczytać projekt i dojść do tego skryptu, gdy brakuje
  `platform/platformio_common.ini`.
- Punkty, które produkt dostarcza platformie: `src/web/ota_product.h` (zaczepy OTA, teksty odmów `web::kOtaTexts`),
  tabela sekcji i sekcje strony WWW dla powłoki `platform/web/js/shell.js` (`platform/docs/contract.md`, rozdział 12).
  `web/style.css` zawiera tylko komponenty produktu.

Kod wspólny: `platform/lib/{core,net,web}`, `platform/src/{core,net,web}`, analiza i odbiornik TF-Bus
(`platform/lib/diag/diag_tfbus_analysis`, `platform/src/diag/tfbus_rx`; niełączone z żadnym obrazem openClu, obraz
modułu TF-Bus używa tylko `tfbus_hold.h`), `platform/web/js/{util,shell,log,ota,memory,push}.js`,
`platform/partitions/16mb_ota*.csv`, `platform/sdk`, `platform/scripts/{build,test,flash,web}`,
`platform/platformio_common.ini`.

Shared helpers of espPlatform 0.39.0 (contract section 30) replace the product copies: UTF-8 checks of MQTT texts
(`core_text`), hex digits, digit strings and the Lua blank set (`core_text`), wrapping millisecond compares
(`ms_clock::reached`), the NVS handle and namespace erase (`core_nvs`), the security headers of the screen preview,
the temp-file replace of the CLU store and the GATE ALARM map (`file_replace`) and the CRC-32 of the CLU storage and
object settings (`core_crc`). Kept in the product because they differ: IPv4 words in host order (first octet in the
high byte) and parsers that accept leading zeros, cuts of possibly invalid UTF-8 seen by the CLU or the screen, the
asset image CRC (table, speed), blank sets other than the ASCII one, unsigned age checks.

W produkcie zostają: `lib/core/{board_spec,crash_parts,settings_model}`,
`src/core/{config_store,board_status}.*`, `src/net/{volatile_bind,connect_requests,product_*}.*`, pliki `src/web`
produktu oraz `scripts/build/{project_config,features,build_assets,check_glyphs,stack_budget}.py`.

Korzenie dołączania nagłówków to `-I src`, potem `-I platform/src`. Kod `core` platformy dołącza
`app/platform_lists.h` i `app/app_config.h` produktu. Źródła firmware platformy wchodzą przez
`project_config.EXTRA_SRC_FILTER`, a strona WWW przez `project_config.WEB_DIRS`. Testy Pythona z `platform/`
uruchamia się jako `python3 platform/scripts/build/test_x.py`, nie przez `-m unittest <ścieżka>`, bo ta forma
nazywa pakiet `platform`.

`platform/` jest osobnym projektem PlatformIO: `platform/platformio.ini` ma środowiska `native` i `native_cov`.
Testy bibliotek drzewa są w `platform/test/native/{core,net,web}`. W `test/native` produktu zostają zestawy, które
używają list, opisów płytek albo ustawień openClu, w tym `test_crash_escalation`, `test_board_base`
i `test_settings_contract`. `platform/fixture` to najmniejszy produkt: własna płytka, ustawienia, listy, zaczepy
i `scripts/build/project_config.py`. `platform/docs/contract.md` określa, co dostarcza produkt. `check_targets.py`
uruchamia `platform/scripts/build/check_platform_clean.py`.

PlatformIO szuka bibliotek tylko po nagłówkach z `src/` i `include/` i nie przeszukuje ścieżek `-I`. Biblioteki
osiągane wyłącznie przez nagłówek z `platform/src` są więc wymienione w `lib_deps` w
`platform/platformio_common.ini` (po nazwie z ich `library.json`). Nowe dołączenie biblioteki w takim nagłówku
wymaga dopisania jej do tej listy.

## Obszary funkcjonalne

Ta sama nazwa obszaru obowiązuje dla katalogu bibliotek (`lib/<obszar>/`) i testów (`test/native/<obszar>/`).
Każda biblioteka leży w `lib/<obszar>/<biblioteka>/` i ma `library.json` (`srcDir` i `includeDir` = `src`).
PlatformIO widzi tylko bezpośrednie podkatalogi magazynu bibliotek, dlatego `platformio.ini` ustawia
`lib_dir = lib/vendor` i wymienia każdy obszar w `lib_extra_dirs` sekcji `[env]`. Nazwy bibliotek są unikalne między
obszarami (żaden `#include` nie podaje obszaru). Nowe biblioteki nazywa się `<obszar>_<funkcja>`.

| Obszar | Zakres | Gdzie |
|---|---|---|
| core | dziennik, nadzór, model ustawień i NVS, informacje o kompilacji, system plików, rejestr pamięci, opis płytki | `lib/core/`, `platform/lib/core/` |
| power | reguły i zarządca zasilania | `lib/power/` |
| net | łącze (Wi-Fi, Ethernet), punkt dostępowy, tryb serwisowy, SNTP, adres IP, skan sieci | `lib/net/`, `platform/lib/net/` |
| web | HTTP server, API, OTA, login, page (shared); product routes, health verdict caller, plugin JSON, board page in `src/web/` | `platform/lib/web/`, `src/web/` |
| ui | LVGL service screen, theme, fonts, screen capture, touch replay, frame statistics, display state (`ui_display_state`), repeated-log filter (`log_repeat`), LVGL pool | `lib/ui/` |
| diag | self-test plan, /health/ready verdict (`diag_health_eval`), OLED service view (`diag_oled_service_view`) | `lib/diag/` |
| assets | partycja assets | `lib/assets/` |
| clu | środowisko Lua, katalog klas, obiekty CLU, pamięć obiektów, pętla zadania, tryb awaryjny, silnik statyczny, wspólny rdzeń silników, zestaw klas CLU_ZWAVE_2 (`clu_builtin`), klasy Modbus GATE MODBUS (`clu_gate_modbus_objects`); GATE ALARM: see its own row | `lib/clu/` |
| proto | ramki UDP, szyfrowanie i klucze, deskryptory, nadanie IP, TFTP, telnet 23 i 24, Modbus | `lib/proto/` |
| modules | emulacja modułów TF-Bus i 1-Wire: lista modułów, DIN8, porty wartości, czasy przycisków | `lib/modules/` |
| smartpanel | `SMART_PANEL_FM_4`: obiekty, model, migawka, renderer OLED, skórki, tło | `lib/smartpanel/` |
| plugins | wtyczki: konfiguracja płytki i magistral, ESP32, MQTT, 1-Wire, PCF857x i własne I2C, RS485, kanały Modbus | `lib/plugins/` |
| tfbus | openClu jako jeden moduł TF-Bus: ramki, reguły łącza, strażnik nadawania, statystyki, stan, model `SMART_PANEL_FM_4` | `lib/tfbus/` |
| GATE ALARM (split) | clu = object model: `clu_gate_alarm_objects` (Satel classes, Jablotron stubs), `clu_bewave_map`, `clu_gate_alarm_bridge`; plugins = MQTT transport: `plugins_mqtt_slots` | `lib/clu/`, `lib/plugins/` |
| vendor | niezmieniony kod obcy (Lua 5.3.6) | `lib/vendor/` |

Wspólne `support/` i `fixtures/` testów natywnych leżą bezpośrednio w `test/native/`.

## Warstwy i zależności

```
           app  (start order, loop)
            │
   ┌──────┬──────┬───────┬───────┬───────┬─────────┬─────────┬───────┬────────┐
   ui    web    net    power    diag   grenton   plugins   tfbus   assets      feature modules
   │      │      │       │       │       │         │         │       │
   └──────┴──────┴───────┴───┬───┴───────┴─────────┴─────────┴───────┘
                core  (log, supervisor, config_store)            shared services
                 │
                bsp   (board, i2c_bus, onewire_bus; ch422g, gt911, display only on a board with a screen)   hardware
                 │
                lib/  (pure logic, no Arduino/IDF)
```

Rules:

- dependencies go only downwards; `bsp` does not know `ui`, `core` does not know the feature modules,
- `bsp` and `core` read tuning values `cfg::` from `app/app_config.h` (the single tuning source): `bsp`
  in `bsp.cpp`, `i2c_bus.cpp`, `display/display.h`; `core` in `config_store.cpp` (settings lock wait); both are
  recorded in the file headers,
- allowed upward calls of `power` (it carries out the sleep decision): `ui::set_active()`, `ui::stop_display()`,
  `net::shutdown()`, `plugins::shutdown()`, `net::set_power_save()`,
- sideways calls between feature modules, only through public headers: `grenton` → `plugins`
  (`plugins::gate_take*` in GATE ALARM, `plugins::gate_session` in GATE MODBUS), `plugins` → `grenton`
  (`grenton::post_port_*`), `grenton` → `ui` (`ui::background_status()`), `ui` → `grenton`
  (`grenton/smartpanel/smartpanel_api.h`), `grenton` → `power_manager::set_grenton_inhibit`, `ui` →
  `power_manager::note_activity`, `plugins` → `power_manager::backlight_channel_update`; `web` calls the API of the
  modules it controls,
- each feature has one public header `<feature>.h`; allowed extra public headers: `grenton` (`screen_input.h`,
  `engine.h`, `smartpanel/smartpanel_api.h`, `smartpanel/smartpanel_status.h`), `assets` (`assets_status.h`,
  `assets_update.h`), `diag` (`selftest.h`, `oled_service/oled_service.h`),
- logic that can be separated from the hardware goes to `lib/` and has native tests.

## Zegar procesora

Zegar procesora zmienia tylko `cpu_clock::set` z platformy (zarządzanie energią ESP-IDF). `check_targets.py`
odrzuca każdy inny sposób. Reguły openClu (`power_manager`, `lib/power/power_policy`):

- ekran włączony albo ładowanie skryptu: zegar z ustawienia `cpu_clock` (`80`, `160`, `240` albo `auto` 80–240 MHz;
  domyślnie `240`, czyli zegar startowy SDK),
- ekran wygaszony: oszczędniejszy z dwóch – ustawienie albo `auto` (kolejność 80 < auto < 160 < 240), bez lekkiego
  uśpienia,
- płytki bez ekranu zostają w stanie aktywnym, więc pracują z zegarem z ustawienia,
- zmianę ustawienia pętla aplikacji stosuje od razu, bez restartu.

Tryb `auto` nie jest używany przy aktywnym zegarze pikseli: sterownik RGB trzyma tylko blokadę lekkiego uśpienia,
więc zegar mógłby spaść w czasie wypełniania buforów odbijających. Nie zmierzono tego.

## Rdzenie i zadania

Priorytety i rdzenie pochodzą z `src/app/app_config.h`, rozmiary stosów z tabeli `board::kStacks` w `board_spec.h`
płytki. Stosy leżą w PSRAM tylko tam, gdzie ustawia to `kPlacement.psram_stacks` (płytki z ESP32-S3). O tym, które
zadania istnieją, decyduje klasa obrazu.

### Obraz pełny

Tabela dla `waveshare-s3-lcd43-n16r8`. DevKitC, RS485-CAN i KC868-A2v3 mają to samo bez zadania `ui`.

| Zadanie | Rdzeń | Priorytet | Stos | Rola |
|---|---|---|---|---|
| `ui` | 1 | 4 | 9216 B, wewnętrzny | LVGL, dotyk, ekrany; tylko płytki z ekranem |
| `loopTask` (w nadzorze `app`) | 1 | 1 | 8192 B, wewnętrzny | pętla aplikacji: zasilanie, nadzór; na KC868-A2v3 także ekran OLED |
| `net` | 0 | 3 | 6144 B, wewnętrzny | łącze, punkt dostępowy, tryb serwisowy, SNTP, zlecenia `connect()` |
| `clu` | 0 z ekranem, 1 bez | 2 | 24576 B, PSRAM | emulacja CLU: UDP, TFTP, silnik Lua |
| `cluplug` | 0 | 6 (długie prace 1) | 6144 B, PSRAM | wtyczki szybkie: piny ESP32, ADC, podświetlenie, PCF857x i własne I2C; zapis plików wtyczek |
| `cluio` | 0 | 1 | 6144 B, PSRAM | wtyczki wolne: MQTT, 1-Wire, RS485, kanały Modbus |
| `mqttio` | 0 | 1 | 6144 B, PSRAM | tylko obraz modułu TF-Bus (od 1.23.0): sesja z brokerem MQTT dla powiadomień (`plugins/mqtt/notify_link.cpp`), bez `connect()` na stosie (Z-878) |
| `logcon` (w nadzorze `log`) | 0 | 1 | 4096 B, PSRAM | konsola dziennika; tylko gdy płytka ma konsolę |
| `httpd` | 0 | 5 | 8192 B, wewnętrzny | serwer WWW, API, OTA, WebSocket |
| `mqtt_task` | dowolny | 1 | 6144 B, wewnętrzny | klient esp-mqtt, gdy MQTT działa; bez watchdoga |
| `tiT` (system) | 0 | 18 | 4096 B | lwIP |
| `esp_timer` (system) | 0 | – | 8192 B | pomiar obciążenia procesora, raport pamięci |
| `sys_evt` (system) | – | – | 2048 B | pętla zdarzeń ESP-IDF |
| `arduino_events` (system) | – | – | 4096 B | zdarzenia sieciowe Arduino |
| IDLE0, IDLE1 | 0, 1 | 0 | – | wykrywają zagłodzenie rdzenia |

Uzupełnienia do tabeli:

- **`loopTask` na KC868-A2v3.** Ekran serwisowy SSD1306 (funkcja `oled_service`) odświeża się raz na sekundę przez
  pierwsze 5 minut po starcie i przez 5 minut po naciśnięciu przycisku S2. Ramka idzie na I2C tylko po zmianie
  (około 25 ms), potem ekran gaśnie. Etap nadzoru: `oled`.
- **`cluplug`.** Przebieg co 10 ms w siatce ticków, w każdym przebiegu próbka każdego pinu wejściowego. Priorytet 6
  jest wyższy niż `httpd`. Odczyt i zapis plików, konfiguracja ze strony, start, stop i skan I2C oraz start zadania
  biegną z priorytetem 1 (`plugins/host/long_work.h`).
- **`cluio`.** MQTT (zdarzenia, wejścia, wyjścia, cykl życia klienta), 1-Wire (jedna operacja magistrali na obieg na
  sterowniku RMT, etap `cluio_onewire`), RS485 i Modbus RTU (najwyżej jedno nieblokujące wywołanie UART na magistralę
  na obieg, etap `cluio_rs485`), kanały Modbus (najwyżej jedno żądanie na magistralę na obieg, etap `cluio_modbus`).
- **`mqtt_task`.** Tworzy je `esp_mqtt_client_start()`. Jego funkcja obsługi tylko kolejkuje zdarzenia.
- **`logcon`.** Wysyła dziennik na konsolę płytki `board::kConsole`: UART0 na płytkach, których opis ma piny konsoli,
  albo natywny port USB-Serial-JTAG na płytce z funkcją `usb_console` (KC868-A2v3; `platform/src/core/log_usb.cpp`,
  zapisy nieblokujące, wiersze bez podłączonego komputera są pomijane i liczone). Płytka bez konsoli nie ma tego
  zadania ani kodu konsoli; dziennik na stronie WWW, telnet 23 i `/api/logs` czytają bufor dziennika bezpośrednio.
  Zadanie samo uruchamia konsolę, więc przerwanie sterownika działa na rdzeniu 0.
- **`httpd`.** Z funkcją `ws_push` obsługuje też każdą ramkę WebSocket: uzgodnienie, ramki klienta i wysyłkę stanu.
  Watchdog obejmuje pojedyncze długie zapytania, nie całe zadanie.
- **`portal`.** Zadanie rejestracji w startupPortal (rdzeń 0, priorytet 1, 4096 B wewnętrzne) istnieje wyłącznie
  w kompilacji prywatnej z `PLATFORM_STARTUP_PORTAL=1`. W publicznym obrazie go nie ma.

### Obraz LITE

`kc868a8-n4`: bez PSRAM i ekranu, wszystkie stosy wewnętrzne.

| Zadanie | Rdzeń | Priorytet | Stos |
|---|---|---|---|
| `loopTask` | 1 | 1 | 4096 B |
| `net` | 0 | 3 | 6144 B |
| `clu` (silnik statyczny, bez Lua) | 1 | 2 | 20480 B |
| `cluplug` | 0 | 6 / 1 | 6144 B |
| `cluio` | 0 | 1 | 6144 B |
| `logcon` | 0 | 1 | 3072 B |
| `httpd` (bez `ws_push`) | 0 | 5 | 6144 B |
| `mqtt_task` | dowolny | 1 | 4096 B |
| `arduino_events` | – | – | 2048 B |

### Obraz „moduł TF-Bus”

Środowisko `waveshare-s3-rs485can-n16r8-tfbus`. Nie ma emulacji CLU, więc nie ma zadań
`clu`, `cluplug`, `cluio` ani `mqtt_task`.

| Zadanie | Rdzeń | Priorytet | Stos | Uwagi |
|---|---|---|---|---|
| `ui` | 1 | 4 | 9216 B | tylko Touch-LCD-4.3 |
| `loopTask` | 1 | 1 | 8192 B | zapisuje do NVS kopię pamięci flash SmartPanelu (etap `tfb_store`) |
| `net` | 0 | 3 | 6144 B | |
| `logcon` | 0 | 1 | 4096 B, PSRAM | |
| `httpd` | 0 | 5 | 8192 B | |
| `tfbus` | 1 | 12 | 4096 B, wewnętrzny | UART i łącze TF-Bus |

Zadanie `tfbus` instaluje UART magistrali na rdzeniu 1 (przerwanie działa tam samo), czeka na kolejce zdarzeń UART
do najbliższego terminu łącza (najwyżej 100 ms, `kTfbusEventWaitMs`), przekazuje bajty do łącza TF-Bus i modelu
modułu, wysyła ich ramki przez strażnika nadawania i co 250 ms (`kTfbusPublishMs`) publikuje migawkę stanu
w podwójnym buforze, tak że `httpd` nigdy nie sięga do jego stanu. Etapy nadzoru: `tfb_rx`, `tfb_tx`, `tfb_idle`.
Jest jedynym czytelnikiem i pisarzem UART magistrali i jedynym zadaniem, które dotyka modelu.

### Reguły wspólne

**Próbkowanie pinów.** Każdy pin wejściowy GPIO (kanały ESP32 z filtrem modułu albo bez, porty ekspanderów PCF857x)
jest próbkowany co 10 ms na każdej płytce (limit `pin_sample_ms` w `board_spec.h`, `cfg::kPinSampleMs`). Robi to
przebieg `cluplug` (`lib/plugins/plugins_model`, `pin_clock`). Filtry Inertion modułów liczą okna w siatce 10 ms
(`lib/modules/din_module_filter`, `grid_window`). Spóźniony przebieg bierze próbkę od razu. Opóźnienie do 3 okresów
(`cfg::kPinSampleLateTolerance`, najwyżej 40 ms między odczytami) jest normalne. Dłuższa przerwa jest liczona raz
(`/api/status`, `plugins.sampler.missed`) i zapisywana w dzienniku.

**Miejsca w nadzorze.** Lista `PLATFORM_TASKS` (`src/app/platform_lists.h`) ma dziewięć pozycji: App, Ui, Net,
Grenton (zadanie `clu`), Log, CluPlug, CluIo, Tfbus, Portal. Zapis awarii w pamięci RTC ma dziesięć miejsc na zadania
(`kMaxTasks` 10, wersja układu 10). Etap `services` oznacza w pętli aplikacji start wtyczek i emulacji CLU, więc
zawieszenie w tym miejscu jest zgłaszane jako `services`. Etap `admin_migrate` obejmuje zamianę jawnego hasła
administratora na skrót (po wczytaniu ustawień, przed serwerem WWW).

**Rdzenie.** Na płytce z ekranem interfejs ma najwyższy priorytet aplikacyjny na rdzeniu 1, a cały ruch sieciowy
jest na rdzeniu 0, więc obciążenie sieci nie spowalnia reakcji na dotyk. LVGL musi działać na tym samym rdzeniu co
inicjalizacja ekranu RGB (przerwanie sterownika). Bez ekranu nie ma zadania `ui`, a `clu` działa na rdzeniu 1.

Rdzeń 1 obsługuje też przerwanie buforów odbijających RGB, które ma znacznie mniej niż milisekundę zapasu na
uzupełnienie. Praca okresowa, która maskuje przerwania (sekcje krytyczne jądra, długie przejścia po stercie), nie
należy do rdzenia 1. Dlatego pomiar obciążenia procesora (`uxTaskGetSystemState()`) działa co 2 s w zadaniu
`esp_timer` na rdzeniu 0 (`platform/src/core/cpu_load`). Tam też powstaje startowy raport pamięci
(`platform/src/core/mem_report`); etap startu czeka na niego do 200 ms.

## Komunikacja między zadaniami

### Warstwa łącza sieciowego

openClu ma jedno łącze do sieci, tak jak CLU ma jeden interfejs: stację Wi-Fi na płytkach z Wi-Fi, Ethernet na
płytkach z Ethernetem. W `platform/src/net/link/` jest jeden sterownik na łącze (`link.h`: `init`, `start`, `stop`,
`deinit`, `poll`, `netif`): `wifi_sta.cpp`, `wifi_ap.cpp` oraz sterownik układu Ethernet – `eth_rmii.cpp` (RMII,
KC868-A8) albo `eth_w5500.cpp` (W5500 na SPI, funkcja `eth_spi`, KC868-A2v3), oba na wspólnym `eth_common.cpp`.
Start sterownika Ethernet jest ponawiany 3 razy co 5 s, potem zgłaszany jest błąd `phy_not_found`.

Decyzje są czystą logiką w `platform/lib/net/net_uplink` (`Planner`): które łącze jest używane (`net_uplink`;
`auto` rozstrzygane raz przy starcie), kiedy działa punkt dostępowy konfiguracji (`ap_mode`) i kiedy przy starcie
włącza się tryb serwisowy. Zadanie `net` ustawia interfejs łącza jako trasę domyślną
(`esp_netif_set_default_netif`). `net::Status` zawiera `uplink`, `uplink_up`, `service_mode` i `links[]`.
Powiązania adresu z polecenia `ipconfig` portu 24 i ramka `req_set_clu_ip` działają na interfejsie łącza.

Płytka z Ethernetem używa wyłącznie Ethernetu (`board_model::net_offer`). Obie takie płytki są budowane bez Wi-Fi,
więc nie mają punktu dostępowego. Tryb serwisowy (`ap_mode` = `service`, odstępstwo A-61): przy ustawieniach
fabrycznych i braku adresu IPv4 z Ethernetu 60 s po starcie `loopTask` nie uruchamia emulacji CLU, wtyczek ani MQTT
(`step_services_start` w `app.cpp`), a płytka dalej czeka na adres z DHCP. Zapisanie ustawień sieci restartuje
openClu.

Punkt dostępowy konfiguracji jest zawsze otwarty (`ap_secret()` w `src/net/product_net.h` zwraca pusty tekst).
W trybie `fallback` działa, dopóki nie ma hasła administratora, i wyłącza się `cfg::kApShutdownGraceMs` (120 s) po
tym, jak hasło jest ustawione i łącze działa. Podłączony klient nie przedłuża tego czasu.

Reguła: interfejsów API Wi-Fi, Ethernetu i esp_netif używa tylko zadanie `net`. Funkcje zwrotne sterowników
ustawiają wyłącznie zmienne atomowe.

### Punkt dostępowy konfiguracji i kreator sieci (1.17.0)

Przed startem punktu dostępowego zadanie `net` skanuje kanały i wybiera najmniej zajęty z 1, 6 i 11
(`cfg::kApChannelSurvey`); ten skan wypełnia mapę punktów dostępowych w PSRAM (`cfg::kApMapSize`, 0 na płytce bez
PSRAM), z której w czasie pracy punktu dostępowego odpowiada `/api/wifi/scan`. Kreator sieci (espPlatform, trasy
`/api/wifi/setup`, tylko na płytce z Wi-Fi) prowadzi próbę połączenia w zadaniu `net`; po udanej próbie pętla
aplikacji (`web::wifi_setup_step()`) zleca zadaniu `httpd` zapis przez `web::wifi_setup_commit()` →
`config_store::store_wifi_setup()` (sieć, hasło, tryb adresu `clu`, bez powiadamiania słuchaczy, bo zadanie `net`
już używa tych danych), potem restart `wifi_setup`. Statystyka klientów punktu dostępowego co
`cfg::kApStatsPeriodMs` trafia do dziennika.

### Ponowne łączenie Wi-Fi

Automatyczne ponowne łączenie Arduino jest wyłączone (`cfg::kWifiReconnectByScan`). Po utracie łącza, nieudanej
próbie albo próbie bez połączenia po `cfg::kWifiConnectTimeoutMs` (20 s) zadanie `net` skanuje wszystkie kanały
w poszukiwaniu skonfigurowanego SSID i łączy się z najsilniejszym punktem dostępowym o pasującym zabezpieczeniu,
podając BSSID i kanał (`platform/src/net/link/wifi_roam.cpp`, decyzje w `platform/lib/net/net_wifi_roam`). Pierwszy
skan następuje od razu po utracie łącza. Po niepowodzeniach odstęp wynosi `cfg::kWifiReconnectBackoffMs` (5 s)
i podwaja się do `cfg::kWifiRetryPeriodMs` (60 s). Skanu nie ma, gdy klient korzysta z punktu dostępowego albo
trwa skan ze strony ustawień. Roaming (`cfg::kWifiRoamEnabled`) jest wyłączony. Czasy skanu: 100 ms najkrótszego
pobytu na kanale i 30 ms powrotu na kanał własny (`cfg::kWifiScanActiveMinMs`, `cfg::kWifiScanHomeDwellMs`). Skan
zajmuje zadaniu `net` około 1,6 s (13 kanałów, najwyżej 120 ms na kanał).

### Rejestracja w startupPortal

Kod w `platform/src/net/startup_portal/` i `platform/lib/net/net_portal_reg` jest włączany tylko w kompilacji
prywatnej z `PLATFORM_STARTUP_PORTAL`. W publicznym obrazie nie ma grupy ustawień `portal_*`, pól w `/api/status`,
części strony, wiersza na ekranie ani gniazda portalu (`cfg::kPortalSockets` = 0).

Gdy funkcja jest włączona, zadanie `net` prowadzi harmonogram rejestracji (`portal_reg::Scheduler`), a każdą
wymianę przekazuje zadaniu `portal` jako jedno zlecenie przez atomową fazę w SRAM (Idle → Queued → Done → Idle).
Wynik odbiera przy następnym przebiegu migawki. Czeka tylko zadanie `portal`; zadanie `net`, Object Manager,
port 24, MQTT, serwer WWW, emulacja CLU i ekran nie czekają na hosta portalu.

### Fault notifier (1.23.0)

The shared espPlatform notifier (`platform/docs/contract.md` §31) on every class except LITE (feature `notify`,
operator 2026-11-25: its worst-case internal RAM peak, about 50 KB, does not fit the about 54 KB free; figures in
`test/native/diag/test_notify_limits`). Files: `src/notify/notify_product.h` (product data: image catalogue from
`src/diag/board_catalog.h`, Polish texts, keys, routes, paths, board limits), `src/notify/notify_glue.{h,cpp}`
(`collect()` copies the fault snapshot into a heap block and converts it with `faults::to_notify()` of
`lib/diag/diag_faults`; `zone_rule()` reads the stored time zone after a time settings change; `clock_set()`; the
thin start and health calls), the runtime and routes in `platform/src/notify/` and `platform/src/web/api_notify.cpp`.
`notify_glue::start()` loads the settings in `setup()` after the file system, before the plugins and the tfbus task.
Owner task: `cluio` (core 0, priority 1; PSRAM stack on S3: no TCP `connect()` there, esp-mqtt connects in its own
internal-stack `mqtt_task`; LittleFS writes of the state file are allowed). Both MQTT session users (`mqtt_plugin.cpp`
on full images, `mqtt_gate.cpp` on gatealarm) call `notify_port::pass()` at the end of every step, also while MQTT is
off (`mqtt_enabled` false: warning `mqttOff`); the pass is marked with the watchdog stage `notify_pass`.
`src/notify/notify_port.cpp` (features.py entry `notify_mqtt`) holds the `notify::Port` over the plugin client and
the pass: it takes a waiting answer (`notify::on_answer`), after every connect and every settings generation change
brings the answer subscription in step (`mqtt_model::subscription_action`: subscribe, unsubscribe + subscribe or
unsubscribe, QoS 1, before any notifier message), then calls `notify::pass(port, nullptr, mqtt_enabled, connected)`.
MQTT client additions (`plugins/mqtt/mqtt_client`): `publish_qos1()` returns the esp-mqtt message id; the handler
stores the id of every `MQTT_EVENT_PUBLISHED` in a PUBACK ring of `cfg::kMqttAckSlots` (8) atomic ids in internal RAM
(`mqtt_model::AckSet`, writer client task, reader cluio, store/load only), read by `acked()`; a message on the answer
topic is copied, before the gatealarm data sink and the event queue, into a one-message answer slot of
`cfg::kNotifyAnswerMax` (400 B, PSRAM first, allocated in `start()`, freed in `stop()`) under a mutex the handler only
tries (0 ticks); a full slot, a busy lock, a longer or split answer is dropped and counted (`dropped_answers()`).
Without the feature
directories and the libraries `notify_api`, `notify_service`, `notify_transport`, `notify_https` are left out
(`scripts/build/features.py`, `lib_ignore`) and the page scripts are not embedded.

Data flow (1.24.0): the app loop writes the fault snapshot (`src/diag/faults.h`, every `cfg::kFaultsPeriodMs`) →
the notifier pass in the owner task calls `notify_glue::collect()` (snapshot copy → `notify::Fault` list) → the
policy of `platform/lib/notify/notify_policy` (selection, allowed hours, gather window, repeat, daily caps, length
budget) → the MQTT port (`notify_port.cpp`, QoS 1 on `<prefix>/notify`, optional answer on `<prefix>/notify/result`)
→ the broker. Owner task per class: `cluio` on full and gatealarm images, `mqttio` on the TF-Bus module image (its
own broker session for notifications only, `plugins/mqtt/notify_link.cpp`, 1.23.0). Page (1.24.0): the shared
`js/notify_view.js` and `js/notify_page.js` of espPlatform draw section „Powiadomienia”; `web/js/notify_help.js`
mounts it, adds the field help and the navigation badge; the overview shows `/api/status` → `notifyWarnings` as one
attention line. LITE: none of this is in the image (no routes, files, task work or page scripts).

### Pozostałe reguły

- **LVGL wyłącznie w zadaniu `ui`.** Inne moduły nie dotykają obiektów LVGL.
- **Migawki stanu.** Moduł trzyma stan pod muteksem i udostępnia kopię (`net::status()`,
  `power_manager::status()`, `config_store::get()`). Interfejs odczytuje je raz na sekundę.
- **Zdarzenia.** Zmienne atomowe (`ui::ota_progress()`, `power_manager::note_activity()`) albo flagi przetwarzane
  we własnym rytmie zadania (`net::request_reconnect()`).
- **Ekran serwisowy.** Zakładka stanu CLU czyta `grenton::status()` (blokada z limitem czasu; pusta kopia po
  przekroczeniu limitu nie zastępuje pokazanej) i liczy nieprawidłowości tak samo jak strona Przegląd
  (`lib/ui/grenton_screen`). Secret Key bierze z kopii ustawień. Ekran ma zakładki Start, CLU, Diagnostyka i System.
  Diagnostyka zawiera autotest oraz testy kolorów i dotyku, System – tryb adresu IP i restart. Wygaszanie ekranu
  i głębokie uśpienie ustawia się na stronie WWW.
- **Wejścia modułów.** Zasilają je wyłącznie wtyczki (`grenton::post_port_input()` z zadania `cluplug`).
- **Zmiany ustawień.** `config_store` powiadamia słuchaczy bitami grup (`kChangedNetwork`, `kChangedPower`, …).
  Słuchacz tylko ustawia flagę, a pracę wykonuje własne zadanie.
- **Wspólny sprzęt.** Magistrala I2C płytki ma jeden muteks (`i2c_bus`). Kolejność blokad `ch422g` → `i2c_bus` jest
  stała (CH422G jest tylko na Waveshare Touch-LCD-4.3). Każda własna magistrala I2C wtyczki PCF857x (`own_i2c`,
  Arduino `Wire`/`Wire1`) ma własny muteks z limitem czasu. Magistrale RS485 mają jedną blokadę
  (`cfg::kRs485LockWaitMs`). Opis: `docs/clu-plugins.md`.

### Porty wartości

Porty liczbowe z listy modułów (`ANALOG_DIN` ain/aout, port `temp` czujnika 1-Wire) mają rodzaj wartości, jednostkę
i zakres (`devices::value_info`). Obiekty Lua tych portów są we wtyczce `value_io` (zadanie `clu`); logika ich pól
jest w `lib/modules/value_events`. Zmiana AnalogOUT trafia przez wstrzykniętą funkcję zwrotną do
`internal::update_output_level()` i dalej do migawki wyjść portów (pod `port_outputs_mu`).

Źródłem danych są wtyczki z zadania `cluio`: `grenton::post_port_value()` (kolejka w PSRAM) →
`step_drain_port_value` w silniku → `internal::take_value_report()` (oznacza port jako zgłoszony przez
`devices::set_value_reported` i wybiera odbiorcę) → `apply_analog_input`, `apply_one_wire_report` albo
`smartpanel::set_sensor_value` (porty `temp` i `light` SmartPanelu). Przekroczenie czasu źródła zgłasza „brak
danych”. Porty bez danych są wymienione w `/api/status` (`grenton::copy_value_port_issues`, zadanie `httpd`, ten
sam muteks).

Wtyczka 1-Wire jest źródłem dla obiektów `ONEW_SENSOR`: ta sama kolejka niesie odczyty, odłączenie zgubionego
czujnika i jego tożsamość. Sterownik RMT to `src/bsp/onewire_bus/onewire_bus.{h,cpp}` (nadajnik z otwartym drenem
i odbiornik na tym samym pinie, bez DMA i bez wyłączania przerwań).

### Pętla zadania `clu`

Jeden przebieg (`src/grenton/task.cpp`, `task()`) woła nazwane kroki w tej kolejności: `step_udp_socket`,
`step_feed_and_mark`, `step_apply_configs`, `step_poll_devices`, `step_handle_operator_requests`,
`step_read_retry`, `step_note_ip`, `step_send_discovery`, `step_send_refresh_modules`, `step_send_refresh_config`,
`step_set_clu_ip_bind`, `step_tftp_socket`, `step_drain_sockets`, `step_config_json`, `step_telnet`,
`step_watchdog_log`, potem kroki silnika przez fasadę `engine::` (`step_port_io`, `step_gate`, `step`,
`send_client_reports`, `step_persist`), dalej `step_tftp_tick_and_close`, `step_report_sockets`,
`engine::step_logs`, `step_publish_status` i `step_compute_delay_and_sleep`. Opróżnianie kolejek portów i postęp
skryptu należą do silnika (`src/grenton/script/loop.cpp` albo `src/grenton/lite/loop.cpp`).

Decyzje bez sprzętu (opóźnienie pętli, priorytet zleceń użytkownika, czasy discovery i odświeżania, odstęp zapisu
ustawień) są w `lib/clu/grenton_task_loop` z testem `test_grenton_task_loop`. Regułę zamknięcia TFTP wyznacza
`tftp::close_due()`.

### Telnet

**Port 23** (strumień dziennika CLU, tylko zadanie `clu`): `step_telnet` woła `telnet_step()`
(`src/grenton/proto/telnet/telnet_server.cpp`), które tylko przesuwa bajty przez nieblokujące gniazda lwIP.
Nasłuch jest otwarty tylko wtedy, gdy logowanie telnet jest włączone i nie ma podłączonego klienta, tak jak w CLU
(odstępstwo A-62), więc drugi klient dostaje odmowę (`telnetlog::accept_decision`). Sesja (`telnetlog::Nvt`,
`lib/proto/telnet_log/src/telnet_nvt.cpp`) wysyła oferty opcji CLU, koduje wpisy dziennika tak jak urządzenie
telnet CLU (CR LF, CR NUL, 0xFF i bajty 8-bitowe według opcji BINARY), odpowiada na negocjację i echo oraz
przekazuje wiersze powłoki dziennika. Po wierszu przy wyłączonym logowaniu serwer wysyła tekst zamknięcia
i zamyka połączenie. Kolejka dziennika (`telnetlog::Queue`) trzyma filtry poziomów, flagę logowania telnet
(wymuszoną w trybie awaryjnym), datę i okno przepełnienia. Dane wyjściowe czekają w `Workspace::telnet_out`
(PSRAM).

**Port 24** (powłoka serwisowa CLU): `src/grenton/script/shell/telnet_shell_server.cpp` z poleceniami
z `lib/proto/telnet_shell` i ich źródłem danych `shell_provider.cpp`. Jest budowany tylko z Lua; cienki nagłówek
to `src/grenton/proto/telnet/telnet_shell_server.h`.

### Ramki protokołu CLU

**UDP, port 1234** (wyłącznie zadanie `clu`): `handle_udp()` (`src/grenton/proto/udp/dispatch.cpp`) sprawdza, czy
emulacja działa, otwiera datagram kluczem projektu albo urządzenia, odrzuca ramkę zabronioną w bieżącej fazie
klucza albo oznaczoną jako pomijana i przez tabelę „rodzaj ramki → obsługa” przekazuje ją jednej funkcji
(`frame_handlers.h`): ramki sesji (`session_frames.cpp`), discovery, klucz i `refresh_modules` (`key_frames.cpp`),
TFTP i reset (`tftp_frames.cpp`), `set_clu_ip` (`set_clu_ip.cpp`) oraz `req:` (`src/grenton/script/req.cpp`).
Odpowiedzi odroczone (discovery, `refresh_modules`) wysyła pętla zadania (`deferred_replies.cpp`), a odroczone
`req:` – sloty `deferred_req`. Decyzje bez sprzętu są w `lib/proto/grenton_proto/src/udp_dispatch.h` z testem
`test_udp_dispatch`.

**Kanał ramek TCP 2001 i łącze QoS** (tylko zadanie `clu`): `src/grenton/proto/tcp/` – nasłuch i sloty klientów
(`listener.cpp`), wychodzące łącze QoS (`qos_link.cpp`) oraz wspólny odczyt ramek i nieblokująca wysyłka
(`tcp_io.cpp`). Ramka trafia do `handle_frame()` tak jak datagram. Stan połączenia jest brany z PSRAM przy
otwarciu i zwalniany przy zamknięciu, bufory ramek tylko na czas obsługi. Pętla śpi w `select()` na gniazdach UDP,
TFTP i TCP. Plan gniazd lwIP: `docs/odstepstwa.md`, I-21. Decyzje: `lib/proto/grenton_proto/src/tcp_channel.h`
(`test_tcp_channel`).

## Obraz ekranu dla strony WWW

Strona pokazuje to, co ekran openClu wyświetla w danej chwili, wyłącznie na żądanie użytkownika (przyciski „Pokaż
ekran” i „Zapisz PNG”), bez samoczynnego odświeżania. Droga obrazu: `ui` (ramka) → `httpd` (pakowanie do migawki,
potem wysyłka) → przeglądarka (rozpakowanie, PNG). Format opisuje `docs/api.md` (`GET /api/screen`).

- **Dlaczego migawka.** Surowa ramka ma 750 KB, a Wi-Fi openClu przenosi około 100 KB/s. Ramka jest więc czytana
  tylko podczas szybkiego pakowania do migawki w PSRAM, a wolna wysyłka idzie już z migawki.
- **Rysowanie.** `setup_render_mode()` w `ui/ui.cpp` ustawia tryb PARTIAL: jedna ramka ekranu i dwa bufory
  rysowania w PSRAM po `cfg::kUiPartialBufLines` (24) wiersze. LVGL rysuje unieważnione obszary porcjami,
  a `flush_partial_cb` od razu kopiuje każdą porcję do pokazywanej ramki (`display::draw()`, bez czekania na
  synchronizację pionową). Ostatnia porcja odświeżenia zwiększa licznik klatek `ui::frame_seq()`, widoczny
  w `/api/status` jako `display.frame`.
- **Zgłoszenie.** Funkcja obsługi w `httpd` woła `ui::capture_begin()`: zmienna atomowa stanu w SRAM przechodzi
  `Idle → Requested` (compare-exchange; drugi transfer dostaje „zajęte”). Zadanie `ui` na początku obiegu pętli
  przypina ramkę (`Pinned`) z jej numerem. Działa to też przy wygaszonym ekranie, bo pętla `ui` dalej odpytuje
  dotyk. Funkcja czeka na przypięcie najwyżej `cfg::kScreenPinWaitMs`.
- **Pakowanie.** Ramka jest czytana plasterkami po `cfg::kScreenEncodeLines` (2) wiersze z pauzą
  `cfg::kScreenEncodePauseMs` (6 ms) po każdym: 240 plasterków, około 1,45 s. Większe plasterki czytane bez pauz
  konkurowały z uzupełnianiem buforów odbijających LCD o jedną magistralę PSRAM i obraz skakał. Każdy plasterek
  jest zmniejszany o połowę (średnia 2 × 2 na kanał, `downscale_2x2()`), a potem pakowany bezstratnym kodem
  długości serii (`lib/ui/screen_capture`, `rle_encode()`). Obraz ma 400 × 240 i strona go powiększa. Płaski ekran
  LVGL to długie serie jednego koloru: wiersz jednego koloru zajmuje 4 bajty, a cały ekran zwykle kilkadziesiąt KB.
  Migawka mieści najgorszy przypadek (szum) i miejsce na plasterek (`half_snapshot_bytes()`, sprawdzane przy
  kompilacji względem `cfg::kScreenSnapshotMaxBytes`). Jest przydzielana w PSRAM przy pierwszym obrazie i zostaje.
  Używa jej tylko zadanie `httpd`, które obsługuje zapytania po kolei.
- **Przypięcie na plasterek.** Wstrzymanie całej ramki zamroziłoby ekran na czas pakowania, więc przypięcie
  obejmuje jeden plasterek. `ui::capture_slice_begin()` ustawia flagę plasterka i rezygnuje, gdy zadanie `ui`
  zapowiedziało rysowanie. Zadanie `ui` zapowiada rysowanie, zanim sprawdzi flagę (uzgodnienie Dekkera na dwóch
  zmiennych atomowych w SRAM), i pomija jeden obieg pętli, gdy plasterek jest otwarty (decyzje
  `screen_capture::slice_start`, `pin_step`). Rysowanie czeka więc tylko na odczyt plasterka, łącznie najwyżej
  `cfg::kUiFrameHoldMaxMs`. Obraz może łączyć dwa kolejne stany ekranu, ale żaden plasterek nie jest porwany.
  Numer klatki i ETag są z początku przechwytywania.
- **Kontrola spójności.** Po każdym plasterku funkcja sprawdza stan jak przy odczycie seqlocka: odczyt, bariera,
  odczyt stanu. Gdy stan nie jest już `Pinned`, odpowiada `503` i nic nie wysyła. `ui::capture_end()` (także na
  każdej ścieżce błędu) przywraca `Idle` jeszcze przed wysyłką.
- **Wysyłka.** Nagłówek i kod idą z migawki porcjami `cfg::kScreenSendChunkBytes` (`httpd_resp_send_chunk`, limit
  każdej porcji `cfg::kHttpSendTimeoutS`), z karmieniem watchdoga zapytania (`WdtRequestGuard`) po każdej porcji
  i limitem całości `cfg::kScreenSendMaxMs`. Atrapa do sprawdzenia: `scripts/test/web/web_screen_check.py`.
- **Blokady.** Nie ma muteksów, tylko zmienne atomowe w SRAM (compare-exchange nie działa na PSRAM). Logika
  (nagłówek, kod długości serii, plan porcji, ETag, `If-None-Match`, stan ekranu, decyzja o wstrzymaniu klatki)
  jest w `lib/ui/screen_capture` z testami natywnymi.
- **Stan ekranu.** `display.state`: `none` na płytce bez ekranu, `ok` albo `failed`, gdy sterownik ekranu lub
  zadanie `ui` nie działa (także w trybie awaryjnym).

## Kolejność startu

Kolejność w `app::setup()` (`src/app/app.cpp`). Każdy krok jest wierszem zestawienia pamięci startu
(`mem_steps`, `/api/memory`, `boot_steps`).

1. `supervisor::watch_early_setup()` – pierwsze wywołanie. Uzbraja watchdog zadań na 60 s, więc zawieszenie przed
   `early_init()` resetuje płytkę. W obrazie modułu TF-Bus zaraz potem wczesne ustawienie linii magistrali.
2. Na płytce z PSRAM `heap_caps_malloc_extmem_enable(cfg::kMallocExtmemThreshold)`: zwykłe `malloc` i `new` powyżej
   progu idą najpierw do PSRAM.
3. `mem_registry::init()`, `mem_steps::init()`, `applog::init()` – bufor dziennika w PSRAM (w pamięci wewnętrznej,
   gdy PSRAM nie ma bloku). Koniec dziennika z poprzedniego uruchomienia, zachowany w pamięci RTC przy restarcie
   programowym, jest odtwarzany jako wiersze „previous boot:” (`platform/lib/core/core_log_tail`).
4. `board_status::init()` – kontrole pamięci flash, partycji i PSRAM względem wariantu, przed dotknięciem zrzutu
   pamięci i LittleFS.
5. `supervisor::early_init()` – analiza poprzedniego resetu, licznik awarii, decyzja eskalacji awarii dla tego
   uruchomienia. Zaraz potem start konsoli dziennika (zadanie `logcon`).
6. `config_store::init()` – ustawienia z NVS albo domyślne (po dwóch awariach w czasie startu domyślne, bez czytania
   NVS), potem `cpu_load::init()` i zamiana jawnego hasła administratora na skrót (etap `admin_migrate`).
7. `power_manager::init()` – przyczyna wybudzenia (zwalnia GPIO4 z domeny RTC).
8. `bsp::init()` – I2C → CH422G → LCD → GT911 (bez LCD i dotyku, gdy eskalacja awarii wyłączyła interfejs), potem
   `assets::init()`: mapowanie i kontrola partycji `assets`, przekazanie czcionek rendererowi OLED.
9. `ui::start()` – LVGL i zadanie `ui` (tylko z ekranem; pomijane, gdy eskalacja wyłączyła interfejs).
10. `core_fs::init()` – LittleFS: partycja `storage` pod `/fs`, katalogi `/a`, `/m` i `/plugins` (`cfg::kFsDirs`).
    Nieudane montowanie formatuje tylko partycję pustą albo uszkodzoną (brak nazwy littlefs w blokach 0 i 1,
    `platform/lib/core/core_fs_recovery`). Każdy inny błąd zostawia ją niezamontowaną (`device.storage_fault`),
    a openClu działa dalej bez plików. Istnienie i rozmiar plików pochodzą ze `stat()`
    (`platform/lib/core/core_fs_probe`), nigdy z otwarcia pliku.
11. `product_switch::check()` – po aktualizacji z innego produktu platformy kasuje jego przestrzenie NVS i pliki
    oraz zapisuje identyfikator produktu `panel` w przestrzeni NVS `plat_id`. Przy aktualizacji w obrębie openClu
    niczego nie zmienia.
12. `boot_marker::check()` – czyta znacznik w NVS (przestrzeń `panel_boot`) i plik `/boot.mark`
    (`platform/lib/core/core_boot_mark`); wykrywa skasowany NVS przy istniejących plikach.
13. `start_bus_listeners()` – w obrazie modułu TF-Bus `tfbus::start()`.
14. `net::start()` – synchronicznie stos TCP/IP (`Network.begin()`), potem zadanie `net`. `web::start()` dopiero na
    gotowym stosie (gniazdo przed `tcpip_init()` kończy się asercją lwIP).
15. `supervisor::setup_done()` – watchdog zadań 10 s, początek oceny nowego firmware; potem
    `boot_marker::mark_started()`.

Wtyczki i emulację CLU uruchamia już pętla `loop()`: najpierw `plugins::start()` (zadania `cluplug` i `cluio`),
a gdy skończą start (najwyżej `cfg::kGrentonAfterPluginsMaxMs`, 3 s) i łącze sieciowe (Wi-Fi albo LAN) ma adres
(najwyżej `cfg::kGrentonNetWaitMaxMs`, 30 s od startu wtyczek; decyzja operatora z 2026-11-17) – `grenton::start()`.
Bez sieci po 30 s emulacja startuje mimo to. Emulacja czeka też, aż zadanie `net` rozstrzygnie tryb serwisowy (na
płytkach bez Ethernetu od razu); w trybie serwisowym nie startuje.
Każdą z tych części eskalacja awarii może pominąć. Według niej serwer WWW rejestruje tylko trasy ratunkowe albo
nie startuje, a sieć działa na ustawieniach fabrycznych albo tylko jako punkt dostępowy.

## Niezawodność

| Mechanizm | Działanie |
|---|---|
| Watchdog zadań (TWDT, 10 s, panic) | zadania `app`, `ui`, `net`, `clu`, `cluplug`, `cluio`, `log`, `tfbus`, `portal` (te, które istnieją w obrazie) oraz IDLE0/1; każde długie zapytanie HTTP jako osobny „użytkownik” |
| Watchdog wczesnego startu | 60 s od `watch_early_setup()` do `setup_done()` |
| Watchdog przerwań | systemowy (300 ms) |
| Ślady w pamięci RTC | etap i czas ostatniego karmienia każdego zadania; po resecie wiadomo, które zadanie utknęło i gdzie |
| Tryb awaryjny | 4 awarie z rzędu → bez LCD i interfejsu; sieć, strona WWW i OTA działają (jeden z przypadków eskalacji awarii) |
| Eskalacja awarii | zadanie, które zawiodło, jest nazywane i liczone na część; 2 awarie jednej części ją wyłączają; tryb ratunkowy po 8 awariach albo 6 restartach z przyczyną błędu z rzędu |
| Ponowienie | część wyłączona przez eskalację jest próbowana ponownie po 30 min stabilnej pracy (`kCrashRetryDelayMs`); `/api/status` podaje `retry_in_s` |
| Wycofanie OTA | nowy obraz ma stan „do weryfikacji”. Potwierdzenie wymaga 60 s pracy, karmienia watchdoga przez wszystkie nadzorowane zadania i udanej lokalnej próby serwera WWW w ostatnich 15 s (`kOtaWebAliveMs`). Bez potwierdzenia do 5 min (`kOtaValidateDeadlineMs`) openClu wraca do poprzedniej wersji |
| Pamięć | pamięć wewnętrzna poniżej progu przez 5 min → kontrolowany restart |
| Zrzut pamięci | zapis w pamięci flash po panic albo watchdogu, pobieranie przez stronę WWW |
| Wysyłka odpowiedzi | każda odpowiedź WWW idzie przez jedną ograniczoną wysyłkę (`platform/src/web/reply_send.cpp`): klient albo łącze, które przez `cfg::kHttpSendTimeoutS` nic nie odbiera, traci odpowiedź i sesję. Watchdog zapytania jest karmiony przy rozpoczęciu wysyłki i przy odebraniu bajtów, nigdy w czasie czekania |
| Sieć | utrata łącza (Wi-Fi albo Ethernetu) nie restartuje openClu; ponawianie co 60 s; punkt dostępowy według `ap_mode`: `fallback` (płytki z Wi-Fi), `service` (płytki z Ethernetem, A-61), `off` |

### Eskalacja awarii

Zasada: openClu nigdy nie resetuje się w pętli. Logika decyzji jest w `platform/lib/core/crash_escalation` (testy
natywne), wykonują ją `platform/src/core/supervisor/` i kod startu. Opis mechanizmu jest też
w `docs/stack-audit.md`.

- **Winowajca.** Po resecie watchdoga zadań – nazwa, którą złapało przerwanie watchdoga. Po panic – zadanie
  z podsumowania zrzutu pamięci (`esp_core_dump_get_summary`, `exc_task`). Ostatnie słowo obrazu zrzutu (jego
  CRC32) jest trzymane w nagłówku RTC: ta sama suma przy następnej awarii oznacza stary zrzut i nieznane zadanie.
- **Zadanie → część** (`lib/core/core_crash_parts`): `clu`, `tfbus` → Grenton; `cluplug`, `cluio`, `mqtt_task` →
  wtyczki; `ui` → interfejs; `httpd` i użytkownicy `http_*` → WWW; `net`, `portal`, `tiT`, `sys_evt`, `wifi`,
  `arduino_events` → sieć; `loopTask` przed `setup_done()` → start; wszystko inne → nieznana.
- **Nagłówek RTC** (chroniony CRC, `kVersion` 10): `crash_streak`, `crash_by[część]`, `sw_restart_streak`
  (planowane restarty `heap_low` i `lua_panic`, liczone na część nieznaną i Grenton), `level`, `in_setup`,
  `last_dump_crc`. Kasują go: nowy firmware (SHA pliku ELF), przycisk reset, włączenie zasilania
  i `cfg::kCrashStreakResetAfterMs` (10 min) stabilnej pracy. Suma zrzutu zostaje do włączenia zasilania.
- **Decyzja** (progi `cfg::kCrashPartThreshold` 2, `kCrashWebOffThreshold` 4, `kSafeModeCrashThreshold` 4,
  `kCrashRescueThreshold` 8, `kSwRestartRescueThreshold` 6):
  - Grenton, wtyczki albo interfejs są wyłączane po 2 własnych awariach;
  - interfejs jest wyłączany po dowolnych 4 awariach z rzędu;
  - WWW przechodzi w tryb `minimal` po 2 awariach, a po 4 jest wyłączany i zostaje sam punkt dostępowy;
  - sieć przechodzi w `factory_ap` po 2 awariach;
  - ustawienia są brane z wartości domyślnych po 2 awariach w czasie startu;
  - tryb ratunkowy po 8 awariach albo 6 restartach z przyczyną błędu z rzędu: Grenton, wtyczki i interfejs
    wyłączone, WWW `minimal`, sieć `factory_ap`, a `restart_now` i `restart_later` odrzucają każdą przyczynę poza
    `user`, `ota` i `ota_rollback` (odmowa jest zapisywana raz na przyczynę i liczona na stronie Przegląd).
- **Wykonanie.** `app::setup()` i `step_services_start()` (`supervisor::disabled()`), `config_store::init()`
  (`settings_defaults()`), zadanie `net` (`net_mode()`: fabryczne pola sieci i żądanie punktu dostępowego albo
  działania `net_uplink::ap_only`) oraz rejestracja tras WWW (`web_mode()`,
  `crash_escalation::web_route_allowed`). Stan widać w `/api/status` (`device.safe_mode`), na stronie Przegląd i na
  ekranie serwisowym w wierszu „Tryb awaryjny”.
- **Lua.** Korutyna zadania i argumenty zdarzenia są przygotowywane pod `lua_pcall`. Bez pamięci Lua zdarzenie jest
  odrzucane i liczone (`clu.events_no_memory`). `lua_atpanic` zapisuje tekst i restartuje z przyczyną `lua_panic`,
  więc powtarzający się panic wyłącza Grenton.
- **Czego nie obejmuje.** Awarii (nie zawieszenia) przed `supervisor::early_init()`: rejestru pamięci, dziennika,
  kontroli płytki w `setup()` i konstruktorów statycznych. Zawieszenie w tym miejscu resetuje watchdog wczesnego
  startu.

### Listy, dane i zaczepy produktu

Wspólny kod nadzoru i gniazd rozwija listy, które dostarcza produkt, każdą w całości, w
`src/app/platform_lists.h`: zadania z priorytetem, etapy, przyczyny restartu z klasą eskalacji i usługi gniazd
z planowanym maksimum (typy wyliczeniowe w `core/supervisor_lists.h` i `core/sockets.h`). `lib/core/core_crash_parts`
(części, tabela zadań, co można pominąć, restarty błędu produktu) jest dołączane po nazwie przez
`crash_escalation`. Nie ma listy bazowej i listy produktu, bo numery są trzymane w pamięci RTC, a wartości bazowe
i produktowe się przeplatają. `test_platform_lists` zawiera dosłowną tabelę numerów i nazw. `RtcDiag::crash_by`
jest dopełniane (`crash_escalation::padded_slots`), więc produkt mający do siedmiu części ma ten sam układ.

Kod wspólny czyta fakty produktu jako dane i woła działania produktu przy łączeniu, nigdy przez tabelę ustawianą
w czasie działania. Zaczep potrzebny przed `setup()` działa, a brakujący jest błędem łączenia.

- **Dane** w `src/app/app_config.h`: `cfg::kFsDirs`, `cfg::kBootMarkNvsNamespace`, `cfg::kBootMarkFsPath`,
  `cfg::kRtcDiagMagic` (różne dla produktów: przyczyna restartu w nagłówku RTC jest czytana przed sprawdzeniem
  skrótu obrazu). `lib/core/core_crash_parts` wymienia też trasy minimalnego trybu WWW.
- **Zaczepy czasu łączenia**: `platform/src/web/hooks.h` deklaruje `upload_progress`, `upload_finished`,
  `upload_inhibit_sleep`, `memory_extra_pool`, `memory_extra_objects`, a `src/web/product_hooks.cpp` je definiuje.
  `web::register_all_routes` (`src/web/routes_product.cpp`) rejestruje każdą trasę w kolejności produktu,
  `src/web/routes_product.h` zawiera `kRouteCount`, a `platform/src/web/routes.h` trasy wspólne dla produktów.
  `api_openclu_system.cpp` obsługuje `/api/power` i `/api/selftest`, `platform/src/web/api_system.cpp` resztę.
- **Logowanie.** Wspólne logowanie sesyjne platformy (`platform/src/web/auth.{h,cpp}`, logika
  w `platform/lib/web/web_session`) definiuje `require_auth`, `require_everyday`, `require_session_read`,
  `has_session` i pięć tras: `/api/auth`, `/api/setup`, `/api/login`, `/api/logout`, `/api/password`. openClu
  dostarcza tylko `src/web/auth_store.cpp`: `web::auth_backend()` (skrót PBKDF2 `admin_hash` w zapisie ustawień
  przez `config_store`; decyzje odczytu i zapisu w `lib/core/settings_model`, `settings_admin.h`), puste
  `web::auth_extra()` i `web::migrate_admin_password()`. Przywrócenie hasła z kopii ustawień:
  `src/web/api_config.cpp` przez `web::replace_password_hash()`.
- **Nagłówki produktu o stałych nazwach**: `src/web/ota_product.h` (`ota_hook_chunk` na odebraną porcję,
  `ota_hook_accept` raz po kontroli płytki, przed zakończeniem obrazu; w openClu puste) i `src/net/product_net.h`
  (`kWifiModeUnused`, `ap_secret`, `kApSecretBytes`, `admin_set`, `portal_discovery_host`).
- **Rozszerzenia zadania `net`**: `src/net/product_state.h` zawiera pola produktu w stanie zadania
  (`Ctx::product`), zaczepy `volatile_step`, `volatile_reapply`, `volatile_drop`, `volatile_active`,
  `om_bind_covers_saved`, `volatile_unbound`, `net_task_wait`, `product_status_fill` oraz stałe
  `kPhyPeriodicRead` i `kNetShutdown`. `src/net/product_status.h` zawiera pola produktu w `net::Status`.
  Implementacja openClu jest w `src/net/volatile_bind.cpp` i `src/net/connect_requests.cpp`.
- **Funkcje płytki.** Kod wspólny czyta tylko siedem pól `board_model::PlatformFeatures`. Pozostałe odpowiedzi to
  stałe produktu albo zaczepy inline: stałe sieci powyżej, `cfg::kTaskUiBuilt`, `cfg::kTaskTfbusBuilt`,
  `src/web/memory_product.h` (`memory_moved_rodata_bytes`, `memory_fill_partition`, `memory_extra_flash`: partycja
  assets w `GET /api/memory`).
- **Kontrakt ustawień.** Produkt zachowuje nazwy `settings::Settings`, `settings_model.h` i `core/config_store.h`.
  `settings_contract::PlatformSettings` (`platform/lib/core/settings_contract`) sprawdza przy kompilacji
  w `platform/src/net/internal/state.h` pola sieci, czasu, portalu i MQTT razem z funkcjami
  `settings::parse_ipv4`, `effective_ip` i `copy_network_fields`. Pola tekstowe są tablicami `char`. Ze strony
  magazynu wymagane są `config_store::get`, `get_into`, `factory_network_into`, `loaded_from_nvs`, `add_listener`
  i bity zmian `kChangedNetwork`, `kChangedIpOnly`, `kChangedTime`, `kChangedPortal`, `kChangedMqtt`,
  `kChangedAuth`.
- **Wsparcie płytki używane przez kod wspólny**: `bsp/board.h`, a z `bsp/bsp.h` tylko
  `bsp::status().rtc_time_set` i `bsp::rtc_store_now()`.
- `supervisor::register_phase_handler()` rejestruje funkcję zamykającą fazę restartu. Woła ją `early_init()`
  i zgłasza niepowodzenie; produkt może ją zawołać wcześniej z konstruktora statycznego.

## Pamięć

Liczby dotyczą płytki Waveshare Touch-LCD-4.3 (8 MB PSRAM, ekran RGB). Bez ekranu nie ma ramki, buforów rysowania
ani buforów odbijających. Płytki z ESP32-S3 muszą mieć PSRAM: sterta Lua jest wyłącznie w PSRAM. KC868-A8 (obraz
LITE) nie ma PSRAM, Lua ani ekranu i wszystko trzyma w pamięci wewnętrznej. Bloki obiektów, które z braku PSRAM
trafiają do pamięci wewnętrznej, zatrzymują się na rezerwie płytki `script_reserve_internal`
(`board_model::internal_grant`), więc sieć zachowuje swoją pamięć.

- **PSRAM (8 MB, 80 MHz)**: jedna ramka LCD (750 KB), dwa bufory rysowania LVGL po 24 wiersze (2 × 38 400 B),
  obiekty LVGL (własna pula `cfg::kLvglPool*`), bufor dziennika (1000 wpisów, około 216 KB), duże bufory (zwykłe
  `malloc` powyżej 1 KB). `platform/src/core/psram` trzyma bufory robocze i dokumenty JSON w PSRAM.
- **Pamięć wewnętrzna**: bufory odbijające LCD (2 × 32 KB, DMA), bufor OTA, porcja zrzutu pamięci, stosy zadań
  `ui`, `net`, `loopTask`, `mqtt_task` i `httpd`, Wi-Fi, zmienne atomowe współdzielone między zadaniami.

### Rozmieszczenie

| Co | Gdzie w kodzie |
|---|---|
| Stosy `clu` (24 KB), `cluio` (6 KB), `cluplug` (6 KB) i `logcon` (4 KB) w PSRAM | `cfg::TaskSpec::psram_stack`, `platform/src/core/task_start` (`xTaskCreatePinnedToCoreWithCaps`) |
| Zwykłe `malloc` i `new` powyżej 1 KB najpierw z PSRAM | `heap_caps_malloc_extmem_enable(cfg::kMallocExtmemThreshold)`, początek `setup()` |
| Bufor nadawczy UART0 1024 B | `platform/src/core/log.cpp` |
| Tabela stanu zadań pomiaru obciążenia i tabela klas katalogu Lua w PSRAM, przydzielane raz | `platform/src/core/cpu_load`, `class_catalog` |

**Bez mapowania pamięci flash na stosie w PSRAM.** Gdy ESP-IDF mapuje flash (`esp_partition_mmap`, odczyt otadata
w `esp_ota_get_state_partition`, weryfikacja obrazu OTA i listy partycji, odczyty zrzutu pamięci), pamięć
podręczna i PSRAM są wyłączone, a zadanie ze stosem w PSRAM trafia na asercję
`esp_task_stack_is_sane_cache_disabled()`. Odczyty i zapisy przez sterownik flash (LittleFS, NVS,
`esp_partition_read`) nie mapują i działają na stosach w PSRAM. Dlatego stos `httpd` jest wewnętrzny na każdej
płytce (`StackPlan::httpd_psram` = false), a wywołania mapujące zostają w kodzie działającym na stosach
wewnętrznych: `setup()` i pętla aplikacji, `ui`, `httpd`. `platform/scripts/build/check_targets.py` zgłasza błąd,
gdy funkcja mapująca jest wołana spoza dozwolonej listy plików albo gdy płytka ustawia `httpd_psram`.

**Bez aktywnego otwierania TCP na stosie w PSRAM.** Przy `CONFIG_LWIP_TCPIP_CORE_LOCKING` wywołanie `connect()`
(także wewnątrz `esp_http_client_open` i esp-tls) wykonuje `tcp_connect` w zadaniu wołającym, a zaczep numeru
sekwencji ESP-IDF `lwip_hook_tcp_isn` ma asercję `!esp_ptr_external_ram(esp_cpu_get_sp())`: firmware się
zatrzymuje. Otwarcie bierne jest bezpieczne (numer sekwencji przyjętego połączenia liczy zadanie tcpip). Każde
zadanie, które otwiera połączenie TCP, ma więc stos wewnętrzny: `portal` i `mqtt_task`. Zadania ze stosem w PSRAM
przekazują swoje `connect()` zadaniu `net`: łącze QoS (`src/grenton/proto/tcp/qos_link.cpp`) i klient Modbus TCP
(`src/grenton/script/gate/gate_modbus_tcp.cpp`) tworzą nieblokujące gniazdo w zadaniu `clu`, zlecają połączenie
przez `net::request_connect()`, śledzą je przez `net::connect_progress()`, a potem obserwują samo gniazdo.

**Zlecenia `connect()` dla zadania `net`.** `src/net/connect_requests.cpp` (API w `connect_requests.h`) używa
slotów z `platform/lib/net/net_connect_queue` (espPlatform 0.39.0; `cfg::kNetConnectQueueMax` = 6: łącze QoS, po jednym
na gniazdo klienta
Modbus TCP i jeden trzymany przez zlecenie zwolnione w trakcie łączenia). Slot to jedno słowo atomowe (generacja
i stan: Free → Filling → Queued → Running → Started/Failed → Free; Queued → Free i Running → Abandoned przy
zwolnieniu), statyczne w pamięci wewnętrznej. `request_connect()` budzi zadanie `net` powiadomieniem; między
przebiegami co 250 ms zadanie śpi na tym powiadomieniu i od razu wykonuje każde zlecone `connect()`. Gniazdo
zostaje własnością zlecającego, ale dopóki zlecenie trwa, zamyka je on tylko wtedy, gdy `connect_release()` zwróci
true. Gniazdo zlecenia zwolnionego w trakcie `connect()` zamyka zadanie `net`. Reguła: w `src/` tylko
`src/net/connect_requests.cpp` woła `connect()` na gnieździe; `check_targets.py` odrzuca każde inne wywołanie.

**W pamięci wewnętrznej zostają:** stosy `ui` (zadanie ekranu RGB), `net` (zadanie API Wi-Fi), `loopTask`
i `httpd`; `mqtt_task` (konfiguracja esp-mqtt w tym SDK nie pozwala wskazać pamięci dla zadania); obiekt `Runtime`
emulacji (zawiera bufory `StaticSemaphore_t` i `StaticQueue_t` oraz zmienne atomowe z operacjami
odczyt-modyfikacja-zapis, które nie mogą być w PSRAM); wynik skanu sieci; każdy muteks.

Kopia ustawień w `config_store` jest blokiem sterty: `init()` przydziela ją raz, najpierw z PSRAM, a z pamięci
wewnętrznej tylko wtedy, gdy PSRAM nie ma bloku. Bez pamięci czytelnicy dostają ustawienia domyślne firmware,
a zapis jest odrzucany. Pisarze zmieniają kopię pod muteksem ustawień z licznikiem sekwencji
(`platform/lib/core/core_seq_copy`, licznik w pamięci wewnętrznej). Czytelnik, któremu skończył się czas czekania na
blokadę, dostaje przez licznik ostatnią zatwierdzoną kopię, nigdy porwaną.

**Dlaczego stos w PSRAM jest bezpieczny dla przeniesionych zadań:**

- SDK na to pozwala (`CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM=1`).
- Zapisy do pamięci flash (NVS, LittleFS, OTA, pliki CLU) w tym SDK nie wyłączają pamięci podręcznej:
  `spi1_start`/`spi1_end` biorą tylko muteks SPI1. Sterownik flash kopiuje bufor źródłowy spoza pamięci wewnętrznej
  przez własny bufor pośredni.
- Żadne z przeniesionych zadań nie trzyma na stosie `StaticSemaphore_t`, `StaticQueue_t`, `portMUX` ani bufora DMA
  i żadne przerwanie nie czyta ani nie pisze ich stosów: bufory RMT 1-Wire są tablicami statycznymi w pamięci
  wewnętrznej, sterownik UART kopiuje wiersz do własnego bufora, lwIP kopiuje datagram do pbuf, a sprzętowe AES
  przepisuje bufory, do których jego DMA nie sięga.
- Wykrywanie przepełnienia się nie zmienia: kontrola kanarka i pułapka na końcu stosu działają dla każdego adresu.
  Zrzut pamięci zadania ze stosem w PSRAM nie był czytany na płytce.
- Koszt: stos w PSRAM jest wolniejszy (chybienia pamięci podręcznej); przeniesione zadania nie są krytyczne
  czasowo dla ekranu.
- Żadne z zadań samo się nie usuwa, więc `vTaskDeleteWithCaps()` nie jest potrzebne.

**Próg 1024 B.** Obiekty sterowników SDK, których dotykają przerwania i atomowe compare-and-swap, są mniejsze
i zostają w pamięci wewnętrznej: panel RGB 316 B, magistrala I2C master 744 B, kanał RMT 132 B, sterownik UART
124 B. Wi-Fi przydziela swoje bufory z jawnie wskazanej pamięci, a lwIP preferuje PSRAM
(`CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP`). Własne sterowniki żądają pamięci DMA i ISR jawnie.

**Pomiar.** Jeden wiersz dziennika na etap startu (`mem: <etap>: internal free … largest … min …; PSRAM free …`
i po wierszu `mem: <etap>: region …` na region sterty wewnętrznej): start, ekran, ui, koniec setup, Wi-Fi,
załadowany projekt, wtyczki, połączone MQTT (`platform/src/core/mem_report`). Strona Pamięć wymienia każdy stos
zadania z jego pamięcią i najmniejszym wolnym zapasem (`GET /api/memory` → `stacks`).

**Stan obiektów skryptu.** Komórki cech każdego obiektu z tabelą XML, teksty jego cech tekstowych i listy zdarzeń
pochodzą z jednej pary alokatorów wstrzykniętej do `lib/clu/grenton_runtime` (`set_object_allocator`). Ta sama
para obsługuje `lib/clu/object_table` (stan obiektów wartości, termostaty, kalendarze, obiekty SmartPanelu).
Firmware podaje najpierw PSRAM, a pamięć wewnętrzną tylko jako rezerwę (zapis w dzienniku raz na uruchomienie,
bajty są liczone). Komórka liczby albo flagi ma 16 B; pamięć tekstu (48 B) istnieje tylko dla cech tekstowych.
Tablice IO_MODULE_DIN_8 są wymiarowane z `board::kLimits.object_slots`. Bajty całego stanu obiektów i część
w pamięci wewnętrznej podaje `GET /api/memory` → `objects`.

### Budżet stosu

`scripts/build/stack_budget.py` liczy najgłębszą ścieżkę stosu każdego zadania z danych kompilatora, dla jednego
środowiska naraz. Najpierw zbuduj środowisko z danymi o stosie (flagi tylko w zmiennej środowiskowej), potem
uruchom skrypt z katalogu projektu zaraz po tej kompilacji:

```
PLATFORMIO_BUILD_FLAGS="-fstack-usage -fcallgraph-info=su" pio run -e <env>
python3 scripts/build/stack_budget.py --env <env>
```

Opcje: `-q` (jeden wiersz na zadanie), `--exclude-root REGEX`, `--min-margin B`. Skrypt czyta grafy wywołań `.ci`,
deasembluje prekompilowane archiwa SDK (ramki lwIP, serwera HTTP i newlib), bierze rozmiary stosów
z `app_config.h`, `kStacks` płytki i `sdkconfig.h`, po czym wypisuje dla każdego zadania stos, najgłębszą ścieżkę
i zapas oraz liczbę poziomów rekurencji Lua mieszczących się w stosie zadania `clu`. Wywołania pośrednie bez
reguły i rekurencja są w wyniku jawnymi założeniami. Kod wyjścia 1 oznacza zapas poniżej `--min-margin`
(domyślnie 0). Opis wyników: `docs/stack-audit.md`.

Kontrola złożoności: `python3 platform/scripts/build/check_complexity.py` uruchamia lizard na `src/` i `lib/` (bez
`lib/vendor/` i `*/gen/*`), wypisuje każdą funkcję powyżej limitu złożoności cyklomatycznej 18 z plikiem i linią
oraz liczbę funkcji w zakresie 15–18. Kończy się kodem 1, gdy jakaś funkcja przekracza 18. Bez lizarda
(`pip install lizard`) wypisuje „lizard not installed – skipped” i kończy się kodem 0.
`platform/scripts/build/build_all.sh` uruchamia ją raz po kompilacjach.

## Pakiet SDK

Firmware buduje się na pioarduino 55.03.38 (Arduino 3.3.8, ESP-IDF 5.5.4). Prekompilowane biblioteki ESP-IDF
pochodzą z własnego pakietu `sdk-esp32-3.3.8-h-panel.6`, przypiętego razem z sumą sha256 (`custom_sdk_sha256`)
w `platform/platformio_common.ini`. `platformio.ini` odwołuje się do niego przez `${platform_common.*}`. Skrypt
`platform/scripts/build/verify_sdk.py` sprawdza sumę sha256 pakietu przed każdą kompilacją firmware.

Pakiet to zwykłe biblioteki Arduino 3.3.8 przebudowane narzędziem esp32-arduino-lib-builder z ustawieniami
wysokiej wydajności jako nadpisaniami: wykonywanie kodu z PSRAM (`sdk/panel-sdkconfig.opi_ram`, potrzebne
ekranowi RGB przy działającym Wi-Fi), `-O2`, `CONFIG_LCD_RGB_RESTART_IN_VSYNC` wyłączone
(`sdk/panel-sdkconfig.esp32s3`) oraz limity lwIP (48 gniazd i 48 aktywnych połączeń TCP zamiast 16,
`sdk/panel-sdkconfig.<układ>`). Zachowane są tylko układy i warianty pamięci używane przez środowiska projektu
(esp32 `qio_qspi`, esp32s3 `qio_opi`); środowisko z innym układem albo wariantem nie zbuduje się.
`cfg::kLwipMaxSockets` czyta `CONFIG_LWIP_MAX_SOCKETS` z `sdkconfig.h`. Wymagane jest `lib_archive = yes`, bo
platforma 55 inaczej łączy każdy obiekt biblioteki, co dodaje Wi-Fi do płytek bez niego.

- **Przebudowa:** `platform/scripts/build/build_sdk.sh` (Docker; około 25 min). Skrypt czyta adres pakietu
  bazowego z wiersza `; sdk-base:` w `platform/platformio_common.ini`, sprawdza zbudowany `versions.txt`
  i zapisuje archiwum zip, jego sha256 oraz raport porównania z bazą (`<pakiet>.compare.txt`). Różnice nie blokują
  pakietu; ocenia się go po raporcie.
- **Nowa opcja SDK:** dopisz ją do obu plików `sdk/panel-sdkconfig.<układ>`, przebuduj pakiet, opublikuj jako nowe
  wydanie (`-panel.<n+1>`), zmień adres i sumę w `platform/platformio_common.ini`.

## Pamięć podręczna kompilacji

PlatformIO liczy sumę kontrolną ścieżek wszystkich plików źródłowych z `src/`, `include/` i `lib/vendor/`. Dodanie
albo usunięcie jednego pliku zmienia tę sumę i czyści katalog kompilacji każdego środowiska.

- **ccache.** `platform/scripts/build/ccache_setup.py` (skrypt każdego środowiska) puszcza kompilacje C, C++ i `.S`
  przez ccache, gdy go znajdzie (PATH, potem `~/.local/bin`) i gdy nie jest ustawione `CCACHE_DISABLE`. Bez ccache
  kompilacja przebiega bez zmian. Pamięć podręczna: `~/pio-build/ccache`, limit 5 GB. `scripts/dev/install_ccache.sh`
  instaluje przypiętą wersję ccache 4.12.1 w `~/.local/bin` (sprawdza SHA-256, nie wymaga uprawnień
  administratora). `build_all.sh` wypisuje trafienia i chybienia na środowisko i łącznie.
- **Flagi płytki tylko dla `src/`.** `-DOPENCLU_BOARD`, `-DOPENCLU_VARIANT` (`build_src_flags` w `board.ini`)
  i `OPENCLU_ENV` (`board_features.py`) trafiają tylko do źródeł projektu, więc obiekty frameworka, LVGL i `lib/`
  mają ten sam wiersz poleceń w każdym środowisku danego układu i trafiają w pamięć podręczną między środowiskami.
  Flagi czytane przez bibliotekę albo framework zostają w `build_flags`: `BOARD_HAS_PSRAM`, `CORE_DEBUG_LEVEL`,
  `ARDUINO_USB_CDC_ON_BOOT`, `LV_CONF_INCLUDE_SIMPLE`, `ARDUINO_NETWORK_EVENT_TASK_STACK_SIZE` oraz granice kanałów
  i magistral `*_MODEL_CHANNEL_CAP`, `BOARD_MODEL_*_CAP` (rozmiary struktur w nagłówkach `lib/plugins`).
  `check_targets.py` odrzuca trzy makra płytki w `build_flags`.
- **Co nie jest współdzielone.** LVGL jest pakietem `lib_deps` instalowanym osobno dla środowiska
  (`libdeps/<env>/lvgl`), więc jego obiekty kompilują się raz na środowisko. Obiekty `src/` różnią się między
  środowiskami przez `OPENCLU_ENV`. Dwa pliki frameworka zawierają `__DATE__`/`__TIME__` i kompilują się zawsze.
- **Ten sam obraz.** Trafienie w pamięć podręczną daje obiekt, który zapisałby kompilator: `firmware.bin` zbudowany
  z ccache i bez niego różni się tylko tekstem `__TIME__` i skrótami obrazu, które go obejmują.

## Cele kompilacji

Cele (pięć płytek: `waveshare_s3_lcd43`, `waveshare_s3_rs485can`, `esp32s3_devkit`, `kc868_a2v3`, `kc868_a8`), ich
funkcje, limity, tabele pinów i lista kontrolna dla nowej płytki są w [targets.md](targets.md). Tabele pinów
generuje `scripts/gen/board_docs.py`, a sprawdza `check_targets.py`.

### Środowiska

`platformio.ini` zawiera `[chip_common]` (platforma, SDK, wspólne flagi, biblioteki, skrypty), `[esp32s3_base]`
(moduł ESP32-S3: płytka, typ pamięci, tryb flash, `-DBOARD_HAS_PSRAM`) i `[esp32_classic_base]` (klasyczny ESP32
bez PSRAM, używany przez KC868-A8). Każdy katalog płytki `src/bsp/boards/<płytka>/` ma `board.ini` (wczytywany
przez `extra_configs`) z sekcją `[<płytka>]` (`-DOPENCLU_BOARD=<płytka>` w `build_src_flags`; flagi czytane przez
bibliotekę w `build_flags`) i środowiskami `<płytka>-<wariant>` (`-DOPENCLU_VARIANT`, rozmiar flash, rozmiar
aplikacji, tablica partycji). Niektóre płytki mają też środowisko `-ota` (wgrywanie przez API WWW) i `-test`
(testy Unity na płytce).

### Klasy obrazu

Płytka może oferować klasy `full` (emulacja CLU z silnikiem Lua), `lite` (emulacja CLU z silnikiem statycznym),
`tfbus` (openClu jako jeden moduł TF-Bus, bez emulacji CLU) i `gatealarm` (bramka alarmowa CLU_GATE_ALARM z silnikiem
Lua, bez modułów TF-Bus, od 1.20.0). Płytka bez PSRAM oferuje tylko `lite`
i `tfbus`.

Opis płytki zapisuje fakty wspólne raz (`BoardDef kBoard`: piny, funkcje, urządzenia, interfejsy sieciowe,
magistrale, warianty, RTC, `TfbusSpec kTfbus`) i jeden `ClassSpec` na klasę w `kClasses[]` z jej
`kFeatures_<klasa>`, `kLimits_<klasa>`, `kModuleTypes_<klasa>` i zestawem modułów. Każdy wariant `kVariant_<id>`
podaje swoją klasę (`Firmware::Full|Lite|Tfbus|GateAlarm`). Środowisko wybiera wariant przez `-DOPENCLU_VARIANT=<id>`,
a przez to klasę: `board_select.h` znajduje `ClassSpec` dla `kVariant.firmware` i buduje `board::kSpec`.
`board::kFeatures`, `kLimits`, `kModuleTypes` i `kModuleSet` czytają tę klasę.

`validate_board()` sprawdza reguły 1–22 dla każdej klasy oraz reguły klas:

- 23–27: jedna klasa na firmware wariantu; brak `full` ani `gatealarm` bez PSRAM; funkcje zgodne z klasą (pełny:
  `lua && clu && !tfbus_slave`; LITE: `!lua && clu && !tfbus_slave`; moduł TF-Bus: `!lua && !clu && tfbus_slave &&
  !mqtt && !ethernet && wifi`; bramka alarmowa: `lua && clu && gate_alarm`, bez `tfbus_slave`, `rs485`, `modbus`,
  `onewire`, `i2c_expander`, `adc_value`, `smartpanel`, `display`, bez typów modułów i stałego zestawu; `gate_alarm`
  tylko w tej klasie); UART, TX i RX magistrali TF-Bus; typ SmartPanel tylko z ekranem;
- 28: konsola USB tylko na ESP32-S3;
- 29: każdy moduł stałego zestawu ma nazwę.

`validate_board_stacks()` sprawdza reguły stosów dla każdej klasy.

Fakty klasy w `Features`: `clu` (emulacja CLU: `src/grenton/`, `src/plugins/`, ich API WWW i biblioteki; kod
budowany zawsze woła ją pod `if constexpr (board::kFeatures.clu)` przez cienkie nagłówki `grenton.h`
i `plugins.h`), `tfbus_slave` (`src/tfbus/`), `mqtt` (sesja brokera MQTT; kanały modułów we wpisie `mqtt_channels`, bramka
alarmowa we wpisie `gate_alarm_mqtt`). Nazwy środowisk klasy `tfbus` kończą się na
`-tfbus` (`check_targets.py`). Jest jedno: `waveshare-s3-rs485can-n16r8-tfbus` (`DIGITAL_INPUT_MINI_FM`). Kod emulacji SmartPanelu po TF-Bus
(`src/tfbus/smartpanel`, `lib/tfbus/tfbus_smartpanel`, `lib/tfbus/tfbus_handoff` i ich testy) zostaje dla przyszłej
płytki TF-Bus z ekranem; żadne środowisko go nie buduje.

Klasa `gatealarm` (funkcja `gate_alarm`, wpis `gate_alarm` w `scripts/build/features.py`): środowiska
`<płytka>-n16r8-gatealarm` (DevKitC, RS485-CAN, KC868-A2v3), wariant `n16r8_gatealarm` z faktami modułu `n16r8`.
Obraz zgłasza się jako CLU_GATE_ALARM (`grenton::kGateAlarm`, `gate_mode()` stale prawdziwe), rejestruje tylko klasy
GATE ALARM (`src/grenton/script/gate_alarm/`, `lib/clu/clu_gate_alarm_objects`) i nie buduje klas CLU, obiektów modułów
(`src/grenton/script/modules/`), SmartPanelu, Modbus, RS-485, 1-Wire, ekspanderów ani pomiaru ADC. Wspólne
zachowanie obu bramek pyta `grenton::kGateBuild`, zachowanie tylko Modbus `kGateAvailable`. Rozmiary bramki są
w bloku `GateAlarmPlan kGateAlarm` każdej specyfikacji (zera bez tej klasy, `gate_alarm_plan_ok()`). Ustawienie
`clu_identity` nie istnieje w tym obrazie (`FieldSet::identity`).

MQTT receive path of the GATE ALARM image (1.20.0, design notes 6.2, 6.4): the feature `mqtt` is on,
TLS off. The image builds the broker session of the MQTT plugin (`src/plugins/mqtt/mqtt_session.cpp`,
`mqtt_client.cpp`) and the alarm gateway (`mqtt_gate.cpp`, feature entry `gate_alarm_mqtt`, library
`lib/plugins/plugins_mqtt_slots`), not the module channels (entry `mqtt_channels`). Tasks:
- the esp-mqtt client task (`mqtt_task`) writes: its data sink copies every received message (topic up to
  `cfg::kGateAlarmTopicMax` 172 B, payload up to `cfg::kGateAlarmPayloadMax` 1024 B, retain flag) into the slot of
  its topic under one mutex (wait `cfg::kGateAlarmLockWaitMs`); a newer message overwrites an unread one (coalesced),
  an oversize or split message, a new topic with every slot taken and a missed lock are counted, never parsed there;
- the Grenton task reads: `plugins::gate_take()` takes the oldest unread slot (stage 7 parses it),
  `gate_take_snapshot_restart()` says that the gateway subscribed anew, `gate_publish_post()` queues a command into
  the outbox (`board::kGateAlarm.command_queue` entries);
- the `cluio` task owns the session: settings, client life cycle, subscriptions with QoS 1 under `<P>`
  (`system/tx`, `devices/+/tx`, `alarms/#`, `scenes/#` with scenes on), publishing of the queued commands (QoS 1,
  no retain; dropped on a disconnect), the status topic and `gate_session()` / `mqtt_status()`.
The slot store (at most `cfg::kGateAlarmSlots` 233 slots of about 1.2 KB, on demand), the outbox and the working
state are in PSRAM only while MQTT is on. Settings group `gate_alarm` (`FieldSet::gate_alarm`) only in this image;
the MQTT channel settings (`FieldSet::mqtt_channels`) not in it.

GATE ALARM runtime (1.20.0, design notes 2-5, D11, D12): the Grenton task owns the beWave mapper
(`lib/clu/clu_bewave_map`, created at the first loop pass by `src/grenton/script/gate_alarm/gate_alarm_runtime.cpp`, in
PSRAM) and the map file `/gate-alarm/map.json` (temp file + rename, written only when its content changes, counted as
a flash write; a leftover temp file is recovered at start, a damaged file is renamed to `map.bad`). Each loop pass,
before Lua runs (`engine::step_gate`): session snapshot → Link input, changed settings (listener flag), web requests,
at most `cfg::kGateAlarmSlotsPerPass` messages from the slot store, timers, commands to the outbox (a refused post
keeps the command queued), map save, status and view. The Satel objects read the mapper through the alarm port of
`lib/clu/clu_gate_alarm_bridge`. The client task fills the slots, the cluio task publishes. Shared state of the runtime
(status, JSON view of up to `cfg::kGateAlarmViewMax` B, the saved map text, the request slot) is under one mutex
(`cfg::kGateAlarmViewLockWaitMs`), never taken with another lock held; the slot store mutex of `mqtt_gate.cpp` is
taken and released inside `plugins::gate_take` / `gate_publish_post`, never while the runtime mutex is held. The web
side (forget, hub confirmation, map restore) posts one request and waits up to `cfg::kGateAlarmRequestWaitMs`.

### PSRAM

Klasa `full` wymaga PSRAM w każdym wariancie (reguła 8). Układ, który wstaje bez PSRAM, jest zgłaszany przez
kontrolę startową `psram_missing` (błąd) i skrypty się nie ładują, bo sterta Lua jest wyłącznie w PSRAM. Płytka
bez PSRAM (`!psram`) jest dozwolona tylko bez Lua, ekranu, SmartPanelu i partycji assets. W kodzie nie używa się
`#if CONFIG_SPIRAM`.

### Tablice partycji

`platform/partitions/16mb_ota_assets.csv` (Waveshare Touch-LCD-4.3), `platform/partitions/16mb_ota.csv` (pozostałe
płytki 16 MB) i `src/bsp/boards/partitions/4mb_ota.csv` (KC868-A8: dwa sloty OTA po 1 920 KB, 128 KB na pliki).

### Dane przeżywają aktualizacje

OTA i zwykła aktualizacja przez USB zmieniają tylko kod. Partycje `nvs` i `storage` zachowują miejsce i zawartość.
Zmiana układu partycji wydanego celu, która przesuwa albo zmienia rozmiar `nvs` lub `storage`, jest jednorazowym,
jawnym krokiem: skrypt wgrywania przez USB odmawia jej, dopóki użytkownik nie poda `--move-storage` (partycja
plików; pliki są wtedy kasowane) albo `--erase-all` (wszystko). Procedurę opisują `docs/boards/<płytka>.md`
i `FLASH_USB.txt` zestawu (`custom_flash_note` w `board.ini`).

### Funkcje płytki i dane skryptów

`scripts/build/features.py` przypisuje każdej funkcji płytki jej katalogi źródeł i biblioteki. Wpisy wspólne dla
produktów (`wifi`, `ethernet`, `eth_rmii`, `eth_spi`, `usb_console`) są w
`platform/scripts/build/features_base.py`.

`scripts/build/project_config.py` zawiera to, co skrypty wiedzą o produkcie: katalog płytek i makra, bloki czytane
przez parser, klasy obrazu, drzewa źródeł (`SOURCE_ROOTS`, `LIB_ROOTS`, `INCLUDE_ROOTS`), listy dozwolonych
wyjątków `check_targets.py`, reguły symboli `check_symbols.py`, listy źródeł `version_info.py`, `json_os.py`
i `stack_frame_check.py`, reguły plików strony i ścieżki pokrycia. Skrypt wyznacza własne pliki od swojej
lokalizacji, a dane od katalogu projektu (`platform/scripts/build/project_paths.py`: zmienna `PROJECT_DIR`, inaczej
najbliższy katalog w górę ze `scripts/build/project_config.py`).

`platform/scripts/build/board_features.py` (pierwszy skrypt po kontroli platformy) czyta `kFeatures_<klasa>` klasy
wariantu środowiska z wybranego `board_spec.h`, pomija w filtrze źródeł katalogi wyłączonych funkcji i zatrzymuje
kompilację, gdy `lib_ignore` środowiska różni się od ich bibliotek (wypisuje oczekiwaną listę).

### Ekran OLED serwisowy

Funkcja `oled_service` jest tylko na KC868-A2v3 (adres `DisplayPlan::oled_addr`; `kNoDisplayLine` na pozostałych
płytkach). Obejmuje sterownik `src/bsp/ssd1306/`, obsługę w pętli aplikacji `src/diag/oled_service/`, bibliotekę
`lib/diag/diag_oled_service_view` (wiersze, układ, bajty SSD1306, okno świecenia, filtr przycisku budzenia) oraz, przez
`libs_any`, `smartpanel_oled` (jednobitowy bufor ramki, płótno, czcionki) i `grenton_screen` (liczba
nieprawidłowości CLU). To nie jest funkcja `display`: nie ma LVGL ani zadania `ui`.

### Wysyłka stanu przez WebSocket

Funkcja `ws_push` jest w każdej klasie pełnej i w klasie modułu TF-Bus; reguła 25 zabrania jej w klasie LITE.
Obejmuje wspólny `platform/src/web/ws_push.cpp`, bibliotekę `web_ws_push` i skrypty strony `js/push.js` oraz
`js/status_push.js`. Stałe openClu są w `src/web/ws_product.h`.

Pętla aplikacji decyduje, kiedy wysyłka jest należna (`web::ws_push_step()`), i kolejkuje zlecenie. Zadanie
`httpd` buduje dokument `/api/status` raz (ten sam kod co dla GET), wysyła ping do milczących stron, odrzuca
martwe i zbyt wolne i wysyła jedną ramkę tekstową na stronę ograniczoną wysyłką (`cfg::kHttpSendTimeoutS` na
stronę). Gniazda: najwyżej `cfg::kWsMaxClients` = 2 z `cfg::kHttpMaxOpenSockets` = 6 gniazd klientów WWW
(5 w oknie TFTP). Sesja WebSocket liczy się do tego limitu, ale nie jest zamykana jako bezczynna ani przeterminowana
i nie jest zabierana na nową sesję w oknie TFTP. Dwie zwykłe sesje zawsze zostają (`ws_push::cap_fits`). Nie
zużywa dodatkowego gniazda lwIP.

### Obrazy

`platform/scripts/build/copy_bins.py` zapisuje zestaw `bin/<lite|full|tfbus|gatealarm>/<env>/<wersja>/` (klasa obrazu
wariantu środowiska; wersja z pierwszego nagłówka `CHANGELOG.md`; układ w `bin_layout.py`): `firmware.bin`,
`firmware.elf`, `bootloader.bin`, `partitions.bin`, `boot_app0.bin`, `assets.bin` i `assets_version` (płytki
z assets), `partitions.csv`, `flash_args`, `FLASH_USB.txt`, `target.json` (środowisko, płytka, wariant, układ,
rozmiary flash i PSRAM, OTA, adresy bootloadera i aplikacji, wersja firmware, SHA-256 tablicy partycji). Ten sam
skrypt zatrzymuje kompilację, gdy `firmware.bin` przekracza partycję aplikacji.

Ponowna kompilacja nadpisuje tylko katalog własnej wersji i tylko wtedy, gdy powstaje z tego samego commita: plik
`commit` w katalogu zawiera `git rev-parse HEAD` (z dopiskiem `-dirty` przy zmianach w śledzonych plikach). Inny
commit przerywa kompilację jednym wierszem (podbij wersję albo usuń katalog). `bin/<klasa>/<env>/current`
(względne dowiązanie symboliczne) i `CURRENT.txt` wskazują najwyższą obecną wersję. Skrypty biorą `--version`,
inaczej `current`, inaczej najwyższą wersję.

### Kontrole

`python3 platform/scripts/build/check_targets.py` sprawdza środowiska względem opisów płytek i wariantów,
`lib_ignore`, ścieżki tablic partycji oraz to, czy plik budowany zawsze nie dołącza nagłówka biblioteki wyłączanej
na jakiejś płytce. `check_targets.py --report-includes` wypisuje pliki budowane zawsze, które dołączają nagłówek
LVGL, interfejsu, SmartPanelu albo assets. `bash platform/scripts/build/build_all.sh` buduje po kolei każde
środowisko poza `-ota` i `-test`, czyli 7 środowisk.

### Reguły wyłączania kodu

- **G1.** Jeden przełącznik: `board::kFeatures` (constexpr). `#if` na funkcji tylko
  w `src/bsp/boards/board_select.h`, `include/lv_conf.h` i `app_config.h`, gdzie różni się typ.
- **G2.** Kod opcjonalny leży we własnych katalogach, pomijanych przez `board_features.py` według `features.py`
  (sterowniki bsp: `ch422g/`, `gt911/`, `display/`, `onewire_bus/`). Funkcja z kilkoma układami ma jeden wpis na
  układ, więc płytka buduje tylko własny sterownik (RTC: `rtc_pcf85063` albo `rtc_ds3231`; Ethernet: `eth_rmii`
  albo `eth_spi`). Kod, którego płytka nie używa, nie trafia do jej pamięci flash ani RAM (sterowniki, tabele,
  bufory, stosy, trasy).
- **G3.** Kod budowany zawsze woła moduł opcjonalny tylko przez jego publiczny nagłówek wewnątrz
  `if constexpr (board::kFeatures.<f>)`. Zapomniana osłona kończy się błędem łączenia.
- **G4.** Publiczny nagłówek modułu opcjonalnego nie dołącza nagłówka wyłączonej biblioteki (`lvgl.h`,
  `smartpanel_*`).
- **G5.** `lib/` nie zna płytki. Zachowanie zależne od płytki wchodzi jako parametry
  (`clu_registry::register_all()` dostaje wszystkie rejestracje – zestaw CLU z `clu_builtin` albo listę GATE –
  lista modułów – maskę dozwolonych typów).
- **G6.** Pola ustawień i JSON API są identyczne na każdej płytce, na której istnieje ich funkcja. Grupa pól
  nieobecnej funkcji (pola CLU z `clu`, pola MQTT z `mqtt`) nie jest czytana, sprawdzana, zapisywana ani
  pokazywana, a jej kod nie jest łączony: obraz przekazuje swój `settings::FieldSet` (`config_store::kFields`)
  jako argument szablonu do `settings::to_json`, `validate` i `apply_*`. Trasy nieobecnej funkcji nie są
  rejestrowane (`web::kRouteCount` w `src/web/routes_product.h` sumuje grupy tras płytki i jest sprawdzane
  względem `cfg::kHttpMaxUriHandlers` – 57 z `ws_push`, 56 bez – przy `cfg::kHttpUriSpare` = 6 wolnych miejscach).
  Obraz modułu TF-Bus nie rejestruje grup CLU, wtyczek, 1-Wire ani MQTT.
- **G7.** Każdy opis płytki jest kompilowany i walidowany przez natywny `test_board_spec`, a `check_targets.py`
  sprawdza środowiska, `lib_ignore`, tabelę funkcji i osłonięte dołączenia. Klasę obrazu wybiera wyłącznie
  `-DOPENCLU_VARIANT=<id>`.
- **G8.** Każdy fakt o celu jest w opisie płytki (`board_spec.h`, `board.ini`, tablica partycji), nigdy w regule
  gdzie indziej. Kod czyta wartość z opisu (np. tabelę stosów `kStacks`). Poza `src/bsp/boards/`,
  `lib/core/board_spec/` i `platform/lib/core/board_base/` typ PSRAM albo układ mogą sprawdzać tylko pliki
  wymienione w `check_targets.py`.

Tabela funkcji wyłącza też wtyczki: `onewire` (`src/plugins/onewire/`, `src/bsp/onewire_bus/`, `onewire_model`),
`i2c_expander` (`src/plugins/pcf857x/`, `src/web/api_expanders.cpp`), `rs485_modbus` (`src/plugins/rs485/`,
`src/plugins/modbus/`, `src/web/api_modbus.cpp`, `src/grenton/script/gate/` – wymaga też `lua` – i `gate_modbus_objects`, a `gate_objects` w `libs_any`, bo dzieli
go z obrazem GATE ALARM;
`modbus_rtu` i `modbus_model` są budowane zawsze dla typów stale deklarowanego API), `adc_value`
(`src/plugins/esp32/adc_cal.cpp`) i `ethernet` (sterownik układu Ethernet płytki: RMII na KC868-A8, W5500 na
KC868-A2v3). Konsola portu 24 jest budowana na każdej płytce z Lua. Wpis `clu_classes` (Lua włączone, `gate_alarm`
wyłączone) buduje zestaw klas CLU_ZWAVE_2: `src/grenton/script/classes_clu.cpp`, `clu_builtin`, `modules_objects`
i `smartpanel_objects`; obraz GATE ALARM nie ma żadnej z nich.

Pojemność wynikająca z limitu płytki wewnątrz struktury biblioteki wchodzi jako flaga kompilacji z `board.ini`
(`MQTT_MODEL_CHANNEL_CAP`, `MODBUS_MODEL_CHANNEL_CAP`, `ESP32_MODEL_CHANNEL_CAP`, `BOARD_MODEL_ONEWIRE_BUS_CAP`,
`_RS485_BUS_CAP`, `_I2C_BUS_CAP`, `_EXPANDER_CAP`) i jest sprawdzana względem `kLimits` przy kompilacji.

Stały zestaw modułów płytki (`module_set` w opisie: moduły, ich nazwy, powiązania i blokada) czyta ogólny kod listy
modułów (`grenton_devices`, `module_set.cpp`), bez sprawdzania nazwy płytki. Blokada dotyczy tylko modułów
wbudowanych: nazwy i każdego portu (port niewymieniony zostaje pusty, każde powiązanie jest zablokowane,
`board_model::binding_locked`). Zestaw otwarty pozwala dodawać i konfigurować kolejne moduły.

### Strona WWW

- **Źródła.** `embed_web.py` i podgląd biorą stronę z `project_config.WEB_DIRS`; ścieżka obecna w dwóch katalogach
  zatrzymuje kompilację. `platform/web/js/util.js` nie zawiera logowania: `web/js/auth.js` rejestruje się przez
  `setRequestAuth()` przy ładowaniu.
- **Skrypt produktu.** `web/js/openclu_page.js` zawiera listę stron openClu, przełączanie stron i funkcje
  ładujące, stały zestaw modułów, szybką nawigację oraz nazwy przyczyn restartu, blokad, wyników zasilania
  i właścicieli pamięci (`setPageNames()` w `util.js`). Lista stosów strony Pamięć to `PLATFORM_KNOWN_STACKS`
  w `src/app/platform_lists.h`.
- **Wspólna powłoka.** Platforma odpowiada za wygląd i powłokę strony: `platform/web/platform.css` ładuje się
  przed `web/style.css`, a `platform/web/js/shell.js` buduje nagłówek, pasek zakładek (poniżej 960 px), nawigację
  boczną (od 960 px), dolny arkusz, routing po adresie i blokadę sesji (dotknięcie kontrolki `.needs-auth` bez
  sesji otwiera logowanie; kontrolki `.everyday` nigdy nie pytają). `openclu_page.js` deklaruje
  `OPENCLU_SECTIONS` z zaczepami `beforeLeave` (niezapisane zmiany), `onShow`, `login` i `logout`. Sekcje:
  Przegląd `#status`, Moduły `#modules` (z `clu`), Źródła `#plugins` (z `clu`), Ustawienia `#settings` jako
  zakładki; Płytka `#board` (z `clu`), Ekran `#screen` (z ekranem), Pamięć `#memory`, Serwis `#system` w grupie
  „Więcej”. Sekcja nieobecnej funkcji płytki znika po pierwszym odczycie stanu.
- **Wycinanie.** `web/js/screen.js` jest skryptem funkcji `display` i nie trafia do obrazu bez ekranu. Wbudowana
  strona jest przed kompresją gzip oczyszczana z komentarzy i wcięć (`platform/scripts/build/web_strip.py`; ETag
  liczony z plików nieoczyszczonych). Odwołania do plików CSS i JS mają `?v=<ten skrót>`; każdy plik jest
  sprawdzany ponownie, bo `cfg::kAssetMaxAgeS` wynosi 0.

### SmartPanel a funkcje płytki

- **Nagłówek zaczepów.** Silnik Lua (`src/grenton/script/`) sięga do SmartPanelu tylko przez
  `src/grenton/script/smartpanel/panel_hooks.h` (cienki nagłówek wpisu `smartpanel`: zwykłe typy i deklaracje,
  każde wywołanie pod `if constexpr (board::kFeatures.smartpanel)`). Magazyn migawki
  (`src/grenton/script/smartpanel/smartpanel_snap.cpp`), jego muteks i kolejka wejść
  (`src/grenton/smartpanel/smartpanel_input.cpp`) są prywatne dla kodu SmartPanelu. Interfejs używa
  `src/grenton/smartpanel/smartpanel_api.h` (kopia migawki, zgłaszanie wejść), dołączanego tylko przez
  `src/ui/smartpanel/`. Wpis `smartpanel` wymaga `lua`. Ekran to wpis `smartpanel_screen` (`smartpanel`
  i `display`), więc obraz modułu TF-Bus na płytce z ekranem pokazuje go zasilany modelem modułu
  `SMART_PANEL_FM_4`: adapter `src/ui/smartpanel/snap_source.cpp` wybiera `grenton::` albo `tfbus::` pod
  `if constexpr`.
- **Płytka bez funkcji SmartPanel.** Katalog klas (`smartpanel_objects` z `smartpanel_button`, `_page`, `_panel`,
  `_sensor`) jest budowany i rejestrowany na każdej płytce z Lua, zaczepy nie. Projekt z obiektami PANEL ładuje
  się tak jak na CLU, którego moduł SmartPanel nie jest podłączony (obiekt modułu `Connected = false`, A-10).
  Wyłączane są tylko `smartpanel_background`, `_oled`, `_snap` i `_ui`; `smartpanel_skins` zostaje do walidacji
  ustawień. JSON stanu jest wyjątkiem od G6: klucze SmartPanelu w `/api/status` (`skin_bg`, `clu.smartpanel_*`)
  pochodzą z `src/grenton/smartpanel/smartpanel_status.h` i bez funkcji ich nie ma.
- **Płytka bez ekranu.** Bez `display` nie ma zadania `ui` (`supervisor::Task::Ui` zostaje w typie, ale nie jest
  rejestrowane), LVGL, `src/ui/`, `src/bsp/display/`, `src/web/api_screen.cpp` (trasy `/api/screen*`) ani
  `src/diag/selftest_screen.cpp`. `power_manager` nie woła ekranu, podświetlenia ani interfejsu i nigdy nie
  wygasza ekranu. Bez `touch` nie ma `src/bsp/gt911/` ani budzenia dotykiem. Bez `assets` nie ma `src/assets/`
  ani `src/web/api_assets_json.cpp`. `bsp::init()` uruchamia I2C płytki tylko wtedy, gdy opis ma jego piny,
  a CH422G, LCD i GT911 tylko z `display` i `touch`; nieobecne części są pomijane w `/api/status.hw`. Stan ekranu
  dla strony (`none`, `ok`, `failed`) liczy budowana zawsze biblioteka `ui_display_state`.

## Obraz LITE

LITE to klasa obrazu `lite`: emulacja CLU bez Lua, ekranu i SmartPanelu, dla płytek bez PSRAM. Jedyny cel to
Kincony KC868-A8 (ESP32, 4 MB flash), środowisko `kc868a8-n4`; jego wariant `n4` ma `Firmware::Lite`. Różnice
względem obrazu pełnego opisują odstępstwa A-100–A-106 (`docs/odstepstwa.md`). Każda różnica wynika
z `board_spec.h` i `board.ini` przy kompilacji: kod czyta tylko `board::kFeatures`, `kLimits` i `kStacks` pod
`if constexpr`, wyłączony kod usuwa `scripts/build/features.py` (`lib_ignore`), a kontrola symboli
(`platform/scripts/build/check_symbols.py`) to wymusza.

- **Płytka.** `src/bsp/boards/kc868_a8/` (tablica `4mb_ota.csv`, `[esp32_classic_base]`): bez `lua`, `psram`,
  ekranu i SmartPanelu, Ethernet RMII, stały zestaw `IO_MODULE_DIN_8` i `DIGITAL_INPUT_MINI_FM` (hub 1-Wire,
  20 czujników), wejścia modułu cyfrowego na liście `kFreeInputs` w kolejności
  (`board_model::in_order_bindings()`).
- **Pola opisu.** `Features::lua` (false; silnik statyczny jest włączany przez `!lua`) i `Features::psram`.
  Reguła 8: `psram` ⇒ każdy wariant ma PSRAM; `!psram` ⇒ żaden go nie ma oraz `!lua && !display && !smartpanel &&
  !assets`, a `kStacks.psram` i `httpd_psram` są false. Blok `ModuleTypes` wymienia kompilowane rodziny modułów.
  `Limits`: `sensors` i `sensors_per_hub` 20, `lua_heap_bytes` i `coroutines` 0, `script_line_bytes` (512),
  `static_anomalies`, `static_waits`, `static_text_max` (700), `script_reserve_internal`. Rozmieszczenie w PSRAM
  (`psram::allocate()`, próg malloc, stosy zadań) ma jedną ścieżkę na płytkę pod `if constexpr`,
  z `board::kPlacement`. `MALLOC_CAP_SPIRAM` występuje tylko w `platform/src/core/psram.{h,cpp}`.
- **Co nie jest kompilowane bez Lua.** `lib/vendor/lua`, `clu_lua_compat`, `clu_lua_stack_guard`, część Lua
  w `grenton_runtime`, `clu_objects`, `clu_registry`, `clu_builtin`, `gate_objects`, `gate_modbus_objects`,
  `smartpanel_objects`, adaptery Lua
  w `modules_objects`, `telnet_shell`, `src/grenton/script/`. Tylko bez Lua budowane są
  `lib/clu/clu_static_script`, `lib/clu/clu_static_engine` i `src/grenton/lite/`.

### Fasada silnika

`src/grenton/engine.h` (przestrzeń nazw `grenton::engine`) jest jedynym interfejsem budowanego zawsze kodu
emulacji do silnika: start (`prepare`, `attach_task`, `install_hooks`, `open`), projekt (`reload`, `forget`,
`apply_settings`), przebieg pętli (`step_port_io`, `step_gate`, `step`, `send_client_reports`, `step_persist`,
`step_logs`, `fill_loop_delay`, `add_wait_fds`), ramki (`handle_req`, `handle_resp`, `measurement_key`,
`qos_peer_count`, `qos_peer`, `forget_client`) i stan (`fill_status`, `publish_memory`, `kReqResultCap`).

Silnik Lua implementuje ją w `src/grenton/script/` razem z kodem Lua obiektu CLU (`clu/`), obiektów modułów
(`modules/`), powłoki portu 24 (`shell/`), tożsamości GATE (`gate/`) i SmartPanelu (`smartpanel/`). Silnik
statyczny implementuje ją w `src/grenton/lite/`. `internal/runtime.h` jest neutralny względem silnika. Wyniki
dostępne tylko z Lua są w kodzie budowanym zawsze pod `if constexpr (board::kFeatures.lua)`.
`grenton::kGateAvailable` wymaga `lua`.

### Logika wspólna bez Lua

Oba silniki używają: `lib/proto/*`, szyfrowania i kluczy z `src/grenton/proto/`, `lib/core/*`, `lib/plugins/*`,
`lib/modules/{button_timing,din_module_filter,grenton_devices}` i tabel XML.

- `lib/clu/clu_engine_core` (budowana na każdej płytce, bez nagłówków Lua): `EventRing` (kolejka zdarzeń),
  `ObjectTimer`, `TextBuilder`, `fit_message()`, `ClientTable` (klienci, czas życia, raporty),
  `format_readable_value()`, magazyn Storage; wszystkie bloki przez `BlockAlloc`.
- `lib/modules/module_logic` (budowana na każdej płytce, bez nagłówków Lua): interfejs `FeatureHost` (odczyt
  i zapis cech, zgłoszenie zdarzenia, zegar, numer seryjny modułu i numer elementu), `io8` (DOUT i DIN modułu
  `IO_MODULE_DIN_8` ze stanem i zaczepami wyjść oraz filtrem Inertion), `analog_in` (AnalogIN,
  PowerSupplyVoltage), `raise_plan()`. `modules_objects` implementuje hosta na maszynie Lua (`LuaFeatureHost`).

Oba silniki współdzielą też wysyłkę do zdalnego CLU (`proto/udp/remote_send.cpp`), ramkę raportu klienta
(`proto/udp/client_reports.cpp`), kontrolę listy modułów, ustawienia i plik dziennika CLU (`clu/clu_host.cpp`)
oraz tabele XML CLU (`lib/clu/clu_xml_tables`).

### Silnik statyczny

`clu_static_script` to strumieniowy parser wierszy `om.lua` i `main.lua`. Buduje `Program` w tabelach wołającego:
obiekty, zmienne użytkownika z ich `_type`, OnInit (ciało zdarzenia 0 obiektu CLU), akcje `Execute`, `Set`,
`RemoteExecute`, `SetVar`, `Assign`, argumenty (literał, `Get`, `Var`, `Remote`) i listę ładowania z najwyższego
poziomu `om.lua` z rejestracjami Storage. Konstrukcja nieobsługiwana daje `Anomaly{plik, linia, rodzaj}`.
Zawartość `user.lua` jest tylko sprawdzana (jedna anomalia UserScript, gdy plik ma instrukcje, A-101). Gramatyka
`req:` (`req_grammar.h`: literał, `checkAlive()`, `OBJ:get/set/execute`,
`SYSTEM:clientRegister/clientDestroy/fetchValues`) jest parsowana do `ReqCall` i obsługiwana przez interfejs hosta
(`req_answer.h`) z tekstami silnika Lua. Wspólne wektory testowe `test/native/support/req_vectors.txt` są
uruchamiane na obu silnikach. Każde inne zapytanie zostaje bez odpowiedzi i jest liczone (`ReqStats`).

`lib/clu/clu_static_engine` (test `test_static_engine`): `Engine` ładuje `main.lua`, `user.lua` i `om.lua`
w kolejności CLU przez zaczepy firmware (`Platform`: pliki, zegar, pamięć w granicach rezerwy skryptu, lista
modułów, kompilowane rodziny modułów, wysyłka zdalna, wejścia stanu CLU, ustawienia, poziomy telnet, dziennik).
Brak bloku pamięci albo wymaganego pliku odrzuca projekt (`LoadFailure`). Silnik jest `FeatureHost` dla
`module_logic`, prowadzi obiekt CLU przez wspólny rdzeń (odczyty stanu, zegar 100 ms, bramka OnInit), wykonuje
listę ładowania i akcje zdarzeń ze swojej kolejki, trzyma zmienne użytkownika (zarejestrowane w magazynie Storage,
zapisywane do `/user-storage.txt` przez `src/grenton/clu/files/user_storage_file.cpp`), wstrzymuje ciało na
wywołaniu zdalnego CLU do jego `resp:` albo końca życia sesji (wtedy OnNoResponse i „error”), odpowiada na `req:`
i prowadzi klientów.

`src/grenton/lite/` implementuje `engine.h` na tym silniku i publikuje `grenton::ScriptReport`
(`internal/script_report.cpp`, budowany na każdej płytce) dla `/api/status` (`clu.script`) i `/health/ready`
(`script`).

### Układ pamięci programu statycznego

Każdy obiekt ma, dla każdego indeksu zdarzenia do najwyższego powiązanego, cztery miejsca na akcje. Puste miejsce
to pusta referencja (2 B, `kNone`), pełne – przesunięcie spakowanego rekordu akcji w puli (`static_program.h`;
układ w `action_record.cpp`: 4 B nagłówka z rodzajem, liczbą argumentów, indeksem metody albo cechy i celem,
potem każdy argument jako znacznik i dane). Pierwsze trzy akcje ciała zajmują po jednym miejscu, czwarte miejsce
trzyma czwartą i każdą następną akcję jako ciąg.

Każde ładowanie czyta `om.lua` trzy razy: `NameScan` liczy obiekty i zmienne użytkownika (blok nazw: `Object`
56 B, `Variable` 32 B i nazwa), parsowanie liczące wymiaruje pulę akcji dokładnie (`pool_sizes()`), a parsowanie
wypełniające ją zapisuje (`prepare_fill()`, `program_layout.h`). Zmienne użytkownika trzymają wartości w bloku
nazw. Wartość tekstowa leży w buforze zmiennej zwymiarowanym przy ładowaniu (najdłuższy literał zapisywany do niej
w `om.lua`, zaokrąglony w górę do `cfg::kGrentonStaticTextStep`, 64 B). Dłuższy tekst powiększa bufor krokami po
64 B do `static_text_max` płytki (700 B na KC868-A8) i bufor już się nie zmniejsza. Powyżej limitu albo bez
pamięci tekst jest ucinany i liczony (`text_cut`). Zmienne globalne, których `om.lua` nie deklaruje, tworzy setVar
we własnych blokach; `memory.texts` liczy te bloki. W czasie działania nic nie jest czytane z plików projektu.
Bez projektu (brak `main.lua`, nieudany start, „zapomnij”, tryb awaryjny) nie istnieje żaden blok.

### Kontrole

- Reguły opisu płytki: 8 (PSRAM), 11 (rezerwa dla obu silników), 14 (rozmiary skryptu na silnik: bufor wiersza,
  lista anomalii, miejsca oczekiwania), 15 (typy stałych modułów w kompilowanych rodzinach), 17 (`smartpanel`
  wymaga `lua` albo `tfbus_slave` ze SmartPanelem wśród `kTfbus.module_types`).
- `check_targets.py`: katalogi tylko dla `!lua` są nieobecne na płytkach z Lua i obecne bez niej; kontrola
  dołączeń obejmuje `src/` i `lib/` (dołączenie jest błędem, gdy jakaś płytka buduje plik dołączający, a pomija
  nagłówek), z wyjątkiem cienkich nagłówków wymienionych we wpisie funkcji.
- `check_symbols.py` zgłasza błąd przy symbolach `lua_*`, `luaL_*`, `luaopen_*` w obrazie bez Lua albo `lv_*`
  w obrazie bez ekranu. Czyta `firmware.map` albo `firmware.elf` zestawu.

## Wtyczki płytki

Fizyczne wejścia i wyjścia każdej płytki trafiają do portów modułów przez wtyczki i powiązania w `devices.json`.
Magistrale i ekspandery ustawia się na stronie „Płytka”, powiązania na stronie „Moduły”. Konfiguracja magistral
leży w plikach wtyczek na LittleFS i jest sprawdzana przez `lib/plugins/plugins_model` (`check_resources`)
względem pinów, możliwości i limitów magistral z opisu płytki. `PUT /api/board/buses` zastępuje cały zestaw naraz,
bez restartu.

| Wtyczka | Zadanie | Co robi |
|---|---|---|
| `esp32` | `cluplug` | piny jako DIN i DOUT, próg analogowy, kanał wartości ADC → AnalogIN (kwantowany do 10-bitowej siatki `ANALOG_DIN`, `scale_mv`, A-57) |
| `onewire` | `cluio` | kilka magistral (`/plugins/onewire.json`, do `bus_max.onewire`), para RMT na magistralę, obsługa po kolei |
| `pcf857x` | `cluplug` | ekspandery PCF8574, PCF8574A i PCF8575 na magistrali płytki albo na własnych magistralach I2C (`/plugins/i2c.json`); urządzenia płytki jako instancje wbudowane |
| `rs485` | `cluio` | magistrale UART (`/plugins/rs485-<n>.json`; nadajnik płytki jako `"uart":"board"`), półdupleks, jeden nieblokujący krok na obieg |
| `modbus` | `cluio` | kanały rejestrów Modbus RTU powiązane z portami modułów (`/plugins/modbus.json`, do `limits.modbus_channels`) |
| `mqtt` | `cluio` | kanały oraz lustro portów `<prefiks>/in/<port>`, `<prefiks>/out/<port>` i temperatury `<prefiks>/temp/<rom>` |

Każdy kanał wyjściowy stosuje regułę `IO_MODULE_DIN_8`: wyłączony przy starcie ESP, zachowany przy wyładowaniu
skryptu Lua, a każdy zapis z Lua do niego dociera. Tożsamość GATE włącza ustawienie `clu_identity` =
`gate-modbus` (płytki z funkcją `modbus`): obiekt CLU bramki, `ModbusRTU`, slave RTU oraz `ModbusClient`
i `ModbusServer` (Modbus TCP). Nie sprawdzono tego na prawdziwej bramce GATE. Szczegóły: `docs/clu-plugins.md`
i wewnętrzna specyfikacja GATE MODBUS (poza kopią publiczną). RS485, kanały Modbus i tożsamość GATE MODBUS są wkompilowane tylko w obraz eksperymentalny (flaga `OPENCLU_EXPERIMENTAL_BUILD`, patrz `docs/targets.md`, Z-991); obraz publiczny ich nie ma. Projekt osobnego obrazu GATE ALARM zasilanego z trybu MQTT centrali beWave (decyzje
operatora z 2026-11-22, implementacja w toku).

## Partycja assets

SDK wykonuje kod i stałe z PSRAM: przy starcie `.flash.text` i `.flash.rodata` są kopiowane do PSRAM stronami po
64 KB, zanim istnieje sterta. Duże dane tylko do odczytu kosztują więc PSRAM. Czcionki OLED wysokiej
rozdzielczości i pliki JPEG skórek (około 1,06 MB) nie są wkompilowane, tylko leżą w partycji flash `assets`
(2 MB od adresu 0xA10000).

- **Kompilacja.** `scripts/gen/smartpanel_oled_fonts.py` i `scripts/gen/smartpanel_skins.py` zapisują dane do
  `assets/gen/` (w repozytorium, razem z opisami glifów w `oled_fonts_hires_gen.h`). Po każdej kompilacji firmware
  `platform/scripts/build/copy_bins.py` woła `scripts/build/build_assets.py`, który pakuje je do `assets.bin`
  zestawu (nagłówek `PGAS`, wersja, tabela wpisów z nazwą, przesunięciem, rozmiarem i CRC32), sprawdza rozmiar
  względem partycji assets i dodaje plik do `flash_args` oraz `FLASH_USB.txt`.
- **Start.** `assets::init()` (w `setup()`, przed zadaniem `ui`) znajduje partycję, mapuje ją w całości przez
  `esp_partition_mmap(…, ESP_PARTITION_MMAP_DATA)`, sprawdza przez `lib/assets/asset_image` (znacznik, wersja,
  CRC tabeli, granice, CRC każdego wpisu) i przekazuje trzy zestawy czcionek do
  `smartpanel_oled::set_hires_font_data()`, które przyjmuje tylko rozmiar wygenerowany z opisami. Dane zostają
  w pamięci flash i są czytane przez pamięć podręczną: przez zadanie `ui` (tekst OLED) i zadanie `app` (TJpgDec
  czyta JPEG skórki). Bez kopii w PSRAM.
- **Awaria.** Brak partycji, nieudane mapowanie, brak obrazu albo inny obraz, błędne wpisy albo czcionka innego
  rozmiaru: openClu startuje normalnie. Tekst OLED w rozmiarze bez bitmap to czcionka niskiej rozdzielczości
  powiększona 3×, a skórka bez JPEG dostaje jednolity kolor. Stan jest w `/api/status` (`assets`, ostrzeżenie na
  stronie Przegląd) i `/api/memory`.
- **Ograniczenie.** W tym SDK kasowanie i zapis flash nie wyłączają pamięci podręcznej, a automatyczne
  wstrzymanie flash jest wyłączone. Hipoteza: chybienie pamięci podręcznej na zmapowanych assets w chwili, gdy
  inne zadanie zapisuje flash (NVS, LittleFS, OTA), może zwrócić błędne bajty.

## Trwałość ustawień obiektów

Obiekty zmieniane w czasie działania (np. Calendar, Thermostat, Scheduler) zapisują ustawienia w pliku
`a:\SETTINGS.USR`, tak jak CLU (`src/grenton/script/clu/files/settings_usr_file.cpp`).

- **Odczyt.** Plik jest czytany przy każdym starcie skryptu.
- **Zapis.** Zmiany są zapisywane co 15 s. Nieudany zapis jest ponawiany do 4 razy co 1 s.
- **Bezpieczeństwo zapisu.** Dane trafiają najpierw do pliku tymczasowego, który potem zastępuje właściwy plik
  przez zmianę nazwy. Przerwany zapis nie niszczy poprzedniej wersji.

## Ścieżka SmartPanelu

Moduł `SMART_PANEL_FM_4` łączy obiekty CLU, renderer OLED 128×64 i ekran LCD płytki przez migawkę stanu.

1. **Obiekty** (`lib/smartpanel/smartpanel_objects/`, przestrzeń nazw `smartpanel`). Klasy `PANEL`,
   `PANEL_BUTTON`, `PANEL_PAGE`, `PANELSENSTEMP` i `PANELSENSLIGHT` przyjmują polecenia CLU (ustawienie cechy,
   wykonanie metody) i aktualizują swój stan. `tick_panel_display()` jest wołane z zadania `clu` w każdym obiegu
   z bieżącym stanem aktywności LCD; przy zmianie zgłaszane są `OnDisplayOn` i `OnDisplayOff`. `SwitchOnDisplay`
   (`execute(0)`) woła zaczep, który budzi ekran przez `power_manager::request(Wake)`. Moduł nie ma polecenia
   wyłączenia ekranu.

2. **Migawka** (`lib/smartpanel/smartpanel_snap/`, `src/grenton/script/smartpanel/smartpanel_snap.cpp`).
   W każdym obiegu zadania `clu` funkcja `update_smart_panel_snap()` składa w PSRAM strukturę `SmartPanelSnap` ze
   wszystkich zarejestrowanych obiektów (cechy PANEL, etykiety, ikony i diody przycisków, typy stron, wyniki
   termostatów) w buforze roboczym, który między złożeniami zachowuje listę FreeDraw i `freedraw_gen`. Gdy bufor
   różni się od trzymanej kopii, zadanie kopiuje go do migawki pod muteksem `s_snap_mu` i zwiększa numer sekwencji
   (`smart_panel_snap_seq()`). Zadanie `ui` widzi zmianę po numerze i kopiuje migawkę pod tym samym muteksem
   (`copy_smart_panel_snap()`, czekanie z limitem).

3. **Płótno** (`lib/smartpanel/smartpanel_oled/src/oled_canvas.{h,cpp}`). Abstrakcyjna klasa `Canvas` udostępnia
   `clear`, `point`, `line`, `box`, `text` i `icon` we współrzędnych logicznych 128×64. Ma dwie implementacje:
   - `MonoCanvas` opakowuje `Framebuffer128x64`; każda operacja trafia w jednobitowe piksele;
   - `HiResCanvas` rysuje do bufora jasności 384×192, 8 bitów na piksel (73 728 B w PSRAM, przydzielane raz):
     punkty i prostokąty to bloki 3×3, linie mają rdzeń o szerokości 3 pikseli z wygładzonym brzegiem, tekst
     używa wygładzonych czcionek 4 bity na piksel w potrójnej wysokości, a ikony są powiększane 3×
     z wygładzaniem krawędzi Scale3x.

   Zestaw ikon (`panel_icons.h`) został raz narysowany z Font Awesome Free 5.9.0 Solid skryptem
   `scripts/gen/open_panel_icons.py` i jest w repozytorium; kompilacja go nie generuje.

4. **Renderer i pamięć grafiki FreeDraw** (`lib/smartpanel/smartpanel_oled/`,
   `lib/smartpanel/smartpanel_objects/`).
   - Pamięć FreeDraw to zapisane wektorowe polecenia rysowania, odtwarzane na `Canvas` w pełnej rozdzielczości.
   - Każdy slot PANEL ma w PSRAM dwie listy poleceń (`kDrawCmdCapacity` = 512 wpisów, około 20 KB na listę):
     `drawing_list` dla rysowania przez skrypt i `shown_list` dla ekranu pokazywanego w danej chwili.
   - `ClearScreen` opróżnia `drawing_list`. `DisplayContent` kopiuje `drawing_list` do `shown_list`, zwiększa
     `freedraw_gen` i rozbraja licznik TIMEOUT (2000 ms).
   - Kopiowanie migawki oszczędza magistralę PSRAM: `snap_should_publish()` porównuje `freedraw_gen` zamiast
     listy, a `snap_copy()` kopiuje użytą część listy tylko wtedy, gdy `freedraw_gen` się zmienił. Licznik nie
     zeruje się przy przeładowaniu skryptu, więc kopia nigdy nie zachowuje starego obrazu.
   - Przeładowanie skryptu używa ponownie slotu PANEL i obu list.
   - Wybór widoku (`select_display_view()`): `no_clu_sign` → `hint_kind` → `PageType` (3 = FreeDraw,
     1 = przyciski, 2 = termostaty, 0 = według `display_mode`).
   - `OnDraw` (zdarzenie 2 obiektu PANEL_PAGE) jest zgłaszane tylko dla `PageType` 3 (wejście na stronę, metoda
     `Draw`, wybudzenie LCD, załadowanie skryptu, gdy strona 1 jest FreeDraw i LCD jest włączony). Uzbraja okno
     2000 ms; jeśli `DisplayContent` nie zostanie zawołane na czas, ekran pokazuje dwuwierszowy komunikat błędu
     (`page: <nazwa> free draw!`, `TIMEOUT !`).
   - Czcionki: DejaVu Sans Regular; jednobitowe o wysokości 10, 14 i 32 pikseli dla `MonoCanvas`
     (`lib/smartpanel/smartpanel_oled/src/gen/oled_fonts_gen.h`) i wygładzone 4-bitowe o wysokości 30, 42
     i 96 pikseli dla `HiResCanvas` (`oled_fonts_hires_gen.h` w tym samym katalogu). Obie generuje
     `scripts/gen/smartpanel_oled_fonts.py`.

5. **Ekran** (`src/ui/smartpanel/smartpanel_screen.cpp`, przestrzeń nazw `ui::smartpanel`).
   `smartpanel_screen_tick()` działa w każdym obiegu pętli interfejsu (5–30 ms) w zadaniu `ui`. Sprawdza
   `smart_panel_snap_seq()` i przy zmianie rysuje do `HiResCanvas`, zamienia jasność na RGB565 przez tabelę 256
   wartości (`to_rgb565()`), kopiuje wynik na płótno LVGL (384×192) i aktualizuje cztery obiekty LVGL diod (tylko
   gdy kolor rzeczywiście się zmienił). Wolniejsze `smartpanel_screen_refresh()` (co 1 s) obsługuje skórkę,
   separatory i pełną przebudowę obiektów LVGL.

Zadanie `clu` zapisuje migawkę, zadanie `ui` ją czyta. Obie strony trzymają `s_snap_mu` (czekanie z limitem) na
czas kopiowania; numer sekwencji mówi czytelnikowi tylko, że warto wziąć nową kopię. `power_manager` jest
bezpieczny dla obu zadań (wewnętrzna blokada z limitem czekania).

## Przestrzenie nazw

Kod w `src/grenton/{clu,proto,modules,smartpanel}` używa przestrzeni nazw `grenton::internal`.

## Fault model (1.21.0)

- **Catalogue.** Every fault openClu reports has a code `<area>.<name>`, a Polish ASCII text of at most 40
  characters, a default severity (critical, error, warning), a source kind, whether it may be selected for
  notifications and whether it is selected by default (`docs/coding-rules/rules/sms-alerts-impl.md` §Faults and
  severities). The one constant is `lib/diag/diag_faults/src/fault_catalog.h` (rows of the shared
  `notify::CatalogEntry` of espPlatform), grouped by the board feature a group needs; `join()` builds the catalogue
  of one image at compile time (portal codes only with `PLATFORM_STARTUP_PORTAL`). `GET /api/faults/catalog` serves
  it (`docs/api.md`, „Faults”); the overview page takes every fault title from it.
- **Evaluator and owner task.** `src/diag/faults.cpp` runs one evaluation pass per second (`cfg::kFaultsPeriodMs`)
  in the Arduino `app` loop task: it reads the inputs of every area through the getters of the owning modules,
  evaluates them with the pure `lib/diag/diag_faults` (`fault_eval`), and updates the instance tracker
  (`fault_tracker`). An instance is code + source; it keeps the uptime it was first seen while it stays active.
- **Snapshot.** The pass publishes one snapshot under a mutex (`cfg::kFaultsLockWaitMs`): the instances and the
  `/health/ready` verdict. Readers get copies: `/api/status` (`faults`, `faults_more`), `/health/ready` and, from
  the notification stage, the notifier.
- **Limits.** `board::kLimits.fault_instances` instances of one code and `fault_entries` in total are listed (8 and
  64 on boards with PSRAM, 2 and 24 on the KC868-A8); further instances are only counted per code (`faults_more`).
- **Health rule.** `/health/ready` keeps its 1.20.1 answer: the same checks, reasons, order and status codes;
  not-ready only for the display and touch faults, degraded for every other failed check; the firmware
  confirmation stays a health-only flag, not a fault.
- **Areas.** sys, storage, net, portal, display, board and (from 1.22.0) clu are evaluated in full and shown on the
  overview from `faults`; the clu inputs are read by `src/diag/fault_read_clu.cpp` and evaluated by
  `fault_eval_clu.cpp`, and the screen's Grenton tab and the OLED count them (`faults::count_areas`, areas clu and
  gate). The plugin areas plugin, mqtt, onewire, rs485 and modbus (from 1.22.0) are read by
  `src/diag/fault_read_bus.cpp` (per-instance source texts copied into the `TextPool` of the fault block's
  `ReadHold`, the RS485 timeout rise per bus, the pin conflict list recomputed only when the board revision changes)
  and evaluated by `fault_eval_bus.cpp`; the start failures that only the log showed before (plugin task not
  created, plugin state or saved configuration copy without memory) are flags of `plugins::start_fault()`. The areas
  tfbus and gate (from 1.22.0) are read by `src/diag/fault_read_gate.cpp` and evaluated by `fault_eval_gate.cpp`:
  every TF-Bus anomaly bit of the published module status (`tfbus::anomaly_bits()`, stored at each publish) maps to
  one code and is united with the `/health/ready` kind, plus the not-started and status-memory flags; the gate area
  reads the GATE MODBUS bus rs485-1, the ModbusServer map and the float emergency from the held Grenton snapshot,
  and the GATE ALARM runtime status (the last read held in `ReadHold` while the lock wait runs out). Every area is
  now evaluated in firmware: the overview builds every fault item only from `faults`.
- **Table.** Generated by `python3 scripts/gen/fault_catalog_doc.py` (`--check` fails on a stale table); do not edit
  it by hand.

<!-- fault-catalog begin -->
202 codes.

| code | text | severity | source | selectable | domyślnie wysyłany | needs |
|---|---|---|---|---|---|---|
| `sys.safeMode` | Tryb awaryjny po serii awarii | error | subsystem | yes | yes | always |
| `sys.rescueMode` | Tryb ratunkowy, bez autorestartu | error | subsystem | yes | yes | always |
| `sys.settingsUnreadable` | Ustawienia nieczytelne, domyslne | warning | subsystem | yes | yes | always |
| `sys.settingsErased` | Ustawienia skasowane przy starcie | critical | subsystem | yes | yes | always |
| `sys.nvsLow` | Malo miejsca w pamieci ustawien | warning | subsystem | yes | yes | always |
| `sys.settingsFieldsReset` | Czesc ustawien zastapiona domyslnymi | warning | subsystem | yes | yes | always |
| `sys.crashRestart` | Ostatni restart byl awaria | warning | subsystem | yes | yes | always |
| `sys.coredump` | Zapisany zrzut pamieci z awarii | warning | subsystem | yes | yes | always |
| `sys.heapLow` | Malo wolnej pamieci RAM | warning | subsystem | yes | yes | always |
| `sys.stackLow` | Malo wolnego stosu zadania | warning | device | yes | yes | always |
| `sys.psramLow` | Malo wolnej pamieci PSRAM | warning | subsystem | yes | yes | psram |
| `sys.webReplyNoMemory` | Odpowiedzi WWW odrzucone, brak RAM | warning | subsystem | yes | no | always |
| `sys.webRequestNoMemory` | Zapytania WWW odrzucone, brak RAM | warning | subsystem | yes | no | always |
| `sys.loginLocked` | Logowanie zablokowane po 5 bledach | warning | subsystem | yes | no | always |
| `sys.logRawIdf` | Komunikaty systemu bez formatowania | warning | subsystem | yes | no | always |
| `sys.noAdminPassword` | Brak hasla administratora | warning | subsystem | no | yes | always |
| `sys.settingsNoMemory` | Brak pamieci na ustawienia | error | subsystem | yes | yes | always |
| `sys.listenerMissing` | Zmiana ustawien wymaga restartu | warning | subsystem | yes | yes | always |
| `sys.webServerDown` | Serwer WWW nie wystartowal | critical | subsystem | yes | yes | always |
| `sys.timeInvalid` | Brak waznego czasu (RTC ani NTP) | warning | subsystem | yes | yes | always |
| `storage.unmounted` | Pamiec plikow niedostepna | critical | subsystem | yes | yes | always |
| `storage.formatted` | Pamiec plikow sformatowana przy starcie | critical | subsystem | yes | yes | clu |
| `storage.fdExhausted` | Brak wolnych deskryptorow plikow | error | subsystem | yes | no | always |
| `net.noSocket` | Brak wolnego gniazda sieciowego | warning | channel | yes | no | always |
| `net.ethNoPhy` | Ethernet: brak ukladu PHY | error | device | yes | yes | ethernet |
| `net.ethUnstable` | Ethernet niestabilny, odlacz zasilanie | error | device | yes | yes | ethernet |
| `net.ethNoLink` | Ethernet: brak kabla | error | device | yes | yes | ethernet |
| `net.ethNoIp` | Ethernet bez adresu IP (DHCP) | warning | device | yes | yes | ethernet |
| `net.ipConfigError` | Blad konfiguracji adresu IP | warning | subsystem | yes | yes | always |
| `portal.rejected` | Portal odrzucil rejestracje | warning | subsystem | yes | yes | portal |
| `portal.error` | Rejestracja w portalu nieudana | warning | subsystem | yes | yes | portal |
| `portal.badSlug` | Nazwa openClu niezgodna z portalem | warning | subsystem | yes | yes | portal |
| `portal.badAddress` | Adres openClu spoza sieci LAN | warning | subsystem | yes | yes | portal |
| `display.dead` | Ekran nie dziala | critical | device | yes | yes | display |
| `display.touchDead` | Panel dotykowy nie odpowiada | error | device | yes | yes | touch |
| `display.uiDead` | Interfejs ekranu nie dziala | error | device | yes | yes | display |
| `display.uiMemoryLow` | Brak pamieci na widok ekranu | warning | device | yes | yes | display |
| `display.switchLate` | Ekran: spoznione klatki | warning | device | yes | no | display |
| `display.assetsMissing` | Brak czcionek i skorek SmartPanela | warning | subsystem | yes | yes | assets |
| `display.skinBgFailed` | Tlo skorki SmartPanela nie wczytane | warning | device | yes | yes | assets+display |
| `display.spNoMemory` | Ekran SmartPanela bez pamieci | error | device | yes | yes | display+smartpanel |
| `board.imageMismatch` | Obraz nie pasuje do plytki | error | device | yes | yes | always |
| `board.flashLarger` | Flash wieksza niz obraz | warning | device | yes | yes | always |
| `board.limitNearFull` | Pojemnosc plytki prawie wyczerpana | warning | device | yes | yes | always |
| `board.i2cDead` | Magistrala I2C plytki nie dziala | error | device | yes | yes | always |
| `board.expanderDead` | Ekspander CH422G nie odpowiada | error | device | yes | yes | always |
| `board.rtcDead` | Zegar RTC plytki nie odpowiada | error | device | yes | yes | rtc |
| `board.rtcInvalid` | Zegar RTC bez waznego czasu | warning | device | yes | yes | rtc |
| `board.oledDead` | Wyswietlacz OLED nie odpowiada | error | device | yes | yes | oled_service |
| `board.oledNoMemory` | Ekran OLED wylaczony, brak pamieci | error | device | yes | yes | oled_service |
| `clu.notRunning` | Emulacja CLU nie dziala | critical | subsystem | yes | yes | clu |
| `clu.noMemory` | Brak pamieci emulacji CLU | error | subsystem | yes | yes | clu |
| `clu.noFactory` | Brak stalych fabrycznych CLU | error | subsystem | yes | yes | clu |
| `clu.noSecretKey` | Brak Secret Key | warning | subsystem | yes | yes | clu |
| `clu.keyDerived` | Secret Key ustawiony awaryjnie | warning | subsystem | yes | yes | clu |
| `clu.noProjectKey` | Brak klucza projektu z OM | warning | subsystem | yes | yes | clu |
| `clu.keyStoreFailed` | Klucz projektu niezapisany | error | subsystem | yes | yes | clu |
| `clu.noModules` | Brak modulow w openClu | error | subsystem | yes | yes | clu |
| `clu.devicesRejected` | Lista modulow odrzucona | error | subsystem | yes | yes | clu |
| `clu.devicesReadError` | Lista modulow nieodczytana | error | subsystem | yes | yes | clu |
| `clu.sensorsDropped` | Usunieto czujniki 1-Wire bez huba | warning | subsystem | yes | yes | clu |
| `clu.bindingsDropped` | Odpieto zrodla od modulu wbudowanego | warning | subsystem | yes | yes | clu |
| `clu.outputsStale` | Wyjscia modulow nieodswiezone | warning | subsystem | yes | yes | clu |
| `clu.objectNoMemory` | Brak pamieci na stan obiektow | warning | subsystem | yes | yes | clu |
| `clu.objectLimit` | Za duzo obiektow dla tej plytki | error | subsystem | yes | yes | clu |
| `clu.notListening` | CLU nie nasluchuje (UDP/TFTP) | error | channel | yes | yes | clu |
| `clu.tcpClosed` | Kanal TCP 2001 zamkniety | error | channel | yes | yes | clu |
| `clu.noProject` | Zaden projekt CLU nie dziala | critical | subsystem | yes | yes | clu |
| `clu.emergency` | CLU w trybie awaryjnym | critical | subsystem | yes | yes | clu |
| `clu.projectReadError` | Nie odczytano plikow projektu | error | subsystem | yes | yes | clu |
| `clu.stubObjects` | Obiekty bez wtyczki openClu | warning | subsystem | yes | yes | clu |
| `clu.modulesMissing` | Moduly spoza listy urzadzen | warning | subsystem | yes | yes | clu |
| `clu.liteLoadFailed` | Projekt LITE nie wystartowal | error | subsystem | yes | yes | lite |
| `clu.liteLinesSkipped` | Linie projektu niewykonane | warning | subsystem | yes | no | lite |
| `clu.liteTextCut` | Przyciety tekst w projekcie | warning | subsystem | yes | no | lite |
| `clu.liteActionErrors` | Bledy akcji zdarzen projektu | warning | subsystem | yes | no | lite |
| `clu.eventsDropped` | Odrzucone zdarzenia CLU | warning | subsystem | yes | no | clu |
| `clu.eventLoop` | Zdarzenia projektu w petli | warning | subsystem | yes | no | clu |
| `clu.eventNoMemory` | Zdarzenie bez pamieci Lua | warning | subsystem | yes | no | lua |
| `clu.scriptTimeout` | Przekroczony czas skryptu | warning | subsystem | yes | no | lua |
| `clu.luaHostError` | Blad Lua poza skryptem | warning | subsystem | yes | no | lua |
| `clu.luaError` | Blad skryptu Lua | warning | subsystem | yes | no | lua |
| `clu.luaNoMemory` | Brak pamieci Lua | error | subsystem | yes | no | lua |
| `clu.luaNoPsram` | Brak PSRAM dla Lua | error | subsystem | yes | no | lua |
| `clu.treeNames` | Niepelne nazwy z drzewa projektu | warning | subsystem | yes | yes | clu |
| `clu.telnetDropped` | Dziennik telnet gubil wpisy | warning | channel | yes | no | clu |
| `clu.fileNoMemory` | Brak pamieci na plik CLU | error | subsystem | yes | no | clu |
| `clu.frameNoMemory` | Brak pamieci na ramke CLU | error | subsystem | yes | no | clu |
| `clu.callRejected` | Odrzucone wywolanie CLU | warning | subsystem | yes | yes | clu |
| `clu.poolFull` | Pelna pula obiektow | warning | subsystem | yes | no | clu |
| `clu.freedrawOverflow` | Przepelnienie bufora FreeDraw | warning | subsystem | yes | no | clu |
| `clu.clientReportDropped` | Niewyslany raport klienta | warning | subsystem | yes | no | clu |
| `clu.thermNoScheduler` | Termostat bez harmonogramu | warning | subsystem | yes | yes | clu |
| `clu.storageLoadFailed` | Nie wczytano Storage | error | subsystem | yes | yes | clu |
| `clu.storageSaveFailed` | Nie zapisano Storage | error | subsystem | yes | yes | clu |
| `clu.objectSettingsFailed` | Problem z ustawieniami obiektow | error | subsystem | yes | yes | clu |
| `clu.framesRejected` | Odrzucone ramki CLU | warning | subsystem | yes | no | clu |
| `clu.repliesLost` | Utracone odpowiedzi na zapytania | warning | subsystem | yes | no | clu |
| `clu.spTouchLost` | SmartPanel: utracone dotkniecia | warning | device | yes | no | clu |
| `clu.spKeyNoScript` | SmartPanel: przyciski bez skryptu | warning | device | yes | no | clu |
| `clu.spKeyErrors` | SmartPanel: bledy obslugi przyciskow | warning | device | yes | no | clu |
| `clu.spRemoteFailed` | SmartPanel: nieudane wywolania CLU | warning | device | yes | no | clu |
| `clu.spThermIdsRefused` | SmartPanel: odrzucone id termostatow | warning | device | yes | no | clu |
| `clu.spThermQueueFull` | SmartPanel: pelna kolejka zapytan | warning | device | yes | no | clu |
| `clu.valuePortsNoData` | Brak danych na portach pomiarowych | warning | subsystem | yes | yes | clu |
| `clu.remoteTooLong` | Za dlugie wywolanie innego CLU | warning | subsystem | yes | no | clu |
| `clu.tcpDropped` | Odrzucone ramki TCP 2001 | warning | channel | yes | no | clu |
| `clu.udpSendFailed` | Nie wyslano ramek UDP | warning | channel | yes | no | clu |
| `clu.ipMismatch` | Adres rozny od om.lua | warning | subsystem | yes | yes | clu |
| `clu.omIpRejected` | Odrzucony adres z Object Managera | warning | subsystem | yes | yes | clu |
| `clu.omIpInvalid` | Bledny adres z Object Managera | warning | subsystem | yes | yes | clu |
| `clu.omIpSaveFailed` | Blad zapisu adresu z OM | warning | subsystem | yes | yes | clu |
| `clu.omIpUnassigned` | Nieprzypisany adres z OM | warning | subsystem | yes | yes | clu |
| `clu.ipWaitTimeout` | Limit czasu oczekiwania na adres | warning | subsystem | yes | yes | clu |
| `clu.ipNoLink` | Brak polaczenia po nadaniu adresu | warning | subsystem | yes | yes | clu |
| `clu.portInputOverflow` | Kolejka wejsc portow przepelniona | warning | subsystem | yes | no | clu |
| `clu.portUpdatesLost` | Utracone zmiany wyjsc modulow | warning | subsystem | yes | no | clu |
| `clu.portQueueNoMemory` | Brak wartosci ze zrodel danych | error | subsystem | yes | yes | clu |
| `clu.shellClosed` | Konsola telnet 24 zamknieta | warning | channel | yes | yes | clu |
| `clu.spThermNoMemory` | SmartPanel: termostat bez pamieci | warning | device | yes | yes | clu |
| `plugin.esp32Config` | Wtyczka ESP32 nie wystartowala | error | subsystem | yes | yes | clu |
| `plugin.fileRejected` | Plik wtyczki odrzucony | warning | device | yes | yes | clu |
| `plugin.boardDefaults` | Funkcje plytki w trybie domyslnym | warning | subsystem | yes | yes | clu |
| `plugin.channelUnavailable` | Kanal wtyczki niedostepny | warning | subsystem | yes | yes | clu |
| `plugin.adcCalFailed` | Kalibracja ADC nieudana | warning | subsystem | yes | yes | adc_value |
| `plugin.bindingInvalid` | Bledne podpiecie portu | warning | channel | yes | yes | clu |
| `plugin.rangeMismatch` | Zakres wejscia analogowego niezgodny | warning | channel | yes | yes | adc_value |
| `plugin.samplerLate` | Pominiete probki wejsc pinow | warning | subsystem | yes | no | clu |
| `plugin.pinConflict` | Konflikt pinu GPIO | error | device | yes | yes | clu |
| `plugin.expanderNoMemory` | Ekspandery bez pamieci | error | subsystem | yes | yes | i2c_expander |
| `plugin.expanderNoAck` | Ekspander nie odpowiada | error | device | yes | yes | i2c_expander |
| `plugin.expanderOff` | Ekspander nie dziala | warning | device | yes | yes | i2c_expander |
| `plugin.i2cBusFailed` | Magistrala I2C nie wystartowala | warning | device | yes | yes | i2c_expander |
| `plugin.esp32NoMemory` | Wtyczka ESP32 bez pamieci | error | subsystem | yes | yes | clu |
| `plugin.configCopyNoMemory` | Brak pamieci na kopie konfiguracji | warning | device | yes | yes | clu |
| `plugin.taskFailed` | Zadanie wtyczek nie wystartowalo | error | device | yes | yes | clu |
| `mqtt.settingsInvalid` | MQTT: bledne ustawienia brokera | error | subsystem | yes | yes | mqtt |
| `mqtt.noBroker` | Brak polaczenia z brokerem MQTT | error | subsystem | yes | yes | mqtt |
| `mqtt.flapping` | Broker MQTT rozlacza openClu | warning | subsystem | yes | yes | mqtt |
| `mqtt.mirrorNoMemory` | Lustro MQTT nie dziala, brak RAM | error | subsystem | yes | yes | mqtt+clu |
| `mqtt.tlsInsecure` | MQTT: certyfikat nie sprawdzany | warning | subsystem | yes | yes | mqtt_tls |
| `mqtt.channelsConfig` | Kanaly MQTT nie dzialaja | warning | subsystem | yes | yes | mqtt+clu |
| `mqtt.channelsNoData` | Kanaly MQTT bez danych | warning | subsystem | yes | yes | mqtt+clu |
| `mqtt.fieldMissing` | Kanal MQTT: brak pola JSON | warning | channel | yes | yes | mqtt+clu |
| `mqtt.decodeErrors` | Odrzucone wiadomosci MQTT | warning | subsystem | yes | yes | mqtt+clu |
| `mqtt.messagesLost` | MQTT gubi wiadomosci | warning | subsystem | yes | yes | mqtt+clu |
| `mqtt.bindingInvalid` | Bledne podpiecia kanalow MQTT | warning | subsystem | yes | yes | mqtt+clu |
| `mqtt.pluginNoMemory` | MQTT wylaczone, brak pamieci | error | subsystem | yes | yes | mqtt+clu |
| `onewire.busDead` | Magistrala 1-Wire nie dziala | error | device | yes | yes | onewire |
| `onewire.config` | Wtyczka 1-Wire nie dziala | warning | subsystem | yes | yes | onewire |
| `onewire.sensorLost` | Zgubione czujniki 1-Wire | warning | device | yes | yes | onewire |
| `onewire.calFailed` | Korekta termometrow 1-Wire nie dziala | warning | subsystem | yes | yes | onewire |
| `onewire.crcErrors` | 1-Wire: bledy CRC | warning | device | yes | no | onewire |
| `onewire.tooMany` | 1-Wire: za duzo urzadzen | warning | device | yes | yes | onewire |
| `onewire.duplicateRom` | 1-Wire: czujnik na dwoch magistralach | warning | device | yes | yes | onewire |
| `onewire.bindingInvalid` | Bledne podpiecia czujnikow 1-Wire | warning | subsystem | yes | yes | onewire |
| `onewire.pluginNoMemory` | 1-Wire wylaczone, brak pamieci | error | subsystem | yes | yes | onewire |
| `rs485.busDead` | Magistrala RS485 nie dziala | error | device | yes | yes | rs485 |
| `rs485.slaveMapFailed` | RS485: mapa slave niezapisana | error | device | yes | yes | rs485 |
| `rs485.noReply` | RS485: brak odpowiedzi urzadzenia | warning | device | yes | yes | rs485 |
| `rs485.txErrors` | RS485: bledy transmisji | warning | device | yes | yes | rs485 |
| `modbus.config` | Kanaly Modbus nie dzialaja | warning | subsystem | yes | yes | modbus |
| `modbus.noMemory` | Modbus: brak pamieci na kanaly | error | subsystem | yes | yes | modbus |
| `modbus.noData` | Modbus: kanaly bez odpowiedzi | warning | subsystem | yes | yes | modbus |
| `modbus.channelErrors` | Bledy kanalow Modbus | warning | subsystem | yes | yes | modbus |
| `modbus.bindingInvalid` | Bledne podpiecia kanalow Modbus | warning | subsystem | yes | yes | modbus |
| `tfbus.notStarted` | Modul TF-Bus nie wystartowal | error | device | yes | yes | tfbus |
| `tfbus.uartFailed` | UART TF-Bus nie wystartowal | error | device | yes | yes | tfbus |
| `tfbus.guardTripped` | TF-Bus: zabezpieczenie nadawania | error | device | yes | yes | tfbus |
| `tfbus.noMemory` | TF-Bus: brak pamieci na model | error | device | yes | yes | tfbus |
| `tfbus.noClu` | TF-Bus: CLU nie odpytuje modulu | warning | device | yes | yes | tfbus |
| `tfbus.addressLost` | TF-Bus: modul stracil adres | warning | device | yes | no | tfbus |
| `tfbus.xorRising` | TF-Bus: przybywa bledow XOR | warning | device | yes | yes | tfbus |
| `tfbus.latencyHigh` | TF-Bus: zbyt wolna odpowiedz | warning | device | yes | yes | tfbus |
| `tfbus.repliesLate` | TF-Bus: odpowiedzi za pozno | warning | device | yes | yes | tfbus |
| `tfbus.staleRequests` | TF-Bus: przeterminowane zapytania | warning | device | yes | yes | tfbus |
| `tfbus.lineErrors` | TF-Bus: bledy linii | warning | device | yes | yes | tfbus |
| `tfbus.fifoOverflows` | TF-Bus: przepelnienie odbioru | warning | device | yes | yes | tfbus |
| `tfbus.configMissing` | SmartPanel bez konfiguracji z CLU | warning | device | yes | yes | tfbus+smartpanel |
| `tfbus.copyWriteFailed` | Kopia konfiguracji niezapisana | warning | device | yes | yes | tfbus+smartpanel |
| `tfbus.inputDropped` | SmartPanel zgubil dotkniecie | warning | device | yes | no | tfbus+smartpanel |
| `tfbus.screenNoSnapshot` | Ekran SmartPanela bez obrazu | error | device | yes | yes | tfbus+smartpanel |
| `tfbus.uartErrors` | TF-Bus: bledy UART | warning | device | yes | yes | tfbus |
| `tfbus.statusNoMemory` | TF-Bus: stan modulu niedostepny | warning | device | yes | yes | tfbus |
| `gate.modbusNoRs485` | Bramka Modbus bez magistrali RS485 | error | device | yes | yes | clu+rs485 |
| `gate.modbusServerNoMemory` | ModbusServer bez pamieci na mape | error | subsystem | yes | yes | clu |
| `gate.floatEmergency` | Bramka awaryjna: zly typ float | warning | subsystem | yes | yes | clu |
| `gate.alarmNotRunning` | Bramka alarmowa nie dziala | critical | subsystem | yes | yes | gate_alarm |
| `gate.alarmMqttOff` | Bramka alarmowa: MQTT wylaczone | error | subsystem | yes | yes | gate_alarm |
| `gate.alarmNoPrefix` | Bramka alarmowa: brak prefiksow | error | subsystem | yes | yes | gate_alarm |
| `gate.alarmNoBroker` | Bramka alarmowa: brak brokera | critical | subsystem | yes | yes | gate_alarm |
| `gate.alarmPanelSilent` | Bramka alarmowa: centrala milczy | critical | subsystem | yes | yes | gate_alarm |
| `gate.alarmOtherHub` | Bramka alarmowa: inna centrala | error | subsystem | yes | yes | gate_alarm |
| `gate.alarmMapDamaged` | Tabela bramki byla uszkodzona | error | subsystem | yes | yes | gate_alarm |
| `gate.alarmMapSaveFailed` | Tabela bramki nie zapisuje sie | error | subsystem | yes | yes | gate_alarm |
| `gate.alarmUnknownValues` | Nieznane wartosci z centrali | warning | subsystem | yes | no | gate_alarm |
| `gate.alarmCmdRefused` | Odrzucone polecenia alarmu | warning | subsystem | yes | no | gate_alarm |
| `gate.alarmCmdDropped` | Polecenia porzucone przy State 0 | warning | subsystem | yes | no | gate_alarm |
| `gate.alarmCmdUnconfirmed` | Polecenia alarmu niepotwierdzone | warning | subsystem | yes | no | gate_alarm |
| `gate.alarmMsgOversize` | Za dlugie wiadomosci MQTT alarmu | warning | subsystem | yes | no | gate_alarm |
| `gate.alarmMapFull` | Pelna tabela bramki | warning | subsystem | yes | no | gate_alarm |
| `gate.alarmJablotron` | Obiekty Jablotron nie dzialaja | warning | subsystem | yes | yes | gate_alarm |
<!-- fault-catalog end -->
