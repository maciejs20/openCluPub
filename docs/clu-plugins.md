# Wtyczki podpięć (`plugins`) – projekt

Projekt wersja 3 (2026-10-09). Decyzje operatora w rozdz. 10, stan wdrożenia w rozdz. 11.

## 1. Cel

Wejścia i wyjścia modułów TF-Bus emulowanych przez openClu (D-22, `docs/grenton.md` 8.2–8.3) trzeba
połączyć ze światem zewnętrznym. Źródłem i celem może być pin ESP32, później MQTT, REST, czujnik
1-Wire, układ I2C. Każde takie źródło to osobna **wtyczka podpięć** w podkatalogu
`src/plugins/<id>/`. Pierwsza wtyczka to `esp32` (piny sterownika).

Wymagania operatora (2026-10-09):
1. Nowa zakładka WWW „Wtyczki” (decyzja 2026-10-09; w poleceniu „Plugins”). Pierwsza pozycja to „ESP32”.
2. Na stronie ESP32 dostępne piny podpina się pod porty modułów z zakładki „Moduły”.
3. Pinów używanych przez płytkę do ważnych zadań nie da się podpiąć.
4. Każdy pin pokazuje swój bieżący stan.
5. Strona ma być wygodna i funkcjonalna.
6. Projekt jest gotowy na wiele innych wtyczek (MQTT, REST, 1-Wire, ekspander I2C i dalsze).
7. Wtyczka, która zajmuje pin (1-Wire, I2C), zabiera go z listy dostępnej dla ESP32.
8. Listę pinów zablokowanych trzymamy w pliku `.h` nazwanym od płytki, nie w kodzie, bo openClu
   ma kiedyś działać na innych płytkach.
9. Wtyczki leżą w podkatalogach `plugins/`.
10. Wtyczki dodaje operator ręcznie. Domyślnie jest tylko ESP32, każdą inną dodaje użytkownik
    (2026-10-09).

### 1.1 Nazwy

W projekcie są już „wtyczki” Grentona (`lib/clu/clu_objects`, `docs/grenton.md` 8.1), czyli klasy
i moduły CLU widoczne w Object Managerze. Żeby się nie myliły:
- **wtyczka CLU** – klasa albo moduł Grentona (DIN, DOUT, Timer, IO_MODULE_DIN_8). Bez zmian.
- **typ wtyczki** – kod wtyczki wbudowany w firmware (`src/plugins/<typ>/`, jedna linia
  w rejestrze): `esp32`, `mqtt`, `onewire`, `pcf857x`… Sam typ nic nie robi i nie pojawia się
  na liście, dopóki operator nie doda wtyczki tego typu.
- **wtyczka podpięć** (w WWW „Wtyczki”, w kodzie `plugins`, `plugins::`) – dodany przez
  operatora egzemplarz typu, z własną nazwą, identyfikatorem i konfiguracją. Dostarcza
  **kanały**, czyli źródła i cele dla portów modułów. Domyślnie istnieje tylko jedna: `esp32`
  (wbudowana, nie da się jej usunąć). Typ może pozwalać na kilka egzemplarzy, np. dwa
  ekspandery PCF to dwie wtyczki `pcf1` i `pcf2`.
- **kanał** – jedno wejście albo wyjście wtyczki podpięć. Identyfikator ma postać
  `<wtyczka>/<kanał>`, gdzie `<wtyczka>` to identyfikator egzemplarza, np. `esp32/gpio6`,
  `mqtt/salon`, `pcf1/p3`. Nazwę kanału
  wtyczki o kanałach tworzonych przez operatora (MQTT, REST, 1-Wire) nadaje operator: krótko,
  `[a-z0-9-]`, do 16 znaków. Temat MQTT, URL albo ROM 1-Wire to opcje kanału, nie jego nazwa.
- **podpięcie** – port modułu (`SN`, `din0`) wskazuje kanał.

## 2. Fakty o sprzęcie (Waveshare ESP32-S3-Touch-LCD-4.3)

Na podstawie `HARDWARE.md` rozdz. 3–7. This chapter is the Waveshare board; the pins, buses and limits of every
board (DevKitC, KC868-A8) are in the board specs and [targets.md](targets.md).

