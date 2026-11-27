# Stosy zadań

Dokument podaje rozmiary stosów zadań w openClu 1.9.0, sposób liczenia ich zapasu, koszt rekurencji Lua oraz
mechanizm, który nie pozwala firmware resetować się w pętli po powtarzającej się awarii.

## 1. Rozmiary stosów

Rozmiary pochodzą z tabeli `board::kStacks` w `src/bsp/boards/<płytka>/board_spec.h`, priorytety i rdzenie
z `src/app/app_config.h`, stosy zadań systemowych z `sdkconfig.h` pakietu SDK. Wartości w bajtach.

### Obraz pełny (płytki z ESP32-S3)

Środowiska `waveshare-s3-lcd43-n16r8`, `esp32s3-devkit-n16r8`, `waveshare-s3-rs485can-n16r8`
i `kc868-a2v3-n16r8`. Zadanie `ui` istnieje tylko na płytce z ekranem (Touch-LCD-4.3).

| Zadanie | Stos | Pamięć |
|---|---|---|
| `ui` | 9216 | wewnętrzna |
| `loopTask` | 8192 | wewnętrzna |
| `net` | 6144 | wewnętrzna |
| `clu` | 24576 | PSRAM |
| `cluplug` | 6144 | PSRAM |
| `cluio` | 6144 | PSRAM |
| `logcon` | 4096 | PSRAM |
| `httpd` | 8192 | wewnętrzna |
| `mqtt_task` | 6144 | wewnętrzna |
| `esp_timer` | 8192 | wewnętrzna |
| `tiT` | 4096 | wewnętrzna |
| `sys_evt` | 2048 | wewnętrzna |
| `arduino_events` | 4096 | wewnętrzna |

### Obraz LITE (KC868-A8)

Środowisko `kc868a8-n4`. Płytka nie ma PSRAM, więc wszystkie stosy są w pamięci wewnętrznej.

| Zadanie | Stos |
|---|---|
| `loopTask` | 4096 |
| `net` | 6144 |
| `clu` | 20480 |
| `cluplug` | 6144 |
| `cluio` | 6144 |
| `logcon` | 3072 |
| `httpd` | 6144 |
| `mqtt_task` | 4096 |
| `esp_timer` | 8192 |
| `tiT` | 4096 |
| `sys_evt` | 2048 |
| `arduino_events` | 2048 |

### Obraz „moduł TF-Bus”

Środowisko `waveshare-s3-rs485can-n16r8-tfbus`. Nie ma zadań `clu`, `cluplug`,
`cluio` ani `mqtt_task`.

| Zadanie | Stos | Pamięć |
|---|---|---|
| `ui` (tylko Touch-LCD-4.3) | 9216 | wewnętrzna |
| `loopTask` | 8192 | wewnętrzna |
| `net` | 6144 | wewnętrzna |
| `logcon` | 4096 | PSRAM |
| `httpd` | 8192 | wewnętrzna |
| `tfbus` | 4096 | wewnętrzna |

Zadanie `portal` (4096 B, pamięć wewnętrzna) istnieje tylko w kompilacji prywatnej z funkcją startupPortal.

## 2. Najgłębsze ścieżki

Najgłębszą ścieżkę wywołań każdego zadania liczy `scripts/build/stack_budget.py` z danych kompilatora (sposób
uruchomienia: `docs/architektura.md`, „Budżet stosu”). To liczby z analizy statycznej, nie pomiar na płytce.

Tabela poniżej pochodzi z wcześniejszego pomiaru i nie była powtarzana dla wersji 1.9.0. Po jakiejkolwiek
zmianie w zadaniu trzeba uruchomić skrypt ponownie.

