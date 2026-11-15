# openClu hardware: supported targets and what the firmware drives

Every board the firmware is built for (the board directories `src/bsp/boards/<dir>/`) and what the firmware can
drive on it. Facts come only from the board files (`board_spec.h`, `board.ini`), [docs/targets.md](docs/targets.md)
and `docs/boards/*.md`. [docs/targets.md](docs/targets.md) is the build and variant table (envs, images, limits,
stacks, pins offered to plugins, build and flash); this file is the capability listing. Any change to a board spec, a
board feature, a driver or a plugin capability updates this file in the same change.

Test state (operator statement 2026-11-15): hardware-tested boards are the Kincony KC868-A2v3 and the Waveshare
ESP32-S3-Touch-LCD-4.3; the ESP32-S3-DevKitC-1, the Waveshare ESP32-S3-RS485-CAN and the KC868-A8 (LITE) are only
built and covered by the automated tests (the LITE env builds again in 0.16.0, Z-716).

The Kincony KC868-A2v3 is a target since 0.5.17 (ch. 6; the OLED service screen since 0.5.28).
The Waveshare ESP32-S3-RS485-CAN is a target since 0.5.14 (ch. 5). The Kincony KC868-A8 is back as the LITE target (board spec 0.5.2, ch. 4).

## 1. Overview