| Zasób | Stan | Do czego się nadaje |
|---|---|---|
| GPIO6 (złącze „Sensor”, HY2.0 3P) | wolny | wejście cyfrowe, wyjście cyfrowe, wejście analogowe (ADC1_CH5, działa przy Wi-Fi), 1-Wire |
| GPIO11/12/13 (gniazdo microSD) | wolne, gdy funkcja „microSD” jest wyłączona (firmware dziś karty nie używa) | wejście i wyjście cyfrowe; podciąganie 10 kΩ na płytce (wejście aktywne niskim). Dostęp tylko przez gniazdo karty (adapter microSD → przewody) |
| GPIO19/20 (USB-C #2 albo CAN, wybór EXIO5) | **nieużywane** (decyzja 2026-10-09) | zostają jak dziś: EXIO5 = 1, piny idą do TJA1051. Nie jako GPIO; CAN jako zasób dla przyszłej wtyczki |
| GPIO8/9 (I2C, HY2.0 4P) | magistrala współdzielona z GT911 i CH422G | układy I2C o adresach spoza 0x14, 0x5D (GT911) oraz 0x20–0x27 i 0x30–0x3F (CH422G, zmierzone skanem 2026-10-09) |
| GPIO15/16 (RS485 przez SP3485) | RS485 bus `"uart":"board"` of the `rs485` plugin since 0.2.53 (15.1) | **nie jako GPIO**: złącze ma tylko A/B. GPIO15 steruje wejściem nadajnika (i kierunkiem), GPIO16 jest wyjściem odbiornika SP3485 – układ sam na nim wymusza stan |
| DISP (EXIO2, podświetlenie) | właściciel: `power` (wygaszanie ekranu) | kanał „Podświetlenie” (wł./wył.) przez API `power`, nie przez bezpośredni zapis EXIO2 |
| GPIO0 (przycisk BOOT) | **zablokowany** | to też linia danych ekranu (G3, `kLcdData[6]`). Kontroler LCD cały czas nią steruje. BOOT tylko zwiera ją do masy (i psuje wtedy jeden bit koloru), więc nie da się go odczytać jako wejścia |
| GPIO43/44 (UART0) | konsola i wgrywanie (CLAUDE.md §10) | zablokowane |
| EXIO0, EXIO6, EXIO7 (CH422G) | niepodłączone, nie wychodzą na złącze | pomijamy (decyzja 2026-10-09) |
| pozostałe GPIO | ekran RGB, dotyk, piny rozruchowe | zablokowane |

Wnioski:
- **Na tej płytce wtyczka ESP32 ma 4 piny: GPIO6 i GPIO11–13** (funkcja microSD domyślnie
  wyłączona, decyzja 2026-10-09). Do tego dochodzi kanał „Podświetlenie”. Projekt jest pisany pod płytki z wieloma wolnymi
  pinami. Strona pokazuje też piny zablokowane, razem z przyczyną.
- Piny, które zależą od funkcji płytki (microSD, USB/CAN), opisuje model **funkcji płytki** (3.3).
- **Ekspander PCF8574/PCF8575 nie zmieści się na magistrali tej płytki.** Skan z 2026-10-09
  (0.1.86) pokazał, że CH422G potwierdza każdy adres 0x20–0x27 i 0x30–0x3F (`HARDWARE.md`
  rozdz. 4, Z-18). Na tej płytce wtyczka I2C zajmuje dwa wolne piny jako **własną magistralę**
  (drugi kontroler I2C ESP32-S3): GPIO11/12, mają już podciąganie 10 kΩ (funkcja microSD
  wyłączona). Tam wszystkie adresy są wolne (4.3). Na innych płytkach ekspander może być na
  magistrali płytki pod adresem, którego płytka nie zajmuje.

## 3. Opis płytki: plik `.h` nazwany od płytki

### 3.1 Pliki

```
src/bsp/board.h                                  – bsp constants derived from the selected board spec
src/bsp/boards/board_select.h                    – board selection (OPENCLU_BOARD / OPENCLU_VARIANT flags)
src/bsp/boards/waveshare_s3_lcd43/board_spec.h   – this board: pin table, features, limits, variants
lib/core/board_spec/                             – spec types, lookups, validate()
```

- Płytkę wybiera flaga kompilacji w `platformio.ini` (`-DOPENCLU_BOARD=waveshare_s3_lcd43 -DOPENCLU_VARIANT=n16r8`).
  Bez flagi kompilacja kończy się `#error`.
- **Jedno źródło dla pinów.** Plik płytki ma jedną tabelę wszystkich GPIO. Każdy wpis mówi,
  do czego pin służy. Stałe używane przez `bsp` (`kI2cSda`, `kLcdData[]`, `kTouchInt`…) są
  wyliczane z tej tabeli po roli (`pin_of(Role::I2cSda)`), a nie wpisywane osobno. Nowy
  sterownik płytki musi więc dopisać rolę do tabeli, a pin z rolą nie może być wolny.

```cpp
// Typy: lib/plugins/plugins_model/board_types.h (logika bez sprzętu; plik płytki z nich korzysta).
// As built since 0.2.28: lib/core/board_spec/src/board_types.h (namespace board_model); the board file is
// src/bsp/boards/<board>/board_spec.h with kPins, kSpec.id, kI2cReserved; PinCap is 16-bit and adds UART TX/RX,
// I2C and NoPull. The sketch below is the 0.1.116 design.
enum class Role : uint8_t { None, LcdData, LcdSync, LcdPclk, LcdDe, TouchInt, I2cSda, I2cScl,
                            Uart0Tx, Uart0Rx, SdSpi, Rs485Tx, Rs485Rx, UsbCan, … };
enum PinCap : uint8_t { kCapDin = 1, kCapDout = 2, kCapAin = 4, kCapOneWire = 8 };
struct BoardPin
{
  uint8_t gpio;
  Role role;               // None = pin dla wtyczek
  uint8_t caps;            // co wolno, gdy role == None
  bool strapping;          // pin rozruchowy: tylko wejście, ostrzeżenie w WWW
  const char *connector;   // „Sensor (HY2.0 3P)”; pusty, gdy pin nie wychodzi na złącze
  const char *reason;      // dla role != None: po polsku, do WWW („ekran RGB – G3”)
};
inline constexpr char kBoardId[] = "waveshare-s3-lcd43";
inline constexpr BoardPin kBoardPins[] = { … };
// Adresy zajęte przez układy płytki, z nazwą do WWW (skan 2026-10-09, HARDWARE.md ch. 2.4).
struct I2cRange { uint8_t first; uint8_t last; const char *owner; };
inline constexpr I2cRange kI2cBoardDevices[] = {
  {0x14, 0x14, "GT911 (dotyk, adres zapasowy)"}, {0x5D, 0x5D, "GT911 (dotyk)"},
  {0x20, 0x27, "CH422G (ekspander płytki)"}, {0x30, 0x3F, "CH422G (ekspander płytki)"},
};
// Zasoby magistral dla wtyczek (I2C wspólna, RS485 i CAN wyłączne): też w tej tabeli.
```

- `static_assert` sprawdza przy kompilacji, że każdy pin z rolą ma `caps == 0`, że numery GPIO
  się nie powtarzają i że każda rola potrzebna `bsp` ma pin.
- `HARDWARE.md` rozdz. 3 opisuje tę samą tabelę. Przy zmianie poprawiamy oba miejsca, jak dziś.

### 3.2 Druga ochrona w czasie pracy

Firmware sprawdza konfigurację wtyczek logiką w `lib/` przy każdym zapisie i przy każdym starcie.
Ręcznie poprawiony plik też nie obejdzie blokady:
- pin z rolą albo spoza tabeli: wtyczka nie startuje, błąd widać na pulpicie,
- tryb spoza `caps`: odrzucony, a pin rozruchowy jako wyjście jest odrzucony zawsze,
- plik zawiera `board`. Jeśli nie zgadza się z `kBoardId`, wtyczka nie startuje, a pulpit
  pokazuje „konfiguracja z innej płytki”. Na innej płytce `gpio6` to inny pin.

### 3.3 Funkcje płytki (piny warunkowo wolne)

Niektóre piny są zajęte tylko wtedy, gdy działa jakaś funkcja płytki. Plik płytki opisuje te
funkcje razem z pinami:

```cpp
struct BoardFunction
{
  const char *id;            // "sd"
  const char *title;         // „microSD”
  const char *const *modes;  // np. {"gpio", "sd"}; pierwszy = domyślny
  const uint8_t *pins;       // piny, które funkcja zajmuje w trybie innym niż "gpio"
  uint8_t gpio_caps;         // co wolno pinom w trybie "gpio"
  const char *note;          // „podciąganie 10 kΩ, dostęp przez gniazdo karty”
};
```

- W tabeli `kBoardPins` piny funkcji mają rolę `BoardFunction`. W trybie `gpio` przydział
  traktuje je jak wolne z `gpio_caps`. W każdym innym trybie są zajęte przez funkcję.
- Domyślny tryb na tej płytce: `sd` → `gpio` (karty dziś nie używamy; decyzja 2026-10-09).
- Tryb zapisujemy w konfiguracji płytki (`/plugins/board.json`), a nie w konfiguracji wtyczki.
  Zmiana działa po restarcie openClu, bo zmienia przypisanie pinów do sterowników.
  Restart wykonuje `supervisor::restart_later()` z nową przyczyną `RestartReason`.
- **Kanały funkcji panelu.** Podświetlenie (DISP) nie jest pinem wtyczki. Wtyczka ESP32
  pokazuje kanał `esp32/backlight` (`DigitalOut`). Kanał zgłasza żądanie do `power`
  (`power::request_backlight()`), a `power` zostaje właścicielem EXIO2. **Wyjście modułu
  przypisane do podświetlenia przejmuje ekran** (decyzja 2026-10-10, zastępuje „wygrywa ostatnie
  zdarzenie” z 2026-10-09): dopóki port DOUT ma `target` = `esp32/backlight`, ekran idzie tylko za
  jego wartością (1 – włączony, 0 – wygaszony, stan stosowany od razu po przypisaniu i po
  wczytaniu Lua). Wygaszanie po czasie nie działa, dotyk nie budzi ekranu, a ręczne „Wygaś
  ekran” i `POST /api/power` `screen_off`/`wake` dostają `inhibited`. Blokady ekranu (OTA, test
  dotyku) dalej trzymają go włączonym. Usunięcie przypisania oddaje ekran openClu: ekran się
  zapala, a wygaszanie liczy czas od nowa. Logika jest w `lib/power/power_policy` (`Policy::
  set_external_backlight`, `backlight_channel_update(…, exclusive)`) z testami.

### 3.4 Skan magistrali I2C (na stałe)

Skan zostaje w firmware na stałe (decyzja 2026-10-09). Przyda się zwłaszcza na innych płytkach,
gdzie trzeba sprawdzić, które adresy zajmuje płytka.

- **Kiedy:** przy starcie (`bsp::init()`, po uruchomieniu dotyku – jak w 0.1.86) i na żądanie
  z WWW. Skan przechodzi kolejno adresy 0x08–0x77 przez `i2c_bus::probe()`, każdy pod
  muteksem magistrali. Na pierwszym błędzie magistrali innym niż NACK skan się kończy
  i dostaje oznaczenie „niepełny”.
- **Wynik:** migawka w `bsp` pod muteksem z limitem czasu: mapa 128 bitów, czas skanu
  (od startu i data, gdy zegar jest ustawiony), `complete`, numer skanu. Dziennik ma pełną
  listę adresów, bez ucinania: po 30 adresów w wierszu, dalsze w wierszach `i2c scan (cont.):` (Z-19).
- **Ponowny skan:** WWW ustawia flagę (atomik). Skan wykonuje pętla aplikacji (rdzeń 1,
  priorytet 1), a po wdrożeniu wtyczek zadanie `cluio`. Nigdy handler HTTP. Ponowne żądanie
  w trakcie skanu nie uruchamia drugiego skanu.
- **Właściciel adresu** (czysta funkcja w `lib/plugins/plugins_model`, test natywny): dla każdego
  adresu, który odpowiada, ustala, czyj jest: układ płytki z `kI2cBoardDevices`, wtyczka
  (adres przydzielony w 4.3) albo „nieznane urządzenie”. Wtyczka, której przydzielonego
  adresu nie ma w wyniku skanu, dostaje ostrzeżenie „brak odpowiedzi”.
- **Własne magistrale wtyczek** (4.3) też można skanować: wynik ma pole `bus`
  (`board`, `i2c:<wtyczka>`). Skan własnej magistrali wykonuje zadanie `cluio`.

WWW, zakładka „Wtyczki”, sekcja „Płytka” (obok funkcji płytki i pinów):

```
Magistrala I2C płytki (GPIO8/9)             skan: 21:14:05, pełny     [Skanuj ponownie]
 0x14–0x5D …  ▸ 0x20–0x27  CH422G (ekspander płytki)
              ▸ 0x30–0x3F  CH422G (ekspander płytki)
              ▸ 0x5D       GT911 (dotyk)
              ▸ 0x48       nieznane urządzenie
```

- Sąsiednie adresy tego samego właściciela łączymy w zakres. Nieznane urządzenie jest
  wyróżnione, bo to kandydat do podpięcia przez wtyczkę.
- Przycisk „Skanuj ponownie” wymaga logowania. Do czasu nowego wyniku pokazuje „skanowanie…”.
  Strona odpytuje wynik co 1 s, aż zmieni się numer skanu, najdłużej przez
  `cfg::kI2cScanUiWaitMs`.
- Skan niepełny: baner z adresem i przyczyną błędu.

## 4. Architektura

### 4.1 Warstwy i katalogi

```
lib/plugins/plugins_model/        – logika bez sprzętu: typy płytki i kanałów, przydział zasobów,
                               walidacja konfiguracji i podpięć, schemat pól, odbicia styku, JSON
src/core/fs/                 – montowanie LittleFS (przeniesione z grenton/files) – krok 1
src/plugins/
  plugins.h              – jedyny nagłówek publiczny modułu
  registry.cpp               – lista wtyczek (jedna linia na wtyczkę)
  host/                      – zadania, przydział zasobów, pliki konfiguracji, most do grenton
  esp32/                     – wtyczka ESP32 (GPIO, ADC)
  mqtt/, onewire/, pcf857x/, rs485/, modbus/ – kolejne wtyczki, każda w swoim podkatalogu (0.2.57; no rest/)
src/web/api_plugins.cpp      – trasy /api/plugins*
web/js/plugins.js            – zakładka „Wtyczki”
```

Zależności (CLAUDE.md §1): `app → plugins → grenton (API publiczne), core, bsp, lib`.
`grenton` nie zna `plugins`. Wtyczka nie zna LVGL ani Lua. Nowy wyjątek od kierunku
zależności: `power` woła `plugins::shutdown()` przed głębokim snem (4.6). Opisujemy go
w nagłówku `power` obok `ui::set_active()` i `net::shutdown()`.

`core/fs`: dziś LittleFS montuje `grenton/files/file_store` w `/grenton`. Bez przeniesienia
`plugins` zależałby od plików wewnętrznych `grenton`, co narusza §1. To decyzja
architektoniczna (D-24 w `docs/grenton.md` przy wdrożeniu), nie wybór operatora.

### 4.2 Wtyczka – interfejs

Rejestr **typów** powstaje w czasie kompilacji (ESP32 nie ładuje kodu w locie,
`docs/grenton.md` 8.1). **Wtyczki** (egzemplarze) tworzy host przy starcie z plików
`/plugins/<id>.json` (4.7). Operator dodaje i usuwa je w WWW. Wbudowana wtyczka `esp32`
powstaje zawsze, także bez pliku, z konfiguracją domyślną (wszystkie piny wyłączone).

- Typ udostępnia fabrykę `create()`, która zwraca egzemplarz z puli w PSRAM
  (`std::unique_ptr` z `std::nothrow`, wynik sprawdzany). Egzemplarze powstają tylko przy
  starcie i przy dodaniu przez operatora, nie w pętli pracy. Usunięcie: `stop()`, zwolnienie
  zasobów, usunięcie pliku, zwolnienie pamięci, wszystko w zadaniu hosta.
- Limity: `max_instances` typu (`esp32`, `mqtt`, `onewire`, `modbus`: 1, wbudowane; expanders up to the board limit,
  `plugins::build_limits()`); there is no global instance constant.
- Identyfikator egzemplarza: `[a-z0-9-]`, do 16 znaków, unikalny. Domyślnie `<typ><n>`
  (`pcf1`), operator może go zmienić tylko przy dodawaniu. Zmiana później unieważniłaby
  podpięcia w `devices.json`.

Bez wyjątków i RTTI.

```cpp
namespace plugins
{
enum class ChannelKind : uint8_t { DigitalIn, DigitalOut, ValueIn, ValueOut };
enum class Lane : uint8_t { Fast, Slow };     // które zadanie woła poll()

struct PluginType
{
  const char *type;             // "esp32", "pcf857x"
  const char *title;            // "ESP32 – piny sterownika"
  const char *description;      // do okna „Dodaj wtyczkę”: co robi, jakie zasoby zajmie
  bool builtin;                 // true: istnieje zawsze, nie da się dodać drugiej ani usunąć
  uint8_t max_instances;
  std::unique_ptr<Plugin> (*create)();  // pusty przy braku pamięci (new std::nothrow, PSRAM)
  uint16_t schema;              // wersja pliku konfiguracji
  bool dynamic_channels;        // kanały dodaje operator (MQTT, REST, 1-Wire)
  Lane lane;
  const FieldSpec *plugin_fields;   // pola wtyczki (np. adres brokera)
  const FieldSpec *channel_fields;  // pola kanału (tryb, podciąganie, temat…)
};

class Plugin
{
public:
  virtual ~Plugin() = default;
  virtual const PluginType &type() const = 0;
  virtual const char *id() const = 0;         // identyfikator egzemplarza: "esp32", "pcf1"
  // Sprawdzenie konfiguracji (logika w lib/plugins/plugins_model) i lista zasobów, których wtyczka chce.
  virtual ConfigResult configure(JsonObjectConst cfg, ResourceClaims &claims) = 0;
  virtual bool start() = 0;      // po przydziale zasobów
  virtual void stop() = 0;       // changed outputs off (4.6), then the resources are released
  virtual size_t channel_count() const = 0;
  virtual bool channel_at(size_t i, ChannelView &out) const = 0;
  // Jeden krok pracy. Lane::Fast: najwyżej cfg::kCluPluginFastStepMaxMs; Lane::Slow: maszyna
  // stanów, każdy krok ograniczony czasem, długie czekanie (konwersja 1-Wire, odpowiedź HTTP)
  // przez stan „czekam do t”, nie przez blokowanie.
  virtual void poll(uint32_t now_ms, PortIo &io) = 0;
  virtual void state(JsonObject out) const = 0;    // stan kanałów do WWW
  virtual void issues(IssueSink &out) const = 0;   // nieprawidłowości do pulpitu
  // Akcja z WWW (np. "scan" w 1-Wire). Brak akcji: Unsupported.
  virtual ActionResult action(const char *name, JsonObjectConst args, JsonObject out);
  // Wartość przychodząca z zewnątrz (REST przychodzący), wołane z zadania hosta.
  virtual bool inbound(const char *channel, JsonObjectConst body);
};
}
```

- **Opis pól (`FieldSpec`)**: nazwa, etykieta po polsku, typ (`bool`, `int`, `enum`, `text`,
  `secret`, `gpio`), zakres i wartości dozwolone, warunek widoczności (np. `debounce_ms` tylko
  w trybie `din`). Walidację w `lib` i formularz w WWW buduje się z tego samego opisu. Dzięki
  temu nowa wtyczka zwykle nie potrzebuje własnego JS. Własny JS jest wyjątkiem, opisanym
  w projekcie wtyczki.
- **Dwa zadania na wszystkie wtyczki** (the sampler task `dinsamp` of 0.2.22–0.5.4 is gone, Z-752), a nie zadanie na wtyczkę (stosy w PSRAM na wariantach z PSRAM, w SRAM bez niej, CLAUDE.md §4):
  - `cluplug` (rdzeń 0, priorytet 6 nad `httpd` od 0.5.10, Z-770; długie prace na priorytecie 1; okres
    `cfg::kCluPlugFastPeriodMs` = 10 ms):
    wtyczki `Lane::Fast` (GPIO, ADC, PCF857x expanders and own I2C buses). Wystarcza na odbicia styku przycisku.
    Every input pin is sampled on every pass, every 10 ms (`board_spec.h` `pin_sample_ms`, operator 2026-10-19,
    Z-752; 10 ms 2026-10-20, Z-770; the pass runs on the tick grid; tolerance 3 periods, `sampler.missed`).
  - `cluio` (rdzeń 0, priorytet 1): wtyczki `Lane::Slow`: MQTT, 1-Wire, RS485, Modbus
    (0.2.57). Wszystkie są maszynami stanów. Klient MQTT, który nie umie pracować krokami,
    wymaga osobnego uzasadnienia przy jego wdrożeniu.
  - Oba: `supervisor::register_task()`, `feed()` w każdym obiegu, `mark()` przed `poll()`
    każdej wtyczki (`Stage::CluPluginPoll`), wpisy w `cfg::kTask*` i `supervisor::Task`.
- Nowy typ wtyczki = podkatalog + jedna linia w `registry.cpp` + jego testy w `lib`.
  Pojawia się w oknie „Dodaj wtyczkę”, ale na liście wtyczek dopiero po dodaniu przez operatora.

### 4.3 Resource allocation (`lib/plugins/plugins_model`, pure logic)

`resource_alloc.{h,cpp}` (0.2.39): input = the board spec, the board function modes and the `ResourceClaims` of
every plugin (the ESP32 channels first – the existing owner – then the buses built by `bus_config.{h,cpp}`); output
= `AllocResult{error, plugin, resource}` with the warnings, or the list of conflicting pins (`find_pin_conflicts`).
The per-pin check of an ESP32 channel mode (`check_pin_alloc`) lives in the same file.

Claim kinds: `Pin{gpio, use}` with use `Din`, `Dout`, `Ain`, `OneWire`, `UartTx`, `UartRx`, `UartDe`, `I2cSda`,
`I2cScl`, `ExpanderInt`; `Uart{unit | board}`; `I2cController{n}`; `I2cAddr{bus, addr, chip}`; `RmtPair{n}` (one
per 1-Wire bus). A disabled bus is checked against the board but owns nothing.

| Rule | Error (Polish text under the field) |
|---|---|
| 1 pin in the board table | `NotInTable` „GPIO{n} nie jest wyprowadzony na tej płytce” |
| 2 role None, or a board function pin in mode `gpio` | `HasRole` „GPIO{n} jest zajęty przez płytkę: {powód}”; `FunctionBusy` „GPIO{n} należy do funkcji płytki „{tytuł}” – przełącz ją na „GPIO”” |
| 3 the use needs its capability; `Ain` only where the spec gives it (ADC1) | `CapsMismatch` „GPIO{n} nie może być {wejściem / wyjściem / wejściem analogowym / magistralą 1-Wire / linią TX / linią RX / linią I2C}” |
| 4 boot pin: outputs, DE, TX, SDA/SCL, 1-Wire refused; inputs allowed | `Strapping` „GPIO{n} to pin rozruchowy – nie może być {użycie}”; warning `strapping_input` |
| 5 pin without a pull-up (`kCapNoPull`): 1-Wire / I2C refused; Din warned | `NoPull` „GPIO{n} nie ma podciągania – nie nadaje się na {1-Wire / I2C}”; warning `no_pull` |
| 6 a pin once across plugins (the earlier owner keeps it) | `PinTaken` „GPIO{n} jest już używany: {właściciel}”; „TX i RX muszą być różnymi pinami” / „SDA i SCL muszą być różnymi pinami” |
| 7 bus counts against min(`bus_max`, plugins in the build); the board UART holds its unit (Waveshare UART1 of 2) | `TooManyBuses` „najwyżej {max} magistral {RS485 / 1-Wire / I2C} na tej płytce” |
| 8 a UART unit once, UART0 never | „UART{n} jest już używany: {właściciel}” (UART0: „konsola”; the board unit: „RS485 płytki”) |
| 9 I2C address: not a board chip's on the board bus, once per bus, in the chip range (PCF8574/PCF8575 0x20–0x27, PCF8574A 0x38–0x3F) | „adres 0x{aa} należy do układu płytki: {właściciel}”; `I2cAddrTaken` „adres 0x{aa} jest zajęty na tej magistrali: {id}”; „{układ} ma adresy 0x20–0x27” / „0x38–0x3F” |
| 10 serial: baud 1200…115200 (the eight standard rates), parity none/odd/even (GATE enum 0/1/2), stop 1/1.5/2 (0/1/2) | „prędkość: 1200–115200 b/s”, „nieznana parzystość”, „nieznana liczba bitów stopu” (checked when the list is parsed) |
| 11 variant limits: active analog inputs ≤ ADC1 pins of the table | „za dużo wejść analogowych: najwyżej {n} na tej płytce” |
| – a bus pin an ESP32 channel owns | `Esp32Channel` „GPIO{n} jest kanałem wtyczki ESP32 – najpierw ustaw ten kanał na „wyłączony”” (409) |

Texts not given by the rules (own wording, 0.2.39): „nie ma UART{n} na tej płytce” (a unit the board does not have),
„najwyżej {n} ekspanderów na tej płytce” (expander count) and the list format texts of `bus_error_text()`.

- Plugins of this build (`plugins::kBuild*Plugins`, 0.2.57): RS485 up to `board_model::kMaxRs485Buses`, 1-Wire up to
  `onewire_model::kBusMax`, own I2C buses and expanders up to the board maximums – `PUT /api/board/buses` accepts
  every list within the board's `bus_max`.
- The ESP32 plugin shows as channels only pins without a role that no other plugin took; a pin of another plugin
  shows as „zajęty przez 1-Wire” and cannot be chosen.
- Conflict on save: the existing owner wins, the new save is refused with a Polish message (409 for an ESP32
  channel). Conflict at start from the files: both plugins lose the resource, the conflict is on the dashboard
  (`/api/status` → `board_resources`). Nothing is guessed.
- A change of owner at run time always goes: `stop()` of the old plugin (the output goes off, 4.6) → release →
  allocation → `start()` of the new one.
- The board I2C bus goes through `bsp` (`i2c_bus` with a lock and a time limit; on Waveshare the lock order
  `ch422g` → `i2c_bus`); it is shared (address exclusive, the board addresses always taken). An own bus takes two free
  pins and an I2C controller (Arduino `Wire`/`Wire1`) with its own mutex, all addresses free (14.1). PCF857x inputs
  are sampled by the cluplug pass every 10 ms, the chip read only when its INT line is low (14.3).

### 4.4 Podpięcia: jedno źródło prawdy w `devices.json`

Podpięcie zapisujemy w liście modułów, w polu portu `ports.<id>` (`docs/grenton.md` 8.3).
Konfiguracja wtyczki trzyma tylko ustawienia kanałów (tryb, podciąganie, temat MQTT…).
Uzasadnienie:
- jedno miejsce zapisu, więc nie ma dwóch list do uzgadniania,
- port wejściowy ma z definicji jedno źródło (jedno pole `target`),
- zmiana SN modułu w zakładce „Moduły” zabiera podpięcia ze sobą (są wewnątrz wpisu modułu),
- `grenton` nie musi znać `plugins`. Cel `esp32/gpio6` jest dla niego tekstem
  o sprawdzonej składni. Czy kanał istnieje i czy pasuje rodzajem, sprawdza `plugins`
  (zależy od `grenton`, więc wolno mu czytać listę modułów).

Znaczenie pola `target` portu:

| `target` | Wejście (DIN) | Wyjście (DOUT, wartość) |
|---|---|---|
| pusty | brak źródła (do 0.1.183 przycisk na ekranie; zakładkę „Moduł” usunięto w 0.1.200) | brak odbiorcy (do 0.1.183 wskaźnik na ekranie) |
| `button3`, `led.3` | wskazany element ekranu | wskazany element ekranu |
| `esp32/gpio6` (kanał wtyczki) | tylko kanał | kanał |

- `grenton_devices::kTargetMax` rośnie z 16 do 33 (wtyczka 16 + `/` + kanał 16). Lista
  zajmie ok. 28 KB, w PSRAM, tak jak dziś.
- Zgodność rodzajów sprawdza `lib/plugins/plugins_model`:

| Kanał | Port modułu (`PortKind`) |
|---|---|
| `DigitalIn` | `In` |
| `DigitalOut` | `Out` |
| `ValueIn` | `In` przez próg (patrz niżej), w przyszłości `Value` |
| `ValueOut` | `Out` albo `Value` |

- **Wartość analogowa na wejściu cyfrowym** (decyzja 2026-10-09): moduł IO nie przyjmuje
  wartości analogowych, więc kanał analogowy (ADC GPIO6, temperatura 1-Wire, liczba z MQTT)
  podpięty pod wejście dostaje próg i histerezę jako opcje kanału i daje 0/1. Gdy powstanie
  moduł „Analog” (wtyczka CLU z katalogu OM), ten sam kanał podepniemy pod jego port `Value`
  bez progu. Próg z histerezą to czysta funkcja w `lib/plugins/plugins_model` z testem.
- Jedno wyjście modułu ma najwyżej jeden kanał (decyzja 2026-10-09). Wskaźnik na ekranie nie
  jest kanałem: tylko pokazuje stan.
- Podpięcie wskazujące kanał, którego nie ma albo który jest wyłączony, nie jest kasowane
  po cichu. Port nie działa, a pulpit i obie zakładki pokazują ostrzeżenie.
- **Edycja z dwóch miejsc:** zakładka „Moduły” pokazuje przy każdym porcie jego podpięcie
  i pozwala je zmienić. Strona wtyczki pokazuje to samo od strony kanału. Obie zapisują ten sam
  `devices.json`. Lista dostaje numer wersji `rev`. Zapis z nieaktualnym `rev` dostaje 409
  i komunikat „Lista modułów zmieniła się – odśwież”. Dzięki temu dwie karty przeglądarki
  nie nadpiszą sobie zmian.

### 4.5 Przepływ danych

```
 zadanie cluplug/cluio            zadanie grenton
 poll(): zmiana wejścia ─► grenton::post_port_input(sn, port, value)
                             kolejka FreeRTOS w SRAM ─► cecha Value obiektu DIN, zdarzenia
 poll(): sterowanie    ◄─ grenton::port_outputs(snap) ◄─ migawka wyjść ◄─ zmiana DOUT w Lua
                          (najpierw atomowy seq, kopia tylko przy zmianie)
```

- `post_port_input()`: kolejka FreeRTOS o rozmiarze `cfg::kGrentonPortQueueLen`, w SRAM.
  Kolejne zmiany tego samego wejścia cyfrowego przed odbiorem scalamy do ostatniej wartości
  z licznikiem zboczy, żeby krótkie naciśnięcie nie zginęło. Przepełnienie: licznik
  i pozycja na pulpicie.
- `port_outputs()`: zadanie `grenton` zwiększa `std::atomic<uint32_t> seq` (w SRAM) przy każdej
  zmianie wyjścia. Wtyczka porównuje `seq` i tylko przy zmianie kopiuje migawkę pod muteksem
  z limitem czasu. Migawka jest w PSRAM, przydzielona raz.
- Zachowanie DIN zasilanego z pinu (odbicia, przytrzymanie, zdarzenia zależne od czasu, jeśli
  DIN je ma) najpierw sprawdzamy w `docs/clu-firmware/` (CLAUDE.md §4).
  Czego tam nie ma, o to pytamy operatora.
- Do 0.1.183 z tych funkcji korzystał też ekran (zakładka „Moduł”: przyciski DIN z zadania `ui`
  i ostatnia wartość każdego DIN w migawce). Zakładkę i te dodatki usunięto w 0.1.200 (ekran ESP
  to serwisowe minimum, CLAUDE.md §8); jedynym źródłem wejść są wtyczki.

### 4.6 Output levels (like IO_MODULE_DIN_8, since 0.2.37)

Operator decision 2026-10-14 „like IO_MODULE_DIN_8”: an output channel behaves like an output of a TF-Bus IO
module driven by the CLU; it has no safe value (the option `safe` was removed in 0.2.37; a file that still has it
is read without error and the key is dropped on the next save).

| Event | Output channels |
|---|---|
| power-up, ESP32 restart (watchdog, OTA, settings, `killme`) | **off** (pins go output-off when `cluplug` starts; before that the IDF default, an input without pull) |
| Lua reload, `req_reset`, project upload | openClu writes nothing by itself (levels kept while the new Lua loads); then **every** Lua write of a DOUT Value reaches the channel, also when the value is unchanged (`OnInit` `set(0, 0)` → off, like the CLU) |
| Grenton stop (emergency mode; `grenton_enabled` off up to 0.3.21 – the setting is gone since 0.3.22), CLU loss | **kept**: nothing written |
| channel config change (mode, invert, pin, pin owner) | the changed channel goes off; unchanged channels keep their level |
| output channel no DOUT port names | off |
| deep sleep | held, unchanged (decision 2026-10-09) |

Evidence. Module side: `docs/module-firmware/reference/io-module-din-8.md` §4.1 (startup: GPIO low = all outputs
off), §4.2 (outputs keep their state when the CLU disappears and when it returns, no fail-safe), §4.3 (outputs in
RAM only); `docs/module-firmware/conclusions.md` „CLU loss”, „Persistence”. CLU side: a project upload or
`req_reset` reboots the CLU, which waits for its modules before Lua starts
(`docs/non-free/clu-firmware/code/topics/zwave-tfbus.c` `lSystem_InitTasks`); the OM-generated `OnInit` then writes
every DOUT (`DOUxxx:set(0, 0)`), and `lDoutClass_Value` sends SETOUT/CLROUT on every set, also an unchanged Value
(`docs/non-free/clu-firmware/code/topics/objects-io-automation.c` `lDoutClass_Value`). On a module reconnect the CLU
writes no output and takes Value from the module's STATUS.

Remaining difference: on the original a module that has no bus address yet when `OnInit` runs drops the frame and
keeps its output; openClu's modules are always present, so its outputs always follow `OnInit`.

Deep sleep: `plugins::shutdown()` with a time limit, called by `power`, enables the hold
(`gpio_hold_en` + `gpio_deep_sleep_hold_en`) of the output pins. After the wake-up `cluplug` drives the same level
and only then releases the hold, so the output does not blink. The backlight channel is not held (the screen is off
in deep sleep).

Decisions: `lib/plugins/plugins_model/src/output_policy.h`; applied by `src/plugins/esp32/esp32_plugin.cpp`.

### 4.7 Pliki i pamięć

- `/plugins/<id>.json` na LittleFS (`core/fs`), jeden plik na egzemplarz: błąd w jednym nie
  wyłącza reszty. Plik zawiera `type`, `name`, `schema` i `board`. Listę wtyczek tworzą pliki
  w katalogu. Plik z nieznanym typem (np. po zmianie firmware) nie znika: wtyczka jest na
  liście jako „nieznany typ” z ostrzeżeniem na pulpicie, a operator może ją usunąć.
- Zapis robi zadanie hosta, nigdy handler HTTP. Handler sprawdza ciało przez `lib`, przekazuje
  zadanie i czeka na wynik z limitem czasu (`WdtRequestGuard`, CLAUDE.md §3).
- Kopia ustawień (decyzja 2026-10-09): `/api/config/backup` zawiera też `/plugins/board.json`
  i `/plugins/<id>.json` (0.2.57: also the bus files `onewire.json`, `i2c.json`, `rs485-<n>.json`, `pcf<n>.json` and
  `modbus.json`) (z sekretami, jak dziś hasła ustawień). Przywracanie sprawdza je tą
  samą logiką co zapis z WWW. Plik z inną płytką (`board`) jest odrzucany z komunikatem.
- Sekrety (hasło MQTT, token REST) mają w API flagi `*_set` (CLAUDE.md §6). Pole `secret`
  w `FieldSpec` robi to samo dla każdej wtyczki.
- Dokumenty JSON i bufory stanu są w PSRAM i przydzielone raz przy starcie. Stosy `cluplug`
  i `cluio` są w PSRAM since 0.2.7 (internal RAM on a variant without PSRAM), ich rozmiar wynika z pomiaru znaku wody,
  z zapasem ≥ 2 KB.

### 4.8 ESP32 channel modes (0.2.42)

| Mode (file) | Web label | Kind (API) | Binds to | Options |
|---|---|---|---|---|
| `off` | wyłączony | – | – | – |
| `din` | wejście cyfrowe | `din` | DIN of IO_MODULE_DIN_8 / DIGITAL_INPUT_MINI_FM | `invert`, `pullup`, `debounce_ms` |
| `dout` | wyjście cyfrowe | `dout` | DOUT | – |
| `ain` (`"value": false`) | wejście analogowe – próg | `ain` | DIN (threshold with hysteresis on the raw 12-bit ADC) | `low`, `high` |
| `ain` + `"value": true` | wejście analogowe – napięcie (feature `adc_value`) | `value` | ANALOG_DIN AnalogIN `ain0`..`ain5` (AIN1–AIN6) | `scale_mv` |

Voltage channel (`lib/plugins/plugins_model/adc_value`, `src/plugins/esp32`): every 101 ms (the ANALOG_DIN
grid, `docs/module-firmware/reference/analog-din.md` 3.1) one `analogRead()` (ADC1, 12 dB, 12 bit), the ESP-IDF
calibration (curve fitting on ESP32-S3, line fitting on ESP32), terminal mV = ADC mV × `scale_mv` / 3300
(`scale_mv` 0 = the pin itself; default = the pin's `ain_full_scale_mv`), then the module's own chain:
`raw10 = clamp(floor(mV / 10 × 1024 / scale), 0, 1023)`, `v = raw10 × scale / 1024` (scale 1001 for AIN1–4, 501 for
AIN5–6), the module's calibration table, unit 0.01 V. Every sample goes to the AnalogIN (change threshold 0 of
the module; Sensitivity stays CLU-side). AIN7 (`ain6`, the supply) never takes a channel. Range rule: the channel
range R (`scale_mv`, or 3300 mV) against the port full scale F (10050 / 5050 mV): R > F or 2·R < F is the binding
issue `range_mismatch` (dashboard „Zakres wejścia analogowego”). Any other port is `kind_mismatch`. The voltage
channel counts as an analog input of rule 11 (at most the ADC1 pins of the board). Deviation A-57.

Pin flag `kCapActiveLow` (caps bit 256, 0.5.17, Z-794): the input reads low when active (an optocoupler input pulled
to GND by a closed contact, KC868-A2v3 DI1/DI2); the web pin table shows it as „aktywne niskim” and the factory ESP32
configuration starts a fixed input on such a pin with `invert` true (closed = 1). Locked board bindings
(`FixedBinding::locked`, KC868-A2v3 K1/K2/DI1/DI2, operator 2026-10-23): the channel keeps `dout` (output port) or
`din` with the factory `invert` (input port); a client write or backup restore with another mode or invert is
refused („kanał jest na stałe podpięty do modułu płytki – nie można zmienić jego ustawień”), a hand-edited
file is brought back at start; since 0.14.5 `pullup` and `debounce_ms` are locked to their factory values too
(op. 2026-11-10). Pin channels: the first
`esp32_channels` free pins of the table (8 on the S3 boards, 6 on the KC868-A8, 12 on the KC868-A2v3; at most 16).

## 5. WWW

### 5.1 Zakładka „Wtyczki”

Strona służy najpierw do konfiguracji, a dopiero potem do podglądu stanu. Jest mobile-first,
ma jasny i ciemny motyw, nie korzysta z CDN i używa istniejących klas `.pane`, `.mod-card`
i `.chip`.

- **Zakładki strony:** `.tabs` ma dziś na sztywno 4 kolumny (`style.css` w. 203 i 225).
  Zmieniamy to na liczbę kolumn zależną od liczby zakładek, a na wąskim ekranie na przewijanie
  poziome z `scroll-snap`. Sprawdzamy przy 360 px.
- **Lista wtyczek:** tylko wtyczki dodane przez operatora (domyślnie jedna: ESP32). Każdy
  wiersz ma nazwę, typ, włącznik, liczbę podpiętych kanałów i ostrzeżeń. Gdy jest tylko
  ESP32, strona otwiera od razu jej widok.
- **„Dodaj wtyczkę”:** okno z typami z rejestru. Przy każdym typie jest opis, zasoby, które
  zajmie (np. „2 wolne piny na magistralę I2C”), i liczba egzemplarzy (`pcf857x`: 1 z 4).
  Typ, którego nie da się dodać, jest nieaktywny z powodem: limit, brak wolnych pinów, typ
  wbudowany. Po wyborze operator podaje nazwę i identyfikator (podpowiedź `pcf1`). Strona
  otwiera nową wtyczkę z konfiguracją domyślną i wyłączoną: najpierw ustawienia, potem
  włączenie.
- **Usuwanie wtyczki:** przycisk w widoku wtyczki (poza ESP32). Okno potwierdzenia pokazuje
  podpięcia, które przestaną działać („3 porty wskazują pcf1”). Podpięć nie kasujemy po
  cichu: zostają w `devices.json` jako ostrzeżenia (4.4).
- **Widok wtyczki:** formularz pól wtyczki (z `plugin_fields`), lista kanałów (z
  `channel_fields`), „Dodaj kanał” przy `dynamic_channels`, przyciski akcji (np. „Skanuj
  magistralę”), „Zapisz”.
- **Kanał, ekran ≥ 680 px:** wiersz tabeli. Kolumny: Kanał (pin, złącze), Tryb, Podpięty do,
  Stan, a na końcu przycisk opcji (rozwija opcje pod wierszem).
- **Kanał, ekran < 680 px:** karta `.mod-card`. W nagłówku pin, złącze i stan, poniżej tryb
  i podpięcie, opcje zwinięte w `<details>`.
- **„Podpięty do”:** jeden `<select>` z `<optgroup>` na moduł (nazwa i SN z „Moduły”).
  Pokazuje tylko porty zgodne z trybem. Port zajęty przez inny kanał lub ekran jest
  `disabled` z opisem („zajęty: MQTT salon”). Etykieta portu zawiera nazwę z drzewa projektu,
  jeśli openClu ją zna (F-45, CLAUDE.md §4), np. `din0 – x100000003_DIN_01`.
- **Stan:** zawsze tekst („1 – wysoki”, „23,4 °C”, „—”) z kropką jako dodatkiem. Pokazuje też
  czas ostatniej zmiany. Wyjście pokazuje stan zadany przez Lua i stan pinu. Gdy się różnią,
  wiersz ma ostrzeżenie.
- **Odświeżanie:** `GET /api/plugins/state` co 1 s. Odświeżana jest tylko komórka stanu
  (`textContent`), bez przebudowy DOM, więc nie gubi fokusu ani otwartej listy. Odpytywanie
  zatrzymuje się na innej zakładce i przy `document.hidden`, tak jak w `status.js`.
- **Niezapisane zmiany:** przycisk „Zapisz” jest wyróżniony. Przejście do innej wtyczki lub
  zakładki pyta „Odrzucić zmiany?”.
- **Piny zablokowane:** zwinięta sekcja „Zajęte przez płytkę” z przyczyną przy każdym
  pinie oraz „Zajęte przez inne wtyczki” z nazwą właściciela.
- **Funkcje płytki** (3.3): sekcja nad listą pinów ESP32, np. „microSD: karta / piny GPIO11–13”.
  Przy każdej funkcji: uwaga z pliku płytki (podciąganie, sposób dostępu). Zmiana wymaga restartu, więc strona pokazuje „Zapisz i uruchom ponownie”.

Stany strony:

| Stan | Co widać |
|---|---|
| ładowanie | szkielet listy, bez migania pustego stanu |
| brak modułów | „Brak modułów – dodaj moduł w zakładce Moduły” z odnośnikiem; lista „Podpięty do” nieaktywna |
| brak wolnych pinów | „Ta płytka nie ma wolnych pinów” + sekcja pinów zablokowanych rozwinięta |
| wtyczka nie wystartowała | baner błędu z przyczyną (plik, konflikt, inna płytka) nad listą kanałów |
| brak logowania przy zapisie | ten sam komunikat i przebieg co w Ustawieniach |
| błąd walidacji | pole oznaczone, komunikat po polsku z API |

### 5.2 Zakładka „Moduły”

Każdy port w karcie modułu pokazuje swoje podpięcie („din0 ← ESP32 GPIO6”, z odnośnikiem
do wtyczki) i pozwala je zmienić tą samą listą co na stronie wtyczki. Odpowiada to na pytanie
„co steruje tym portem?” bez przeglądania wszystkich wtyczek.

Since 0.1.257 the 1-Wire sensors (ONE_WIRE) have no module row: they are bound in the table „Czujniki 1-Wire”
of their hub module (13.6).

### 5.3 Pulpit (Przegląd)

Sekcja „Wtyczki” i pozycje w liście nieprawidłowości (CLAUDE.md §7):
- wtyczka nie wystartowała (plik, konflikt zasobów, pin zablokowany, inna płytka),
- podpięcie do nieistniejącego albo wyłączonego kanału, niezgodny rodzaj,
- błąd wejścia/wyjścia (I2C, 1-Wire, sieć) z licznikiem, przekroczenia blokady I2C,
- przepełnienie kolejki wejść.

## 6. API

Design of 0.1.116; the routes as built (including `PUT /api/board/buses`, the `/api/plugins/onewire/*` routes,
`PUT /api/plugins/mqtt/ca`, `?bus=` on the I2C routes) are in [api.md](api.md). Not built: `POST`/`DELETE
/api/plugins`, `/api/plugins/action`, `/api/plugins/inbound`.

| Metoda | Ścieżka | Opis |
|---|---|---|
| GET | `/api/plugins` | wtyczki dodane przez operatora (`id`, `type`, nazwa, `enabled`, stan, liczba kanałów, podpięć i ostrzeżeń) oraz typy z rejestru (opis, `FieldSpec`, `max_instances`, liczba egzemplarzy, czy można dodać i dlaczego nie) |
| POST 🔒 | `/api/plugins` | dodanie wtyczki: `type`, `id`, `name`; konfiguracja domyślna, wyłączona |
| DELETE 🔒 | `/api/plugins?id=…` | usunięcie wtyczki (nie `esp32`); odpowiedź zawiera listę podpięć, które przestały działać |
| GET | `/api/plugins/config?id=…` | konfiguracja wtyczki (sekrety jako `*_set`) + zasoby zajęte przez inne wtyczki |
| PUT 🔒 | `/api/plugins/config?id=…` | zapis konfiguracji (walidacja w `lib`, zapis w zadaniu hosta) |
| GET | `/api/plugins/state` | stan wszystkich kanałów (mały JSON, co 1 s) |
| POST 🔒 | `/api/plugins/action?id=…&do=…` | akcja wtyczki (np. `onewire` / `scan`) |
| POST 🔒 | `/api/plugins/inbound?ch=…` | wartość z zewnątrz dla kanału (REST przychodzący); jedna trasa dla wszystkich wtyczek |
| GET | `/api/board/pins` | tabela pinów płytki: rola, przyczyna, właściciel, `board`, funkcje płytki i ich tryby |
| PUT 🔒 | `/api/board/pins` | tryby funkcji płytki (3.3); zapis i restart przez `supervisor::restart_later()` |
| GET | `/api/board/i2c` | wynik ostatniego skanu każdej magistrali: `bus`, `seq`, czas, `complete`, adresy z właścicielem |
| POST 🔒 | `/api/board/i2c/scan?bus=board` | żądanie ponownego skanu (odpowiedź od razu, wynik przez GET) |

Do tego zmiany w istniejących trasach:
- `GET/PUT /api/grenton/devices`: pole `rev`, 409 przy nieaktualnym, dłuższy `target`,
- `/api/config/backup` i przywracanie: pliki wtyczek i płytki (4.7),
- `/api/status`: pole `plugins` (stan, liczba nieprawidłowości, lista), wpływ na `/health/ready`
  („degraded” przy wtyczce, która nie wystartowała).

0.2.57: `cfg::kHttpMaxUriHandlers` = 48 with 6 spare asserted; Waveshare uses 39 (DevKitC 36, KC868 n16 35, n4 34). Liczbę sprawdzamy przy wdrożeniu (CLAUDE.md §7). `docs/api.md`
opisuje każdą trasę.

## 7. Testy

Natywne (`lib/plugins/plugins_model`, `lib/modules/grenton_devices`):
- tabela płytki: role, powtórzenia, `caps` (także jako `static_assert`),
- funkcje płytki: pin funkcji wolny tylko w trybie `gpio`, z `gpio_caps`; nieznany tryb odrzucony,
- skan I2C: właściciel adresu (płytka, wtyczka, nieznane), łączenie w zakresy, brak odpowiedzi
  pod adresem przydzielonym wtyczce,
- przydział: pin z rolą odrzucony, 1-Wire zabiera GPIO6 wtyczce ESP32, konflikt przy zapisie
  i przy starcie, adres I2C płytki odrzucony, okres I2C poniżej minimum odrzucony,
- konfiguracja: tryb spoza `caps`, pin rozruchowy jako wyjście, inna płytka (`board`), schemat,
- egzemplarze: dodanie ponad `max_instances` i ponad limit całkowity, drugi `esp32`, usunięcie
  `esp32`, identyfikator powtórzony lub niepoprawny, plik z nieznanym typem,
- walidacja z `FieldSpec`: każdy typ pola, warunek widoczności, sekret,
- podpięcia: składnia `target`, zgodność rodzajów, kanał nieistniejący, `rev` nieaktualny,
- scalanie zdarzeń wejścia (licznik zboczy), odbicia styku i odwrócenie (próbki → zdarzenia).

Na sprzęcie (`docs/testy.md`): przycisk na GPIO6 → `din0` → zdarzenie w Lua i stan w OM, przy
okazji czas od zmiany pinu do zmiany cechy w OM; DOUT z OM → GPIO6 (LED); output levels of 4.6 after a Lua reload,
a Grenton stop and an ESP32 restart; strona przy 360 px.

## 8. Kolejność wdrożenia – historia

First implementation 0.1.95–0.1.116 (ESP32 plugin only, decision 14) in steps 1–7: LittleFS to `core/fs`, board file,
`plugins_model`, port bridge, host tasks `cluplug`/`cluio` + `esp32`, web tabs. Later types: MQTT 0.1.250 (ch. 12),
1-Wire 0.1.251 (ch. 13), PCF857x / own I2C 0.2.43 (ch. 14), RS485 / Modbus RTU 0.2.53 (ch. 15), Modbus channels 0.2.55
(ch. 16). The original step list: `docs/archiwum/plany-etapow.md`.

## 9. Sprawdzenie na przyszłych wtyczkach

| Wtyczka | Kanały | Zasoby | Zadanie | Co wykorzystuje z projektu |
|---|---|---|---|---|
| MQTT | dodaje operator: nazwa, temat, kierunek, format, QoS, retain | sieć | `cluio` | `dynamic_channels`, `FieldSpec`, `secret` (hasło) |
| REST | wychodzące (URL, metoda, format) i przychodzące | sieć | `cluio` | `inbound()` + wspólna trasa |
| 1-Wire | czujniki z wyniku skanu; operator nadaje nazwę | pin wyłączny (`kCapOneWire`) | `cluio` | `action("scan")`, stan „czujnik zniknął” |
| I2C (ekspander PCF8574/PCF8575, ADS1115, czujniki) | wejścia/wyjścia układów | własna magistrala na dwóch wolnych pinach albo magistrala płytki + adres | `cluio` | przydział pinów i adresów, minimalny okres, skan magistrali (3.4); na tej płytce PCF tylko na własnej magistrali |

Formaty wartości MQTT i REST (`0/1`, `ON/OFF`, JSON z polem) ustalimy w projekcie tych wtyczek.
MQTT: done in 0.1.250, see chapter 12 (formats in 12.4). 1-Wire: done in 0.1.251, see chapter 13 (a step of
`cluio`, the scan is `POST /api/plugins/onewire/scan` instead of a generic `action("scan")`).

## 10. Decyzje operatora

Decyzje z 2026-10-09:

| Nr | Sprawa | Decyzja |
|---|---|---|
| 1 | wejście podpięte pod kanał a przycisk na ekranie | przycisk na ekranie dla tego wejścia przestaje działać (jedno źródło) |
| 2 | kilka kanałów na jednym wyjściu | nie – jedno wyjście, najwyżej jeden kanał |
| 3 | nazwa zakładki | „Wtyczki” |
| 4 | wyjście w głębokim śnie | trzyma stan (4.6) |
| 5 | wartości analogowe | moduł IO ich nie przyjmuje: próg → 0/1; później moduł „Analog” dostanie wartość (4.4) |
| 6 | ekspander I2C | tak – zewnętrzny PCF8574/PCF8575. Na tej płytce adresy są zajęte przez CH422G (skan, Z-18), więc PCF idzie na własną magistralę GPIO11/12; na innych płytkach także na magistralę płytki (2, 4.3) |
| 12 | skan I2C | zostaje na stałe; wynik w WWW z ponownym skanem (3.4) |
| 13 | dodawanie wtyczek | ręcznie przez operatora; domyślnie tylko ESP32 (wbudowana), reszta dodawana przez użytkownika (4.2, 5.1) |
| 14 | zakres pierwszego wdrożenia | tylko wtyczka ESP32; pozostałe typy nieimplementowane i niewidoczne, dodawane później po kolei, każdy jako osobna zmiana (8) |
| 7 | EXIO0, EXIO6, EXIO7 | pomijamy (ekspander płytki nie jest celem wtyczek) |
| 8 | kopia ustawień | tak – `/plugins/*.json` w `/api/config/backup` i w przywracaniu |
| 9 | microSD | domyślnie wyłączona, GPIO11–13 wolne |
| 10 | podświetlenie z Grentona a wygaszanie | wyjście modułu przypisane do podświetlenia przejmuje ekran; odpięcie przywraca wygaszanie openClu (3.3, decyzja 2026-10-10; wcześniej: wygrywa ostatnie zdarzenie) |
| 11 | GPIO19/20 | nieużywane, bez obrazu testowego |

MQTT decisions of 2026-10-11/12 (given with plan step 4.4; implementation in chapter 12):

| Nr | Matter | Decision |
|---|---|---|
| 15 | MQTT client | `esp-mqtt` of ESP-IDF (in the SDK, no new library); its callbacks only queue events, the plugin task does the work; the Wi-Fi API stays in `net` |
| 16 | broker settings | in openClu settings, group "MQTT": enable, URL `mqtt://host:port` / `mqtts://host:port`, user, password (secret: API only `*_set`), topic prefix (default `grenton/<panel name>`), client id, keepalive |
| 17 | TLS | optional: `mqtts://` with mbedTLS; the server is checked with the ESP-IDF certificate bundle or an own CA uploaded in the web page; "do not verify" exists and is a warning on the dashboard |
| 18 | default topics | state `<prefix>/<module>/<port>/state`, command `<prefix>/<module>/<port>/set`, availability `<prefix>/status` (`online`/`offline`, last will); a channel may have its own topic |
| 19 | channels | defined in the web page, stored like `/plugins/esp32.json`; input = topic + JSON field (plain payload without a field); `0`/`false`, `1`/`true` (also JSON bool/number) → binary (DIN); a number → temperature (`ONEW_SENSOR`, `PANELSENSTEMP`), light (`PANELSENSLIGHT`) or AnalogIN through the value channels; no message for a configured time → "no data"; output = a module output port → publish on change, `retain`, QoS 0/1 |
| 20 | dashboard | broker connection, messages per second both ways, last error, TLS warning; header pill "MQTT msg/s" |
| 21 | limits | channels, topic and payload length are constants in `app_config.h`; buffers in PSRAM where the network stack allows |

1-Wire decisions of 2026-10-11/12 (given with plan step 4.5; implementation in chapter 13):

| Nr | Matter | Decision |
|---|---|---|
| 22 | pin | chosen in the web page among the pins whose table entry has `kCapOneWire` (today GPIO6, Sensor connector); exclusive: taken from the ESP32 plugin; external 4.7 kΩ pull-up added by the operator |
| 23 | driver | own, on the RMT of ESP-IDF 5.4 in `src/bsp/`; no Arduino `OneWire` library (it disables interrupts per bit), no IDF component manager; protocol logic in `lib/` with native tests |
| 24 | sensors | up to 20 per hub; ROM scan with CRC, conversion of all sensors at once (skip ROM, up to 750 ms), bounded retries; a lost sensor → `OnDisconnect` and "no data" like the CLU |
| 25 | binding | the operator binds a found sensor (ROM) to an `ONEW_SENSOR` object (a `ONE_WIRE` module with SN and hub) in the web page |
| 26 | dashboard | bus state (pin, sensors, CRC errors, lost sensors, last scan), value and age per sensor; "scan" in the page (POST, behind login) |

Na stronie WWW porty pokazujemy nazwami z drzewa projektu (np. `x100000003_DIN_01`, F-45).
Identyfikator `din0` zostaje tylko w pliku i w API.

## 11. Stan wdrożenia – historia

The 0.1.116 state table is in `docs/archiwum/plany-etapow.md`; the current state is in ch. 12–16
and `docs/architektura.md` (plugin table). Not implemented because no plugin needed them (checked 2026-10-18, no
code): `action()`, `inbound()` and their routes, `dynamic_channels`, `FieldSpec` `secret`/`text`, adding/removing
plugins in the web page.

## 12. MQTT plugin (0.1.250, plan step 4.4)

### 12.1 Shape

- Built-in plugin `mqtt` (like `esp32`: always present, one instance), switched on in the settings.
  Lane::Slow: it runs in the new task `cluio` (`cfg::kTaskCluIo`, core 0, priority 1, period
  `cfg::kCluIoPeriodMs` = 20 ms; `supervisor::Task::CluIo`, stages `CluIoMqtt` and `CluIoMqttClient`).
- esp-mqtt cannot work in steps (the reason asked for in 4.2): `esp_mqtt_client_start()` creates its
  own task (`cfg::kTaskMqttClient`, 6 KB, priority 1; its core is not configurable in this SDK) that
  connects, reconnects and runs TLS. Its event handler only copies the event into a queue in PSRAM
  (`cfg::kMqttEventQueueLen` × about 360 B); `cluio` takes at most `cfg::kMqttEventsPerLoop` per loop.
  Subscribe, the `online` publish and the `offline` publish before a stop are sent from `cluio`,
  bounded by `cfg::kMqttNetworkTimeoutMs` (4 s, inside the 10 s watchdog); outputs are enqueued
  (`esp_mqtt_client_enqueue`, sent by the client task).
- Files: `src/plugins/mqtt/` (`mqtt_plugin.cpp` step, `mqtt_client.cpp` esp-mqtt, `mqtt_files.cpp`
  files), `src/plugins/host/cluio.cpp` (task), `src/web/api_mqtt.cpp` (API), `web/js/mqtt.js`.
  Logic without hardware: `lib/plugins/mqtt_model` (channel file, payload decoding, rate, timeout, publish
  decision, client life cycle, error causes, bindings, dashboard level) and `lib/plugins/mqtt_text` (URL,
  topics, prefix, client id, field path, CA text), tests `test_mqtt_model`, `test_settings`.
- Instead of a channel `FieldSpec` (int fields only) the channel file has its own parser in
  `lib/plugins/mqtt_model` and the web page its own editor (`web/js/mqtt.js`): topics and field paths are text.
  The password is a secret of the settings (`mqtt_pass_set`), not a `FieldSpec` field.

### 12.2 Broker settings

Settings group "MQTT" (`lib/core/settings_model`, `config_store::kChangedMqtt`, docs/api.md): `mqtt_enabled`,
`mqtt_url`, `mqtt_user`, `mqtt_pass`, `mqtt_prefix` (the one prefix of every topic since 0.5.8, 12.7),
`mqtt_client_id`, `mqtt_keepalive_s`,
`mqtt_tls_verify`, `mqtt_timeout_s` (0.1.262, D-41: the "no data" time of every input channel, default 240 s,
0 = never, at most 86400). A change (or a host name change: default prefix and client id) restarts the client.
The client starts when MQTT is on, the settings are valid and openClu is connected as a Wi-Fi station
(`net::status()`); a failed start is tried again after `cfg::kMqttReconnectMs`.

TLS (`mqtts://`): `bundle` – `esp_crt_bundle_attach`; `ca` – the PEM of `/plugins/mqtt-ca.pem` (uploaded
with `PUT /api/plugins/mqtt/ca`, kept in PSRAM while the client runs); `none` – an attach hook sets
`MBEDTLS_SSL_VERIFY_NONE` (the SDK has no `CONFIG_ESP_TLS_INSECURE`), dashboard warning. Before the first
TLS client mbedTLS is switched to a PSRAM-first allocator (`mbedtls_platform_set_calloc_free`), because
the SDK keeps mbedTLS in internal RAM (`CONFIG_MBEDTLS_INTERNAL_MEM_ALLOC`) with 16 KB in and out record
buffers.

### 12.3 Channels and bindings

`/plugins/mqtt.json` (format in docs/api.md), written through `write_file()` by `cluplug`, read by
`cluio`; in the settings backup. A module port binds a channel with `target` `mqtt/<id>` in
`devices.json` (4.4); the ESP32 plugin ignores such targets and the MQTT plugin checks them
(`mqtt_model::binding_issue`). Roles: an input channel feeds a DIN port or a value input
(AnalogIN, ONEW_SENSOR, the SmartPanel ports `temp`/`light`, new in 0.1.250); an output channel reads a
DOUT or an AnalogOUT. The supply voltage takes nothing. The default topic uses the module SN and the
port id: `<prefix>/<SN>/<port>/set` (input), `.../state` (output).

Since 0.1.255 a channel has a display name, a type and a pause flag (docs/api.md). The type narrows the
ports that fit (`mqtt_model::type_fits`); a port that names a channel but does not fit it is a binding
issue `kind_mismatch` and is shown on the page next to the channel (`mqtt_model::find_channel_port`). A
saved channel file is applied by channel id (`mqtt_model::config_diff`): unchanged channels keep their
state, changed, new and removed ones start again and are (un)subscribed; the client is restarted only by
the broker settings and the CA (12.2).

### 12.4 Values

Input: decoding by the bound port (`mqtt_model::decode_payload`): binary `0`, `1`, `false`, `true` as text,
JSON bool or JSON number 0/1; a number for a value port within the port range (`devices::value_info`).
A rejected payload is counted (`decode_errors`, per channel `errors`) and changes nothing. A DIN gets a
value only when it changes (`post_port_input`); a value port gets every message
(`grenton::post_port_value` → `value_io::apply_analog_input` in 1/100 V, `apply_one_wire_reading` in
1/10 °C, `smart_panel::set_sensor_value`) and its "reported" flag (dashboard "no data") is set. After
`mqtt_timeout_s` of the settings (D-41) without a valid message the channel is "no data" and a value port is marked unreported again
(Lua keeps the last value). After a Lua load the last values are handed over again.

Every channel subscribes and publishes with QoS 0 and an output never sets retain (D-41, `mqtt_model::kQos`).

Output: `0`/`1` for a DOUT, the volts with at most two decimals for an AnalogOUT, published on change
while connected and Lua is loaded; all outputs again after a connection or a Lua load. With a field path
(0.1.255) the value is wrapped in JSON objects, one per name of the path, as a JSON boolean (DOUT) or a
JSON number (`mqtt_model::format_output`).

Pause (0.1.255): a paused input ignores its messages and never times out (it is not counted as "no data");
its last value is still handed over after a Lua load, and its timeout window starts again at the resume.
A paused output publishes nothing and publishes its current value once at the resume. Since 0.1.257 the
paused flag also goes to the value port (`PortValueEvent::pause_report`), so a paused value input is not
listed by the Grenton module under „Brak danych na portach pomiarowych” (Z-178); an input bound to a 1-Wire
sensor behaves as described in 13.7 (pause = loss of the sensor, no replay after a Lua load while paused).

### 12.5 Memory

PSRAM: plugin state (channels, the configuration being applied with its diff, the channel states while they
move, view; about 38 KB since 0.1.255, besides the CA buffer), port-outputs copy (about 32 KB), event queue (about 6 KB), channel file
copy (about 9 KB), CA buffer (4 KB), plugin file writer buffer (8 KB, the largest MQTT file), value queue of grenton, mbedTLS
buffers. Internal RAM: the `cluio` stack (6 KB) and the client task stack (6 KB), the client send and
receive buffers (`cfg::kMqttBufferBytes` 1 KB each; allocated by esp-mqtt below the PSRAM threshold), the
client structures and one lwIP socket. Not measured on the board (docs/testy.md 33, Z-174).

Sending (0.3.31, live test M01): every message (outputs, mirror, temperatures, the „online” status) is written to the
broker by the cluio task itself (`esp_mqtt_client_publish`). Before, the messages were enqueued
(`esp_mqtt_client_enqueue`); the esp-mqtt task of this SDK sends one queued item per pass and then waits up to
`MQTT_POLL_READ_TIMEOUT_MS` (1000 ms, fixed in the prebuilt library, checked in its disassembly: `movi a11, 0x3e8`
before `esp_transport_poll_read`) for incoming data, so messages left at one per second (21 mirror ports took 21 s, a
DOUT change arrived up to 15 s late). Now one send budget per cluio loop (`cfg::kMqttSendPerLoop` 8 messages within
`cfg::kMqttSendLoopMs` 40 ms; output channels first, then the mirror and the temperatures) gives a change within one
20 ms loop and 21 messages within three loops (checked at compile time and in `test_mqtt_inspect`). A publish waits
only while connected and at most `cfg::kMqttNetworkTimeoutMs` on a full socket; the time budget ends the loop after
it (watchdog). The outbox keeps only the QoS 1 status messages until acknowledged.

Dashboard (0.3.31): the client error tells a transport failure apart – `dns` (name not resolved), `port_refused`
(nothing listens on the port), `no_answer` (connect timeout), else `transport`; rejected payloads and refused publishes
count for the level and the attention items only for `cfg::kMqttRecentS` (10 min) after the last one; at least
`cfg::kMqttFlapConnects` (4) connections within `cfg::kMqttFlapWindowMs` (5 min) raise „Broker rozłącza openClu”
(e.g. a second client with the same client id); the message rate is also counted per minute. A bare payload may end
with spaces or a line end (`33\n`); a hexadecimal number (`0x10`) is refused (not a decimal number).

### 12.7 Mirror and temperatures (0.2.52, one prefix since 0.5.8)

Operator decision 2026-10-14: two mirror switches, no retain on the mirror, temperatures compatible with kc868-v3.
Operator rule 2026-10-19 (0.5.8), verbatim: „the temperature data repeats, and on top of that I have no input/output
mirror although I added it. It can't be like this. One prefix; temps under prefix/temp in the same format as before;
inputs on prefix/in, outputs on prefix/out. We set the prefix and choose 'lustro wejść', 'lustro wyjść', 'lustro
temperatur', without typing extra prefixes.” Publishing is a plugin feature outside the Grenton objects (D-22,
„komunikaty MQTT”): it reads the port snapshot and changes nothing in Lua, frames or OM behaviour.

