# openClu – instrukcja użytkownika

Instrukcja dotyczy openClu 1.32.5.

openClu to niezależny projekt hobbystyczny, niezwiązany z producentem systemu Grenton. Działa na co dzień
w instalacji autora, ale nie ma gwarancji pełnej poprawności.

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

openClu to firmware dla płytek z układem ESP32-S3 (oraz, w okrojonej wersji LITE, dla klasycznego ESP32), który
udaje centralkę CLU systemu automatyki budynkowej zgodnego z Grenton, model `CLU_ZWAVE_2`. Dla programu
Object Manager (OM) i dla innych CLU w instalacji openClu wygląda jak zwykłe CLU: OM je wyszukuje, nadaje adres
i klucz projektu, wgrywa skrypty Lua, odczytuje cechy i pobiera diagnostykę.

Do openClu „podłączone” są symulowane moduły TF-Bus. Dla OM wyglądają one jak moduły z katalogu OM. Ich wejścia
i wyjścia wiąże się na stronie WWW ze światem zewnętrznym: z pinami ESP32, przetwornikiem ADC, ekspanderami I2C
PCF857x, czujnikami 1-Wire, urządzeniami RS485/Modbus RTU i tematami MQTT. Płytka z ekranem dotykowym może też
udawać panel dotykowy SmartPanel.

Dla kogo:

- dla właścicieli instalacji zgodnej z Grenton, którzy chcą dołożyć tanie wejścia, wyjścia lub czujniki widoczne
  w OM jak zwykłe moduły,
- dla osób, które chcą połączyć z instalacją urządzenia sterowane przez MQTT, Modbus albo 1-Wire bez pisania
  własnej bramki,
- dla hobbystów, którzy chcą poznać działanie CLU na otwartym sprzęcie.

> **Ostrzeżenie.** openClu to projekt hobbystyczny i niezależny. Nie jest produktem firmy Grenton, nie jest przez
> nią wspierany ani autoryzowany i nie ma z nią żadnego związku. Nazwa „Grenton” pojawia się w tej instrukcji
> wyłącznie jako odniesienie do zgodności. Używasz openClu na własną odpowiedzialność. Nie stosuj go tam, gdzie
> awaria mogłaby zagrozić zdrowiu, życiu lub mieniu.

Licencja: PolyForm Noncommercial 1.0.0. Wolno używać, zmieniać i rozpowszechniać, ale nie w celach komercyjnych.
Autor: Maciej Szulc. Pełny tekst licencji: plik [LICENSE](../LICENSE). Licencja wymaga zachowania linii
„Required Notice” przy każdym rozpowszechnianiu.

Oprogramowanie jest dostarczane „tak jak jest”, bez jakiejkolwiek gwarancji. Autor nie odpowiada za szkody wynikłe
z jego użycia.

---

## 2. Założenia i zasada działania

### 2.1 Główne założenie: dokładnie jak CLU

openClu ma zachowywać się **dokładnie jak oryginalne CLU**. Każda różnica wobec oryginału jest opisana w rejestrze
odstępstw (rozdz. 3.4). Gdy brakuje danych (np. pomiaru napięcia zasilania modułu), openClu podaje stałą wartość,
którą CLU uzna za poprawną (np. 24,0 V), a nie zero, które CLU odczytałoby jako awarię.

openClu **nie ma własnej logiki** poza tym, co robi CLU, moduły i projekt z OM. Nie subskrybuje samo z siebie
innych CLU i nie dodaje automatyzacji. Cała logika instalacji powstaje w OM, jak w zwykłym CLU.

Funkcje zarządzania, których CLU nie ma (strona WWW i API, punkt dostępowy konfiguracji, aktualizacje przez sieć,
MQTT i pozostałe źródła), działają obok emulacji. OM i skrypty Lua ich nie widzą.

### 2.2 Budowa w skrócie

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

- **Sprzęt.** ESP32-S3 z 16 MB flash i 8 MB PSRAM. PSRAM jest wymagana we wszystkich obrazach poza LITE.
- **Zadania.** Firmware działa na FreeRTOS jako zestaw zadań o stałych priorytetach i rdzeniach: osobne zadanie
  dla sieci, dla ekranu, dla emulacji CLU z interpreterem Lua, dla serwera WWW i dla wtyczek. Każde zadanie jest
  pilnowane przez watchdog. Awaria jednego podsystemu nie zatrzymuje reszty. Jest zgłaszana na stronie Przegląd
  i w `/health/ready`.
- **Emulacja CLU wobec OM.** Wykrywanie i przyjęcie do projektu przez OM (UDP 1234, szyfrowanie AES-128,
  TFTP na porcie 69 do wgrywania plików), obiekt CLU, Storage, cechy użytkownika, zdarzenia, pętla `SYSTEM.Loop`,
  wywołania między CLU, `clientRegister`/`clientReport`, odświeżanie modułów, konsola serwisowa telnet (port 24).
- **Moduły TF-Bus.** W pełnym obrazie i w LITE openClu nie ma fizycznej magistrali TF-Bus. Moduły są wirtualne:
  ich listę ustawia się na stronie WWW (zakładka „Moduły”), a openClu zgłasza je OM w pliku `config.txt` jak moduły
  podłączone do magistrali. Najwyżej 48 modułów i 160 czujników 1-Wire, jak w CLU. Na KC868-A8 (LITE): 2 moduły
  i 20 czujników.
- **Obiekty i Lua.** OM generuje `om.lua` (i ewentualnie `user.lua`), które openClu wykonuje we własnym
  interpreterze Lua 5.3, tak jak CLU. Obiekty wirtualne CLU (Timer, Storage, Scheduler, Calendar, Thermostat,
  PresenceSensor itd.) mają swoje implementacje.
- **Wtyczki (źródła).** Port modułu wiąże się z kanałem wtyczki. Wtyczki są wbudowane w firmware: `esp32` (piny
  sterownika), `pcf857x` (ekspandery I2C), `onewire`, `rs485` z `modbus` i `mqtt`. Nie dodaje się ich ani nie
  usuwa. Magistrale i ekspandery dodaje się w zakładce „Płytka”, MQTT włącza się w „Ustawieniach”. Kanał ma
  identyfikator `<wtyczka>/<kanał>`, np. `esp32/gpio6`.

### 2.3 Rodzaje obrazu

| Rodzaj | Katalog w `bin/` | Co robi | Wymagania |
|---|---|---|---|
| pełny | `full` | pełna emulacja CLU z interpreterem Lua i wszystkimi źródłami dostępnymi na płytce | ESP32-S3 z PSRAM |
| LITE | `lite` | emulacja CLU bez interpretera Lua: projekt z OM przetwarza statyczny silnik, zestaw modułów jest stały | klasyczny ESP32 bez PSRAM (Kincony KC868-A8) |
| moduł TF-Bus | `tfbus` | openClu nie udaje CLU, tylko jeden **moduł** TF-Bus podłączony do prawdziwego CLU | ESP32-S3 z nadajnikiem RS485 na płytce |
| bramka alarmowa | `gatealarm` | openClu udaje bramkę `CLU_GATE_ALARM` z obiektami Satel zasilanymi z centrali beWave przez MQTT (rozdz. 6.9) | ESP32-S3 z PSRAM (DevKitC, Waveshare RS485-CAN, KC868-A2v3) |

Nazwa środowiska kompilacji ma postać `<płytka>-n<flash>[r<psram>][-tfbus|-gatealarm]`, np.
`waveshare-s3-lcd43-n16r8` albo `waveshare-s3-rs485can-n16r8-tfbus`.

LITE nie obsługuje między innymi: interpretera Lua i `user.lua`, obiektów wirtualnych, zapytań `req:` spoza
statycznej gramatyki i ramek TCP powyżej 2 KB (odstępstwa A-100…A-107). Zmienne użytkownika w LITE działają.

**ALFA.** Komunikacja z CLU po magistrali TF-Bus zamiast przez sieć jest zaimplementowana wstępnie i nie była testowana. Autor włączy ją i dokończy, jeśli będzie zainteresowanie. Obraz jest budowany tylko dla płytki Waveshare ESP32-S3-RS485-CAN i na razie wyłącznie nasłuchuje magistrali. Kod emulacji `SMART_PANEL_FM_4` po TF-Bus jest w repozytorium, ale żadne środowisko go nie buduje.

### 2.4 Czego openClu nie robi

- Nie emuluje Z-Wave. Nie ma obiektów Z-Wave, a metody Z-Wave obiektu CLU zwracają `nil`.
- Nie obsługuje modułów TF-Bus 1.0 ani DALI (`DALI_MASTER`, `DALI_GEAR`, `DALI_GEAR_DT8`).
- Nie aktualizuje firmware CLU ani modułów z OM. Ma własną aktualizację, a ramki aktualizacji z OM ignoruje.
- Nie łączy się z chmurą producenta ani z aplikacją mobilną. Statystyki (`StatisticState`, `Load`) są tylko
  zapisywane.
- Nie dodaje własnej logiki ani własnych plików interfejsu dla OM.
- W pełnym obrazie nie ma fizycznej magistrali TF-Bus. Nie podłączysz do openClu prawdziwego modułu TF-Bus.
- 1-Wire działa tylko jako czujniki `ONEW_SENSOR` przypisane do modułu-huba.

---

## 3. Co jest zaimplementowane, a co nie

### 3.1 Współczynnik zgodności

Zgodność jest liczona dla płytek S3 z Lua jako
`(pełne + 0,5 × częściowe) / elementy w zakresie × 100 %`. Elementy w zakresie to wszystkie poza elementami
„poza zakresem”. Szczegóły: [zgodnosc.md](zgodnosc.md).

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

Znaczenie statusów:

- **pełne** – działa jak w oryginale,
- **częściowe** – działa, ale część zachowania lub limit się różni,
- **zaślepka** – przyjmuje wywołania, ale nic nie robi,
- **brak** – nie ma,
- **poza zakresem** – świadomie wyłączone z projektu.

Rdzeń CLU (protokół, obiekt CLU, Lua, pliki, obiekty wirtualne) jest prawie kompletny. Największa luka to katalog
modułów TF-Bus.

### 3.2 Moduły TF-Bus

