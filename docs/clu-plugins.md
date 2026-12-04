# Wtyczki: łączenie portów modułów z płytką i siecią

openClu symuluje moduły TF-Bus. Ich wejścia i wyjścia trzeba połączyć ze światem zewnętrznym: z pinem ESP32,
ekspanderem I2C, termometrem 1-Wire, rejestrem urządzenia Modbus albo tematem MQTT. Każde takie źródło obsługuje
osobna **wtyczka** w katalogu `src/plugins/<id>/`. Ten dokument opisuje, jakie wtyczki są w firmware, jak się je
konfiguruje i jak działają.

Opis dla użytkownika jest w [instrukcja.md](instrukcja.md), opis tras HTTP w [api.md](api.md), a piny i limity
płytek w [targets.md](targets.md) i [HARDWARE.md](../HARDWARE.md).

## 1. Pojęcia

W projekcie są dwa rodzaje „wtyczek” i łatwo je pomylić:

- **wtyczka CLU** – klasa albo moduł Grentona widoczny w Object Managerze (DIN, DOUT, Timer, `IO_MODULE_DIN_8`).
  Opisuje je [grenton.md](grenton.md).
- **wtyczka** (w kodzie `plugins`, `plugins::`) – część firmware, która dostarcza **kanały**, czyli źródła i cele
  dla portów modułów. O tych wtyczkach jest ten dokument.

Pozostałe pojęcia:

- **kanał** – jedno wejście albo wyjście wtyczki. Identyfikator ma postać `<wtyczka>/<kanał>`, np. `esp32/gpio6`,
  `mqtt/salon`, `pcf1/p3`, `onewire/28b4c73bb222074a`. Dozwolone znaki to `[a-z0-9-]` i jeden ukośnik.
- **powiązanie** – port modułu (numer seryjny modułu i identyfikator portu, np. `din0`) wskazuje kanał.
- **magistrala** – zasób, który wtyczka zajmuje na płytce: RS485 (UART), 1-Wire albo własna magistrala I2C.

## 2. Wtyczki w firmware

Zestaw wtyczek jest stały. Nie da się ich dodawać ani usuwać na stronie WWW. O tym, które wtyczki są w danym
obrazie, decydują funkcje płytki zapisane w `src/bsp/boards/<płytka>/board_spec.h`.

| Wtyczka | Kanały | Plik konfiguracji | Zadanie | Rozdział |
|---|---|---|---|---|
| `esp32` | piny ESP32: wejście cyfrowe, wyjście cyfrowe, wejście analogowe; kanał podświetlenia | `/plugins/esp32.json` | `cluplug` | 9 |
| `pcf857x` | piny ekspanderów PCF8574, PCF8574A i PCF8575 na magistrali płytki albo własnej | `/plugins/pcf<n>.json`, `/plugins/i2c.json` | `cluplug` | 13 |
| `onewire` | termometry DS18B20, DS1822 i DS18S20 | `/plugins/onewire.json`, `/plugins/onewire-cal.json` | `cluio` | 12 |
| `mqtt` | tematy MQTT jako wejścia i wyjścia; lustro portów i temperatur | `/plugins/mqtt.json`, ustawienia `mqtt_*` | `cluio` | 11 |
| `rs485` | brak własnych kanałów; transport Modbus RTU dla wtyczki `modbus` i obiektów GATE | `/plugins/rs485-<n>.json` | `cluio` | 14 |
| `modbus` | rejestry urządzeń Modbus RTU | `/plugins/modbus.json` | `cluio` | 15 |

Wtyczki `rs485` i `modbus` są tylko w obrazach pełnych płytek z ESP32-S3. Kincony KC868-A8 nie ma nadajnika RS485,
więc nie ma RS485 ani Modbus. Obrazy modułu TF-Bus nie mają wtyczek `mqtt`, `onewire`, `rs485` ani `modbus`.

## 3. Opis płytki

### 3.1 Pliki

```
src/bsp/board.h                              – stałe bsp wyliczone z opisu wybranej płytki
src/bsp/boards/board_select.h                – wybór płytki (flagi OPENCLU_BOARD / OPENCLU_VARIANT)
src/bsp/boards/<płytka>/board_spec.h         – opis płytki: tabela pinów, funkcje, limity, warianty
lib/core/board_spec/                         – typy opisu, wyszukiwanie, validate()
```

- Płytkę wybierają flagi kompilacji środowiska w pliku `board.ini` płytki, np.
  `-DOPENCLU_BOARD=waveshare_s3_lcd43 -DOPENCLU_VARIANT=n16r8`. Bez flagi kompilacja kończy się błędem `#error`.
- Opis płytki ma jedną tabelę wszystkich GPIO (`kPins`). Każdy wpis mówi, do czego pin służy. Stałe używane przez
  `bsp` (`kI2cSda`, `kLcdData[]`, `kTouchInt`…) są wyliczane z tej tabeli po roli (`pin_of(Role::I2cSda)`), a nie
  wpisywane osobno. Sterownik płytki musi więc mieć swoją rolę w tabeli, a pin z rolą nie jest dostępny dla wtyczek.
- Typy są w `lib/core/board_spec/src/board_types.h` (przestrzeń nazw `board_model`). Pin bez roli ma zestaw
  możliwości (`PinCap`, 16 bitów): wejście cyfrowe, wyjście cyfrowe, wejście analogowe, 1-Wire, UART TX i RX, I2C
  oraz znaczniki `kCapNoPull` (brak podciągania) i `kCapActiveLow` (wejście aktywne stanem niskim).
- Opis zawiera też identyfikator płytki (`kSpec.id`), adresy I2C zajęte przez układy płytki (`kI2cReserved`),
  największą liczbę magistral (`bus_max`) i limity (`kLimits`).
- `static_assert` sprawdza przy kompilacji, że pin z rolą nie ma możliwości, że numery GPIO się nie powtarzają
  i że każda rola potrzebna `bsp` ma pin.

### 3.2 Kontrola w czasie pracy

Firmware sprawdza konfigurację wtyczek przy każdym zapisie i przy każdym starcie. Ręcznie zmieniony plik nie
obejdzie blokady:

- pin z rolą albo spoza tabeli: wtyczka nie startuje, błąd widać na stronie Przegląd,
- tryb, którego pin nie obsługuje, jest odrzucany; pin rozruchowy jako wyjście jest odrzucany zawsze,
- plik zawiera pole `board`. Jeśli nie zgadza się z identyfikatorem płytki, wtyczka nie startuje, a strona Przegląd
  pokazuje „konfiguracja z innej płytki”. Na innej płytce `gpio6` to inny pin.

### 3.3 Funkcje płytki

Niektóre piny są zajęte tylko wtedy, gdy działa jakaś funkcja płytki, np. gniazdo microSD. Opis płytki wymienia
takie funkcje razem z ich pinami, trybami i uwagą dla użytkownika.

- W trybie `gpio` piny funkcji są wolne i mają możliwości podane przy funkcji. W każdym innym trybie zajmuje je
  funkcja.
- Na Waveshare Touch-LCD-4.3 funkcja `sd` ma domyślnie tryb `gpio`, bo firmware nie używa karty.
- Tryb jest zapisany w `/plugins/board.json`. Zmiana działa po restarcie openClu, bo zmienia przypisanie pinów do
  sterowników. Restart wykonuje `supervisor::restart_later()`.

### 3.4 Kanał podświetlenia

Podświetlenie ekranu nie jest pinem wtyczki. Wtyczka ESP32 udostępnia kanał `esp32/backlight` (wyjście cyfrowe).
Kanał zgłasza żądanie przez `power_manager::request_backlight()`, a właścicielem linii podświetlenia zostaje
moduł `power`.

Wyjście modułu powiązane z podświetleniem przejmuje ekran. Dopóki port DOUT wskazuje `esp32/backlight`:

- ekran idzie tylko za wartością portu (1 – włączony, 0 – wygaszony); stan jest stosowany od razu po powiązaniu
  i po wczytaniu skryptów Lua,
- wygaszanie po czasie nie działa, a dotyk nie budzi ekranu,
- ręczne „Wygaś ekran” i `POST /api/power` z `screen_off` albo `wake` dostają odpowiedź `inhibited`,
- blokady ekranu (aktualizacja OTA, test dotyku) dalej trzymają go włączonym.

Usunięcie powiązania oddaje ekran openClu: ekran się zapala, a wygaszanie liczy czas od nowa. Logika jest
w `lib/power/power_policy` (`Policy::set_external_backlight`, `backlight_channel_update`).

### 3.5 Skan magistrali I2C

- Skan wykonuje się przy starcie (`bsp::init()`, po uruchomieniu dotyku) i na żądanie ze strony WWW. Przechodzi
  kolejno adresy 0x08–0x77 przez `i2c_bus::probe()`, każdy pod muteksem magistrali. Na pierwszym błędzie
  magistrali innym niż NACK skan się kończy i jest oznaczony jako niepełny.
- Wynik to mapa 128 bitów, czas skanu, znacznik `complete` i numer skanu. Dziennik zawiera pełną listę adresów,
  po 30 w wierszu; dalsze wiersze zaczynają się od `i2c scan (cont.):`.
- Żądanie ze strony tylko ustawia flagę. Skan magistrali płytki wykonuje pętla aplikacji, a skan własnej
  magistrali zadanie `cluplug`. Nigdy nie robi tego handler HTTP. Ponowne żądanie w trakcie skanu nie uruchamia
  drugiego skanu.
- Dla każdego adresu, który odpowiada, firmware ustala właściciela: układ płytki z `kI2cReserved`, ekspander
  wtyczki albo „nieznane urządzenie”. Ekspander, którego adresu nie ma w wyniku, dostaje ostrzeżenie
  „brak odpowiedzi”. Funkcja ustalająca właściciela jest w `lib/plugins/plugins_model`.
- Własne magistrale I2C (rozdz. 13.1) skanuje się tymi samymi trasami z parametrem `?bus=<id>`.
- Strona pokazuje wynik w zakładce „Płytka”. Sąsiednie adresy tego samego właściciela są łączone w zakres.
  Przycisk „Skanuj ponownie” wymaga logowania. Strona odpytuje wynik co 1 s, najwyżej 30 razy, a potem pokazuje
  „Nowy skan nie zakończył się w ciągu 30 s.”

### 3.6 Przykład: Waveshare ESP32-S3-Touch-LCD-4.3

| Zasób | Stan | Do czego się nadaje |
|---|---|---|
| GPIO6 (złącze „Sensor”) | wolny | wejście cyfrowe, wyjście cyfrowe, wejście analogowe (ADC1_CH5), 1-Wire |
| GPIO11/12/13 (gniazdo microSD) | wolne, gdy funkcja microSD ma tryb `gpio` | wejście i wyjście cyfrowe, własna magistrala I2C; podciąganie 10 kΩ na płytce |
| GPIO19/20 (USB-C albo CAN) | nieużywane | pozostają podłączone do nadajnika CAN, nie są dostępne jako GPIO |
| GPIO8/9 (I2C) | magistrala płytki, dzielona z układami dotyku i ekspandera | układy I2C o adresach, których nie zajmuje płytka |
| GPIO15/16 (RS485) | magistrala RS485 płytki (`"uart":"board"`) | nie jako GPIO: złącze ma tylko linie A/B |
| podświetlenie (EXIO2 ekspandera CH422G) | właściciel: `power` | kanał `esp32/backlight` |
| GPIO0 (przycisk BOOT) | zablokowany | to też linia danych ekranu, więc nie da się go odczytać jako wejścia |
| GPIO43/44 (UART0) | konsola i wgrywanie | zablokowane |
| EXIO0, EXIO6, EXIO7 (CH422G) | niepodłączone do złącz | pomijane |
| pozostałe GPIO | ekran RGB, dotyk, piny rozruchowe | zablokowane |

Na tej płytce wtyczka ESP32 ma więc 4 piny (GPIO6 i GPIO11–13) oraz kanał podświetlenia.

Układ CH422G potwierdza każdy adres z zakresów 0x20–0x27 i 0x30–0x3F, czyli wszystkie adresy PCF8574 i PCF8575.
Ekspander PCF857x trzeba więc na tej płytce podłączyć do własnej magistrali I2C, np. na GPIO11/12. Na innych
płytkach ekspander może pracować na magistrali płytki pod adresem, którego płytka nie zajmuje.