| Purpose | Switch | Topic | Payload | QoS / retain |
|---|---|---|---|---|
| inputs | „Lustro wejść” `mqtt_mirror_inputs` | `<prefix>/in/<port>` | DIN `0`/`1`; AnalogIN and the supply voltage volts, 2 decimals | 0 / no retain |
| outputs | „Lustro wyjść” `mqtt_mirror_outputs` | `<prefix>/out/<port>` | DOUT `0`/`1`; AnalogOUT volts, 2 decimals | 0 / no retain |
| temperatures (kc868-v3) | „Lustro temperatur” `mqtt_temps_enabled` | `<prefix>/temp/<rom>`, `<rom>` = 16 lower-case hex digits, family byte first (kc868-v3 `Thermo::getStringAddr`, `thermometer.cpp:231`) | `{"temp":21.7}` (one decimal, kc868-v3 `mqtt_manager.cpp:690-707`) | 0 / retained (`mqtt_manager.cpp:707`) |
| availability | always | `<prefix>/status` | `online` / `offline` (last will) | as 12.2 |

`<prefix>` is the one setting `mqtt_prefix` (12.2; a leading `/` allowed, e.g. `/kc868`). Example for `/kc868` on
the KC868-A8 (relays K1–K8 on `rel/k1`…, inputs DI1–DI8 on `din/di1`…): `/kc868/out/K1` `1`, `/kc868/in/DI3` `0`,
`/kc868/in/GPIO13` `1` (a DIN of a DIGITAL_INPUT_MINI_FM on the ESP32 pin 13), `/kc868/in/1215045469_VOLTAGE`
`24.00`, `/kc868/temp/28b4c73bb222074a` `{"temp":21.7}`, `/kc868/status` `online`. kc868-v3 published
`<x>/temps/<rom>`; the operator rule puts the readings under `<prefix>/temp/` with the same payload.