| Moduł | Status | Uwagi |
|---|---|---|
| `IO_MODULE_DIN_8` (fwApi 02) – DIN×8, DOUT×8, PowerSupplyVoltage | częściowe | główny moduł do wiązania z pinami; wersja fwApi 01 nie jest oferowana |
| `ANALOG_DIN` – AnalogIN×7, AnalogOUT×4 | częściowe | AnalogOUT bez kalibracji przetwornika modułu |
| `DIGITAL_INPUT_MINI_FM` – DIN×2 | częściowe | |
| `SMART_PANEL_FM_4` – panel z ekranem | częściowe | najwyżej jeden na openClu, tylko na płytce z ekranem |
| czujnik 1-Wire `ONEW_SENSOR` na hubie | częściowe | do 20 czujników na hub |
| limit 48 modułów, 160 czujników 1-Wire | pełne | na płytkach S3 |
| `RELAY_FM`, `RELAY_DIN_2/4`, `DIGITAL_IN_DIN`, `DIGITAL_IN_FM` | brak | planowane jako pierwsze |
| `ROLLER_SH_DIN`, `ROLLER_SH_DIN_3`, `ROLLER_SH_DIN_4`, `ROLLER_SH_FM` | brak | planowane |
| `DIMMER_MOSFET_DIN/FM`, `LED_RGBW_DIN/FM` | brak | planowane |
| `TOUCH_PANEL_FM_4/8` (także „PLUS”) | brak | planowane |
| `MULTISENSOR`, `RS232_CONTROLLER_DIN`, `GRENTON_SWITCH_FM` | brak | |
| moduły TF-Bus 1.0, DALI | brak / poza zakresem | nie będą oferowane |
| Z-Wave, moduły wewnętrzne CLU Wi-Fi | poza zakresem | |

### 3.3 Pozostałe obszary w skrócie

- **Usługi sieciowe i protokół (96 %).** Wykrywanie przez OM, nadawanie adresu, klucze (fabryczny, prywatny
  z Secret Key, projektu), wgrywanie plików przez TFTP, monitorowanie cech, wywołania między CLU. Różnice: ramki
  aktualizacji firmware, generowania certyfikatów i pomiarów są ignorowane, a datagram powyżej ok. 1472 B nie
  jest obsługiwany.
- **Konsola telnet, port 24 (71 %).** Większość poleceń serwisowych (`ipconfig`, `lsmod`, `mem`, `setsn` …)
  działa. Część różni się szczegółami: `mem` nie testuje pamięci flash, `msg_debug` wypisuje odszyfrowane ramki,
  ale bez debugowania MQTT. `gen_cert` jest zaślepką: odpowiada komunikatem błędu i nic nie generuje.
- **Obiekt CLU (99 %).** Prawie wszystkie cechy i metody. `BusVoltage` to stała 24,0 V.
- **Środowisko Lua (98 %).** Lua 5.3, biblioteki jak w CLU. `require` szuka też na `m:`. `SYSTEM.Wait` poza
  korutyną blokuje najwyżej 30 s.
- **Obiekty wirtualne (83 %).** Wszystkie klasy wirtualne CLU są pełne. Częściowe są klasy tożsamości GATE
  (Modbus), bo nie były sprawdzone na prawdziwym GATE.
- **Pliki `a:` i `m:` (94 %).** Wolumin `m:` jest trzymany w pamięci flash i przetrwa restart. W CLU jest to
  dysk RAM o rozmiarze 6 MB.

### 3.4 Znane odstępstwa od CLU

Pełny rejestr: [odstepstwa.md](odstepstwa.md). Najważniejsze dla użytkownika:

- **Zasilanie i magistrala.** Moduły z obiektem `PowerSupplyVoltage` zawsze podają 24,0 V. `BusVoltage` CLU to
  też 24,0 V. Nie ma czego mierzyć, a 0 V CLU uznałoby za awarię.
- **`Connected` modułu** jest `true` dla każdego modułu na liście openClu.
- **Restart skryptów zamiast procesora.** `req_reset` przeładowuje skrypty Lua, a nie restartuje procesora.
  `Uptime` nie jest zerowany.
- **Błąd wczytania skryptu** restartuje całą płytkę w tryb awaryjny, jak ścieżka `bad_m.lua` w CLU.
- **Wolumin `m:`** jest w pamięci flash zamiast w RAM.
- **Porty bez źródła** podają stałe wartości: temperatura panelu 21,0 °C, światło 0 %, AnalogIN 0 V.
- **1-Wire.** Czujniki przypisuje do huba użytkownik (CLU dopasowuje je sam). openClu czyta magistralę co 60 s,
  wartość to średnia z 3 poprawnych odczytów, a czujnik jest uznany za zgubiony po 3 nieudanych cyklach. openClu
  przyjmuje też DS18S20 i DS1822 (huby Grentona tylko DS18B20). Najwyżej 20 czujników na hub. Odczyt można
  skorygować osobno dla każdego czujnika (rozdz. 5.6), czego CLU nie ma.
- **Wejścia DIN z MQTT** nie przechodzą przez filtr `Inertion` modułu. Wejścia z pinów przechodzą.
- **Z-Wave** nie jest emulowany.
- **Moduły spoza katalogu** (TF-Bus 1.0, DALI) nie są oferowane. Obiekt klasy, dla której openClu nie ma
  implementacji, zwraca `nil`. Projekt OM z takim obiektem się nie wczyta.
- **SmartPanel** zgłasza się jako firmware 7.0.3 / API 7, a jego strona termostatu działa jak w firmware 7.0.6.
  Czcionki ekranu są własne (DejaVu Sans) i mogą różnić się o 1–2 px. Dotknięcie przycisku może dotrzeć do
  250 ms później niż na module.
- **Wykrywanie z innej podsieci** nie zmienia adresu openClu. CLU nadałoby sobie adres w podsieci OM.
- **Kilka błędów CLU nie jest odtwarzanych** (zawieszenia, zapis śmieci do hasła przy `setsn`, nieskończone
  pętle). openClu zachowuje się w tych miejscach poprawnie.
- **Usługi własne** (WWW, API, punkt dostępowy, aktualizacja przez sieć, źródła) są dodatkiem niewidocznym dla OM.

### 3.5 Plan prac

Kolejność według wagi:

1. **Moduły TF-Bus**, jedyna duża luka: najpierw proste moduły (`RELAY_FM`, `RELAY_DIN_2/4`, `DIGITAL_IN_DIN`,
   `DIGITAL_IN_FM`), potem rolety (`ROLLER_SH_DIN_3`), oświetlenie (ściemniacze, LED RGBW), panele dotykowe
   `TOUCH_PANEL_FM_4/8`, na końcu `MULTISENSOR`.
2. Konsola na porcie 24 (m.in. `gen_cert`).
3. Klasy GATE (Modbus): sprawdzenie na prawdziwym urządzeniu.
4. Datagramy powyżej ok. 1472 B.
5. Sprawdzenie na prawdziwych modułach i na płytkach, które dotąd były tylko kompilowane.

Kolejność może się zmieniać. Bieżący stan opisuje plik [CHANGELOG.md](../CHANGELOG.md).

---

## 4. Obsługiwany sprzęt

Szczegóły: [HARDWARE.md](../HARDWARE.md) i [targets.md](targets.md).

| Płytka | Środowisko | Rodzaj obrazu | Układ, flash, PSRAM | Ekran | Sieć |
|---|---|---|---|---|---|
| Waveshare ESP32-S3-Touch-LCD-4.3 | `waveshare-s3-lcd43-n16r8` (domyślne) | pełny | ESP32-S3, 16 MB / 8 MB | 4,3″ 800×480 RGB, dotyk GT911 | Wi-Fi |
| ESP32-S3-DevKitC-1 N16R8 | `esp32s3-devkit-n16r8`, `esp32s3-devkit-n16r8-gatealarm` | pełny, bramka alarmowa | ESP32-S3, 16 MB / 8 MB | brak | Wi-Fi |
| Waveshare ESP32-S3-RS485-CAN | `waveshare-s3-rs485can-n16r8`, `waveshare-s3-rs485can-n16r8-tfbus`, `waveshare-s3-rs485can-n16r8-gatealarm` | pełny, moduł TF-Bus, bramka alarmowa | ESP32-S3R8, 16 MB / 8 MB | brak | Wi-Fi |
| Kincony KC868-A2v3 | `kc868-a2v3-n16r8`, `kc868-a2v3-n16r8-gatealarm` | pełny, bramka alarmowa | ESP32-S3, 16 MB / 8 MB | OLED 128×64 (ekran serwisowy) | Ethernet W5500 |
| Kincony KC868-A8 V1.4 | `kc868a8-n4` | LITE | ESP32, 4 MB / brak | brak | Ethernet LAN8720 |

Na sprzęcie sprawdzone są Kincony KC868-A2v3 i Waveshare ESP32-S3-Touch-LCD-4.3. Obrazy dla ESP32-S3-DevKitC-1,
Waveshare RS485-CAN i KC868-A8 oraz wszystkie obrazy bramki alarmowej są tylko kompilowane i sprawdzane testami
automatycznymi.

### 4.1 Co openClu obsługuje na każdej płytce

| Funkcja | Touch-LCD-4.3 | DevKitC | RS485-CAN | KC868-A2v3 | KC868-A8 |
|---|---|---|---|---|---|
| ekran, dotyk, SmartPanel, uśpienie, podświetlenie | tak | – | – | ekran OLED serwisowy | – |
| Wi-Fi i punkt dostępowy konfiguracji | tak | tak | tak | – | – |
| Ethernet | – | – | – | W5500 (SPI) | LAN8720 (RMII) |
| MQTT | tak | tak | tak | tak | tak |
| MQTT z TLS (tylko przez API, strona oferuje `mqtt://`) | tak | tak | tak | tak | – |
| powiadomienia o usterkach przez MQTT (rozdz. 6.10) | tak | tak | tak | tak | – |
| 1-Wire, ekspander I2C | tak | tak | tak | tak | tak |
| RS485, Modbus, wartość ADC | tak | tak | tak | tak | – |
| interpreter Lua | tak | tak | tak | tak | – (silnik statyczny) |
| zegar RTC na płytce | – | – | PCF85063 | DS3231 | – |

Limity:

| Limit | Płytki z ESP32-S3 | KC868-A8 (LITE) |
|---|---|---|
| moduły | 48 | 2 (stały zestaw) |
| czujniki 1-Wire | 160, do 20 na hub | 20 |
| kanały pinów ESP32 | 8 (KC868-A2v3: 12) | 6 |
| ekspandery PCF857x | 10 | 2 |
| kanały MQTT | 16 | 4 |
| kanały Modbus | 32 | brak |

Szczegóły płytek:

- **Waveshare Touch-LCD-4.3.** RS485 na płytce (SP3485, GPIO15/16), 1-Wire na GPIO6 (złącze Sensor). Dla źródeł
  dostępne są GPIO6 oraz GPIO11–13, dopóki funkcja microSD jest w domyślnym trybie `gpio`. Ekran pokazuje
  SmartPanel (`SMART_PANEL_FM_4`) albo ekran serwisowy. Firmware wgrywa się przez złącze USB-C „UART” (mostek
  CH343P, z automatycznym resetem).