## 4. Budowa

### 4.1 Katalogi

```
lib/plugins/plugins_model/   – logika bez sprzętu: kanały, przydział zasobów, walidacja konfiguracji
                               i powiązań, odbicia styku, JSON
lib/plugins/mqtt_model/, mqtt_text/, onewire_model/, modbus_model/ – logika wtyczek bez sprzętu
lib/proto/modbus_rtu/        – ramki i automat transakcji Modbus RTU, rola slave, Modbus TCP
src/plugins/
  plugins.h                  – jedyny nagłówek publiczny modułu
  registry.cpp               – wbudowana wtyczka esp32
  host/                      – zadania, przydział zasobów, pliki konfiguracji, połączenie z modułem grenton
  esp32/, mqtt/, onewire/, pcf857x/, rs485/, modbus/ – wtyczki
src/web/api_plugins.cpp      – trasy /api/plugins*
src/web/api_board.cpp        – trasy /api/board/*
src/web/plugin_json.cpp      – wspólne fragmenty odpowiedzi tras wtyczek i płytki
web/js/plugins.js            – zakładka „Źródła”
web/js/board.js              – zakładka „Płytka”
```

Zależności idą w jedną stronę: `app → plugins → grenton (API publiczne), core, bsp, lib`. Moduł `grenton` nie zna
`plugins`. Wtyczka nie zna LVGL ani Lua. Jest jeden wyjątek: `power` woła `plugins::shutdown()` przed głębokim
snem (rozdz. 7). System plików LittleFS montuje wspólna baza w `platform/`.

### 4.2 Zadania

Wszystkie wtyczki działają w dwóch zadaniach, a nie w osobnym zadaniu na wtyczkę.

| Zadanie | Rdzeń | Priorytet | Okres | Co obsługuje |
|---|---|---|---|---|
| `cluplug` | 0 | 6 (długie prace na priorytecie 1) | `cfg::kCluPlugFastPeriodMs` = 10 ms | piny ESP32, ADC, ekspandery PCF857x, własne magistrale I2C, zapis plików wtyczek, skan I2C |
| `cluio` | 0 | 1 | `cfg::kCluIoPeriodMs` = 20 ms | MQTT, 1-Wire, RS485, Modbus |

- `cluplug` próbkuje każdy pin wejściowy w każdym obiegu, co 10 ms (`pin_sample_ms` w opisie płytki). To wystarcza
  do tłumienia odbić styku przycisku.
- Wtyczki w `cluio` są automatami stanów. Każdy krok jest ograniczony czasem, a długie czekanie (konwersja 1-Wire,
  odpowiedź Modbus) jest stanem „czekam do chwili t”, nie blokadą.
- Oba zadania są zarejestrowane w nadzorcy (`supervisor::register_task()`), w każdym obiegu potwierdzają pracę
  (`feed()`), a przed krokiem każdej wtyczki zapisują etap (`mark()`).
- Stosy obu zadań są w PSRAM (PSRAM jest wymagany na każdej płytce, 1.37.1).
- Klient MQTT (biblioteka esp-mqtt) nie umie pracować krokami i tworzy własne zadanie `mqtt_task` (rozdz. 11.1).

### 4.3 Przepływ danych

```
 zadanie cluplug / cluio            zadanie grenton
 zmiana wejścia  ─► grenton::post_port_input(sn, port, wartość)
                     kolejka FreeRTOS ─► cecha Value obiektu DIN, zdarzenia
 wartość         ─► grenton::post_port_value(…) ─► AnalogIN, ONEW_SENSOR, czujniki SmartPanelu
 sterowanie      ◄─ grenton::port_outputs(migawka) ◄─ zmiana DOUT / AnalogOUT w Lua
```

- `post_port_input()` wstawia zmianę do kolejki FreeRTOS o długości `cfg::kGrentonPortQueueLen` (32) w pamięci
  wewnętrznej. Kolejne zmiany tego samego wejścia cyfrowego, które czekają na odbiór, są scalane do ostatniej
  wartości z licznikiem zboczy, żeby krótkie naciśnięcie nie zginęło. Przepełnienie kolejki jest liczone i widać
  je na stronie Przegląd.
- `port_outputs()`: zadanie `clu` zwiększa licznik przy każdej zmianie wyjścia. Wtyczka porównuje licznik
  i tylko przy zmianie kopiuje migawkę wyjść pod muteksem z limitem czasu. Migawka jest w PSRAM, przydzielona raz.
- Jedynym źródłem wejść modułów są wtyczki. Ekran nie ma przycisków, które udają wejścia.
- Wczytanie skryptów Lua wtyczki rozpoznają po liczniku wczytań (`Snapshot::lua_loads`). Po każdym wczytaniu
  1-Wire, MQTT i Modbus przekazują ostatnie wartości jeszcze raz.

## 5. Przydział zasobów

Logika jest w `lib/plugins/plugins_model` (`resource_alloc.{h,cpp}`, `bus_config.{h,cpp}`). Na wejściu dostaje
opis płytki, tryby funkcji płytki i żądania wszystkich wtyczek: najpierw kanały ESP32, potem magistrale. Wynikiem
jest zgoda z ostrzeżeniami albo błąd ze wskazaniem wtyczki i zasobu (`AllocResult`), ewentualnie lista pinów
w konflikcie (`find_pin_conflicts`). Kontrolę trybu pojedynczego kanału ESP32 robi `check_pin_alloc`.

Rodzaje żądań: pin z przeznaczeniem (wejście, wyjście, wejście analogowe, 1-Wire, UART TX, RX i DE, I2C SDA i SCL,
linia INT ekspandera), jednostka UART albo UART płytki, kontroler I2C, adres I2C na magistrali, para kanałów RMT
(jedna na magistralę 1-Wire). Wyłączona magistrala jest sprawdzana względem płytki, ale niczego nie zajmuje.

| Reguła | Komunikat błędu |
|---|---|
| 1. Pin jest w tabeli płytki. | „GPIO{n} nie jest wyprowadzony na tej płytce” |
| 2. Pin nie ma roli albo należy do funkcji płytki w trybie `gpio`. | „GPIO{n} jest zajęty przez płytkę: {powód}”; „GPIO{n} należy do funkcji płytki „{tytuł}” – przełącz ją na „GPIO”” |
| 3. Pin ma możliwość potrzebną do danego użycia; wejście analogowe tylko tam, gdzie opis płytki je daje (ADC1). | „GPIO{n} nie może być {wejściem / wyjściem / wejściem analogowym / magistralą 1-Wire / linią TX / linią RX / linią I2C}” |
| 4. Pin rozruchowy nie może być wyjściem, linią DE, TX, SDA, SCL ani 1-Wire. Wejście jest dozwolone z ostrzeżeniem `strapping_input`. | „GPIO{n} to pin rozruchowy – nie może być {użycie}” |
| 5. Pin bez podciągania (`kCapNoPull`) nie nadaje się na 1-Wire ani I2C. Wejście cyfrowe dostaje ostrzeżenie `no_pull`. | „GPIO{n} nie ma podciągania – nie nadaje się na {1-Wire / I2C}” |
| 6. Pin ma jednego właściciela; zostaje przy nim wcześniejszy. | „GPIO{n} jest już używany: {właściciel}”; „TX i RX muszą być różnymi pinami”; „SDA i SCL muszą być różnymi pinami” |
| 7. Liczba magistral nie przekracza `bus_max` płytki. UART płytki zajmuje swoją jednostkę. | „najwyżej {max} magistral {RS485 / 1-Wire / I2C} na tej płytce” |
| 8. Jednostka UART ma jednego właściciela; UART0 nie jest dostępny. | „UART{n} jest już używany: {właściciel}” (UART0: „konsola”, jednostka płytki: „RS485 płytki”) |
| 9. Adres I2C nie należy do układu płytki, jest jeden na magistrali i mieści się w zakresie układu: PCF8574 i PCF8575 0x20–0x27, PCF8574A 0x38–0x3F. | „adres 0x{aa} należy do układu płytki: {właściciel}”; „adres 0x{aa} jest zajęty na tej magistrali: {id}”; „{układ} ma adresy 0x20–0x27” albo „0x38–0x3F” |
| 10. Parametry portu szeregowego: jedna z ośmiu prędkości 1200–115200 b/s, parzystość brak / nieparzysta / parzysta (0/1/2), bity stopu 1 / 1,5 / 2 (0/1/2). | „prędkość: 1200–115200 b/s”, „nieznana parzystość”, „nieznana liczba bitów stopu” |
| 11. Liczba aktywnych wejść analogowych nie przekracza liczby pinów ADC1 w tabeli. | „za dużo wejść analogowych: najwyżej {n} na tej płytce” |
| Pin magistrali jest kanałem wtyczki ESP32. | „GPIO{n} jest kanałem wtyczki ESP32 – najpierw ustaw ten kanał na „wyłączony”” (odpowiedź 409) |

Dodatkowe komunikaty: „nie ma UART{n} na tej płytce”, „najwyżej {n} ekspanderów na tej płytce” oraz teksty
formatu listy magistral z `bus_error_text()`.

Zasady:

- Wtyczka ESP32 pokazuje jako kanały tylko piny bez roli, których nie zajęła inna wtyczka. Pin innej wtyczki
  jest widoczny jako zajęty (np. „pin jest magistralą 1-Wire”) i nie da się go wybrać.
- Konflikt przy zapisie: dotychczasowy właściciel zostaje, a nowy zapis jest odrzucany z komunikatem. Konflikt
  przy starcie z plików: obie wtyczki tracą zasób, a konflikt widać na stronie Przegląd (`/api/status` →
  `board_resources`). Firmware niczego nie zgaduje.
- Zmiana właściciela w czasie pracy przebiega zawsze tak: stara wtyczka zatrzymuje się (wyjście przechodzi
  w stan wyłączony), zasób jest zwalniany, przydzielany i startuje nowa wtyczka.
- Magistrala I2C płytki jest wspólna i chroniona muteksem z limitem czasu. Własna magistrala zajmuje dwa wolne
  piny i kontroler I2C, ma własny muteks i wszystkie adresy wolne.
- `PUT /api/board/buses` przyjmuje każdą listę magistral, która mieści się w `bus_max` płytki.

## 6. Powiązania

### 6.1 Jedno miejsce zapisu

Powiązanie jest zapisane w liście modułów (`devices.json`), w polu `target` portu. Konfiguracja wtyczki trzyma
tylko ustawienia kanałów (tryb, podciąganie, temat MQTT…). Dzięki temu:

- nie ma dwóch list do uzgadniania,
- port wejściowy ma z definicji jedno źródło,
- zmiana numeru seryjnego modułu zabiera powiązania ze sobą, bo są wewnątrz wpisu modułu,
- moduł `grenton` nie musi znać `plugins`. Wartość `esp32/gpio6` jest dla niego tekstem o sprawdzonej składni.
  Czy kanał istnieje i czy pasuje rodzajem, sprawdza `plugins`.

| `target` | Wejście | Wyjście |
|---|---|---|
| pusty | brak źródła | brak odbiorcy |
| `<wtyczka>/<kanał>`, np. `esp32/gpio6` | wartość z kanału | sterowanie kanałem |

Pole ma najwyżej 33 znaki (`grenton_devices::kTargetMax`): 16 na wtyczkę, ukośnik i 16 na kanał. Tekst bez
ukośnika albo ze znakiem spoza `[a-z0-9-/]` jest odrzucany.

### 6.2 Zgodność rodzajów

| Rodzaj kanału | Port modułu |
|---|---|
| wejście cyfrowe (`DigitalIn`) | wejście DIN |
| wyjście cyfrowe (`DigitalOut`) | wyjście DOUT |
| wartość wejściowa (`ValueIn`) | wejście DIN przez próg z histerezą albo port wartości |
| wartość wyjściowa (`ValueOut`) | wyjście DOUT albo port wartości |
| napięcie (`AnalogValue`: kanał ESP32 `ain` z `"value": true`) | tylko port wartości AnalogIN modułu `ANALOG_DIN`, po sprawdzeniu zakresu |