- `<port>`: the channel the port is bound to (the part after `/` of its `target`, upper-case): the board label of the
  built-in relays and inputs (`board_spec.h`, KC868-A8 `K1`, `DI1`), `GPIO<n>` for an ESP32 pin, the channel id of an
  MQTT or Modbus channel. A port without a binding, a channel part longer than 24 characters, and every port of one
  family (in or out) whose channel name another port of that family shares (two expanders with a `di1`) use
  `<SN>_<PORT ID>` upper-case (`1215045469_DOUT0`). A change of the module list or of a binding publishes every
  mirrored port again (its name may have changed).
- Commands stay as before (decision 18): an MQTT input channel subscribes `<prefix>/<SN>/<port>/set` or its own
  topic, an output channel publishes `<prefix>/<SN>/<port>/state` or its own topic (12.3). The mirror has no command
  topic: a DOUT takes no MQTT input (12.3), so `<prefix>/out/<port>/set` would have nothing to drive.
- No duplicates: a 1-Wire sensor (ONEW_SENSOR) is never mirrored as a port; its reading appears only on
  `<prefix>/temp/<rom>`. The SmartPanel sensors are not mirrored. A port whose bound output channel publishes on the
  same topic (its own topic equal to the mirror topic) is published only by the channel.
- A mirrored port is published when its shown value (after rounding to the payload precision) changed, and every
  mirrored port once after each connect, after each Lua load and after a list or binding change, only while connected
  and Lua is loaded. No retain (decision 2026-10-14): a client that subscribes later sees a port only at its next
  change or the next connect of the panel. Values: a DOUT / AnalogOUT the value Lua set; a DIN the state last given to
  its object; an AnalogIN the last value its data source gave, only while the port has data (no message while „brak
  danych”); the supply voltage and the supply AnalogIN of an ANALOG_DIN without a binding the fixed 24.00 the objects
  get (A-4, N-8). After a module list change a DIN shows 0 until its next input (like every input of the snapshot).