| | Waveshare ESP32-S3-Touch-LCD-4.3 | ESP32-S3-DevKitC-1 N16R8 | Waveshare ESP32-S3-RS485-CAN | Kincony KC868-A8 (LITE) | Kincony KC868-A2v3 |
|---|---|---|---|---|---|
| Board dir / spec id | `waveshare_s3_lcd43` / `waveshare-s3-lcd43` | `esp32s3_devkit` / `esp32s3-devkit` | `waveshare_s3_rs485can` / `waveshare-s3-rs485can` | `kc868_a8` / `kc868-a8` | `kc868_a2v3` / `kc868-a2v3` |
| Envs | `waveshare-s3-lcd43-n16r8` (default env; `-ota`, `-test`), `waveshare-s3-lcd43-n16r8-tfbus` (tfbus class, SMART_PANEL_FM_4 on the RS485 connector, 0.5.21) | `esp32s3-devkit-n16r8` | `waveshare-s3-rs485can-n16r8` (`-ota`; only compiled, 0.5.14) | `kc868a8-n4` (builds in 0.16.0, not tested on hardware) | `kc868-a2v3-n16r8` (`-ota`; 0.5.17; hardware-tested, 2026-11-15) |
| Chip, flash, PSRAM | ESP32-S3-WROOM-1-N16R8: 16 MB flash, 8 MB octal PSRAM | ESP32-S3-WROOM-1-N16R8: 16 MB flash, 8 MB octal PSRAM | ESP32-S3R8 + W25Q128JVSI: 16 MB flash, 8 MB octal PSRAM | ESP32-WROOM-32: 4 MB flash, no PSRAM | ESP32-S3-WROOM-1 N16R8: 16 MB flash, 8 MB octal PSRAM |
| Partition table | `16mb_ota_assets.csv` (OTA, 5 MB app slots, 2 MB assets) | `16mb_ota.csv` (OTA, 5 MB app slots, no assets) | `16mb_ota.csv` (OTA, 5 MB app slots, no assets) | `4mb_ota.csv` (OTA, 1 920 KB app slots, 128 KB storage; 0.5.10) | `16mb_ota.csv` (OTA, 5 MB app slots, no assets) |
| Display, touch | 4.3" 800×480 RGB (ST7262), GT911 touch, CH422G expander | none | none | none | SSD1306 128×64 OLED: service screen for the first 5 min after start (0.5.28) and 5 min after an S2 press (0.5.35) |
| SmartPanel | SMART_PANEL_FM_4 on the screen (1 panel) | none (I-28) | none (I-28) | none | none (I-28) |
| Network | Wi-Fi (station, configuration AP) | Wi-Fi (station, configuration AP) | Wi-Fi (station, configuration AP) | Ethernet LAN8720 (RMII), DHCP only; no Wi-Fi | Ethernet W5500 (SPI), DHCP; no Wi-Fi |
| Deep sleep | yes (wake by touch or timer) | no | no | no | no |
| Backlight channel | yes (ESP32 plugin channel `backlight`) | no | no | no | no |
| Board I2C bus | GPIO8/9 (CH422G, GT911, I2C connector) | none (own I2C buses only) | GPIO38/39 internal (RTC PCF85063 0x51) | GPIO4/5 (PCF8574 0x22 inputs DI1–DI8, 0x24 relays K1–K8, I2C connector) | GPIO48/47 (DS3231 0x68, EEPROM 0x50, OLED 0x3C, header P8) |
| RS485 | on-board SP3485 on GPIO15/16 (bus `"uart":"board"`) | external 3.3 V transceiver (default bus UART1 TX 17 / RX 18 / DE 16, off) | on-board isolated SP3485, TX 17 / RX 18 / DE 21 (bus `"uart":"board"`, default `rs485` off) | none (no transceiver) | on-board, TX 7 / RX 15, no DE (bus `"uart":"board"`, default off) |
| 1-Wire | bus `ow1` on GPIO6 (Sensor connector, off by default) | bus `ow1` on GPIO4 (off by default) | bus `ow1` on GPIO4 (off by default) | bus `ow1` on GPIO14 (TEM/HUMI 1#, on) | `ow1` GPIO18, `ow2` GPIO8 (off) |
| Pins offered to plugins | GPIO6 (+ GPIO11–13 with the microSD function in mode `gpio`) | 26 header pins (table in [docs/targets.md](docs/targets.md)) | GPIO1–14 (J4, P1) | GPIO13, 14, 32, 33 (TEM/HUMI), 34, 35 (A1/A2) | GPIO4–6, 38 (P7), 8, 18 (P6), 9/10 (P4), 16/17 (DI), 39/40 (relays) |

Features (`board::kFeatures`): display, touch, smartpanel, assets, deep_sleep and backlight_channel are on only on the
Touch-LCD-4.3; wifi, mqtt_tls, onewire, rs485, modbus, i2c_expander, adc_value, lua and psram are on on the three S3
boards and the KC868-A2v3; ethernet is off on the three, on on the KC868-A2v3 with eth_spi (W5500, 0.5.17; wifi off
there); rtc (board RTC, 0.5.14) on the ESP32-S3-RS485-CAN and the KC868-A2v3 (DS3231); usb_console (log console on
the native USB, 0.5.27, Z-792) only on the KC868-A2v3, every other board logs on UART0. The KC868-A8 has only ethernet,
onewire and i2c_expander (ch. 4). The CLU service
console (telnet port 24) runs on every Lua board. ws_push (the web page gets the state pushed over a WebSocket,
`GET /api/ws`, 0.9.7) is on in every full and tfbus image of every board, off on the KC868-A8 (lite).

Plugins usable on both boards (docs/clu-plugins.md): `esp32` (pins as DIN/DOUT, analog threshold, ADC value channel;
at most 8 pin channels, 12 on the KC868-A2v3), `pcf857x` (PCF8574/8574A/8575 expanders, at most 10 instances; on the Waveshare board only on
an own I2C bus, the CH422G answers 0x20–0x27 and 0x30–0x3F), `onewire` (1 bus on the Waveshare board, up to 4 on the
DevKitC), `rs485` (up to 2 UART buses; on the Waveshare board one is the board transceiver), `modbus` (32 Modbus RTU
channels on the RS485 buses), `mqtt` (16 channels, TLS, port mirror). Own I2C buses: 1 on the Waveshare board, 2 on
the DevKitC.

Limits that matter to users (both boards, `kLimits`): 48 TF-Bus modules, 160 1-Wire sensors (20 per hub module), 400
object slots, 2 MB Lua heap, 256 coroutines, 16 MQTT and 32 Modbus channels, file store 512 KB per file / 2 MB total;
SmartPanels 1 (Waveshare) / 0 (DevKitC); 30 connections on the TCP frame channel 2001 like the CLU and 6 web clients on the ESP32-S3 boards (0.5.49; KC868-A8: 2 and 3, `docs/odstepstwa.md` I-21). PSRAM is required on every target with the feature `psram`
(`validate()` rule 8); the KC868-A8 is the LITE exception (ch. 4).  Every board keeps the last log lines across a software
restart in RTC memory: 4 KB on the ESP32-S3 boards, 2 KB on the KC868-A8 (`BufferLimits::log_tail_bytes`, 0.5.52,
Z-881).

Known limits and open items: the board acceptance checklist 0.5 (`docs/testy.md`) is pending, with the board checks
of `docs/zaleglosci.md` (e.g. Z-224, Z-222, Z-211, Z-183, Z-175); no SmartPanel on a board without a display (Z-509);
DevKitC GPIO0 role without code (Z-524).

## 2. Waveshare ESP32-S3-Touch-LCD-4.3

Board spec `src/bsp/boards/waveshare_s3_lcd43/board_spec.h` (pins `kPins`, display block `kDisplay`), env
`waveshare-s3-lcd43-n16r8`. Sources:
[dokumentacja Waveshare](https://docs.waveshare.net/ESP32-S3-Touch-LCD-4.3/),
[schemat (PDF)](https://files.waveshare.net/wiki/ESP32-S3-Touch-LCD-4.3/manual/ESP32-S3-Touch-LCD-4.3-Sch.pdf),
[repozytorium przykładów](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-4.3)
(konfiguracja `BOARD_WAVESHARE_ESP32_S3_TOUCH_LCD_4_3.h`).

Dotyczy wersji **bez litery „B”**. Wersja 4.3B ma inne peryferia (m.in. regulację jasności PWM
i izolowane wejścia/wyjścia) i ten opis jej nie obejmuje.

W kodzie numery pinów występują wyłącznie w
[src/bsp/boards/waveshare_s3_lcd43/board_spec.h](src/bsp/boards/waveshare_s3_lcd43/board_spec.h)
(tabela `kPins`, blok `kDisplay`) i w [src/bsp/board.h](src/bsp/board.h) (stałe `bsp` wyliczane z tej tabeli).
Ten dokument jest opisem tej tabeli — przy zmianie trzeba zaktualizować oba miejsca.

### 2.1. Dane ogólne

| Parametr | Wartość |
|---|---|
| Moduł | ESP32-S3-WROOM-1-**N16R8** |
| Procesor | Xtensa LX7, 2 rdzenie, do 240 MHz |
| Pamięć wewnętrzna | 512 KB SRAM, 384 KB ROM |
| Flash | 16 MB, JEDEC `0x464018` (QIO, 80 MHz) |
| PSRAM | 8 MB, **Octal** (OPI), 80 MHz |
| Radio | Wi-Fi 2.4 GHz 802.11 b/g/n, Bluetooth 5 LE, antena PCB |
| Wyświetlacz | 4,3" IPS, 800 × 480, 65 tys. kolorów, 270 cd/m², kąt widzenia 160° |
| Sterownik LCD | ST7262, interfejs RGB (16 bitów, RGB565) |
| Dotyk | pojemnościowy, 5 punktów, sterownik GT911 (I2C, z przerwaniem), szkło hartowane |
| Zasilanie | USB-C 5 V albo ogniwo Li-ion 3,7 V (PH2.0) |
| Pobór (firmware fabryczny) | ok. 5 V / 450 mA; wg FAQ ok. 1,28 W |
| Temperatura pracy | 0 … 65 °C |
| Wymiary | 105,4 × 67,1 mm (bez dotyku), 106,1 × 67,8 mm (z dotykiem) |

---

### 2.2. Schemat blokowy

```
           USB-C #1 (UART) ──► CH343P ──► GPIO43/44 (UART0)  + auto-reset (DTR/RTS → EN, GPIO0)
           USB-C #2 (USB)  ──► FSUSB42 ─┬─► GPIO19/20: natywny USB ESP32-S3   (EXIO5 = 0)
                                        └─► TJA1051 → CAN                       (EXIO5 = 1)

 VBUS 5 V ─┬──────────────────────────────► szyna 5 V ──► SGM2212 LDO ──► 3V3 (ESP32-S3, LCD, GT911, CH422G)
           └─► CS8501 (ładowarka + boost) ◄─► akumulator 3,7 V (PH2.0)

 I2C (GPIO8/9) ──┬── CH422G (ekspander EXIO0..7)
                 ├── GT911  (dotyk, 0x5D)
                 └── złącze I2C HY2.0 4P

 RGB 16 bit + HSYNC/VSYNC/DE/PCLK ──► ST7262 ──► LCD 800×480
 MP3302 (boost podświetlenia) ◄── EN = DISP = CH422G EXIO2
 SP3485 (RS485) ◄─ GPIO15/16          microSD (SPI) ◄─ GPIO11/12/13 + CS = EXIO4
```

---

### 2.3. Mapa GPIO ESP32-S3

Ta sama tabela co `kPins` w pliku płytki `src/bsp/boards/waveshare_s3_lcd43/board_spec.h`
(docs/clu-plugins.md 3.1). Przy zmianie poprawiamy oba miejsca. Stałe `bsp` (`src/bsp/board.h`)
są z niej wyliczane – w kodzie nie ma innych numerów GPIO.

- **Rola** – do czego pin służy na płytce. Pin z rolą nigdy nie jest pinem wtyczki.
  `None` = pin wolny dla wtyczek.
- **`caps`** – co wolno wtyczce, gdy pin nie ma roli: DIN (wejście cyfrowe), DOUT (wyjście
  cyfrowe), AIN (wejście analogowe, ADC), 1-Wire.
- **Rozruchowy** – pin rozruchowy (strapping): wtyczka może go użyć tylko jako wejścia.
- **Kolejność linii danych LCD** (kolumna `line` w pliku płytki): D0–D4 = B3–B7, D5–D10 = G2–G7,
  D11–D15 = R3–R7; numer `DATAn` w opisie to `line`. Piny microSD: MOSI, SCK, MISO =
  `kSdLineMosi`, `kSdLineSck`, `kSdLineMiso`.

| GPIO | Rola (`Role`) | `caps` | Rozruchowy | Złącze | Przyczyna (tekst w WWW) |
|---|---|---|---|---|---|
| 0 | LcdData | – | tak | – | ekran RGB – G3 (DATA6); pin rozruchowy (BOOT) |
| 1 | LcdData | – | – | – | ekran RGB – R3 (DATA11) |
| 2 | LcdData | – | – | – | ekran RGB – R4 (DATA12) |
| 3 | LcdVsync | – | tak | – | ekran RGB – VSYNC; pin rozruchowy (JTAG) |
| 4 | TouchInt | – | – | – | GT911 INT; RTC GPIO – źródło wybudzenia z głębokiego snu |
| 5 | LcdDe | – | – | – | ekran RGB – DE |
| 6 | None | DIN, DOUT, AIN, 1-Wire | – | Sensor (HY2.0 3P) | – |
| 7 | LcdPclk | – | – | – | ekran RGB – PCLK |
| 8 | I2cSda | – | – | I2C (HY2.0 4P) | magistrala I2C – SDA |
| 9 | I2cScl | – | – | I2C (HY2.0 4P) | magistrala I2C – SCL |
| 10 | LcdData | – | – | – | ekran RGB – B7 (DATA4) |
| 11 | SdSpi | – | – | microSD (gniazdo) | microSD MOSI; podciąganie 10 kΩ na płytce |
| 12 | SdSpi | – | – | microSD (gniazdo) | microSD SCK; podciąganie 10 kΩ na płytce |
| 13 | SdSpi | – | – | microSD (gniazdo) | microSD MISO; podciąganie 10 kΩ na płytce |
| 14 | LcdData | – | – | – | ekran RGB – B3 (DATA0) |
| 15 | Rs485Tx | – | – | – | RS485 TXD przez SP3485 – nie jako GPIO |
| 16 | Rs485Rx | – | – | – | RS485 RXD przez SP3485 – nie jako GPIO |
| 17 | LcdData | – | – | – | ekran RGB – B6 (DATA3) |
| 18 | LcdData | – | – | – | ekran RGB – B5 (DATA2) |
| 19 | UsbCan | – | – | – | USB D− albo CAN RX – nieużywane (decyzja 2026-10-09) |
| 20 | UsbCan | – | – | – | USB D+ albo CAN TX – nieużywane (decyzja 2026-10-09) |
| 21 | LcdData | – | – | – | ekran RGB – G7 (DATA10) |
| 38 | LcdData | – | – | – | ekran RGB – B4 (DATA1) |
| 39 | LcdData | – | – | – | ekran RGB – G2 (DATA5) |
| 40 | LcdData | – | – | – | ekran RGB – R7 (DATA15) |
| 41 | LcdData | – | – | – | ekran RGB – R6 (DATA14) |
| 42 | LcdData | – | – | – | ekran RGB – R5 (DATA13) |
| 43 | Uart0Tx | – | – | – | UART0 TXD → CH343P (konsola USB-C #1) |
| 44 | Uart0Rx | – | – | – | UART0 RXD ← CH343P (konsola USB-C #1) |
| 45 | LcdData | – | tak | – | ekran RGB – G4 (DATA7); pin rozruchowy (napięcie flash) |
| 46 | LcdHsync | – | tak | – | ekran RGB – HSYNC; pin rozruchowy |
| 47 | LcdData | – | – | – | ekran RGB – G6 (DATA9) |
| 48 | LcdData | – | – | – | ekran RGB – G5 (DATA8) |

**Funkcja płytki `sd` (microSD)** – GPIO11, 12, 13 (rola `SdSpi`). Tryby: `gpio` (domyślny,
decyzja 2026-10-09) i `sd`. W trybie `gpio` piny są wolne dla wtyczek z `caps` funkcji: DIN, DOUT
(podciąganie 10 kΩ na płytce, bez ADC). W trybie `sd` zajmuje je karta. Tryb jest zapisany w `/plugins/board.json`
(zakładka Wtyczki, `PUT /api/board/pins`); zmiana działa po restarcie (docs/clu-plugins.md 3.3).

Uwagi do pinów: GPIO6 (złącze Sensor AD) to ADC1_CH5 – jedyny wolny pin z wejściem analogowym. GPIO4 (GT911 INT) to RTC GPIO – źródło wybudzenia z głębokiego snu; GPIO0 nie
nadaje się na źródło wybudzenia. GPIO8/9 mają podciąganie 4,7 kΩ na płytce. RS485 (GPIO15/16) ma
automatyczne przełączanie kierunku w SP3485. GPIO19/20 przełącza FSUSB42 (EXIO5) między USB a CAN.

1-Wire bus (0.1.251, docs/clu-plugins.md 13): GPIO6 is the only pin with the 1-Wire capability. Wiring on
the Sensor connector: DQ of the sensors to AD (GPIO6), VDD to 3V3, GND to GND (sensors powered, not parasite).
The bus needs an **external 4.7 kΩ pull-up between AD (GPIO6) and 3V3**, added by the operator (the board
has none on GPIO6; the internal pull-up of the ESP32-S3, about 45 kΩ, is far too weak). While the 1-Wire
plugin is on, GPIO6 is not an ESP32 channel.

Praktycznie wszystkie GPIO są zajęte. Wolne do rozbudowy: **GPIO6** (Sensor AD), magistrala
**I2C** (złącze 4P), **RS485**, **CAN** (kosztem natywnego USB) i linie **EXIO** ekspandera.
Since 0.2.53 the RS485 transceiver is the `rs485` plugin bus `"uart":"board"` (automatic direction, no DE pin;
docs/clu-plugins.md 15). PCF857x expanders cannot share the board I2C bus (the CH422G answers 0x20–0x27 and
0x30–0x3F); they go on an own bus, e.g. GPIO11/12 with the microSD function in mode `gpio` (docs/clu-plugins.md 14).

---

### 2.4. Ekspander CH422G (I2C)

Układ zajmuje adresy **0x20–0x27 i 0x30–0x3F** – innych urządzeń I2C o takich adresach nie
wolno podłączać. Pomiar na płytce (2026-10-09, firmware 0.1.86, skan 0x08–0x77 przy pustym
złączu I2C): CH422G potwierdza (ACK) każdy z tych 24 adresów, choć firmware używa tylko trzech.
Na tej magistrali nie zadziałają więc PCF8574, PCF8575, MCP23017 i TCA9534 (0x20–0x27) ani
PCF8574A (0x38–0x3F). Protokół jest nietypowy: każdy „rejestr” to osobny adres I2C, zapis
1 bajtu bez numeru rejestru (`0x24` – konfiguracja, `0x38` – wyjścia EXIO0..7, `0x26` – odczyt
wejść).
Stanu wyjść nie da się odczytać – firmware trzyma jego kopię
([src/bsp/ch422g/ch422g.cpp](src/bsp/ch422g/ch422g.cpp)).

| Linia | Sygnał | Działanie | Stan ustawiany przy starcie |
|---|---|---|---|
| EXIO0 | – | niepodłączona | 1 |
| EXIO1 | CTP_RST | reset GT911, aktywny niski | 1 (zwolniony) |
| EXIO2 | DISP | włączenie przetwornicy podświetlenia MP3302 | **0** (włączana po narysowaniu pierwszej klatki) |
| EXIO3 | LCD_RST | reset ST7262, aktywny niski | 1 (impuls resetu przy inicjalizacji, jak w przykładach Arduino Waveshare; 0 w głębokim śnie) |
| EXIO4 | SD_CS | CS karty microSD, aktywny niski | 1 (nieaktywny) |
| EXIO5 | USB_SEL | **0 = USB na złączu #2, 1 = CAN** | **1** |
| EXIO6, EXIO7 | – | niepodłączone | 1 |

> **Uwaga (FAQ Waveshare):** gdy EXIO5 = 1, natywny port USB znika z komputera (linie idą do
> CAN). Firmware openClu ustawia EXIO5 = 1 przy starcie: kabel w gnieździe USB-C #2 enumeruje
> USB-Serial-JTAG i zatrzymuje nadawanie Wi-Fi. Do wgrywania i konsoli służy złącze USB-C #1
> (CH343P).

---

### 2.5. Wyświetlacz (ST7262, RGB)

| Parametr | Wartość (zgodna z przykładami Waveshare) |
|---|---|
| Rozdzielczość | 800 × 480 |
| Format | RGB565, 16 linii danych |
| Zegar pikseli (PCLK) | 15 MHz (stabilnie 14–18 MHz na SDK „high_perf”, poniżej 14 MHz brak obrazu), dane na zboczu opadającym (`pclk_active_neg = 1`) |
| HSYNC | impuls 4, back porch 8, front porch 8 |
| VSYNC | impuls 4, back porch 8, front porch 8 |
| Częstotliwość odświeżania | ok. 39 Hz ((800+20)×(480+20) taktów na klatkę) |
| Reset | EXIO3 (CH422G) |
| Podświetlenie | MP3302, włączanie EXIO2; **bez regulacji jasności** (EN tylko wł./wył., prąd ustalony rezystorem R8) |

Kolejność bitów danych (D0…D15): B3, B4, B5, B6, B7, G2, G3, G4, G5, G6, G7, R3, R4, R5, R6, R7 –
czyli GPIO 14, 38, 18, 17, 10, 39, 0, 45, 48, 47, 21, 1, 2, 42, 41, 40.

Ramka obrazu (800×480×2 B = 750 KB) musi leżeć w **PSRAM**. Panel RGB nie ma własnej pamięci –
ESP32-S3 wysyła obraz cały czas przez DMA. Jak w przykładach Waveshare są dwie ramki: LVGL rysuje
całą klatkę w ramce niewyświetlanej, a sterownik przełącza ramki na granicy klatki – bez kopiowania
i bez rysowania w ramce, którą DMA właśnie wysyła. Firmware używa buforów odbijających (bounce buffers) w
SRAM ([src/bsp/display/display.cpp](src/bsp/display/display.cpp)), bo przy obciążeniu PSRAM (Wi-Fi, rysowanie)
obraz potrafi się przesuwać lub migać. The effective SDK configuration does not set
`CONFIG_LCD_RGB_RESTART_IN_VSYNC`, so after flash operations (NVS write, OTA) the driver does not
restart the transfer at VSYNC (Z-150; behaviour accepted by the operator 2026-10-12 without a board check).

---

### 2.6. Dotyk (GT911)

| Parametr | Wartość |
|---|---|
| Magistrala | I2C GPIO8/9, 400 kHz |
| Adres | **0x5D** (INT = 0 podczas zwolnienia resetu), alternatywnie 0x14 |
| Reset | EXIO1 (CH422G) |
| INT | GPIO4 |
| Punkty | do 5 |

Sekwencja wyboru adresu: INT jako wyjście = 0 → RESET = 0 (≥10 ms) → RESET = 1 → INT trzymane
nisko jeszcze ≥5 ms → INT jako wejście → ≥50 ms na start układu
([src/bsp/gt911/gt911.cpp](src/bsp/gt911/gt911.cpp)).

---

### 2.7. Złącza

| Złącze | Typ | Sygnały | Uwagi |
|---|---|---|---|
| USB-C #1 | USB → UART | CH343P ↔ UART0 (GPIO43/44) | wgrywanie z auto-resetem, konsola |
| USB-C #2 | USB | natywny USB ESP32-S3 (GPIO19/20) | odłączony przy starcie (EXIO5 = 1) |
| RS485 | HY2.0 2P | A, B | SP3485, terminator 120 Ω zworką (J1), ochrona SMAJ12CA |
| CAN | HY2.0 2P | CANH, CANL | TJA1051T/3, terminator 120 Ω zworką (J7), ochrona SM24CANB |
| I2C | HY2.0 4P | 3V3, GND, SDA, SCL | wspólna magistrala z CH422G i GT911 |
| Sensor | HY2.0 3P | 3V3, GND, AD (GPIO6) | wejście analogowe albo magistrala 1-Wire (zewnętrzny rezystor 4,7 kΩ AD–3V3) |
| Akumulator | **PH2.0 2P** | BAT+, GND | nie mylić z HY2.0 – inna wtyczka |
| microSD | gniazdo | SPI + CS z EXIO4 | |

Do złączy HY2.0 Waveshare zaleca przewody przejściowe HY2.0 → Dupont (10 cm).

---

### 2.8. Przyciski i diody

| Element | Funkcja |
|---|---|
| BOOT (K1) | GPIO0 – przytrzymany podczas resetu włącza tryb wgrywania |
| RESET (K2) | EN – restart układu |
| PWR | dioda zasilania 3V3 |
| CHG | ładowanie akumulatora w toku |
| DONE | akumulator naładowany |

Ręczne wejście w tryb wgrywania: przytrzymaj BOOT → podłącz USB (albo naciśnij RESET) → puść BOOT.
Przez złącze #1 (CH343P) esptool robi to sam (linie DTR/RTS).

---

### 2.9. Zasilanie i akumulator

- **USB-C 5 V** zasila szynę 5 V; z niej **SGM2212-3.3** (LDO 800 mA) daje 3V3 dla całej
  elektroniki (ESP32-S3, LCD, GT911, CH422G, SD).
- **CS8501** to ładowarka ogniwa Li-ion połączona z przetwornicą podnoszącą: przy zasilaniu z USB
  ładuje ogniwo, bez USB podnosi napięcie ogniwa do 5 V na tę samą szynę.
- Prąd ładowania ustala **R45**: 1,2 kΩ → 580 mA (fabrycznie), 0,75 kΩ → 900 mA,
  0,68 kΩ → 1000 mA, 5 kΩ → 160 mA.
- Ogniwo: **wyłącznie jedno ogniwo 3,7 V** (Li-ion/Li-Po). Waveshare zaleca do ok. 2000 mAh.
- **Brak pomiaru napięcia akumulatora**: miejsca na dzielnik do ADC (R88–R92) są niewlutowane.
  Firmware nie zna stanu naładowania. Pomiar wymaga dołożenia dzielnika – np. do złącza
  Sensor AD (GPIO6, ADC1).

#### Uśpienie a pobór prądu – ograniczenia płytki

Wszystko na płytce jest zasilane z jednej szyny 3V3, bez wyłączników. W głębokim śnie ESP32-S3
pobiera kilka µA, ale nadal pracują:

- przetwornica CS8501 (przy zasilaniu z ogniwa) i LDO SGM2212 – prąd spoczynkowy,
- sterownik LCD ST7262 (firmware trzyma go w resecie przez EXIO3),
- GT911 – musi skanować, bo to on budzi panel dotykiem,
- CH422G – utrzymuje stan linii (podświetlenie wyłączone, LCD w resecie).

**Pobór w głębokim śnie będzie więc rzędu miliamperów, a nie mikroamperów.** Wartość trzeba
zmierzyć na konkretnym egzemplarzu (procedura w `docs/testy.md` (repozytorium prywatne)) i z niej
policzyć czas pracy na akumulatorze. Największą oszczędność daje i tak wygaszenie ekranu:
podświetlenie to większość z ok. 1,3 W.

Tryby openClu ([src/power/power_manager.cpp](src/power/power_manager.cpp)):

| Tryb | Podświetlenie | LCD | Wi-Fi / WWW | Budzenie |
|---|---|---|---|---|
| Aktywny | wł. | odświeżany | działa | – |
| Ekran wygaszony | wył. (EXIO2 = 0) | reset (EXIO3 = 0), pixel clock 4.3 MHz, CPU 80 MHz | działa | dotyk (odpytywany co 50 ms) |
| Głęboki sen | wył. | reset (EXIO3 = 0) | wyłączone | dotyk (GT911 INT → GPIO4, ext1) i/lub timer |

Screen off (0.1.242, operator decision 2026-10-12): after the backlight is off and the UI paused, the
firmware holds the ST7262 in reset (EXIO3 = 0), asks the RGB driver for a 4.3 MHz pixel clock and
lowers the CPU to 80 MHz (the lowest clock at which Wi-Fi works; APB stays 80 MHz). The RGB stream
itself keeps running from PSRAM (IDF 5.5.4 cannot stop it without a DISP line). On wake the order is
reversed: CPU 240 MHz, pixel clock 15 MHz, reset released, UI resumed, backlight after 100 ms
(ST7262 start-up) + 60 ms (one frame drawn). The driver changes the pixel clock only at the next VSYNC,
so one slow frame (820 x 500 clocks at 4.3 MHz = 95.3 ms) may delay the wake: the budget is 100 ms,
hence the floor of 4.1 MHz. The current saving is not measured.

Wybudzenie z głębokiego snu to pełny restart (ok. 1–2 s do obrazu, kilka sekund do Wi-Fi).
Biegunowość INT w spoczynku zależy od konfiguracji fabrycznej GT911 – firmware mierzy ją przed
uśpieniem i ustawia przeciwne zbocze wybudzenia.

---

### 2.10. Pamięć flash – partycje

[platform/partitions/16mb_ota_assets.csv](platform/partitions/16mb_ota_assets.csv):

| Partycja | Adres | Rozmiar | Przeznaczenie |
|---|---|---|---|
| nvs | 0x9000 | 20 KB | ustawienia openClu, kalibracje Wi-Fi |
| otadata | 0xE000 | 8 KB | wybór slotu OTA, stan potwierdzenia |
| app0 | 0x10000 | 5 MB | firmware (slot A); 6 MB before 0.1.265 |
| app1 | 0x510000 | 5 MB | firmware (slot B); at 0x610000 before 0.1.265 |
| assets | 0xA10000 | 2 MB | asset image `bin/<env>/assets.bin`: hi-res OLED fonts, skin JPEGs (0.1.265, D-47) |
| storage | 0xC10000 | 3,9 MB | LittleFS – Grenton project files, plugin files (D-25) |
| coredump | 0xFF0000 | 64 KB | zrzut pamięci po awarii |

A partition table change needs a USB flash (`bin/<env>/FLASH_USB.txt`); OTA does not change it.
The 0.1.265 table keeps `nvs`, `otadata`, `storage` and `coredump` where they were, so its USB flash (with
`assets.bin`, without erase-flash) keeps the settings and the user files.

---

### 2.11. Znane pułapki

| Objaw | Przyczyna | Rozwiązanie |
|---|---|---|
| Komputer nie widzi portu natywnego USB | EXIO5 = 1 (tryb CAN) | tak ma być; konsola i wgrywanie przez złącze #1 |
| Czarny ekran po wgraniu | brak PSRAM OPI lub zła wielkość flash w konfiguracji | `qio_opi`, 16 MB – jest w `platformio.ini` |
| Obraz „pływa” lub miga | ramka w PSRAM bez buforów odbijających | bounce buffers (`cfg::kLcdBounceLines`) |
| Krótkie poziome kreski i fragmenty obrazu przy lewej krawędzi, pojawiają się i znikają | przerwanie ekranu nie nadąża uzupełnić bufora odbijającego – za mała przepustowość PSRAM przy pracy Wi-Fi (demo producenta działa bez Wi-Fi, z PSRAM 120 MHz i kodem w PSRAM) | SDK Arduino „high_perf” zalecane przez Waveshare (XIP z PSRAM, cache 64 B, -O2; `platformio.ini`) – sprawdzone na płytce; większy bufor odbijający nie pomaga (20 linii: skoki całego obrazu), PSRAM 120 MHz przez custom_sdkconfig nie startowało (0.1.8) |
| Nowe urządzenie I2C nie działa | konflikt adresu z CH422G (0x20–0x27, 0x30–0x3F – zmierzone) lub GT911 (0x5D) | inny adres urządzenia |
| Natychmiastowe wybudzenie z głębokiego snu | palec na ekranie / zła biegunowość INT | firmware czeka na zdjęcie palca i mierzy stan INT |
| No RS485 reception in the Waveshare examples | a bug of some ESP-IDF/Arduino versions (Waveshare FAQ) | the firmware drives the SP3485 through its own `rs485` plugin bus (`"uart":"board"`, docs/clu-plugins.md 15); reception is a step of the board acceptance checklist 0.5 |
| Pomyłka wtyczki akumulatora | PH2.0 i HY2.0 wyglądają podobnie | akumulator tylko do PH2.0 |

---

### 2.12. Dokumentacja układów

| Układ | Funkcja | Dokumentacja |
|---|---|---|
| ST7262 | sterownik LCD | [PDF](https://www.waveshare.net/w/upload/d/d5/ST7262.pdf) |
| GT911 | dotyk | [PDF (CN)](https://www.waveshare.net/w/upload/e/eb/GT911.pdf) |
| CH422G | ekspander I/O | [PDF (EN)](https://www.waveshare.net/w/upload/8/8c/CH422DS1_EN.PDF) |
| CH343P | USB-UART | [PDF (EN)](https://www.waveshare.com/w/upload/a/a3/CH343DS1-en.PDF) |
| TJA1051T/3 | transceiver CAN | [PDF](https://www.nxp.com/docs/en/data-sheet/TJA1051.pdf) |
| SP3485 | transceiver RS485 | – |
| CS8501 | ładowarka Li-ion + boost 5 V | – |
| MP3302 | przetwornica podświetlenia | – |
| SGM2212-3.3 | LDO 3,3 V / 800 mA | – |
| FSUSB42UMX | przełącznik USB/CAN | – |

Model 3D: [ESP32-S3-Touch-LCD-4in3_3D_Drawing.zip](https://www.waveshare.net/w/upload/c/cb/ESP32-S3-Touch-LCD-4in3_3D_Drawing.zip).

## 3. ESP32-S3-DevKitC-1 N16R8

Board spec `src/bsp/boards/esp32s3_devkit/board_spec.h`, env `esp32s3-devkit-n16r8`; board notes
[docs/boards/esp32s3_devkit.md](docs/boards/esp32s3_devkit.md); pins offered to plugins and the default buses:
[docs/targets.md](docs/targets.md) ch. 2.

- Module ESP32-S3-WROOM-1 N16R8: 16 MB flash, 8 MB octal PSRAM (GPIO26–32 flash, GPIO35–37 PSRAM – not for plugins).
- No display, touch, SD card or RS485 transceiver; every free GPIO is on the pin headers. No `ui` task: `grenton` runs
  on core 1; no SMART_PANEL_FM_4 module (I-28).
- USB: USB-Serial-JTAG on GPIO19/20, UART0 (GPIO43/44) through the USB-UART bridge.
- Strapping pins: GPIO0 (BOOT button), GPIO3 (JTAG, input only), GPIO45, GPIO46.
- GPIO1–10 have ADC1 (analog with Wi-Fi); GPIO11–20 only ADC2, which Wi-Fi takes, so the firmware offers no analog
  input there.
- RGB LED on GPIO38 (v1.1) or GPIO48 (v1.0) loads that line.
- Default buses, all off: 1-Wire `ow1` GPIO4, RS485 `rs485` UART1 TX 17 / RX 18 / DE 16 (external 3.3 V
  transceiver, wiring in [docs/targets.md](docs/targets.md) ch. 3), own I2C `i2c1` SDA 8 / SCL 9.
- Open: the board revision (v1.0 / v1.1) decides which GPIO carries the RGB LED; GPIO0 carries the role „przycisk
  BOOT – tryb serwisowy” in the spec, but no code reads the button (Z-524).

## 4. Kincony KC868-A8 (LITE)

Board spec `src/bsp/boards/kc868_a8/board_spec.h`, env `kc868a8-n4` (builds in 0.16.0, not tested on hardware in this
version); board notes [docs/boards/kc868_a8.md](docs/boards/kc868_a8.md); pins offered to plugins, the default bus, the
limits and the fixed module set: [docs/targets.md](docs/targets.md) ch. 2.

- Module ESP32-WROOM-32: 4 MB flash, no PSRAM (GPIO6–11 flash – not for plugins). LITE board (operator 2026-10-18): no
  Lua, the static engine runs the OM project; no display, touch, SmartPanel or assets; no port 24 console (A-71).
- Inputs DI1–DI8 (PCF8574 0x22, interrupt GPIO16) and relays K1–K8 (PCF8574 0x24) on the board I2C GPIO4/5: the
  built-in PCF857x instances `din` and `rel`.
- Ethernet LAN8720 on RMII (PHY 0, clock out GPIO17, MDC 23, MDIO 18): the only link, DHCP only; no Wi-Fi.
- Fixed module set (locked): IO_MODULE_DIN_8 (DOUT on K1–K8, DIN on DI1–DI8) and DIGITAL_INPUT_MINI_FM, the ONE_WIRE
  hub of up to 20 ONEW_SENSOR on `ow1` (GPIO14), its two inputs on GPIO13 and GPIO32 (Z-703). Since 0.14.0 (op.
  2026-11-09, Z-936) the modules are named `INTERNAL_IO_MODULE_DIN_8` and `INTERNAL_DIGITAL_INPUT_MINI_FM`, every
  binding is locked (the mini inputs GPIO13/GPIO32 keep the din mode) and nothing else can be bound to their ports.
- Free pins: TEM/HUMI 2#–4# (GPIO13, 32, 33; digital, 1-Wire, UART) and A1/A2 (GPIO34/35, 0–5 V, input only, no
  pull-up; no analog value channel, `adc_value` off). No RS485 transceiver.
- Open: board revision (V1.4 assumed), TEM/HUMI order, A1/A2 full scale and the Ethernet netif values (Z-710).

## 5. Waveshare ESP32-S3-RS485-CAN

Board spec `src/bsp/boards/waveshare_s3_rs485can/board_spec.h`, env `waveshare-s3-rs485can-n16r8` (0.5.14, only
compiled; first board run `docs/testy.md` 162); target facts in [docs/targets.md](docs/targets.md) ch. 2 "Waveshare
ESP32-S3-RS485-CAN". Hardware facts collected 2026-10-22.
Sources: Waveshare product page (SKU 32154; `-U` variant SKU 34781 with an SMA antenna), wiki
`ESP32-S3-RS485-CAN`, schematic `ESP32-S3-RS485-CAN-Schematic.pdf` (one page, with a GPIO allocation table) and the
Arduino demo `ESP32-S3-RS485-CAN-Demo.zip` (`WS_GPIO.h`, `I2C_Driver.h`, `WS_RS485.cpp`, `WS_CAN.cpp`,
`WS_PCF85063.h`), all from `files.waveshare.com/wiki/ESP32-S3-RS485-CAN/`.

### 5.1. Parts

| Part | Ref | Role |
|---|---|---|
| ESP32-S3R8 (bare chip, 8 MB octal PSRAM in the package) | U2 | MCU, 40 MHz crystal Y1 |
| W25Q128JVSI | U6 | 16 MB QSPI flash (3.3 V, VDD_SPI) |
| XL1509-ADJE1 | – | buck 7–36 V → 5 V (the screw terminal input) |
| MP1605GTF-Z | U1 | buck 5 V → 3.3 V, 2 A (MCU side) |
| B0505LS-1W | U3 | isolated DC-DC 5 V → 5 V (bus side, "Relay-5V") |
| ME6217C33M5G | U4 | LDO 3.3 V, 800 mA, bus side only ("Relay-3V3") |
| π163E31 | U9 | 6-channel digital isolator: TXD1, RS485_EN, TXD2 to the bus side, RXD1, RXD2 back |
| SP3485EN | U7 | RS485 transceiver (bus side, isolated) |
| TJA1051T/3/1J | U8 | CAN transceiver (bus side, isolated; S pin to GND through R18 0 Ω = normal mode) |
| PCF85063AT | U10 | RTC, I2C address 0x51, 32.768 kHz crystal Y2 (2.0×1.2 mm, load 12.5 pF: CAP_SEL 1, see 5.5), backup cell on J7 |
| Ceramic antenna / IPEX (U.FL) | J3 / J1 | selected by the 0 Ω resistor R12 (ceramic by default) |

The product page says "optocoupler isolation"; the schematic has the digital isolator π163E31, no optocoupler.

### 5.2. GPIO map

Every GPIO of the chip (schematic table "GPIO" and the U2 nets). "Header" = pin of P1 (2×10, 2.0 mm) or J4 (4 pins).

| GPIO | Use | Header | Notes |
|---|---|---|---|
| 0 | BOOT key (Key1, 10 kΩ pull-up R16) | – | strapping pin (download mode when low at reset) |
| 1 | free | J4-1 | ADC1_CH0 |
| 2 | free | J4-2 | ADC1_CH1 |
| 3 | free | P1-9 | ADC1_CH2; strapping pin (JTAG source), floating at reset |
| 4–10 | free | P1-11, 13, 15, 17, 19, 20, 18 (GPIO4, 5, 6, 7, 8, 9, 10) | ADC1_CH3–CH9 |
| 11–14 | free | P1-16, 14, 12, 10 (GPIO11, 12, 13, 14) | ADC2 only (taken by Wi-Fi): no analog input |
| 15 | CAN TXD (TXD2 → isolator → TJA1051 TXD) | – | not used by the firmware |
| 16 | CAN RXD (TJA1051 RXD → isolator → RXD2) | – | not used by the firmware |
| 17 | RS485 TXD (TXD1 → isolator → SP3485 DI) | – | UART1 TX in the demo |
| 18 | RS485 RXD (SP3485 RO → isolator → RXD1) | – | UART1 RX in the demo |
| 19, 20 | native USB D−/D+ (USB-Serial-JTAG, USB-C through 22 Ω R14/R15) | P1-8 (D−), P1-6 (D+) | |
| 21 | RS485_EN (→ isolator → SP3485 DE and /RE tied) | – | UART1 RTS in RS485 half-duplex mode (demo `setPins(-1,-1,-1,21)` + `UART_MODE_RS485_HALF_DUPLEX`) |
| 26 | SPICS1: chip select of the in-package octal PSRAM (U2 pin 28 not connected on the board) | – | |
| 27–32 | flash W25Q128 (SPIHD, SPIWP, SPICS0, SPICLK, SPIQ, SPID) | – | |
| 33–37 | octal PSRAM in the package ("internal occupancy") | – | |
| 38 | RTC SCL (10 kΩ pull-up R32) | – | |
| 39 | RTC SDA (10 kΩ pull-up R33) | – | |
| 40 | RTC INT (open drain, 10 kΩ pull-up R34) | – | |
| 41, 42, 47, 48 | not connected | – | the demo `WS_GPIO.h` names GPIO47 `GPIO_PIN_CH1` – a copy from another Waveshare board, nothing on this schematic |
| 43 | UART0 TXD (console) | P1-5 | no USB-UART bridge on the board |
| 44 | UART0 RXD (console) | P1-7 | |
| 45, 46 | not connected | – | strapping pins: the internal pull-downs give VDD_SPI 3.3 V (right for the W25Q128) and normal boot |

### 5.3. Connectors

P1, 2×10, 2.0 mm pitch:

| Pin | Signal | Pin | Signal |
|---|---|---|---|
| 1 | 3V3 | 2 | 5V |
| 3 | GND | 4 | GND |
| 5 | TXD (GPIO43) | 6 | D_P (GPIO20) |
| 7 | RXD (GPIO44) | 8 | D_N (GPIO19) |
| 9 | GPIO3 | 10 | GPIO14 |
| 11 | GPIO4 | 12 | GPIO13 |
| 13 | GPIO5 | 14 | GPIO12 |
| 15 | GPIO6 | 16 | GPIO11 |
| 17 | GPIO7 | 18 | GPIO10 |
| 19 | GPIO8 | 20 | GPIO9 |

J4 (4 pins): 1 GPIO1, 2 GPIO2, 3 3V3, 4 GND. The product page lists only "GPIO1, GPIO2, 3V3, GND" and a "20-pin
2.00 mm" header; operator 2026-10-22: P1 and J4 are both fitted and reachable (Z-777, closed).

Other: J2 power screw terminal (7–36 V), J6 RS485 A/B (product page: A+, B−, GND = isolated SGND), J5 CAN H/L, USB-C
(5 V, native USB only), J7 RTC backup cell (SH1.0, 2 pins), H2 RS485 120 Ω jumper, H1 CAN 120 Ω jumper.

### 5.4. Power

- Screw terminal J2 7–36 V: reverse diode 1N5822 (D4), TVS SMAJ36CA (D6), XL1509 buck to 5 V, then a 1N5822 (D3) into
  the 5 V rail; USB-C 5 V joins it through MBR230LSFT1G (D1). MP1605 makes the MCU 3.3 V (2 A).
- Bus side: B0505LS-1W isolated 5 V ("Relay-5V", CAN VCC) and ME6217 3.3 V ("Relay-3V3", SP3485, TJA1051 VIO). The
  wiki's "LDO 800 mA" is this bus-side LDO, not the MCU supply.
- Red PWR LED (LED1) on the MCU 3.3 V: no GPIO. No buzzer, no user LED.

### 5.5. RTC (PCF85063AT)

- I2C at 0x51 on SCL GPIO38 / SDA GPIO39 (demo `I2C_Driver.h`, `PCF85063_ADDRESS 0x51`), INT on GPIO40; the three
  lines go nowhere else (no header), so this I2C bus is internal to the board.
- Backup: J7 takes a rechargeable cell; 3.3 V feeds VDD through the Schottky D7 (B5819WS) and the cell sits on VDD
  with no charge limit, so a primary (non-rechargeable) cell would be charged from 3.3 V – only a rechargeable cell.
- Use by the firmware (operator 2026-10-22, Z-776, `docs/odstepstwa.md` A-110): board feature `rtc`; at start the
  system time is set from the PCF85063 (UTC) before SNTP when its time is valid (OS flag clear, year in range); the RTC
  is written after every successful SNTP sync and after `SetDateTime`. INT (GPIO40) is not used. Driver
  `src/bsp/pcf85063/`, register conversion `lib/core/core_rtc_time` (0.5.14).
- Crystal Y2 (Z-779): 32.768 kHz, 2.0×1.2 mm, C38/C41 22 pF from OSCI/OSCO to GND on the schematic; the schematic
  gives no load capacitance (CL) of Y2. Load 12.5 pF taken from the Waveshare demo `WS_PCF85063.cpp`, which writes
  Control_1 = CAP_SEL (01h) at init. Board spec `rtc_load` = `Pf12_5`; at start the driver reads Control_1 (00h) and
  writes 01h when EXT_TEST, STOP or 12 h mode is set or CAP_SEL is 0; a time found with EXT_TEST (0.5.16), STOP or
  12 h mode is not
  restored (0.5.14) and the time block is overwritten with 2000-01-01 00:00:00, which openClu never takes as a valid
  time, so a later boot cannot restore it either (0.5.15, Z-780).
- Control_2 / Offset (0.5.16, Z-787): written to 07h (CLKOUT held LOW, no alarm/timer interrupts) and 00h (no offset)
  at start when they differ; the CLKOUT net is not recorded here and openClu uses no clock output. Time writes stop
  the counter (STOP), write the block and release it, so the prescaler restarts with the write (datasheet 8.2.2).

### 5.6. RS485

- SP3485EN, isolated: TXD GPIO17, RXD GPIO18, DE and /RE tied together on GPIO21 through the isolator (RS485_EN, R22
  4.7 kΩ pull-up to the bus-side 3.3 V on DE//RE). Waveshare's "automatic direction by the main control hardware
  flow" is the UART RTS line in RS485 half-duplex mode on GPIO21, not an automatic-direction circuit (unlike the
  Touch-LCD-4.3, ch. 2): the board UART needs the DE pin.
- Bias: 4.7 kΩ A to bus 3.3 V (R27), 4.7 kΩ B to SGND (R24). 120 Ω (R25) by jumper H2, off by default.
- Protection: PTC fuses BSMD1206-050 (F1/F2), TVS SMF6.5CA (D10), SMF12CA to earth (D12/D13), SM712 (D11), gas
  discharge tube B32-150-LF (D9).
- Bicolor LED2 on the MCU side (common anode to 3.3 V through R20 0 Ω; 470 Ω R21/R26): green on TXD1 (GPIO17),
  blue on RXD1 (GPIO18) – hardware, no GPIO of its own.
- DE hardware fix (Z-805, Z-778, op. 2026-11-05): a ~10 kΩ pull-down from GPIO21 / RS485_EN to GND on the MCU side
  of the isolator keeps the transmitter off while GPIO21 is undriven (power-on, EN/RESET); no firmware checks it.
- Firmware: the `rs485` plugin bus `"uart":"board"` on UART1 with DE GPIO21 (pin role `Rs485De`, `board::kRs485De`,
  `src/plugins/rs485/rs485_plugin.cpp` `pins_of()`, 0.5.14).

### 5.7. CAN (not used)

TJA1051T/3/1J, isolated, TXD GPIO15 / RXD GPIO16 (TWAI, demo `WS_CAN.cpp`), 120 Ω (R19) by jumper H1, ESD SM24CANB
(D8), bicolor LED3 on TXD2/RXD2. The firmware has no CAN function (the CLU has none): GPIO15/16 are reserved with the
role `UsbCan` and never offered to plugins.

### 5.8. USB, flashing and console

- USB-C goes only to the native USB (USB-Serial-JTAG, GPIO19/20): flashing with esptool works over it (download mode
  by the USB-JTAG reset or BOOT + RESET); on the Mac the port is `/dev/cu.usbmodem*`, not `/dev/cu.wch*`.
- The firmware log is on UART0 (`ARDUINO_USB_CDC_ON_BOOT=0`, `platformio.ini`): on this board only on P1-5 (TXD) /
  P1-7 (RXD) – reading it needs a 3.3 V USB-UART adapter. The web log, telnet 23 and `/api/logs` work as on every
  board.
- Keys: BOOT (GPIO0) and RESET (CHIP_PU, 10 kΩ + 1 µF).

### 5.9. Known pitfalls

- GPIO21 (DE) is floating from reset until the RS485 driver installs; with the DE pull-up R22 on the bus side the
  transceiver may drive the line while the board UART is off (Z-778, hypothesis, to measure).
- GPIO3 on P1-9 is a strapping pin: input only for plugins (like the DevKitC).
- GPIO11–14 have no usable ADC with Wi-Fi.
- No USB-UART bridge: serial boot log only through P1-5/7.
- Board I2C (GPIO38/39) is internal: an I2C expander must use an own I2C bus on header pins.
- The demo firmware writes GPIO47 (`GPIO_PIN_CH1`), which this board does not connect.

## 6. Kincony KC868-A2v3

Hardware facts collected 2026-10-23 (stage 1). Board spec `src/bsp/boards/kc868_a2v3/board_spec.h` (spec id
`kc868-a2v3`), envs `kc868-a2v3-n16r8` and `-ota` since 0.5.17, hardware-tested (operator statement 2026-11-15;
`docs/testy.md` 165; target section in [docs/targets.md](docs/targets.md) ch. 2 "Kincony KC868-A2v3"). Full target
(Lua, PSRAM), not LITE. The OLED service screen since 0.5.28 (Z-793, ch. 6.9).

Sources (checked 2026-10-23):

- [P] product page `https://www.kincony.com/esp32-s3-2-channel-relay-module.html` (specification list).
- [F] Kincony forum "KC868-A2v3 ESP32-S3 IO pins define", `https://www.kincony.com/forum/showthread.php?tid=7958`
  (admin, 2025-04-20), and the Kincony Arduino examples of the same forum section (`forumdisplay.php?fid=77`: tid 7960
  relays, 7961 inputs, 7962 RS485, 7963 free GPIO, 7964 SD card, 7965 DS3231, 7966 W5500, 7968 SSD1306).
- [E] ESPHome configuration by Kincony, forum tid 7959, and the ESPHome devices page
  `https://devices.esphome.io/devices/KinCony-KC868-A2v3` (source `esphome/esphome-devices`,
  `src/docs/devices/KinCony-KC868-A2v3/index.md`).
- [L] Kincony PCB layout `KC868-A2v3.1.zip` (Altium `KC868-A2v3.1.PcbDoc` + `.DWG`), forum tid 9193
  (`attachment.php?aid=9494`, 2026-03-31): component list and the pad-to-net table read from the file (net names,
  every module pin). No schematic PDF is published; [L] stands in for it (revision v3.1).
- [W] WIZnet maker article on the A2v3 (reseller summary; used only where noted).

A fact is "confirmed" when [L] and one of [P]/[F]/[E] agree; otherwise it is marked UNCERTAIN.

### 6.1. Parts

| Part | Ref [L] | Role | Status |
|---|---|---|---|
| ESP32-S3-WROOM-1 N16R8 (16 MB flash, 8 MB octal PSRAM) | U5 (footprint `ESP32-S3-WROOM-1/U`) | MCU | module type from [P] and [W]; PCB has GPIO35–37 unconnected, as the octal PSRAM of an R8 module needs. PSRAM on the operator's board: UNCERTAIN until the first boot (Z-788) |
| W5500 | U1 | Ethernet MAC+PHY on SPI, 25 MHz crystal Y1, RJ45 with magnetics HR911105A (U3) | confirmed |
| DS3231MZ+ | U6 | RTC, I2C 0x68, backup cell BT1 (CR1220 [P]; forum tid 9776: "CR1220"); INT/SQW and 32 kHz pins unconnected | confirmed |
| AT24C64 ([L] library name) / "24C02" ([F]) | U7 | EEPROM, I2C 0x50 (A0–A2 to GND) – not used by the firmware | address confirmed, size UNCERTAIN (irrelevant) |
| RS485 transceiver ("ADM483" in [L]) | U8 | RS485, 5 V supply, RO through the 3.3 V buffer 74LVC1G125 (U9) | part and direction control UNCERTAIN (Z-789) |
| SN74AHCT1G04 ×2 | U2, U4 | inverting level shifters GPIO40 → relay K1 driver, GPIO39 → K2 driver | confirmed |
| SS8550 PNP ×2 | Q3, Q5 | relay coil drivers (5 V), LEDs D5/D6 on the coils | confirmed |
| Relays (SPDT, 10 A 250 V AC [P]) ×2 | K1, K2 | outputs on P11 / P12 (NC, COM, NO) | confirmed |
| Optocouplers ×2 | U14, U15 | dry-contact inputs DI1/DI2 | confirmed |
| XL1509-5 | U10 | buck 12/24 V → 5 V (VCC) | confirmed |
| XL1509 (adjustable, R31/R32) | U11 | buck 12/24 V → about 4 V (VCC4V) for the GSM module socket | confirmed |
| TLV62565 | U33 | buck 5 V → 3.3 V (MCU, I2C, W5500 via L1 "3VNET", microSD) | confirmed |
| microSD socket (SPI) | TF1 | card detect on GPIO21 | confirmed |
| SSD1306 128×64 OLED (I2C 0x3C) | header P9 | display on the board's I2C bus [P][F][E]; the service screen (0.5.28) | confirmed |
| GSM sockets: SIM800L (2×6) / SIM7600 (7 pins), header P4 | P2, P5, P4 | optional modem, UART GPIO9/10, power VCC4V, reset line RST_GSM not connected to the MCU | confirmed |
| Keys | S1, S2 | S1 = EN (reset), S2 = GPIO0 (download at power-on; after start it wakes the service OLED for 5 min, 0.5.35) [P] | confirmed |
| USB-C | P1 | native USB D−/D+ (GPIO19/20) through R16/R15; CC pull-downs R43/R42 | confirmed |

No USB-UART bridge, no RF433 receiver, no buzzer, no user LED on a GPIO (D2 = power LED on 3.3 V, D5/D6 = relay coil
LEDs, W5500 link/activity LEDs on the RJ45). No PCF8574 expander on the board (unlike the KC868-A8): relays and inputs
are direct GPIOs.

### 6.2. GPIO map

Every GPIO of the module ([L] pad nets; WROOM-1 pin → GPIO from the Espressif module datasheet). "[F]" = the same
assignment in the Kincony pin page, "[E]" = in the ESPHome configuration.

| GPIO | Module pin | Net [L] | Use | Also in |
|---|---|---|---|---|
| 0 | 27 | IO0 | key S2 (download at power-on; OLED wake after start, 0.5.35), pull-up R37 | [P] |
| 1 | 39 | RST_NET | W5500 RESET (pull-up R5) | [F][E] |
| 2 | 38 | INT_NET | W5500 INT (pull-up R4) | [F][E] |
| 3 | 15 | NetR38_1 | strapping pin, pull-up R38, no connector | – |
| 4 | 4 | FIO1 | free, header P7-1 | [F][E] |
| 5 | 5 | FIO2 | free, header P7-2 | [F][E] |
| 6 | 6 | FIO3 | free, header P7-3 | [F][E] |
| 7 | 7 | 485TX | RS485 TXD (transceiver DI) | [F][E] |
| 8 | 12 | DAT_TEP2 | 1-Wire "TMP2", series R14 to terminal P6-6, pull-up R12 to 3.3 V | [F] |
| 9 | 17 | GSM_TX | GSM module TXD → ESP RXD (P2-5, P4-4, P5-3) | [F][E] (ESP RX 9) |
| 10 | 18 | GSM_RX | ESP TXD → GSM module RXD (P2-4, P4-3, P5-2) | [F][E] (ESP TX 10) |
| 11 | 19 | SD_CS | microSD CS | [F] |
| 12 | 20 | SD_MOSI | microSD MOSI | [F] |
| 13 | 21 | SD_SCK | microSD SCK | [F] |
| 14 | 22 | SD_MISO | microSD MISO | [F] |
| 15 | 8 | 485RX | RS485 RXD (from the 74LVC1G125 buffer) | [F][E] |
| 16 | 9 | IN_D1 | input DI1 (optocoupler U14 collector, pull-up R36 to 3.3 V: closed contact = low) | [F][E] (inverted) |
| 17 | 10 | IN_D2 | input DI2 (U15, pull-up R39) | [F][E] (inverted) |
| 18 | 11 | DAT_TEP1 | 1-Wire "TMP1", series R13 to terminal P6-7, pull-up R11 | [F] |
| 19, 20 | 13, 14 | DPP_N, DPP_P | native USB D−/D+ (USB-C) | – |
| 21 | 23 | SD_CD | microSD card detect | [F] |
| 26–32 | – | – | module flash | – |
| 33, 34 | – | – | not on the WROOM-1 pins | – |
| 35–37 | 28–30 | (none) | not connected (octal PSRAM of the R8 module) | – |
| 38 | 31 | FIO4 | free, header P7-4 | [F][E] |
| 39 | 32 | OTT2 | relay K2 (via inverter U4 and PNP Q5; pull-down R1) | [F][E] |
| 40 | 33 | OTT1 | relay K1 (via inverter U2 and PNP Q3; pull-down R10) | [F][E] |
| 41 | 34 | SPI1_CS | W5500 CS (pull-up R2) | [F][E] |
| 42 | 35 | SPI1_SCK | W5500 SCLK | [F][E] |
| 43 | 37 | SPI1_MOSI | W5500 MOSI (this is the UART0 TXD pin of the chip) | [F][E] |
| 44 | 36 | SPI1_MISO | W5500 MISO (UART0 RXD pin) | [F][E] |
| 45 | 26 | NetR41_2 | strapping pin, pull-down R41 (VDD_SPI 3.3 V), no connector | – |
| 46 | 16 | NetR40_2 | strapping pin, pull-down R40, no connector | – |
| 47 | 24 | IIC_SCL | board I2C SCL (pull-up R34) | [F][E] |
| 48 | 25 | IIC_SDA | board I2C SDA (pull-up R33) | [F][E] |

Relay drive: GPIO high → inverter output low → PNP on → coil energised; the pull-downs R10/R1 keep both relays off
from reset until the firmware drives the pins. So the relays are active high on the GPIO; the Kincony Arduino example
(tid 7960) writes LOW for "on" with the comment "assuming active LOW relays", which [L] and [E] (`switch` without
`inverted`) contradict. Confirmed by [L]+[E]; checked on the board in the first-flash section (Z-788).

Factory module (op. 2026-10-23, Z-794): one IO_MODULE_DIN_8 whose `dout0`/`dout1` drive K1 (GPIO40)/K2 (GPIO39) and
whose `din0`/`din1` read DI1 (GPIO16)/DI2 (GPIO17); these four bindings are the board wiring and locked (no change or
removal on any path; the ESP32 channels keep `dout` / `din` inverted, closed contact = 1). Since 0.14.0 (op.
2026-11-09, Z-936) the module is a locked built-in module named `INTERNAL_IO_MODULE_DIN_8`: its other twelve ports stay
unbound and read 0; a new source needs a module the user adds after it (no fixed 1-Wire hub, op. 2026-11-09). Every
other module and pin is configured on the web page. The board passes 12 ESP32 pin channels, one per free pin.

### 6.3. Connectors

- P6, 9-pin pluggable terminal (3.81 mm): 1 DI1, 2 DI2, 3 RS485 A, 4 RS485 B, 5 3.3 V, 6 1-Wire TMP2 (GPIO8),
  7 1-Wire TMP1 (GPIO18), 8 GND, 9 12–24 V DC input.
- P7, 2×3 pin header: 1 GPIO4 (FIO1), 2 GPIO5 (FIO2), 3 GPIO6 (FIO3), 4 GPIO38 (FIO4), 5 3.3 V, 6 GND. [P]: "4 free
  GPIO on PCB beside ESP32-S3 module", [F]: "without pull-up resistance on PCB".
- P8, 4-pin XH: board I2C SDA, SCL, GND, 3.3 V – the "i2c extender" port of [P] (external expanders on the board bus).
- P9, 4-pin: GND, 3.3 V, SCL, SDA for the SSD1306 OLED.
- P11 (K1) and P12 (K2): NC, COM, NO.
- P4, 5-pin header: VCC4V, RST_GSM, GPIO10 (ESP TXD), GPIO9 (ESP RXD), GND; P2 (SIM800L socket), P5 (SIM7600 socket).
- RJ45 (U3, 100 Mbit/s), USB-C (P1), microSD (TF1), CR1220 holder (BT1).

### 6.4. Power

- 12/24 V DC on P6-9 [P][W] (D4, RT1 in series, then V12): XL1509-5 → 5 V (VCC: relays, RS485 transceiver,
  inverters), TLV62565 → 3.3 V. The optocoupler inputs are fed from V12 (dry contact to GND).
- USB-C: in [L] the VBUS pads of P1 have no net, so the USB port would not power the board; [W] says "USB-C handles
  power and flashing". UNCERTAIN (Z-788); the forum (tid 8316) shows users flashing with 12 V connected.

### 6.5. RTC (DS3231)

- I2C 0x68 on the board bus GPIO48 (SDA) / GPIO47 (SCL) [F][L]; INT/SQW unconnected (no `RtcInt` role).
- Backup: CR1220 primary cell on VBAT (BT1); the DS3231 does not charge it (unlike the PCF85063 of ch. 5).
- Firmware (0.5.17): feature `rtc` with `RtcChip::Ds3231`, driver `src/bsp/ds3231/` and codec
  `lib/core/core_rtc_time` `ds3231_time.h` (Z-791). A-110 extended to it (op. 2026-10-23), same behaviour as the
  PCF85063 including the 0.5.16 split (a working chip without a valid time is a warning only). The write lands at the
  start of a second of the chip, so the chip runs up to 1 s behind the system time (restore takes the middle of the
  second read).

### 6.6. RS485

- TXD GPIO7 → transceiver DI; RO → 74LVC1G125 (3.3 V) → GPIO15. DE and /RE of U8 are tied together and pulled to 5 V
  by R26; no GPIO reaches them [L]. [F] and the Kincony example (tid 7962) use only RX/TX, no DE.
- Bias: R19 A to 5 V, R23 B to GND; R21 between A and B (termination, value not readable from [L]); TVS1–3 on A/B.
- With DE and /RE both high a plain ADM483 would drive the line all the time and never receive, but Modbus RTU reads
  work on this board (forum tid 9355): the fitted chip is most likely an auto-direction transceiver in an
  ADM483-compatible pinout (hipoteza, Z-789). For the firmware it is the board UART without DE either way, like the
  Touch-LCD-4.3: bus `"uart":"board"` with `board::kRs485De` 0xFF.

### 6.7. Ethernet (W5500 on SPI)

- SCLK GPIO42, MOSI GPIO43, MISO GPIO44, CS GPIO41, INT GPIO2, RST GPIO1 [F][E][L]. SPI clock: Kincony's examples do
  not set it (Arduino Ethernet library / ESPHome defaults); the design uses 20 MHz (the Arduino `ETH` default) until a
  board run (Z-790).
- Firmware (0.5.17): feature `eth_spi`, driver `src/net/link/eth_w5500.cpp` on SPI2 with Arduino
  `ETH.begin(ETH_PHY_W5500, 1, CS, INT, RST, SPI2_HOST, SCLK, MISO, MOSI, 20)` (every pin from the `Eth` lines of the
  spec); events, retries and poll shared with the RMII driver (`src/net/link/eth_common.cpp`).  The W5500 has no
  clause-22 PHY registers: only its PHYCFGR is read (at link changes and for `ipconfig phyinfo`, one line, 0.5.29, Z-858).
  The SDK has the W5500 driver (`CONFIG_ETH_USE_SPI_ETHERNET=y`, `CONFIG_ETH_SPI_ETHERNET_W5500=y`).
- Uplink: Ethernet only, like the KC868-A8 (op. 2026-10-23, Z-790 closed): feature `wifi` off, the module's radio
  unused, no configuration AP (`ap_mode` `service`).

### 6.8. USB, flashing and console

- USB-C goes only to the native USB (USB-Serial-JTAG, GPIO19/20): flashing with esptool works over it (download
  mode by the USB-JTAG reset or S2 + S1); on the Mac the port is `/dev/cu.usbmodem*`, not `/dev/cu.wch*`.
- GPIO43/44 (UART0) carry the W5500 SPI: the board has no UART0 console. 0.5.17–0.5.26: the console task only
  drained the ring. Since 0.5.27 (op. 2026-10-27, Z-792) the firmware log goes to the native USB-C port: board
  feature `usb_console` (on only here; validate() rule 28 allows it only on an ESP32-S3 without Wi-Fi, because an
  open USB-Serial-JTAG terminal stalls Wi-Fi transmission), `board::kConsole` `UsbJtag`, the ESP-IDF USB-Serial-JTAG
  driver installed by the console task (`src/core/log_usb.cpp`; 1024 B TX ring, 128 B RX ring in internal RAM;
  Arduino HWCDC stays off, `ARDUINO_USB_CDC_ON_BOOT=0`). Writes never block: without a connected host (no USB SOF
  frames) a line is skipped and counted in `diag.log_uart_dropped`, a full TX ring (host connected, terminal closed)
  makes the console task retry after 10 ms. The port stays the download/JTAG interface. The web log, telnet 23 and
  `/api/logs` work as on every board. Only built and natively tested; board run `docs/testy.md` 176.
  The ROM bootloader still prints on GPIO43 (W5500 MOSI) at reset while CS is high – expected harmless (hipoteza,
  Z-792).

### 6.9. Service OLED and the peripherals the firmware does not use

- SSD1306 OLED (0x3C, header P9), driven since 0.5.28 (board feature `oled_service`, op. 2026-10-23 and 2026-10-27,
  Z-793): a read-only service screen, five lines of the 10 px font – the address (`LAN <ip>` or „brak sieci”),
  „openClu <version>” with the minutes left on the right, the Grenton state („Grenton: projektu”, „fabryczna”,
  „wyłączona” or „Grenton nie działa”), „Brak usterek” or „Usterki: <n>” and the first fault (no network, Grenton
  issues as on the dashboard, RTC, I2C bus, image check, safe mode, low memory). The app loop refreshes it once a
  second and writes a frame only when a line changed; at 5:00 after start it sends display off and charge pump off
  and never talks to openClu again until restart (burn-in) or a press of the key S2 (GPIO0, pressed = low, sampled
  every 50 ms in the app loop, a press counts after two pressed samples; since 0.5.35, op. 2026-10-28): the press
  starts openClu again with current data for another 5 minutes; a press while lit restarts the 5 minutes.  S2
  held at power-on still enters the ROM download mode. Start at boot: the datasheet sequence and a blank
  frame; an openClu device that does not answer is skipped for the whole boot and reported (`/api/status` `hw.devices[]`
  `ssd1306`, `/health/ready` check `oled`). Mounting orientation (column 0 left, page 0 on top) is the usual module
  orientation – to be confirmed on the board (`docs/testy.md` 177). It is not the RGB `display` feature: no LVGL, no
  `ui` task.
- microSD (GPIO11–14, CD GPIO21): no SD driver in the firmware (the Touch-LCD only frees its SD pins); the pins are
  reserved (`SdSpi`), not offered to plugins.
- GSM/4G socket (GPIO9/10): the CLU has no cellular modem; out of scope. The pins reach header P4, so they are offered
  to plugins; a fitted modem uses them (Z-793).
- AT24C64/24C02 EEPROM (0x50): not used; address reserved.

### 6.10. Known pitfalls

- No serial console (GPIO43/44 = W5500); boot problems before the network comes up are visible only over USB-JTAG
  (`esptool`/core dump) or not at all.
- GPIO3, 45, 46 are strapping pins with board resistors and no connector: not offered.
- GPIO38 has no ADC; GPIO4–6 (ADC1) are the only analog-capable free header pins (GPIO9/10 only without a modem).
- 0x3C of the OLED is also the PCF8574A address with A2 A1 A0 = 1 1 0: such an expander on the board bus collides.
- The relay pins are JTAG pins (MTCK GPIO39, MTDO GPIO40): unused as JTAG (the USB-JTAG is on GPIO19/20).