- Kanał analogowy powiązany z wejściem cyfrowym dostaje próg i histerezę jako opcje kanału i daje 0 albo 1.
- Jedno wyjście modułu ma najwyżej jeden kanał.
- Powiązanie z kanałem, którego nie ma albo który jest wyłączony, nie jest kasowane po cichu. Port nie działa,
  a strona Przegląd i zakładki „Źródła” i „Moduły” pokazują ostrzeżenie. Kody problemów: `unknown_channel`,
  `channel_disabled`, `kind_mismatch`, `range_mismatch`.
- Lista modułów ma numer wersji `rev`. Zapis z nieaktualnym `rev` dostaje odpowiedź 409 i komunikat „Lista
  modułów zmieniła się – odśwież”. Dwie karty przeglądarki nie nadpiszą sobie zmian.
- Na stronie WWW porty mają nazwy z drzewa projektu Object Managera (np. `x100000003_DIN_01`), jeśli openClu je
  zna. Identyfikator `din0` zostaje tylko w pliku i w API.

## 7. Poziomy wyjść

Kanał wyjściowy zachowuje się jak wyjście modułu TF-Bus `IO_MODULE_DIN_8` sterowanego przez CLU. Nie ma wartości
bezpiecznej. Plik, który zawiera jeszcze dawną opcję `safe`, wczytuje się bez błędu, a klucz znika przy następnym
zapisie.

| Zdarzenie | Kanały wyjściowe |
|---|---|
| włączenie zasilania, restart ESP32 (watchdog, OTA, zmiana ustawień, `killme`) | **wyłączone**: piny przechodzą w stan wyłączony przy starcie zadania `cluplug`; wcześniej są wejściami bez podciągania |
| ponowne wczytanie Lua, `req_reset`, wysłanie projektu | openClu sam nic nie zapisuje, poziomy zostają na czas wczytywania. Potem **każdy** zapis cechy Value obiektu DOUT trafia do kanału, także gdy wartość się nie zmieniła (`OnInit` z `set(0, 0)` wyłącza wyjście, tak jak w CLU) |
| zatrzymanie Grentona (tryb awaryjny), utrata CLU | **bez zmian**: nic nie jest zapisywane |
| zmiana konfiguracji kanału (tryb, odwrócenie, pin, właściciel pinu) | zmieniony kanał się wyłącza, pozostałe trzymają poziom |
| kanał wyjściowy, którego nie wskazuje żaden port DOUT | wyłączony |
| głęboki sen | poziom utrzymany |

Uzasadnienie. Moduł `IO_MODULE_DIN_8` po starcie ma wszystkie wyjścia wyłączone, trzyma stan wyjść, gdy CLU znika
i gdy wraca, a stan ma tylko w pamięci RAM. CLU po wysłaniu projektu albo `req_reset` uruchamia się ponownie
i czeka na moduły, zanim wystartuje Lua. Wygenerowany przez Object Managera `OnInit` zapisuje wtedy każde wyjście
(`DOUxxx:set(0, 0)`), a CLU wysyła rozkaz przy każdym zapisie, także gdy wartość jest ta sama. Po ponownym
połączeniu modułu CLU nie zapisuje wyjść, tylko odczytuje ich stan z modułu.

Różnica, która zostaje: w oryginale moduł, który w chwili `OnInit` nie ma jeszcze adresu na magistrali, gubi
ramkę i trzyma wyjście. Moduły openClu są zawsze obecne, więc ich wyjścia zawsze idą za `OnInit`.

Głęboki sen: `plugins::shutdown()`, wołane przez `power` z limitem czasu, włącza podtrzymanie pinów wyjściowych
(`gpio_hold_en` i `gpio_deep_sleep_hold_en`). Po wybudzeniu `cluplug` ustawia ten sam poziom i dopiero wtedy
zwalnia podtrzymanie, więc wyjście nie mignie. Kanał podświetlenia nie jest podtrzymywany, bo w głębokim śnie
ekran jest wyłączony.

Decyzje są w `lib/plugins/plugins_model/src/output_policy.h`, a stosuje je `src/plugins/esp32/esp32_plugin.cpp`.

## 8. Pliki, kopia ustawień i pamięć

- Konfiguracja leży w katalogu `/plugins/` na LittleFS, każda wtyczka i magistrala w osobnym pliku. Błąd w jednym
  pliku nie wyłącza pozostałych. Plik zawiera pola `type`, `name`, `schema` i `board`.
- Zapis robi zadanie `cluplug`, nigdy handler HTTP. Handler sprawdza treść żądania logiką z `lib/`, przekazuje
  zadanie i czeka na wynik z limitem czasu.
- Kopia ustawień (`/api/config/backup`) zawiera pliki `board.json`, `esp32.json`, `mqtt.json`, `onewire.json`,
  `onewire-cal.json`, `i2c.json`, `rs485-<n>.json`, `pcf<n>.json` i `modbus.json`, razem z sekretami.
  Przywracanie sprawdza je tą samą logiką co zapis ze strony WWW. Plik z inną płytką w polu `board` jest
  odrzucany z komunikatem. Certyfikat CA brokera MQTT nie jest częścią kopii.
- Hasło MQTT jest sekretem ustawień. API zwraca tylko znacznik `mqtt_pass_set`.
- Dokumenty JSON i bufory stanu są w PSRAM i przydzielone raz przy starcie.

## 9. Wtyczka ESP32

Wbudowana wtyczka `esp32` istnieje zawsze, także bez pliku. Wtedy ma konfigurację domyślną z wyłączonymi pinami.

### 9.1 Plik i tryby kanałów

`/plugins/esp32.json`:

```json
{"type":"esp32","name":"…","schema":1,"board":"…","debounce_default_ms":0,"channels":{"gpio6":{"mode":"din"}}}
```

Klucz `debounce_default_ms` jest znacznikiem. Plik bez niego przechodzi przy wczytaniu jednorazową zmianę:
czas tłumienia odbić 20 ms staje się 0.

| Tryb w pliku | Nazwa na stronie | Rodzaj w API | Wiąże się z | Opcje |
|---|---|---|---|---|
| `off` | wyłączony | – | – | – |
| `din` | wejście cyfrowe | `din` | wejściem DIN modułów `IO_MODULE_DIN_8` i `DIGITAL_INPUT_MINI_FM` | `invert`, `pullup`, `debounce_ms` |
| `dout` | wyjście cyfrowe | `dout` | wyjściem DOUT | – |
| `ain` z `"value": false` | wejście analogowe – próg | `ain` | wejściem DIN (próg z histerezą na surowym odczycie 12-bitowym) | `low`, `high` |
| `ain` z `"value": true` | wejście analogowe – napięcie | `value` | portem AnalogIN `ain0`–`ain5` (AIN1–AIN6) modułu `ANALOG_DIN` | `scale_mv` |

Tryb „wejście analogowe – napięcie” jest dostępny na płytce z funkcją `adc_value`.

| Opcja | Typ | Zakres | Domyślnie | Tryb |
|---|---|---|---|---|
| `invert` | bool | – | `false` | `din` |
| `pullup` | bool | – | `true` | `din` |
| `debounce_ms` | liczba całkowita | 0–1000 | 0 | `din` |
| `low` | liczba całkowita | 0–4095 | 1000 | `ain` – próg |
| `high` | liczba całkowita | 0–4095, większe od `low` | 3000 | `ain` – próg |
| `value` | bool | – | `false` | `ain` |
| `scale_mv` | liczba całkowita | 0–30000; 0 = napięcie na samym pinie | pełna skala pinu z opisu płytki (`ain_full_scale_mv`) | `ain` – napięcie |

Kanałami są pierwsze wolne piny tabeli, najwyżej tyle, ile wynosi limit `esp32_channels` płytki: 8 na płytkach
Waveshare i DevKitC, 12 na KC868-A2v3, 6 na KC868-A8.

### 9.2 Kanał napięcia

Co 101 ms (siatka czasu modułu `ANALOG_DIN`) wtyczka wykonuje jeden odczyt `analogRead()` (ADC1, tłumienie 12 dB,
12 bitów) i stosuje kalibrację ESP-IDF: dopasowanie krzywą na ESP32-S3, prostą na ESP32. Dalej:

```
napięcie na zacisku [mV] = napięcie ADC [mV] × scale_mv / 3300
raw10 = ogranicz(podłoga(mV / 10 × 1024 / skala), 0, 1023)
v     = raw10 × skala / 1024          (skala 1001 dla AIN1–4, 501 dla AIN5–6)
```

Potem wartość przechodzi przez tablicę kalibracji modułu. Jednostką jest 0,01 V. Każda próbka trafia do obiektu
AnalogIN; czułością zmian zajmuje się obiekt po stronie CLU. Port AIN7 (`ain6`, napięcie zasilania) nigdy nie
przyjmuje kanału.

Reguła zakresu: zakres kanału R (`scale_mv` albo 3300 mV) jest porównywany z pełną skalą portu F (10050 albo
5050 mV). Gdy R > F albo 2·R < F, powiązanie dostaje problem `range_mismatch` (na stronie Przegląd „Zakres wejścia
analogowego”). Powiązanie z każdym innym portem to `kind_mismatch`. Kanał napięcia liczy się do limitu wejść
analogowych z reguły 11. Odstępstwo od CLU: A-57 w [odstepstwa.md](odstepstwa.md).

### 9.3 Wejścia aktywne stanem niskim i powiązania stałe

- Pin ze znacznikiem `kCapActiveLow` daje stan niski, gdy wejście jest aktywne. Tak działają wejścia z transoptorem
  zwierane do masy, np. DI1 i DI2 na KC868-A2v3. Tabela pinów na stronie pokazuje taki pin jako „aktywne niskim”,
  a konfiguracja fabryczna ustawia na nim `invert` = `true`, więc zwarty styk daje 1.
- Powiązania stałe płytki (`FixedBinding::locked`, na KC868-A2v3: K1, K2, DI1, DI2): kanał zostaje wyjściem albo
  wejściem z fabrycznymi `invert`, `pullup` i `debounce_ms`. Zapis ze strony albo przywrócenie kopii z innymi
  wartościami jest odrzucane komunikatem „kanał jest na stałe podpięty do modułu płytki – nie można zmienić jego
  ustawień”. Ręcznie zmieniony plik jest poprawiany przy starcie. Więcej w [fixed-board-io.md](fixed-board-io.md).

## 10. Strona WWW i API

### 10.1 Zakładki

- **„Źródła”** (`#plugins`) – jedna tabela zacisków płytki (piny ESP32, wejścia i wyjścia płytki, ekspandery
  użytkownika) oraz części „Termometry”, „MQTT” i „Modbus”. Tryb, opcje i powiązanie zmienia się akcją w wierszu;
  port modułu wybiera się w oknie „Podłącz”. Stan kanałów strona pobiera z `GET /api/plugins/state`.
- **„Płytka”** – magistrale (I2C, RS485, 1-Wire), piny i ich role, funkcje płytki, skan I2C, limity płytki.
- **„Moduły”** – lista modułów. Przy module-hubie 1-Wire jest wiersz „Termometry 1-Wire: n z 20” z odnośnikiem do
  zakładki „Źródła”.
- **„Status”** – stan wtyczek i lista nieprawidłowości: wtyczka nie wystartowała (plik, konflikt zasobów, pin
  zablokowany, inna płytka), powiązanie z nieistniejącym albo wyłączonym kanałem, niezgodny rodzaj, błędy
  wejścia/wyjścia (I2C, 1-Wire, sieć) z licznikiem, przepełnienie kolejki wejść.

Przy tożsamości `CLU_GATE_MODBUS` strona ukrywa część „Modbus” (rozdz. 15).

### 10.2 Trasy