- The grenton task stores the input states in the port snapshot and moves a separate input sequence number; with the
  input mirror on the plugin copies the snapshot also when only that number moved, without binding the channels again.
- Temperatures: the sensors of the 1-Wire plugin with a reading that answer and are not lost (the averaged value as
  given to ONEW_SENSOR, 13.2), every `mqtt_temps_period_s` (10–3600 s, default 60 s = kc868-v3 `OW_MQTT_PUBLISH_MS`)
  and once right after each connect (kc868-v3 `mqtt_manager.cpp:435`). The kc868-v3 status JSON, its relay and input
  topics and its `a·t + b` calibration are not reproduced. Topic lengths: the longest prefix (64) with `/out/` and the
  longest port name (24), and with `/temp/` and the ROM, fit a channel topic (96; checked at compile time).
- Migration (0.5.8): the base topic `mqtt_temps_base` of 0.2.52–0.5.4 is gone. A stored one (or one in a backup or a
  patch) becomes the prefix when the temperatures were on and it is a valid prefix (one trailing `/` dropped);
  otherwise the old `mqtt_prefix` stays. The settings never recorded which of the two fields was typed last; the
  temperature tree is the one its readers already follow, so it wins while the temperatures are on. Board
  10.77.11.48 (0.5.4: `mqtt_prefix` `kc868/temps`, base `/kc868`, temperatures on) gets `/kc868`. The default channel
  topics move with the prefix (`<prefix>/<SN>/<port>/set|state`). Logged once per boot until the next save.