- **ESP32-S3-DevKitC-1 N16R8.** Bez ekranu. 26 pinów złącza dostępnych dla źródeł. RS485 przez zewnętrzny
  nadajnik 3,3 V (domyślnie UART1 TX 17 / RX 18 / DE 16, wyłączony). 1-Wire na GPIO4.
- **Waveshare ESP32-S3-RS485-CAN.** Izolowany SP3485 (TX 17 / RX 18 / DE 21), zegar RTC, piny GPIO1–14
  (złącza J4, P1), 1-Wire na GPIO4.
- **Kincony KC868-A2v3.** Ethernet W5500, dwa przekaźniki i dwa wejścia na płytce, RS485 (TX 7 / RX 15), dwie
  magistrale 1-Wire (GPIO18, GPIO8). OLED 128×64 pokazuje ekran serwisowy przez 5 minut po starcie i 5 minut po
  naciśnięciu przycisku S2. Pierwszy moduł `IO_MODULE_DIN_8` jest modułem wbudowanym płytki: jego cztery porty są
  na stałe połączone z przekaźnikami K1, K2 i wejściami DI1, DI2 (rozdz. 5.6).
- **Kincony KC868-A8 (LITE).** Ekspandery PCF8574 (wejścia DI1–DI8, przekaźniki K1–K8), 1-Wire na GPIO14, tylko
  Ethernet z DHCP. Zestaw modułów jest stały.

### 4.2 Wymagania

- ESP32-S3 z 16 MB flash i 8 MB PSRAM (octal) dla obrazu pełnego i dla modułu TF-Bus. PSRAM nie jest wymagana
  tylko w LITE.
- Do 1-Wire: rezystor podciągający 4,7 kΩ między linią danych a 3,3 V. Czujniki z osobnym zasilaniem, bez trybu
  pasożytniczego.
- Do RS485: nadajnik 3,3 V (MAX3485, SP3485) z automatycznym kierunkiem albo pinem DE, terminator 120 Ω na obu
  końcach linii i wspólna masa. Nadajnik 5 V wymaga konwertera poziomów na RX.

---

## 5. Instalacja i uruchomienie

### 5.1 Gotowe obrazy albo kompilacja ze źródeł