| Metoda | Ścieżka | Opis |
|---|---|---|
| GET | `/api/plugins` | lista wtyczek ze stanem |
| GET, PUT 🔒 | `/api/plugins/config?id=…` | konfiguracja wtyczki; zapis po walidacji, wykonuje go zadanie `cluplug` |
| GET | `/api/plugins/state` | stan wszystkich kanałów |
| GET, PUT 🔒 | `/api/board/pins` | tabela pinów płytki i tryby funkcji płytki; zmiana trybu restartuje openClu |
| PUT 🔒 | `/api/board/buses` | lista magistral i ekspanderów |
| GET | `/api/board/i2c[?bus=<id>]` | wynik ostatniego skanu magistrali I2C |
| POST 🔒 | `/api/board/i2c/scan[?bus=<id>]` | żądanie nowego skanu |
| GET, PUT 🔒 | `/api/clu/devices` | lista modułów z powiązaniami i numerem `rev` |
| POST 🔒 | `/api/plugins/onewire/scan` | skan magistral 1-Wire |
| GET | `/api/plugins/onewire/sensors`, `/api/plugins/onewire/check` | kandydaci na czujniki, kontrola identyfikatora |
| GET, PUT 🔒 | `/api/plugins/onewire/calibration` | korekta termometrów |
| PUT 🔒 | `/api/plugins/mqtt/ca` | certyfikat CA brokera (płytki z `mqtt_tls`) |
| POST 🔒 | `/api/plugins/mqtt/listen` | podsłuch tematu MQTT |

Pełny opis pól jest w [api.md](api.md). Stan wtyczek jest też w `/api/status` (pole `plugins`) i wpływa na
`/health/ready`: wtyczka, która nie wystartowała, daje stan `degraded`.

## 11. MQTT

### 11.1 Budowa

- Wtyczka `mqtt` jest wbudowana i włącza się ją w ustawieniach. Jej krok działa w zadaniu `cluio`.
- Klientem jest biblioteka esp-mqtt z ESP-IDF. `esp_mqtt_client_start()` tworzy własne zadanie `mqtt_task`
  (priorytet 1; stos z tabeli stosów płytki: 6 KB na płytkach S3, 4 KB na KC868-A8). Zadanie łączy się, wznawia
  połączenie i obsługuje TLS. Jego procedura obsługi zdarzeń tylko kopiuje zdarzenie do kolejki
  (`cfg::kMqttEventQueueLen`), a `cluio` odbiera z niej najwyżej `cfg::kMqttEventsPerLoop` (8) zdarzeń na obieg.
- Wszystkie wiadomości (wyjścia, lustro, temperatury, stan `online`) wysyła do brokera samo zadanie `cluio`
  funkcją `esp_mqtt_client_publish`. Budżet jednego obiegu to `cfg::kMqttSendPerLoop` = 8 wiadomości w ciągu
  `cfg::kMqttSendLoopMs` = 40 ms: najpierw kanały wyjściowe, potem lustro i temperatury. Zmiana wychodzi więc
  w ciągu jednego obiegu 20 ms. Wysyłka czeka tylko przy aktywnym połączeniu i najwyżej
  `cfg::kMqttNetworkTimeoutMs` (4 s) na pełnym gnieździe. W kolejce nadawczej klienta zostają tylko wiadomości
  stanu z QoS 1, do potwierdzenia.
- Subskrypcje: najwyżej `cfg::kMqttSubscribesPerStep` = 4 wywołania subskrypcji albo jej cofnięcia na obieg.
- Pliki: `src/plugins/mqtt/` (`mqtt_plugin.cpp`, `mqtt_client.cpp`, `mqtt_files.cpp`),
  `src/plugins/host/cluio.cpp`, `src/web/api_mqtt.cpp`, `web/js/mqtt.js`. Logika bez sprzętu:
  `lib/plugins/mqtt_model` (plik kanałów, dekodowanie wartości, limity czasu, decyzja o wysyłce, cykl życia
  klienta, przyczyny błędów, powiązania) i `lib/plugins/mqtt_text` (URL, tematy, prefiks, identyfikator klienta,
  ścieżka pola, tekst certyfikatu). Testy: `test_mqtt_model`, `test_mqtt_inspect`, `test_settings`.

- GATE ALARM image (1.20.0, design notes 6.4): only the broker session is built
  (`mqtt_session.cpp`, `mqtt_client.cpp`) with the alarm gateway (`mqtt_gate.cpp`); module channels, mirrors,
  temperatures, the channel and CA files and their web API (`mqtt_plugin.cpp`, `mqtt_mirror.cpp`, `mqtt_files.cpp`,
  `src/web/api_mqtt.cpp`, feature entry `mqtt_channels`) are not linked. The availability topic
  `<mqtt_prefix>/status` (`online`, last will `offline`) stays. Received messages go from the client task straight
  into the latest-state slot store (data sink of the client) instead of the event queue; the queue carries only
  connect, disconnect and error (`cfg::kMqttGateEventQueueLen` 4). TLS is off in that image.

### 11.2 Ustawienia brokera

| Ustawienie | Zakres | Domyślnie |
|---|---|---|
| `mqtt_enabled` | bool | wyłączone |
| `mqtt_url` | `mqtt://host:port` albo `mqtts://host:port`, do 96 znaków | – |
| `mqtt_user` | do 48 znaków | – |
| `mqtt_pass` | do 64 znaków; API zwraca tylko `mqtt_pass_set` | – |
| `mqtt_prefix` | do 64 znaków, może zaczynać się od `/` | pusty = `/cluBridge/<nazwa hosta>` |
| `mqtt_client_id` | do 32 znaków | pusty = nazwa hosta |
| `mqtt_keepalive_s` | 10–3600 | 60 |
| `mqtt_tls_verify` | `bundle`, `ca`, `none` | `bundle` |
| `mqtt_timeout_s` | 0–86400; 0 = nigdy | 240 |
| `mqtt_mirror_inputs`, `mqtt_mirror_outputs`, `mqtt_temps_enabled` | bool | wyłączone |
| `mqtt_temps_period_s` | 10–3600 | 60 |

- Zmiana ustawień brokera albo nazwy hosta (gdy od niej zależy prefiks lub identyfikator klienta) uruchamia
  klienta ponownie.
- Klient startuje, gdy MQTT jest włączone, ustawienia są poprawne i openClu ma łącze z siecią
  (`net::status().uplink_up`: Wi-Fi albo Ethernet).
- Przed startem sprawdzana jest wolna pamięć wewnętrzna: `cfg::kMqttStartFreeBytes` (32 KB na płytkach S3,
  50 KB na KC868-A8). Gdy jest jej mniej, sesja nie startuje, a `last_error` ma wartość `low_memory`.
- Nieudany start i kontrola pamięci są powtarzane co `cfg::kMqttReconnectMs` (5 s).
- Jeśli w zapisanych ustawieniach albo w kopii jest dawny temat bazowy temperatur `mqtt_temps_base`, zostaje on
  przy wczytaniu włączony do prefiksu.

TLS (`mqtts://`):

- `bundle` – serwer jest sprawdzany pakietem certyfikatów ESP-IDF,
- `ca` – własny certyfikat PEM z pliku `/plugins/mqtt-ca.pem`, wysyłany przez `PUT /api/plugins/mqtt/ca`,
- `none` – bez sprawdzania; strona Przegląd pokazuje ostrzeżenie.

Na obrazie bez funkcji `mqtt_tls` (bramka alarmowa, moduł TF-Bus) adres `mqtts://` jest odrzucany. Przed pierwszym połączeniem TLS
biblioteka mbedTLS jest przełączana na przydział pamięci najpierw z PSRAM.

### 11.3 Kanały

Plik `/plugins/mqtt.json` zapisuje `cluplug`, a czyta `cluio`. Pola kanału:

| Pole | Wartości |
|---|---|
| `id` | `[a-z0-9-]`, do 16 znaków |
| `name` | nazwa wyświetlana, do 32 bajtów |
| `dir` | `in` (wejście) albo `out` (wyjście) |
| `type` | `auto`, `binary`, `temperature`, `light`, `analog`, `number` |
| `topic` | własny temat, do 96 znaków; pusty = temat domyślny |
| `field` | ścieżka pola JSON, do 32 znaków; pusta = cała treść wiadomości |
| `paused` | wstrzymanie kanału |

Limity: 16 kanałów na płytkach S3, 4 na KC868-A8; plik do 8192 B, na KC868-A8 do 2048 B; treść wiadomości do
256 B.

- Port modułu wskazuje kanał wartością `mqtt/<id>`. Kanał wejściowy zasila wejście DIN albo port wartości
  (AnalogIN, `ONEW_SENSOR`, porty `temp` i `light` SmartPanelu). Kanał wyjściowy czyta DOUT albo AnalogOUT.
  Port napięcia zasilania niczego nie przyjmuje.
- Temat domyślny składa się z prefiksu, numeru seryjnego modułu i identyfikatora portu:
  `<prefiks>/<SN>/<port>/set` dla wejścia, `<prefiks>/<SN>/<port>/state` dla wyjścia.
- Typ kanału zawęża porty, które do niego pasują (`mqtt_model::type_fits`). Port, który wskazuje niepasujący
  kanał, dostaje problem `kind_mismatch` widoczny przy kanale.
- Zapisany plik jest stosowany według identyfikatorów kanałów (`mqtt_model::config_diff`). Kanały bez zmian
  trzymają stan. Zmienione, nowe i usunięte startują od nowa i zmieniają subskrypcje. Klienta restartują tylko
  ustawienia brokera i certyfikat CA.

### 11.4 Wartości

Wejście (`mqtt_model::decode_payload`):

- wartość binarna: `0`, `1`, `false`, `true` jako tekst, wartość logiczna JSON albo liczba JSON 0/1,
- liczba dla portu wartości musi mieścić się w zakresie portu,
- treść może kończyć się spacjami albo znakiem końca wiersza (`33\n`); liczba szesnastkowa (`0x10`) jest
  odrzucana,
- odrzucona wiadomość jest liczona (`decode_errors`, przy kanale `errors`) i niczego nie zmienia.

Wejście DIN dostaje wartość tylko przy zmianie. Port wartości dostaje każdą wiadomość: AnalogIN w 1/100 V,
termometr w 1/10 °C, czujniki SmartPanelu bezpośrednio. Po czasie `mqtt_timeout_s` bez poprawnej wiadomości kanał
ma stan „brak danych”, a port wartości znów jest oznaczony jako bez danych (Lua trzyma ostatnią wartość). Po
wczytaniu Lua ostatnie wartości są przekazywane ponownie.

Wyjście: `0` albo `1` dla DOUT, napięcie w woltach z najwyżej dwoma miejscami po przecinku dla AnalogOUT. Wtyczka
publikuje przy zmianie, gdy jest połączenie i Lua jest wczytana, oraz wszystkie wyjścia po połączeniu i po
wczytaniu Lua. Ze ścieżką pola wartość jest pakowana w obiekty JSON, po jednym na każdą nazwę ścieżki, jako
wartość logiczna (DOUT) albo liczba (`mqtt_model::format_output`).

Każdy kanał subskrybuje i publikuje z QoS 0, a wyjście nigdy nie ustawia znacznika retain.

Wstrzymanie:

- wstrzymane wejście ignoruje wiadomości i nie przechodzi w „brak danych”; po wznowieniu limit czasu liczy się od
  nowa,
- wstrzymane wyjście nic nie publikuje, a po wznowieniu publikuje bieżącą wartość raz,
- znacznik wstrzymania trafia też do portu wartości, więc moduł nie wymienia takiego portu w „Brak danych na
  portach pomiarowych”,
- wejście powiązane z czujnikiem 1-Wire zachowuje się jak w rozdz. 12.6: wstrzymanie oznacza utratę czujnika.

### 11.5 Lustro portów i temperatur

Lustro publikuje stan portów i temperatury niezależnie od obiektów Grentona. Czyta migawkę portów i niczego nie
zmienia w Lua, ramkach ani zachowaniu wobec Object Managera.

| Co | Przełącznik | Temat | Treść | QoS / retain |
|---|---|---|---|---|
| wejścia | „Lustro wejść” `mqtt_mirror_inputs` | `<prefiks>/in/<port>` | DIN `0`/`1`; AnalogIN i napięcie zasilania w woltach, 2 miejsca po przecinku | 0 / bez retain |
| wyjścia | „Lustro wyjść” `mqtt_mirror_outputs` | `<prefiks>/out/<port>` | DOUT `0`/`1`; AnalogOUT w woltach, 2 miejsca po przecinku | 0 / bez retain |
| temperatury | „Lustro temperatur” `mqtt_temps_enabled` | `<prefiks>/temp/<rom>`; `<rom>` to 16 małych cyfr szesnastkowych, bajt rodziny pierwszy | `{"temp":21.7}`, jedno miejsce po przecinku | 0 / retain |
| dostępność | zawsze | `<prefiks>/status` | `online` / `offline` (ostatnia wola) | QoS 1 |

