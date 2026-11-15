# openClu – instrukcja użytkownika

Wersja dokumentu: openClu 1.9.0 – pierwsze wydanie publiczne (2026-11-15).

Niezależny projekt hobbystyczny, niezwiązany z producentem systemu Grenton.

## Spis treści

1. [Czym jest openClu](#1-czym-jest-openclu)
2. [Założenia i zasada działania](#2-założenia-i-zasada-działania)
3. [Co jest zaimplementowane, a co nie](#3-co-jest-zaimplementowane-a-co-nie)
4. [Obsługiwany sprzęt](#4-obsługiwany-sprzęt)
5. [Instalacja i uruchomienie](#5-instalacja-i-uruchomienie)
6. [Strona WWW](#6-strona-www)
7. [API w skrócie](#7-api-w-skrócie)
8. [Najczęstsze pytania i rozwiązywanie problemów](#8-najczęstsze-pytania-i-rozwiązywanie-problemów)
9. [Zgłaszanie błędów](#9-zgłaszanie-błędów)
10. [Licencja i podziękowania](#10-licencja-i-podziękowania)

---

## 1. Czym jest openClu

openClu to firmware dla płytek z układem ESP32-S3 (oraz w wersji okrojonej LITE dla klasycznego ESP32), który
udaje centralkę CLU systemu automatyki budynkowej zgodnego z Grenton – model `CLU_ZWAVE_2`. Dla programu
Object Manager (OM) i dla innych CLU w instalacji openClu wygląda jak zwykłe CLU: OM je wyszukuje, nadaje adres
i klucz projektu, wgrywa skrypty Lua, odczytuje cechy i pobiera diagnostykę.

Do openClu „podłączone” są symulowane moduły TF-Bus. Dla OM wyglądają one jak moduły z katalogu OM, a ich wejścia
i wyjścia wiąże się w panelu WWW ze światem zewnętrznym: z pinami ESP32, przetwornikiem ADC, ekspanderami I2C
PCF857x, czujnikami 1-Wire, kanałami RS485/Modbus RTU i tematami MQTT. Płytka z ekranem dotykowym może też udawać
panel dotykowy SmartPanel.

Dla kogo:

- dla właścicieli instalacji zgodnej z Grenton, którzy chcą dołożyć tanie wejścia, wyjścia lub czujniki widoczne
  w OM jak zwykłe moduły,
- dla osób, które chcą zintegrować z instalacją urządzenia sterowane przez MQTT, Modbus albo 1-Wire bez pisania
  własnej bramki,
- dla hobbystów, którzy chcą poznać działanie CLU na otwartym sprzęcie.

> **Ostrzeżenie.** openClu to projekt hobbystyczny i niezależny. Nie jest produktem firmy Grenton, nie jest przez
> nią wspierany ani autoryzowany i nie ma z nią żadnego związku. Nazwa „Grenton” pojawia się w tej instrukcji
> wyłącznie jako odniesienie do zgodności. Używasz openClu na własną odpowiedzialność; nie stosuj go tam, gdzie
> awaria mogłaby zagrozić zdrowiu, życiu lub mieniu.

Licencja: PolyForm Noncommercial 1.0.0 – wolno używać, zmieniać i rozpowszechniać, ale nie w celach komercyjnych.
Autor: Maciej Szulc. Pełny tekst licencji: plik [LICENSE](../LICENSE). Licencja wymaga zachowania linii
„Required Notice” przy każdym rozpowszechnianiu.

Oprogramowanie jest dostarczane „tak jak jest”, bez jakiejkolwiek gwarancji; autor nie odpowiada za szkody wynikłe
z jego użycia.

---

## 2. Założenia i zasada działania

### 2.1 Główne założenie: dokładnie jak CLU

Nadrzędna zasada projektu: openClu ma zachowywać się **dokładnie jak oryginalne CLU**. Każda różnica wobec
oryginału jest opisana w rejestrze odstępstw (rozdz. 3.4) i zatwierdzona. Gdy brakuje danych (np. pomiaru napięcia
zasilania modułu), openClu podaje stałą wartość, którą CLU uzna za poprawną (np. 24,0 V), a nie wartość
„zero”, którą CLU odczytałoby jako awarię.

openClu **nie ma własnej logiki** poza tym, co robi CLU, moduły i projekt z OM. Nie subskrybuje samo z siebie
innych CLU, nie dodaje automatyzacji. Cała logika instalacji powstaje w OM, jak w zwykłym CLU.

Funkcje zarządzania, których CLU nie ma (strona WWW i API, punkt dostępowy konfiguracji, aktualizacje OTA, wtyczki
MQTT i inne), działają obok emulacji i są niewidoczne dla OM i dla skryptów Lua.

### 2.2 Architektura w skrócie

```
            Object Manager / inne CLU (UDP 1234, TFTP, telnet)
                              │
        ┌─────────────────────┴──────────────────────┐
        │  openClu (ESP32-S3)                         │
        │  ┌──────────────┐   ┌────────────────────┐  │
        │  │ emulacja CLU │──▶│ interpreter Lua 5.3│  │
        │  │ (protokół,   │   │ om.lua, user.lua   │  │
        │  │  klucze, FS) │   └─────────┬──────────┘  │
        │  └──────────────┘             │              │
        │              obiekty CLU i moduły TF-Bus     │
        │                    (symulowane)              │
        │                         │                    │
        │      wtyczki źródeł: ESP32, PCF857x, 1-Wire, │
        │      RS485/Modbus, MQTT                      │
        │  sieć (Wi-Fi/Ethernet) · WWW · ekran · OTA   │
        └──────────────────────────────────────────────┘
```

- **Sprzęt.** ESP32-S3 z 16 MB flash i 8 MB PSRAM (PSRAM jest wymagana we wszystkich wariantach poza LITE).
- **Zadania.** Firmware działa na FreeRTOS jako zestaw zadań o stałych priorytetach i rdzeniach: osobne zadanie
  dla sieci (tylko ono obsługuje Wi-Fi/Ethernet), dla interfejsu ekranu (tylko ono rysuje), dla emulacji CLU
  i interpretera Lua, dla serwera WWW, dla wtyczek. Każde zadanie jest pilnowane przez nadzorcę (watchdog); awaria
  jednego podsystemu nie zatrzymuje reszty – jest zgłaszana na pulpicie i w `/health/ready`.
- **Emulacja CLU wobec OM.** Wykrywanie i przyjęcie do projektu przez OM (UDP 1234, szyfrowanie AES-128,
  TFTP port 69 do wgrywania plików), obiekt CLU, Storage, cechy użytkownika, zdarzenia, pętla `SYSTEM.Loop`,
  wywołania między CLU, `clientRegister`/`clientReport`, odświeżanie modułów, konsola serwisowa telnet (port 24).
- **Moduły TF-Bus.** openClu nie ma fizycznej magistrali TF-Bus (w klasie `full`). Moduły są wirtualne: ich lista
  jest ustawiana w panelu WWW (zakładka „Moduły”), a CLU raportuje je OM w pliku `config.txt` jak moduły podłączone
  do magistrali. Najwyżej 48 modułów i 160 czujników 1-Wire – jak w CLU.
- **Obiekty i Lua.** OM generuje `om.lua` (i ewentualnie `user.lua`), które openClu wykonuje we własnym
  interpreterze Lua 5.3 – tak jak CLU. Obiekty wirtualne CLU (Timer, Storage, Scheduler, Calendar, Thermostat,
  PresenceSensor itd.) mają swoje implementacje.
- **Wtyczki (źródła).** Wejścia i wyjścia portów modułów wiąże się z kanałami wtyczek. Wtyczka `esp32` (piny
  sterownika) jest wbudowana i zawsze obecna; pozostałe (`pcf857x`, `onewire`, `rs485`/`modbus`, `mqtt`) dodaje
  użytkownik. Kanał ma identyfikator `<wtyczka>/<kanał>`, np. `esp32/gpio6`.

### 2.3 Klasy firmware

| Klasa | Co robi | Wymagania |
|---|---|---|
| `full` | pełna emulacja CLU z interpreterem Lua, wszystkie wtyczki dostępne na płytce | ESP32-S3 z PSRAM |
| `lite` | emulacja CLU bez interpretera Lua: projekt z OM jest przetwarzany przez statyczny silnik, stały zestaw modułów | klasyczny ESP32 bez PSRAM (Kincony KC868-A8) |
| `tfbus` | openClu jako **moduł** TF-Bus podłączony do prawdziwego CLU (nie CLU); tylko Wi-Fi | ESP32-S3 z nadajnikiem RS485 na płytce |

Nazwa środowiska kompilacji ma postać `<płytka>-n<flash>[r<psram>][-tfbus]`, np. `waveshare-s3-lcd43-n16r8`
albo `waveshare-s3-lcd43-n16r8-tfbus`.

Klasa `lite` nie obsługuje m.in.: interpretera Lua i `user.lua`, obiektów wirtualnych, zapytań `req:` spoza
statycznej gramatyki i ramek TCP powyżej 2 KB (odstępstwa A-100…A-107). Zmienne użytkownika działają w LITE.

Klasa `tfbus` jest eksperymentalna; dostępne typy modułu to
`DIGITAL_INPUT_MINI_FM` (płytka RS485-CAN) i `SMART_PANEL_FM_4` (płytka Touch-LCD-4.3).

### 2.4 Czego openClu nie robi

- Nie emuluje Z-Wave (brak obiektów Z-Wave; metody Z-Wave obiektu CLU zwracają `nil`).
- Nie obsługuje modułów TF-Bus 1.0 ani DALI (`DALI_MASTER`, `DALI_GEAR`, `DALI_GEAR_DT8`).
- Nie aktualizuje firmware CLU ani modułów z OM – ma własne OTA (ramki aktualizacji z OM są ignorowane).
- Nie łączy się z chmurą producenta ani z aplikacją mobilną; statystyki (`StatisticState`, `Load`) są tylko
  zapisywane.
- Nie dodaje własnej logiki ani własnych plików interfejsu dla OM.
- W klasie `full` nie ma fizycznej magistrali TF-Bus – nie podłączysz do openClu prawdziwego modułu TF-Bus.
- 1-Wire działa tylko jako czujniki `ONEW_SENSOR` przypisane do modułu-huba (dane z wtyczki).

---

## 3. Co jest zaimplementowane, a co nie

### 3.1 Współczynnik zgodności

Zgodność liczona jest dla płytek S3 z Lua jako
`(pełne + 0,5 × częściowe) / elementy w zakresie × 100 %` (elementy w zakresie = wszystkie poza elementami „poza
zakresem”). Szczegóły: [docs/zgodnosc.md](zgodnosc.md).

| Obszar | Zgodność | Elementy w zakresie | Pełne / częściowe | Poza zakresem |
|---|---|---|---|---|
| Usługi sieciowe i protokół | 96 % | 45 | 41 / 4 | 12 |
| Konsola telnet CLU (port 24) | 71 % | 39 | 19 / 17 | 9 |
| Obiekt CLU (klasa 0) | 99 % | 47 | 46 / 1 | 6 |
| Środowisko Lua | 98 % | 40 | 38 / 2 | 0 |
| Obiekty wirtualne CLU | 83 % | 21 | 14 / 7 | 1 |
| Moduły TF-Bus | 13 % | 36 | 2 / 5 | 3 |
| Pliki CLU na `a:` i `m:` | 94 % | 17 | 15 / 2 | 3 |
| Zachowania i limity | 98 % | 22 | 21 / 1 | 1 |
| **Razem** | **81 %** | **267** | **196 / 39** | **35** |

Znaczenie statusów: **pełne** – działa jak w oryginale; **częściowe** – działa, ale część zachowania lub limit się
różni; **zaślepka** – przyjmuje wywołania, ale nic nie robi; **brak** – nie ma; **poza zakresem** – wyłączone
świadomą decyzją.

Najkrócej: rdzeń CLU (protokół, obiekt CLU, Lua, pliki, obiekty wirtualne) jest prawie kompletny. Największa luka
to katalog modułów TF-Bus.

### 3.2 Moduły TF-Bus

| Moduł | Status | Uwagi |
|---|---|---|
| `IO_MODULE_DIN_8` (fwApi 02) – DIN×8, DOUT×8, PowerSupplyVoltage | częściowe | główny moduł do wiązania z pinami; wersja fwApi 01 nie jest oferowana |
| `ANALOG_DIN` – AnalogIN×7, AnalogOUT×4 | częściowe | AnalogOUT bez kalibracji przetwornika modułu |
| `DIGITAL_INPUT_MINI_FM` – DIN×2 | częściowe | |
| `SMART_PANEL_FM_4` – panel z ekranem | częściowe | najwyżej jeden na openClu, tylko na płytce z ekranem |
| czujnik 1-Wire `ONEW_SENSOR` na hubie | częściowe | do 20 czujników na hub |
| limit 48 modułów, 160 czujników 1-Wire | pełne | |
| `RELAY_FM`, `RELAY_DIN_2/4`, `DIGITAL_IN_DIN`, `DIGITAL_IN_FM` | brak | planowane jako pierwsze (proste) |
| `ROLLER_SH_DIN`, `ROLLER_SH_DIN_3`, `ROLLER_SH_DIN_4`, `ROLLER_SH_FM` | brak | planowane |
| `DIMMER_MOSFET_DIN/FM`, `LED_RGBW_DIN/FM` | brak | planowane przez kanały wartości (MQTT, później PWM) |
| `TOUCH_PANEL_FM_4/8` (także „PLUS”) | brak | planowane |
| `MULTISENSOR`, `RS232_CONTROLLER_DIN`, `GRENTON_SWITCH_FM` | brak | |
| moduły TF-Bus 1.0, DALI | brak / poza zakresem | nie będą oferowane |
| Z-Wave, moduły wewnętrzne CLU Wi-Fi | poza zakresem | |

### 3.3 Pozostałe obszary w skrócie

- **Usługi sieciowe i protokół (96 %).** Wykrywanie przez OM, nadawanie adresu, klucze (fabryczny, prywatny
  z Secret Key, projektu), wgrywanie plików przez TFTP, monitorowanie cech, wywołania między CLU. Różnice: ramki
  aktualizacji firmware, generowania certyfikatów i pomiarów są ignorowane; datagram powyżej ok. 1472 B nie jest
  obsługiwany.
- **Konsola telnet port 24 (71 %).** Większość poleceń serwisowych (`ipconfig`, `lsmod`, `mem`, `setsn` …) działa;
  część różni się szczegółami (np. `mem` nie testuje pamięci flash, `msg_debug` działa częściowo – wypisuje
  odszyfrowane ramki, bez debugowania MQTT), a `gen_cert` jest zaślepką (odpowiada komunikatem błędu
  i nic nie generuje).
- **Obiekt CLU (99 %).** Prawie wszystkie cechy i metody; `BusVoltage` to stała 24,0 V.
- **Środowisko Lua (98 %).** Lua 5.3, biblioteki jak w CLU; `require` szuka też na `m:`; `SYSTEM.Wait` poza
  korutyną blokuje najwyżej 30 s.
- **Obiekty wirtualne (83 %).** Wszystkie klasy wirtualne CLU są `pełne`; częściowe są klasy tożsamości GATE
  (Modbus), niesprawdzone na prawdziwym GATE.
- **Pliki `a:` i `m:` (94 %).** Wolumin `m:` jest trzymany w pamięci flash (przetrwa restart), a nie na 6 MB dysku
  RAM.

### 3.4 Znane odstępstwa od CLU (prostym językiem)

Pełny rejestr: [docs/odstepstwa.md](odstepstwa.md). Najważniejsze dla użytkownika:

- **Zasilanie i magistrala.** Moduły z obiektem `PowerSupplyVoltage` zawsze podają 24,0 V; `BusVoltage` CLU to też
  24,0 V – nie ma czego mierzyć, a 0 V CLU uznałoby za awarię.
- **`Connected` modułu** jest `true` dla modułu na liście openClu.
- **Restart skryptów zamiast procesora.** `req_reset` przeładowuje skrypty Lua, a nie restartuje procesora;
  `Uptime` nie jest zerowany.
- **Błąd wczytania skryptu** restartuje całą płytkę w tryb awaryjny (jak ścieżka `bad_m.lua` w CLU).
- **Wolumin `m:`** w pamięci flash zamiast w RAM.
- **Porty bez źródła** podają stałe wartości: temperatura panelu 21,0 °C, światło 0 %, AnalogIN 0 V.
- **1-Wire.** Czujniki przypisuje użytkownik w tabeli huba (CLU dopasowuje je sam). Odczyt magistrali openClu co
  60 s, wartość to średnia z 3 poprawnych odczytów, utrata po 3 nieudanych cyklach. openClu akceptuje też DS18S20
  i DS1822 (huby – tylko DS18B20). Najwyżej 20 czujników na hub.
- **Wejścia DIN z MQTT** nie przechodzą przez filtr `Inertion` modułu (wejścia z pinów – tak).
- **Z-Wave** nie jest emulowany.
- **Moduły spoza katalogu** (TF-Bus 1.0, DALI) nie są oferowane. Obiekt klasy, dla której openClu nie ma
  implementacji, zwraca `nil` – projekt OM zawierający taki obiekt nie wczyta się.
- **SmartPanel** zgłasza się jako firmware 7.0.3 / API 7, a jego strona termostatu działa jak firmware 7.0.6;
  czcionki ekranu są własne (DejaVu Sans) i mogą różnić się o 1–2 px; dotknięcie przycisku może dotrzeć do 250 ms
  później niż na module.
- **Wykrywanie z innej podsieci** nie zmienia adresu openClu (CLU nadałoby sobie adres w podsieci OM).
- **Kilka błędów CLU nie jest odtwarzanych** (zawieszenia, zapis śmieci do hasła przy `setsn`, nieskończone pętle) –
  openClu zachowuje się w tych miejscach poprawnie.
- **Usługi własne** (WWW, API, punkt dostępowy, OTA, wtyczki) są dodatkiem niewidocznym dla OM.

### 3.5 Plan prac

Kolejność według wagi:

1. **Moduły TF-Bus** – jedyna duża luka: najpierw proste moduły (`RELAY_FM`, `RELAY_DIN_2/4`, `DIGITAL_IN_DIN`,
   `DIGITAL_IN_FM`), potem rolety (`ROLLER_SH_DIN_3`), oświetlenie (ściemniacze, LED RGBW), panele dotykowe
   `TOUCH_PANEL_FM_4/8`, na końcu `MULTISENSOR`.
2. Konsola port 24 (m.in. `gen_cert`).
3. Klasy GATE (Modbus) – weryfikacja na prawdziwym urządzeniu.
4. Datagramy powyżej ok. 1472 B.
5. Potwierdzenie na prawdziwych modułach i płytkach (lista kontrolna odbioru płytki).

Kolejność prac może się zmieniać; bieżący stan opisuje plik [CHANGELOG.md](../CHANGELOG.md).

---

## 4. Obsługiwany sprzęt

Szczegóły: [HARDWARE.md](../HARDWARE.md) i [docs/targets.md](targets.md).

| Płytka | Środowisko | Klasa | Układ, flash, PSRAM | Ekran | Sieć |
|---|---|---|---|---|---|
| Waveshare ESP32-S3-Touch-LCD-4.3 | `waveshare-s3-lcd43-n16r8` (domyślne), `waveshare-s3-lcd43-n16r8-tfbus` | full, tfbus | ESP32-S3, 16 MB / 8 MB | 4,3″ 800×480 RGB, dotyk GT911 | Wi-Fi |
| ESP32-S3-DevKitC-1 N16R8 | `esp32s3-devkit-n16r8` | full | ESP32-S3, 16 MB / 8 MB | brak | Wi-Fi |
| Waveshare ESP32-S3-RS485-CAN | `waveshare-s3-rs485can-n16r8`, `waveshare-s3-rs485can-n16r8-tfbus` | full, tfbus | ESP32-S3R8, 16 MB / 8 MB | brak | Wi-Fi |
| Kincony KC868-A2v3 | `kc868-a2v3-n16r8` | full | ESP32-S3, 16 MB / 8 MB | OLED 128×64 (ekran serwisowy) | Ethernet W5500 |
| Kincony KC868-A8 V1.4 (LITE) | `kc868a8-n4` | lite | ESP32, 4 MB / brak | brak | Ethernet LAN8720 |

Stan sprawdzenia (2026-11-15): na sprzęcie przetestowane są Kincony KC868-A2v3 i Waveshare ESP32-S3-Touch-LCD-4.3.
Obrazy dla ESP32-S3-DevKitC-1, Waveshare RS485-CAN i KC868-A8 (LITE, `kc868a8-n4`) są tylko budowane i sprawdzane
testami automatycznymi; KC868-A8 w obecnej wersji nie był sprawdzany na sprzęcie.

### 4.1 Co openClu obsługuje na każdej płytce

| Funkcja | Touch-LCD-4.3 | DevKitC | RS485-CAN | KC868-A2v3 | KC868-A8 |
|---|---|---|---|---|---|
| ekran, dotyk, SmartPanel, uśpienie, podświetlenie | tak | – | – | ekran OLED serwisowy | – |
| Wi-Fi | tak | tak | tak | – | – |
| Ethernet | – | – | – | W5500 (SPI) | LAN8720 (RMII) |
| MQTT z TLS | tak | tak | tak | tak | – |
| 1-Wire, ekspander I2C | tak | tak | tak | tak | tak |
| RS485, Modbus, wartość ADC | tak | tak | tak | tak | – |
| interpreter Lua | tak | tak | tak | tak | – (silnik statyczny) |
| zegar RTC na płytce | – | – | PCF85063 | DS3231 | – |

Szczegóły płytek:

- **Waveshare Touch-LCD-4.3.** RS485 na płytce (SP3485, GPIO15/16), 1-Wire na GPIO6 (złącze Sensor), dla wtyczek
  dostępny GPIO6 (plus GPIO11–13 po przełączeniu funkcji microSD na `gpio`). Ekran może pokazywać SmartPanel
  (`SMART_PANEL_FM_4`) albo ekrany serwisowe. Wgrywanie przez złącze USB-C „UART” (mostek CH343P, z auto-resetem).
- **ESP32-S3-DevKitC-1 N16R8.** Bez ekranu; 26 pinów złącza dostępnych dla wtyczek; RS485 przez zewnętrzny
  nadajnik 3,3 V (domyślnie UART1 TX 17 / RX 18 / DE 16, wyłączony); 1-Wire na GPIO4.
- **Waveshare ESP32-S3-RS485-CAN.** Izolowany SP3485 (TX 17 / RX 18 / DE 21), zegar RTC, piny GPIO1–14
  (złącza J4, P1), 1-Wire na GPIO4.
- **Kincony KC868-A2v3.** Ethernet W5500, dwa przekaźniki i dwa wejścia na płytce, RS485 (TX 7 / RX 15), dwie
  magistrale 1-Wire (GPIO18, GPIO8), OLED 128×64 pokazujący ekran serwisowy przez 5 min po starcie i 5 min po
  naciśnięciu przycisku S2. Pierwszy moduł `IO_MODULE_DIN_8` jest „modułem płytki”: na stałe zmapowany 1:1 na
  zaciski płytki (rozdz. 5.6).
- **Kincony KC868-A8 (LITE).** Ekspandery PCF8574 (wejścia DI1–DI8, przekaźniki K1–K8), 1-Wire na GPIO14, tylko
  Ethernet z DHCP.

### 4.2 Wymagania

- ESP32-S3 z 16 MB flash i 8 MB PSRAM (octal) dla klas `full` i `tfbus`; PSRAM nie jest wymagana tylko w LITE.
- Do 1-Wire: rezystor podciągający 4,7 kΩ między linią danych a 3,3 V.
- Do RS485: nadajnik 3,3 V (MAX3485, SP3485) z automatycznym kierunkiem albo pinem DE; terminator 120 Ω na obu
  końcach linii; wspólna masa; nadajnik 5 V wymaga konwertera poziomów na RX.

---

## 5. Instalacja i uruchomienie

### 5.1 Kompilacja ze źródeł

openClu nie ma gotowych obrazów do pobrania – firmware budujesz sam ze źródeł, na swoim komputerze.

**Instalacja narzędzi.** Potrzebne są Python 3 i git. PlatformIO Core zainstalujesz poleceniem
`pip install platformio` (polecenie `pio`) albo jako rozszerzenie „PlatformIO IDE” do VS Code. Pierwsza kompilacja
pobiera platformę i pakiet SDK – około 1–2 GB, więc trwa dłużej niż następne.

Wymagania:

- [PlatformIO](https://platformio.org/) (VS Code + PlatformIO IDE albo `pio` z wiersza poleceń).
- Platforma pioarduino 55.03.38 (Arduino 3.3.8 / ESP-IDF 5.5.4) i własny pakiet SDK `esp32-3.3.8-h-panel.4`
  z publicznego repozytorium `maciejs20/idf-sdk-openclu` (wydanie `sdk-esp32-3.3.8-h-panel.4`). Obie rzeczy
  PlatformIO pobiera samo; suma SHA-256 pakietu jest sprawdzana przed każdą kompilacją.
- Kompilator C++23 (`gnu++2b`) dostarcza platforma; do testów na PC potrzebny jest `g++`.
- **Windows:** włącz długie ścieżki (raz, jako administrator), inaczej rozpakowanie bibliotek ESP-IDF kończy się
  błędem `FileNotFoundError`:
  ```
  reg add HKLM\SYSTEM\CurrentControlSet\Control\FileSystem /v LongPathsEnabled /t REG_DWORD /d 1 /f
  ```
  Polecenia `pio` uruchamiaj w PowerShell albo w terminalu VS Code – instalator narzędzi ESP-IDF nie działa w Git
  Bash/MSYS.

Pobranie źródeł:

```
git clone --recurse-submodules https://github.com/maciejs20/openCluPub.git
cd openCluPub
git submodule update --init      # gdy katalog platform/ jest pusty
```

Katalog `platform/` to podmoduł ze wspólną platformą (publiczne repozytorium espPlatformPub). Po zwykłym klonie (bez `--recurse-submodules`)
jest pusty – wtedy wykonaj `git submodule update --init`.

Projekt na udziale sieciowym albo z wyjściem kompilacji w innym miejscu: skopiuj `platformio_local.ini.example`
jako `platformio_local.ini` i ustaw w nim lokalny `workspace_dir`.

Kompilacja:

| Co | Polecenie |
|---|---|
| wszystkie płytki | `bash platform/scripts/build/build_all.sh` |
| jedna płytka (Waveshare, domyślna) | `pio run -e waveshare-s3-lcd43-n16r8` |
| inna płytka | `pio run -e esp32s3-devkit-n16r8` |
| testy logiki na PC | `pio test -e native` |

`build_all.sh` wypisuje jedną linię na płytkę (OK/FAIL, zużycie RAM i flash); wszystkie płytki, także LITE
`kc868a8-n4`, powinny dać OK. Pojedynczą płytkę zbudujesz poleceniem `pio run -e <środowisko>`.

Gotowe obrazy trafiają do `bin/<lite|full|tfbus>/<env>/<wersja>/`:

- `firmware.bin` – do aktualizacji OTA,
- bootloader, tablica partycji, `assets.bin` (czcionki i grafika ekranu), `target.json`, `FLASH_USB.txt` – komplet
  do wgrania przez USB,
- `firmware.elf` – do analizy zrzutów pamięci po awarii.

Numer wersji pochodzi z pierwszego nagłówka `CHANGELOG.md`. Obraz nie zawiera żadnej sieci Wi-Fi ani hasła – te
wartości ustawia się po pierwszym uruchomieniu.

### 5.2 Wgrywanie

**Pierwsze wgranie zawsze przez USB.** Waveshare Touch-LCD-4.3: złącze USB-C „UART”. Jeśli płytka nie wchodzi sama
w tryb wgrywania: przytrzymaj BOOT, podłącz USB (albo naciśnij RESET), puść BOOT.

**Port szeregowy.** Nazwa portu zależy od systemu: Linux `/dev/ttyUSB*` albo `/dev/ttyACM*`, macOS `/dev/cu.*`,
Windows `COMx` (Menedżer urządzeń). Waveshare Touch-LCD-4.3 ma mostek USB-UART CH343P – na starszych systemach
może być potrzebny sterownik CH34x/CH343 producenta układu. Waveshare RS485-CAN i Kincony KC868-A2v3 nie mają
mostka: USB-C idzie wprost do natywnego USB układu ESP32-S3 (na macOS port `/dev/cu.usbmodem*`) i sterownik nie jest
potrzebny. KC868-A2v3: tryb wgrywania włącza przycisk S2 przytrzymany przy włączeniu zasilania (S1 to reset).
Inne płytki: zobacz dokumentację płytki.

Skrypt `platform/scripts/flash/flash.py` sprawdza przed wgraniem układ i rozmiar flash, tablicę partycji w
urządzeniu i znacznik płytki w obrazie; obraz innej płytki odrzuca bez potwierdzenia. Pierwszy argument to nazwa
środowiska (obowiązkowa).

| Co | Polecenie |
|---|---|
| lista płytek i wersji w `bin/` | `python3 platform/scripts/flash/flash.py --list` |
| USB | `python3 platform/scripts/flash/flash.py waveshare-s3-lcd43-n16r8 --port /dev/ttyUSB0` |
| USB, wybrana wersja | `... --version 1.9.0` |
| przez sieć (OTA) | `OPENCLU_ADMIN_PASSWORD=<hasło> python3 platform/scripts/flash/flash.py <env> --ota 192.168.1.50` |
| tylko sprawdzenie | dodaj `--dry-run` |

Opcje:

- `--no-assets` – bez partycji z grafiką i czcionkami,
- `--erase-all` – kasuje też ustawienia i pliki użytkownika (zwykle niepotrzebne),
- `--move-storage` – zgoda na nową tablicę partycji przesuwającą partycję plików (pliki z niej przepadają,
  przywróć je z kopii),
- `--force` – OTA z bardzo starej wersji (≤ 0.2.34).

Bez `--erase-all` ustawienia, hasła i pliki projektu zostają.

Można też użyć samego `esptool` z plikami z katalogu wersji; adresy i parametry są w pliku `FLASH_USB.txt`.

### 5.3 Pierwsze uruchomienie

![Ekran ustawiania hasła administratora](img/faults-status-1280.png)
![Ekran ustawiania hasła administratora na telefonie](img/faults-status-390.png)

1. Po pierwszym wgraniu (i po ustawieniach fabrycznych) openClu uruchamia **otwarty punkt dostępowy Wi-Fi bez
   hasła** o nazwie **openClu-XXXX**, gdzie `XXXX` to ostatnie 4 cyfry szesnastkowe adresu MAC płytki.
2. Połącz się z nim telefonem lub komputerem i otwórz `http://192.168.4.1`.
3. Pierwszy ekran każe **ustawić hasło administratora**. Zasady hasła: co najmniej 8 znaków, co najmniej jedna
   cyfra i co najmniej jeden znak specjalny (drukowalny, nie litera i nie cyfra). Dopóki hasło nie jest ustawione,
   każda strona prowadzi do tego ekranu, a API odpowiada 401 (poza `/health/*`, `GET /api/auth` i samym
   ustawieniem hasła). Hasło jest przechowywane wyłącznie jako skrót PBKDF2-HMAC-SHA256 (10 000 iteracji, losowa
   sól 16 B).
4. W „Ustawieniach” wpisz nazwę i hasło swojej sieci Wi-Fi (płytki z Ethernetem: podłącz kabel – adres z DHCP).
   Secret Key CLU jest już wygenerowany przez firmware; odczytasz go po zalogowaniu w Ustawienia → CLU.
5. Punkt dostępowy wyłącza się **120 s po tym, jak hasło administratora zostało ustawione, a openClu połączyło się ze
   swoją siecią** (nie w trakcie, gdy ktoś z niego korzysta). Do tego czasu zostaje włączony. Gdy później openClu
   straci połączenie z siecią na 5 minut, punkt dostępowy włącza się ponownie (tryb `fallback`).
6. Znajdź nowy adres openClu w sieci (np. w routerze) i otwórz go w przeglądarce, np. `http://192.168.1.50`.
   Domyślna nazwa hosta to `openclu`, więc w sieci z mDNS zadziała też `http://openclu.local` (nazwę zmienisz
   w Ustawienia → Sieć).

Płytki z Ethernetem (KC868) mają tryb serwisowy: z ustawieniami fabrycznymi i bez adresu Ethernet przez 60 s po
starcie włączają punkt dostępowy i tylko stronę WWW (bez emulacji CLU); zapis ustawień sieci restartuje płytkę.

Jeśli przeglądarka pokazuje tylko „Header fields are too long”, ma zapisane duże obce ciasteczka dla adresu openClu
(np. po innym urządzeniu pod tym adresem) – usuń ciasteczka dla tego adresu albo otwórz okno prywatne.

### 5.4 Logowanie i dostęp

- Bez logowania można oglądać wszystko, co jest tylko do odczytu: pulpit, stan, dziennik i zapytania `GET` – poza
  pobraniem kopii ustawień (`GET /api/config/backup`) i zrzutu pamięci (`GET /api/coredump`), które wymagają
  zalogowania. Sekrety (hasła, Secret Key) nie są wtedy pokazywane.
- Logowanie (samo hasło, bez nazwy użytkownika) jest potrzebne do każdej zmiany: konfiguracji, restartu,
  aktualizacji, kasowania danych, zmiany hasła. Wyjątki działające bez sesji: wybudzenie ekranu
  (`POST /api/screen/wake`) i nowe skanowanie sieci Wi-Fi (`POST /api/wifi/scan`).
- Przyciski zmieniające ustawienia działają także bez zalogowania: dotknięcie otwiera okno logowania, a po udanym
  logowaniu akcja wykonuje się raz.
- 5 błędnych haseł z jednego adresu blokuje logowanie z niego na 5 minut.
- Sesja jest ciasteczkiem; wylogowanie kończy ją na urządzeniu.
- Zmiana hasła wymaga podania obecnego hasła.

### 5.5 Łączenie z Object Managerem

Object Manager (OM) to program producenta systemu Grenton; bez niego openClu nie da się skonfigurować jako CLU
(projekt, skrypty, moduły). Pobierz go ze strony producenta. Zgodność sprawdzano z OM 1.13.1.

Zapora sieciowa komputera musi przepuszczać ruch OM w sieci lokalnej: wykrywanie i polecenia to UDP port 1234
openClu (odpowiedzi i rozgłoszenia wracają do OM), pliki projektu idą przez TFTP (UDP port 69 openClu, dane na
portach dynamicznych). Najprościej zezwolić programowi OM na ruch UDP w sieci prywatnej.

1. Zaloguj się i w zakładce **Ustawienia → CLU** sprawdź numer seryjny (`clu_sn`; 0 = wyliczony z adresu MAC,
   można ustawić własny – liczba od 1 do 2147483647) i **Secret Key** – dokładnie 8 znaków ASCII. Secret Key
   istnieje od pierwszego uruchomienia (firmware sam go generuje), można go odczytać po zalogowaniu i zmienić.
   Pełni rolę klucza z naklejki prawdziwego CLU; OM poprosi o niego przy dodawaniu CLU.
2. Komputer z OM musi być w tej samej podsieci co openClu (wykrywanie z innej podsieci nie zmienia adresu openClu).
3. W OM uruchom wyszukiwanie CLU. openClu odpowiada jak CLU `CLU_ZWAVE_2` (UDP port 1234, szyfrowanie AES).
4. Dodaj znalezione CLU do projektu i wpisz Secret Key. OM przekaże klucz projektu, który openClu zapamiętuje.
5. Na liście modułów CLU w OM zobaczysz moduły ustawione w zakładce **Moduły** (rozdz. 5.6). Po zmianie listy
   modułów użyj w OM odświeżenia modułów.
6. Wyślij projekt (OM wgrywa `om.lua` i pozostałe pliki przez TFTP). openClu wczytuje skrypty i od tej chwili
   działa jak CLU.

Stan integracji widać na pulpicie (sekcja „CLU”): czy klucz projektu jest zapisany, czy pliki wczytały się,
czy Lua działa, błędy wczytania, brakujący klucz, odrzucone ramki.

Akcje serwisowe (Serwis → Ponowne uruchomienie i reset):

- **Przeładuj skrypty Lua** – ponowne wczytanie projektu,
- **Zapomnij projekt CLU** – usuwa klucz projektu, pliki, Storage i adres nadany przez OM; openClu wraca do stanu
  przed dodaniem do projektu.

### 5.6 Konfiguracja modułów i źródeł

Praca wygląda tak:

1. W zakładce **Moduły** dodaj moduły TF-Bus, które openClu ma udawać (np. `IO_MODULE_DIN_8`, `ANALOG_DIN`,
   `DIGITAL_INPUT_MINI_FM`, hub 1-Wire z czujnikami, `SMART_PANEL_FM_4`), nadaj im numery seryjne i nazwy.
2. W zakładce **Źródła** dodaj wtyczki i podepnij ich kanały pod porty modułów:
   - **ESP32** (wbudowana): pin jako wejście DIN, wyjście DOUT, próg analogowy, kanał wartości ADC. Najwyżej 8
     kanałów pinowych (12 na KC868-A2v3). Piny używane przez płytkę do ważnych zadań nie są dostępne.
   - **PCF857x**: ekspandery I2C PCF8574/8574A/8575, najwyżej 10.
   - **1-Wire**: termometry DS18B20 (także DS18S20, DS1822) na magistrali płytki; czujnik przypisuje się do huba
     w tabeli „Termometry 1-Wire”.
   - **RS485 / Modbus RTU**: magistrala i kanały rejestrów Modbus podpinane pod porty modułów.
   - **MQTT**: broker (także z TLS na płytkach z tą funkcją), kanały wejść i wyjść z tematem i kluczem JSON;
     przycisk „Podsłuchaj temat” pomaga dobrać temat, „Wklej przykład” – klucz JSON. Stan portów może być
     publikowany jako lustro portów.
3. Wtyczka, która zajmuje pin (1-Wire, I2C, RS485), zabiera go z listy dostępnej dla ESP32.
4. Wynik widać od razu w OM: zmiana wejścia wywołuje zdarzenia jak w prawdziwym module.

**Stała konfiguracja na płytkach z zaciskami** (np. KC868): pierwszy moduł `IO_MODULE_DIN_8` i moduł wejść
cyfrowych huba 1-Wire mają stałą konfigurację – są zmapowane 1:1 na wejścia i wyjścia płytki, nie można do nich
podpiąć innego źródła (MQTT itp.), cała ich konfiguracja jest zablokowana, puste porty nie są pokazywane,
nieużywane zawsze podają 0. Nazwa przykładowa: `INTERNAL_IO_MODULE_DIN_8`. Inne źródło wymaga dodania nowego
modułu. Strona WWW mówi to wprost przy tych modułach.

**Przykład: przycisk na pinie płytki.**

1. Podłącz przycisk między wolny pin (np. GPIO6) a masę.
2. W zakładce **Moduły** dodaj moduł `IO_MODULE_DIN_8` (jeśli go nie ma) i kliknij „Zapisz moduły”.
3. W zakładce **Źródła** w wierszu pinu GPIO6 ustaw tryb wejścia, przyciskiem **Podłącz** wskaż port DIN1 tego
   modułu i zapisz.
4. W OM użyj „Odśwież moduły” (potrzebne tylko po dodaniu modułu), przypisz w projekcie akcję do zdarzenia wejścia
   DIN1 (np. `OnValueChange`) i wyślij projekt.
5. Naciśnij przycisk: przy porcie DIN1 w zakładce Moduły zmienia się stan, a w OM wykonuje się zdarzenie.

Ustawienia magistral (I2C, RS485, 1-Wire) i przypisanie funkcji pinów są w zakładce **Płytka**; każda włączona
magistrala ma tam przycisk testu.

### 5.7 Ekran na płytce

Na płytce z ekranem (Waveshare Touch-LCD-4.3) ekran pokazuje:

- **SmartPanel** – symulację panelu `SMART_PANEL_FM_4` (strony, przyciski, termostat), jeśli moduł jest na liście
  i projekt go używa,
- **ekrany serwisowe** – start, diagnostyka (w tym stan CLU), podstawowe ustawienia; gdy SmartPanel jest wyłączony
  albo uległ awarii.

Ekran może zasypiać (wybudzanie dotykiem lub zegarem); podświetlenie jest kanałem `backlight` wtyczki ESP32.
Na KC868-A2v3 mały ekran OLED pokazuje stan serwisowy przez 5 minut po starcie i po naciśnięciu S2.

Zakładka **Ekran** strony WWW pokazuje podgląd tego, co jest na wyświetlaczu (bez logowania linia z Secret Key
jest zaczerniona) i pozwala wybrać tryb ekranu.

### 5.8 Aktualizacje OTA

- Strona WWW: **Serwis → Aktualizacja firmware** → wybierz `firmware.bin` z katalogu wersji. Osobny element
  „Grafika i czcionki (assets.bin)” aktualizuje partycję z grafiką.
- Skrypt: `OPENCLU_ADMIN_PASSWORD=<hasło> python3 platform/scripts/flash/flash.py <env> --ota <adres>` (aktualizuje
  także `assets.bin`, gdy się różni).
- Nowy firmware jest **potwierdzany po 60 s poprawnej pracy**. Awaria wcześniej oznacza automatyczny powrót do
  poprzedniej wersji.
- **Aktualizacja zachowuje dane**: ustawienia, hasła, klucz projektu, pliki projektu i konfigurację wtyczek. Tylko
  zmiana tablicy partycji wymaga wgrania przez USB (wtedy skrypt prowadzi migrację danych lub żąda
  `--move-storage`).
- Przed większą zmianą zrób **kopię ustawień** (Serwis → Kopia ustawień, plik `openclu-config.json`); zawiera
  sekrety (hasło administratora tylko jako skrót), więc przechowuj ją bezpiecznie.

### 5.9 Reset hasła i ustawienia fabryczne

- **Ustawienia fabryczne** z poziomu strony (Serwis → Ustawienia fabryczne) wymagają zalogowania.
- **Zapomniane hasło** można zresetować tylko z lokalnym dostępem do urządzenia, nigdy przez sieć. Udokumentowana
  w repozytorium droga to ponowne wgranie przez USB z opcją `--erase-all`, które kasuje ustawienia i pliki
  użytkownika; potem urządzenie startuje jak nowe (punkt dostępowy, ekran ustawiania hasła), a projekt trzeba
  ponownie wysłać z OM lub przywrócić kopią ustawień.
  Osobnej procedury resetu hasła na samym urządzeniu (np. przycisk przytrzymany przy starcie) firmware nie ma.

### 5.10 Diagnostyka

- **Pulpit (Przegląd)** pokazuje stan płytki, sieci, CLU (moduł działa, Lua wczytane, każda anomalia: błąd
  wczytania, brak klucza, odrzucona ramka), źródeł, zasilania i czasu. Błędy są zawsze widoczne na pulpicie.
- **Dziennik** (Serwis → Dziennik) – bieżący log urządzenia z datą i godziną wpisów.
- **Zrzut pamięci z awarii** (Serwis) – do pobrania i analizy z plikiem `firmware.elf`.
- **Autotest** (Serwis) – test sprzętu płytki.
- **`GET /health/live`** – `200 {"status":"ok"}`, bez logowania; do prostego monitorowania.
- **`GET /health/ready`** – `200` ze stanem `ready`/`degraded` albo `503 not-ready` z przyczyną (`reason`),
  np. brak hasła administratora.
- **`GET /api/status`** – pełny stan w sekcjach (urządzenie, sieć, CLU, pamięć, zadania…).
- Po kilku awariach z rzędu firmware stopniowo wyłącza podsystemy (tryb bezpieczny), aż zostaje sam punkt dostępowy
  i strona – widać to w `device.safe_mode`.

---

## 6. Strona WWW

Strona działa offline (bez internetu, także w punkcie dostępowym), na komputerze i telefonie, w trybie jasnym
i ciemnym. Ma cztery zakładki główne: **Przegląd, Moduły, Źródła, Ustawienia**, a w grupie „Ustawienia
i diagnostyka” (na komputerze; na telefonie „Więcej”): **Płytka, Ekran, Pamięć** (na szerokim ekranie „Zasoby”),
**Serwis**. Zakładka jest częścią adresu, np. `http://192.168.1.50/#modules`.
W obrazie klasy `tfbus` (bez emulacji CLU) są tylko Przegląd, Ustawienia i ta grupa.

W nagłówku zawsze widać stan dostępu i jeden przycisk: „Zaloguj” albo „Wyloguj”.

### 6.1 Przegląd (`#status`)

![Przegląd – pulpit openClu](img/ok-status-1280.png)
![Przegląd na telefonie](img/ok-status-390.png)

Pulpit z kartami: urządzenie i sterownik (płytka, wariant, wersja firmware, czas pracy), procesor, sieć (adres,
siła sygnału, punkt dostępowy), RAM i PSRAM, CLU (numer seryjny, klucz projektu, stan skryptów Lua, liczba
modułów), moduł TF-Bus (w obrazie `tfbus`), stan źródeł (wtyczki i ich błędy), sprzęt i zadania, zasilanie, czas.
Każda awaria jest pokazana na górze jako ostrzeżenie albo błąd.

![Przegląd z błędami](img/faults-stub-status-1280.png)

W trybie punktu dostępowego (pierwsze uruchomienie albo brak sieci) pulpit pokazuje ostrzeżenie „openClu nie jest
w sieci Wi-Fi” z przyciskiem **Wybierz sieć**, a dopóki nie wyślesz projektu z OM – brak skryptów Lua. Secret Key
(8 znaków) odczytasz i zmienisz po zalogowaniu w Ustawienia → CLU.

![Przegląd w trybie punktu dostępowego](img/ap-status-1280.png)
![Przegląd w trybie punktu dostępowego na telefonie](img/ap-status-390.png)

Motyw strony (jasny, ciemny albo zgodny z systemem) przełącza przycisk **Motyw** w nagłówku.

![Przegląd w motywie ciemnym](img/ok-status-1280-dark.png)

### 6.2 Moduły (`#modules`)

![Moduły – lista modułów na magistrali](img/ok-modules-1280.png)
![Moduły na telefonie](img/ok-modules-390.png)

„Moduły na magistrali”: lista symulowanych modułów TF-Bus z typem, numerem seryjnym i portami. Tu dodaje się,
usuwa i nazywa moduły oraz przypisuje porty do kanałów źródeł. Przy każdym porcie widać bieżący stan. Na płytkach
z zaciskami „Zaciski płytki” pokazują moduł płytki o stałej konfiguracji, a „Termometry 1-Wire” – czujniki
przypisane do huba.

![Moduły na płytce KC868-A2v3 z modułem płytki](img/kc868-a2v3-modules-1280.png)

### 6.3 Źródła (`#plugins`)

![Źródła – wtyczki i kanały](img/ok-plugins-1280.png)
![Źródła na telefonie](img/ok-plugins-390.png)

Lista wtyczek (ESP32, PCF857x, 1-Wire, RS485/Modbus, MQTT) z ich kanałami: „MQTT – kanały” (wejścia i wyjścia,
temat i klucz JSON, podsłuch tematu), „Modbus – kanały”, kanały pinów ESP32 i ekspanderów. Każdy kanał pokazuje
bieżący stan i błędy.

### 6.4 Ustawienia (`#settings`)

![Ustawienia](img/ok-settings-1280.png)
![Ustawienia na telefonie](img/ok-settings-390.png)

Grupy: Sieć (Wi-Fi, nazwa hosta, tryb adresu IP – statyczny lub DHCP, tryb punktu dostępowego), Czas (strefa
czasowa, serwer NTP), CLU (numer seryjny, Secret Key), MQTT (broker, użytkownik, hasło, TLS), Zasilanie, Dostęp
(zmiana hasła administratora). Zapisane hasła nigdy nie są pokazywane – tylko informacja, że są ustawione.

### 6.5 Płytka (`#board`)

![Płytka – magistrale i piny](img/ok-board-1280.png)

Pojemność płytki, magistrale (I2C, RS485, 1-Wire) z przyciskiem testu, piny i ich funkcje, skan magistrali I2C.

### 6.6 Ekran (`#screen`)

![Ekran – podgląd wyświetlacza (obraz testowy)](img/ok-screen-1280.png)

Tylko na płytkach z ekranem: podgląd obrazu wyświetlacza i tryb ekranu.

### 6.7 Pamięć / Zasoby (`#memory`)

![Pamięć i zasoby](img/ok-memory-1280.png)

RAM wewnętrzny (SRAM), PSRAM, flash, stosy zadań, pamięć zajęta przy starcie; na szerokim ekranie także obciążenie
procesora.

### 6.8 Serwis (`#system`)

![Serwis](img/ok-system-1280.png)
![Serwis na telefonie](img/ok-system-390.png)

Aktualizacja firmware, grafika i czcionki (`assets.bin`), kopia ustawień (pobranie i przywrócenie), autotest,
dziennik, ponowne uruchomienie i reset (Uruchom ponownie, Przeładuj skrypty Lua, Zapomnij projekt CLU, Ustawienia
fabryczne), zrzut pamięci z awarii (sekcja widoczna tylko wtedy, gdy zrzut istnieje).

---

## 7. API w skrócie

Pełny opis: [`docs/api.md`](api.md). Zasady:

- odczyty (`GET`) bez logowania, z wyjątkiem `GET /api/config/backup` (kopia z sekretami) i `GET /api/coredump`
  (zrzut pamięci), które wymagają sesji,
- zmiany wymagają sesji i nagłówka `X-Requested-With: fetch`; bez sesji (ale z tym nagłówkiem) działają tylko
  `POST /api/screen/wake` (wybudzenie ekranu) i `POST /api/wifi/scan` (nowe skanowanie sieci Wi-Fi),
- odpowiedzi błędu: `{"error": "<polski komunikat>", "field": "<pole>"}`.

| Metoda | Ścieżka | Opis |
|---|---|---|
| GET | `/health/live` | żywotność, `{"status":"ok"}` |
| GET | `/health/ready` | gotowość: `ready` / `degraded` / `not-ready` + `reason` |
| GET | `/api/status` | pełny stan w sekcjach |
| GET | `/api/auth` | `{"passwordSet", "loggedIn"}` |
| POST | `/api/setup` | pierwsze ustawienie hasła `{"password"}` |
| POST | `/api/login`, `/api/logout` | logowanie / wylogowanie |
| POST | `/api/password` | zmiana hasła `{"current", "password"}` |
| GET / POST | `/api/config` | ustawienia (bez haseł) / zmiana |
| GET | `/api/config/backup` | kopia ustawień (wymaga sesji) |
| POST | `/api/config/reset` | ustawienia fabryczne + restart |
| GET | `/api/logs?since=<id>` | dziennik przyrostowo |
| GET | `/api/clu/devices`, `/api/clu/ports` | lista modułów i stan portów |
| POST | `/api/clu/restart`, `/api/clu/forget` | przeładowanie skryptów, zapomnienie projektu |
| GET | `/api/board/pins` | piny płytki |
| GET | `/api/memory` | strona pamięci |
| GET | `/api/screen` | obraz ekranu |
| GET | `/api/ws` | WebSocket z bieżącym stanem |

Przykład:

```
curl http://192.168.1.50/health/ready
```

---

## 8. Najczęstsze pytania i rozwiązywanie problemów

**Nie widzę punktu dostępowego openClu-XXXX.**
Punkt wyłącza się 120 s po ustawieniu hasła i połączeniu z siecią. Jeśli sieć jest niedostępna, punkt włączy się
po 5 minutach. Na płytkach z Ethernetem punkt dostępowy działa tylko w trybie serwisowym (ustawienia fabryczne,
brak adresu Ethernet po 60 s).

**OM nie znajduje openClu.**
Sprawdź, czy komputer z OM jest w tej samej podsieci; czy na pulpicie sekcja CLU nie zgłasza błędu (np. nieważny
Secret Key); czy emulacja działa (na płytkach z Ethernetem w trybie serwisowym CLU nie startuje).

**Projekt nie wczytuje się, płytka restartuje się w tryb awaryjny.**
Błąd skryptu – jak w CLU – kończy się trybem awaryjnym. Sprawdź dziennik i pulpit. Częsta przyczyna: projekt
zawiera obiekt klasy, której openClu nie ma (moduł spoza katalogu, rozdz. 3.2) – taki obiekt daje `nil`.

**Moduł w OM ma napięcie 24 V, choć nic nie mierzę.**
To zamierzone (odstępstwo A-4/A-5): brak pomiaru nie może wyglądać dla CLU jak awaria.

**Wejście z MQTT reaguje natychmiast, mimo ustawionego `Inertion`.**
Tak działa openClu (A-41): filtr dotyczy tylko wejść z pinów.

**Na pulpicie „Lista modułów z pliku odrzucona”.**
Plik listy modułów był uszkodzony; openClu działa na liście domyślnej. Następny zapis w zakładce Moduły nadpisze
plik.

**Pliki projektu przepadły po starcie („pliki zresetowane”).**
System plików nie dał się zamontować i został sformatowany; pulpit pokazuje błąd. Wyślij projekt ponownie z OM
i przywróć kopię ustawień.

**Przeglądarka: „Header fields are too long”.**
Usuń ciasteczka dla adresu openClu albo otwórz okno prywatne.

**Po aktualizacji wróciła stara wersja.**
Nowy firmware nie przepracował 60 s bez awarii i nastąpił automatyczny powrót. Sprawdź dziennik i zrzut pamięci.

**Zablokowane logowanie.**
Po 5 błędnych hasłach z jednego adresu trzeba odczekać 5 minut.

**Zapomniałem hasła administratora.**
Reset wymaga środowiska do kompilacji i kabla USB: wgraj firmware ponownie skryptem `flash.py` z opcją
`--erase-all` (rozdz. 5.2 i 5.9). Kasuje to wszystkie ustawienia i pliki – potem ustawiasz hasło od nowa,
a projekt wysyłasz ponownie z OM lub przywracasz z kopii ustawień.

### Słowniczek

- **fwApi** – wersja interfejsu firmware modułu TF-Bus; OM rozróżnia po niej warianty tego samego modułu.
- **korutyna** – wątek skryptu Lua, który może się wstrzymać (np. `SYSTEM.Wait`) i wrócić później.
- **Storage** – obiekt wirtualny CLU, który przechowuje wartości trwale (przetrwają restart).
- **cecha** – właściwość obiektu widoczna w OM (np. `Value`, `Inertion`), odczytywana i ustawiana ze skryptów.
- **Inertion** – cecha wejścia DIN: czas filtrowania drgań styków.
- **hub 1-Wire** – moduł, do którego przypisuje się czujniki `ONEW_SENSOR`; openClu bierze ich dane z wtyczki 1-Wire.
- **lustro portów** – publikowanie przez wtyczkę MQTT bieżącego stanu wejść i wyjść modułów pod wybranym prefiksem.
- **pin DE** – pin sterujący kierunkiem nadajnika RS485 (nadawanie/odbiór).
- **XIP** – wykonywanie kodu programu z pamięci (tu: kopii w PSRAM) bez ładowania do RAM wewnętrznego.
- **tryb fallback** – ponowne włączenie punktu dostępowego, gdy openClu przez 5 minut nie ma połączenia z siecią.
- **„Odśwież moduły”** – polecenie OM, po którym CLU ponownie zgłasza listę swoich modułów.

---

## 9. Zgłaszanie błędów

Zgłoszenie powinno zawierać:

- wersję firmware i nazwę środowiska (pulpit, karta „Urządzenie”, albo `GET /api/status`),
- płytkę i klasę (`full`/`lite`/`tfbus`),
- opis: co zrobiono, czego oczekiwano, co się stało,
- fragment dziennika (Serwis → Dziennik) i odpowiedź `GET /health/ready`,
- przy awarii: zrzut pamięci (Serwis → Zrzut pamięci z awarii) – razem z `firmware.elf` tej samej wersji,
- przy problemie z OM: wersję OM i, jeśli to możliwe, uproszczony projekt, który go odtwarza.

Przed wysłaniem usuń z dziennika i plików dane prywatne: hasła, Secret Key, adresy i nazwy swojej sieci.

Zgłoszenia: zakładka Issues repozytorium <https://github.com/maciejs20/openCluPub/issues>.

---

## 10. Licencja i podziękowania

openClu: PolyForm Noncommercial 1.0.0, autor Maciej Szulc (rozdz. 1). Przy rozpowszechnianiu zachowaj linię
„Required Notice” z pliku [LICENSE](../LICENSE).

Oprogramowanie jest dostarczane „tak jak jest”, bez jakiejkolwiek gwarancji; autor nie odpowiada za szkody wynikłe
z jego użycia.

Wykorzystane komponenty:

| Komponent | Zastosowanie | Licencja |
|---|---|---|
| ESP-IDF 5.5.4 (Espressif) | system i sterowniki | Apache 2.0 |
| arduino-esp32 3.3.8 (pioarduino) | warstwa Arduino | LGPL 2.1 |
| Lua 5.3.6 | interpreter skryptów, bez zmian (`lib/vendor/lua`) | MIT |
| LVGL 9.2 | grafika ekranu | MIT |
| ArduinoJson 7 | JSON | MIT |
| Montserrat | czcionka ekranu | SIL Open Font License 1.1 (`assets/fonts/OFL.txt`) |
| DejaVu Sans | czcionki ekranu SmartPanel | licencja DejaVu/Bitstream Vera (`assets/fonts/DejaVuSans-LICENSE.txt`) |
| Font Awesome 5 Free | ikony | SIL OFL 1.1 (czcionki) / MIT (`assets/fonts/FontAwesome5-LICENSE.txt`) |

Podziękowania twórcom powyższych projektów oraz społeczności użytkowników instalacji zgodnych z Grenton.

„Grenton” jest znakiem towarowym jego właściciela; openClu nie jest z nim związany.
