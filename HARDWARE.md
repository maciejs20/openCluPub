# Sprzęt openClu: obsługiwane płytki i to, czym firmware na nich steruje

Dokument opisuje każdą płytkę, dla której buduje się firmware (katalogi `src/bsp/boards/<katalog>/`), i to, czym
firmware potrafi na niej sterować. Źródłem faktów są pliki płytek (`board_spec.h`, `board.ini`). Cele kompilacji,
obrazy, limity, stosy, piny dostępne dla wtyczek oraz kompilację i wgrywanie opisuje
[docs/targets.md](docs/targets.md), a uwagi do poszczególnych płytek są w `docs/boards/`.

Sprawdzone na sprzęcie są trzy płytki: Kincony KC868-A2v3, Waveshare ESP32-S3-Touch-LCD-4.3 i Kincony KC868-A8
(z modułem N16R2, wersja 2.0.3). Waveshare ESP32-S3-POE-ETH-8DI-8DO uruchomiono z wersją 2.0.3. ESP32-S3-DevKitC-1 i
Waveshare ESP32-S3-RS485-CAN są tylko kompilowane i objęte testami automatycznymi.

> **OSTRZEŻENIE – ZAGROŻENIE ŻYCIA (Waveshare ESP32-S3-POE-ETH-8DI-8DO).** Do zacisków tej płytki nigdy nie
> podłączaj napięcia sieci 230 V AC ani żadnego innego napięcia przemiennego. Wyjścia DO1–DO8 to klucze
> tranzystorowe prądu stałego do 40 V DC. Urządzenia zasilane z sieci załączaj tylko przez zewnętrzny przekaźnik
> albo stycznik; obwody 230 V podłącza osoba z uprawnieniami elektrycznymi przy wyłączonym zasilaniu (rozdz. 7).

## 1. Przegląd