Przykład dla prefiksu `/kc868` na KC868-A8: `/kc868/out/K1` → `1`, `/kc868/in/DI3` → `0`, `/kc868/in/GPIO13` →
`1`, `/kc868/in/1215045469_VOLTAGE` → `24.00`, `/kc868/temp/28b4c73bb222074a` → `{"temp":21.7}`,
`/kc868/status` → `online`.

- `<port>` to nazwa kanału, z którym port jest powiązany (część po ukośniku, wielkimi literami): etykieta płytki
  dla wbudowanych przekaźników i wejść (`K1`, `DI1`), `GPIO<n>` dla pinu ESP32, identyfikator kanału MQTT albo
  Modbus. Port bez powiązania, port z nazwą kanału dłuższą niż 24 znaki i każdy port, którego nazwa kanału
  powtarza się w tej samej rodzinie (wejścia albo wyjścia), dostają nazwę `<SN>_<ID PORTU>` wielkimi literami,
  np. `1215045469_DOUT0`. Zmiana listy modułów albo powiązania publikuje wszystkie porty lustra jeszcze raz.
- Polecenia zostają przy kanałach: kanał wejściowy subskrybuje `<prefiks>/<SN>/<port>/set` albo własny temat,
  wyjściowy publikuje `<prefiks>/<SN>/<port>/state` albo własny temat. Lustro nie ma tematu poleceń.
- Bez powtórzeń: czujnik 1-Wire nie jest w lustrze portem, jego odczyt jest tylko pod `<prefiks>/temp/<rom>`.
  Czujniki SmartPanelu nie są w lustrze. Port, którego kanał wyjściowy publikuje na tym samym temacie co lustro,
  publikuje tylko kanał.
- Port lustra jest publikowany, gdy zmieniła się jego wartość po zaokrągleniu, oraz raz po każdym połączeniu, po
  wczytaniu Lua i po zmianie listy albo powiązania. Tylko przy aktywnym połączeniu i wczytanej Lua. Klient, który
  zasubskrybuje temat później, zobaczy port dopiero przy następnej zmianie albo następnym połączeniu openClu.
- Wartości: DOUT i AnalogOUT – wartość ustawiona przez Lua; DIN – stan przekazany ostatnio do obiektu; AnalogIN –
  ostatnia wartość ze źródła, tylko gdy port ma dane; napięcie zasilania i port zasilania modułu `ANALOG_DIN` bez
  powiązania – stałe 24,00 V (A-4). Po zmianie listy modułów DIN pokazuje 0 do pierwszej zmiany wejścia.
- Temperatury: czujniki wtyczki 1-Wire, które mają odczyt, odpowiadają i nie są zgubione (wartość uśredniona,
  taka jak dla `ONEW_SENSOR`), co `mqtt_temps_period_s` i raz zaraz po połączeniu.
- Lustro i temperatury korzystają z tego, co kanały wyjściowe zostawiły w budżecie wysyłki obiegu. Odrzucona
  wiadomość jest ponawiana w następnym obiegu i liczona w `publish_failed`.
- Kanał wejściowy MQTT z tematem pod `<prefiks>/temp/` odbiera własne odczyty openClu. Strona ustawień o tym
  ostrzega.
- Pamięć: ostatnia opublikowana wartość każdego portu (8 B, PSRAM) tylko przy włączonym lustrze. Bez pamięci
  strona Przegląd pokazuje „Lustro: brak pamięci”.

### 11.6 Wybór tematu i pola JSON

Klucz JSON kanału wejściowego można wpisać ręcznie. Strona daje do tego pomoce:

1. **Ostatnia wiadomość kanału.** openClu trzyma ostatnią wiadomość odebraną na każdym kanale wejściowym
   (poprawną albo odrzuconą), obciętą do `mqtt_last_payload_bytes` płytki: 256 B na płytkach S3, 64 B na
   KC868-A8. Bajty spoza UTF-8 są pokazywane jako `?`. Wiadomość przetrwa przeładowanie strony, ale nie restart.
   Strona pokazuje ją pod wierszem kanału jako drzewo JSON; kliknięcie ustawia klucz. Tablice i nazwy z kropką
   są widoczne, ale nie mogą być kluczem.
2. **Wiadomości z retain** przychodzą przy subskrypcji i od razu wypełniają punkt 1.
3. **„Podsłuchaj temat”.** `POST /api/plugins/mqtt/listen` rozpoczyna jedną sesję (nowa zastępuje poprzednią).
   Filtr (`+` i `#` jako całe poziomy, `#` na końcu, pierwszy poziom jest nazwą) jest subskrybowany przez
   1–5 minut. openClu trzyma do `mqtt_listen_topics` tematów (16 na płytkach S3, 4 na KC868-A8) z ich ostatnią
   wiadomością, a wiadomości z dalszych tematów liczy jako `dropped`. Sesja kończy się po czasie, po
   `{"stop": true}` i razem z wtyczką. Trasa istnieje tylko w obrazach z emulacją CLU i MQTT.
4. **Wklejenie przykładu.** Strona sama rozbiera wklejoną wiadomość i pokazuje to samo drzewo.
5. **Brak pola.** Gdy w ostatniej wiadomości kanału nie ma jego klucza, `/api/plugins/state` i `/api/status`
   (`field_missing`) niosą tekst „W ostatniej wiadomości nie ma pola „x” – dostępne: a, b, c”. Strona pokazuje
   dostępne pola do wyboru.

### 11.7 Diagnostyka i pamięć

- Błąd klienta rozróżnia przyczyny transportu: `dns` (nazwa nierozwiązana), `port_refused` (nikt nie słucha na
  porcie), `no_answer` (limit czasu połączenia), w pozostałych przypadkach `transport`.
- Odrzucone wiadomości i nieudane publikacje wpływają na poziom ostrzeżenia tylko przez `cfg::kMqttRecentS`
  (10 min) od ostatniego zdarzenia.
- Co najmniej `cfg::kMqttFlapConnects` (4) połączenia w ciągu `cfg::kMqttFlapWindowMs` (5 min) dają ostrzeżenie
  „Broker rozłącza openClu”, typowe dla drugiego klienta z tym samym identyfikatorem.
- Strona Status pokazuje połączenie z brokerem, liczbę wiadomości na sekundę i na minutę w obie strony, ostatni
  błąd i ostrzeżenie TLS.
- PSRAM: stan wtyczki (ok. 38 KB), kopia migawki wyjść (ok. 32 KB), kolejka zdarzeń (ok. 6 KB), kopia pliku
  kanałów (ok. 9 KB), bufor certyfikatu (4 KB), bufory mbedTLS. Pamięć wewnętrzna: stosy `cluio` i `mqtt_task`,
  bufory nadawczy i odbiorczy klienta (`cfg::kMqttInBufferBytes`, `cfg::kMqttOutBufferBytes`: po 1024 B na
  płytkach S3, po 512 B na KC868-A8), struktury klienta i jedno gniazdo lwIP.

## 12. 1-Wire

### 12.1 Budowa i cykl

- Wtyczka `onewire` jest wbudowana. Plik `/plugins/onewire.json`:
  `{"type":"onewire","name","schema":2,"board","buses":[{"id","enabled","gpio"}]}`. Plik w dawnym formacie
  (`{"enabled","gpio"}`) jest czytany jako jedna magistrala `ow1`. Zapis jest stosowany od razu: magistrala
  zatrzymuje się i startuje na nowym pinie.
- Wtyczka jest krokiem zadania `cluio`. Każdy krok wykonuje jedną operację na magistrali: jeden krok
  wyszukiwania (jedno urządzenie), start konwersji wszystkich czujników (reset, skip ROM, convert T) albo odczyt
  jednego czujnika (reset, match ROM, 9 bajtów). Najdłuższy krok trwa ok. 25 ms. Czekanie na konwersję (do
  750 ms) jest stanem cyklu, nie blokadą.
- Cykl: skan przy starcie i na żądanie, potem co `cfg::kOneWirePeriodMs` (60 s, D-42): konwersja wszystkich,
  czekanie, odczyt każdego czujnika z jednym powtórzeniem (`cfg::kOneWireReadRetries`). Skan ma najwyżej
  `cfg::kOneWireScanMaxSteps` (30) kroków wyszukiwania.
- Skan automatyczny (od 1.39.0, A-131): każda działająca magistrala skanuje się sama co `cfg::kOneWireAutoScanMs`
  (60 s) od początku poprzedniego skanu. Skan rusza tylko między cyklami odczytu, nigdy między konwersją
  a ostatnim odczytem. Przebieg kosztuje (n + 1) kroków po najwyżej 25 ms, dla 25 czujników 0,65 s, czyli ok. 1 %
  czasu magistrali; próbkowanie pinów co 10 ms działa dalej, bo zadanie `cluplug` (priorytet 6) wywłaszcza
  `cluio` (priorytet 1), a szczeliny mierzy RMT. Skan automatyczny bez nowego ROM wraca do czekania i nie
  przesuwa rytmu odczytów ani średniej; skan przy starcie, skan na żądanie i skan, który znalazł nowy ROM,
  rozpoczynają cykl odczytu od razu.
- Wiązanie automatyczne (A-131): po pełnym przebiegu skanu termometry, których nie wskazuje żaden port, trafiają
  do zadania `grenton` (najwyżej `cfg::kOneWireBindMax` = 25 w jednym zgłoszeniu). Każdy dostaje wpis `ONE_WIRE`
  na pierwszym module-hubie z miejscem (kolejność listy, jak przy naprawie czujników bez huba): `name`
  `1W <rom>`, `hub`, port `temp` = `onewire/<rom>`. Lista przechodzi te same reguły co zapis ze strony (także
  stały zestaw modułów płytki) i jest zapisywana raz na zgłoszenie. Gdy na liście nie ma żadnego modułu-huba,
  openClu dodaje jeden `DIGITAL_INPUT_MINI_FM` (op. 2026-12-02): numer seryjny jak dla modułu dodanego na stronie,
  wejścia bez podłączeń, te same limity listy i płytki oraz zasady stałego zestawu modułów; przegląd ostrzega
  „Nowy moduł 1-Wire <SN> dodany – wykonaj discovery w projekcie Grenton (Object Manager)” (`new_hubs`). Gdy każdy
  hub ma 25 czujników, nowy hub nie powstaje. Termometr, którego nie da się powiązać, zostaje w tabeli magistrali
  bez powiązania, a przegląd podaje powód (`unbound_new`; `save_failed`, gdy lista nie przeszła kontroli albo
  zapisu).
- Wartość przekazywana do obiektu czujnika to średnia z ostatnich `cfg::kOneWireAverageReads` (3) poprawnych
  odczytów. Pierwszy odczyt po starcie albo po utracie jest przekazywany sam.
- Czujnik jest zgubiony po `cfg::kOneWireLostAfterReads` (3) nieudanych cyklach odczytu z rzędu, czyli po 180 s.
  Utrata kasuje zebrane odczyty.
- Żądanie skanu czeka na koniec trwającego cyklu odczytu. Skan zostawia czujniki powiązane i usuwa niepowiązane, których
  nie znalazł. Powiązany czujnik, którego skan nie widzi, zostaje powiązany; jego utratę rozstrzygają wyłącznie nieudane
  odczyty (12.6). Przebieg bez impulsu obecności, po którym magistrala odpowiedziała na konwersję, wymusza jeszcze jeden
  skan po tym cyklu odczytu.
- Po nieudanym starcie sterownika magistrala próbuje ponownie co `cfg::kOneWireRestartMs` (30 s).
- Pin musi mieć możliwość 1-Wire w tabeli płytki i nie może być pinem rozruchowym. Zapis magistrali na pin,
  którego używa kanał ESP32, jest odrzucany z kodem 409, i odwrotnie. Para plików, która daje pin obu wtyczkom
  (przywrócenie kopii, ręczna zmiana), odbiera go obu: kanał ESP32 jest niedostępny, a magistrala ma stan
  `pin_conflict`.
- Pliki: `src/bsp/onewire_bus/onewire_bus.{h,cpp}` (sterownik RMT), `src/plugins/onewire/`,
  `src/web/api_onewire.cpp`, `src/web/api_onewire_cal.cpp`, `web/js/onewire.js`. Logika bez sprzętu:
  `lib/plugins/onewire_model` (CRC8, kody ROM i numery seryjne CLU, wyszukiwanie ROM, czasy szczelin, odczyt
  DS18B20 i DS18S20, cykl, tabela czujników, powiązania, korekta), test `test_onewire_model`.

