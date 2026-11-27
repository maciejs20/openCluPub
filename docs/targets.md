# Cele kompilacji

Lista płytek, na które buduje się firmware. Wszystkie dane płytki – piny, układy, rozmiary pamięci, limity – są
w jednym miejscu: w pliku `src/bsp/boards/<katalog>/board_spec.h`. Plik `board.ini` obok niego zawiera środowiska
PlatformIO (`env`). Zasady budowania i wybierania funkcji opisuje [architektura.md](architektura.md).

Uwagi do poszczególnych płytek: [boards/waveshare_s3_lcd43.md](boards/waveshare_s3_lcd43.md),
[boards/esp32s3_devkit.md](boards/esp32s3_devkit.md), [boards/waveshare_s3_rs485can.md](boards/waveshare_s3_rs485can.md),
[boards/kc868_a2v3.md](boards/kc868_a2v3.md), [boards/kc868_a8.md](boards/kc868_a8.md). Opis sprzętu każdej płytki
jest w [HARDWARE.md](../HARDWARE.md). Ten plik zawiera tabelę celów, limity, piny dla wtyczek oraz opis kompilacji
i wgrywania.

Na sprzęcie sprawdzono dwie płytki: Kincony KC868-A2v3 i Waveshare ESP32-S3-Touch-LCD-4.3. Pozostałe są
tylko kompilowane i objęte testami automatycznymi.

**PSRAM.** Każda płytka z ESP32-S3 musi mieć PSRAM. Jeśli układ go nie ma, kontrola przy starcie zgłasza błąd
`psram_missing`. Płytka bez PSRAM może być tylko celem LITE: bez Lua, ekranu, SmartPanelu i partycji z grafiką.
Jedyną taką płytką jest Kincony KC868-A8.

## 1. Tabela celów

Rodzaj obrazu wynika z pola `Firmware` wariantu płytki:

- **pełny** (`full`) – emulacja CLU ze skryptami Lua,
- **LITE** (`lite`) – emulacja CLU z silnikiem statycznym zamiast Lua,
- **moduł TF-Bus** (`tfbus`) – płytka jest jednym modułem na magistrali TF-Bus prawdziwego CLU,
- **bramka alarmowa** (`gatealarm`, od 1.20.0) – emulacja CLU_GATE_ALARM ze skryptami Lua, bez modułów TF-Bus.

Rozmiar obrazu to plik `firmware.bin` wersji 1.9.0. Zajętość liczona jest względem jednego slotu aplikacji.

| Środowisko | Rodzaj | Płytka | Układ | Flash / PSRAM | Sieć | Tablica partycji | Obraz | Zajętość slotu |
|---|---|---|---|---|---|---|---|---|
| `waveshare-s3-lcd43-n16r8` (domyślne; także `-ota`, `-test`) | pełny | Waveshare ESP32-S3-Touch-LCD-4.3 | ESP32-S3-WROOM-1-N16R8 | 16 MB / 8 MB | Wi-Fi | `16mb_ota_assets.csv` | 3 217 609 B | 61,4 % z 5 MB |
| `esp32s3-devkit-n16r8` | pełny | ESP32-S3-DevKitC-1 N16R8 (albo zgodny klon) | ESP32-S3-WROOM-1-N16R8 albo zgodny moduł N16R8 | 16 MB / 8 MB | Wi-Fi | `16mb_ota.csv` | 2 656 213 B | 50,7 % z 5 MB |
| `esp32s3-devkit-n16r8-gatealarm` | bramka alarmowa | ESP32-S3-DevKitC-1 N16R8 (albo zgodny klon) | ESP32-S3-WROOM-1-N16R8 albo zgodny moduł N16R8 | 16 MB / 8 MB | Wi-Fi | `16mb_ota.csv` | 2 141 221 B (1.20.0) | 40,8 % z 5 MB |
| `waveshare-s3-rs485can-n16r8` (także `-ota`) | pełny | Waveshare ESP32-S3-RS485-CAN | ESP32-S3R8 + W25Q128 | 16 MB / 8 MB | Wi-Fi | `16mb_ota.csv` | 2 662 429 B | 50,8 % z 5 MB |
| `waveshare-s3-rs485can-n16r8-gatealarm` | bramka alarmowa | Waveshare ESP32-S3-RS485-CAN | ESP32-S3R8 + W25Q128 | 16 MB / 8 MB | Wi-Fi | `16mb_ota.csv` | 2 147 221 B (1.20.0) | 41,0 % z 5 MB |
| `waveshare-s3-rs485can-n16r8-tfbus` | moduł TF-Bus | Waveshare ESP32-S3-RS485-CAN | ESP32-S3R8 + W25Q128 | 16 MB / 8 MB | Wi-Fi | `16mb_ota.csv` | 1 566 345 B | 29,9 % z 5 MB |
| `kc868-a2v3-n16r8` (także `-ota`) | pełny | Kincony KC868-A2v3 | ESP32-S3-WROOM-1 N16R8 | 16 MB / 8 MB | Ethernet W5500 (SPI), DHCP, bez Wi-Fi | `16mb_ota.csv` | 2 441 833 B | 46,6 % z 5 MB |
| `kc868-a2v3-n16r8-gatealarm` | bramka alarmowa | Kincony KC868-A2v3 | ESP32-S3-WROOM-1 N16R8 | 16 MB / 8 MB | Ethernet W5500 (SPI), DHCP, bez Wi-Fi | `16mb_ota.csv` | 1 811 209 B (1.20.0) | 34,5 % z 5 MB |
| `kc868a8-n4` | LITE | Kincony KC868-A8 V1.4 | ESP32-WROOM-32 | 4 MB / brak | Ethernet LAN8720 (RMII), DHCP, bez Wi-Fi | `4mb_ota.csv` | 1 754 750 B | 89,3 % z 1 920 KB |

Uwagi do tabeli:

- PSRAM 8 MB jest typu octal. Tablice `16mb_*.csv` są w `platform/partitions/`, a `4mb_ota.csv` w
  `src/bsp/boards/partitions/`.
