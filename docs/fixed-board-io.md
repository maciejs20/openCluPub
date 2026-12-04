# Moduły wbudowane płytki

Na sterownikach z własnymi zaciskami wejść i wyjść (Kincony KC868, Waveshare ESP32-S3-POE-ETH-8DI-8DO) część
modułów jest na stałe połączona z płytką. Taki moduł nazywa się wbudowanym: jego porty odpowiadają zaciskom płytki,
nie można do nich podłączyć innego źródła (MQTT, Modbus – tylko obraz eksperymentalny, inny pin), a cała jego
konfiguracja jest zablokowana. Żeby użyć innego źródła, trzeba dodać nowy moduł. Płytki ogólnego przeznaczenia
z ESP32-S3 modułów wbudowanych nie mają.

## 1. Które płytki

O module wbudowanym decyduje opis płytki, a nie jej nazwa. Opis płytki ma stały zestaw modułów
`board_model::ModuleSet` (`lib/core/board_spec/src/board_types.h`) z polami:

| Pole | Znaczenie |
|---|---|
| `modules`, `count` | tabela modułów stałych `FixedModule {type, name, bindings, binding_count}`; połączenie to `FixedBinding {port, target, locked}` |
| `locked` | moduły z tabeli są zablokowane: nazwa i każdy port są takie jak w tabeli, a port, którego tabela nie wymienia, jest pusty |
| `factory_inputs` | na płytce bez zapisanej konfiguracji piny wejść z tabeli są od razu w trybie wejścia cyfrowego, więc nowa płytka czyta swoje wejścia bez ustawiania |
| `open` | po modułach stałych użytkownik może dodać własne, w pełni konfigurowalne; moduły stałe są pierwsze i nie można ich usunąć ani zmienić ich typu i numeru seryjnego |

| Płytka | Zestaw | Moduły wbudowane |
|---|---|---|
| `kc868_a8` (LITE) | zablokowany, zamknięty | `IO_MODULE_DIN_8`: 16 portów na przekaźnikach K1–K8 i wejściach DI1–DI8. `DIGITAL_INPUT_MINI_FM`: hub wszystkich czujników 1-Wire, `din0` na GPIO13, `din1` na GPIO32. |
| `kc868_a2v3` (pełny) | zablokowany, otwarty | `IO_MODULE_DIN_8` z czterema portami: `dout0` GPIO40 (K1), `dout1` GPIO39 (K2), `din0` GPIO16 (DI1), `din1` GPIO17 (DI2). Pozostałe 12 portów jest pustych. |
| `waveshare_s3_poe_8di8do` (pełny) | zablokowany, otwarty | `IO_MODULE_DIN_8` z szesnastoma portami: `dout0`–`dout7` na wyjściach DO1–DO8 (TCA9554 0x20, kanały `dout/do1`…`dout/do8`), `din0`–`din7` na wejściach DI1–DI8 (GPIO4–GPIO11). Pustych portów nie ma. |
| `esp32s3_devkit`, `waveshare_s3_lcd43`, `waveshare_s3_rs485can` | brak | brak |

Na Waveshare ESP32-S3-POE-ETH-8DI-8DO wyjścia DO1–DO8 to klucze tranzystorowe prądu stałego do 40 V DC. Do zacisków
płytki nigdy nie podłączaj napięcia 230 V AC ani żadnego innego napięcia przemiennego. Urządzenia zasilane z sieci
załączaj tylko przez zewnętrzny przekaźnik albo stycznik; obwody 230 V podłącza osoba z uprawnieniami elektrycznymi
przy wyłączonym zasilaniu. Poziom aktywny wyjść (niski, bit 0 = wyjście załączone) potwierdza obwód płytki prześledzony
2026-12-01.

KC868-A2v3 nie ma wbudowanego huba 1-Wire. Jej magistrale 1-Wire (`ow1` na GPIO18, `ow2` na GPIO8) są fabrycznie
wyłączone, a hub użytkownik dodaje jako zwykły moduł po wbudowanym `IO_MODULE_DIN_8`.

## 2. Zasady