### 12.2 Sterownik

- Sterownik korzysta z układu RMT: jeden kanał odbiorczy i jeden nadawczy na pinie magistrali. Nadajnik pracuje
  w trybie otwartego drenu z pętlą zwrotną, więc odbiornik widzi własne szczeliny i impulsy urządzeń. Takt to
  1 µs, czasy są standardowe (reset 480 µs, zapis jedynki 6 µs, zapis zera 60 µs, szczelina 70 µs, próbkowanie
  w 15 µs). Symbole i ich dekodowanie są w `lib/plugins/onewire_model/src/slot_timing.{h,cpp}`.
- Bajty są zapisywane jedną transmisją (do 10 bajtów). Każdy czytany bajt i każda trójka wyszukiwania to jeden
  odbiór, który kończy się po 200 µs stałego stanu linii, a reset po 1 ms. Każde czekanie jest ograniczone przez
  `cfg::kOneWireOpTimeoutMs` (20 ms). Odbiór, który się nie kończy, jest anulowany.
- Sterownik nie wyłącza przerwań, bo czasy generuje i mierzy sprzęt. Dlatego nie zakłóca ekranu RGB: sterownik
  programowy, który wyłącza przerwania na każdy bit, wstrzymywałby przerwanie bufora ekranu i obraz by skakał.
  Kanały RMT nie używają DMA, a ich przerwanie działa na rdzeniu 0, podczas gdy przerwanie ekranu na rdzeniu 1.
- Bufory symboli (512 B na magistralę) są w pamięci wewnętrznej. Magistrala przydziela je przy starcie i zwalnia
  przy zatrzymaniu.
- Liczba magistral (`bus_max.onewire`): 1 na Waveshare Touch-LCD-4.3 i KC868-A8, 4 na DevKitC, Waveshare
  RS485-CAN i KC868-A2v3. Każda magistrala ma własną parę kanałów RMT na własnym pinie i własny cykl. Jeden krok
  `cluio` wykonuje jedną operację na jednej magistrali, magistrale są obsługiwane po kolei.
- Sterownik włącza wewnętrzne podciąganie, ale magistrala wymaga zewnętrznego rezystora 4,7 kΩ do 3,3 V.
  Zasilanie pasożytnicze i tryb overdrive nie są obsługiwane.

### 12.3 Czujniki i wartości

- Termometry: DS18B20 i DS1822 (rodziny `0x28`, `0x22`; rozdzielczość 9–12 bitów z rejestru konfiguracji) oraz
  DS18S20 (`0x10`; pół stopnia z rozszerzoną rozdzielczością). Urządzenie innej rodziny jest na liście jako „inne
  urządzenie” i nie jest czytane.
- Odczyt z błędnym CRC, z samymi `0xFF` (nikt nie odpowiedział) albo samymi `0` (zwarta linia) jest nieudany.
  Wartość 85,0 °C jest przekazywana dalej, a logika CLU odrzuca ją jako nieprawidłową (F-82).
- Tabela magistrali mieści 25 czujników (`onewire_model::kSensorCap`, do 1.38.1: 20): znalezionych skanem albo
  powiązanych z portem modułu. Powiązany ROM jest odpytywany także wtedy, gdy skan go nie znalazł. Większa liczba
  urządzeń daje stan `too_many`. Wszystkie tabele razem mieszczą najwyżej tyle czujników, ile wynosi limit płytki
  (`limits.sensors`: 160, na KC868-A8 20).
- Powiązanie: port `temp` modułu `ONE_WIRE` albo port `temp` panelu `SMART_PANEL_FM_4` wskazuje `onewire/<rom>`
  (16 małych cyfr szesnastkowych, rodzina pierwsza, CRC ostatnie). Każdy inny port daje `kind_mismatch`. Panel
  dostaje samą temperaturę, bez tożsamości czujnika i bez zgłoszenia rozłączenia: po zgubieniu czujnika zostaje
  ostatnia wartość. Jeden ROM ma jedno powiązanie. Powiązanie nie nazywa magistrali, więc czujnik
  można przełożyć na inny zacisk.
- Poprawny odczyt powiązanego czujnika trafia do obiektu `ONEW_SENSOR` w 1/10 °C, z zaokrągleniem od zera.
  Pierwszy odczyt po połączeniu, po wczytaniu Lua i po nowym powiązaniu niesie najpierw tożsamość, tak jak w CLU
  (F-82): `HubSerialNumber` to numer seryjny modułu-huba czujnika, `SensorSerialNumber` to młodsze 32 bity numeru
  seryjnego ROM rozszerzone ze znakiem do 64 bitów.
- Ten sam ROM na dwóch magistralach: czujnik zostaje na magistrali, która go już ma, a skanująca liczy
  `duplicate_roms` (ostrzeżenie). ROM, którego dotychczasowa magistrala już nie widzi, przenosi się ze stanem.
- Zmiana, wyłączenie albo usunięcie jednej magistrali (`PUT /api/board/buses`) zatrzymuje tylko ją. Jej
  połączone czujniki dostają zgłoszenie rozłączenia, pozostałe magistrale pracują dalej.

### 12.4 Powiązanie czujnika z hubem

Termometry z magistrali openClu wiąże sam (12.1, A-131); czujniki z kanałów MQTT wiąże się w zakładce „Źródła”,
w części „Termometry”. Lista modułów nie ma osobnych wierszy `ONE_WIRE`.

- Kandydaci (`GET /api/plugins/onewire/sensors`, `build_candidates` w `lib/plugins/onewire_model`): termometry
  z tabel magistral oraz kanały wejściowe MQTT typu `temperature`. Kanał MQTT wskazuje ROM ostatnim poziomem
  tematu albo ostatnią nazwą ścieżki pola (16 cyfr szesnastkowych, poprawne CRC, rodzina `0x28`, `0x10` lub
  `0x22`). Ten sam ROM z magistrali i z kanału MQTT to jeden kandydat z dwoma źródłami; domyślnie wiązana jest
  magistrala.
- Czujnik nie ma w openClu nazwy. Jego tożsamością jest identyfikator termometru, a nazwa obiektu pochodzi
  z Object Managera. Numer seryjny obiektu to młodsze 32 bity ROM (F-82). Dla kanału MQTT bez ROM „Podepnij”
  pyta o ROM albo o numer seryjny; sprawdza je `GET /api/plugins/onewire/check` (16 znaków = ROM z kontrolą CRC,
  cyfry = numer 1–4294967295 inny niż numer openClu).
- „Podepnij” dodaje do listy urządzenie `ONE_WIRE`: `sn`, `hub` (numer seryjny modułu-huba; przy jednym hubie
  wybierany sam), `name` = `1W <ROM>` albo `1W <SN>`, port `temp` = `onewire/<rom>` albo `mqtt/<id>`. „Odepnij”
  usuwa czujnik; gdy wczytany projekt używa tego obiektu, strona najpierw ostrzega. Zmiany zapisuje pasek zapisu
  zakładki, a `PUT /api/clu/devices` sprawdza wszystko jeszcze raz.
- Usuwanie termometru z magistrali (op. 2026-12-02, A-131): `PUT /api/clu/devices` odrzuca listę, z której znika wpis
  `ONE_WIRE` ze źródłem `onewire/<rom>`, gdy ten termometr teraz odpowiada (widział go ostatni pełny skan albo odpowiada
  w cyklu odczytu, i nie jest zgubiony): błąd 400 „termometr 1-Wire <ROM> odpowiada: odłącz go przed
  usunięciem” (`Error::SensorPresent`), bez `field` (wpisu nie ma w wysłanej liście). Ten sam błąd daje usunięcie
  modułu-huba z takim termometrem. Zgubiony termometr (nie odpowiada) można usunąć; usunięcie kasuje jego usterkę
  utraty. Czujnik z kanału MQTT można usunąć zawsze. Strona pokazuje „Odepnij” tylko przy zgubionym termometrze z
  magistrali i przy czujniku z MQTT.
- Hub mieści 25 czujników (A-30), cała lista 160, tak jak w CLU.
- Przegląd ostrzega „Nowy termometr <ROM> podłączony – wykonaj discovery w projekcie Grenton (Object Manager)”
  dla każdego wpisu `ONE_WIRE` ze źródłem `onewire/<rom>`, którego numeru seryjnego nie ma wśród obiektów
  `ONEW_SENSOR` wczytanego projektu (`onewire.new_sensors`; sprawdzane co `cfg::kOneWireNewCheckMs` = 5 s).
  Ostrzeżenie znika, gdy Object Manager wyśle projekt z tym czujnikiem. To nie usterka i nie idzie do
  powiadomień. Usunięcie huba albo zmiana jego typu na taki bez
  1-Wire zdejmuje jego czujniki z listy po pytaniu. Zmieniony numer seryjny huba jest przenoszony do czujników.

### 12.5 Korekta termometrów

Korekta poprawia odczyt każdego termometru osobno prostą `a · t + b`. CLU takiej korekty nie ma (odstępstwo
A-109). Opis dla użytkownika i sposób wyznaczenia współczynników są w [instrukcja.md](instrukcja.md).

- Włącza ją ustawienie `ow_calibration` („Korekta wskazań termometrów 1-Wire”, domyślnie wyłączone), dostępne na
  płytkach z funkcją `onewire`.
- Tabela jest w pliku `/plugins/onewire-cal.json`:

  ```json
  {"type":"onewire-cal","schema":1,"items":[{"id":"2865f502612206c6","a":0.984573,"b":1.093883,"enabled":true}]}
  ```

  | Pole | Znaczenie | Zakres |
  |---|---|---|
  | `id` | ROM termometru, 16 cyfr szesnastkowych, rodzina pierwsza, poprawne CRC | rodziny termometrów |
  | `a` | nachylenie | 0,5–1,5 |
  | `b` | przesunięcie w °C | −10 do +10 |
  | `enabled` | czy wpis jest stosowany | bool |

  Plik trzyma sześć miejsc po przecinku. Tabela mieści tyle wpisów, ile wynosi limit czujników płytki. Trasy
  `GET` i `PUT /api/plugins/onewire/calibration` przyjmują tę samą listę `items`.
- Gdy ustawienie jest włączone, zadanie `cluio` trzyma tabelę w pamięci (ok. 20 B na wpis) i czyta plik ponownie
  po każdym zapisie. Gdy jest wyłączone, pamięć nie jest przydzielana.
- Uśredniony odczyt `t` staje się `a · t + b`, zaokrąglony do 0,01 °C dla obiektów modułu `ONE_WIRE` i do 0,1 °C
  dla strony WWW i temperatur MQTT. Czujnik bez włączonego wpisu przechodzi bez zmian. Zmiana tabeli wysyła
  wartość ponownie. Strona pokazuje odczyt surowy obok skorygowanego.
- Uszkodzony albo nieczytelny plik zostawia tabelę pustą (odczyty bez zmian) i daje ostrzeżenie na stronie
  Status. Błędy zapisu wskazują pole, np. `items[2].a`.
- Tabela jest częścią kopii ustawień.

### 12.6 Utrata i powrót czujnika

CLU sygnalizuje utratę czujnika zgłoszeniem rozłączenia, a powrót zgłoszeniem połączenia; sam odczyt wywołuje
`OnConnect` tylko przy zmianie wartości (F-89). Oba źródła openClu (magistrala i MQTT) zgłaszają to tak samo,
jedną decyzją w `lib/plugins/onewire_model` (`SensorLink`):

- wartość niesie tożsamość, gdy obiekt jej nie ma (pierwsza wartość, po wczytaniu Lua, po nowym powiązaniu),
  oraz zgłoszenie połączenia, gdy obiekt nie jest połączony. Zadanie `grenton` stosuje kolejno tożsamość,
  rozłączenie, odczyt i połączenie (`value_io::apply_one_wire_report`), więc powrót z tą samą wartością też daje
  `OnConnect`,
- koniec danych (3 nieudane odczyty z magistrali, czas „brak danych” MQTT, wstrzymanie kanału MQTT, wyłączenie
  magistrali albo wtyczki) daje zgłoszenie rozłączenia raz i tylko dla połączonego obiektu: `OnDisconnect`,
  `Status` 0, `Value` bez zmian. Czujnik, który nigdy nie odpowiedział, nie dostaje zgłoszenia,