- Load: the mirror and the temperatures use what the output channels left of the loop's send budget (12.5, since
  0.3.31); a refused message is offered again in the next loop and counted in `publish_failed`.
- Feedback loop: an MQTT input channel whose topic is under `<prefix>/temp/` receives openClu's own readings; the bus
  and MQTT candidate of one ROM already merge (13.6); the settings page warns.
- Memory: the last published value per mirrored port (8 B, PSRAM) only while a mirror switch is on, the mirror state
  (about 40 B, PSRAM) only while MQTT is on. Without memory the dashboard shows „Lustro: brak pamięci”.
- Causes of the 0.5.4 symptoms on 10.77.11.48 (Z-entry in `docs/archiwum/zaleglosci-zamkniete.md`): the mirror did
  publish (`mirror_ports` 29), but on `kc868/temps/<SN>/<port>/state` – a different tree from the temperatures under
  `/kc868`, without retain and only once after the connect, so a subscriber of `/kc868/#` saw no input or output; the
  nine ONEW sensor ports were mirrored too (`kc868/temps/<SN>/temp/state`) next to `/kc868/temps/<rom>`, so every
  reading appeared twice.

### 12.9 Choosing a topic and a JSON field (0.3.31)

Operator decision 2026-10-16: the JSON key of an input channel can still be typed by hand; helpers come on top (a
wizard is never the only way, because some devices publish rarely).

1. **Last message per input channel.** openClu keeps the last message received on each input channel (valid or
   rejected), cut to `board::kLimits.mqtt_last_payload_bytes` (Waveshare and DevKitC 256 B = the whole message,
   PSRAM; KC868-A8 64 B, internal RAM) on a UTF-8 boundary, bytes that are not UTF-8 shown as `?`. It survives page
   reloads, not restarts; a channel whose own topic stays the same keeps it across a save. The page shows it folded
   under the channel row as a clickable JSON tree (a click sets the key; arrays and names with `.` are shown but cannot
   be a key).
2. **Retained messages** arrive at the subscription and fill (1) at once.
3. **„Podsłuchaj temat”.** `POST /api/plugins/mqtt/listen` starts one session (a new start replaces it): the filter
   (`+` and `#` as whole levels, `#` last, the first level a name – one subtree) is subscribed for 1–5 min
   (`cfg::kMqttListenMinS`/`MaxS`), openClu keeps up to `board::kLimits.mqtt_listen_topics` topics (16, KC868 4)
   with their last message (same cut as 1) and counts the messages on further topics as `dropped`. The store is
   allocated only for the session. The session ends at its time, on `{"stop": true}` (the dialog sends it when it
   closes and when the page goes away), and with the plugin. A filter that an input channel already subscribes is
   not subscribed again and never unsubscribed by the session. Overlapping subscriptions (a channel topic inside the
   filter) may make the broker deliver a message twice for the session's time.
4. **Paste an example.** The page parses a pasted message itself (no request) and shows the same tree.
5. **Missing field.** When the last message of a channel lacks its key, `/api/plugins/state` and `/api/status`
   (`field_missing`) carry „W ostatniej wiadomości nie ma pola „x” – dostępne: a, b, c” (built in
   `lib/plugins/mqtt_model` `field_missing_text`, the list from `json_key_paths`) with the fields as choices on the
   dashboard and in the channel row; a choice sets the key as an unsaved edit.

### 12.6 Not done

- A "button" output (from the request of plan step 4.4): the module catalogue has no button output
  port, so there is nothing to bind (Z-174).
- The CA file is not in the settings backup.

## 13. 1-Wire plugin (0.1.251, plan step 4.5)

### 13.1 Shape

- Built-in plugin `onewire` (one instance) with its own file `/plugins/onewire.json`; since 0.2.41 schema 2 with
  several buses (`{"type":"onewire","name","schema":2,"board","buses":[{"id","enabled","gpio"}]}`, up to the board's
  `bus_max.onewire`; schema 1 `{"enabled","gpio"}` is read as bus `ow1`; format in docs/api.md, buses 13.2). The file
  is read by the `cluplug` task at start, before the ESP32 plugin takes its pins, so the bus pins are known; a save goes through `write_file()` and is applied by `cluio` at once (bus stopped,
  started on the new pin).
- Task: a step of `cluio` (`Stage::CluIoOneWire`), not an own task. Every step does one bus operation chosen by
  `onewire_model::Cycle`: one search step (one device), the conversion of all sensors (reset, skip ROM, convert
  T), or the scratchpad read of one sensor (reset, match ROM, read 9 bytes, at most `1 + cfg::kOneWireReadRetries`
  times). The longest step is about 25 ms (a read with its retry), far below the 10 s watchdog; the conversion
  wait (up to 750 ms, the longest of the known resolutions) is a state of the cycle, never a block. A new task
  would cost another stack in internal RAM and a new `supervisor::Task` entry in RTC memory.
- Cycle: a scan at the start and on request, then every `cfg::kOneWirePeriodMs` (60 s, D-42): convert all, wait, read
  each sensor one per step (1 retry per read, `cfg::kOneWireReadRetries`). The value reported to the sensor object
  is the average of the last `cfg::kOneWireAverageReads` (3) valid readings (`lib/plugins/onewire_model` `sensor_read`): the
  first reading after a start or a loss alone, then the average of those available; a sensor is lost after 3 failed
  read cycles in a row (180 s), which clears the readings; the page shows the reported value. A scan request waits for the read cycle in progress. A scan keeps the bound sensors
  and drops the unbound ones it does not find again. A pass that ends without a presence pulse, followed by a
  conversion the bus answers, asks for one more scan after that read cycle (0.5.54, Z-885); again only after a pass
  that saw devices or a bus restart.