| | Waveshare ESP32-S3-Touch-LCD-4.3 | ESP32-S3-DevKitC-1 N16R8 | Waveshare ESP32-S3-RS485-CAN | Kincony KC868-A8 (moduł N16R2) | Kincony KC868-A2v3 | Waveshare ESP32-S3-POE-ETH-8DI-8DO |
|---|---|---|---|---|---|---|
| Katalog / identyfikator | `waveshare_s3_lcd43` / `waveshare-s3-lcd43` | `esp32s3_devkit` / `esp32s3-devkit` | `waveshare_s3_rs485can` / `waveshare-s3-rs485can` | `kc868_a8` / `kc868-a8` | `kc868_a2v3` / `kc868-a2v3` | `waveshare_s3_poe_8di8do` / `waveshare-s3-poe-8di8do` |
| Środowiska (`env`) | `waveshare-s3-lcd43-n16r8` (domyślne; `-ota`, `-test`) | `esp32s3-devkit-n16r8` | `waveshare-s3-rs485can-n16r8` (`-ota`) | `kc868a8-n16r2` (`-ota`) | `kc868-a2v3-n16r8` (`-ota`) | `waveshare-s3-poe-8di8do-n16r8` (`-ota`) |
| Układ, flash, PSRAM | ESP32-S3-WROOM-1-N16R8: 16 MB, 8 MB PSRAM octal | ESP32-S3-WROOM-1-N16R8 albo zgodny moduł N16R8: 16 MB, 8 MB PSRAM octal | ESP32-S3R8 + W25Q128JVSI: 16 MB, 8 MB PSRAM octal | ESP32-WROOM-32E-N16R2 (ESP32-D0WDR2-V3): 16 MB, 2 MB PSRAM quad | ESP32-S3-WROOM-1 N16R8: 16 MB, 8 MB PSRAM octal | ESP32-S3-WROOM-1U-N16R8: 16 MB, 8 MB PSRAM octal |
| Tablica partycji | `16mb_ota_assets.csv` (sloty 5 MB, 2 MB na zasoby) | `16mb_ota.csv` (sloty 5 MB) | `16mb_ota.csv` (sloty 5 MB) | `16mb_ota.csv` (sloty 5 MB) | `16mb_ota.csv` (sloty 5 MB) | `16mb_ota.csv` (sloty 5 MB) |
| Ekran, dotyk | 4,3" 800×480 RGB (ST7262), dotyk GT911, ekspander CH422G | brak | brak | brak | OLED SSD1306 128×64: ekran serwisowy przez 5 min po starcie i 5 min po naciśnięciu S2 | brak |
| SmartPanel | `SMART_PANEL_FM_4` na ekranie (1 panel) | brak (I-28) | brak (I-28) | brak | brak (I-28) | brak (I-28) |
| Sieć | Wi-Fi (klient, punkt dostępowy konfiguracji) | Wi-Fi (klient, punkt dostępowy konfiguracji) | Wi-Fi (klient, punkt dostępowy konfiguracji) | Ethernet LAN8720 (RMII), tylko DHCP; bez Wi-Fi | Ethernet W5500 (SPI), DHCP; bez Wi-Fi | Ethernet W5500 (SPI) z PoE, DHCP; bez Wi-Fi |
| Głęboki sen | tak (budzenie dotykiem albo zegarem) | nie | nie | nie | nie | nie |
| Kanał podświetlenia | tak (kanał `backlight` wtyczki ESP32) | nie | nie | nie | nie | nie |
| Magistrala I2C płytki | GPIO8/9 (CH422G, GT911, złącze I2C) | brak (tylko własne magistrale) | GPIO38/39, wewnętrzna (RTC PCF85063 0x51) | GPIO4/5 (PCF8574 0x22: wejścia DI1–DI8, 0x24: przekaźniki K1–K8, złącze I2C) | GPIO48/47 (DS3231 0x68, EEPROM 0x50, OLED 0x3C, złącze P8) | GPIO42/41 (TCA9554 0x20: wyjścia DO1–DO8, RTC PCF85063 0x51, zaciski SDA/SCL) |
| RS485 | SP3485 na płytce, GPIO15/16 (magistrala `"uart":"board"`) | zewnętrzny nadajnik 3,3 V (domyślnie UART1 TX 17 / RX 18 / DE 16, wyłączona) | izolowany SP3485 na płytce, TX 17 / RX 18 / DE 21 (magistrala `"uart":"board"`, domyślnie wyłączona) | brak nadajnika | na płytce, TX 7 / RX 15, bez DE (magistrala `"uart":"board"`, domyślnie wyłączona) | izolowany, TX 17 / RX 18 / DE 21 (magistrala `"uart":"board"`, domyślnie wyłączona) |
| 1-Wire | `ow1` na GPIO6 (złącze Sensor, domyślnie wyłączona) | `ow1` na GPIO4 (domyślnie wyłączona) | `ow1` na GPIO4 (domyślnie wyłączona) | `ow1` na GPIO14 (TEM/HUMI 1#, włączona) | `ow1` GPIO18, `ow2` GPIO8 (wyłączone) | `ow1` na GPIO1 (zacisk IO1, wyłączona) |
| Piny dla wtyczek | GPIO6 (oraz GPIO11–13, gdy funkcja microSD jest w trybie `gpio`) | 26 pinów złącz (tabela w [docs/targets.md](docs/targets.md)) | GPIO1–14 (J4, P1) | GPIO13, 14, 32, 33 (TEM/HUMI), 34, 35 (A1/A2) | GPIO4–6, 38 (P7), 8, 18 (P6), 9/10 (P4), 16/17 (DI), 39/40 (przekaźniki) | GPIO1 (IO1), 4–11 (DI1–DI8) |

### Funkcje płytek (`board::kFeatures`)

| Funkcja | Gdzie włączona |
|---|---|
| `display`, `touch`, `smartpanel`, `assets`, `deep_sleep`, `backlight_channel` | tylko Touch-LCD-4.3 |
| `wifi` | Touch-LCD-4.3, DevKitC, RS485-CAN |
| `ethernet` | KC868-A2v3 i POE-8DI-8DO (z `eth_spi`, W5500), KC868-A8 (RMII, LAN8720) |
| `mqtt_tls`, `lua`, `psram` | wszystkie płytki |
| `adc_value` | wszystkie płytki ESP32-S3 |
| `rs485`, `modbus` (tylko obraz eksperymentalny, `OPENCLU_EXPERIMENTAL_BUILD`) | wszystkie płytki ESP32-S3 |
| `onewire`, `i2c_expander` | wszystkie płytki |
| `rtc` (zegar na płytce) | RS485-CAN i POE-8DI-8DO (PCF85063), KC868-A2v3 (DS3231) |
| `usb_console` (dziennik na natywnym USB) | tylko KC868-A2v3; pozostałe płytki piszą dziennik na UART0 |
| `oled_service` (ekran serwisowy OLED) | tylko KC868-A2v3 |
| `ws_push` (strona WWW dostaje stan przez WebSocket, `GET /api/ws`) | każdy obraz |
| `gate_alarm` (bramka alarmowa CLU_GATE_ALARM) | tylko obrazy `-gatealarm` (DevKitC, RS485-CAN) |
| `mqtt` (sesja z brokerem MQTT) | każdy obraz (wtyczka MQTT z kanałami) |
| `notify` (powiadomienia o awariach przez MQTT, od 1.23.0; strona „Powiadomienia” od 1.24.0) | każdy obraz: dziennik 100 wpisów, do 20 usterek w wiadomości, kolejka 16 (zadanie `cluio`) |

RS485, Modbus i tożsamość CLU_GATE_MODBUS działają tylko w obrazie eksperymentalnym (flaga kompilacji
`OPENCLU_EXPERIMENTAL_BUILD`, op. 2026-11-27). Obraz publiczny traktuje płytkę jak płytkę bez funkcji
`rs485` i `modbus`: nadajnik RS485 jest na płytce, ale firmware go nie używa.

KC868-A8 nie ma `wifi`, `rs485`, `modbus`, `adc_value` ani `rtc` (rozdz. 4). Konsola serwisowa CLU (telnet,
port 24) działa na każdej płytce z Lua.

- Wtyczka `esp32` obsługuje piny jako DIN/DOUT, próg analogowy i kanał wartości ADC.
- Na Touch-LCD-4.3 ekspandery PCF857x działają tylko na własnej magistrali I2C, bo CH422G odpowiada na adresach
  0x20–0x27 i 0x30–0x3F. Jedna z dwóch magistral UART tej płytki to nadajnik RS485 na płytce.
- PSRAM jest wymagany na każdej płytce (linia LITE bez PSRAM usunięta w 1.36.0).
- Wgrywanie przez USB (op. 2026-12-02): jeśli komputer nie widzi portu, spróbuj kabla USB-A – USB-C zamiast
  USB-C – USB-C (na KC868-A8 zgłoszono to na Macu; dotyczy też innych płytek, nie sprawdzono). Płytki z zasilaniem
  z zacisku (KC868) wgrywaj z podłączonym zasilaczem.
- Termometry 1-Wire: skan magistrali co 60 s, automatyczne podpięcie do huba (do 25 na hub) i automatyczny moduł-hub,
  gdy żadnego nie ma (1.39.0, A-131). Przegląd prosi o discovery w Object Managerze. Termometr, który odpowiada,
  nie da się usunąć; zgubiony można. `SensorSerialNumber` to cały 48-bitowy numer (2.0.0).
- Każda płytka przechowuje ostatnie 4 KB dziennika w pamięci RTC przez restart programowy
  (`BufferLimits::log_tail_bytes`).

Znane ograniczenia: na płytce bez ekranu nie ma SmartPanelu. Na DevKitC pin GPIO0 ma w opisie płytki rolę
przycisku trybu serwisowego, ale żaden kod tego przycisku nie czyta.

## 2. Waveshare ESP32-S3-Touch-LCD-4.3

Opis płytki: `src/bsp/boards/waveshare_s3_lcd43/board_spec.h` (piny `kPins`, blok ekranu `kDisplay`). Środowiska:
`waveshare-s3-lcd43-n16r8` z pochodnymi `-ota` i `-test`. Źródła:
[dokumentacja Waveshare](https://docs.waveshare.net/ESP32-S3-Touch-LCD-4.3/),
[schemat (PDF)](https://files.waveshare.net/wiki/ESP32-S3-Touch-LCD-4.3/manual/ESP32-S3-Touch-LCD-4.3-Sch.pdf),
[repozytorium przykładów](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-4.3)
(konfiguracja `BOARD_WAVESHARE_ESP32_S3_TOUCH_LCD_4_3.h`).

Opis dotyczy wersji **bez litery „B”**. Wersja 4.3B ma inne peryferia (m.in. regulację jasności PWM
i izolowane wejścia/wyjścia) i ten opis jej nie obejmuje.

W kodzie numery pinów występują wyłącznie w
[src/bsp/boards/waveshare_s3_lcd43/board_spec.h](src/bsp/boards/waveshare_s3_lcd43/board_spec.h)
(tabela `kPins`, blok `kDisplay`) i w [src/bsp/board.h](src/bsp/board.h) (stałe `bsp` wyliczane z tej tabeli).

### 2.1. Dane ogólne

| Parametr | Wartość |
|---|---|
| Moduł | ESP32-S3-WROOM-1-**N16R8** |
| Procesor | Xtensa LX7, 2 rdzenie, do 240 MHz |
| Pamięć wewnętrzna | 512 KB SRAM, 384 KB ROM |
| Flash | 16 MB, JEDEC `0x464018` (QIO, 80 MHz) |
| PSRAM | 8 MB, **Octal** (OPI), 80 MHz |
| Radio | Wi-Fi 2,4 GHz 802.11 b/g/n, Bluetooth 5 LE, antena PCB |
| Wyświetlacz | 4,3" IPS, 800 × 480, 65 tys. kolorów, 270 cd/m², kąt widzenia 160° |
| Sterownik LCD | ST7262, interfejs RGB (16 bitów, RGB565) |
| Dotyk | pojemnościowy, 5 punktów, sterownik GT911 (I2C, z przerwaniem), szkło hartowane |
| Zasilanie | USB-C 5 V albo ogniwo Li-ion 3,7 V (PH2.0) |
| Pobór (firmware fabryczny) | ok. 5 V / 450 mA; wg FAQ ok. 1,28 W |
| Temperatura pracy | 0 … 65 °C |
| Wymiary | 105,4 × 67,1 mm (bez dotyku), 106,1 × 67,8 mm (z dotykiem) |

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

### 2.3. Mapa GPIO ESP32-S3

To ta sama tabela co `kPins` w pliku `src/bsp/boards/waveshare_s3_lcd43/board_spec.h`. Stałe `bsp`
(`src/bsp/board.h`) są z niej wyliczane, w kodzie nie ma innych numerów GPIO.

- **Rola** – do czego pin służy na płytce. Pin z rolą nigdy nie jest pinem wtyczki. `None` oznacza pin wolny
  dla wtyczek.
- **`caps`** – co wolno wtyczce, gdy pin nie ma roli: DIN (wejście cyfrowe), DOUT (wyjście cyfrowe), AIN (wejście
  analogowe, ADC), 1-Wire.
- **Rozruchowy** – pin rozruchowy (strapping). Wtyczka może go użyć tylko jako wejścia.
- **Kolejność linii danych LCD** (kolumna `line` w pliku płytki): D0–D4 = B3–B7, D5–D10 = G2–G7, D11–D15 = R3–R7.
  Numer `DATAn` w opisie to `line`. Piny microSD: MOSI, SCK, MISO = `kSdLineMosi`, `kSdLineSck`, `kSdLineMiso`.

| GPIO | Rola (`Role`) | `caps` | Rozruchowy | Złącze | Przyczyna (tekst na stronie WWW) |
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
| 19 | UsbCan | – | – | – | USB D− albo CAN RX – nieużywane |
| 20 | UsbCan | – | – | – | USB D+ albo CAN TX – nieużywane |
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

**Funkcja płytki `sd` (microSD)** obejmuje GPIO11, 12 i 13 (rola `SdSpi`). Ma dwa tryby: `gpio` (domyślny) i `sd`.
W trybie `gpio` piny są wolne dla wtyczek jako DIN, DOUT albo linie własnej magistrali I2C (na płytce jest
podciąganie 10 kΩ, ADC nie ma). W trybie `sd` zajmuje je karta. Tryb jest zapisany w `/plugins/board.json`
(`PUT /api/board/pins`), a zmiana działa po restarcie.

Uwagi do pinów:

- GPIO6 (złącze Sensor AD) to ADC1_CH5, jedyny wolny pin z wejściem analogowym.
- GPIO4 (GT911 INT) to RTC GPIO, źródło wybudzenia z głębokiego snu. GPIO0 nie nadaje się na źródło wybudzenia.
- GPIO8/9 mają podciąganie 4,7 kΩ na płytce.
- RS485 (GPIO15/16) ma automatyczne przełączanie kierunku w SP3485.
- GPIO19/20 przełącza FSUSB42 (EXIO5) między USB a CAN.

**Magistrala 1-Wire.** GPIO6 to jedyny pin, na którym może działać 1-Wire. Podłączenie na złączu Sensor: DQ
czujników do AD (GPIO6), VDD do 3V3, GND do GND (czujniki zasilane, nie pasożytniczo). Magistrala wymaga
**zewnętrznego rezystora 4,7 kΩ między AD (GPIO6) a 3V3**. Płytka nie ma podciągania na GPIO6, a wewnętrzne
podciąganie ESP32-S3 (ok. 45 kΩ) jest o wiele za słabe. Gdy wtyczka 1-Wire jest włączona, GPIO6 nie jest kanałem
wtyczki ESP32.

Praktycznie wszystkie GPIO są zajęte. Do rozbudowy zostają: **GPIO6** (Sensor AD), magistrala **I2C** (złącze 4P),
**RS485**, **CAN** (kosztem natywnego USB) i linie **EXIO** ekspandera. Nadajnik RS485 jest magistralą
`"uart":"board"` wtyczki `rs485` (automatyczny kierunek, bez pinu DE). Ekspandery PCF857x nie mogą pracować na
magistrali I2C płytki, bo CH422G odpowiada na adresach 0x20–0x27 i 0x30–0x3F. Podłącza się je do własnej
magistrali, np. na GPIO11/12 przy funkcji microSD w trybie `gpio`.

### 2.4. Ekspander CH422G (I2C)

Układ zajmuje adresy **0x20–0x27 i 0x30–0x3F**. Innych urządzeń I2C o takich adresach nie wolno podłączać.
Pomiar na płytce (skan 0x08–0x77 przy pustym złączu I2C) pokazał, że CH422G potwierdza każdy z tych 24 adresów,
choć firmware używa tylko trzech. Na tej magistrali nie zadziałają więc PCF8574, PCF8575, MCP23017 i TCA9534
(0x20–0x27) ani PCF8574A (0x38–0x3F).

Protokół jest nietypowy: każdy „rejestr” to osobny adres I2C, a zapis to 1 bajt bez numeru rejestru (`0x24` –
konfiguracja, `0x38` – wyjścia EXIO0..7, `0x26` – odczyt wejść). Stanu wyjść nie da się odczytać, więc firmware
trzyma jego kopię ([src/bsp/ch422g/ch422g.cpp](src/bsp/ch422g/ch422g.cpp)).

| Linia | Sygnał | Działanie | Stan ustawiany przy starcie |
|---|---|---|---|
| EXIO0 | – | niepodłączona | 1 |
| EXIO1 | CTP_RST | reset GT911, aktywny niski | 1 (zwolniony) |
| EXIO2 | DISP | włączenie przetwornicy podświetlenia MP3302 | **0** (włączana po narysowaniu pierwszej klatki) |
| EXIO3 | LCD_RST | reset ST7262, aktywny niski | 1 (impuls resetu przy inicjalizacji; 0 w głębokim śnie) |
| EXIO4 | SD_CS | CS karty microSD, aktywny niski | 1 (nieaktywny) |
| EXIO5 | USB_SEL | **0 = USB na złączu #2, 1 = CAN** | **1** |
| EXIO6, EXIO7 | – | niepodłączone | 1 |

> **Uwaga (FAQ Waveshare):** gdy EXIO5 = 1, natywny port USB znika z komputera, bo linie idą do CAN. Firmware
> openClu ustawia EXIO5 = 1 przy starcie, ponieważ kabel w gnieździe USB-C #2 uruchamia USB-Serial-JTAG
> i zatrzymuje nadawanie Wi-Fi. Do wgrywania i konsoli służy złącze USB-C #1 (CH343P).

### 2.5. Wyświetlacz (ST7262, RGB)

| Parametr | Wartość (zgodna z przykładami Waveshare) |
|---|---|
| Rozdzielczość | 800 × 480 |
| Format | RGB565, 16 linii danych |
| Zegar pikseli (PCLK) | 15 MHz (stabilnie 14–18 MHz na SDK „high_perf”, poniżej 14 MHz brak obrazu), dane na zboczu opadającym (`pclk_active_neg = 1`) |
| HSYNC | impuls 4, back porch 8, front porch 8 |
| VSYNC | impuls 4, back porch 8, front porch 8 |
| Częstotliwość odświeżania | ok. 37 Hz ((800+20)×(480+20) taktów na klatkę przy 15 MHz) |
| Reset | EXIO3 (CH422G) |
| Podświetlenie | MP3302, włączanie EXIO2; **bez regulacji jasności** (EN tylko wł./wył., prąd ustalony rezystorem R8) |

Kolejność bitów danych (D0…D15): B3, B4, B5, B6, B7, G2, G3, G4, G5, G6, G7, R3, R4, R5, R6, R7, czyli
GPIO 14, 38, 18, 17, 10, 39, 0, 45, 48, 47, 21, 1, 2, 42, 41, 40.

Ramka obrazu (800×480×2 B = 750 KB) musi leżeć w **PSRAM**. Panel RGB nie ma własnej pamięci, więc ESP32-S3
wysyła obraz cały czas przez DMA. Tak jak w przykładach Waveshare są dwie ramki: LVGL rysuje całą klatkę
w ramce niewyświetlanej, a sterownik przełącza ramki na granicy klatki. Nie ma kopiowania ani rysowania
w ramce, którą DMA właśnie wysyła. Firmware używa buforów odbijających (bounce buffers) w SRAM
([src/bsp/display/display.cpp](src/bsp/display/display.cpp)), bo przy obciążeniu PSRAM (Wi-Fi, rysowanie) obraz
potrafi się przesuwać lub migać.

Konfiguracja SDK nie ustawia `CONFIG_LCD_RGB_RESTART_IN_VSYNC`, więc po operacjach na pamięci flash (zapis NVS,
OTA) sterownik nie wznawia transmisji na VSYNC. Skutków nie sprawdzono na płytce.

### 2.6. Dotyk (GT911)

| Parametr | Wartość |
|---|---|
| Magistrala | I2C GPIO8/9, 400 kHz |
| Adres | **0x5D** (INT = 0 podczas zwolnienia resetu), alternatywnie 0x14 |
| Reset | EXIO1 (CH422G) |
| INT | GPIO4 |
| Punkty | do 5 |

Sekwencja wyboru adresu: INT jako wyjście = 0 → RESET = 0 (≥10 ms) → RESET = 1 → INT trzymane nisko jeszcze
≥5 ms → INT jako wejście → ≥50 ms na start układu ([src/bsp/gt911/gt911.cpp](src/bsp/gt911/gt911.cpp)).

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

### 2.8. Przyciski i diody

| Element | Funkcja |
|---|---|
| BOOT (K1) | GPIO0 – przytrzymany podczas resetu włącza tryb wgrywania |
| RESET (K2) | EN – restart układu |
| PWR | dioda zasilania 3V3 |
| CHG | ładowanie akumulatora w toku |
| DONE | akumulator naładowany |

Ręczne wejście w tryb wgrywania: przytrzymaj BOOT → podłącz USB (albo naciśnij RESET) → puść BOOT. Przez złącze
#1 (CH343P) esptool robi to sam (linie DTR/RTS).

### 2.9. Zasilanie i akumulator

- **USB-C 5 V** zasila szynę 5 V. Z niej **SGM2212-3.3** (LDO 800 mA) daje 3V3 dla całej elektroniki (ESP32-S3,
  LCD, GT911, CH422G, SD).
- **CS8501** to ładowarka ogniwa Li-ion połączona z przetwornicą podnoszącą. Przy zasilaniu z USB ładuje ogniwo,
  a bez USB podnosi napięcie ogniwa do 5 V na tę samą szynę.
- Prąd ładowania ustala **R45**: 1,2 kΩ → 580 mA (fabrycznie), 0,75 kΩ → 900 mA, 0,68 kΩ → 1000 mA,
  5 kΩ → 160 mA.
- Ogniwo: **wyłącznie jedno ogniwo 3,7 V** (Li-ion/Li-Po). Waveshare zaleca do ok. 2000 mAh.
- **Nie ma pomiaru napięcia akumulatora**: miejsca na dzielnik do ADC (R88–R92) są niewlutowane. Firmware nie zna
  stanu naładowania. Pomiar wymaga dołożenia dzielnika, np. do złącza Sensor AD (GPIO6, ADC1).

#### Uśpienie a pobór prądu

Wszystko na płytce jest zasilane z jednej szyny 3V3, bez wyłączników. W głębokim śnie ESP32-S3 pobiera kilka µA,
ale nadal pracują:

- przetwornica CS8501 (przy zasilaniu z ogniwa) i LDO SGM2212 – prąd spoczynkowy,
- sterownik LCD ST7262 (firmware trzyma go w resecie przez EXIO3),
- GT911 – musi skanować, bo to on budzi panel dotykiem,
- CH422G – utrzymuje stan linii (podświetlenie wyłączone, LCD w resecie).

**Pobór w głębokim śnie jest więc rzędu miliamperów, a nie mikroamperów.** Wartość trzeba zmierzyć na konkretnym
egzemplarzu i z niej policzyć czas pracy na akumulatorze. Największą oszczędność daje i tak wygaszenie ekranu,
bo podświetlenie to większość z ok. 1,3 W.

Tryby openClu ([src/power/power_manager.cpp](src/power/power_manager.cpp)):

| Tryb | Podświetlenie | LCD | Wi-Fi / WWW | Budzenie |
|---|---|---|---|---|
| Aktywny | wł. | odświeżany | działa | – |
| Ekran wygaszony | wył. (EXIO2 = 0) | reset (EXIO3 = 0), zegar pikseli 4,3 MHz, CPU w trybie `auto` 80–240 MHz | działa | dotyk (odpytywany co 50 ms) |
| Głęboki sen | wył. | reset (EXIO3 = 0) | wyłączone | dotyk (GT911 INT → GPIO4, ext1) i/lub zegar |

Przy wygaszaniu ekranu firmware wyłącza podświetlenie, wstrzymuje interfejs, trzyma ST7262 w resecie
(EXIO3 = 0), obniża zegar pikseli do 4,3 MHz i przełącza taktowanie CPU w tryb `auto` (80–240 MHz zależnie od obciążenia). Gdy
ustawienie „Taktowanie procesora” (`cpu_clock`) to 80, zostaje stałe 80 MHz. 80 MHz to najniższe taktowanie, przy
którym działa Wi-Fi (APB zostaje na 80 MHz). Strumień RGB nadal płynie z PSRAM, bo ESP-IDF 5.5.4 nie potrafi go
zatrzymać bez linii DISP.

Przy wybudzeniu kolejność jest odwrotna: CPU według ustawienia `cpu_clock` (domyślnie `auto` od 2.0.0), zegar
pikseli 15 MHz, zwolnienie resetu, wznowienie interfejsu, podświetlenie po 100 ms (start ST7262) + 60 ms (narysowanie
jednej klatki). Sterownik zmienia zegar pikseli dopiero na następnym VSYNC, więc jedna wolna klatka (820 × 500
taktów przy 4,3 MHz = 95,3 ms) może opóźnić wybudzenie. Budżet to 100 ms, stąd dolna granica 4,1 MHz.
Oszczędności prądu nie zmierzono.

Wybudzenie z głębokiego snu to pełny restart (ok. 1–2 s do obrazu, kilka sekund do Wi-Fi). Biegunowość INT
w spoczynku zależy od konfiguracji fabrycznej GT911. Firmware mierzy ją przed uśpieniem i ustawia przeciwne
zbocze wybudzenia.

### 2.10. Pamięć flash – partycje

[platform/partitions/16mb_ota_assets.csv](platform/partitions/16mb_ota_assets.csv):

| Partycja | Adres | Rozmiar | Przeznaczenie |
|---|---|---|---|
| nvs | 0x9000 | 20 KB | ustawienia openClu, kalibracje Wi-Fi |
| otadata | 0xE000 | 8 KB | wybór slotu OTA, stan potwierdzenia |
| app0 | 0x10000 | 5 MB | firmware (slot A) |
| app1 | 0x510000 | 5 MB | firmware (slot B) |
| assets | 0xA10000 | 2 MB | obraz zasobów `assets.bin`: czcionki OLED w wysokiej rozdzielczości, tła skórek JPEG |
| storage | 0xC10000 | 3,9 MB | LittleFS – pliki projektu Grenton, pliki wtyczek |
| coredump | 0xFF0000 | 64 KB | zrzut pamięci po awarii |

Zmiana tablicy partycji wymaga wgrania przez USB (plik
`bin/full/<env>/<wersja>/FLASH_USB.txt`). OTA tablicy nie zmienia. Plik `assets.bin` leży w tym
samym katalogu wersji.

### 2.11. Znane pułapki

| Objaw | Przyczyna | Rozwiązanie |
|---|---|---|
| Komputer nie widzi portu natywnego USB | EXIO5 = 1 (tryb CAN) | tak ma być; konsola i wgrywanie przez złącze #1 |
| Czarny ekran po wgraniu | brak PSRAM OPI lub zła wielkość flash w konfiguracji | `qio_opi` jest w `platformio.ini` (`[esp32s3_base]`), rozmiar 16 MB w `board.ini` płytki |
| Obraz „pływa” lub miga | ramka w PSRAM bez buforów odbijających | bufory odbijające (`kDisplay.lcd_bounce_lines`) |
| Krótkie poziome kreski i fragmenty obrazu przy lewej krawędzi, pojawiają się i znikają | przerwanie ekranu nie nadąża uzupełnić bufora odbijającego, bo przy pracy Wi-Fi PSRAM ma za małą przepustowość (demo producenta działa bez Wi-Fi, z PSRAM 120 MHz i kodem w PSRAM) | SDK Arduino „high_perf” zalecane przez Waveshare (XIP z PSRAM, cache 64 B, -O2; `platformio.ini`), sprawdzone na płytce. Bufor ma 20 linii, tak jak zaleca Waveshare; przy 10 liniach cały obraz skakał. PSRAM 120 MHz ustawiony przez `custom_sdkconfig` nie startował |
| Nowe urządzenie I2C nie działa | konflikt adresu z CH422G (0x20–0x27, 0x30–0x3F) lub GT911 (0x5D) | inny adres urządzenia |
| Natychmiastowe wybudzenie z głębokiego snu | palec na ekranie albo zła biegunowość INT | firmware czeka na zdjęcie palca i mierzy stan INT |
| Brak odbioru RS485 w przykładach Waveshare | błąd niektórych wersji ESP-IDF/Arduino (FAQ Waveshare) | firmware steruje SP3485 przez własną magistralę wtyczki `rs485` (`"uart":"board"`); odbioru nie sprawdzono na płytce |
| Pomyłka wtyczki akumulatora | PH2.0 i HY2.0 wyglądają podobnie | akumulator tylko do PH2.0 |

### 2.12. Dokumentacja układów

| Układ | Funkcja | Dokumentacja |
|---|---|---|
| ST7262 | sterownik LCD | [PDF](https://www.waveshare.net/w/upload/d/d5/ST7262.pdf) |
| GT911 | dotyk | [PDF (CN)](https://www.waveshare.net/w/upload/e/eb/GT911.pdf) |
| CH422G | ekspander I/O | [PDF (EN)](https://www.waveshare.net/w/upload/8/8c/CH422DS1_EN.PDF) |
| CH343P | USB-UART | [PDF (EN)](https://www.waveshare.com/w/upload/a/a3/CH343DS1-en.PDF) |
| TJA1051T/3 | nadajnik CAN | [PDF](https://www.nxp.com/docs/en/data-sheet/TJA1051.pdf) |
| SP3485 | nadajnik RS485 | – |
| CS8501 | ładowarka Li-ion + boost 5 V | – |
| MP3302 | przetwornica podświetlenia | – |
| SGM2212-3.3 | LDO 3,3 V / 800 mA | – |
| FSUSB42UMX | przełącznik USB/CAN | – |

Model 3D: [ESP32-S3-Touch-LCD-4in3_3D_Drawing.zip](https://www.waveshare.net/w/upload/c/cb/ESP32-S3-Touch-LCD-4in3_3D_Drawing.zip).

## 3. ESP32-S3-DevKitC-1 N16R8

Opis płytki: `src/bsp/boards/esp32s3_devkit/board_spec.h`, środowisko `esp32s3-devkit-n16r8`. Uwagi do płytki:
[docs/boards/esp32s3_devkit.md](docs/boards/esp32s3_devkit.md). Piny dostępne dla wtyczek i domyślne magistrale:
[docs/targets.md](docs/targets.md).

- Moduł ESP32-S3-WROOM-1 N16R8: 16 MB flash, 8 MB PSRAM octal. GPIO26–32 (flash) i GPIO35–37 (PSRAM) nie są
  dostępne dla wtyczek.
- Płytka nie ma ekranu, dotyku, karty SD ani nadajnika RS485. Każde wolne GPIO jest wyprowadzone na złącza.
  Nie ma zadania `ui`, zadanie `clu` działa na rdzeniu 1. Nie ma modułu `SMART_PANEL_FM_4` (I-28).
- USB: USB-Serial-JTAG na GPIO19/20, UART0 (GPIO43/44) przez mostek USB-UART.
- Piny rozruchowe: GPIO0 (przycisk BOOT), GPIO3 (JTAG, tylko wejście), GPIO45, GPIO46.
- GPIO1–10 mają ADC1, który działa razem z Wi-Fi. GPIO11–20 mają tylko ADC2, który zajmuje Wi-Fi, więc firmware
  nie oferuje tam wejścia analogowego.
- Dioda RGB na GPIO38 (wersja 1.1) albo GPIO48 (wersja 1.0) obciąża tę linię. Od wersji płytki zależy więc,
  który pin jest zajęty przez diodę.
- Domyślne magistrale, wszystkie wyłączone: 1-Wire `ow1` na GPIO4, RS485 `rs485` na UART1 (TX 17 / RX 18 / DE 16,
  zewnętrzny nadajnik 3,3 V, podłączenie w [docs/targets.md](docs/targets.md)), własna I2C `i2c1` (SDA 8 / SCL 9).
- GPIO0 ma w opisie płytki rolę „przycisk BOOT – tryb serwisowy”, ale żaden kod tego przycisku nie czyta.

## 4. Kincony KC868-A8 z modułem ESP32-WROOM-32E-N16R2

Opis płytki: `src/bsp/boards/kc868_a8/board_spec.h`, środowisko `kc868a8-n16r2` (`-ota`). Obraz 1.36.0 się buduje,
a płytka z tym obrazem działa na sprzęcie (wersja 2.0.3). Uwagi do płytki:
[docs/boards/kc868_a8.md](docs/boards/kc868_a8.md). Piny dostępne dla wtyczek, domyślna magistrala, limity i stały
zestaw modułów: [docs/targets.md](docs/targets.md).

Decyzje operatora z 2026-12-01:

- Płytka wymaga wymiany modułu. Fabryczny ESP32-WROOM-32 (4 MB, bez PSRAM) zastępuje ESP32-WROOM-32E-N16R2
  (esptool: `ESP32-D0WDR2-V3 (revision v3.1)`, 240 MHz, kwarc 40 MHz). Linia LITE dla oryginalnego modułu została
  usunięta w 1.36.0.
- Tylko klasa `full` (emulacja CLU z Lua i PSRAM).
- Sieć jak dotąd: Ethernet LAN8720 na RMII; funkcja `wifi` wyłączona i nie budowana.
- Stały zestaw modułów i hub 1-Wire jak dotąd; wyjścia to przekaźniki.
- Od 2.0.1 tylko stos zadania `clu` (24 KB) jest w PSRAM; `logcon`, `cluplug`, `cluio` i
  pozostałe stosy zostają w pamięci wewnętrznej, PSRAM ma poza tym stertę (sterta Lua, duże bufory). Klasyczny ESP32
  nie wykonuje kodu z PSRAM, więc każdy odczyt i zapis flash przez sterownik (LittleFS, NVS) wyłącza pamięć
  podręczną, a ESP-IDF v5.5.4 sprawdza wtedy, czy stos wołającego zadania jest wewnętrzny
  (`components/spi_flash/cache_utils.c:56-64` i `:125-127`). Dlatego wywołania flash zadania `clu` wykonuje zadanie
  `flash_io` ze stosem wewnętrznym 3 KB (espPlatform 0.63.0, pakiet SDK panel.10, który na ESP32 pozwala na stosy w
  PSRAM). Do 2.0.0 wszystkie stosy były wewnętrzne.

Fakty sprzętowe:

- ESP32-WROOM-32E-N16R2: 16 MB flash (tablica `platform/partitions/16mb_ota.csv`, sloty OTA po 5 MB), 2 MB PSRAM
  quad w obudowie układu. Zmiana tablicy partycji: pierwsza instalacja to wgranie przez USB
  (`python3 platform/scripts/flash/flash.py kc868a8-n16r2 --port <port>`), nie OTA. Nowy moduł nie ma żadnych
  danych, więc nic nie jest przenoszone; ustawienia wracają tylko z pliku kopii zrobionej na starej płytce
  (Serwis › Kopia ustawień). GPIO6–11 (flash) nie są dostępne dla wtyczek.
- GPIO16 to linia CS pamięci PSRAM tego układu, zegar PSRAM to zegar flash GPIO6 (ESP-IDF v5.5.4
  `components/esp_psram/esp32/esp_psram_impl_quad.c:120-121`, `897-905`). GPIO17 zostaje zegarem RMII Ethernetu.
  Opis płytki daje GPIO16 rolę `Psram` i żaden sterownik ani wtyczka go nie używa.
- Na fabrycznej płytce GPIO16 jest linią odbiornika 433 MHz przez bufor U17 (schemat KC868-A8 z 2021-09-16).
  U17 trzeba usunąć albo odciąć jego wyjście na każdej płytce z tym modułem, bo inaczej odbiornik steruje linią CS
  pamięci PSRAM. Na płytce operatora U17 jest usunięty (operator 2026-12-01).
- Wyjście INT układu PCF8574 wejść (0x22) jest połączone z nóżką 27 modułu, czyli GPIO16 na WROOM-32E (operator
  2026-12-01, test ciągłości). Przy zmianie wejścia PCF8574 ściąga INT do masy, a więc także CS pamięci PSRAM; PSRAM
  odpowiada wtedy 0xFF. Na 1.36.0 zwarcie DI1 zawiesiło płytkę (zrzut: zadanie cluio w `notify::take_zone`,
  `platform/src/notify/notify_runtime.cpp:209`, zwalnia 0xffffffff z `std::string` w PSRAM), a po restarcie PSRAM nie
  został znaleziony (`board.psram.found` 0, `psram_missing`), bo INT zostaje w stanie niskim do odczytu wejść;
  firmware działał w trybie bezpiecznym po serii awarii. Samo usunięcie U17 nie wystarcza: nóżkę INT trzeba odgiąć
  albo przeciąć jej ścieżkę i zostawić niepodłączoną (op. 2026-12-01: INT nie idzie do żadnego innego GPIO; firmware
  odpytuje układ co 10 ms bez INT), zanim ten moduł zacznie pracować. Firmware nie może tego zabezpieczyć. Dowód: po
  odgięciu nóżki INT (operator 2026-12-01) przełączanie DI8 nie restartuje płytki, `board.psram.found` zostaje
  2097152, a `crash_streak` 0 (odczyt API).
- Przeróbka płytki, żeby uruchomić openClu (op. 2026-12-01 i 2026-12-02):
  1. moduł ESP32-WROOM-32E-N16R2 zamiast fabrycznego ESP32-WROOM-32,
  2. usunięty bufor U17,
  3. nóżka INT układu PCF8574 wejść (0x22) odgięta od nóżki 27 modułu (GPIO16, CS pamięci PSRAM) i
     niepodłączona,
  4. pierwsze wgranie przez USB z podłączonym zasilaczem 12 V: mostek USB-UART jest zasilany z płytki, VBUS złącza
     USB nie jest podłączony,
  5. port USB zwykle nie działa przy kablu USB-C – USB-C (na Macu); użyj kabla USB-A – USB-C albo przejściówki
     (hipoteza, niepotwierdzona: gniazdo USB-C bez rezystorów CC; host USB-A ich nie potrzebuje).
  Od 2.0.0 za stałymi modułami można dodać własne.
- Wejścia DI1–DI8 (PCF8574 0x22) i przekaźniki K1–K8 (PCF8574 0x24) są na magistrali I2C płytki (GPIO4/5). To
  wbudowane instancje PCF857x o nazwach `din` i `rel`. Wejścia nie mają linii przerwania: schemat nie prowadzi INT
  ekspandera do ESP32, a GPIO16 należy do PSRAM; wejścia odczytuje próbkowanie co 10 ms.
- Ethernet LAN8720 na RMII (PHY 0, wyjście zegara GPIO17, MDC 23, MDIO 18) to jedyne łącze, tylko z DHCP.
  Wi-Fi nie ma.
- Zestaw modułów fabrycznych jest stały i zablokowany (własne moduły można dodać za nimi, od 2.0.0):
  - `INTERNAL_IO_MODULE_DIN_8` – wyjścia DOUT na K1–K8, wejścia DIN na DI1–DI8,
  - `INTERNAL_DIGITAL_INPUT_MINI_FM` – hub 1-Wire dla najwyżej 25 czujników `ONEW_SENSOR` na `ow1` (GPIO14),
    z dwoma wejściami na GPIO13 i GPIO32.

  Każde powiązanie jest zablokowane (wejścia GPIO13/GPIO32 zostają w trybie `din`) i do portów tych modułów
  nie da się powiązać nic innego.
- Wolne piny: TEM/HUMI 2#–4# (GPIO13, 32, 33; cyfrowe, 1-Wire, UART) oraz A1/A2 (GPIO34/35, 0–5 V, tylko wejście,
  bez podciągania). Nie ma kanału wartości analogowej (`adc_value` wyłączona) ani nadajnika RS485.
- Pamięć: po przeniesieniu stosu zadania `clu` do PSRAM (wyżej) wolna wewnętrzna pamięć RAM wzrosła z 109 948 B
  do 129 268 B (pomiar z wersją 2.0.1).
- Nie sprawdzono na płytce: wersji płytki (przyjęto V1.4), kolejności złączy TEM/HUMI i pełnego zakresu A1/A2.

## 5. Waveshare ESP32-S3-RS485-CAN

Opis płytki: `src/bsp/boards/waveshare_s3_rs485can/board_spec.h`. Środowiska: `waveshare-s3-rs485can-n16r8`
(z pochodnym `-ota`). Płytka jest tylko kompilowana, nie była sprawdzana na
sprzęcie. Dane celu: [docs/targets.md](docs/targets.md).

Źródła: strona produktu Waveshare (SKU 32154; wariant `-U`, SKU 34781, ma antenę SMA), wiki
`ESP32-S3-RS485-CAN`, schemat `ESP32-S3-RS485-CAN-Schematic.pdf` (jedna strona, z tabelą przydziału GPIO)
i przykład Arduino `ESP32-S3-RS485-CAN-Demo.zip` (`WS_GPIO.h`, `I2C_Driver.h`, `WS_RS485.cpp`, `WS_CAN.cpp`,
`WS_PCF85063.h`). Wszystko pochodzi z `files.waveshare.com/wiki/ESP32-S3-RS485-CAN/`.

### 5.1. Układy

| Układ | Oznaczenie | Funkcja |
|---|---|---|
| ESP32-S3R8 (sam układ, 8 MB PSRAM octal w obudowie) | U2 | mikrokontroler, kwarc 40 MHz Y1 |
| W25Q128JVSI | U6 | flash QSPI 16 MB (3,3 V, VDD_SPI) |
| XL1509-ADJE1 | – | przetwornica 7–36 V → 5 V (wejście na zacisku śrubowym) |
| MP1605GTF-Z | U1 | przetwornica 5 V → 3,3 V, 2 A (strona mikrokontrolera) |
| B0505LS-1W | U3 | izolowana przetwornica 5 V → 5 V (strona magistrali, „Relay-5V”) |
| ME6217C33M5G | U4 | LDO 3,3 V, 800 mA, tylko strona magistrali („Relay-3V3”) |
| π163E31 | U9 | 6-kanałowy izolator cyfrowy: TXD1, RS485_EN, TXD2 w stronę magistrali, RXD1, RXD2 z powrotem |
| SP3485EN | U7 | nadajnik RS485 (strona magistrali, izolowany) |
| TJA1051T/3/1J | U8 | nadajnik CAN (strona magistrali, izolowany; pin S do GND przez R18 0 Ω = tryb normalny) |
| PCF85063AT | U10 | RTC, adres I2C 0x51, kwarc 32,768 kHz Y2 (2,0×1,2 mm, obciążenie 12,5 pF: CAP_SEL 1, patrz 5.5), ogniwo podtrzymujące na J7 |
| Antena ceramiczna / IPEX (U.FL) | J3 / J1 | wybór rezystorem 0 Ω R12 (domyślnie ceramiczna) |

Strona produktu podaje „izolację optyczną”. Na schemacie jest izolator cyfrowy π163E31, transoptora nie ma.

### 5.2. Mapa GPIO

Wszystkie GPIO układu (tabela „GPIO” na schemacie i połączenia U2). „Złącze” to pin P1 (2×10, raster 2,0 mm)
albo J4 (4 piny).

| GPIO | Zastosowanie | Złącze | Uwagi |
|---|---|---|---|
| 0 | przycisk BOOT (Key1, podciąganie 10 kΩ R16) | – | pin rozruchowy (stan niski przy resecie = tryb wgrywania) |
| 1 | wolny | J4-1 | ADC1_CH0 |
| 2 | wolny | J4-2 | ADC1_CH1 |
| 3 | wolny | P1-9 | ADC1_CH2; pin rozruchowy (źródło JTAG), nieustalony przy resecie |
| 4–10 | wolne | P1-11, 13, 15, 17, 19, 20, 18 (GPIO4, 5, 6, 7, 8, 9, 10) | ADC1_CH3–CH9 |
| 11–14 | wolne | P1-16, 14, 12, 10 (GPIO11, 12, 13, 14) | tylko ADC2 (zajęty przez Wi-Fi): bez wejścia analogowego |
| 15 | CAN TXD (TXD2 → izolator → TJA1051 TXD) | – | nieużywany przez firmware |
| 16 | CAN RXD (TJA1051 RXD → izolator → RXD2) | – | nieużywany przez firmware |
| 17 | RS485 TXD (TXD1 → izolator → SP3485 DI) | – | UART1 TX w przykładzie |
| 18 | RS485 RXD (SP3485 RO → izolator → RXD1) | – | UART1 RX w przykładzie |
| 19, 20 | natywny USB D−/D+ (USB-Serial-JTAG, USB-C przez 22 Ω R14/R15) | P1-8 (D−), P1-6 (D+) | |
| 21 | RS485_EN (→ izolator → połączone DE i /RE SP3485) | – | UART1 RTS w trybie RS485 half-duplex (w przykładzie `setPins(-1,-1,-1,21)` + `UART_MODE_RS485_HALF_DUPLEX`) |
| 26 | SPICS1: wybór PSRAM octal w obudowie (pin 28 U2 niepodłączony na płytce) | – | |
| 27–32 | flash W25Q128 (SPIHD, SPIWP, SPICS0, SPICLK, SPIQ, SPID) | – | |
| 33–37 | PSRAM octal w obudowie | – | |
| 38 | RTC SCL (podciąganie 10 kΩ R32) | – | |
| 39 | RTC SDA (podciąganie 10 kΩ R33) | – | |
| 40 | RTC INT (otwarty dren, podciąganie 10 kΩ R34) | – | |
| 41, 42, 47, 48 | niepodłączone | – | przykład `WS_GPIO.h` nazywa GPIO47 `GPIO_PIN_CH1`; to kopia z innej płytki Waveshare, na tym schemacie nic tam nie ma |
| 43 | UART0 TXD (konsola) | P1-5 | na płytce nie ma mostka USB-UART |
| 44 | UART0 RXD (konsola) | P1-7 | |
| 45, 46 | niepodłączone | – | piny rozruchowe: wewnętrzne ściąganie do masy daje VDD_SPI 3,3 V (właściwe dla W25Q128) i normalny start |

### 5.3. Złącza

P1, 2×10, raster 2,0 mm:

| Pin | Sygnał | Pin | Sygnał |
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

J4 (4 piny): 1 GPIO1, 2 GPIO2, 3 3V3, 4 GND. Strona produktu wymienia tylko „GPIO1, GPIO2, 3V3, GND” i złącze
„20-pin 2.00 mm”. Na płytce oba złącza, P1 i J4, są wlutowane i dostępne.

Pozostałe: J2 zacisk śrubowy zasilania (7–36 V), J6 RS485 A/B (strona produktu: A+, B−, GND = izolowana masa
SGND), J5 CAN H/L, USB-C (5 V, tylko natywny USB), J7 ogniwo podtrzymujące RTC (SH1.0, 2 piny), H2 zworka
120 Ω RS485, H1 zworka 120 Ω CAN.

### 5.4. Zasilanie

- Zacisk śrubowy J2, 7–36 V: dioda zabezpieczająca 1N5822 (D4), TVS SMAJ36CA (D6), przetwornica XL1509 do 5 V,
  potem 1N5822 (D3) na szynę 5 V. USB-C 5 V dochodzi do niej przez MBR230LSFT1G (D1). MP1605 daje 3,3 V dla
  mikrokontrolera (2 A).
- Strona magistrali: izolowane 5 V z B0505LS-1W („Relay-5V”, VCC nadajnika CAN) i 3,3 V z ME6217 („Relay-3V3”,
  SP3485, VIO TJA1051). „LDO 800 mA” z wiki to właśnie ten stabilizator po stronie magistrali, a nie zasilanie
  mikrokontrolera.
- Czerwona dioda PWR (LED1) jest na 3,3 V mikrokontrolera, bez GPIO. Nie ma brzęczyka ani diody użytkownika.

### 5.5. RTC (PCF85063AT)

- I2C pod adresem 0x51, SCL GPIO38 / SDA GPIO39 (w przykładzie `I2C_Driver.h`, `PCF85063_ADDRESS 0x51`), INT na
  GPIO40. Te trzy linie nie idą nigdzie indziej (nie ma ich na złączu), więc ta magistrala I2C jest wewnętrzna.
- Podtrzymanie: do J7 pasuje ogniwo ładowalne. 3,3 V zasila VDD przez diodę Schottky'ego D7 (B5819WS), a ogniwo
  jest podłączone do VDD bez ograniczenia prądu ładowania. Ogniwo jednorazowe byłoby więc ładowane z 3,3 V.
  Wolno użyć tylko ogniwa ładowalnego.
- Firmware (funkcja płytki `rtc`, odstępstwo A-110 w [docs/odstepstwa.md](docs/odstepstwa.md)): przy starcie
  czas systemowy jest ustawiany z PCF85063 (UTC) jeszcze przed SNTP, o ile czas w układzie jest poprawny (flaga
  OS skasowana, rok w zakresie). RTC jest zapisywany po każdej udanej synchronizacji SNTP i po `SetDateTime`.
  INT (GPIO40) nie jest używany. Sterownik: `src/bsp/pcf85063/`, przeliczanie rejestrów:
  `platform/lib/core/core_rtc_time`.
- Kwarc Y2: 32,768 kHz, 2,0×1,2 mm, na schemacie C38/C41 22 pF z OSCI/OSCO do GND. Schemat nie podaje pojemności
  obciążenia (CL). Wartość 12,5 pF pochodzi z przykładu Waveshare `WS_PCF85063.cpp`, który przy inicjalizacji
  zapisuje Control_1 = CAP_SEL (01h). W opisie płytki `rtc_load` = `Pf12_5`.
- Przy starcie sterownik czyta Control_1 (00h) i zapisuje 01h, gdy ustawiony jest EXT_TEST, STOP albo tryb
  12-godzinny, albo gdy CAP_SEL = 0. Czasu zastanego z EXT_TEST, STOP albo trybem 12-godzinnym firmware nie
  przywraca. Blok czasu nadpisuje wtedy wartością 2000-01-01 00:00:00, której openClu nigdy nie uznaje za
  poprawny czas, więc kolejny start też go nie przywróci.
- Control_2 i Offset: przy starcie firmware zapisuje 07h (CLKOUT trzymany w stanie niskim, bez przerwań alarmu
  i timera) i 00h (bez korekty), jeśli wartości są inne. openClu nie używa wyjścia zegara. Zapis czasu
  zatrzymuje licznik (STOP), zapisuje blok i zwalnia licznik, więc preskaler startuje razem z zapisem (nota
  katalogowa, 8.2.2).

### 5.6. RS485

- SP3485EN, izolowany: TXD GPIO17, RXD GPIO18, DE i /RE połączone i sterowane z GPIO21 przez izolator (RS485_EN,
  R22 4,7 kΩ podciąga DE//RE do 3,3 V po stronie magistrali). To, co Waveshare nazywa „automatycznym kierunkiem
  ze sprzętowym sterowaniem przepływem”, jest linią RTS UART-u w trybie RS485 half-duplex na GPIO21. Nie jest to
  układ automatycznego kierunku jak na Touch-LCD-4.3 (rozdz. 2), więc UART płytki potrzebuje pinu DE.
- Polaryzacja: 4,7 kΩ z A do 3,3 V magistrali (R27), 4,7 kΩ z B do SGND (R24). Terminator 120 Ω (R25) zworką
  H2, domyślnie wyłączony.
- Ochrona: bezpieczniki PTC BSMD1206-050 (F1/F2), TVS SMF6.5CA (D10), SMF12CA do uziemienia (D12/D13), SM712
  (D11), odgromnik gazowy B32-150-LF (D9).
- Dwukolorowa dioda LED2 po stronie mikrokontrolera (wspólna anoda do 3,3 V przez R20 0 Ω; 470 Ω R21/R26):
  zielona na TXD1 (GPIO17), niebieska na RXD1 (GPIO18). Sterowana sprzętowo, bez własnego GPIO.
- Poprawka sprzętowa DE: rezystor ok. 10 kΩ z GPIO21 / RS485_EN do GND po stronie mikrokontrolera utrzymuje
  nadajnik wyłączony, dopóki GPIO21 nie jest sterowany (włączenie zasilania, EN/RESET). Firmware nie sprawdza,
  czy rezystor jest założony.
- Firmware: magistrala `"uart":"board"` wtyczki `rs485` na UART1 z DE na GPIO21 (rola pinu `Rs485De`,
  `board::kRs485De`, `src/plugins/rs485/rs485_plugin.cpp`, funkcja `pins_of()`).

### 5.7. CAN (nieużywany)

TJA1051T/3/1J, izolowany, TXD GPIO15 / RXD GPIO16 (TWAI, w przykładzie `WS_CAN.cpp`), terminator 120 Ω (R19)
zworką H1, ochrona ESD SM24CANB (D8), dwukolorowa dioda LED3 na TXD2/RXD2. Firmware nie ma funkcji CAN, bo CLU
też jej nie ma. GPIO15/16 są zarezerwowane z rolą `UsbCan` i nigdy nie są oferowane wtyczkom.

### 5.8. USB, wgrywanie i konsola

- USB-C prowadzi tylko do natywnego USB (USB-Serial-JTAG, GPIO19/20). Wgrywanie esptoolem działa tą drogą
  (tryb wgrywania przez reset USB-JTAG albo BOOT + RESET). Na Macu port to `/dev/cu.usbmodem*`, a nie
  `/dev/cu.wch*`.
- Dziennik firmware jest na UART0 (`ARDUINO_USB_CDC_ON_BOOT=0`, `platformio.ini`). Na tej płytce UART0 jest
  tylko na P1-5 (TXD) / P1-7 (RXD), więc do odczytu potrzebny jest adapter USB-UART 3,3 V. Dziennik na stronie
  WWW, telnet 23 i `/api/logs` działają tak jak na każdej płytce.
- Przyciski: BOOT (GPIO0) i RESET (CHIP_PU, 10 kΩ + 1 µF).

### 5.9. Znane pułapki

- GPIO21 (DE) jest nieustalony od resetu do chwili zainstalowania sterownika RS485. Przez podciąganie R22 po
  stronie magistrali nadajnik może w tym czasie sterować linią. Nie sprawdzono na płytce; zapobiega temu
  rezystor ściągający opisany w 5.6.
- GPIO3 na P1-9 to pin rozruchowy: dla wtyczek tylko wejście (jak na DevKitC).
- GPIO11–14 nie mają użytecznego ADC przy włączonym Wi-Fi.
- Nie ma mostka USB-UART: dziennik szeregowy ze startu jest tylko na P1-5/7.
- Magistrala I2C płytki (GPIO38/39) jest wewnętrzna. Ekspander I2C trzeba podłączyć do własnej magistrali na
  pinach złącza.
- Fabryczny firmware przykładowy zapisuje GPIO47 (`GPIO_PIN_CH1`), którego ta płytka nie podłącza.

## 6. Kincony KC868-A2v3

Opis płytki: `src/bsp/boards/kc868_a2v3/board_spec.h` (identyfikator `kc868-a2v3`), środowiska
`kc868-a2v3-n16r8` i `-ota`. Płytka jest sprawdzona na sprzęcie. To cel pełny (Lua, PSRAM). Dane celu:
[docs/targets.md](docs/targets.md).

Źródła:

- [P] strona produktu `https://www.kincony.com/esp32-s3-2-channel-relay-module.html` (lista parametrów).
- [F] forum Kincony „KC868-A2v3 ESP32-S3 IO pins define”,
  `https://www.kincony.com/forum/showthread.php?tid=7958`, oraz przykłady Arduino Kincony z tego samego działu
  forum (`forumdisplay.php?fid=77`: tid 7960 przekaźniki, 7961 wejścia, 7962 RS485, 7963 wolne GPIO, 7964 karta
  SD, 7965 DS3231, 7966 W5500, 7968 SSD1306).
- [E] konfiguracja ESPHome od Kincony (forum, tid 7959) i strona urządzeń ESPHome
  `https://devices.esphome.io/devices/KinCony-KC868-A2v3`.
- [L] projekt płytki Kincony `KC868-A2v3.1.zip` (Altium `KC868-A2v3.1.PcbDoc` + `.DWG`), forum tid 9193: lista
  elementów i tabela połączeń padów odczytane z pliku (nazwy sieci, każdy pin modułu). Schemat w PDF nie został
  opublikowany, [L] go zastępuje (wersja v3.1).
- [W] artykuł WIZnet o A2v3 (streszczenie sprzedawcy; użyty tylko tam, gdzie to zaznaczono).

Fakt jest „potwierdzony”, gdy zgadzają się [L] i jedno z [P]/[F]/[E].

### 6.1. Układy

| Układ | Oznaczenie [L] | Funkcja | Stan |
|---|---|---|---|
| ESP32-S3-WROOM-1 N16R8 (16 MB flash, 8 MB PSRAM octal) | U5 | mikrokontroler | typ modułu z [P] i [W]; na płytce GPIO35–37 są niepodłączone, jak wymaga PSRAM octal modułu R8 |
| W5500 | U1 | Ethernet MAC+PHY na SPI, kwarc 25 MHz Y1, RJ45 z transformatorem HR911105A (U3) | potwierdzony |
| DS3231MZ+ | U6 | RTC, I2C 0x68, ogniwo podtrzymujące BT1 (CR1220); piny INT/SQW i 32 kHz niepodłączone | potwierdzony |
| AT24C64 (nazwa w [L]) / „24C02” ([F]) | U7 | EEPROM, I2C 0x50 (A0–A2 do GND), nieużywany przez firmware | adres potwierdzony, pojemność niepewna (bez znaczenia) |
| Nadajnik RS485 („ADM483” w [L]) | U8 | RS485, zasilanie 5 V, RO przez bufor 3,3 V 74LVC1G125 (U9) | typ układu i sposób przełączania kierunku: nie sprawdzono na płytce |
| SN74AHCT1G04 ×2 | U2, U4 | odwracające konwertery poziomów: GPIO40 → sterowanie K1, GPIO39 → sterowanie K2 | potwierdzony |
| SS8550 PNP ×2 | Q3, Q5 | sterowanie cewkami przekaźników (5 V), diody D5/D6 na cewkach | potwierdzony |
| Przekaźniki (SPDT, 10 A 250 V AC [P]) ×2 | K1, K2 | wyjścia na P11 / P12 (NC, COM, NO) | potwierdzony |
| Transoptory ×2 | U14, U15 | wejścia bezpotencjałowe DI1/DI2 | potwierdzony |
| XL1509-5 | U10 | przetwornica 12/24 V → 5 V (VCC) | potwierdzony |
| XL1509 (regulowany, R31/R32) | U11 | przetwornica 12/24 V → ok. 4 V (VCC4V) dla gniazda modułu GSM | potwierdzony |
| TLV62565 | U33 | przetwornica 5 V → 3,3 V (mikrokontroler, I2C, W5500 przez L1 „3VNET”, microSD) | potwierdzony |
| Gniazdo microSD (SPI) | TF1 | wykrywanie karty na GPIO21 | potwierdzony |
| OLED SSD1306 128×64 (I2C 0x3C) | złącze P9 | wyświetlacz na magistrali I2C płytki [P][F][E]; ekran serwisowy | potwierdzony |
| Gniazda GSM: SIM800L (2×6) / SIM7600 (7 pinów), złącze P4 | P2, P5, P4 | opcjonalny modem, UART GPIO9/10, zasilanie VCC4V, linia resetu RST_GSM niepodłączona do mikrokontrolera | potwierdzony |
| Przyciski | S1, S2 | S1 = EN (reset), S2 = GPIO0 (tryb wgrywania przy włączeniu; po starcie budzi ekran OLED na 5 min) [P] | potwierdzony |
| USB-C | P1 | natywny USB D−/D+ (GPIO19/20) przez R16/R15; rezystory CC R43/R42 | potwierdzony |

Na płytce nie ma mostka USB-UART, odbiornika RF433, brzęczyka ani diody użytkownika na GPIO (D2 to dioda
zasilania 3,3 V, D5/D6 to diody cewek przekaźników, diody łącza W5500 są w gnieździe RJ45). Nie ma też
ekspandera PCF8574 (inaczej niż na KC868-A8): przekaźniki i wejścia są podłączone wprost do GPIO.

### 6.2. Mapa GPIO

Wszystkie GPIO modułu (sieci padów z [L]; pin modułu WROOM-1 → GPIO według noty katalogowej Espressif). „[F]”
oznacza to samo przypisanie na stronie pinów Kincony, „[E]” w konfiguracji ESPHome.

| GPIO | Pin modułu | Sieć [L] | Zastosowanie | Także w |
|---|---|---|---|---|
| 0 | 27 | IO0 | przycisk S2 (tryb wgrywania przy włączeniu; po starcie budzenie OLED), podciąganie R37 | [P] |
| 1 | 39 | RST_NET | W5500 RESET (podciąganie R5) | [F][E] |
| 2 | 38 | INT_NET | W5500 INT (podciąganie R4) | [F][E] |
| 3 | 15 | NetR38_1 | pin rozruchowy, podciąganie R38, bez złącza | – |
| 4 | 4 | FIO1 | wolny, złącze P7-1 | [F][E] |
| 5 | 5 | FIO2 | wolny, złącze P7-2 | [F][E] |
| 6 | 6 | FIO3 | wolny, złącze P7-3 | [F][E] |
| 7 | 7 | 485TX | RS485 TXD (DI nadajnika) | [F][E] |
| 8 | 12 | DAT_TEP2 | 1-Wire „TMP2”, szeregowy R14 do zacisku P6-6, podciąganie R12 do 3,3 V | [F] |
| 9 | 17 | GSM_TX | TXD modułu GSM → RXD ESP (P2-5, P4-4, P5-3) | [F][E] (ESP RX 9) |
| 10 | 18 | GSM_RX | TXD ESP → RXD modułu GSM (P2-4, P4-3, P5-2) | [F][E] (ESP TX 10) |
| 11 | 19 | SD_CS | microSD CS | [F] |
| 12 | 20 | SD_MOSI | microSD MOSI | [F] |
| 13 | 21 | SD_SCK | microSD SCK | [F] |
| 14 | 22 | SD_MISO | microSD MISO | [F] |
| 15 | 8 | 485RX | RS485 RXD (z bufora 74LVC1G125) | [F][E] |
| 16 | 9 | IN_D1 | wejście DI1 (kolektor transoptora U14, podciąganie R36 do 3,3 V: zwarty styk = stan niski) | [F][E] (odwrócone) |
| 17 | 10 | IN_D2 | wejście DI2 (U15, podciąganie R39) | [F][E] (odwrócone) |
| 18 | 11 | DAT_TEP1 | 1-Wire „TMP1”, szeregowy R13 do zacisku P6-7, podciąganie R11 | [F] |
| 19, 20 | 13, 14 | DPP_N, DPP_P | natywny USB D−/D+ (USB-C) | – |
| 21 | 23 | SD_CD | wykrywanie karty microSD | [F] |
| 26–32 | – | – | flash modułu | – |
| 33, 34 | – | – | niewyprowadzone na piny WROOM-1 | – |
| 35–37 | 28–30 | (brak) | niepodłączone (PSRAM octal modułu R8) | – |
| 38 | 31 | FIO4 | wolny, złącze P7-4 | [F][E] |
| 39 | 32 | OTT2 | przekaźnik K2 (przez inwerter U4 i tranzystor PNP Q5; ściąganie R1) | [F][E] |
| 40 | 33 | OTT1 | przekaźnik K1 (przez inwerter U2 i tranzystor PNP Q3; ściąganie R10) | [F][E] |
| 41 | 34 | SPI1_CS | W5500 CS (podciąganie R2) | [F][E] |
| 42 | 35 | SPI1_SCK | W5500 SCLK | [F][E] |
| 43 | 37 | SPI1_MOSI | W5500 MOSI (to pin UART0 TXD układu) | [F][E] |
| 44 | 36 | SPI1_MISO | W5500 MISO (pin UART0 RXD) | [F][E] |
| 45 | 26 | NetR41_2 | pin rozruchowy, ściąganie R41 (VDD_SPI 3,3 V), bez złącza | – |
| 46 | 16 | NetR40_2 | pin rozruchowy, ściąganie R40, bez złącza | – |
| 47 | 24 | IIC_SCL | SCL magistrali I2C płytki (podciąganie R34) | [F][E] |
| 48 | 25 | IIC_SDA | SDA magistrali I2C płytki (podciąganie R33) | [F][E] |

**Sterowanie przekaźnikami.** Stan wysoki na GPIO → stan niski na wyjściu inwertera → tranzystor PNP przewodzi →
cewka zasilona. Rezystory ściągające R10/R1 trzymają oba przekaźniki wyłączone od resetu do chwili, gdy firmware
zacznie sterować pinami. Przekaźniki są więc aktywne stanem wysokim na GPIO. Przykład Arduino Kincony (tid 7960)
zapisuje LOW dla „włączony” z komentarzem „assuming active LOW relays”, czemu przeczą [L] i [E] (`switch` bez
`inverted`).

**Moduł fabryczny.** Płytka ma jeden wbudowany, zablokowany moduł `INTERNAL_IO_MODULE_DIN_8`. Jego wyjścia
`dout0`/`dout1` sterują K1 (GPIO40) i K2 (GPIO39), a wejścia `din0`/`din1` czytają DI1 (GPIO16) i DI2 (GPIO17).
Te cztery powiązania odpowiadają połączeniom na płytce i nie da się ich zmienić ani usunąć. Kanały ESP32 mają
`dout` oraz odwrócone `din` (zwarty styk = 1). Pozostałych dwanaście portów modułu zostaje niepowiązanych
i czyta 0. Nowe źródło wymaga modułu, który użytkownik doda za nim. Stałego huba 1-Wire nie ma. Wszystkie
pozostałe moduły i piny konfiguruje się na stronie WWW. Płytka ma 12 kanałów pinów ESP32, po jednym na wolny pin.

### 6.3. Złącza

- P6, 9-pinowy zacisk rozłączny (3,81 mm): 1 DI1, 2 DI2, 3 RS485 A, 4 RS485 B, 5 3,3 V, 6 1-Wire TMP2 (GPIO8),
  7 1-Wire TMP1 (GPIO18), 8 GND, 9 wejście 12–24 V DC.
- P7, złącze 2×3: 1 GPIO4 (FIO1), 2 GPIO5 (FIO2), 3 GPIO6 (FIO3), 4 GPIO38 (FIO4), 5 3,3 V, 6 GND. Według [P] to
  „4 wolne GPIO obok modułu ESP32-S3”, według [F] nie mają na płytce rezystorów podciągających.
- P8, 4-pinowe XH: SDA, SCL, GND, 3,3 V magistrali I2C płytki. To port „i2c extender” z [P] (zewnętrzne ekspandery
  na magistrali płytki).
- P9, 4 piny: GND, 3,3 V, SCL, SDA dla OLED SSD1306.
- P11 (K1) i P12 (K2): NC, COM, NO.
- P4, złącze 5-pinowe: VCC4V, RST_GSM, GPIO10 (TXD ESP), GPIO9 (RXD ESP), GND; P2 (gniazdo SIM800L), P5
  (gniazdo SIM7600).
- RJ45 (U3, 100 Mbit/s), USB-C (P1), microSD (TF1), koszyk CR1220 (BT1).

### 6.4. Zasilanie

- 12/24 V DC na P6-9 [P][W] (D4, szeregowo RT1, dalej V12): XL1509-5 → 5 V (VCC: przekaźniki, nadajnik RS485,
  inwertery), TLV62565 → 3,3 V. Wejścia transoptorowe są zasilane z V12 (styk bezpotencjałowy do GND).
- USB-C: w [L] pady VBUS złącza P1 nie mają sieci, więc port USB nie zasilałby płytki. [W] podaje natomiast, że
  USB-C służy do zasilania i wgrywania. Nie sprawdzono na płytce. Na forum (tid 8316) użytkownicy wgrywają
  firmware z podłączonym 12 V.

### 6.5. RTC (DS3231)

- I2C 0x68 na magistrali płytki, GPIO48 (SDA) / GPIO47 (SCL) [F][L]. INT/SQW niepodłączony (nie ma roli
  `RtcInt`).
- Podtrzymanie: ogniwo jednorazowe CR1220 na VBAT (BT1). DS3231 go nie ładuje, inaczej niż PCF85063 z rozdz. 5.
- Firmware: funkcja `rtc` z `RtcChip::Ds3231`, sterownik `src/bsp/ds3231/`, przeliczanie rejestrów
  `ds3231_time.h` w bibliotece `platform/lib/core/core_rtc_ds3231`. Obowiązuje odstępstwo A-110 i zachowanie
  takie jak dla PCF85063: działający układ bez poprawnego czasu daje tylko ostrzeżenie. Zapis trafia na początek
  sekundy układu, więc układ chodzi do 1 s za czasem systemowym (przy odczycie firmware przyjmuje środek
  odczytanej sekundy).

### 6.6. RS485

- TXD GPIO7 → DI nadajnika; RO → 74LVC1G125 (3,3 V) → GPIO15. DE i /RE układu U8 są połączone i podciągnięte
  do 5 V przez R26. Żaden GPIO do nich nie dochodzi [L]. [F] i przykład Kincony (tid 7962) używają tylko RX/TX,
  bez DE.
- Polaryzacja: R19 z A do 5 V, R23 z B do GND; R21 między A i B (terminator, wartości nie da się odczytać
  z [L]); TVS1–3 na A/B.
- Zwykły ADM483 z DE i /RE w stanie wysokim nadawałby cały czas i nigdy nie odbierał, a odczyty Modbus RTU na tej
  płytce działają (forum, tid 9355). Najpewniej wlutowany jest więc nadajnik z automatycznym kierunkiem
  w obudowie zgodnej z ADM483. Dla firmware to w obu przypadkach UART płytki bez DE, jak na Touch-LCD-4.3:
  magistrala `"uart":"board"` z `board::kRs485De` = 0xFF.

### 6.7. Ethernet (W5500 na SPI)

- SCLK GPIO42, MOSI GPIO43, MISO GPIO44, CS GPIO41, INT GPIO2, RST GPIO1 [F][E][L]. Przykłady Kincony nie
  ustawiają zegara SPI (wartości domyślne biblioteki Arduino Ethernet / ESPHome). Firmware używa 20 MHz
  (wartość domyślna Arduino `ETH`).
- Firmware: funkcja `eth_spi`, sterownik `platform/src/net/link/eth_w5500.cpp` na SPI2 z wywołaniem Arduino
  `ETH.begin(ETH_PHY_W5500, 1, CS, INT, RST, SPI2_HOST, SCLK, MISO, MOSI, 20)` (każdy pin z linii `Eth` opisu
  płytki). Zdarzenia, ponowienia i odpytywanie są wspólne ze sterownikiem RMII
  (`platform/src/net/link/eth_common.cpp`). W5500 nie ma rejestrów PHY według klauzuli 22: czytany jest tylko
  jego PHYCFGR (przy zmianach łącza i dla `ipconfig phyinfo`, jedna linia). SDK ma sterownik W5500
  (`CONFIG_ETH_USE_SPI_ETHERNET=y`, `CONFIG_ETH_SPI_ETHERNET_W5500=y`).
- Łącze: tylko Ethernet, jak na KC868-A8. Funkcja `wifi` jest wyłączona, radio modułu nieużywane, punktu
  dostępowego konfiguracji nie ma (`ap_mode` = `service`).

### 6.8. USB, wgrywanie i konsola

- USB-C prowadzi tylko do natywnego USB (USB-Serial-JTAG, GPIO19/20). Wgrywanie esptoolem działa tą drogą
  (tryb wgrywania przez reset USB-JTAG albo S2 + S1). Na Macu port to `/dev/cu.usbmodem*`, a nie
  `/dev/cu.wch*`.
- GPIO43/44 (UART0) są zajęte przez SPI układu W5500, więc płytka nie ma konsoli na UART0. Dziennik firmware
  idzie na natywny port USB-C. Odpowiada za to funkcja płytki `usb_console`, włączona tylko tutaj. Wolno ją
  włączyć jedynie na ESP32-S3 bez Wi-Fi, bo otwarty terminal USB-Serial-JTAG wstrzymuje nadawanie Wi-Fi.
- Sterownik USB-Serial-JTAG z ESP-IDF instaluje zadanie konsoli (`platform/src/core/log_usb.cpp`; bufor nadawczy
  1024 B i odbiorczy 128 B w pamięci wewnętrznej; Arduino HWCDC zostaje wyłączone, `ARDUINO_USB_CDC_ON_BOOT=0`).
- Zapis nigdy nie blokuje. Bez podłączonego komputera linia jest pomijana i liczona w `diag.log_uart_dropped`.
  Przy pełnym buforze nadawczym (komputer podłączony, terminal zamknięty) zadanie konsoli ponawia zapis po 10 ms.
- Port pozostaje interfejsem wgrywania i JTAG. Dziennik na stronie WWW, telnet 23 i `/api/logs` działają tak jak
  na każdej płytce.
- Bootloader z ROM nadal pisze przy resecie na GPIO43 (MOSI W5500), gdy CS jest w stanie wysokim. Powinno to
  być nieszkodliwe; nie sprawdzono na płytce.

### 6.9. Ekran serwisowy OLED i peryferia nieużywane przez firmware

**OLED SSD1306** (0x3C, złącze P9) obsługuje funkcja płytki `oled_service`. To ekran serwisowy tylko do odczytu,
pięć linii czcionką 10 px:

1. adres (`LAN <ip>` albo „brak sieci”),
2. „openClu <wersja>” i po prawej liczba minut do wygaszenia,
3. stan Grentona („Grenton: projektu”, „fabryczna”, „wyłączona” albo „Grenton nie działa”),
4. „Brak usterek” albo „Usterki: <n>”,
5. pierwsza usterka (brak sieci, problemy Grentona takie jak na stronie Przegląd, RTC, magistrala I2C, kontrola
   obrazu, tryb bezpieczny, mało pamięci).

Pętla aplikacji odświeża ekran raz na sekundę i wysyła ramkę tylko wtedy, gdy zmieniła się któraś linia. Po 5
minutach od startu firmware wyłącza wyświetlacz i jego pompę ładunkową i do restartu więcej się do niego nie
odzywa (ochrona przed wypaleniem). Wyjątkiem jest naciśnięcie przycisku S2 (GPIO0, naciśnięty = stan niski,
próbkowany co 50 ms, naciśnięcie liczy się po dwóch próbkach): włącza ekran z bieżącymi danymi na kolejne 5
minut. Naciśnięcie przy włączonym ekranie liczy 5 minut od nowa. S2 przytrzymany przy włączeniu zasilania nadal
uruchamia tryb wgrywania z ROM.

Przy starcie firmware wykonuje sekwencję z noty katalogowej i wysyła pustą ramkę. Wyświetlacz, który nie
odpowiada, jest pomijany na cały czas pracy i zgłaszany (`/api/status`, `hw.devices[]`, pozycja `ssd1306`;
`/health/ready`, kontrola `oled`). Firmware zakłada zwykłe ułożenie modułu (kolumna 0 z lewej, strona 0 na górze);
ułożenia nie sprawdzono na płytce. To nie jest funkcja `display` ekranu RGB: nie ma tu LVGL ani zadania `ui`.

Peryferia nieużywane:

- microSD (GPIO11–14, wykrywanie karty GPIO21): firmware nie ma sterownika SD. Piny są zarezerwowane (`SdSpi`)
  i nie są oferowane wtyczkom.
- Gniazdo GSM/4G (GPIO9/10): CLU nie ma modemu komórkowego, więc jest poza zakresem projektu. Piny są
  wyprowadzone na złącze P4, dlatego są oferowane wtyczkom. Wlutowany modem ich używa.
- EEPROM AT24C64/24C02 (0x50): nieużywany, adres zarezerwowany.

### 6.10. Znane pułapki

- Nie ma konsoli szeregowej (GPIO43/44 = W5500). Problemy ze startem przed uruchomieniem sieci widać tylko przez
  USB-JTAG (`esptool`, zrzut pamięci) albo wcale.
- GPIO3, 45 i 46 to piny rozruchowe z rezystorami na płytce i bez złącza: nie są oferowane.
- GPIO38 nie ma ADC. Jedyne wolne piny złącza z wejściem analogowym to GPIO4–6 (ADC1). GPIO9/10 są wolne tylko
  bez modemu.
- Adres 0x3C wyświetlacza OLED to także adres PCF8574A przy A2 A1 A0 = 1 0 0. Taki ekspander na magistrali
  płytki będzie z nim kolidował.
- Piny przekaźników to piny JTAG (MTCK GPIO39, MTDO GPIO40). Nie są używane jako JTAG, bo USB-JTAG jest na
  GPIO19/20.

## 7. Waveshare ESP32-S3-POE-ETH-8DI-8DO

> **OSTRZEŻENIE – ZAGROŻENIE ŻYCIA.** Do zacisków tej płytki (DO1–DO8, DOCOM, DGND', DI1–DI8, zasilanie) nigdy nie
> podłączaj napięcia sieci 230 V AC ani żadnego innego napięcia przemiennego. Wyjścia DO to klucze tranzystorowe
> prądu stałego do 40 V DC. Urządzenia zasilane z 230 V (oświetlenie, gniazda, grzałki, silniki) załączaj wyłącznie
> przez zewnętrzny przekaźnik albo stycznik, którego cewkę zasila napięcie stałe 5–40 V z wyjścia DO. Obwody 230 V
> podłącza tylko osoba z uprawnieniami elektrycznymi, przy wyłączonym zasilaniu.

Opis płytki: `src/bsp/boards/waveshare_s3_poe_8di8do/board_spec.h` (identyfikator `waveshare-s3-poe-8di8do`),
środowiska `waveshare-s3-poe-8di8do-n16r8` (`-ota`). Płytka działa z wersją 2.0.3 bez usterek; wyjść pod
obciążeniem nie sprawdzano. Waveshare nie publikuje
schematu; fakty, ich źródła, rozbieżności, hipotezy i decyzje są w
[docs/boards/waveshare_s3_poe_8di8do.md](docs/boards/waveshare_s3_poe_8di8do.md). Dane celu:
[docs/targets.md](docs/targets.md).

### 7.1. Układy i to, czym steruje firmware

| Układ | Funkcja | Firmware |
|---|---|---|
| ESP32-S3-WROOM-1U-N16R8 (16 MB flash, 8 MB PSRAM octal), antena zewnętrzna SMA | mikrokontroler | obraz pełny |
| WIZnet W5500 (SPI, 20 MHz), RJ45 z PoE IEEE 802.3af | Ethernet | jedyne łącze (`eth`); Wi-Fi wyłączone |
| TCA9554PWR, I2C 0x20 | ekspander wyjść DO1–DO8 (linie P0–P7) | urządzenie płytki `dout`, kanały `do1`…`do8`, moduł wbudowany |
| izolowane przetwornice 2 × K-CUT B0505LS-1W (5 V → 5 V, 1 W) | zasilanie strony wejść i strony wyjść; prąd obciążenia DO pochodzi z zasilania na DOCOM | – |
| transoptory ELQ3H7 i ULN2803A | wyjścia DO1–DO8: klucze do masy, 5–40 V DC, do 500 mA na kanał | tylko przez TCA9554 |
| transoptory ELQ3H7 zasilane z izolowanego 5 V płytki | wejścia DI1–DI8 (GPIO4–11): styk bezpotencjałowy między DIx a masą wejść, aktywne niskim na GPIO (obwód prześledzony przez operatora, 2026-12-01) | kanały wtyczki `esp32`, moduł wbudowany; w obrazie `-tfbus` wejścia DIN1–DIN8 modelu IO_MODULE_DIN_8 (próbkowanie co 10 ms) |
| PCF85063 (I2C 0x51, INT GPIO40), ogniwo CR1220 | zegar RTC | funkcja `rtc`, obciążenie kwarcu 12,5 pF |
| izolowany nadajnik RS485 SP3485 (TX 17, RX 18, DE 21); ochrona: odgromnik gazowy, 2 bezpieczniki polimerowe, diody (prawdopodobnie TVS), 2 × 4,7 kΩ (prawdopodobnie polaryzacja A/B) | RS485 | magistrala `"uart":"board"` (tylko obraz eksperymentalny); w obrazie `-tfbus` magistrala TF-Bus (UART1) |
| izolowany nadajnik CAN TJA1051 (TX 2, RX 3) | CAN | nieużywany |
| dioda WS2812 (GPIO38), brzęczyk (GPIO46), gniazdo microSD SDMMC 1-bit (GPIO45/47/48) | – | nieużywane |
| USB-C (natywny USB-Serial-JTAG, GPIO19/20) | wgrywanie | dziennik idzie na UART0 (złącze TX0/RX0) |

### 7.2. Wyjścia DO1–DO8 (TCA9554)

- Poziom aktywny niski: bit 0 w rejestrze wyjść załącza wyjście. Potwierdza to obwód prześledzony przez operatora
  (2026-12-01): linia P0 ma podciąganie 10 kΩ i ściąga diodę transoptora ELQ3H7, który steruje wejściem ULN2803A.
  Po włączeniu zasilania linie są wejściami, a podciąganie trzyma wszystkie wyjścia wyłączone.
- Zworki płytki: „NC / 120R” (RS485, CAN), „3V3 / VCC / 5V”, „USB-OUT / NC”; elementy płytki są w specyfikacji,
  rozdział „Elementy płytki”.
- Przy starcie firmware wpisuje stan wyłączony: najpierw rejestr wyjść (0x01), potem rejestr konfiguracji (0x03 =
  0x00, wszystkie linie jako wyjścia). Robi to każdy obraz.
- TCA9554 nie ma linii resetu. Po restarcie programowym, z watchdoga albo po aktualizacji OTA wyjścia trzymają
  ostatni stan, aż firmware wpisze stan wyłączony przy starcie płytki (`bsp::init()`).
- Po krótkim zaniku zasilania układ wraca z liniami jako wejścia (wyjścia wyłączone). Wtyczka ekspandera zapisuje
  oba rejestry przy każdej zmianie wyjść i co sekundę sprawdza rejestr konfiguracji; gdy jest inny, zapisuje wyjścia
  ponownie i raz zapisuje ostrzeżenie w dzienniku.
- Strona WWW nazywa wyjścia „Wyjście DO1”…„Wyjście DO8” (`board.fixed_outputs` = `transistor`), a układ „TCA9554”;
  karta modułu wbudowanego pokazuje ostrzeżenie, że wyjścia to klucze prądu stałego do 40 V DC i nie wolno
  podłączać 230 V AC.

### 7.3. Mapa GPIO

| GPIO | Zastosowanie | Rola w opisie płytki |
|---|---|---|
| 0 | przycisk BOOT, złącze (0), zacisk IO0 | `Button` (pin rozruchowy) |
| 1 | wolny: złącze (1), zacisk IO1 | wolny pin (we, wy, analog, 1-Wire) |
| 2, 3 | CAN TX/RX (izolowany) | `UsbCan` (3 to pin rozruchowy) |
| 4–11 | wejścia DI1–DI8 | wolne piny, tylko wejście „aktywne niskim” |
| 12–16, 39 | W5500 INT, MOSI, MISO, SCLK, CS, RST | `Eth` |
| 17, 18, 21 | RS485 TXD, RXD, DE | `Rs485Tx`, `Rs485Rx`, `Rs485De` |
| 19, 20 | USB D−/D+ | `UsbJtag` |
| 35–37 | PSRAM octal | `Psram` |
| 38 | dioda WS2812, złącze (38) | `UsbCan` (najbliższa rola nieużywanej linii) |
| 40 | PCF85063 INT | `RtcInt` |
| 41, 42 | I2C płytki SCL/SDA, złącze i zaciski SDA/SCL | `I2cScl`, `I2cSda` |
| 43, 44 | UART0 TXD/RXD (konsola), złącze TX0/RX0 | `Uart0Tx`, `Uart0Rx` |
| 45 | pin rozruchowy, microSD D0 | `Strap` |
| 46 | pin rozruchowy, brzęczyk | `Strap` |
| 47, 48 | microSD CMD/CLK | `SdSpi` (linie MOSI i SCK) |

GPIO22–25 nie istnieją w układzie, GPIO26–32 zajmuje flash, GPIO33/34 nie są wyprowadzone z modułu.

### 7.4. Zasilanie, wgrywanie i konsola

- Zasilanie z zacisku 7–36 V DC, z USB-C 5 V albo z PoE. Zworka „NC / USB-OUT” w pozycji USB-OUT podaje 5 V na
  gniazdo USB-C; wtedy nie podłączaj komputera.
- Wgrywanie przez USB-C (na macOS `/dev/cu.usbmodem*`). Dziennik firmware idzie na UART0 (złącze TX0/RX0, potrzebny
  zewnętrzny konwerter 3,3 V); dziennik na stronie WWW, telnet 23 i `/api/logs` działają jak na każdej płytce.

### 7.5. Znane pułapki

- Nie podłączaj do płytki 230 V AC (ostrzeżenie na początku rozdziału).
- Poziom aktywny wyjść DO jest niezmierzony (7.2); do pomiaru moduł wbudowany nie powinien sterować obciążeniem.
- Egzemplarz z innym modułem niż N16R8 jest możliwy (sklep dopuszcza zmianę); płytka bez PSRAM zgłasza
  `psram_missing`.