- MQTT: powiązane wejście typu `temperature` używa czasu `mqtt_timeout_s` (domyślnie 240 s, 0 = nigdy; D-41).
  Następna poprawna wiadomość daje wartość i `OnConnect`. Wstrzymanie kanału rozłącza czujnik tak samo; taki
  czujnik ma na stronie stan „wstrzymany”, a nie „zgubiony”. Po wczytaniu Lua ostatnia wartość jest przekazywana
  tylko wtedy, gdy kanał dostarcza dane,
- tożsamość czujnika z MQTT: `HubSerialNumber` to `hub` urządzenia, `SensorSerialNumber` to jego numer seryjny,
- strona Przegląd wymienia zgubione powiązane czujniki ze źródłem (`onewire.lost_sensors`: ROM z magistrali albo
  temat MQTT).

Różnice względem CLU, które zostają: w CLU o utracie czujnika decyduje hub, a w openClu odczyty magistrali albo
czas MQTT. openClu zgłasza utratę jako rozłączenie ze statusem 0. Odłączenie powiązania czujnika albo usunięcie
jego kanału MQTT nie wysyła rozłączenia: obiekt trzyma ostatni stan do czasu, aż Object Manager wyśle projekt bez
niego.

### 12.7 Pamięć

PSRAM: wspólny stan wtyczki ze stanem do strony i własną kopią migawki wyjść (ok. 32 KB) oraz stan każdej
włączonej magistrali (tabela czujników, ok. 4 KB), przydzielany przy włączeniu magistrali i zwalniany przy
wyłączeniu. Pamięć wewnętrzna na działającą magistralę: 512 B buforów symboli RMT, kolejka wyników i obiekty
sterownika RMT.

## 13. PCF857x i własne magistrale I2C

### 13.1 Własne magistrale

Plik `/plugins/i2c.json` zawiera listę własnych magistral: `{"id","enabled","sda","scl","hz"}`. Pole `hz` ma
zakres 1000–1000000 Hz i wartość domyślną 100000; strona oferuje 100 i 400 kHz. Liczbę magistral ogranicza
`bus_max.i2c_own` płytki (2 na DevKitC, 1 na pozostałych płytkach S3, 0 na KC868-A8).

- Każdą włączoną magistralę uruchamia zadanie `cluplug` z własnym kontrolerem. Na płytce, która ma magistralę
  I2C płytki na `Wire`, własna magistrala to `Wire1`. Na płytce bez niej (DevKitC) pierwsza własna magistrala to
  `Wire`, druga `Wire1`.
- Każdy transfer odbywa się pod muteksem magistrali z ograniczonym czekaniem i z limitem
  `cfg::kI2cTimeoutMs` (50 ms).
- Zmiana listy zatrzymuje najpierw ekspandery na własnych magistralach, potem magistrale.
- Magistrala, która nie wystartowała, jest nieprawidłowością na stronie Przegląd („Magistrala I2C … nie
  wystartowała”).

### 13.2 Ekspandery

- **Ekspandery płytki** (z opisu płytki, układy PCF8574, PCF8575 i od 1.35.0 TCA9554): po jednym wbudowanym
  egzemplarzu, którego identyfikator to identyfikator układu. Kanały `<przedrostek><n>` od 1, wszystkie wejściami
  albo wszystkie wyjściami, odwrócone przy `active_low`. Pracują na magistrali płytki i nie da się ich usunąć.
  Układów MCP23017 ta wtyczka nie obsługuje. TCA9554 (Waveshare ESP32-S3-POE-ETH-8DI-8DO, wyjścia DO1–DO8) ma
  rejestry: zapis wyjść to rejestr wyjść (0x01), potem rejestr konfiguracji (0x03), odczyt wejść idzie z rejestru
  0x00, a co sekundę (`cfg::kPcfConfigCheckMs`) wtyczka czyta rejestr konfiguracji i po krótkim zaniku zasilania
  układu zapisuje oba rejestry ponownie.
- **Ekspandery użytkownika** `pcf<n>` (plik `/plugins/pcf<n>.json`):

  | Pole | Wartości |
  |---|---|
  | `chip` | `PCF8574`, `PCF8574A`, `PCF8575` |
  | `bus` | `board` albo identyfikator własnej magistrali |
  | `addr` | 0x08–0x77 w zakresie układu; domyślnie 0x20 |
  | `int_gpio` | pin linii INT albo brak |
  | `name` | do 32 znaków |

  Kanały to `p0`–`p7` (PCF8575: `p0`–`p15`), każdy z trybem `mode` (`off`, `din`, `dout`) i odwróceniem
  `invert`. Pola magistrali zmienia tylko `PUT /api/board/buses`, a kanały tylko
  `PUT /api/plugins/config?id=pcf<n>`. Oba zapisy wykonuje `cluplug`.
- Liczbę egzemplarzy (płytki i użytkownika razem) ogranicza `pcf_instances`: 10 na płytkach S3, 2 na KC868-A8.
- Powiązanie: port DIN albo DOUT wskazuje `<egzemplarz>/<kanał>`, np. `din/di1`, `rel/k1`, `pcf1/p0`.

### 13.3 Wejścia

`cluplug` próbkuje port wejściowy każdego egzemplarza co 10 ms. Egzemplarz z linią INT czyta układ tylko wtedy,
gdy INT ma stan niski; w pozostałym czasie próbką jest ostatnio odczytane słowo. Bez linii INT układ jest czytany
przy każdej próbce. Odczyt to jedna transakcja I2C z samą próbą zajęcia muteksu: zajęta magistrala zostawia
ostatnie słowo. Próbki przechodzą przez ten sam filtr co kanały `din` wtyczki ESP32. Wejście bez powiązania
trzyma wartość do pokazania na stronie.

### 13.4 Wyjścia

`cluplug` zapisuje słowo portu przy każdym zapisie DOUT, także takim samym, najpóźniej po 10 ms i jednym
transferze. Wejścia i nieużywane piny są zapisywane stanem wysokim, bo port układu jest quasi-dwukierunkowy.
Obowiązują zasady z rozdz. 7. Zmieniony albo usunięty ekspander najpierw wyłącza wyjścia, potem się zatrzymuje.

Po wybudzeniu z głębokiego snu układ, który cały czas był zasilany, trzyma swój stan. Wtyczka go odczytuje,
przyjmuje jako bieżący stan wyjść i nic nie zapisuje, dopóki Lua albo zasady nie zmienią wartości. Po włączeniu
zasilania albo resecie wyjścia startują wyłączone. Przekaźniki przełączają się bez synchronizacji z przejściem
przez zero, którą ma `IO_MODULE_DIN_8` (A-58).

### 13.5 Błędy

- `no_ack` – brak potwierdzenia albo błąd magistrali. Układ jest odpytywany ponownie co sekundę
  (`cfg::kPcfRetryMs`), wejścia trzymają ostatnią wartość. Utrata i powrót są zapisywane w dzienniku po razie;
  po powrocie wyjścia są zapisywane ponownie.
- `pin_conflict`, `addr_conflict` – kontrola zasobów przy starcie egzemplarza wykryła zajęty pin INT albo adres.
  Egzemplarz nie działa.
- `off` – własna magistrala egzemplarza jest wyłączona albo nie wystartowała.

Każdy stan inny niż `ok` i `off` jest nieprawidłowością na stronie Przegląd (`/api/status` →
`plugins.expanders`).

## 14. RS485 i transport Modbus RTU

RS485, kanały Modbus i tożsamość GATE MODBUS są wkompilowane tylko w obraz eksperymentalny (flaga
`OPENCLU_EXPERIMENTAL_BUILD`, patrz `docs/targets.md`); obraz publiczny ich nie ma. Dotyczy też rozdziału 15.

Wtyczka `rs485` nie ma własnych kanałów. Daje transport, z którego korzystają kanały Modbus (rozdz. 15) i obiekty
trybu GATE (wewnętrzna specyfikacja GATE MODBUS, poza kopią publiczną).

### 14.1 Magistrale

Każda magistrala ma plik `/plugins/rs485-<n>.json`; `<n>` to pozycja na liście plus 1.

| Pole | Wartości | Domyślnie |
|---|---|---|
| `name` | 1–32 znaki | – |
| `uart` | numer jednostki UART albo `"board"` (nadajnik płytki) | 1 |
| `tx`, `rx`, `de` | piny; `de` jest opcjonalne | – |
| `baud` | 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200 | 9600 |
| `parity` | 0 brak, 1 nieparzysta, 2 parzysta | 0 |
| `stop` | 0 = 1 bit, 1 = 1,5 bitu, 2 = 2 bity | 0 |

- Właściciel magistrali działa w zadaniu `cluio`. Stan magistrali (transakcja, kolejka, statystyki, ok. 6 KB)
  jest przydzielany w PSRAM przy włączeniu i zwalniany przy wyłączeniu.
- Sterownik: `uart_driver_install` z buforami odbioru i nadawania po 1 KB w pamięci wewnętrznej, bez kolejki
  zdarzeń, tryb `UART_MODE_RS485_HALF_DUPLEX`. Linia DE to pin RTS, jeśli plik ją podaje.
- UART płytki (`"uart":"board"`) używa UART1 na liniach nadajnika z opisu płytki:

  | Płytka | TX | RX | DE |
  |---|---|---|---|
  | Waveshare Touch-LCD-4.3 | GPIO15 | GPIO16 | brak, kierunek przełącza się sam |
  | Waveshare ESP32-S3-RS485-CAN | GPIO17 | GPIO18 | GPIO21 |
  | Kincony KC868-A2v3 | GPIO7 | GPIO15 | brak, kierunek przełącza płytka |

- Zapis plików magistral jest stosowany w czasie pracy. Magistrala, której zmienił się włącznik, jednostka UART,
  piny albo DE, kończy zadania w kolejce i w toku wynikiem `aborted`, usuwa sterownik i instaluje go od nowa.
  Magistrala z konfliktem zasobów zostaje wyłączona (`pin_conflict`). Prędkość, parzystość i bity stopu są
  ustawiane dla każdej transakcji, gdy różnią się od poprzedniej.
- Przy tożsamości `CLU_GATE_MODBUS` magistrala `rs485-1` jest zawsze włączona.
- Liczba magistral (`bus_max.uart`): 2 na płytkach S3, 0 na KC868-A8.

### 14.2 Transakcje

- `lib/proto/modbus_rtu`: ramki funkcji 1, 2, 3, 4, 5, 6, 15 i 16 z CRC-16/MODBUS, dekodowanie wyjątków (kody
  1–8, 10, 11), odstępy t1.5 i t3.5 liczone z prędkości i formatu znaku (11 bitów na znak przy parzystości albo
  więcej niż jednym bicie stopu, w pozostałych przypadkach 10; powyżej 19200 b/s stałe 750 µs i 1750 µs), automat
  transakcji i ograniczona kolejka. Ta sama biblioteka ma rolę slave i Modbus TCP dla obiektów GATE.
- Na magistrali trwa jedna transakcja. Każdy krok `cluio` wykonuje najwyżej jedną operację UART na magistralę:
  zapis żądania (po ciszy t3.5), kontrolę opróżnienia nadajnika albo odczyt tego, co przyszło.
- Limit czasu odpowiedzi liczy się od końca nadawania do pierwszego bajtu. Gdy odpowiedź napływa, termin
  przesuwa się o czas potrzebny na pozostałe znaki plus limit. Rozgłoszenie (adres 0, tylko zapisy) kończy się
  po terminie bez odpowiedzi.
- Echo: bez linii DE odbiornik nadajnika może być włączony podczas nadawania, więc żądanie może wrócić przed
  odpowiedzią. Kopia identyczna z wysłaną ramką jest odrzucana. Odpowiedzi funkcji 5 i 6 są równe żądaniu, więc
  magistrala uczy się z pierwszej odpowiedzi, czy widzi echo.
- Odbiorcy (`plugins::rs485_submit`, `rs485_take`, `rs485_cancel`) wstawiają zadanie do kolejki magistrali
  (`cfg::kRs485QueueSlots` = 8; pełna kolejka odmawia) i odbierają wynik po numerze z własnego zadania. Wynik
  nieodebrany przez `cfg::kRs485ResultKeepMs` (10 s) jest usuwany.