- Pin: `check_pin_alloc(gpio, ChannelMode::OneWire, …)` – the pin needs `kCapOneWire` in the board table and is
  never a boot pin. Exclusive (4.3): a 1-Wire save onto a pin an ESP32 channel uses (mode not "off") is refused
  with 409, and an ESP32 save of a channel on the bus pin too (the owner keeps it). A file pair that gives the pin
  to both (restore, hand edit) loses it for both: the ESP32 channel is unavailable, the bus state `pin_conflict`.
  The ESP32 view shows the pin as `taken_by: "onewire"` („pin jest magistralą 1-Wire”).
- Files: `src/bsp/onewire_bus/onewire_bus.{h,cpp}` (RMT driver), `src/plugins/onewire/` (`onewire_plugin.cpp` step,
  `onewire_files.cpp` file), `src/web/api_onewire.cpp`, `web/js/onewire.js`. Logic without hardware:
  `lib/plugins/onewire_model` (CRC8, ROM codes and the CLU serial numbers, ROM search over a `TripletBus`, slot timing
  and decoding, DS18B20 / DS18S20 scratchpads, conversion times, sensor tracking, the cycle, the sensor table,
  bindings, dashboard level, the file), test `test_onewire_model`.

### 13.2 Driver (RMT) and the screen

- One RX channel and one TX channel on the bus pin (the order of the Espressif 1-Wire example): TX in open-drain
  mode with loop-back, so the RX channel sees our own slots and the devices' pulses. 1 µs ticks; standard-speed
  timing of Maxim AN126 (reset 480 µs, write 1 = 6 µs low, write 0 = 60 µs low, 70 µs slots, sample at 15 µs).
  The symbols and their decoding are in `lib/plugins/onewire_model/slot_timing.*` (tested); the driver only moves them.
- Bytes are written in one transmission (up to 10 bytes); every read byte (8 slots) and every search triplet
  (two read slots) is one reception that ends after `kSlotIdleUs` (200 µs) of a steady line, a reset after
  `kResetIdleUs` (1 ms). Every wait is bounded by `cfg::kOneWireOpTimeoutMs` (20 ms); a reception that does not
  end is cancelled (RX disabled and enabled again).