| Zadanie | ESP32-S3 | KC868-A8 | Najgłębsza ścieżka |
|---|---|---|---|
| `ui` | 5984 | – | odświeżenie ekranu serwisowego → odświeżenie etykiety LVGL |
| `net` | 4224 | 4304 | start punktu dostępowego |
| `clu` | 14912 | 14112 | `Vm::eval` → parser Lua → `searchpath` → `luaL_gsub` (rekurencja liczona raz) |
| `logcon` | 3168 | 3264 | start UART → wiersz błędu IDF → formatowanie |
| `cluplug` | 4528 | 4800 | wartości domyślne magistral → `snprintf`; na KC868-A8 wiersz błędu sterownika I2C |
| `cluio` | 3760 | 3808 | wczytanie ustawień brokera → dziennik |
| `loopTask` | 6144 | 4224 | `setup`; na KC868-A8 formatowanie LittleFS przy pierwszym starcie → wiersz IDF |
| `httpd` | 5696 | 5728 | kopia ustawień albo `GET /api/config` przez kontrolę logowania i wiersz dziennika |
| `mqtt_task` | 1344 | 1376 | obsługa zdarzenia MQTT |
| `esp_timer` | 3280 | 3360 | pomiar obciążenia procesora → dziennik |
| `tiT` | 384 | 400 | odbiór SNTP |
| `arduino_events` | – | 288 | zdarzenie Ethernetu |
| `sys_evt` | 2688 | 2752 | wiersz IDF przy połączeniu sieci, liczony z formatowaniem |
| przerwanie watchdoga zadań | 624 | 624 | stos przerwań 2096 B |

Ścieżki `logcon`, `loopTask` na KC868-A8 i `sys_evt` wychodzą w analizie powyżej rozmiaru stosu, bo kończą się
formatowaniem wiersza dziennika ESP-IDF. W działającym firmware tę gałąź wyłącza kontrola wolnego stosu opisana
w rozdziale 4, której analiza statyczna nie widzi.

### Jak czytać te liczby

- Analiza jest ostrożna na ścieżkach błędów. Ścieżka liczy się także wtedy, gdy jej wiersz dziennika pojawia się
  tylko przy błędnym argumencie. Wiele najgłębszych ścieżek kończy się tak samo: ESP-IDF zapisuje błąd → zaczep
  `idf_vprintf` → `snprintf` → `_svfprintf_r` z newlib (800 B). Jeśli do takiego wywołania dochodzi tylko przy
  błędzie programisty, zapas jest zaniżony. Jeśli występuje w normalnej pracy (start Wi-Fi, zdarzenia IP, błędy
  I2C), jest rzeczywisty.
- Analiza jest zbyt optymistyczna tam, gdzie kod woła przez wskaźniki funkcji, których nie rozstrzyga żadna reguła
  (rysowanie i zdarzenia LVGL, `std::function`, metody wirtualne). Każde takie wywołanie liczy się jako 512 B,
  a wywołanie funkcji bez danych o ramce (ROM) jako 256 B. W porównaniu z płytką zadanie `ui` zużyło więcej, niż
  wyszło z analizy (6400 B wobec 5952 B), podobnie `clu` (około 15 800 B wobec 14 912 B). Te dwa zadania wymagają
  pomiaru na płytce; dla pozostałych wynik statyczny jest górną granicą.
- Ścieżki kończące pracę firmware (`abort`, `assert`, błąd kontroli stosu, obsługa panic) nie są liczone, bo i tak
  kończą się resetem.

Zużycie stosu na działającej płytce pokazuje strona Pamięć (`GET /api/memory` → `stacks`: stos każdego zadania,
jego pamięć i najmniejszy wolny zapas).

## 3. Rekurencja Lua

Granicą rekurencji w Lua 5.3 jest `LUAI_MAXCCALLS` = 200: zagnieżdżone wywołania C i poziomy zagnieżdżenia
parsera. Stos zadania `clu` mieści znacznie mniej poziomów. Liczby pochodzą z tego samego wcześniejszego pomiaru.