- Błędy: każdy wynik ESP-IDF jest sprawdzany i zapisywany w dzienniku. Nieudane wywołanie UART albo nadajnik,
  który nie opróżnił się w czasie potrzebnym na ramkę plus `cfg::kRs485TxSlackMs` (50 ms), przerywa zadania
  magistrali, usuwa sterownik (`driver_error`) i ponawia instalację po `cfg::kRs485RestartMs` (30 s).
- Rola slave (dla obiektów GATE): transport odpowiada masterowi na tej magistrali z mapy rejestrów obiektów.
  Nadawanie odpowiedzi ma limit `cfg::kRs485SlaveTxMaxMs` (3 s).

### 14.3 Kodowanie wartości

Wartości wyliczeń odpowiadają cechom obiektu ModbusRTU z Object Managera:

- `RegisterType`: 0 cewki, 1 wejścia dyskretne, 2 rejestry przechowujące, 3 rejestry wejściowe,
- `DataType`: 0 bez znaku, 1 ze znakiem, 2 zmiennoprzecinkowy,
- `DataWidth`: 16, 32, 48, 64 bity (1–4 rejestry),
- `Endianness`: 0 słowa i bajty od najstarszego, 1 słowa od najmłodszego i bajty od najstarszego (domyślne
  w Object Managerze), 2 słowa od najstarszego i bajty od najmłodszego, 3 słowa i bajty od najmłodszego,
- `BitFieldWidth` 0–64 i `BitFieldPosition` 0–63,
- `Divisor`: tekst dziesiętny (domyślnie „1”), trzymany jako dokładny ułamek, więc dzielenie liczby całkowitej
  przez „0.1” albo „3” jest dokładne.

Odczyt: rejestry → słowo surowe według kolejności → pole bitowe → typ → podzielenie przez dzielnik. Zapis jest
odwrotnością z zaokrągleniem; pole bitowe jest wpisywane do słowa odczytanego wcześniej. Typ zmiennoprzecinkowy
jest obsługiwany dla 32 i 64 bitów bez pola bitowego.

### 14.4 Przepustowość

Przy 9600 b/s i formacie 8N1 odczyt 4 rejestrów to 8 + 13 bajtów, czyli ok. 22 ms na linii, plus dwa odstępy
t3.5 (7,3 ms) i opóźnienie urządzenia. Okres `cluio` (20 ms) dodaje do jednego okresu na etap. Daje to w
najlepszym razie 15–20 transakcji na sekundę na magistralę. Powyżej 19200 b/s decyduje okres kroku.

### 14.5 Nadajnik

Waveshare Touch-LCD-4.3, Waveshare RS485-CAN i KC868-A2v3 mają nadajnik RS485 na płytce. DevKitC go nie ma:
potrzebny jest moduł 3,3 V (MAX3485 albo SP3485) z automatycznym kierunkiem albo z liniami DE i /RE połączonymi
i podłączonymi do pinu DE. Magistralę zakończ rezystorami 120 Ω na obu końcach i połącz masy. Nadajnik 5 V
wymaga konwertera poziomów na linii RO → RX, bo wejścia ESP32-S3 nie tolerują 5 V.

### 14.6 Stan

`/api/plugins/state` i `/api/status` → `rs485[]`: stan `off`, `ok`, `driver_error` albo `pin_conflict` i liczniki.
Strona Status wymienia magistralę, która nie działa, i jej błędy transmisji. `/health/ready` ma kontrolę `rs485`.
Magistrale edytuje się w zakładce „Płytka”.

## 15. Kanały Modbus

Kanały Modbus to mechanizm openClu, a nie obiekt Grentona. Rejestry urządzeń na magistralach RS485 zasilają
porty modułów albo idą za nimi, tak jak kanały MQTT. Object Manager widzi zwykłe zachowanie portów AnalogIN, DIN,
DOUT i AnalogOUT.

Przy tożsamości `CLU_GATE_MODBUS` kanały Modbus są ukryte i nie działają: magistralą RS485 zarządzają wtedy
obiekty GATE.

### 15.1 Plik i powiązanie

Plik `/plugins/modbus.json` zapisuje `cluplug`, a czyta `cluio`. Mieści najwyżej `modbus_channels` kanałów: 32 na
płytkach S3.

| Pole | Wartości | Domyślnie |
|---|---|---|
| `id` | `[a-z0-9-]`, do 16 znaków | – |
| `name` | do 32 bajtów | – |
| `bus` | `rs485-<n>` | – |
| `dev` | adres urządzenia 1–247 | 1 |
| `reg_type` | `coil`, `discrete`, `holding`, `input` | `holding` |
| `reg` | adres rejestru 0–65535 | – |
| `data` | `unsigned`, `signed`, `float` | `unsigned` |
| `width` | 16, 32, 48, 64 | 16 |
| `endian` | `be_be`, `le_be`, `be_le`, `le_le` | `le_be` |
| `bit_width` | 0–64 | 0 |
| `bit_pos` | 0–63 | 0 |
| `divisor` | tekst dziesiętny różny od 0 | „1” |
| `period_ms` | 0 albo 100–3600000 | 1000 |
| `paused` | bool | `false` |

- Zapis sprawdza `lib/plugins/modbus_model` (`parse_config`; każda wskazana magistrala musi być na liście
  i włączona). Zapis jest stosowany w czasie pracy według identyfikatorów: kanał bez zmian pól transakcji trzyma
  stan, zmieniony albo nowy startuje od zera.
- Port wskazuje kanał wartością `modbus/<id>`. Kierunek wynika z portu (`modbus_model::reg_fits`):

  | Rodzaj rejestru | Zasila | Idzie za |
  |---|---|---|
  | cewki | DIN | DOUT |
  | wejścia dyskretne | DIN | – |
  | rejestry przechowujące | DIN, AnalogIN | DOUT, AnalogOUT |
  | rejestry wejściowe | DIN, AnalogIN | – |

  Każda inna para, także z portem temperatury albo światła, daje `kind_mismatch`.

### 15.2 Wartości

- Odczyt: funkcja 1, 2, 3 albo 4, jeden bit albo rejestry o podanej szerokości, potem kodowanie z rozdz. 14.3.
  DIN przyjmuje 1 dla każdej wartości różnej od 0 i dostaje ją tylko przy zmianie. AnalogIN przyjmuje wartość
  w woltach w zakresie portu; wartość spoza zakresu to błąd kanału `out_of_range` i niczego nie zmienia. Wartości
  trafiają do portu przy zmianie i ponownie po wczytaniu Lua.
- „Brak danych”: powiązane wejście bez poprawnej odpowiedzi przez dłuższy z czasów 3 × okres i 10 s. Port
  wartości jest znów oznaczony jako bez danych (Lua trzyma ostatnią wartość), DIN trzyma stan. Następna poprawna
  wartość jest przekazywana także wtedy, gdy jest taka sama. Wstrzymany kanał nie jest czytany i nie przechodzi
  w „brak danych”.
- Zapis: DOUT → funkcja 5 na cewce; DOUT albo AnalogOUT → funkcja 6 (jeden rejestr) albo 16 na rejestrach
  przechowujących, z wartością pomnożoną przez dzielnik. Pole bitowe najpierw czyta bieżące słowo i zachowuje
  pozostałe bity. Obowiązują zasady z rozdz. 7: 0 na starcie, nic bez wczytanej Lua (urządzenie trzyma wartość),
  wartość portu z Lua. Zapis następuje przy zmianie, a przy `period_ms` > 0 także co okres.
- Nieudany zapis jest ponawiany po `cfg::kModbusRetryMs` (1 s); nieudany odczyt czeka co najmniej tyle samo.
- Limit czasu odpowiedzi to `cfg::kModbusResponseTimeoutMs` (300 ms), format portu szeregowego pochodzi z pliku
  magistrali. Na magistrali czeka jedno żądanie kanału naraz. Najpierw idą zapisy w kolejności pliku, potem
  odczyty po kolei (`modbus_model::pick_next`), więc kanał z `period_ms` = 0 (czytany tak często, jak pozwala
  magistrala) nie blokuje pozostałych.

### 15.3 Błędy i pamięć

- Dla kanału: `errors` (nieudane żądania i odrzucone wartości od startu) i `last_error` (`timeout`, `crc`,
  `frame`, `exception` z `last_exception`, `aborted`, `queue_full`, `bus_off`, `out_of_range`). Błąd jest
  zapisywany w dzienniku raz, do następnego sukcesu.
- `/api/plugins/state` → `modbus`, `/api/status` → `modbus`. Strona Status wymienia: nieużyty plik kanałów, brak
  pamięci, kanały bez danych, kanały z błędami i błędne powiązania.
- Stan roboczy (ok. 15 KB z kopią migawki) jest przydzielany w PSRAM tylko wtedy, gdy konfiguracja ma kanały.
  Kopia zapisanego pliku dla strony WWW (ok. 4 KB, PSRAM) jest trzymana zawsze.
- Kanały edytuje się w zakładce „Źródła”, w części „Modbus”.

## 16. Limity płytek

| Limit | Waveshare Touch-LCD-4.3 | DevKitC | Waveshare RS485-CAN | KC868-A2v3 | KC868-A8 |
|---|---|---|---|---|---|
| kanały pinów ESP32 (`esp32_channels`) | 8 | 8 | 8 | 12 | 6 |
| ekspandery PCF857x (`pcf_instances`) | 10 | 10 | 10 | 10 | 2 |
| magistrale RS485 (`bus_max.uart`) | 2 | 2 | 2 | 2 | 0 |
| magistrale 1-Wire (`bus_max.onewire`) | 1 | 4 | 4 | 4 | 1 |
| własne magistrale I2C (`bus_max.i2c_own`) | 1 | 2 | 1 | 1 | 0 |
| czujniki 1-Wire razem / na hub | 160 / 20 | 160 / 20 | 160 / 20 | 160 / 20 | 160 / 20 |
| kanały MQTT | 16 | 16 | 16 | 16 | 16 |
| kanały Modbus | 32 | 32 | 32 | 32 | 0 |
| tematy sesji podsłuchu MQTT | 16 | 16 | 16 | 16 | 16 |

Wartości pochodzą z `src/bsp/boards/<płytka>/board_spec.h` (obraz pełny; KC868-A8 z modułem N16R2 od 1.36.0).

## 17. Testy

Testy natywne (`pio test -e native`) obejmują logikę z `lib/plugins/` i `lib/modules/grenton_devices`:

- tabelę płytki: role, powtórzenia, możliwości pinów,
- funkcje płytki: pin funkcji wolny tylko w trybie `gpio`, nieznany tryb odrzucony,
- skan I2C: właściciel adresu, łączenie w zakresy, brak odpowiedzi pod adresem ekspandera,
- przydział zasobów: pin z rolą, konflikt przy zapisie i przy starcie, adres I2C płytki,
- konfigurację: tryb, którego pin nie obsługuje, pin rozruchowy jako wyjście, inna płytka, wersja schematu,
- powiązania: składnia `target`, zgodność rodzajów, nieistniejący kanał, nieaktualny `rev`,
- scalanie zdarzeń wejścia, tłumienie odbić i odwrócenie,
- MQTT (`test_mqtt_model`, `test_mqtt_inspect`), 1-Wire (`test_onewire_model`), Modbus i RS485.

## 18. Czego nie ma

- Dodawania i usuwania wtyczek na stronie WWW; tras `POST` i `DELETE /api/plugins`, `/api/plugins/action`
  i `/api/plugins/inbound`.
- Wtyczki REST.
- Ogólnego opisu pól formularza dla pól tekstowych i sekretów: MQTT, 1-Wire i Modbus mają własne pliki
  i własne edytory na stronie.
- Wyjścia MQTT typu „przycisk”: katalog modułów nie ma takiego portu.
- Certyfikatu CA brokera MQTT w kopii ustawień.
- 1-Wire: zasilania pasożytniczego, trybu overdrive, alarmów i zapisu rozdzielczości czujnika.
- Biblioteki esp-modbus: uruchamia własne zadania w pamięci wewnętrznej i nie pozwala ustawić parametrów portu
  dla pojedynczego obiektu.