- **Nazwa.** Moduł wbudowany ma nazwę `INTERNAL_` + typ: `INTERNAL_IO_MODULE_DIN_8` (24 znaki),
  `INTERNAL_DIGITAL_INPUT_MINI_FM` (30 znaków). Mieści się w limicie `grenton::devices::kNameMax` (32 znaki).
  Nazwa modułu jest etykietą tylko w openClu. Ramki CLU, CONFIG.JSON i lista modułów w OM niosą typ i numer
  seryjny, a nazwy portów w OM pochodzą z `om.lua`. Nazwa nie jest więc widoczna dla OM ani Lua i nie jest
  odstępstwem od CLU.
- **Połączenia.** Każde połączenie zablokowanego modułu stałego jest zablokowane. Jego kanał ESP32 zachowuje tryb
  i fabryczne odwrócenie, a także fabryczne podciąganie i filtr drgań.
- **Kontrola po stronie urządzenia** (`PUT /api/clu/devices`). Zablokowany moduł stały z inną nazwą daje błąd 400
  `FixedModules` (pole `modules[i].name`). Każde źródło portu inne niż w tabeli, także nowe źródło na porcie,
  którego tabela nie wymienia, daje błąd 400 `FixedBinding` z tekstem „moduł wbudowany ma stałe podłączenia do
  wejść i wyjść płytki – nie można ich zmienić” (pole `modules[i].ports.<id>`). Połączenia są zapisane tylko
  w `devices.json`, więc okna podłączania MQTT, Modbus i 1-Wire przechodzą tę samą kontrolę.
- **Czujniki 1-Wire.** Czujników na hubie, który jest modułem stałym, nie można usunąć ani przenieść
  (`check_sensors_kept`). Czujniki na hubie dodanym przez użytkownika do zestawu otwartego nie mają tego
  ograniczenia.
- **Nieużywane porty.** Port wejściowy zablokowanego modułu stałego bez połączenia w tabeli nie ma źródła i zawsze
  podaje 0. Porty wyjściowe zachowują się jak w CLU: trzymają wartość ustawioną przez Lua, która niczym nie
  steruje. Napięcie zasilania modułu to stałe 24,0 V (odstępstwo A-4).
- **Wczytanie listy modułów.** Przy starcie `build_module_set` odtwarza zablokowane moduły stałe z tabeli płytki.
  Jeśli zapisany plik różnił się od tabeli (inne albo dodatkowe źródło portu, inna nazwa), różnice są usuwane.
  Firmware zapisuje w dzienniku jedną linię ostrzeżenia na każde usunięte połączenie i na każdą zmianę nazwy,
  a liczbę usuniętych połączeń podaje w stanie (`bindings_dropped`, obok `sensors_dropped`). Strona Przegląd
  pokazuje do następnego restartu ostrzeżenie „Po aktualizacji odpięto {n} źródeł od modułu wbudowanego – podłącz
  je do nowego modułu”. Definicje kanałów (tematy MQTT, rejestry Modbus) zostają w plikach wtyczek, niepodłączone
  i gotowe do podłączenia do nowego modułu. Żaden moduł nie jest dodawany automatycznie, bo nowy moduł ma numer
  seryjny, którego projekt w OM nie zna. Poprawiona lista jest zapisywana przy następnym zapisie.

Reguły sprawdza `lib/modules/grenton_devices/src/module_set.cpp` (`check_module_set`, `build_module_set`,
`check_sensors_kept`).

## 3. Strona WWW

Monter z telefonem przy ścianie, który chce podłączyć czujnik MQTT, ma od razu zrozumieć, że moduł wbudowany to
okablowanie samej płytki, a nie miejsce do wykorzystania. Dlatego wyjaśnienie jest w karcie przed listą portów.

**Zakładka Moduły** (`web/js/modules_fixed.js`, ta sama karta na KC868-A8, KC868-A2v3 i Waveshare
ESP32-S3-POE-ETH-8DI-8DO):