- Why the RGB screen is not disturbed: the slot timing is generated and measured by the RMT hardware, so no
  interrupt is ever disabled (a bit-banged driver such as the Arduino `OneWire` library disables interrupts for
  every bit, which holds off the bounce-buffer interrupt of the RGB panel and makes the picture jump). The
  channels take no DMA (`with_dma` 0), so no GDMA channel is shared with LCD_CAM. Their interrupt is a separate
  RMT source at the default (lowest) priority, allocated on the core of `cluio` (core 0) while the screen
  interrupt runs on core 1 (the `ui` task's core). The RX/TX symbol buffers (512 B per bus) are in internal RAM
  because the RMT interrupt copies into and out of them; since 0.2.41 each bus allocates them (and its result
  queue) when it starts and frees them when it stops. Not measured on the board (docs/testy.md 34, 87, Z-175).
- Several buses (0.2.41): up to `bus_max.onewire` of the board (Waveshare 1 – GPIO6 only; DevKitC 4 – the
  ESP32-S3 has 4 RMT TX and 4 RX channels; KC868 4), each its own TX/RX pair on its own pin. One `cluio` step does
  one 1-Wire operation on one bus; the buses are taken in turn (round robin), each with its own cycle (scan,
  convert, wait, reads), so no bus waits for another beyond one operation (≤ 20 ms each).
- The internal pull-up is switched on as well, but a bus needs the external 4.7 kΩ resistor to 3.3 V
  (HARDWARE.md). Parasite power (strong pull-up during the conversion) is not supported.

### 13.3 Sensors and values

- Thermometers: DS18B20 and DS1822 (`0x28`, `0x22`: 9–12 bits from the configuration register, the undefined low
  bits cleared) and DS18S20 (`0x10`: half degrees with the extended resolution of COUNT_REMAIN / COUNT_PER_C).
  Another family is listed („inne urządzenie”) and never read. A scratchpad with a wrong CRC, all `0xFF` (nobody
  answered) or all `0` (shorted line) is a failed read; 85.0 °C is passed on and the CLU logic ignores it as its
  invalid value (F-82).
- Table: at most `onewire_model::kSensorCap` = 20 sensors (found by a scan or bound by a module port; a bound
  ROM is polled even when a scan did not find it). More devices: `too_many` on the dashboard.
- Binding: the temperature port `temp` of a `ONE_WIRE` module gets `target` `onewire/<rom>` (16 lower-case hex
  digits, family first, CRC last) on the "Moduły" page; another port is `kind_mismatch`. The page shows for every
  sensor the SN the CLU would give it (low 32 bits of the serial, F-82), so the operator can add the `ONE_WIRE`
  module with that SN.
- Values (`grenton::post_port_value`, `value_io`): a valid reading of a bound sensor goes to the
  `ONEW_SENSOR` object in 1/10 °C (rounded half away from zero) and marks the port reported. The first reading
  after a connect (and after every Lua load or a new binding) carries the identity first, like the CLU on the
  sensor's first response (`TFBus_2_0_Action_one_wire_value`, asm 0xc4f12–0xc4f62, F-82): `HubSerialNumber` = SN of the
  hub module of the sensor (`hub` in devices.json), `SensorSerialNumber` = the low 32 bits of the ROM serial,
  sign-extended to 64 bits.
- Lost sensor: `cfg::kOneWireLostAfterReads` (3) failed read cycles in a row while connected → the port is "no
  data" again and the object gets the disconnect report (`OnDisconnect`, status 0; Lua keeps the last value). The
  next valid reading reconnects it: since 0.1.257 the value carries an explicit connect report applied after the
  reading, so a sensor that comes back with the value it had also gets `OnConnect` (13.7). A sensor never read is
  not reported lost to Lua (its object is still disconnected), but it counts in `lost` on the dashboard after the
  same number of failures. Switching the plugin off (or changing the pin) disconnects the connected sensors the
  same way.
- Several buses (0.2.41): every bus has its own table of 20 sensors; all tables together hold at most the board's
  sensor limit (`limits.sensors`, 160). The ROM is the identity across buses: the binding `onewire/<rom>` names no
  bus, so a sensor may move to another terminal. A ROM a scan finds that another bus claims (found by its last scan
  or read there, last read without failure) stays on that bus and the scanning bus counts `duplicate_roms`
  (warning, log „duplicate_rom”); one the other bus no longer claims moves with its state. A bound ROM no table
  holds joins the first running bus with room until a scan places it. Changing, switching off or removing one bus
  (`PUT /api/board/buses`, applied live) stops only that bus: its connected sensors disconnect as above, the other
  buses keep running and their sensors stay connected.

### 13.4 Memory

PSRAM: common plugin state with the published status and its own port-outputs copy (about 32 KB); since 0.2.41
one bus state per enabled bus (its sensor table and views, about 4 KB), allocated when the bus is enabled and freed
when it is removed or switched off. Internal RAM per running bus: the 512 B of RMT symbol buffers and the result
queue (allocated at the bus start, freed at its stop) and the RMT driver objects (IDF); the 1-Wire file copy
(about 90 B with 4 buses); no new task stack. Build: static RAM 64584 → 65812 B (with the RMT driver code data);
0.2.41 frees the 512 B of static buffers (Waveshare 65132 → 64524 B).

### 13.5 Not done

- Hardware: nothing was run on the board (docs/testy.md 34); timing on real cables, the RMT interrupt next to the
  screen and the stack reserve of `cluio` are not measured (Z-175).
- The generic `action("scan")` / `/api/plugins/action` of 4.2 does not exist yet: the scan has its own route.
- Parasite power and the overdrive speed are not supported; alarms (`ALARM SEARCH`) and writing the resolution
  are not used (the CLU objects have no such feature).

### 13.6 Sensors on the hub module (0.1.257)

- The "Moduły" page has no ONE_WIRE rows any more: every `ANALOG_DIN` and `DIGITAL_INPUT_MINI_FM` row, unfolded,
  shows the table „Czujniki 1-Wire” (ID termometru | źródło | wartość + wiek | stan | Podepnij / Odepnij) with the
  room left (20 per hub, 160 sensors on the controller like the CLU since 0.2.26, Z-172 closed) and „Skanuj” (the bus scan of 13.1).
  The devices.json format is unchanged; old files load.
- Candidates (`GET /api/plugins/onewire/sensors`, `lib/plugins/onewire_model` `build_candidates`): the thermometers of the
  bus table (other families left out) and the MQTT input channels of type `temperature`. An MQTT channel names a
  ROM by the last level of its topic (`/kc868/temps/28b4c73bb222074a`) or the last name of its field path
  (`rom_in_channel`: 16 hex digits, CRC, family 0x28, 0x10 or 0x22). The same ROM from the bus and an MQTT channel
  is one candidate with two sources; the page binds the chosen one (the bus by default). A second channel with
  the same ROM is a candidate of its own, marked as a duplicate.
- Identity: the sensor has no name on openClu; the thermometer id is its identity and the object's name comes
  from Object Manager. With a ROM the SN is the low 32 bits of the ROM (F-82). An MQTT channel without a ROM gets
  nothing derived (request of 0.1.257): „Podepnij” asks for the ROM (CRC checked) or the SN typed by hand, checked
  by `GET /api/plugins/onewire/check` (`parse_sensor_id`: 16 characters = ROM, digits = SN 1..4294967295, not the
  openClu's SN) and by the page against the SNs of the list it edits; `PUT /api/grenton/devices` checks all again.
- „Podepnij” adds the ONE_WIRE device to the edited list: `sn`, `hub` = SN of this module, `name` = `1W <ROM>`
  (`1W <SN>` without a ROM; the field is required in devices.json), port `temp` = `onewire/<rom>` or `mqtt/<id>`.
  „Odepnij” removes it; when the loaded om.lua names the object, the page warns first. Both are saved with the
  save bar of the page (`rev`). A sensor bound to another module, a source already bound to another port, a hub
  without an SN or a full hub / list disable „Podepnij” with the reason. Removing a hub (or changing it to a type
  without 1-Wire) takes its sensors off the list after a question; a changed hub SN is carried to its sensors.
- An MQTT source is lost after the one "no data" time of the MQTT settings (`mqtt_timeout_s`, default 240 s, D-41);
  with 0 it is never lost and the table shows a warning.

### 13.7 Loss and return like the CLU (0.1.257)

The CLU signals a lost sensor with the disconnect report (vector 5, or a status report from the hub, vector 9) and
a return with the connect report (vector 6 after the sensor's power-on reading, or a status report); the reading
alone raises `OnConnect` only when the value changed (F-89). Both sources of openClu report the same way, through
one decision in `lib/plugins/onewire_model` (`SensorLink`):
- a value carries the identity when the object has none (first value, after a Lua load, after a new binding) and
  the connect report when the object is not connected; the grenton task applies identity, disconnect, reading,
  connect in this order (`value_io::apply_one_wire_report`), so the return with an equal value gives `OnConnect`;
- the end of the data (3 failed bus reads, the MQTT "no data" time, a pause of the MQTT channel, the bus switched
  off) gives the disconnect report once and only for a connected object: `OnDisconnect`, `Status` 0, `Value`
  unchanged; a sensor never heard from gets none;
- MQTT: a bound `temperature` input uses the "no data" time of the MQTT settings (`mqtt_timeout_s`, default 240 s,
  0 = never lost, D-41); after it the port is "no data" and the sensor lost; the next valid message gives the value and
  `OnConnect`. Pausing the channel disconnects the sensor the same way (request of 0.1.257; it counts as „wstrzymany”,
  not „zgubiony”); the resume starts a whole new timeout window and the next valid message connects it. After a
  Lua load the last value is handed over again only while the channel delivers. A changed channel keeps the link
  of its sensor and gets a new timeout window, so the new settings still end the data;
- the identity of an MQTT-fed sensor: `HubSerialNumber` = `hub` of the device, `SensorSerialNumber` = the SN of
  the device (with a ROM, its low 32 bits as on the bus);
- the dashboard lists the bound sensors that are lost with their source (`onewire.lost_sensors`: bus ROM or MQTT
  topic), and the hub table shows „zgubiony” / „wstrzymany”.

Since 0.3.42 a Lua load is recognised by the grenton load counter as well (`Snapshot::lua_loads`), so also a reload
too fast to show Lua unloaded hands the values over again (1-Wire, MQTT, Modbus), and switching a bus off reports the
disconnect of its sensors even after the binding check that follows the stop has unbound them.

Differences that stay: the CLU's hub decides when a sensor is lost (the CLU's own 120 s readout timeout only asks
the hub again, F-89); openClu decides by its bus reads or the MQTT time. Which status byte a TF-Bus 2.0 hub sends
for a lost sensor (openClu reports vector 5, status 0) and the order of its state report and value are not in
the dump (Z-180). Unbinding a sensor (or removing its MQTT channel) sends no disconnect: the object keeps its last
state until Object Manager sends a project without it, like an unbound bus sensor.

### 13.8 Thermometer correction (0.5.7, operator 2026-10-19, not in the CLU: docs/odstepstwa.md A-109)

- Setting `ow_calibration` („Korekta wskazań termometrów OW”, group `kChangedOneWire`, default off; shown on boards
  with the `onewire` feature) and the table `/plugins/onewire-cal.json` (format and API: docs/api.md, 1-Wire plugin).
- While the setting is on, the cluio task keeps the table in PSRAM (one entry of about 20 B per sensor of the board
  limit: KC868-A8 20, S3 boards 160) and reads the file again after every save; while off nothing is allocated.
- Each sensor caches its coefficients until the table changes (generation counter); a change sends the value again.
  The averaged reading t (°C) becomes a · t + b, rounded to 0.01 °C for the ONE_WIRE module objects and to 0.1 °C for
  the web page and the MQTT temperatures; a sensor without a switched-on entry keeps the plain conversions
  (`hub_hundredths`, `to_tenths`).  The plugin page shows the raw reading next to the corrected one.
- A broken or unreadable file leaves the table empty (readings unchanged) and is a dashboard warning.

## 14. PCF857x and own I2C buses (0.2.43, multi-board stage 14)

### 14.1 Own I2C buses
`/plugins/i2c.json` lists the own buses (`{"id","enabled","sda","scl","hz"}`, board limit `bus_max.i2c_own`). The
cluplug task starts every enabled entry live (on a board revision change) with its own TwoWire controller: with a board
I2C bus (Waveshare: `Wire` = I2C0 on GPIO8/9) the own bus is `Wire1` (I2C1, at most one); without one (DevKitC) own
bus 1 is `Wire` (I2C0) and own bus 2 `Wire1` (I2C1). Every transfer runs under the bus's own mutex with a bounded wait
and `Wire.setTimeOut(cfg::kI2cTimeoutMs)`. A changed list stops the expanders on own buses first, then the buses.
A bus that does not start is a dashboard irregularity („Magistrala I2C … nie wystartowała”). `GET /api/board/i2c?bus=<id>`
and `POST /api/board/i2c/scan?bus=<id>` scan it (the cluplug task runs the scan; no `bus` = the board bus).

### 14.2 Instances
- Board devices (`BoardSpec.devices`, kinds PCF8574 / PCF8575): one built-in instance each, id = device id, channels
  `<prefix><n>` from 1, all inputs or all outputs (`input`), inverted when `active_low`; on the board bus, not
  removable, no bus fields. MCP23017 devices are not driven by this plugin.
- Operator expanders `pcf<n>` (`/plugins/pcf<n>.json`): channels `p0..p7` (PCF8575 `p0..p15`), each with `mode`
  (`off`, `din`, `dout`) and `invert`. The bus fields change only through `PUT /api/board/buses` (a PUT of the lists
  keeps each position's channels, cut to its chip), the channels only through `PUT /api/plugins/config?id=pcf<n>`;
  both write the whole file through the cluplug task.
- Binding: a DIN / DOUT port of the module list names `<instance>/<channel>` (`din/di1`, `rel/k1`, `pcf1/p0`).
  Issues: `unknown_channel`, `channel_disabled` (channel off or the instance not running), `kind_mismatch`.

### 14.3 Inputs
The cluplug pass samples every instance's input port every 10 ms (pin sample period, `board_spec.h` `pin_sample_ms`,
operator 2026-10-19 Z-752, 10 ms 2026-10-20 Z-770; before 0.5.6 the `dinsamp` task on the 5 ms grid of IO_MODULE_DIN_8).  An instance with
an INT pin reads the chip only while INT is low, otherwise the last word is the sample (one I2C read per change, about
0.25 ms at 100 kHz); without INT one read every sample. The read is one I2C transaction with the bus mutex
only tried (a busy bus keeps the last word). The samples feed the same IO8 Inertion filter path as the ESP32 din
channels; an unbound input keeps its value for the page.

### 14.4 Outputs
The cluplug task writes the port word on every DOUT write (also an equal one), at most 10 ms + one transfer after the
change; inputs and unused pins are written high (quasi-bidirectional port). Policy of the ESP32 outputs (4.6): off at
the start of the instance, kept over a Lua unload, Grenton stop and CLU loss, every DOUT write of a new Lua applied; a
changed or removed expander: its outputs off, then stop. After a deep-sleep wake (wake cause set) the chip, which stays
powered, keeps its latch: the plugin reads it, takes it as the current output state and writes nothing until Lua or
the policy changes a value (operator decision 2026-10-09, 4.6); after power-on or a reset the outputs start off. Relays switch without the zero-cross sync of IO_MODULE_DIN_8
(A-58).

### 14.5 Errors
A NACK or bus error gives `no_ack`: the chip is tried again once per second (`cfg::kPcfRetryMs`), the inputs keep
their last value (the bound DIN sees no change); the loss and the recovery are logged once each, the recovery rewrites
the outputs. `pin_conflict` / `addr_conflict`: `check_resources()` over all claims at the start of the instance found
its INT pin or its address taken; the instance does not run. `off`: its own bus is off or did not start. Every state
other than `ok` and `off` is a dashboard irregularity (`/api/status` `plugins.expanders`).

## 15. RS485 and Modbus RTU transport (0.2.53, multi-board stage 23)

Transport and codec only; the Grenton-visible use comes with the plugin channels (CLAUDE.md §4, D-22) and the GATE
objects of later stages. Built on boards with the `rs485` and `modbus` features (all three boards today).

### 15.1 Shape
- One bus per enabled `/plugins/rs485-<n>.json` (format in docs/api.md, „Bus files”); `rs485-<n>` = list position + 1.
  The bus owner runs in the `cluio` task (core 0, priority 1); its state (transaction, queue, statistics, about 6 KB)
  is allocated in PSRAM when the bus is enabled and freed when it is disabled.
- Driver: `uart_driver_install` with 1 KB RX and TX rings in internal RAM, no event queue,
  `UART_MODE_RS485_HALF_DUPLEX`; DE is the RTS pin when the file gives one. The board UART (`"uart":"board"`) uses UART1 on the
  transceiver lines of the spec (roles `Rs485Tx`/`Rs485Rx`) and takes the DE pin of the spec when it has one (role
  `Rs485De`, 0.5.14): Touch-LCD-4.3 GPIO15 (TX) / GPIO16 (RX), auto-direction, no DE; ESP32-S3-RS485-CAN GPIO17 (TX) /
  GPIO18 (RX) / DE GPIO21; KC868-A2v3 GPIO7 (TX) / GPIO15 (RX), no DE (the board switches the direction, Z-789).
- Live apply: a board revision change (save of the bus files) re-reads the list and the claims of every plugin
  (`check_resources`); a bus whose enable switch, UART unit, pins or DE changed has its queued and active jobs ended
  with `aborted`, its driver removed (its own GPIOs reset) and installed again. A bus whose claims conflict stays off
  (`pin_conflict`). Baud rate, parity and stop bits are per transaction (set only when they differ from the last).
- Not esp-modbus: it runs its own tasks in internal RAM, has no per-object serial parameters and its timing cannot be
  tested natively.

### 15.2 Transactions
- `lib/proto/modbus_rtu`: frames of FC 1, 2, 3, 4, 5, 6, 15, 16 with CRC-16/MODBUS, exception decode (codes 1–8, 10,
  11), t1.5/t3.5 from the baud rate and the frame format (11 bits per character with parity or more than one stop bit,
  10 otherwise; fixed 750 µs / 1750 µs above 19200 baud), the transaction state machine
  idle → tx → wait (deadline = response timeout) → done | error {timeout, crc, frame, exception}, the bounded queue.
- One transaction in flight per bus; each `cluio` step does at most one UART operation per bus: write the next
  request (after t3.5 of silence), check that the transmitter is empty, or read what arrived. The wait is a deadline
  checked in the step, never a block. The response timeout runs from the end of the transmission to the first byte;
  while a response arrives the deadline moves to the time its remaining characters need plus the timeout. A broadcast
  (unit 0, writes only) ends at the deadline without a response.
- Echo: without a DE line the transceiver's receiver may stay on while sending, so the request can come back before the
  response. A leading copy identical to the sent frame is discarded. FC 5/6 responses equal the request; the bus learns
  from its first response whether it sees the echo, and until it knows a single copy followed by the deadline is the
  response.
- Request API for consumers (`plugins::rs485_submit/take/cancel`): a job (unit, function, address, quantity, data,
  serial format, response timeout) goes into the bus' queue (`cfg::kRs485QueueSlots` = 8, full → refused); the result
  is taken by ticket from the consumer's own task; a result not taken within `cfg::kRs485ResultKeepMs` (10 s) is
  dropped.
- Errors: every ESP-IDF result is checked and logged with its name. A failing UART call during a transaction (or a
  transmitter that does not empty within the job's timeout) aborts the bus' jobs, removes the driver (`driver_error`)
  and retries the install after `cfg::kRs485RestartMs` (30 s). A failing transaction is logged once until the next good
  one.

### 15.3 Value codec
The enum values are the OM ModbusRTU feature indices (`docs/non-free/clu-firmware/api/clu-api-full.csv`,
`object_modbus_rtu_v1.xml`): RegisterType 0 coils / 1 discrete inputs / 2 holding / 3 input registers; DataType
0 unsigned / 1 signed / 2 float; DataWidth 16/32/48/64 (1–4 registers); Endianness 0 words BE + bytes BE, 1 words LE +
bytes BE (OM default), 2 words BE + bytes LE, 3 words LE + bytes LE; BitFieldWidth 0–64 and BitFieldPosition 0–63;
Divisor a decimal string (default "1") kept as an exact fraction, so an integer divided by "0.1" or "3" stays exact.
Decode: registers → raw word (endianness) → bit field → type → ÷ divisor; encode is the inverse with rounding, a bit
field merged into the word read before. Float is handled for 32 and 64 bits without a bit field; float 16/48 and a
float bit field are refused until the CLU firmware analysis shows what the CLU does (Z-519).

### 15.4 Throughput
At 9600 baud 8N1 (10 bits per character) a read of 4 registers is 8 + 13 bytes ≈ 22 ms on the wire plus 2 × t3.5
(7.3 ms) plus the slave's latency, and the `cluio` period (20 ms) adds up to one period per stage – about 15–20
transactions per second per bus at best; above 19200 baud the step period dominates.

### 15.5 Transceiver
The devkit and KC868 terminals have no RS485 transceiver: a 3.3 V module (MAX3485 / SP3485) is required, either
auto-direction or with DE and /RE tied together to the DE GPIO. Terminate the bus with 120 Ω at both ends and connect a
common ground. A 5 V transceiver needs a level shifter on RO → RX (the ESP32-S3 inputs are not 5 V tolerant).

### 15.6 State on the page
`/api/plugins/state` and `/api/status` → `rs485[]` (docs/api.md): state `off`/`ok`/`driver_error`/`pin_conflict` and
the counters; the dashboard lists a bus that does not work and its transmission errors; `/health/ready` check `rs485`.
`board.limits.uart.used` counts the configured buses plus the board UART; `GET /api/board/pins` → `buses.max.uart` =
`bus_max.uart`. The web editor of the RS485 buses follows in stage 24.

## 16. Modbus channels (0.2.55, multi-board stage 25)

An openClu plugin format, not a Grenton object: register channels of devices on the RS485 buses (15) feed or follow
module ports like the MQTT channels (D-22 „komunikaty MQTT albo inny mechanizm”). Grenton sees the ordinary
AnalogIN / DIN / DOUT / AnalogOUT behaviour of the module; the CLU ModbusRTU object is a later stage. Built with the
`rs485` and `modbus` features (all boards). Not hidden for the GATE identity yet: that identity comes in a later stage.

### 16.1 File and binding
- `/plugins/modbus.json` (format in docs/api.md), written through `write_file()` by `cluplug`, read by `cluio`; at most
  `board.limits.modbus_channels` channels (S3 boards 32, KC868 4). A save is checked by `lib/plugins/modbus_model`
  (`parse_config`, every bus in the saved list and switched on: `check_buses`) and applied live by channel id: a
  channel whose transaction fields are unchanged keeps its state; a changed or new one starts from scratch.
- A port binds a channel with `target` `modbus/<id>`. The direction comes from the port (`modbus_model::reg_fits`):
  coils feed a DIN or follow a DOUT; discrete inputs feed a DIN; holding registers feed a DIN or an AnalogIN or
  follow a DOUT or an AnalogOUT; input registers feed a DIN or an AnalogIN. Any other pairing (also a temperature or
  light port) is the binding issue `kind_mismatch`.

### 16.2 Values
- Read: FC 1 / 2 / 3 / 4, one bit or the registers of the width; the value through the codec of 15.3 (registers →
  raw word in the endianness → bit field → type → ÷ divisor). A DIN takes 1 for any value other than 0 and gets it only
  on a change (`post_port_input`); an AnalogIN takes the value in volts within the port range (0–10 V, as 12.4), a
  value outside it is the channel error `out_of_range` and changes nothing. Values go to the port on change and again
  after a Lua load.
- "No data": a bound input without a valid answer for max(3 × period, 10 s) is „brak danych”: a value port is marked
  unreported again (Lua keeps the last value), a DIN keeps its state; the next valid value is posted even when equal.
  A paused channel is not read, never times out and is not counted; its paused flag goes to the value port (Z-178).
- Write: a DOUT → FC 5 on a coil; a DOUT or an AnalogOUT → FC 6 (one register) or FC 16 on holding registers with the
  value × divisor; a bit field reads the current word first and keeps its other bits. The value follows the output
  policy of 4.6: 0 at the start, nothing while Lua is not loaded (the device keeps its value), the port value with
  Lua. Written on change; `period_ms` > 0 also rewrites it every period. A failed write is retried after
  `cfg::kModbusRetryMs` (1 s); a failed read waits at least as long.
- Requests: response timeout `cfg::kModbusResponseTimeoutMs` (300 ms), the serial format of the bus file. Per bus one
  channel request at a time (the bus queue of 15.2); due writes first in file order, then due reads in turn
  (`modbus_model::pick_next`), so a channel with `period_ms` 0 (read as often as the bus allows) does not starve the
  others.

### 16.3 Errors and the page
- Per channel: `errors` (failed requests and refused values since the start), `last_error` (`timeout`, `crc`,
  `frame`, `exception` with `last_exception`, `aborted`, `queue_full`, `bus_off`, `out_of_range`), logged once until
  the next success. `/api/plugins/state` → `modbus`, `/api/status` → `modbus` (docs/api.md); the dashboard lists the
  channel file not used, no memory, channels without data, failing channels and bad bindings (area „Wtyczki”).
- Memory: the working state (about 15 KB with the snapshot copy) is allocated in PSRAM only while the configuration
  has channels; the saved file copy (about 4 KB, PSRAM) for the web page always.
- The web editor of the channels follows in stage 26.