| Rekurencja | ESP32-S3: B na poziom | ESP32-S3: poziomów | KC868-A8: B na poziom | KC868-A8: poziomów | Co składa się na poziom |
|---|---|---|---|---|---|
| Wywołania C z Lua (pcall, metametody, funkcje zwrotne gsub i sort, require) | 7120 | 2 | 10064 | 0–1 | `str_gsub` albo `searchpath` z `luaL_gsub`: bufor `luaL_Buffer` 4 KB na stosie C |
| Parser, zagnieżdżone wyrażenia | 416 | 52 | 416 | 44 | `subexpr` → `suffixedexp` → `funcargs` → `constructor` → `recfield` |
| Parser, zagnieżdżone instrukcje i bloki | 240 | 92 | 256 | 74 | `statement` → `forbody` → `block` |

Metoda: `stack_budget.py` bierze ramki funkcji tworzących jeden poziom rekurencji, sumuje je i dzieli wolną część
stosu zadania `clu` przez ten koszt. Rekurencja w grafie wywołań jest liczona raz, a liczba poziomów jest w wyniku
jawnym założeniem.

Każda z tych granic jest dużo niższa niż 200, więc skrypt z głęboko zagnieżdżonymi wyrażeniami albo kilkoma
zagnieżdżonymi wywołaniami `string.gsub` przepełniłby stos, zanim Lua zgłosiłaby własny błąd. Zapobiega temu
strażnik stosu C opisany niżej. KC868-A8 pracuje bez Lua, więc ten problem jej nie dotyczy.

## 4. Zabezpieczenia w kodzie

- **Kopia ustawień na stercie.** `config_store` trzyma kopię ustawień w bloku sterty, a `config_store::get_into()`
  kopiuje ją pod muteksem prosto do miejsca docelowego. Żadne zadanie nie trzyma struktury ustawień na stosie.
- **`lua_atpanic`.** Błąd Lua poza wywołaniem chronionym nie kończy się `abort()`. Funkcja obsługi zapisuje tekst
  i restartuje z przyczyną `lua_panic`, którą liczy eskalacja awarii. Przygotowanie korutyny i argumentów
  zdarzenia odbywa się pod `lua_pcall`; bez pamięci Lua zdarzenie jest odrzucane i liczone.
- **Strażnik stosu C Lua.** Biblioteka `lib/clu/clu_lua_stack_guard` jest wstrzykiwana do źródeł Lua flagą
  `-include lua_stack_guard_c.h` (`lib/vendor/lua/library.json`). Przy wejściu do API Lua porównuje wskaźnik stosu
  z początkiem stosu zadania i poniżej rezerwy (`kStacks.lua_c_stack_reserve`, 10 KB na płytkach z ESP32-S3)
  zgłasza zwykły błąd Lua „C stack overflow”. Źródła Lua i `LUAI_MAXCCALLS` pozostają niezmienione.
- **Kontrola wolnego stosu przy wierszu dziennika IDF.** Zaczep dziennika ESP-IDF sprawdza wolny stos zadania
  wołającego. Poniżej `cfg::kIdfLogMinFreeStack` (2560 B) wiersz nie jest formatowany na tym stosie.

## 5. Eskalacja awarii

Zasada: openClu nigdy nie resetuje się w pętli. Po awarii firmware ustala, która część zawiodła, liczy awarie tej
części i przy następnym starcie ją pomija. Logika decyzji jest w `platform/lib/core/crash_escalation` (testy
natywne), listy części w `lib/core/core_crash_parts`, wykonanie w `platform/src/core/supervisor/` i w kodzie startu.

### Która część zawiodła

Po resecie spowodowanym awarią nadzór ustala nazwę zadania:

1. Watchdog zadań: nazwa, którą złapało przerwanie watchdoga.
2. Panic (przepełnienie stosu, wyjątek, `abort`): zrzut pamięci w pamięci flash; `esp_core_dump_get_summary()`
   podaje nazwę zadania (`exc_task`). Stary zrzut, jeszcze niepobrany po wcześniejszej awarii, rozpoznaje się po
   sumie kontrolnej: nadzór trzyma sumę ostatnio czytanego zrzutu w nagłówku RTC. Ta sama suma oznacza brak
   nowego zrzutu, czyli nieznane zadanie.
3. Nazwa zadania jest zamieniana na część:

| Zadanie | Część |
|---|---|
| `clu`, `tfbus` | Grenton |
| `cluplug`, `cluio`, `mqtt_task` | wtyczki |
| `ui` | interfejs |
| `httpd` i użytkownicy `http_*` | WWW |
| `net`, `portal`, `tiT`, `sys_evt`, `wifi`, `arduino_events` | sieć |
| `loopTask` przed `setup_done()` | start (etap zadania App mówi, w którym miejscu) |
| `loopTask` później, `esp_timer`, `IDLE*`, nieznane | nieznana |

### Stan w pamięci RTC

Nagłówek jest chroniony CRC i ma wersję układu `kVersion` 10 (`platform/src/core/supervisor/state.h`). Zawiera:

- `crash_streak` – liczbę awarii z rzędu,
- `crash_by[część]` – liczbę awarii z rzędu przypisanych każdej części,
- `sw_restart_streak` – liczbę planowanych restartów z rzędu z przyczyną błędu (`heap_low`, `lua_panic`),
- `level` – poziom eskalacji tego uruchomienia,
- `in_setup`, `last_dump_crc`.

Liczniki kasują: nowy firmware (inny SHA pliku ELF), przycisk reset, włączenie zasilania
i `cfg::kCrashStreakResetAfterMs` (10 min) stabilnej pracy od `setup_done()`. Suma zrzutu zostaje do włączenia
zasilania.

### Decyzja przy starcie

Decyzja zapada w `supervisor::early_init()`, zanim wystartuje cokolwiek, co może zawieść. Restart z przyczyną
`heap_low` liczy się na część nieznaną, `lua_panic` na Grenton.

| Warunek | Próg | Skutek |
|---|---|---|
| awarie tej samej części: Grenton, wtyczki albo interfejs | 2 (`cfg::kCrashPartThreshold`) | ta część nie startuje |
| dowolne awarie z rzędu | 4 (`cfg::kSafeModeCrashThreshold`) | interfejs nie startuje (tryb awaryjny) |
| awarie WWW | 2 | WWW w trybie `minimal`: stan, dziennik, zrzut pamięci, OTA, restart |
| awarie WWW | 4 (`cfg::kCrashWebOffThreshold`) | WWW wyłączone, sieć tylko jako punkt dostępowy |
| awarie sieci | 2 | sieć w trybie `factory_ap`: zapisane ustawienia sieci pominięte |
| awarie w czasie startu | 2 | ustawienia domyślne, bez czytania NVS |
| dowolne awarie z rzędu | 8 (`cfg::kCrashRescueThreshold`) | tryb ratunkowy |
| restarty z przyczyną błędu z rzędu | 6 (`cfg::kSwRestartRescueThreshold`) | tryb ratunkowy |

W trybie ratunkowym Grenton, wtyczki i interfejs są wyłączone, WWW działa w trybie `minimal`, sieć w `factory_ap`,
a firmware odmawia własnych restartów: `restart_now` i `restart_later` przyjmują tylko przyczyny `user`, `ota`
i `ota_rollback`. openClu działa do wyłączenia zasilania, przycisku reset albo nowego firmware.

Część wyłączona przez eskalację jest próbowana ponownie po 30 min stabilnej pracy (`kCrashRetryDelayMs`).
`/api/status` podaje czas do próby w `retry_in_s`.

### Wykonanie i widoczność

`app::setup()` i `step_services_start()` czytają `supervisor::disabled()`, `web_mode()` i `net_mode()`. Każda
pominięta część jest pokazana na stronie Przegląd (`/api/status`, `device.safe_mode`) i na ekranie serwisowym w wierszu „Tryb awaryjny”.

### Czego mechanizm nie obejmuje

Awarii przed `supervisor::early_init()`: rejestru pamięci, dziennika, kontroli płytki w `setup()` i konstruktorów
statycznych. Te części muszą pozostać proste. Zawieszenie w tym miejscu (nie awaria) resetuje watchdog wczesnego
startu: `supervisor::watch_early_setup()`, pierwsze wywołanie `setup()`, uzbraja watchdog zadań na 60 s.
