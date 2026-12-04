# Waveshare ESP32-S3-POE-ETH-8DI-8DO

Specyfikacja płytki. Wdrożona w 1.35.0: katalog `src/bsp/boards/waveshare_s3_poe_8di8do/`, środowiska
`waveshare-s3-poe-8di8do-n16r8` i `waveshare-s3-poe-8di8do-n16r8-ota`;
decyzje są w rozdziale „Decyzje”. Pierwsze uruchomienie: 2026-12-01 (1.35.0). Fakty pochodzą ze źródeł wymienionych
niżej. Waveshare nie publikuje schematu tej płytki (stan 2026-11-28); obwody wejść i wyjść prześledził operator na
płytce ([op]). Przy każdym fakcie stoją jego źródła; fakt z jednego źródła ma tylko to jedno. Wnioski, których
żadne źródło nie podaje wprost, są w rozdziale „Hipotezy”.

> **OSTRZEŻENIE – ZAGROŻENIE ŻYCIA.** Do zacisków tej płytki (DO1–DO8, DOCOM, DGND', DI1–DI8, zasilanie) nigdy nie
> podłączaj napięcia sieci 230 V AC ani żadnego innego napięcia przemiennego. Wyjścia DO to klucze tranzystorowe
> prądu stałego do 40 V DC. Urządzenia zasilane z 230 V (oświetlenie, gniazda, grzałki, silniki) załączaj wyłącznie
> przez zewnętrzny przekaźnik albo stycznik, którego cewkę zasila napięcie stałe 5–40 V z wyjścia DO. Obwody 230 V
> podłącza tylko osoba z uprawnieniami elektrycznymi, przy wyłączonym zasilaniu.

## Źródła

| Skrót | Źródło |
|---|---|
| [wiki] | https://www.waveshare.com/wiki/ESP32-S3-POE-ETH-8DI-8DO (tabele GPIO, FAQ, schemat blokowy `ESP32-S3-ETH-8DI-8RO-logic-v2.jpg`) |
| [docs] | https://docs.waveshare.com/ESP32-S3-POE-ETH-8DI-8DO oraz podstrony `/FAQ`, `/Arduino`, `/Instructions-For-Use`, `/Resources-And-Documents` |
| [sklep] | https://www.waveshare.com/esp32-s3-poe-eth-8di-8do.htm (SKU 32108, tabela parametrów) |
| [foto] | zdjęcie płytki z wiki `ESP32-S3-POE-ETH-8DI-8DO-Add-1.png` (opisy zacisków, złącza szpilkowego i zworek, oznaczenia układów) |
| [demo] | https://files.waveshare.com/wiki/ESP32-S3-POE-ETH-8DI-8DO/ESP32-S3-POE-ETH-8DI-8DO-Demo.zip, przykłady Arduino; ścieżki niżej względem `Arduino/examples/MAIN_WIFI_STA/` (trzy przykłady mają te same piny i ten sam kod sprzętu; `WS_Dout.cpp` w `MAIN_MQTT_ALL` ma tylko dodatkowe linie dziennika MQTT) |
| [fw] | obraz fabryczny z tego samego archiwum, `Firmware/ESP32-S3-POE-ETH-8DI-8DO.bin` (nagłówek i tablica partycji) |
| [esphome] | https://devices.esphome.io/devices/waveshare-esp32-s3-eth-8di-8do/ (konfiguracja społeczności dla wersji z PoE) |
| [wroom] | Espressif, ESP32-S3-WROOM-1/1U Datasheet v1.2 (tabela wariantów, rozdz. 3 – piny rozruchowe, VDD_SPI) |
| [tca] | TI, TCA9554 datasheet SCPS233E (tabela 2 – adresy, tabela 3 – wartości po resecie, rozdz. 8.3.1) |
| [8ro] | https://www.waveshare.com/wiki/ESP32-S3-ETH-8DI-8RO (płytka siostrzana z przekaźnikami: nazwy układów RTC i ekspandera) |
| [op] | płytka operatora: obwody prześledzone na płytce i zdjęcia elementów (2026-12-01) |

Ani ESP-IDF, ani repozytorium GitHub z przykładami dla tej płytki nie ma; archiwum [demo] zawiera tylko szkice
Arduino i obraz fabryczny.

## Sprzęt

### Moduł i pamięć

- ESP32-S3-WROOM-1U-N16R8: 16 MB flash (Quad SPI), 8 MB PSRAM (Octal SPI). Źródła: [sklep] (z dopiskiem, że moduł
  można zamówić inny), napis „N16R8” na module w [foto], [esphome] (`flash_size: 16MB`, `psram: mode: octal`),
  [docs] `/Arduino` (zrzut ustawień „16MB”, „OPI PSRAM”), [fw] (bajt rozmiaru flash w nagłówku = 16 MB, tablica
  partycji kończy się na 0x1000000), [wroom] tab. 1 (N16R8 = 16 MB Quad + 8 MB Octal).
- Octal PSRAM zajmuje GPIO35, 36 i 37 ([wroom], przypis b do tab. 3); flash zajmuje GPIO26–32.
- Antena zewnętrzna: wariant 1U ma złącze U.FL, płytka wyprowadza je kablem na gniazdo SMA; w zestawie antena 2,4 GHz
  ([sklep], [foto]).

### Zasilanie

- Zacisk „DC 7–36V”, USB-C 5 V (1 A) albo PoE IEEE 802.3af ([wiki], [sklep]). Moc dostępna z PoE nie jest podana.
  Na [foto] widać dwa mostki MB10F i transformator EP13 przetwornicy PoE.
- Zworka „NC / USB-OUT” (w wiki „USB-OTG”): w pozycji USB-OUT płytka podaje 5 V na gniazdo USB-C. W tej pozycji nie
  wolno podłączać komputera ([wiki] rozdz. 8, schemat blokowy).
- Wejścia, wyjścia, RS485 i CAN mają izolowane zasilanie z płytki ([wiki], [sklep]).

### Wejścia cyfrowe DI1–DI8

- GPIO4–11, kolejno DI1–DI8 ([wiki], [demo] `WS_DIN.h:7-14`, [esphome]).
- Transoptory dwukierunkowe, wejścia aktywne (NPN albo PNP, wspólny zacisk DICOM) i pasywne, napięcie 5–36 V
  ([wiki], [sklep]). Zaciski: DI1–DI8, DGND, DICOM ([foto]). Na [foto] widać dwa czterokanałowe transoptory Everlight.
- Obwód wejścia ([op]): DI1 idzie na katodę diody transoptora ELQ3H7, anoda jest zasilana z izolowanego 5 V płytki
  przez 470 Ω (przy zacisku jeszcze 5,1 kΩ i kondensator). Tranzystor transoptora ściąga GPIO (10 kΩ do 3V3) do
  masy. Wejście jest więc zasilane z płytki: styk bezpotencjałowy między DIx a masą wejść załącza wejście.
- Poziom: wejście aktywne daje stan niski na GPIO ([op]). [demo] włącza wewnętrzne podciąganie (`WS_DIN.cpp:131-138`,
  `INPUT_PULLUP`), [esphome] ma `INPUT_PULLUP` i `inverted: true`.

### Wyjścia cyfrowe DO1–DO8

- Sterowane przez ekspander I2C TCA9554PWR pod adresem 0x20 ([docs] `/FAQ`, [sklep], [demo] `WS_TCA9554PWR.h:9`,
  [esphome] `address: 0x20`). Adres 0x20 oznacza A2..A0 = 000 ([tca] tab. 2).
- Mapa bitów: P0 = DO1, P1 = DO2, … P7 = DO8 ([demo] `WS_Dout.h:10-17` z `WS_TCA9554PWR.cpp:65`, gdzie EXIO1 to
  bit 0; [esphome] DO1 = pin 0 … DO8 = pin 7).
- Tor: TCA9554 → transoptory (dwa czterokanałowe Everlight na [foto]) → ULN2803A (tranzystory Darlingtona, oznaczenie
  czytelne na [foto]) → zacisk. Wyjście zwiera obciążenie do masy, do 500 mA na kanał, diody gaszące w układzie
  ([wiki]). Napięcie obciążenia 5–40 V ([sklep]). Zaciski: DO1–DO8, DGND', DOCOM ([foto]).
- Tylko prąd stały do 40 V DC; 230 V AC wyłącznie przez zewnętrzny przekaźnik (ostrzeżenie na początku pliku).
- Obwód wyjścia ([op]): linia P0 ma podciąganie 10 kΩ do Vcc, diodę sygnalizacyjną (470 Ω od Vcc) i diodę
  transoptora ELQ3H7 (anoda przez 470 Ω do Vcc, katoda do P0). Tranzystor transoptora (kolektor do izolowanego
  zasilania) steruje wejściem 1 ULN2803A; wyjście 18 to DO1, jego dioda gasząca idzie do DOCOM. DOCOM to więc
  wspólny punkt diod gaszących (łączy się go z plusem zasilania obciążenia), a DGND' to masa obciążenia ([op]).
- Poziom aktywny: bit 0 w rejestrze wyjść = wyjście załączone, potwierdzony obwodem ([op]): P0 w stanie niskim
  świeci diodą transoptora i załącza DO1. Po włączeniu zasilania linie TCA9554 są wejściami, a podciąganie trzyma
  wszystkie wyjścia wyłączone; zanik zasilania TCA9554 też je wyłącza. [esphome] ma `inverted: true` na każdym
  wyjściu.
  [demo] przy starcie wpisuje do rejestru wyjść 0xFF (`WS_Dout.cpp:68`, kolejność rejestrów w
  `WS_TCA9554PWR.cpp:102-105`), a w trybie „wejście steruje wyjściem” przepisuje stan DI bez negacji
  (`WS_DIN.cpp:112-120`): wejście aktywne (0) daje bit 0, więc załącza wyjście. Tekst [wiki] mówi odwrotnie, a nazwy
  w samym [demo] też: `Dout_Open` ustawia bit 1 (`WS_Dout.cpp:5-13`), polecenie `ALL_ON` wpisuje 0xFF
  (`WS_Dout.cpp:181-185`, przycisk `/AllOn` strony WWW, `WS_WIFI.cpp:1691`), a `Dout_Flag` startuje z samymi 1
  (`WS_Dout.cpp:81`). Rozbieżność 1 niżej.
- Stan po resecie: TCA9554 startuje z wszystkimi liniami jako wejścia z podciąganiem 100 kΩ, rejestr wyjść 0xFF,
  bez zakłóceń przy włączaniu ([tca] tab. 3, rozdz. 8.3.1). Przy poziomie aktywnym niskim wyjścia są wyłączone od
  włączenia zasilania do pierwszego zapisu firmware. Firmware musi najpierw wpisać rejestr wyjść (0x01), a dopiero
  potem rejestr konfiguracji (0x03 = 0x00), inaczej linie na chwilę przyjmą stan z rejestru wyjść.
- TCA9554 nie ma linii resetu ([tca]). Po restarcie programowym, z watchdoga albo po OTA wyjścia trzymają stan, aż
  firmware wpisze stan wyłączony przy starcie (`bsp::init()`, `board_model::output_off_writes()`, w każdej klasie
  obrazu). Po krótkim zaniku zasilania układ wraca z liniami jako wejścia; wtyczka ekspandera zapisuje oba rejestry
  przy każdej zmianie wyjść i co sekundę sprawdza rejestr konfiguracji (`cfg::kPcfConfigCheckMs`).

### Magistrala I2C płytki

- SDA GPIO42, SCL GPIO41 ([wiki], [demo] `I2C_Driver.h:4-5`, [esphome]). Wyprowadzona na złącze szpilkowe (SCL, SDA)
  i na zaciski SDA/SCL ([foto]).
- Układy: TCA9554PWR 0x20 (wyjścia DO) i zegar PCF85063 0x51 (przerwanie GPIO40, podaje je tylko [wiki]; [demo]
  i [esphome] go nie używają). Adres i rejestry PCF85063:
  [demo] `WS_PCF85063.h:6`; [esphome] `platform: pcf85063`; [8ro] podaje układ PCF85063ATL na płytce siostrzanej.
- Częstotliwość: [demo] używa domyślnych 100 kHz, [esphome] 100 kHz; TCA9554 działa do 400 kHz ([tca] rozdz. 6.6).
- Zegar: [demo] ustawia CAP_SEL = 12,5 pF (`WS_PCF85063.cpp:20`). Gniazdo CR1220 na ogniwo ładowalne 3–3,3 V
  ([sklep]).

### Ethernet

- WIZnet W5500 na SPI, 10/100 Mb/s, gniazdo RJ45 z PoE ([wiki], napis na układzie w [foto]).
- INT GPIO12, MOSI GPIO13, MISO GPIO14, SCLK GPIO15, CS GPIO16, RST GPIO39 ([wiki], [docs], [demo]
  `WS_ETH.h:13-23`, [esphome]). Wszystkie źródła są zgodne.
- [demo] nie podaje zegara SPI (domyślny Arduino `ETH.begin`, `WS_ETH.cpp:68-69`).

### RS485 i CAN

- RS485 izolowany: TX GPIO17, RX GPIO18, kierunek GPIO21 jako RTS UART ([wiki], [docs] `/FAQ`, [demo]
  `WS_GPIO.h:7-9`, `WS_RS485.cpp:41-46` z `UART_MODE_RS485_HALF_DUPLEX`, [esphome] `flow_control_pin: GPIO21`). Te same
  piny co na płytce RS485-CAN. Zaciski A+, B-, masa; terminator 120 Ω na zworce „NC / 120R” ([foto], [docs] `/FAQ`).
  Nadajnik SP3485 ([op]).
- CAN izolowany (TWAI): TX GPIO2, RX GPIO3 ([wiki], [demo] `WS_GPIO.h:11-12`, `WS_CAN.cpp:11`). Zaciski CAN_H, CAN_L,
  masa; terminator na zworce „NC / 120R” ([foto]). Nadajnik TJA1051 ([op]).

### Pozostałe elementy

- Dioda RGB WS2812 na GPIO38 ([wiki], [sklep], [demo] `WS_GPIO.h:13` z `neopixelWrite`, [esphome]).
- Brzęczyk na GPIO46, sterowany PWM ([wiki], [demo] `WS_GPIO.h:16`).
- Przyciski BOOT (GPIO0) i RESET ([wiki], [foto]).
- Gniazdo microSD w trybie SDMMC 1-bit: D0 GPIO45, CMD GPIO47, CLK GPIO48; D1–D3 niepodłączone ([wiki], [demo]
  `WS_SD.h:7-9`).
- USB-C: natywny port USB ESP32-S3 (USB-Serial-JTAG, GPIO19/20). Schemat blokowy [wiki] łączy USB-C wprost
  z ESP32-S3, a zrzut ustawień [docs] `/Arduino` ma „USB Mode: Hardware CDC and JTAG”; żadne źródło nie wymienia
  mostka USB-UART. D+ i D− są też na złączu szpilkowym (DP, DN).
- Diody: PWR, RX/TX dla CAN i RS485 ([foto]).

### Elementy płytki

Odczytane ze zdjęć operatora ([op], 2026-12-01). „Typ niepotwierdzony” oznacza, że oznaczenie nie wystarcza do
ustalenia układu.

| Element | Oznaczenie, liczba | Rola |
|---|---|---|
| nadajnik RS485 | SP3485 | RS485 |
| nadajnik CAN | TJA1051 | CAN |
| odgromnik gazowy 3-elektrodowy | „DIANSU”, kod napięcia nieczytelny | ochrona RS485 |
| kondensator | 1 | ochrona RS485 |
| bezpieczniki polimerowe | 2 | ochrona RS485 |
| diody | 2 × „XE”, 1 × „WA” (logo gwiazdki); prawdopodobnie TVS, typ niepotwierdzony | ochrona RS485 |
| rezystory 4,7 kΩ | 2; prawdopodobnie polaryzacja A/B, niepotwierdzone | RS485 |
| ULN2803A | partia 5C54b | wyjścia DO1–DO8 |
| transoptory ELQ3H7 | 3 × SOP16 | wejścia DI i wyjścia DO |
| izolowane przetwornice K-CUT B0505LS-1W | 2 (5 V → 5 V, 1 W): strona wejść i strona wyjść | zasilanie izolowane; prąd obciążenia DO pochodzi z zewnętrznego zasilania na DOCOM |
| gniazdo baterii podtrzymania | 1 | zegar PCF85063 |
| zworki | „NC / 120R” (RS485, CAN), „3V3 / VCC / 5V”, „USB-OUT / NC” | terminatory, napięcie zacisku VCC, 5 V na USB-C |

### Złącza

- Złącze szpilkowe 2×13 ([foto]). Rząd górny: 5V, 5V, G, G, 3V3, G, SCL, SDA, 3V3, G, 45, 47, 48. Rząd dolny: VBUS,
  G, DP, DN, 3V3, G, TX0, RX0, 3V3, G, 0, 1, 38.
- Zacisk wielofunkcyjny: IO1, IO0, RXD, TXD, SDA, SCL, GND, VCC ([foto]). Zworka „5V / VCC / 3V3” wybiera napięcie
  VCC ([foto]; [sklep] pisze o wyborze poziomu logicznego).
- Zaciski górne: zasilanie (−, +), DI1–DI8 + DGND + DICOM, DO1–DO8 + DGND' + DOCOM ([foto]).

## Tabela pinów

| GPIO | Rola | Kierunek | Podciąganie | Uwagi |
|---|---|---|---|---|
| 0 | przycisk BOOT; złącze (0), zacisk IO0 | we | wewn. w górę (strap) | pin rozruchowy (tryb startu) |
| 1 | wolny; złącze (1), zacisk IO1 | we/wy | brak na płytce (hipoteza) | ADC1_CH0; jedyny pin bez funkcji płytki |
| 2 | CAN TX (izolowany) | wy | – | nieużywany przez firmware |
| 3 | CAN RX (izolowany) | we | – | pin rozruchowy (źródło JTAG), domyślnie pływający [wroom] |
| 4–11 | DI1–DI8 | we | wewn. w górę ([demo]); zewn. nieznane | aktywne niskim; GPIO11 ma tylko ADC2 |
| 12 | W5500 INT | we | – | |
| 13 | W5500 MOSI | wy | – | |
| 14 | W5500 MISO | we | – | |
| 15 | W5500 SCLK | wy | – | |
| 16 | W5500 CS | wy | – | |
| 17 | RS485 TX | wy | – | |
| 18 | RS485 RX | we | – | |
| 19 | USB D− | – | – | USB-C i złącze (DN) |
| 20 | USB D+ | – | – | USB-C i złącze (DP) |
| 21 | RS485 DE (RTS UART) | wy | nieznane | |
| 26–32 | pamięć flash | – | – | poza tabelą specyfikacji |
| 35–37 | Octal PSRAM | – | – | niedostępne [wroom] |
| 38 | dioda WS2812; złącze (38) | wy | – | |
| 39 | W5500 RST | wy | – | |
| 40 | PCF85063 INT | we | nieznane | |
| 41 | I2C SCL płytki; złącze, zacisk SCL | – | na płytce (hipoteza) | |
| 42 | I2C SDA płytki; złącze, zacisk SDA | – | na płytce (hipoteza) | |
| 43 | UART0 TXD; złącze (TX0), zacisk TXD (hipoteza) | wy | – | konsola, bez mostka USB-UART |
| 44 | UART0 RXD; złącze (RX0), zacisk RXD (hipoteza) | we | – | konsola |
| 45 | microSD D0; złącze (45) | we/wy | wewn. w dół (strap); zewn. nieznane | pin rozruchowy (napięcie VDD_SPI) |
| 46 | brzęczyk | wy | wewn. w dół (strap) | pin rozruchowy (tryb startu, komunikaty ROM) |
| 47 | microSD CMD; złącze (47) | we/wy | nieznane | |
| 48 | microSD CLK; złącze (48) | wy | – | |

GPIO22–25 nie istnieją w układzie, a GPIO33/34 nie są wyprowadzone z modułu.

## Odwzorowanie na model openClu

### Klasy obrazu

- `full`: emulacja CLU z Lua; płytka ma PSRAM, więc to klasa podstawowa, jak na KC868-A2v3 i RS485-CAN.
- `lite` nie istnieje: linię LITE usunięto w 1.36.0.

### `kFeatures` klasy full

Według kolejności z `board_types.h`: `display`, `touch`, `smartpanel`, `assets`, `deep_sleep`, `backlight_channel`
wyłączone; `wifi` wyłączone, `ethernet`, `mqtt_tls` włączone; `onewire` (tylko GPIO1),
`rs485`, `modbus`, `i2c_expander` (wbudowany TCA9554 działa we wtyczce PCF857x, budowanej tylko z tą funkcją),
`adc_value` włączone; `lua`, `psram`, `rtc`, `eth_spi` włączone; `clu`, `mqtt` włączone;
`usb_console` wyłączone (konsola na UART0 jak na RS485-CAN); `oled_service` wyłączone; `ws_push`, `notify` włączone.

### Sieć i konsola

- `kNetifs`: `{ NetKind::EthSpiW5500, …, 20 }` (20 MHz jak na KC868-A2v3) i `{ NetKind::WifiNative }` jako fakt
  sprzętowy bez użycia: funkcja `wifi` jest wyłączona, a jej sterowniki nie są budowane (op. 2026-12-01), dokładnie
  jak na KC868-A2v3. `net_uplink` = `eth`, `ap_mode` = `service` (te same wartości co na KC868-A2v3).
- Konsola: UART0 na GPIO43/44 (złącze TX0/RX0), jak na RS485-CAN. W5500 nie zajmuje pinów UART0, więc problem
  KC868-A2v3 (MOSI na GPIO43) tu nie występuje.
- Wgrywanie: natywny USB-C; na macOS port `/dev/cu.usbmodem*`.

### Moduł wbudowany (CLAUDE.md §7, `docs/fixed-board-io.md`)

Jeden `IO_MODULE_DIN_8` o nazwie `INTERNAL_IO_MODULE_DIN_8`, zestaw zablokowany, z wejściami fabrycznymi, otwarty
(`ModuleSet{…, true, true, true}` jak na KC868-A2v3). Wszystkie 16 portów jest połączonych, więc pustych portów nie
ma:

| Port | Źródło | Uwagi |
|---|---|---|
| `din0`–`din7` | `esp32/gpio4` … `esp32/gpio11` | piny z `kCapDin` i `kCapActiveLow`: kanał fabrycznie odwrócony, wejście aktywne = 1 |
| `dout0`–`dout7` | `dout/do1` … `dout/do8` | urządzenie płytki `BoardDevice{ "dout", "Wyjścia DO1–DO8 (TCA9554 0x20)", Tca9554, 0x20, false, true, 0xFF, "do", 8 }` |

Identyfikator `dout` i przedrostek `do` (wzór KC868-A8, który używa `rel`/`k`) przyjęto jak na KC868-A8. Strona WWW
nazywa
wyjścia „Wyjście DO1” (pole `fixed_outputs` = `OutputKind::Transistor` specyfikacji, op. 2026-11-29). Hubu 1-Wire
wbudowanego nie ma, bo płytka nie ma zacisku 1-Wire.

### Pozostałe pola specyfikacji

- `kI2cReserved`: 0x20 (TCA9554, wyjścia DO), 0x51 (PCF85063). `RtcChip::Pcf85063`, `RtcLoad::Pf12_5`.
- `kDefaultBuses`: `rs485` na UART płytki (`kDefaultBusBoardUart`, DE GPIO21), wyłączona; `ow1` na GPIO1, wyłączona.
  Własnej magistrali I2C nie ma (brak wolnych pinów); ekspandery użytkownika idą na magistralę płytki, która jest na
  zaciskach SDA/SCL.
- `esp32_channels`: 9 (GPIO1 i DI1–DI8), to samo `ESP32_MODEL_CHANNEL_CAP` w `board.ini`.
- `kVariant_n16r8`: 16 MB, 8 MB `PsramType::Octal`, OTA, sloty 5 MB, partycje jak na RS485-CAN.
- Limity i stosy: wartości DevKitC/RS485-CAN do czasu pierwszego uruchomienia; W5500 dodaje własne zadanie odbioru
  (jak na KC868-A2v3).

### Co pokrywają istniejące sterowniki

| Element | Kod | Stan |
|---|---|---|
| W5500 | `platform/src/net/link/eth_w5500.cpp` (funkcja `eth_spi`) | jest; Wi-Fi wyłączone jak na KC868-A2v3 |
| PCF85063 | `src/bsp/pcf85063/` | jest (RS485-CAN, odstępstwo A-110) |
| RS485 z DE na RTS | magistrala `"uart":"board"`, `Role::Rs485De` | jest (te same piny co RS485-CAN) |
| DI na GPIO | wtyczka ESP32, `kCapActiveLow` | jest |
| TCA9554 | `DeviceKind::Tca9554`, `lib/core/board_spec/src/board_expander.h`, wtyczka `src/plugins/pcf857x/` | od 1.35.0 |
| WS2812, brzęczyk, microSD SDMMC | – | brak; firmware ich nie potrzebuje |

### Nowy kod

1. TCA9554 jako urządzenie płytki: nowy `DeviceKind::Tca9554` w `lib/core/board_spec`, wyłączenie wyjść przy
   starcie (`output_off_frame` zakłada jeden zapis bajtu portu jak w PCF8574; TCA9554 potrzebuje zapisu rejestru
   wyjść, potem konfiguracji), zapis wyjść przez rejestr 0x01 we wtyczce `src/plugins/pcf857x/`, testy natywne.
   Ekspandery użytkownika tego typu nie są częścią zadania.
2. Role pinów: w `platform/lib/core/board_base/src/board_base.h` nie ma ról dla gniazda microSD w trybie SDMMC
   (`SdSpi` opisuje tylko SPI), diody WS2812 i brzęczyka. Nowe role to zmiana we wspólnej bazie espPlatform;
   alternatywa to `Role::Strap` dla GPIO45/46 i istniejąca rola z opisem dla GPIO38/47/48, jeśli taka pasuje.
3. Specyfikacja płytki, `board.ini`, przypadek w `test_board_spec`, sekcja w `docs/targets.md` (generowane tabele
   pinów), `HARDWARE.md`, wiersz w `docs/fixed-board-io.md`.
4. Bez zmian w espPlatform: tylko Ethernet (op. 2026-12-01); Wi-Fi z Ethernetem później.

## Rozbieżności między źródłami

1. Poziom aktywny DO (rozstrzygnięta: obwód prześledzony przez operatora, [op] 2026-12-01, daje poziom niski): [wiki]
   (opis kodu, rozdz. „Implementation Logic”) pisze, że ALL_ON ustawia stan wysoki („on
   state”). Ten tekst wspomina tablicę `Relay_Flag`, której w [demo] tej płytki nie ma (jest `Dout_Flag`,
   `WS_Dout.cpp:81`), więc jest przeniesiony z płytki przekaźnikowej. [esphome] (`inverted: true`) i zachowanie [demo]
   (start z 0xFF, DI przepisane bez negacji) wskazują poziom aktywny niski; nazwy w [demo] (`Dout_Open` = bit 1,
   `ALL_ON` = 0xFF) wskazują wysoki.
2. Typ wyjść: [sklep] w tabeli „open-drain”, [wiki] i [sklep] w opisie „Darlington”. [foto] pokazuje ULN2803A, czyli
   wyjście Darlingtona z otwartym kolektorem; oba opisy oznaczają wyjście zwierające do masy.
3. Moduł: [wiki] i [docs] nie podają modułu ani pamięci; [sklep] podaje N16R8 „domyślnie, do zmiany na inny”.
   Egzemplarz z innym modułem jest możliwy.
4. Schemat blokowy [wiki] nazywa ekspander „TCA99554PWR”; [docs] `/FAQ`, [sklep] i [demo] piszą TCA9554PWR.
5. [demo] `WS_ETH.h:28-32` definiuje drugi port W5500 na GPIO32/33/18; jest wyłączony (`USE_TWO_ETH_PORTS 0`),
   a GPIO32/33 to piny flash albo niewyprowadzone. Bez znaczenia dla płytki.
6. `ReadMe.txt` w [demo] podaje minimalną wersję rdzenia Arduino 3.0.0 (część chińska) i 3.2.0 (część angielska);
   [fw] zbudowano na 3.0.2 z definicją innej płytki (`waveshare_esp32_s3_touch_lcd_28`). Bez znaczenia dla sprzętu.

## Hipotezy

- Hipoteza: ULN2803A nie da 500 mA na wszystkich kanałach naraz; łączny prąd ogranicza moc strat obudowy.
- Hipoteza: sygnały zacisku wielofunkcyjnego (IO0, IO1, RXD, TXD, SDA, SCL) przechodzą przez konwerter poziomów
  zasilany z VCC (zworka 5V/3V3); zacisk RXD/TXD to UART0 (GPIO44/43). [foto] pokazuje małe tranzystory przy
  złączu, ale bez schematu nie da się tego potwierdzić. 1-Wire na GPIO1 przez taki konwerter wymaga sprawdzenia.
- Hipoteza: GPIO45 (linia D0 microSD) nie ma podciągania do 3,3 V albo moduł ma ustawione VDD_SPI w eFuse; inaczej
  start z flash 3,3 V by się nie udał ([wroom] tab. 7). Płytka startuje z firmware fabrycznym, więc stan jest
  poprawny, ale z włożoną kartą trzeba to sprawdzić.
- Hipoteza: gniazdo CR1220 ładuje ogniwo bez ograniczenia prądu, jak na RS485-CAN; [sklep] dopuszcza tylko ogniwo
  ładowalne.
- Hipoteza: USB-C i piny DP/DN złącza są połączone równolegle z GPIO19/20.
- Hipoteza: zworka „NC / USB-OUT” stoi fabrycznie na NC (tak na [foto]).

## Decyzje

Decyzje operatora (op. 2026-11-29, sieć op. 2026-12-01):

1. Sieć (op. 2026-12-01, zastępuje decyzję z 2026-11-29 o dwóch łączach): tylko Ethernet W5500, funkcja `wifi`
   wyłączona, sterowniki Wi-Fi nie są budowane, jak na KC868-A2v3; bez zmian w espPlatform.
2. Nazwa wyjść wbudowanych pochodzi z pliku płytki: każda płytka podaje rodzaj swoich stałych wyjść
   (`BoardDef::fixed_outputs`, `/api/status` → `board.fixed_outputs`). Płytki KC868 zostają przy „Przekaźnik K1”, ta
   płytka pokazuje „Wyjście DO1”.
3. Bezpieczeństwo („zagrożenie życia”): każdy dokument użytkownika tej płytki mówi wprost, że do płytki nie wolno
   podłączać 230 V AC ani żadnego napięcia przemiennego; wyjścia DO to klucze tranzystorowe prądu stałego do 40 V DC,
   obciążenia sieciowe tylko przez zewnętrzne przekaźniki albo styczniki, podłączane przez osobę z uprawnieniami przy
   wyłączonym zasilaniu. Karta modułu wbudowanego na stronie WWW pokazuje to ostrzeżenie (`board.fixed_outputs` =
   `transistor`).
4. Konsola (op. 2026-12-01): dziennik zostaje na UART0 na pinach złącza (TX0/RX0, GPIO43/44), funkcja
   `usb_console` wyłączona. Do konsoli wraca się przy włączaniu Wi-Fi.

Pozostałe decyzje:

- Moduł wbudowany zablokowany jak na KC868-A2v3 (nazwa `INTERNAL_IO_MODULE_DIN_8`), zestaw otwarty.
- Kanały wyjść `dout/do1`…`dout/do8` (wzór KC868-A8).
- WS2812, brzęczyk, CAN i microSD nieużywane; piny z istniejącymi rolami: GPIO0 `Button`, GPIO2/3 i GPIO38 `UsbCan`,
  GPIO40 `RtcInt`, GPIO45/46 `Strap`, GPIO47/48 `SdSpi` (linie MOSI i SCK); bez nowych ról w espPlatform.
- Bez wbudowanego huba 1-Wire (precedens op. 2026-11-09); GPIO1 to jedyny wolny pin.
- Poziom aktywny DO: niski, potwierdzony obwodem płytki ([op], 2026-12-01).