- Ekran: Waveshare Touch-LCD-4.3 ma panel RGB 800×480 z dotykiem GT911. KC868-A2v3 ma OLED SSD1306 128×64, który
  pokazuje ekran serwisowy przez 5 minut po starcie. Pozostałe płytki nie mają wyświetlacza.
- Obraz modułu TF-Bus na RS485-CAN to moduł `DIGITAL_INPUT_MINI_FM` na nadajniku płytki (UART1, TX 17 / RX 18 /
  DE 21).
- Każdy cel ma aktualizację przez sieć (OTA). Środowiska `-ota` i `-test` nie są budowane przez `build_all.sh`.
- Poza tabelą są środowiska `native` i `native_cov` do testów na komputerze.

Obrazy trafiają wyłącznie do `bin/<lite|full|tfbus|gatealarm>/<env>/<wersja>/`.

## 2. Funkcje i limity płytek

Funkcje płytki (`kFeatures`) i limity (`kLimits`) pochodzą ze specyfikacji. Tabele poniżej dotyczą obrazu pełnego,
a dla KC868-A8 obrazu LITE. Różnice obrazu modułu TF-Bus są opisane osobno.

| Funkcja | Waveshare LCD | DevKitC | RS485-CAN | KC868-A8 | KC868-A2v3 |
|---|---|---|---|---|---|
| ekran, dotyk, SmartPanel, partycja z grafiką, głębokie uśpienie, kanał podświetlenia | tak | nie | nie | nie | nie |
| Wi-Fi (`wifi`) | tak | tak | tak | nie | nie |
| Ethernet (`ethernet`) | nie | nie | nie | tak (RMII) | tak (W5500 na SPI, `eth_spi`) |
| emulacja CLU (`clu`) | tak | tak | tak | tak | tak |
| MQTT (`mqtt`) | tak | tak | tak | tak | tak |
| MQTT przez TLS (`mqtt_tls`) | tak | tak | tak | nie | tak |
| 1-Wire, ekspander I2C | tak | tak | tak | tak | tak |
| RS485, Modbus, pomiar ADC | tak | tak | tak | nie | tak |
| silnik Lua (`lua`); bez niego silnik statyczny | tak | tak | tak | nie | tak |
| PSRAM (`psram`) | tak | tak | tak | nie | tak |
| zegar RTC płytki (`rtc`) | nie | nie | tak (PCF85063) | nie | tak (DS3231) |
| dziennik na natywnym USB (`usb_console`) | nie | nie | nie | nie | tak |
| ekran serwisowy OLED (`oled_service`) | nie | nie | nie | nie | tak |
| odświeżanie strony przez WebSocket (`ws_push`) | tak | tak | tak | nie | tak |

Zegar RTC: czas jest odczytywany z układu przy starcie i zapisywany do niego po każdej synchronizacji SNTP oraz
po `SetDateTime` (odstępstwo A-110).

**Typy modułów** (`kModuleTypes`). Obraz zawiera tylko wybrane typy modułów TF-Bus: `IO_MODULE_DIN_8`,
`DIGITAL_INPUT_MINI_FM`, `ANALOG_DIN`, hub `ONE_WIRE` z czujnikami i `SMART_PANEL_FM_4`. Płytki Waveshare, DevKitC
i KC868-A2v3 mają wszystkie. KC868-A8 ma `IO_MODULE_DIN_8`, `DIGITAL_INPUT_MINI_FM` i `ONE_WIRE`. Każdy typ użyty
w stałym zestawie modułów płytki musi być wkompilowany.

Konsola serwisowa CLU (telnet, port 24) działa na każdej płytce z Lua. Obraz bez Lua jej nie ma (odstępstwo A-71).

| Najwięcej magistral (`BusMax`) | Waveshare LCD | DevKitC | RS485-CAN | KC868-A8 | KC868-A2v3 |
|---|---|---|---|---|---|
| UART (RS485) | 2, w tym nadajnik płytki | 2 | 2, w tym nadajnik płytki | 0 | 2, w tym nadajnik płytki |
| magistrale 1-Wire | 1 | 4 | 4 | 1 | 4 |
| własne magistrale I2C | 1 | 2 | 1 | 0 | 1 |

| Limit | Waveshare LCD | DevKitC | RS485-CAN | KC868-A8 | KC868-A2v3 | CLU |
|---|---|---|---|---|---|---|
| moduły TF-Bus | 48 | 48 | 48 | 2 (stały zestaw) | 48 | 48 |
| SmartPanele | 1 | 0 | 0 | 0 | 0 | – |
| czujniki 1-Wire: razem / na hub | 160 / 20 | 160 / 20 | 160 / 20 | 20 / 20 (A-105) | 160 / 20 | 160 / – |
| sloty obiektów | 400 | 400 | 400 | 80 | 400 | 400 |
| sterta Lua | 2 MB | 2 MB | 2 MB | 0 (bez Lua) | 2 MB | 2 MB |
| korutyny | 256 | 256 | 256 | 0 (bez Lua) | 256 | 256 |
| rezerwa wewnętrznej pamięci RAM dla skryptów (`script_reserve_internal`) | 24 KB | 24 KB | 24 KB | 24 KB | 24 KB | – |
| silnik statyczny: bufor linii / lista anomalii / oczekujące bloki | 0 / 0 / 0 | 0 / 0 / 0 | 0 / 0 / 0 | 512 B / 64 / 8 | 0 / 0 / 0 | – |
| silnik statyczny: najdłuższy tekst zmiennej użytkownika lub oczekującego bloku (`static_text_max`) | 0 | 0 | 0 | 700 B | 0 | – |
| odpowiedzi `req` czekające jednocześnie (`req_answer_slots`) | 4 | 4 | 4 | 1 | 4 | – |
| okres próbkowania pinów wejściowych (`pin_sample_ms`) | 10 ms | 10 ms | 10 ms | 10 ms | 10 ms | IO8 5 ms, DFM 2 ms (A-108) |
| kanały pinów ESP32 (`esp32_channels`) | 8 | 8 | 8 | 6 | 12 | – |
| instancje ekspanderów PCF857x (`pcf_instances`) | 10 | 10 | 10 | 2 | 10 | – |
| kanały MQTT / kanały Modbus | 16 / 32 | 16 / 32 | 16 / 32 | 4 / 0 | 16 / 32 | – |
| wpisy dziennika | 1000 | 1000 | 1000 | 8 | 1000 | – |
| `devices.json` / raport klienta / treść `POST /api/config` | 64 / 16 / 36 KB | 64 / 16 / 36 KB | 64 / 16 / 36 KB | 6 / 4 / 6 KB | 64 / 16 / 36 KB | – |
| wolna wewnętrzna sterta: minimum / najmniejszy blok | 24 / 8 KB | 24 / 8 KB | 24 / 8 KB | 12 / 4 KB | 24 / 8 KB | – |
| magazyn plików (TFTP, dzienniki CLU): na plik / razem | 512 KB / 2 MB | 512 KB / 2 MB | 512 KB / 2 MB | 24 / 36 KB | 512 KB / 2 MB | – |