- Nagłówek karty: nazwa `INTERNAL_IO_MODULE_DIN_8`, znacznik „wbudowany” z ikoną kłódki, „IO_MODULE_DIN_8 · SN …”
  i liczba portów, np. „4 porty płytki”.
- Na początku karty blok informacyjny z nagłówkiem „Moduł wbudowany płytki” i tekstem: „Porty tego modułu są na
  stałe połączone z wejściami i wyjściami płytki. Tej konfiguracji nie można zmienić ani podłączyć do niej innych
  źródeł. Nieużywane porty zawsze wskazują 0.”
- Zestaw otwarty (KC868-A2v3, Waveshare ESP32-S3-POE-ETH-8DI-8DO): „Aby podłączyć MQTT, Modbus lub inne
  źródło, dodaj nowy moduł.” i przycisk „Dodaj moduł”.
- Płytka z wyjściami tranzystorowymi (`board.fixed_outputs` = `transistor`, Waveshare ESP32-S3-POE-ETH-8DI-8DO,
  decyzja operatora 4 z 2026-11-29): w bloku jest dodatkowy akapit ostrzeżenia „Wyjścia to klucze tranzystorowe
  prądu stałego do 40 V DC. Nie podłączaj 230 V AC – urządzenia sieciowe tylko przez zewnętrzny przekaźnik lub
  stycznik.” (klasa `mfixed-warn`). Warunkiem jest rodzaj wyjść z opisu płytki, nigdy nazwa płytki. Płytki
  z przekaźnikami i strona przed pierwszym stanem tego akapitu nie mają.
- Zestaw zamknięty (KC868-A8): „Ta płytka ma stały zestaw modułów – innych źródeł nie można podłączyć.”, bez
  przycisku.
- Potem tylko podłączone porty: nazwa portu jak w OM, bieżąca wartość, nazwa z drzewa OM i źródło („Przekaźnik
  K1”, „Wyjście DO1”, „Wejście DI1”, „ESP32 GPIO13”). Na końcu jedna linia „Pozostałe porty ({n}) nie są
  podłączone i wskazują 0.”, jeśli takie porty są.
- Nazwę wyjść płytki podaje jej specyfikacja (`BoardDef::fixed_outputs`, `/api/status` → `board.fixed_outputs`,
  op. 2026-11-29): przekaźniki (`relay`, KC868) strona nazywa „Przekaźnik K1”, a klucze tranzystorowe
  (`transistor`, Waveshare ESP32-S3-POE-ETH-8DI-8DO) „Wyjście DO1”. Dopóki strona nie zna rodzaju (przed pierwszym
  stanem), pokazuje samą nazwę kanału („K1”), bez słowa „Przekaźnik” ani „Wyjście”. Ta sama nazwa jest w oknie „Podłącz”,
  w grupie kanałów („Wyjścia płytki”), w podłączaniu kolejnym („Wyjścia DO1–DO8”) i w komunikacie o układzie,
  który nie odpowiada („Wyjścia DO1–DO8 (TCA9554 0x20) nie odpowiadają.”).
- Na KC868-A2v3 i Waveshare ESP32-S3-POE-ETH-8DI-8DO karta modułu wbudowanego jest pierwsza, a po niej moduły
  użytkownika, które można edytować.

**Zakładka Źródła:**

- Porty zablokowanych modułów stałych nie są oferowane w oknie „Podłącz”. Okno pokazuje pod listą linię „Porty
  modułu wbudowanego są stałe – aby podłączyć źródło, dodaj nowy moduł w zakładce Moduły.” z odnośnikiem do
  `#modules`.
- Wiersze zacisków ESP32 połączonych na stałe mają ikonę kłódki i opis „stałe podpięcie płytki”.

Na telefonie blok informacyjny jest nad portami, a przycisk pod tekstem. Na komputerze kolejność jest ta sama,
a przycisk jest w linii na końcu bloku.

Widoki sprawdza się na danych przykładowych `test/web/fixtures/kc868-a8`, `test/web/fixtures/kc868-a2v3`
i `test/web/fixtures/poe-8di8do` oraz skryptem `scripts/test/web/web_fixed_check.py`.