**Gotowe obrazy (najprościej).** Nie musisz niczego kompilować. Każde wydanie ma gotowe obrazy wszystkich płytek
na stronie [Releases](https://github.com/maciejs20/openCluPub/releases) repozytorium. Pobierz plik
`openclu-<wersja>-<env>.zip` swojej płytki (nazwy środowisk `env` są w tabeli w rozdz. 4) i rozpakuj go.
W środku są `firmware.bin`, bootloader, tablica partycji, `boot_app0.bin`, na Waveshare Touch-LCD-4.3 także
`assets.bin` (czcionki i grafika ekranu), plik `flash_args` z adresami i `FLASH_USB.txt` z opisem. Wgranie opisuje rozdz. 5.2, a aktualizację już działającego openClu
rozdz. 5.8. Do kompilacji ze źródeł wracasz tylko, gdy chcesz zmieniać kod.

**Kompilacja ze źródeł.** Wymagania:

- Python 3 i git.
- [PlatformIO](https://platformio.org/): polecenie `pio` (instalacja: `pip install platformio`) albo rozszerzenie
  „PlatformIO IDE” do VS Code.
- Platformę pioarduino 55.03.38 (Arduino 3.3.8 / ESP-IDF 5.5.4) i własny pakiet SDK `esp32-3.3.8-h-panel.6`
  z publicznego repozytorium `maciejs20/idf-sdk-openclu` PlatformIO pobiera samo. Suma SHA-256 pakietu jest
  sprawdzana przed każdą kompilacją. Pierwsza kompilacja pobiera około 1–2 GB, więc trwa dłużej niż następne.
- Kompilator C++23 (`gnu++2b`) dostarcza platforma. Do testów na komputerze potrzebny jest `g++`.
- **Windows:** włącz długie ścieżki (raz, jako administrator). Bez tego rozpakowanie bibliotek ESP-IDF kończy się
  błędem `FileNotFoundError`:
  ```
  reg add HKLM\SYSTEM\CurrentControlSet\Control\FileSystem /v LongPathsEnabled /t REG_DWORD /d 1 /f
  ```
  Polecenia `pio` uruchamiaj w PowerShellu albo w terminalu VS Code. Instalator narzędzi ESP-IDF nie działa
  w Git Bash/MSYS.

Pobranie źródeł:

```
git clone --recurse-submodules https://github.com/maciejs20/openCluPub.git
cd openCluPub
```

Katalog `platform/` to podmoduł ze wspólną bazą (publiczne repozytorium espPlatformPub). Po klonowaniu bez
`--recurse-submodules` jest pusty. Uzupełnisz go poleceniem `git submodule update --init`.

Jeśli projekt leży na udziale sieciowym albo wynik kompilacji ma trafić w inne miejsce, skopiuj
`platformio_local.ini.example` jako `platformio_local.ini` i ustaw w nim lokalny `workspace_dir`.

Kompilacja:

| Co | Polecenie |
|---|---|
| wszystkie płytki | `bash platform/scripts/build/build_all.sh` |
| jedna płytka (Waveshare, domyślna) | `pio run -e waveshare-s3-lcd43-n16r8` |
| inna płytka | `pio run -e esp32s3-devkit-n16r8` |
| testy logiki na komputerze | `pio test -e native` |

`build_all.sh` wypisuje jedną linię na płytkę (OK/FAIL, zużycie RAM i flash). Wszystkie płytki, także
`kc868a8-n4`, powinny dać OK.

Gotowe obrazy trafiają do `bin/<lite|full|tfbus|gatealarm>/<env>/<wersja>/`:

- `firmware.bin` – do aktualizacji przez sieć,
- bootloader, tablica partycji, `assets.bin` (czcionki i grafika ekranu), `flash_args`, `upload.sh`, `target.json`,
  `FLASH_USB.txt` – komplet do wgrania przez USB,
- `firmware.elf` – do analizy zrzutów pamięci po awarii.

Numer wersji pochodzi z pierwszego nagłówka `CHANGELOG.md`. Obraz nie zawiera żadnej sieci Wi-Fi ani hasła.
Ustawia się je po pierwszym uruchomieniu.

### 5.2 Wgrywanie

**Pierwsze wgranie zawsze przez USB.** Na Waveshare Touch-LCD-4.3 użyj złącza USB-C „UART”. Jeśli płytka nie
wchodzi sama w tryb wgrywania, przytrzymaj BOOT, podłącz USB (albo naciśnij RESET) i puść BOOT.

**Port szeregowy.** Nazwa portu zależy od systemu: Linux `/dev/ttyUSB*` albo `/dev/ttyACM*`, macOS `/dev/cu.*`,
Windows `COMx` (Menedżer urządzeń). Waveshare Touch-LCD-4.3 ma mostek USB-UART CH343P. Na starszych systemach
może być potrzebny sterownik CH34x/CH343 producenta układu. Waveshare RS485-CAN i Kincony KC868-A2v3 nie mają
mostka: USB-C idzie wprost do natywnego USB układu ESP32-S3 (na macOS port `/dev/cu.usbmodem*`) i sterownik nie
jest potrzebny. Na KC868-A2v3 tryb wgrywania włącza przycisk S2 przytrzymany przy włączeniu zasilania (S1 to
reset). Dla pozostałych płytek zajrzyj do dokumentacji płytki.

**Z gotowego obrazu** (rozdz. 5.1) wystarczy `esptool` (`pip install esptool`). W katalogu rozpakowanego
archiwum wykonaj:

```
esptool --port <port> --baud 921600 write-flash @flash_args
```

`esptool` sam rozpozna układ, a plik `flash_args` podaje adres każdego pliku. Bez instalowania czegokolwiek możesz
użyć przeglądarki Chrome albo Edge i strony [ESP Tool](https://espressif.github.io/esptool-js/): połącz się
z płytką i dodaj pliki pod adresami z `flash_args`. Nie używaj „Erase Flash” – kasuje ustawienia i pliki
projektu.

**Ze skompilowanych źródeł** skrypt `platform/scripts/flash/flash.py` sprawdza przed wgraniem układ i rozmiar pamięci flash, tablicę partycji
w urządzeniu i znacznik płytki w obrazie. Obraz innej płytki odrzuca. Pierwszy argument to nazwa środowiska
i jest obowiązkowy.

| Co | Polecenie |
|---|---|
| lista płytek i wersji w `bin/` | `python3 platform/scripts/flash/flash.py --list` |
| USB | `python3 platform/scripts/flash/flash.py waveshare-s3-lcd43-n16r8 --port /dev/ttyUSB0` |
| USB, wybrana wersja | `... --version 1.9.0` |
| przez sieć | `OPENCLU_ADMIN_PASSWORD=<hasło> python3 platform/scripts/flash/flash.py <env> --ota 192.0.2.50` |
| tylko sprawdzenie | dodaj `--dry-run` |

Najczęściej używane opcje:

- `--no-assets` – nie wgrywa partycji z grafiką i czcionkami,
- `--erase-all` – kasuje też ustawienia i pliki użytkownika (zwykle niepotrzebne),
- `--move-storage` – zgoda na nową tablicę partycji, która przesuwa partycję plików; pliki z niej przepadają,
  więc potem wyślij projekt ponownie z OM, a ustawienia przywróć z kopii,
- `--new-board` – przy wgrywaniu przez USB zgoda na obraz innej płytki niż ta, która jest w urządzeniu,
- `--force` – przy aktualizacji przez sieć pomija kontrolę nazwy projektu w wysyłanym obrazie; obraz innej płytki
  nadal jest odrzucany.

Pełna lista opcji jest w [targets.md](targets.md). Bez `--erase-all` ustawienia, hasła i pliki projektu zostają.

Katalog wersji jest kompletnym zestawem: `./upload.sh --port <port>` uruchomiony w nim wgrywa dokładnie pliki z
`flash_args` (opcja `--baud`, domyślnie 921600) i niczego nie kasuje poza tym, co te pliki zajmują. Można też użyć
samego `esptool` z plikami z katalogu wersji. Adresy i parametry są w pliku `FLASH_USB.txt`.

### 5.3 Pierwsze uruchomienie

![Ekran ustawiania hasła administratora](img/faults-status-1280.png)
![Ekran ustawiania hasła administratora na telefonie](img/faults-status-390.png)

**Płytki z Wi-Fi** (Waveshare Touch-LCD-4.3, DevKitC, RS485-CAN):

1. Po pierwszym wgraniu i po przywróceniu ustawień fabrycznych openClu uruchamia **otwarty punkt dostępowy Wi-Fi
   bez hasła** o nazwie **openClu-XXXX**. `XXXX` to ostatnie 4 cyfry szesnastkowe adresu MAC płytki.
2. Połącz się z nim telefonem lub komputerem i otwórz `http://192.168.4.1`.
3. Ustaw hasło administratora (zasady niżej).
4. W zakładce „Ustawienia”, w grupie „Sieć”, wybierz sieć Wi-Fi (przycisk „Szukaj” pokazuje sieci w zasięgu),
   wpisz jej hasło i zapisz.
5. Punkt dostępowy wyłącza się 120 s po tym, jak hasło administratora jest ustawione, a openClu połączyło się ze
   swoją siecią. Wyłącza się także wtedy, gdy ktoś jest do niego podłączony.
6. Znajdź nowy adres openClu w sieci (np. na liście urządzeń routera) i otwórz go w przeglądarce, np.
   `http://192.0.2.50`. Na płytce z ekranem adres pokazuje ekran serwisowy. openClu zgłasza routerowi nazwę
   `openclu` (zmienisz ją w Ustawienia → Sieć → „Nazwa w sieci”). Jeśli router rozwiązuje nazwy urządzeń z DHCP,
   zadziała też `http://openclu`. openClu nie rozgłasza nazwy przez mDNS, więc adres `openclu.local` nie działa.

**Płytki z Ethernetem** (KC868-A2v3, KC868-A8):

1. Te płytki nie mają Wi-Fi ani punktu dostępowego. Podłącz kabel do sieci z serwerem DHCP.
2. Znajdź adres płytki na liście urządzeń routera. Na KC868-A2v3 adres pokazuje też ekran OLED przez 5 minut po
   starcie.
3. Otwórz ten adres w przeglądarce i ustaw hasło administratora.
4. Jeśli płytka z ustawieniami fabrycznymi nie dostanie adresu w ciągu 60 s od startu, przechodzi w **tryb
   serwisowy**: emulacja CLU, źródła i MQTT nie startują, a płytka dalej czeka na adres z DHCP. Gdy adres się
   pojawi, otwórz stronę, zapisz ustawienia sieci, a openClu uruchomi się ponownie już z emulacją CLU.

**Hasło administratora.** Pierwszy ekran strony każe je ustawić. Hasło musi mieć co najmniej 8 znaków, w tym co
najmniej jedną cyfrę i jeden znak specjalny (drukowalny, nie litera i nie cyfra). Dopóki hasło nie jest ustawione,
każda strona prowadzi do tego ekranu, a API odpowiada 401 (poza `/health/*`, `GET /api/auth` i samym ustawieniem
hasła). Hasło jest przechowywane wyłącznie jako skrót PBKDF2-HMAC-SHA256 (10 000 iteracji, losowa sól 16 B).

Secret Key CLU firmware generuje sam przy pierwszym uruchomieniu. Odczytasz go po zalogowaniu w Ustawienia → CLU.

Jeśli przeglądarka pokazuje tylko „Header fields are too long”, ma zapisane duże ciasteczka innego urządzenia,
które wcześniej działało pod tym adresem. Usuń ciasteczka dla tego adresu albo otwórz okno prywatne.

### 5.4 Logowanie i dostęp

- Bez logowania można oglądać wszystko, co jest tylko do odczytu: stronę Przegląd, stan, dziennik i zapytania
  `GET`. Wyjątkiem są kopia ustawień (`GET /api/config/backup`) i zrzut pamięci (`GET /api/coredump`), które
  wymagają zalogowania. Sekrety (hasła, Secret Key) nie są pokazywane niezalogowanym.
- Logowanie (samo hasło, bez nazwy użytkownika) jest potrzebne do każdej zmiany: konfiguracji, restartu,
  aktualizacji, kasowania danych, zmiany hasła. Bez zalogowania działają tylko wybudzenie ekranu
  (`POST /api/screen/wake`) i nowe skanowanie sieci Wi-Fi (`POST /api/wifi/scan`).
- Przyciski zmieniające ustawienia można nacisnąć także bez zalogowania. Otwiera się wtedy okno logowania, a po
  udanym logowaniu akcja wykonuje się raz.
- 5 błędnych haseł z jednego adresu blokuje logowanie z tego adresu na 5 minut.
- Sesja jest ciasteczkiem. Kończy się po wylogowaniu, po 24 godzinach bez użycia, najpóźniej po 4 dniach i przy
  każdym restarcie openClu. Jednocześnie może istnieć najwyżej 8 sesji; nowa wypiera najstarszą.
- Zmiana hasła wymaga podania obecnego hasła i wylogowuje pozostałe przeglądarki.

### 5.5 Łączenie z Object Managerem

Object Manager (OM) to program producenta systemu Grenton. Bez niego openClu nie da się skonfigurować jako CLU
(projekt, skrypty, moduły). Pobierz go ze strony producenta. Zgodność sprawdzano z OM 1.13.1.

Zapora sieciowa komputera musi przepuszczać ruch OM w sieci lokalnej. Wykrywanie i polecenia to UDP na porcie
1234 openClu (odpowiedzi i rozgłoszenia wracają do OM), pliki projektu idą przez TFTP (UDP, port 69 openClu, dane
na portach dynamicznych). Najprościej zezwolić programowi OM na ruch UDP w sieci prywatnej.

1. Zaloguj się i w zakładce **Ustawienia → CLU** sprawdź **Numer seryjny CLU** i **Secret Key**. Numer seryjny
   jest domyślnie wyliczony z adresu MAC („Z adresu MAC”). Wybierz „Własny”, żeby wpisać inny (liczba od 1 do
   2147483647). Numer musi być unikalny i taki sam jak w projekcie OM; po zmianie wyszukaj CLU w OM ponownie. Secret Key to
   dokładnie 8 znaków. Pełni rolę klucza z naklejki prawdziwego CLU: OM poprosi o niego przy dodawaniu CLU. Można go zmienić.
2. Komputer z OM musi być w tej samej podsieci co openClu.
3. W OM uruchom wyszukiwanie CLU. openClu odpowiada jak CLU `CLU_ZWAVE_2`.
4. Dodaj znalezione CLU do projektu i wpisz Secret Key. OM przekaże klucz projektu, który openClu zapamiętuje.
5. Na liście modułów CLU w OM zobaczysz moduły ustawione w zakładce **Moduły** (rozdz. 5.6). Po każdej zmianie
   listy modułów użyj w OM polecenia „Odśwież moduły”.
6. Wyślij projekt. OM wgrywa `om.lua` i pozostałe pliki przez TFTP. openClu wczytuje skrypty i od tej chwili
   działa jak CLU.

**Adres IP.** W Ustawienia → Sieć pole „Tryb adresu IP” ma dwie wartości:

- „CLU (adres z Object Managera)” – openClu bierze adres z DHCP, a po dodaniu do projektu używa adresu nadanego
  przez OM. Zmiana sieci Wi-Fi albo zapomnienie projektu wraca do DHCP. To ustawienie domyślne.
- „Stały” – sam wpisujesz adres, maskę, bramę i serwery DNS.

**Tożsamość.** Pole „Tożsamość w Object Managerze” (Ustawienia → CLU) decyduje, jako co openClu się zgłasza:
„CLU z modułami” (`CLU_ZWAVE_2` z modułami TF-Bus) albo „Bramka Modbus” (`CLU_GATE_MODBUS` z obiektami Modbus
RTU). Bramka Modbus zawsze włącza magistralę RS485 `rs485-1`. Zmiana działa po restarcie.

Stan integracji pokazuje karta „CLU” na stronie Przegląd: fazę (czy openClu jest dodane do projektu), numer
seryjny, adres CLU, tryb adresu i stan Lua. Błędy, np. nieudane wczytanie skryptów albo brakujący klucz, są
pokazane na górze strony.

Akcje serwisowe (Serwis → Ponowne uruchomienie i reset):

- **Przeładuj skrypty Lua** – emulacja CLU wczytuje od nowa pliki projektu,
- **Zapomnij projekt CLU** – kasuje klucz projektu, pliki Lua, Storage i adres nadany przez OM. openClu wraca do
  stanu sprzed dodania do projektu. Ustawienia openClu i lista modułów zostają.

### 5.6 Konfiguracja modułów i źródeł

Kolejność pracy:

1. W zakładce **Płytka** dodaj magistrale i ekspandery, których chcesz użyć: „Dodaj magistralę 1-Wire”, „Dodaj
   magistralę RS485”, „Dodaj magistralę I2C”, „Dodaj ekspander”. Pin zajęty przez magistralę znika z listy
   zacisków ESP32. „Skanuj ponownie” pokazuje urządzenia odpowiadające na magistrali I2C.
2. Jeśli używasz MQTT, włącz „Łącz z brokerem MQTT” w Ustawienia → MQTT i wpisz adres brokera (rozdz. 6.4).
3. W zakładce **Moduły** przyciskiem „Dodaj moduł” dodaj moduły TF-Bus, które openClu ma udawać (np.
   `IO_MODULE_DIN_8`, `ANALOG_DIN`, `DIGITAL_INPUT_MINI_FM` jako hub 1-Wire, `SMART_PANEL_FM_4`). Numer seryjny
   nowego modułu jest podpowiadany (numer openClu + kolejna wolna liczba) i można go zmienić.
4. Połącz porty modułów ze źródłami. Można to zrobić z obu stron w tym samym oknie „Podłącz”:
   - w zakładce **Moduły** kliknij wolny port i wybierz źródło,
   - w zakładce **Źródła** kliknij „Podłącz…” w wierszu zacisku albo kanału i wybierz port.

   Wolny pin wybrany dla portu sam dostaje właściwy tryb: wyjście cyfrowe dla DOUT, wejście cyfrowe dla DIN.
5. Zapisz. Po zapisie strona przypomina, żeby w Object Managerze kliknąć „Odśwież moduły”.

Zakładka **Źródła** ma cztery części:

- **Zaciski płytki** – piny ESP32, wejścia i wyjścia płytki oraz kanały ekspanderów PCF8574/8574A/8575. Pin może
  być wejściem cyfrowym, wyjściem cyfrowym, progiem analogowym albo kanałem wartości ADC. Piny, których płytka
  używa do własnych zadań, nie są dostępne.
- **Termometry 1-Wire i symulowane z MQTT** – DS18B20 (także DS18S20 i DS1822) na magistralach płytki, do 20 na
  magistralę, oraz termometry symulowane z wejściowych kanałów MQTT typu temperatura (numer ROM, jeśli jest, to
  ostatni człon tematu albo pola JSON). Termometr z MQTT ma przy numerze znacznik „MQTT: <kanał>”, a bez wiadomości na temacie pokazuje „brak wiadomości MQTT”; jest na liście
  także przy wyłączonej magistrali, co mówi linia pod nagłówkiem. „Skanuj” szuka czujników na magistrali,
  „Podepnij” przypisuje czujnik do huba jako nowy obiekt czujnika albo do portu temperatury innego modułu (np.
  „TEMP” panelu SmartPanel; okno pyta „Gdzie”, gdy jest wybór). „Odepnij” odpina go; czujnik huba pyta
  o potwierdzenie, bo jego obiekt znika z OM, port panelu nie pyta, bo obiekt zostaje. Panel dostaje samą
  temperaturę i po zgubieniu czujnika zostawia ostatnią wartość.
- **MQTT – kanały** – wejścia i wyjścia z tematem i kluczem JSON. „Podsłuchaj temat” pomaga dobrać temat, „Wklej
  przykład” – klucz JSON.
- **Modbus – kanały** – rejestry urządzeń Modbus RTU na magistrali RS485.

W module `IO_MODULE_DIN_8` i `DIGITAL_INPUT_MINI_FM` przycisk „Podepnij kolejno…” łączy po kolei wolne kanały
wybranego ekspandera albo płytki ze wszystkimi portami modułu.

Limity liczby kanałów i modułów dla każdej płytki są w rozdz. 4.1.

**Moduł wbudowany płytki.** Na płytkach z własnymi zaciskami wejść i wyjść pierwszy moduł jest na stałe połączony
z płytką. Ma nazwę z przedrostkiem `INTERNAL_`, np. `INTERNAL_IO_MODULE_DIN_8`, i znacznik „wbudowany”. Jego
nazwy i połączeń nie można zmienić ani podłączyć do niego innego źródła. Porty bez połączenia nie są pokazywane
i zawsze podają 0.

- **KC868-A2v3:** wbudowany jest moduł `IO_MODULE_DIN_8` z czterema portami (przekaźniki K1, K2 i wejścia DI1,
  DI2). Żeby użyć MQTT, Modbus albo innych pinów, dodaj nowy moduł. Hub 1-Wire dodaje się jak zwykły moduł.
- **KC868-A8:** wbudowane są `IO_MODULE_DIN_8` (przekaźniki K1–K8, wejścia DI1–DI8) i `DIGITAL_INPUT_MINI_FM`
  jako hub wszystkich czujników 1-Wire. Zestaw jest zamknięty: innych modułów dodać się nie da.

**Przykład: przycisk na pinie płytki.**

1. Podłącz przycisk między wolny pin (np. GPIO6) a masę.
2. W zakładce **Moduły** dodaj moduł `IO_MODULE_DIN_8` (jeśli go nie ma) i kliknij „Zapisz”.
3. W zakładce **Źródła**, w części „Zaciski płytki”, w wierszu GPIO6 kliknij „Podłącz…”, wybierz port DIN 1 tego
   modułu i kliknij „Zapisz”.
4. W OM użyj „Odśwież moduły” (potrzebne tylko po dodaniu modułu), przypisz w projekcie akcję do zdarzenia wejścia
   DIN1 (np. `OnValueChange`) i wyślij projekt.
5. Naciśnij przycisk. Przy porcie DIN 1 w zakładce Moduły zmienia się stan, a w OM wykonuje się zdarzenie.

**Korekta wskazań termometrów 1-Wire.** Czujnik DS18B20 ma błąd do ±0,5 °C w zakresie od −10 do +85 °C i do ±2 °C
poza nim, a błąd ten zmienia się z temperaturą. Samo przesunięcie odczytu o stałą wartość poprawia go więc tylko
w jednym punkcie. openClu koryguje każdy termometr osobno prostą o dwóch współczynnikach:

```
wysyłana temperatura = a · odczyt + b
```

`a` to nachylenie (od 0,5 do 1,5), `b` to przesunięcie w °C (od −10 do +10). Oba mają do sześciu miejsc po
przecinku. Oryginalne CLU takiej korekty nie ma.

1. W zakładce **Źródła**, w części „Termometry 1-Wire i symulowane z MQTT”, włącz przełącznik **Korekta wskazań** i
   zapisz.
2. W tabeli termometrów pojawią się kolumny `a`, `b` i „włączona”. Wpisz współczynniki przy czujniku, zaznacz
   „włączona” i zapisz. Wiersz korekty ma każdy termometr znaleziony na magistrali.

Skorygowana wartość trafia do obiektów CLU (z dokładnością 0,01 °C), do MQTT i na stronę WWW (0,1 °C). Tabela
pokazuje oba odczyty obok siebie, np. `21,4 °C → 21,6 °C`. Czujnik bez włączonego wpisu podaje odczyt bez zmian.
Współczynniki są częścią kopii ustawień.

Jak wyznaczyć współczynniki: zmierz czujnik w dwóch temperaturach razem z termometrem wzorcowym, najlepiej blisko
końców zakresu, w którym czujnik pracuje (np. w wodzie z lodem i w ciepłej wodzie). Korektę na czas pomiaru
wyłącz, żeby tabela pokazywała surowy odczyt. Mając odczyty czujnika `t1`, `t2` i wskazania wzorca `T1`, `T2`:

```
a = (T2 − T1) / (t2 − t1)
b = T1 − a · t1
```

Przykład: czujnik pokazuje 0,8 °C i 49,1 °C, wzorzec 0,0 °C i 50,0 °C. Wtedy `a` = 50,0 / 48,3 = 1,035197,
`b` = −0,828157. Więcej punktów pomiarowych i dopasowanie prostej metodą najmniejszych kwadratów da dokładniejszy
wynik.

Gdy plik z korektą jest uszkodzony albo nie da się go odczytać, odczyty przechodzą bez korekty, a strona Przegląd
pokazuje ostrzeżenie „Korekta termometrów 1-Wire nie działa”.

### 5.7 Ekran na płytce

Na płytce z ekranem (Waveshare Touch-LCD-4.3) ekran pokazuje jeden z dwóch widoków:

- **SmartPanel** – symulację panelu `SMART_PANEL_FM_4` (strony, przyciski, termostat), sterowaną projektem z OM,
- **ekran serwisowy** – diagnostykę firmware, niezależną od CLU.

O tym, który widok jest na ekranie, decydują trzy rzeczy:

1. Ustawienie **Tryb ekranu** (zakładka Ekran strony WWW): „SmartPanel” (domyślne) albo „Serwisowy”.
2. Brak sieci: gdy działa punkt dostępowy konfiguracji albo łącze nie działa dłużej niż 60 s, ekran przechodzi
   na serwisowy, żeby było widać stan sieci.
3. Przytrzymanie palca przy starcie, opisane niżej.

Ekran serwisowy ma zakładki **Start**, **CLU**, **Diagnostyka** i **System**. Pokazuje adres IP i stan sieci, stan
emulacji CLU, autotest i test kolorów. Można na nim zmienić tryb adresu IP, a przycisk **Uruchom punkt
dostępowy** od razu włącza punkt dostępowy konfiguracji, bez czekania 5 minut. Punkt wyłącza się 120 s po
powrocie sieci.

**Ekran serwisowy na żądanie.** Gdy płytka jest w sieci, ale nie da się do niej dostać, ekran serwisowy (diagnostyka,
stan CLU, adres IP) można otworzyć gestem tuż po włączeniu:

- przez 20 s od pierwszego pokazania SmartPanelu trwa okno startowe; dotyk rozpoczęty w tym czasie nie jest
  naciśnięciem przycisku panelu i nie trafia do CLU,
- przytrzymaj palec na ekranie 10 s bez puszczania – otworzy się ekran serwisowy,
- puszczenie wcześniej nic nie robi; po upływie 20 s dotyk działa normalnie jako SmartPanel, a przytrzymanie
  nie otwiera ekranu serwisowego,
- ekran serwisowy zostaje do restartu płytki, nie da się z niego wrócić do panelu.

To ratunek na awarię dostępu, nie stały skrót do diagnostyki.

**Wygaszanie i uśpienie.** Ekran może się wygaszać, a cała płytka usypiać. Czasy ustawia się w Ustawienia →
Zasilanie (rozdz. 6.4). W uśpieniu sieć i strona WWW nie działają. Płytkę budzi dotyk ekranu albo zegar.
Podświetlenie jest też kanałem `backlight` wtyczki ESP32, więc może nim sterować projekt z OM.

**Zakładka Ekran** strony WWW pokazuje podgląd tego, co jest na wyświetlaczu. Bez zalogowania linia z Secret Key
jest zaczerniona. Zalogowany użytkownik może kliknąć, przytrzymać albo przeciągnąć po podglądzie, a openClu
odtworzy ten dotyk na ekranie. Przyciski: „Pokaż ekran”, „Obudź ekran”, „Zapisz PNG”. W tej samej zakładce
wybiera się „Tryb ekranu” i „Wygląd SmartPanel” (tło i kolory obudowy: Skóra, Ciemne drewno, Włókno węglowe,
Beton, Tytan, Czarny, Biały).

Na KC868-A2v3 mały ekran OLED pokazuje stan serwisowy przez 5 minut po starcie i przez 5 minut po naciśnięciu S2.

### 5.8 Aktualizacja przez sieć

- Strona WWW: **Serwis → Aktualizacja firmware**. Wybierz `firmware.bin` z katalogu wersji albo z archiwum
  pobranego z [Releases](https://github.com/maciejs20/openCluPub/releases) (rozdz. 5.1) i kliknij „Wgraj”.
  Jeśli strona odrzuci plik, bo nie ma w nim nazwy projektu, przycisk „Wgraj mimo to” wysyła go mimo
  ostrzeżenia. Osobna część „Grafika i czcionki (assets.bin)” aktualizuje partycję z grafiką.
- Skrypt: `OPENCLU_ADMIN_PASSWORD=<hasło> python3 platform/scripts/flash/flash.py <env> --ota <adres>`. Skrypt
  aktualizuje także `assets.bin`, gdy się różni.
- Nowy firmware jest **potwierdzany po 60 s poprawnej pracy**. Jeśli w tym czasie openClu ulegnie awarii, samo
  wraca do poprzedniej wersji.
- **Aktualizacja zachowuje dane**: ustawienia, hasła, klucz projektu, pliki projektu, listę modułów i konfigurację
  źródeł. Tylko zmiana tablicy partycji wymaga wgrania przez USB. Skrypt wtedy przenosi dane albo żąda opcji
  `--move-storage`.
- Przed większą zmianą zrób **kopię ustawień** (Serwis → Kopia ustawień → „Pobierz kopię”, plik
  `openclu-config.json`). Kopia zawiera ustawienia i pliki źródeł (płytka, zaciski, MQTT, 1-Wire z korektą,
  magistrale, Modbus). Hasło Wi-Fi, Secret Key i hasło MQTT są w niej jawnym tekstem, a hasło administratora
  tylko jako skrót, więc przechowuj ją bezpiecznie. Kopia **nie zawiera** plików projektu z OM ani listy modułów
  z ich połączeniami. Projekt odtwarza się, wysyłając go ponownie z OM.

### 5.9 Ustawienia fabryczne i zapomniane hasło

- **Ustawienia fabryczne** (Serwis → Ustawienia fabryczne → „Przywróć fabryczne…”) wymagają zalogowania. Kasują
  sieć, hasła (także hasło administratora) i wszystkie ustawienia oraz generują nowy Secret Key. Zostają: klucz
  projektu, pliki projektu, lista modułów i pliki źródeł. Płytka z Wi-Fi startuje potem jako punkt dostępowy.
- **Zapomnianego hasła** nie da się zresetować przez sieć ani na samym urządzeniu. Jedyna droga to ponowne wgranie
  firmware przez USB z opcją `--erase-all`. Kasuje ono ustawienia i wszystkie pliki. Potem urządzenie startuje
  jak nowe: ustawiasz hasło, przywracasz ustawienia z kopii (jeśli ją masz), dodajesz moduły z ich połączeniami
  i wysyłasz projekt ponownie z OM.

### 5.10 Diagnostyka

- **Przegląd** pokazuje stan płytki, sieci, CLU, źródeł i pamięci. Nagłówek podaje stan ogólny („Wszystko
  działa.”, „openClu działa, ale wymaga uwagi.”, „openClu ma usterkę.”), a każda nieprawidłowość (błąd wczytania
  skryptów, brak klucza, odrzucona ramka, awaria źródła) jest raz opisana na liście obok.
- **Dziennik** (Serwis → Dziennik) – bieżący log urządzenia z datą i godziną wpisów. Można wybrać poziom
  („Wszystkie wpisy”, „Bez debugowania”, „Ostrzeżenia i błędy”, „Tylko błędy”), szukać w treści („Szukaj
  w dzienniku…”), wstrzymać dopisywanie nowych wpisów („Wstrzymaj”), zapisać dziennik do pliku („Pobierz”)
  i wyczyścić widok w przeglądarce („Wyczyść”).
- **Zrzut pamięci z awarii** (Serwis) – do pobrania i analizy narzędziem `esp-coredump` z plikiem `firmware.elf`
  tej samej kompilacji. Część jest widoczna tylko wtedy, gdy zrzut istnieje.
- **Autotest** (Serwis → „Uruchom autotest”) – test sprzętu płytki.
- **`GET /health/live`** – `200 {"status":"ok"}`, bez logowania. Nadaje się do prostego monitorowania.
- **`GET /health/ready`** – `200` ze stanem `ready` albo `degraded`, albo `503` ze stanem `not-ready`. Pole
  `reason` podaje przyczynę. Brak hasła administratora to stan `degraded` (odpowiedź 200).
- **`GET /api/status`** – pełny stan w sekcjach (urządzenie, sieć, CLU, pamięć, zadania…).
- Po kilku awariach z rzędu firmware stopniowo wyłącza podsystemy (tryb bezpieczny), aż zostaje sama sieć
  i strona WWW. Widać to w polu `device.safe_mode` odpowiedzi `/api/status`.

---

## 6. Strona WWW

Strona działa bez internetu (także przez punkt dostępowy), na komputerze i telefonie, w motywie jasnym i ciemnym.
Ma cztery zakładki główne: **Przegląd, Moduły, Źródła, Ustawienia**, oraz grupę „Ustawienia i diagnostyka” (na
telefonie „Więcej”): **Płytka, Powiadomienia, Ekran, Pamięć** (na szerokim ekranie „Zasoby”), **Serwis**. Zakładka
jest częścią adresu, np. `http://192.0.2.50/#modules`. Płytka bez ekranu nie ma zakładki Ekran, a obraz bez
powiadomień (KC868-A8) zakładki Powiadomienia.

W obrazie „moduł TF-Bus” nie ma zakładek Moduły, Źródła i Płytka. Zostają Przegląd, Ustawienia, Powiadomienia, Ekran
(na płytce z ekranem), Pamięć i Serwis. Obraz bramki alarmowej nie ma zakładek Moduły i Źródła, a ma zakładkę Alarm
(rozdz. 6.9).

W nagłówku zawsze widać stan dostępu i jeden przycisk: „Zaloguj się” albo „Wyloguj”. Motyw strony (jasny, ciemny
albo zgodny z systemem) przełącza przycisk w nagłówku.

### 6.1 Przegląd (`#status`)

![Przegląd – strona główna openClu](img/ok-status-1280.png)
![Przegląd na telefonie](img/ok-status-390.png)

Na górze jest blok stanu z ostrzeżeniami i błędami. Na płytce z ekranem są w nim też przyciski „Włącz ekran”,
„Wygaś ekran” i „Uśpij openClu…”. Niżej są karty:

- **Urządzenie** – płytka, wersja firmware, czas pracy, zegar,
- procesor, sieć (adres, siła sygnału, punkt dostępowy), RAM i PSRAM,
- **CLU** – faza, numer seryjny, adres CLU, tryb adresu, stan Lua,
- moduł TF-Bus (tylko w obrazie „moduł TF-Bus”),
- stan źródeł i ich błędy, sprzęt, zadania.

![Przegląd z błędami](img/faults-stub-status-1280.png)

Gdy działa punkt dostępowy (pierwsze uruchomienie albo brak sieci), strona pokazuje ostrzeżenie „openClu nie jest
w sieci Wi-Fi” z przyciskiem **Wybierz sieć**. Dopóki nie wyślesz projektu z OM, pokazuje też brak skryptów Lua.

![Przegląd w trybie punktu dostępowego](img/ap-status-1280.png)
![Przegląd w trybie punktu dostępowego na telefonie](img/ap-status-390.png)

![Przegląd w motywie ciemnym](img/ok-status-1280-dark.png)

### 6.2 Moduły (`#modules`)

![Moduły – lista modułów na magistrali](img/ok-modules-1280.png)
![Moduły na telefonie](img/ok-modules-390.png)

„Moduły na magistrali wirtualnego CLU”: lista symulowanych modułów TF-Bus z typem, numerem seryjnym i portami. Tu
dodaje się, usuwa i nazywa moduły oraz łączy ich porty ze źródłami. Porty mają nazwy jak w OM („DOUT 1”), a przy
każdym widać bieżący stan. Moduł wbudowany jest pokazany jako karta „Moduł wbudowany płytki” ze znacznikiem
„wbudowany”; jego podłączone porty są tabelą z kolumnami „Element CLU”, „Stan”, „Nazwa w projekcie”, odnośnikiem
„Źródło” i „Pin płytki”.
Moduł-hub ma linię „Termometry: n z 20” z odnośnikiem „Termometry →” do zakładki Źródła.

![Moduły na płytce KC868-A2v3 z modułem wbudowanym](img/kc868-a2v3-modules-1280.png)

### 6.3 Źródła (`#plugins`)

![Źródła – zaciski i kanały](img/ok-plugins-1280.png)
![Źródła na telefonie](img/ok-plugins-390.png)

Skąd porty modułów biorą sygnał. Części: „Zaciski płytki” (piny ESP32, wejścia i wyjścia płytki, ekspandery),
„Termometry 1-Wire i symulowane z MQTT”, „MQTT – kanały” i „Modbus – kanały”. Każdy wiersz pokazuje bieżący stan, błędy i port, do
którego jest podłączony. Wolne zaciski są zwinięte pod „Wolne zaciski”. Odnośnik „Magistrale i piny – strona
Płytka →” prowadzi do ustawień magistral. Opis pracy: rozdz. 5.6.

Wyjście po starcie jest wyłączone, a potem jego stan ustawia projekt Lua.

### 6.4 Ustawienia (`#settings`)

![Ustawienia](img/ok-settings-1280.png)
![Ustawienia na telefonie](img/ok-settings-390.png)

Grupy ustawień są podzakładkami: Sieć, Zasilanie, Procesor, CLU, MQTT, Bramka alarmowa, Moduł TF-Bus i Dostęp.
Naraz widać jedną grupę, a podzakładki grup, których płytka nie ma, są ukryte. Adres zawiera grupę, np.
`#settings/mqtt`. Kropka na podzakładce oznacza niezapisane zmiany tej grupy; przycisk „Zapisz” zapisuje wszystkie
grupy naraz. Gdy zapis odrzuci pole z innej grupy, strona otwiera tę grupę i ustawia w niej fokus.

Zapisane hasła nigdy nie są pokazywane. Strona informuje tylko, że są ustawione. Ustawienia oznaczone „po
restarcie” działają po ponownym uruchomieniu.

**Sieć**

| Ustawienie | Co robi |
|---|---|
| Nazwa w sieci | Nazwa zgłaszana routerowi przez DHCP, domyślnie `openclu`. |
| Łącze sieciowe | Którym łączem openClu pracuje: „Ethernet”, „Wi-Fi” albo „Automatycznie” (Ethernet, jeśli połączy się w ciągu 5 s od startu, inaczej Wi-Fi). Do wyboru są tylko łącza, które płytka ma. |
| Sieć Wi-Fi, Hasło sieci | Sieć, z którą openClu się łączy. „Szukaj” pokazuje sieci w zasięgu. „Sieć otwarta, bez hasła” wyłącza pole hasła. |
| Punkt dostępowy | Kiedy openClu włącza własny punkt dostępowy konfiguracji: „Gdy brak sieci (po 5 min)”, „Tylko tryb serwisowy” albo „Wyłączony”. Płytki z Ethernetem mają tylko „Tylko tryb serwisowy” i punktu dostępowego nie uruchamiają. |
| Tryb adresu IP | „CLU (adres z Object Managera)” albo „Stały” (rozdz. 5.5). |
| Adres IP, Maska podsieci, Brama domyślna, Serwer DNS 1 i 2 | Dane adresu stałego. |

**Zasilanie** (płytki z ekranem)

| Ustawienie | Co robi |
|---|---|
| Wygaś ekran po | Czas bez dotyku, po którym ekran gaśnie: 10–86 400 s, 0 – nigdy. |
| Usypiaj po wygaszeniu | Włącza usypianie całej płytki. W uśpieniu sieć i strona nie działają. |
| Uśpij po wygaszeniu | Czas od wygaszenia ekranu do uśpienia: 30–604 800 s, 0 – nigdy. |
| Budź openClu co | Co ile zegar budzi uśpioną płytkę: 60–604 800 s, 0 – budzi tylko dotyk. |

**Procesor**

| Ustawienie | Co robi |
|---|---|
| Taktowanie procesora | 80 MHz, 160 MHz, 240 MHz (domyślnie) albo auto (80–240 MHz zależnie od obciążenia). Działa od razu, bez restartu; podpowiedź pod polem pokazuje bieżące taktowanie. Niższe taktowanie zmniejsza pobór prądu i nagrzewanie. Przy wygaszonym ekranie płytka z ekranem przechodzi w tryb auto, a przy ustawieniu 80 MHz zostaje na 80 MHz. Działania przy 80 MHz pod obciążeniem nie zmierzono. |

Strefy czasowej i serwera NTP nie ma w Ustawieniach: ustawia je projekt Object Managera (cechy CLU `TimeZone`
i `NTPServer`) przy wczytaniu skryptów.

**CLU** (nagłówek „Widoczność sterownika w Object Manager”)

![Ustawienia CLU](img/ok-settings-clu-1280.png)

| Ustawienie | Co robi |
|---|---|
| Numer seryjny CLU | Numer, pod którym OM widzi openClu. „Z adresu MAC” pokazuje numer wyliczony z adresu MAC płytki, „Własny” daje pole na numer 1–2 147 483 647. Numer musi być taki sam jak w projekcie OM; po zmianie wyszukaj CLU w OM ponownie. |
| Secret Key | Dokładnie 8 znaków, które wpisujesz w OM przy dodawaniu CLU. Widoczny po zalogowaniu. |
| Tożsamość w Object Managerze | „CLU z modułami” albo „Bramka Modbus” (rozdz. 5.5). Tylko na płytkach, które oferują oba. |

Włącznik korekty termometrów 1-Wire jest w zakładce Źródła (rozdz. 5.6).

**Moduł TF-Bus** (tylko obraz „moduł TF-Bus”)

| Ustawienie | Co robi |
|---|---|
| Typ modułu | Jaki moduł płytka udaje na magistrali prawdziwego CLU. |
| Numer seryjny modułu | Numer, pod którym CLU widzi ten moduł. |
| Prędkość magistrali | Prędkość transmisji TF-Bus. |
| Temperatura (°C), Jasność (%) | Wartości czujników, które moduł zgłasza do CLU. |

**MQTT**

![Ustawienia MQTT](img/ok-settings-mqtt-1280.png)

| Ustawienie | Co robi |
|---|---|
| Łącz z brokerem MQTT | Włącza połączenie z brokerem. |
| Adres brokera, Użytkownik, Hasło | Dane brokera. Adres ma postać `mqtt://host:port`. |
| Prefiks tematów | Wspólny początek wszystkich tematów. Puste pole daje `/cluBridge/<nazwa openClu>`. |
| Identyfikator klienta | Nazwa, pod którą openClu przedstawia się brokerowi. Puste pole daje nazwę openClu. |
| Keepalive | Odstęp sygnału podtrzymania połączenia: 10–3600 s. |
| Brak danych po | Czas bez wiadomości, po którym kanał wejściowy przechodzi w stan „brak danych”, a czujnik 1-Wire z MQTT jest uznany za zgubiony: 0–86 400 s, 0 – nigdy. |
| Lustro wejść | Publikuje stan wejść (DIN, AnalogIN, napięcie modułów) pod prefiksem, w poddrzewie `in/`. |
| Lustro wyjść | Publikuje stan wyjść (DOUT, AnalogOUT) w poddrzewie `out/`. |
| Lustro temperatur, Co ile | Publikuje temperatury czujników 1-Wire w poddrzewie `temp/`, co podany czas (10–3600 s). |

Strona nie oferuje szyfrowania połączenia z brokerem: przyjmuje tylko adresy `mqtt://`. Zapisany wcześniej adres
`mqtts://` strona pokazuje jako `mqtt://` z ostrzeżeniem, a zapis formularza wyłącza TLS. Firmware nadal obsługuje
`mqtts://` ustawiony przez API (rozdz. 7).

Pod prefiksem jest też temat dostępności `status` („online” / „offline”) i domyślne tematy kanałów
`<SN>/<port>/set` oraz `<SN>/<port>/state`.

**Dostęp** – zmiana hasła administratora: „Obecne hasło”, „Nowe hasło”, „Powtórz nowe hasło”, przycisk „Zmień
hasło”.

### 6.5 Płytka (`#board`)

![Płytka – magistrale i piny](img/ok-board-1280.png)

Pojemność płytki, magistrale I2C, RS485 i 1-Wire (dodawanie przyciskami „Dodaj magistralę …”, usuwanie „Usuń
magistralę”), ekspandery („Dodaj ekspander”), piny i ich funkcje oraz skan magistrali I2C („Skanuj ponownie”).

### 6.6 Ekran (`#screen`)

![Ekran – podgląd wyświetlacza (obraz testowy)](img/ok-screen-1280.png)

Tylko na płytkach z ekranem: podgląd obrazu wyświetlacza, zdalny dotyk, „Tryb ekranu” i „Wygląd SmartPanel”.
Opis: rozdz. 5.7.

### 6.7 Pamięć / Zasoby (`#memory`)

![Pamięć i zasoby](img/ok-memory-1280.png)

RAM wewnętrzny, PSRAM, flash, stosy zadań i pamięć zajęta przy starcie. Na szerokim ekranie także obciążenie
procesora. Karty RAM i PSRAM wymieniają 12 największych bloków, mniejsze są zsumowane w wierszu „Pozostałe
zgłoszone (mniejsze)”. Karty „Flash” i „Pamięć zajęta przy starcie” są zwinięte; rozwija je kliknięcie nagłówka.

### 6.8 Serwis (`#system`)

![Serwis](img/ok-system-1280.png)
![Serwis na telefonie](img/ok-system-390.png)

- **Aktualizacja firmware** i **Grafika i czcionki (assets.bin)** – rozdz. 5.8.
- **Kopia ustawień** – „Pobierz kopię” i „Przywróć z pliku…”.
- **Autotest** i **Dziennik** – rozdz. 5.10.
- **Ponowne uruchomienie i reset** – „Uruchom ponownie”, „Przeładuj Lua”, „Zapomnij projekt…”, „Przywróć
  fabryczne…” oraz zrzut pamięci z awarii („Pobierz”, „Usuń”), widoczny tylko wtedy, gdy zrzut istnieje.

### 6.9 Bramka alarmowa (`#alarm`, obraz `gatealarm`, od 1.20.0)

Obraz bramki alarmowej przedstawia się w Object Managerze jako `CLU_GATE_ALARM` i odwzorowuje obiekty Satel na
centralę alarmową beWave, z którą rozmawia przez broker MQTT. Lua, skrypty użytkownika, cechy użytkownika i GATE
`Timer` działają jak w bramce GATE MODBUS. Ten obraz nie ma modułów TF-Bus ani stron „Moduły” i „Źródła”; strona
„Płytka” pokazuje tylko płytkę, piny i limity. Ten obraz sprawdzono dotąd tylko testami automatycznymi, nie
z prawdziwą centralą ani z OM.

1. **Wgranie.** Wgraj obraz z katalogu `bin/gatealarm/<płytka>-n16r8-gatealarm/<wersja>/` (rozdz. 5.2). Obraz
   ma stałą tożsamość: ustawienia `clu_identity` w nim nie ma.
2. **MQTT.** W „Ustawienia” › „MQTT” włącz MQTT i wpisz adres brokera, do którego centrala beWave wysyła swój stan.
3. **Prefiksy i przełączniki.** W „Ustawienia” › „Bramka alarmowa” wpisz prefiks publikacji centrali `<P>` (tematy
   `<P>/system/tx`, `<P>/devices/<id>/tx`, `<P>/alarms/<nazwa>/tx`) i prefiks poleceń `<S>` (tematy `…/rx`).
   Uzbrajanie, rozbrajanie, sterowanie wyjściami i sceny są domyślnie wyłączone; włącz tylko to, czego używasz.
   Polecenia wymagają lokalnego kodu (1–5 cyfr); kod podany w obiekcie Satel musi się z nim zgadzać, inaczej
   `LastError` = 1.
4. **Tabela numerów.** Strona „Alarm” pokazuje połączenie z centralą (nazwa, firmware, MAC, ostatnia wiadomość,
   liczniki), strefy (profile uzbrojenia, Nr 1–32), sceny (Nr 201–256, gdy włączone), wejścia i wyjścia urządzeń
   (Nr = numer urządzenia w centrali, 1–256), problemy i nieobsługiwane obiekty. Obiekty tworzysz w Object
   Managerze: `Satel`, `SatelZone`, `SatelInput`, `SatelOutput`; numer Nr przepisz z tej tabeli. Numer strefy
   i sceny zostaje przy zmianie nazwy w centrali.
5. **Brakujące wpisy.** Obiekt, którego centrala już nie zgłasza, ma znacznik „brakuje” i zachowuje numer, aż
   naciśniesz „Zapomnij” (wymaga logowania).
6. **Inna centrala.** Gdy wiadomości przychodzą z innej centrali niż zapamiętana, obiekty mają `State` = 0
   i `LastError` = 3; przycisk „Potwierdź tę centralę” (wymaga logowania) przyjmuje nową.
7. **Czego nie ma.** Obiekty Jablotron działają tylko jako zaślepki (wartości domyślne, bez skutku) i są
   wypisane jako nieobsługiwane. Nie ma uzbrajania z pominięciem wejść (bypass) ani czasu na wyjście.
8. **Bezpieczeństwo.** Każdy, kto może publikować na brokerze pod `<S>`, może sterować centralą: ogranicz prawa
   na brokerze (ACL) do openClu. Stan bramki (`GET /api/gate-alarm`) jest czytelny bez logowania, jak cała strona
   – z niego widać, czy alarm jest uzbrojony.

### 6.10 Powiadomienia (`#notify`)

![Powiadomienia](img/ok-notify-1280.png)

openClu wysyła komunikaty o swoich usterkach przez broker MQTT, np. do bramki SMS. Wysyła tylko usterki: nie wysyła
komunikatów o starcie, o powrocie do normy ani cyklicznych. Strona działa na płytkach z MQTT poza KC868-A8, a
zmiany na niej wymagają zalogowania. Błąd samej ścieżki powiadomień (broker niedostępny, brak odbiorcy) jest
ostrzeżeniem na tej stronie i na stronie Przegląd, a nie powiadomieniem.

Powiadomienie idzie na temat `<prefiks>/notify`, a odbiorca może odpowiedzieć na `<prefiks>/notify/result`. Obraz
publiczny wysyła tylko ten ogólny format.

Strona ma dwie podzakładki. „Ustawienia”:

| Pole | Co robi |
|---|---|
| Wysyłanie powiadomień | Wyłączone: żadnych powiadomień, także testowych. Usterki dalej widać na stronie Przegląd. |
| Nazwa w powiadomieniu | Nazwa urządzenia w treści, 1–20 znaków; odróżnia wiadomości z kilku openClu. |
| Limit dzienny | Najwięcej powiadomień na dobę ze wszystkich wag razem, 0–100; 0 wyłącza wysyłanie. |
| Długość jak SMS | Najdłuższa treść w segmentach po 160 znaków, 1–5. Usterki, które się nie mieszczą, są zliczone jako „+N innych”. |
| Prefiks tematów MQTT | Początek tematu powiadomień, 1–47 znaków. Broker jest ten sam co w ustawieniach MQTT. |
| Odbiorca | Jeden odbiorca wszystkich powiadomień, także testowego: identyfikator po stronie odbiorcy, 1–32 znaków `a-z 0-9 _ -`, wysyłany w polu „to”. |
| Czeka na odpowiedź odbiorcy | Włączone: openClu czeka do 90 s na odpowiedź na `<prefiks>/notify/result` i pokazuje ją w dzienniku. |

Tabela „Kategorie usterek” daje każdej wadze (Krytyczna, Błąd, Ostrzeżenie) osobne ustawienia: włączenie, jedno okno
dozwolonych godzin (`GG:MM-GG:MM`, `00:00-24:00` to cała doba), czas zbierania usterek w jedną wiadomość, odstęp
przypomnień o trwającej usterce (0 – bez przypomnień) i limit dzienny. Poza oknem powiadomienia czekają na jego
początek. Podzakładka „Kategorie powiadamiania” wymienia wszystkie usterki, które openClu rozpoznaje; każdą można
wyłączyć albo przenieść do innej wagi.

Niżej strona pokazuje kolejkę oczekujących powiadomień, dziennik ostatnich 100 powiadomień i przycisk „Wyślij test”.
Test pomija godziny, zbieranie i przypomnienia, ale wlicza się do limitu dziennego.

---

## 7. API w skrócie

Pełny opis: [api.md](api.md). Zasady:

- odczyty (`GET`) działają bez logowania, z wyjątkiem `GET /api/config/backup` (kopia z sekretami)
  i `GET /api/coredump` (zrzut pamięci), które wymagają sesji,
- zmiany wymagają sesji i nagłówka `X-Requested-With: fetch`; bez sesji, ale z tym nagłówkiem, działają tylko
  `POST /api/screen/wake` (wybudzenie ekranu) i `POST /api/wifi/scan` (nowe skanowanie sieci Wi-Fi),
- odpowiedź błędu ma postać `{"error": "<polski komunikat>", "field": "<pole>"}`.

| Metoda | Ścieżka | Opis |
|---|---|---|
| GET | `/health/live` | żywotność, `{"status":"ok"}` |
| GET | `/health/ready` | gotowość: `ready` / `degraded` / `not-ready` i `reason` |
| GET | `/api/status` | pełny stan w sekcjach |
| GET | `/api/auth` | `{"passwordSet", "loggedIn"}` |
| POST | `/api/setup` | pierwsze ustawienie hasła `{"password"}` |
| POST | `/api/login`, `/api/logout` | logowanie i wylogowanie |
| POST | `/api/password` | zmiana hasła `{"current", "password"}` |
| GET / POST | `/api/config` | ustawienia (bez haseł) / zmiana |
| GET | `/api/config/backup` | kopia ustawień (wymaga sesji) |
| POST | `/api/config/reset` | ustawienia fabryczne i restart |
| GET | `/api/logs?since=<id>` | dziennik przyrostowo |
| GET | `/api/clu/devices`, `/api/clu/ports` | lista modułów i stan portów |
| POST | `/api/clu/restart`, `/api/clu/forget` | przeładowanie skryptów, zapomnienie projektu |
| GET | `/api/board/pins` | piny płytki |
| GET | `/api/memory` | dane strony Pamięć |
| GET | `/api/screen` | obraz ekranu |
| GET | `/api/ws` | WebSocket z bieżącym stanem |
| GET / POST | `/api/notify`, `/api/notify/settings`, `/api/notify/test` | powiadomienia o usterkach: stan, zmiana ustawień, test (nie ma ich w obrazie LITE) |

Przykład:

```
curl http://192.0.2.50/health/ready
```

---

## 8. Najczęstsze pytania i rozwiązywanie problemów

**Nie widzę punktu dostępowego openClu-XXXX.**
Punkt wyłącza się 120 s po ustawieniu hasła i połączeniu z siecią. Jeśli sieć zniknie, punkt włączy się po
5 minutach (ustawienie „Punkt dostępowy”: „Gdy brak sieci (po 5 min)”). Na płytce z ekranem można go włączyć od
razu przyciskiem „Uruchom punkt dostępowy” na ekranie serwisowym. Płytki z Ethernetem (KC868-A2v3, KC868-A8) nie
mają punktu dostępowego.

**Płytka z Ethernetem nie odpowiada pod żadnym adresem.**
Sprawdź, czy w sieci działa serwer DHCP i czy płytka jest na liście urządzeń routera. Bez adresu płytka
z ustawieniami fabrycznymi po 60 s przechodzi w tryb serwisowy i dalej czeka na DHCP.

**OM nie znajduje openClu.**
Sprawdź, czy komputer z OM jest w tej samej podsieci, czy zapora przepuszcza UDP, czy strona Przegląd nie zgłasza
błędu CLU (np. nieważny Secret Key) i czy emulacja działa. Na płytkach z Ethernetem w trybie serwisowym CLU nie
startuje.

**Projekt nie wczytuje się, płytka restartuje się w tryb awaryjny.**
Błąd skryptu kończy się trybem awaryjnym, jak w CLU. Sprawdź dziennik i stronę Przegląd. Częsta przyczyna:
projekt zawiera obiekt klasy, której openClu nie ma (moduł spoza katalogu, rozdz. 3.2). Taki obiekt daje `nil`.

**Moduł w OM ma napięcie 24 V, choć nic nie mierzę.**
To zamierzone (odstępstwa A-4 i A-5). Brak pomiaru nie może wyglądać dla CLU jak awaria.

**Wejście z MQTT reaguje natychmiast, mimo ustawionego `Inertion`.**
Tak działa openClu (odstępstwo A-41). Filtr dotyczy tylko wejść z pinów.

**Nie mogę podłączyć MQTT do modułu na płytce KC868.**
Moduł wbudowany ma stałe połączenia z zaciskami płytki. Na KC868-A2v3 dodaj nowy moduł i podłącz źródło do niego.
Na KC868-A8 zestaw modułów jest zamknięty.

**Na stronie Przegląd „Lista modułów z pliku odrzucona”.**
Plik listy modułów był uszkodzony i openClu działa na liście domyślnej. Następny zapis w zakładce Moduły nadpisze
plik.

**Pliki projektu przepadły po starcie („pliki zresetowane”).**
System plików nie dał się zamontować i został sformatowany. Strona Przegląd pokazuje błąd. Przywróć kopię
ustawień, ustaw moduły i wyślij projekt ponownie z OM.

**Przeglądarka: „Header fields are too long”.**
Usuń ciasteczka dla adresu openClu albo otwórz okno prywatne.

**Po aktualizacji wróciła stara wersja.**
Nowy firmware nie przepracował 60 s bez awarii i openClu wróciło do poprzedniego. Sprawdź dziennik i zrzut
pamięci.

**Zablokowane logowanie.**
Po 5 błędnych hasłach z jednego adresu trzeba odczekać 5 minut.

**Po restarcie openClu muszę logować się od nowa.**
Tak ma być. Sesje kończą się przy każdym restarcie.

**Zapomniałem hasła administratora.**
Reset wymaga środowiska do kompilacji i kabla USB: wgraj firmware ponownie skryptem `flash.py` z opcją
`--erase-all` (rozdz. 5.2 i 5.9). Kasuje to wszystkie ustawienia i pliki. Potem ustawiasz hasło od nowa,
przywracasz kopię ustawień, ustawiasz moduły i wysyłasz projekt ponownie z OM.

### Słowniczek

- **fwApi** – wersja interfejsu firmware modułu TF-Bus. OM rozróżnia po niej warianty tego samego modułu.
- **korutyna** – wątek skryptu Lua, który może się wstrzymać (np. `SYSTEM.Wait`) i wrócić później.
- **Storage** – obiekt wirtualny CLU, który przechowuje wartości trwale (przetrwają restart).
- **cecha** – właściwość obiektu widoczna w OM (np. `Value`, `Inertion`), odczytywana i ustawiana ze skryptów.
- **Inertion** – cecha wejścia DIN: czas filtrowania drgań styków.
- **hub 1-Wire** – moduł, do którego przypisuje się czujniki `ONEW_SENSOR`. openClu bierze ich dane z magistrali
  1-Wire płytki albo z MQTT.
- **źródło** – to, skąd port modułu bierze sygnał: zacisk płytki, kanał ekspandera, termometr, kanał MQTT albo
  Modbus.
- **moduł wbudowany** – moduł na stałe połączony z zaciskami płytki (KC868), bez możliwości zmiany.
- **lustro** – publikowanie przez MQTT bieżącego stanu wejść, wyjść albo temperatur pod wspólnym prefiksem.
- **pin DE** – pin sterujący kierunkiem nadajnika RS485 (nadawanie albo odbiór).
- **tryb serwisowy** – stan płytki z Ethernetem bez adresu: emulacja CLU nie startuje, płytka czeka na DHCP.
- **„Odśwież moduły”** – polecenie OM, po którym CLU ponownie zgłasza listę swoich modułów.

---

## 9. Zgłaszanie błędów

Zgłoszenie powinno zawierać:

- wersję firmware i nazwę środowiska (strona Przegląd, karta „Urządzenie”, albo `GET /api/status`),
- płytkę i rodzaj obrazu (pełny, LITE, moduł TF-Bus),
- opis: co zrobiono, czego oczekiwano, co się stało,
- fragment dziennika (Serwis → Dziennik → „Pobierz”) i odpowiedź `GET /health/ready`,
- przy awarii: zrzut pamięci (Serwis → Zrzut pamięci z awarii) razem z `firmware.elf` tej samej wersji,
- przy problemie z OM: wersję OM i, jeśli to możliwe, uproszczony projekt, który problem odtwarza.

Przed wysłaniem usuń z dziennika i plików dane prywatne: hasła, Secret Key, adresy i nazwy swojej sieci.

Zgłoszenia: zakładka Issues repozytorium <https://github.com/maciejs20/openCluPub/issues>.

---

## 10. Licencja i podziękowania

openClu: PolyForm Noncommercial 1.0.0, autor Maciej Szulc (rozdz. 1). Przy rozpowszechnianiu zachowaj linię
„Required Notice” z pliku [LICENSE](../LICENSE).

Oprogramowanie jest dostarczane „tak jak jest”, bez jakiejkolwiek gwarancji. Autor nie odpowiada za szkody wynikłe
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

„Grenton” jest znakiem towarowym jego właściciela. openClu nie jest z nim związany.