Kanały pinów ESP32 obejmują pierwsze wolne piny z tabeli płytki. Na KC868-A2v3 jest ich 12, czyli po jednym na
każdy wolny pin, razem z przekaźnikami na GPIO39/40. Po przekroczeniu limitu slotów obiektów `OBJECT:new` zwraca
`nil`, tak jak CLU przy 400 obiektach.

**Obraz modułu TF-Bus (ALFA).** Komunikacja z CLU po magistrali TF-Bus zamiast przez sieć jest zaimplementowana wstępnie i nie była testowana. Autor włączy ją i dokończy, jeśli będzie zainteresowanie. Obraz jest budowany tylko dla płytki Waveshare ESP32-S3-RS485-CAN i na razie wyłącznie nasłuchuje magistrali. Kod emulacji `SMART_PANEL_FM_4` po TF-Bus jest w repozytorium, ale żadne środowisko go nie buduje. W obrazie `tfbus` włączona jest funkcja `tfbus_slave`, a wyłączone są `clu`, `lua`,
`mqtt`, `mqtt_tls`, `onewire`, `rs485`, `modbus`, `i2c_expander` i `adc_value`. Nie jest wkompilowany żaden typ
modułu CLU. Limity różnią się od obrazu pełnego: sterta Lua 0, korutyny 0, kanały Modbus 0, treść
`POST /api/config` najwyżej 24 KB.

**Obraz bramki alarmowej** (`-gatealarm`, od 1.20.0; DevKitC, RS485-CAN, KC868-A2v3). Object Manager widzi
CLU_GATE_ALARM: skrypty Lua, funkcje użytkownika, GATE Timer, obiekty Satel i atrapy Jablotron. Włączone są
`clu`, `lua`, `psram`, `gate_alarm`, `ws_push` oraz sieć, zegar RTC, konsola USB i ekran serwisowy jak w obrazie
pełnym tej płytki. Wyłączone są `mqtt`, `mqtt_tls`, `onewire`, `rs485`, `modbus`, `i2c_expander`, `adc_value`,
`smartpanel` i `display`; nie jest wkompilowany żaden typ modułu ani klasy CLU_ZWAVE_2. MQTT włączy następny etap,
do tego czasu obiekty Satel pokazują brak połączenia. Limity różnią się od obrazu pełnego: moduły TF-Bus 0, czujniki
1-Wire 1 / 1 (rozmiar tablicy korekty w kopii ustawień), kanały Modbus 0, treść `POST /api/config` najwyżej 24 KB.
Rozmiary bramki (`kGateAlarm`): 128 urządzeń, 32 strefy, 56 scen, 16 nieaktualnych tematów, nazwy do 96 B,
kolejka 16 poleceń.

**Stosy zadań** (`kStacks` w specyfikacji płytki). Funkcja `validate_stacks()` sprawdza, że każdy stos ma co
najmniej 3 KB, że rezerwa stosu C dla Lua mieści się poniżej stosu zadania `clu` i że stosy w PSRAM są tylko
na płytkach, których każdy wariant ma PSRAM. Stosy zadań `ui` (9 KB) i `net` (6 KB) są takie same na każdej
płytce i leżą w wewnętrznej pamięci RAM (`src/app/app_config.h`).

| Stos | Waveshare LCD | DevKitC | RS485-CAN | KC868-A8 | KC868-A2v3 |
|---|---|---|---|---|---|
| `grenton` | 24 KB | 24 KB | 24 KB | 20 KB | 24 KB |
| `httpd` | 8 KB | 8 KB | 8 KB | 6 KB | 8 KB |
| `loopTask` | 8 KB | 8 KB | 8 KB | 4 KB | 8 KB |
| `logcon` | 4 KB | 4 KB | 4 KB | 3 KB | 4 KB |
| `cluplug` | 6 KB | 6 KB | 6 KB | 6 KB | 6 KB |
| `cluio` | 6 KB | 6 KB | 6 KB | 6 KB | 6 KB |
| `mqtt_task` (klient MQTT, zawsze wewnętrzna pamięć RAM) | 6 KB | 6 KB | 6 KB | 4 KB | 6 KB |
| `tfbus` (tylko w obrazie modułu TF-Bus, zawsze wewnętrzna pamięć RAM) | 4 KB | 4 KB | 4 KB | 4 KB | 4 KB |
| `grenton`, `logcon`, `cluplug`, `cluio` w PSRAM | tak | tak | tak | nie | tak |
| `httpd` w PSRAM | nie | nie | nie | nie | nie |
| rezerwa stosu C dla Lua | 10 KB | 10 KB | 10 KB | 0 | 10 KB |

### Waveshare ESP32-S3-Touch-LCD-4.3

Sprzęt: [HARDWARE.md](../HARDWARE.md). Uwagi: [boards/waveshare_s3_lcd43.md](boards/waveshare_s3_lcd43.md).

Na płytce są: ekran, dotyk, ekspander CH422G, gniazdo karty SD, RS485 na GPIO15/16 (układ SP3485) i I2C na
GPIO8/9. Piny RS485 nie są dostępne dla wtyczek jako zwykłe piny, ale można ich użyć jako magistrali RS485
`"uart":"board"` ([clu-plugins.md](clu-plugins.md)). Domyślna magistrala: 1-Wire `ow1` na GPIO6, wyłączona.

Piny dostępne dla wtyczek:

<!-- board-pins:waveshare_s3_lcd43 begin -->
| GPIO | Złącze | Możliwości | Uwagi |
|---|---|---|---|
| 6 | Sensor (HY2.0 3P) | we, wy, analog, 1-Wire | – |
<!-- board-pins:waveshare_s3_lcd43 end -->

### ESP32-S3-DevKitC-1 N16R8

Uwagi: [boards/esp32s3_devkit.md](boards/esp32s3_devkit.md).

Płytka nie ma wyświetlacza, więc nie przyjmuje modułu SmartPanel (I-28). Domyślne magistrale, wszystkie
wyłączone: 1-Wire `ow1` na GPIO4, RS485 `rs485` na UART1 (TX 17 / RX 18 / DE 16), I2C `i2c1` (SDA 8 / SCL 9).

Piny dostępne dla wtyczek:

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

Uwagi: [boards/kc868_a8.md](boards/kc868_a8.md).

Wejścia DI1–DI8 i przekaźniki K1–K8 są podłączone przez układy PCF8574. Firmware widzi je jako wbudowane
instancje wtyczki PCF857x `din` i `rel` (porty wiąże się jako `din/di1`, `rel/k1`; [clu-plugins.md](clu-plugins.md)).
Sieć to Ethernet LAN8720.

Domyślna magistrala to 1-Wire `ow1` na GPIO14, włączona. Jest to jedyna magistrala 1-Wire tej płytki. Magistrali
RS485 nie ma, bo płytka nie ma nadajnika RS485.

Znany problem: po resecie linią EN (wgranie przez USB albo przycisk RST) łącze Ethernet zrywa się i wraca, dopóki
płytka nie zostanie odłączona od zasilania i włączona ponownie. Opis jest w
[boards/kc868_a8.md](boards/kc868_a8.md).

Stały zestaw modułów (`kFixedModules`, zablokowany, odstępstwo A-105):

- `IO_MODULE_DIN_8` na pozycji 1: wyjścia `dout0`–`dout7` na przekaźnikach `rel/k1`–`rel/k8`, wejścia
  `din0`–`din7` na wejściach `din/di1`–`din/di8`.
- `DIGITAL_INPUT_MINI_FM` na pozycji 2: hub `ONE_WIRE` dla najwyżej 20 czujników `ONEW_SENSOR` na magistrali
  `ow1`. Jego wejścia dostają po kolei wolne wejścia płytki z listy `kFreeInputs`: `din0` → `esp32/gpio13`
  (TEM/HUMI 2#), `din1` → `esp32/gpio32` (TEM/HUMI 3#). GPIO33, 34 i 35 zostają wolne.

Piny dostępne dla wtyczek:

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

Sprzęt: [HARDWARE.md](../HARDWARE.md). Uwagi: [boards/waveshare_s3_rs485can.md](boards/waveshare_s3_rs485can.md).

Specyfikacja: `src/bsp/boards/waveshare_s3_rs485can/board_spec.h` (identyfikator `waveshare-s3-rs485can`).
Środowiska: `waveshare-s3-rs485can-n16r8`, `waveshare-s3-rs485can-n16r8-ota` i
`waveshare-s3-rs485can-n16r8-tfbus`. Nie ma środowiska `-test`.

**Wariant.** ESP32-S3R8 z pamięcią W25Q128JVSI: 16 MB flash, 8 MB PSRAM octal w układzie, OTA, tablica partycji
`16mb_ota.csv` (bez wyświetlacza i bez partycji z grafiką).

**Funkcje, typy modułów, limity i stosy** są takie jak na DevKitC, z dodatkiem zegara RTC (tabele wyżej). Nie ma
zadania `ui`, zadanie `clu` działa na rdzeniu 1. Moduł `SMART_PANEL_FM_4` jest odrzucany, bo płytka nie ma
wyświetlacza (I-28). Ekranu OLED nie ma.

**Najwięcej magistral:** UART 2 (UART1 to nadajnik płytki, UART2 jest wolny dla własnej magistrali RS485 na pinach
złącza), 1-Wire 4, własne I2C 1 (I2C0 to magistrala płytki z układem RTC).

**Piny zajęte przez płytkę:** GPIO0 – przycisk BOOT; 15/16 – CAN TXD/RXD (TJA1051, nieużywany); 17/18/21 – RS485
TXD/RXD/DE (SP3485, izolowany); 19/20 – USB-Serial-JTAG (USB-C); 38/39 – I2C płytki SCL/SDA; 40 – przerwanie
PCF85063; 43/44 – konsola UART0 na P1-5/P1-7 (bez mostka USB-UART). W tabeli nie ma: 22–25 (brak w układzie),
26–32 (flash), 33–37 (PSRAM), 41, 42 i 45–48 (niepodłączone; 45 i 46 to piny rozruchowe). Złącza P1 i J4 są
wlutowane i dostępne. GPIO11–14 mają tylko ADC2, którego używa Wi-Fi, więc nie nadają się na wejście analogowe.

**I2C** (`kI2cReserved`): adres 0x51 zajmuje PCF85063, zegar RTC płytki. Magistralę płytki (GPIO39 SDA / 38 SCL)
uruchamia `bsp::init()`, a kontrola przy starcie musi znaleźć układ pod adresem 0x51. Magistrala nie jest
wyprowadzona na złącze, więc ekspandera na magistrali `"board"` nie da się podłączyć.

**Sieć:** Wi-Fi. **Wyświetlacz:** brak. **Urządzenia płytki dla wtyczek:** brak.

**Domyślne magistrale** (`kDefaultBuses`), wszystkie wyłączone: `rs485` na nadajniku płytki (w pliku magistrali
`"uart":"board"`), `ow1` na GPIO4 (P1-11), `i2c1` na SDA 8 (P1-19) / SCL 9 (P1-20).

Piny dostępne dla wtyczek:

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

**RS485 z linią DE.** Pin DE ma w specyfikacji rolę `Role::Rs485De` (w JSON `rs485_de`). Wtyczka RS485
(`src/plugins/rs485/rs485_plugin.cpp`) przekazuje go sterownikowi UART płytki jako linię kierunku. Gdy
specyfikacja nie ma takiego pinu, kierunek przełącza sam nadajnik, tak jak na Touch-LCD-4.3. Tryb półdupleksu
i polaryzacja linii są takie same jak dla magistrali z DE na DevKitC.

**RTC** (odstępstwo A-110). Sterownik `src/bsp/pcf85063/` pracuje na magistrali I2C płytki pod adresem 0x51.
Linia przerwania GPIO40 nie jest używana. Przeliczanie rejestrów i reguła poprawności czasu są w bibliotece
`platform/lib/core/core_rtc_time/`, która nie zależy od sprzętu i ma testy na komputerze. Czas jest poprawny, gdy
flaga zatrzymania oscylatora jest wyzerowana, każde pole mieści się w zakresie, a wynik jest nie mniejszy niż
`kMinValidEpoch` (1 700 000 000).

Zachowanie jest takie samo na każdej płytce z RTC:

- `bsp::init()` odczytuje układ po uruchomieniu I2C. Poprawny czas staje się czasem systemowym (UTC), zanim
  zadanie `net` uruchomi SNTP.
- Po każdej synchronizacji SNTP i po `SetDateTime` czas systemowy jest zapisywany do układu.
- Brak układu albo błąd I2C to usterka sprzętu (`hw.rtc`, `/health/ready` w stanie `degraded`).
- Działający układ bez poprawnego czasu (pierwsze uruchomienie, brak baterii) to tylko ostrzeżenie na stronie
  Status (`hw.rtc_time_valid`). Znika po synchronizacji SNTP albo po `SetDateTime`.
- Pole `time.source` w `/api/status` podaje źródło czasu: `"none"`, `"rtc"`, `"ntp"`, `"set"` (po `SetDateTime`)
  albo `"kept"` (zegar zachowany przez programowy restart). Pole jest na każdej płytce.

**CAN** nie jest używany, bo CLU nie ma CAN. GPIO15/16 są zarezerwowane.

**Ustawienia.** Płytka nie dodaje żadnego pola ustawień ani nie zmienia wartości domyślnych: łącze `wifi`, tryb
punktu dostępowego `fallback`, tożsamość `gate-modbus` dozwolona, bo płytka ma Modbus. API JSON jest takie samo
jak na pozostałych płytkach.

### Kincony KC868-A2v3

Sprzęt: [HARDWARE.md](../HARDWARE.md). Uwagi: [boards/kc868_a2v3.md](boards/kc868_a2v3.md).

Specyfikacja: `src/bsp/boards/kc868_a2v3/board_spec.h` (identyfikator `kc868-a2v3`). Środowiska:
`kc868-a2v3-n16r8` i `kc868-a2v3-n16r8-ota`. Nie ma środowiska `-test`. Płytka jest sprawdzona na sprzęcie.

**Wariant.** ESP32-S3-WROOM-1 N16R8: 16 MB flash QIO, 8 MB PSRAM octal, OTA, sloty aplikacji po 5 MB, magazyn
plików 512 KB na plik i 2 MB razem, tablica partycji `16mb_ota.csv`. Płytka, która wystartuje bez PSRAM, zgłasza
`psram_missing`.

**Funkcje, typy modułów, limity i stosy:** tabele wyżej. Wi-Fi jest wyłączone, sieć to Ethernet na W5500, zegar
RTC to DS3231. Nie ma zadania `ui`, zadanie `clu` działa na rdzeniu 1. Moduł `SMART_PANEL_FM_4` jest
odrzucany (I-28). Limity są takie jak na DevKitC, poza liczbą kanałów pinów ESP32 (12 zamiast 8).

**Najwięcej magistral:** UART 2 (UART1 to nadajnik płytki, UART2 wolny dla własnej magistrali RS485), 1-Wire 4,
własne I2C 1 (I2C0 to magistrala płytki).

**Piny zajęte przez płytkę:** GPIO0 – przycisk S2; 1/2 – W5500 RST/INT; 41/42/43/44 – W5500 CS/SCLK/MOSI/MISO;
3, 45, 46 – piny rozruchowe; 7/15 – RS485 TXD/RXD (nadajnik płytki, bez DE); 11–14 i 21 – microSD (nieużywana);
19/20 – USB-Serial-JTAG (USB-C); 35–37 – PSRAM; 47/48 – I2C płytki SCL/SDA (złącze P8). W tabeli nie ma: 22–25
(brak w układzie), 26–32 (flash), 33/34 (niewyprowadzone z modułu).

Przekaźniki K1/K2 (GPIO40/39) załącza stan wysoki. Wejścia DI1/DI2 (GPIO16/17) mają stan niski przy zwartym
styku („aktywne niskim”). GPIO9/10 to UART gniazda modułu GSM (P4); są oferowane jako wolne piny.

**Konsola.** GPIO43/44, czyli piny UART0, zajmuje W5500, więc płytka nie ma konsoli szeregowej na UART. Dziennik
jest wysyłany na natywny port USB-C (USB-Serial-JTAG, funkcja `usb_console`, `platform/src/core/log_usb.cpp`).
Dziennik na stronie WWW, telnet 23 i `/api/logs` działają jak na każdej płytce.

**I2C** (`kI2cReserved`): 0x3C – wyświetlacz OLED SSD1306 (ekran serwisowy), 0x50 – EEPROM płytki (24C64),
0x68 – DS3231 (zegar RTC płytki). Złącze P8 wyprowadza magistralę płytki, więc ekspander PCF857x na magistrali
`"board"` działa pod każdym adresem poza 0x3C. Adres 0x3C to także adres PCF8574A z ustawieniem A2 A1 A0 = 1 0 0.

**Sieć.** Ethernet W5500 na SPI z zegarem 20 MHz. Jedyne łącze to `eth`, jedyny tryb punktu dostępowego to
`service`. Pierwsza konfiguracja odbywa się przez Ethernet z adresem z DHCP. Sterownik:
`platform/src/net/link/eth_w5500.cpp` (funkcja `eth_spi`); część wspólna ze sterownikiem RMII:
`platform/src/net/link/eth_common.cpp`.

**Domyślne magistrale** (`kDefaultBuses`), wszystkie wyłączone: `rs485` na nadajniku płytki (`"uart":"board"`,
bez pinu DE), `ow1` na GPIO18 (P6 TMP1), `ow2` na GPIO8 (P6 TMP2). Domyślnej własnej magistrali I2C nie ma.

**Zestaw modułów.** Płytka ma jeden stały moduł fabryczny `IO_MODULE_DIN_8` na pozycji 1, o nazwie
`INTERNAL_IO_MODULE_DIN_8`. Jego cztery powiązania odpowiadają okablowaniu płytki:

| Port modułu | Źródło | Zacisk |
|---|---|---|
| `dout0` | `esp32/gpio40` | przekaźnik K1 |
| `dout1` | `esp32/gpio39` | przekaźnik K2 |
| `din0` | `esp32/gpio16` | wejście DI1 |
| `din1` | `esp32/gpio17` | wejście DI2 |

Zestaw jest zablokowany: nazwy modułu i jego powiązań nie da się zmienić, a pozostałe dwanaście portów modułu
zostaje pustych. Zapis, który zmienia albo usuwa powiązanie, jest odrzucany (`PUT /api/grenton/devices`). Kanały
ESP32 tych czterech pinów zachowują tryb (`dout` / `din`) i odwrócenie (DI1/DI2 odwrócone: styk zwarty = 1).
`PUT /api/plugins/config?id=esp32` i przywrócenie kopii ustawień, które próbują to zmienić, dostają odpowiedź
„kanał jest na stałe podpięty do modułu płytki – nie można zmienić trybu ani odwrócenia”. Plik zmieniony ręcznie
jest naprawiany przy starcie. Strona WWW pokazuje te powiązania i kanały tylko do odczytu („stałe podpięcie
płytki”).

Zestaw jest otwarty: za modułem fabrycznym można dodawać kolejne moduły, a pozostałe piny konfiguruje się
normalnie.

**RTC DS3231** (odstępstwo A-110). Zachowanie jest takie samo jak dla PCF85063 na RS485-CAN. Przeliczanie
rejestrów jest w `platform/lib/core/core_rtc_ds3231` (`ds3231_time.h`), sterownik w `src/bsp/ds3231/` (adres
0x68). Sterownik wybiera `bsp.cpp` na podstawie pola `rtc_chip` specyfikacji. Budowany jest tylko układ wskazany
w specyfikacji. Czas z układu jest odrzucany, gdy układ pracuje w trybie 12-godzinnym, ma ustawiony bit stulecia
albo flagę zatrzymania oscylatora, gdy pola nie są poprawnym BCD lub są poza zakresem, albo gdy wynik jest
mniejszy niż `kMinValidEpoch`.

**Ekran serwisowy OLED** (funkcja `oled_service`). Ekran tylko do odczytu pokazuje adres IP albo „brak sieci”,
wersję firmware, stan Grentona, usterki i liczbę minut do wygaszenia. Świeci przez 5 minut po starcie, potem
gaśnie, żeby się nie wypalał. Naciśnięcie przycisku S2 (GPIO0) zapala go ponownie na 5 minut z aktualnymi
danymi. Brak wyświetlacza jest zgłaszany w `/health/ready` (`oled`).

**Ustawienia.** Płytka nie dodaje pól ustawień: łącze `eth` i tryb punktu dostępowego `service`, jak na
KC868-A8.

**Odstępstwa od CLU.** Płytka nie wnosi nowych. Ethernet, przekaźniki, wejścia, 1-Wire i `IO_MODULE_DIN_8` to
funkcje samego CLU, zegar RTC to A-110, a OLED, karta microSD i modem nie są elementami CLU.

Piny dostępne dla wtyczek:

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

### Pierwsze uruchomienie płytki

Kompilację, wgrywanie, aktualizację przez sieć i zrzut pamięci opisuje rozdział 6. Po pierwszym uruchomieniu
sprawdź:

- linie `mem:` w dzienniku startu,
- rozmiar pamięci flash i PSRAM zgodny z tabelą celów,
- płytkę, wariant i wersję firmware w `/health/ready` i na stronie Przegląd,
- test każdej włączonej domyślnej magistrali w zakładce „Płytka”.

## 3. Uwagi o podłączeniu

- **RS485.** Nadajnik 3,3 V (MAX3485, SP3485) z automatycznym przełączaniem kierunku albo z pinem DE.
  Terminator 120 Ω na obu końcach linii. Wspólna masa urządzeń. Nadajnik 5 V wymaga konwertera poziomów na
  linii RX.
- **1-Wire.** Rezystor podciągający 4,7 kΩ między linią danych a 3,3 V.
- **DevKitC.** Piny z ADC2 i dioda RGB: [boards/esp32s3_devkit.md](boards/esp32s3_devkit.md).

## 4. Co widać w Object Managerze

- Limity są takie jak w CLU. Wyjątkiem jest moduł SmartPanel: najwyżej jeden (I-8), a na płytce bez wyświetlacza
  żaden (I-28).
- Płytki z Ethernetem: jeśli przy ustawieniach fabrycznych płytka nie dostanie adresu w ciągu 60 s od startu,
  przechodzi w tryb serwisowy (A-61). Punktu dostępowego nie ma, bo te płytki nie mają Wi-Fi. W trybie
  serwisowym nie działa emulacja CLU, wtyczki ani MQTT.
- Polecenie telnet `phyinfo` na płytkach z Wi-Fi: I-3.
- Modbus: transport RTU i kanały rejestrów na portach modułów działają. Tożsamość GATE włącza ustawienie
  `grenton_identity` = `gate-modbus` na płytkach z funkcją `modbus`. Obejmuje obiekt CLU bramy, `ModbusRTU`,
  tryb slave RTU oraz Modbus TCP (`ModbusClient`, `ModbusServer`); szczegóły w [zgodnosc.md](zgodnosc.md). Nie
  sprawdzono tego z prawdziwą bramą GATE.

## 5. Dodawanie płytki

1. **Specyfikacja** `src/bsp/boards/<katalog>/board_spec.h`: każdy wyprowadzony GPIO w `kPins` (jeden wpis
   w linii, z rolą i możliwościami; bez pinów pamięci flash i PSRAM), funkcje płytki, zarezerwowane adresy I2C,
   urządzenia, interfejsy sieciowe, liczba magistral, domyślne magistrale, `kFeatures`, `kModuleTypes`, `kLimits`
   (każde pole; liczbę pól sprawdza `platform/scripts/build/check_targets.py`), warianty i tabela stosów
   `kStacks`. Źródła danych podaj w komentarzu na początku pliku. Funkcje `validate()` i `validate_stacks()`
   muszą przejść. Każdy fakt o płytce trafia do specyfikacji, nigdy do warunku w innym miejscu kodu.
2. **`board.ini`**: jedno środowisko na wariant, o nazwie `<płytka>-n<flash>[r<psram>]`. Baza układu to
   `esp32s3_base` dla ESP32-S3 albo `esp32_classic_base` dla ESP32. Ustaw `-DOPENCLU_BOARD=<katalog>`,
   `-DOPENCLU_VARIANT=<id>`, tablicę partycji, rozmiar pamięci flash i listę `lib_ignore`, którą wypisuje
   `platform/scripts/build/board_features.py`.
3. **Tablica partycji** w `src/bsp/boards/partitions/` – tylko wtedy, gdy żadna istniejąca nie pasuje.
4. **Sterownik**: w razie potrzeby nowy sterownik w `src/bsp/` i wiersz funkcji w `scripts/build/features.py`.
5. **Test**: przypadek w teście `test_board_spec` uruchamianym na komputerze.
6. **Dokumentacja**: sekcja w tym pliku ze znacznikami `<!-- board-pins:<katalog> begin -->` i
   `<!-- board-pins:<katalog> end -->`, potem `python3 scripts/gen/board_docs.py`. Do tego plik
   `docs/boards/<katalog>.md`.
7. **Kompilacja**: `python3 platform/scripts/build/check_targets.py` i `bash platform/scripts/build/build_all.sh`
   bez ostrzeżeń z kodu projektu.
8. **Pierwsze wgranie**: sprawdzenia z punktu „Pierwsze uruchomienie płytki”.

Tabele pinów w tym pliku generuje `scripts/gen/board_docs.py` ze specyfikacji płytek. Nie zmieniaj ich ręcznie.
`python3 scripts/gen/board_docs.py --check` kończy się błędem, gdy tabela jest nieaktualna.

## 6. Kompilacja i wgrywanie

Kompilacja jest sprawdzona na Linuksie. Wgrywać można z każdego komputera, który widzi katalog projektu, skryptem
`platform/scripts/flash/flash.py`.

### Kompilacja

| Co | Polecenie |
|---|---|
| wszystkie cele | `bash platform/scripts/build/build_all.sh` |
| jeden cel | `pio run -e <env>`, np. `pio run -e esp32s3-devkit-n16r8` |

- Obrazy trafiają do `bin/<lite|full|tfbus|gatealarm>/<env>/<wersja>/`, np. `bin/full/waveshare-s3-lcd43-n16r8/1.9.0/`
  albo `bin/lite/kc868a8-n4/1.9.0/`. Zestaw zawiera `firmware.bin`, bootloader, tablicę partycji, `assets.bin`
  (na płytkach z grafiką), `flash_args`, `upload.sh` (`./upload.sh --port <port>` wgrywa zestaw przez USB),
  `target.json`, `FLASH_USB.txt` i `firmware.elf`.
- Podkatalog `lite`, `full`, `tfbus` albo `gatealarm` wynika z pola `Firmware` wariantu w specyfikacji płytki. Numer wersji
  to pierwszy nagłówek w `CHANGELOG.md`. Układ katalogów wyznacza `platform/scripts/build/bin_layout.py`.
- `build_all.sh` buduje dziewięć celów z tabeli (bez `-ota` i `-test`). Dla każdego wypisuje jedną linię: wynik,
  zajętość RAM i flash oraz kontrolę ramek stosu.
- Ponowna kompilacja tej samej wersji nadpisuje tylko jej katalog. Inne wersje zostają.
- Dowiązanie `bin/<rodzaj>/<env>/current` i plik `CURRENT.txt` wskazują najwyższą obecną wersję, więc
  zbudowanie starszej wersji ich nie cofa. Skrypty biorą wersję z `--version`, a gdy jej nie podasz – z
  `current`, a w ostatniej kolejności najwyższą. `flash.py` czyta `CURRENT.txt`, bo dowiązania mogą nie działać
  na udziale sieciowym.
- Nie uruchamiaj dwóch kompilacji naraz w tym samym katalogu.
- Własne flagi kompilacji można dodać bez zmiany plików repozytorium. W `platformio_local.ini` (plik poza
  repozytorium, czytany po `platformio.ini`) zdefiniuj sekcję `[private_build]` z kluczem `src_flags`. Każda
  płytka dopisuje tę wartość do swoich `build_src_flags`. Wynik sprawdzisz poleceniem
  `pio project config --json-output`.
- Flagi, które przełączają kod: `-DPLATFORM_STARTUP_PORTAL=1` (rejestracja w startupPortal, Z-932) i
  `-DOPENCLU_EXPERIMENTAL_BUILD=1` (obraz eksperymentalny: magistrala RS485, kanały Modbus i tożsamość
  CLU_GATE_MODBUS na płytkach z funkcjami `rs485` i `modbus`, op. 2026-11-27, Z-991). Obie są domyślnie wyłączone,
  obraz publiczny nie ustawia żadnej. Przykład sekcji prywatnej kompilacji:
  `[private_build]` z `src_flags = -DPLATFORM_STARTUP_PORTAL=1 -DOPENCLU_EXPERIMENTAL_BUILD=1`.

Kompilacja innej wersji (commit, tag, gałąź) w osobnym katalogu roboczym:

```
git worktree add ~/pio-build/wt-<wersja> <commit albo tag>
cd ~/pio-build/wt-<wersja> && bash platform/scripts/build/build_all.sh
git worktree remove --force ~/pio-build/wt-<wersja>
```

### Wgrywanie (USB albo sieć)

`python3 platform/scripts/flash/flash.py` wykonuje wszystkie kontrole i wgrywa zestaw. Potrzebuje programu
`esptool` w ścieżce (`pip install esptool` albo `brew install esptool`). Pierwszy argument to środowisko i jest
wymagany. Port USB podajesz w `--port`; listę portów pokaże `ls /dev/cu.*` (macOS) albo `ls /dev/ttyUSB*`
(Linux).

| Co | Polecenie |
|---|---|
| cele i wersje obecne w `bin/` | `python3 platform/scripts/flash/flash.py --list` |
| USB, bieżąca wersja | `python3 platform/scripts/flash/flash.py waveshare-s3-lcd43-n16r8 --port /dev/cu.usbmodemXXXX` |
| USB, wybrana wersja, bez grafiki | `python3 platform/scripts/flash/flash.py waveshare-s3-lcd43-n16r8 --version 1.9.0 --port /dev/cu.usbmodemXXXX --no-assets` |
| USB, inna płytka | `python3 platform/scripts/flash/flash.py esp32s3-devkit-n16r8 --port /dev/ttyUSB0` |
| sieć (OTA), dowolny cel | `OPENCLU_ADMIN_PASSWORD=<hasło> python3 platform/scripts/flash/flash.py <env> --ota <adres>` |
| kontrola bez wgrywania | dodaj `--dry-run` |

| Opcja | Znaczenie |
|---|---|
| `--version <wersja>` | wersja zestawu; domyślnie `current`, a bez niego najwyższa |
| `--dir <katalog>` | katalog zestawu zamiast `bin/<rodzaj>/<env>/<wersja>`, np. skopiowany zestaw |
| `--list` | wypisuje cele i wersje obecne w `bin/` |
| `--port <port>` | port szeregowy (USB) |
| `--baud <prędkość>` | prędkość portu, domyślnie 921600 |
| `--ota <adres>` | wgranie przez sieć (`/api/ota`) zamiast przez USB |
| `--http-port <port>` | port HTTP urządzenia, domyślnie 80 |
| `--password <hasło>` | hasło administratora; domyślnie ze zmiennej `OPENCLU_ADMIN_PASSWORD` |
| `--timeout <s>` | OTA: limit czasu połączenia, domyślnie 120 s |
| `--firmware <plik>` | OTA: inny plik obrazu, bez kontroli `target.json` |
| `--no-assets` | bez partycji z grafiką (czcionki, skórki): USB zostawia ją bez zmian, OTA nie wysyła `assets.bin`, nawet gdy grafika w urządzeniu jest inna |
| `--dry-run` | tylko kontrole i polecenia `esptool`, bez urządzenia |
| `--erase-all` | kasuje całą pamięć, także ustawienia i pliki użytkownika (`nvs`, `storage`); zwykle niepotrzebne |
| `--new-board` | USB: zgoda na obraz innej płytki niż ta, której obraz jest w urządzeniu |
| `--move-storage` | zgoda na tablicę partycji, która przenosi partycję `storage`; pliki z tej partycji przepadają, ustawienia (`nvs`) zostają |
| `--force` | OTA: pomija kontrolę nazwy projektu w obrazie |
| `--switch` | OTA: zgoda na obraz innego produktu |

- Przed wgraniem skrypt sprawdza układ i rozmiar pamięci flash względem obrazu, tablicę partycji w urządzeniu
  i znacznik płytki w obrazie. Obraz innej płytki niż ta w urządzeniu jest odrzucany, chyba że podasz
  `--new-board`. Bez `--erase-all` ustawienia i pliki zostają.
- Skrypt wgrywa też `assets.bin` (czcionki i skórki) i sprawdza jego wersję oraz adresy. Wszystkie dane bierze
  z zestawu (`flash_args`, `partitions.csv`, `assets_version`), więc wystarczy dostęp do katalogu projektu, np.
  przez udział sieciowy.
- Aktualizacja przez sieć wymienia `firmware.bin`, a także `assets.bin`, jeśli grafika w urządzeniu różni się od
  zestawu. Grafika jest wysyłana przed firmware, jeśli działający firmware ją przyjmuje, a w przeciwnym razie po
  restarcie. Nowa grafika zaczyna działać bez restartu. Na stronie WWW: Serwis → Aktualizacja firmware →
  „Grafika i czcionki (assets.bin)”.
- Tylko zmiana tablicy partycji wymaga wgrania przez USB.
- Nowy firmware jest potwierdzany po 60 s poprawnej pracy. Awaria przed upływem tego czasu cofa urządzenie do
  poprzedniej wersji.

### Zrzut pamięci po awarii

Skrypt `platform/scripts/flash/coredump.py` pobiera zrzut tym samym programem `esptool` co `flash.py`. W
`--version` podaj wersję, która działała na urządzeniu (domyślnie `current`, a bez niego najwyższa):

```
python3 platform/scripts/flash/coredump.py waveshare-s3-lcd43-n16r8 --version 1.9.0 --port /dev/cu.usbmodemXXXX
OPENCLU_ADMIN_PASSWORD=<hasło> python3 platform/scripts/flash/coredump.py waveshare-s3-lcd43-n16r8 --version 1.9.0 --ota <adres>
```

Plik `coredump.bin` trafia do katalogu projektu (nazwę zmienia `--out`). Analiza wymaga narzędzi PlatformIO:

```
python3 platform/scripts/flash/coredump.py waveshare-s3-lcd43-n16r8 --version 1.9.0 --analyze-only coredump.bin
```

- `--analyze` uruchamia analizę od razu po pobraniu.
- Analiza potrzebuje pliku `firmware.elf` tej samej wersji. Jest w zestawie
  (`bin/<rodzaj>/<env>/<wersja>/firmware.elf`); inny plik wskażesz przez `--elf <plik>`. Bez niego w wyniku nie
  ma nazw funkcji.
- `--ignore-sha` pozwala na analizę z plikiem ELF zbudowanym ponownie z tego samego commita. Skrypt ostrzega, że
  nazwy mogą się nie zgadzać, jeśli kod się różni.
- Wynik pokazuje zadanie, które uległo awarii (`Crashed task`), ślad stosu (`CURRENT THREAD STACK`) i tabelę
  stosów zadań.
- Po 4 awariach z rzędu openClu startuje w trybie bezpiecznym: bez interfejsu na ekranie, ale z siecią, stroną
  WWW i OTA. Wgraj wtedy poprawiony obraz przez sieć albo USB.
