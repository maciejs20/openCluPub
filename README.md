# openClu

openClu to firmware na płytki ESP32, który zachowuje się w sieci jak jednostka centralna Grenton CLU
(model `CLU_ZWAVE_2`) razem z jej modułami TF-Bus. Object Manager wykrywa openClu, wysyła do niego projekt
i skrypty Lua tak samo jak do oryginalnego CLU, a inne CLU w instalacji mogą się z nim komunikować.

Moduły są symulowane. Ich porty łączy się na stronie WWW z tym, co jest na płytce albo w sieci: pinami i ADC
układu ESP32, ekspanderami PCF857x, termometrami 1-Wire, urządzeniami RS485/Modbus RTU i tematami MQTT.
Płytka z ekranem dotykowym może dodatkowo udawać panel `SMART_PANEL_FM_4`.

Projekt działa na co dzień w instalacji autora, ale nie ma gwarancji pełnej poprawności. Używasz go na własną
odpowiedzialność.

## Założenia projektu

Projekt zaczął się od pytania „czy się da” i jest rozwijany od kilku miesięcy. Cele:

1. Zbudować na ESP32-S3 środowisko, które współpracuje z CLU.
2. Rozwiązać problem termometrów 1-Wire: stabilny mostek z zasilaniem czujników.
3. Rozpoznać protokół, którym z CLU rozmawiają klienci (Object Manager), oraz komunikację CLU–CLU i CLU–TF-Bus.
4. Odtworzyć zachowanie CLU w możliwie najmniejszych szczegółach na podstawie pełnej analizy wstecznej platformy.
5. Zastąpić materiały objęte prawem autorskim (ikony, czcionki, grafiki) wolnymi odpowiednikami.
6. Zapewnić pełną współpracę z oryginalnym środowiskiem: Object Managerem, innymi CLU i modułami.
7. Dać prostą współpracę z MQTT.

## Zgodność z CLU

Zgodność jest liczona na 267 elementach zachowania CLU objętych projektem. Firmware spełnia 81 % z nich:

| Obszar | Zgodność |
|---|---|
| Usługi sieciowe i protokół | 96 % |
| Konsola serwisowa (telnet) | 71 % |
| Obiekt CLU | 99 % |
| Środowisko Lua | 98 % |
| Obiekty wirtualne | 83 % |
| Moduły TF-Bus | 13 % |
| Pliki | 94 % |
| Zachowanie i limity | 98 % |

Pełna tabela jest w [docs/zgodnosc.md](docs/zgodnosc.md), a świadome różnice w
[docs/odstepstwa.md](docs/odstepstwa.md).

## Obsługiwane płytki

| Środowisko (`env`) | Płytka | Rodzaj obrazu | Sieć | Stan |
|---|---|---|---|---|
| `waveshare-s3-lcd43-n16r8` (domyślne) | Waveshare ESP32-S3-Touch-LCD-4.3, ekran dotykowy 800×480 | pełny, z symulacją SmartPanelu | Wi-Fi | sprawdzony na płytce |
| `kc868-a2v3-n16r8` | Kincony KC868-A2v3, 2 przekaźniki, OLED 128×64 | pełny | Ethernet (W5500) | sprawdzony na płytce |
| `esp32s3-devkit-n16r8` | ESP32-S3-DevKitC-1 N16R8 | pełny | Wi-Fi | tylko kompilacja i testy |
| `waveshare-s3-rs485can-n16r8` | Waveshare ESP32-S3-RS485-CAN | pełny | Wi-Fi | tylko kompilacja i testy |
| `waveshare-s3-rs485can-n16r8-tfbus` | Waveshare ESP32-S3-RS485-CAN | moduł TF-Bus `DIGITAL_INPUT_MINI_FM` | Wi-Fi | ALFA, nietestowany, tylko nasłuchuje magistrali |
| `kc868a8-n4` | Kincony KC868-A8 (ESP32, 4 MB flash, bez PSRAM) | LITE | Ethernet (LAN8720) | tylko kompilacja i testy |
| `esp32s3-devkit-n16r8-gatealarm`, `waveshare-s3-rs485can-n16r8-gatealarm`, `kc868-a2v3-n16r8-gatealarm` | te same płytki co wyżej | bramka alarmowa | Wi-Fi (KC868-A2v3: Ethernet) | tylko kompilacja i testy |

Rodzaje obrazu:

- **pełny** – emulacja CLU ze skryptami Lua,
- **LITE** – emulacja CLU bez Lua, ekranu i SmartPanelu, ze stałym zestawem modułów, dla płytek bez PSRAM,
- **bramka alarmowa** – CLU_GATE_ALARM ze skryptami Lua; odwzorowuje obiekty Satel na centralę alarmową beWave
  przez broker MQTT (rozdz. 6.9 instrukcji),
- **moduł TF-Bus** – płytka nie udaje CLU, tylko jeden moduł podłączony do magistrali TF-Bus prawdziwego CLU.

**ALFA.** Komunikacja z CLU po magistrali TF-Bus zamiast przez sieć jest zaimplementowana wstępnie i nie była testowana. Autor włączy ją i dokończy, jeśli będzie zainteresowanie. Obraz jest budowany tylko dla płytki Waveshare ESP32-S3-RS485-CAN i na razie wyłącznie nasłuchuje magistrali. Kod emulacji `SMART_PANEL_FM_4` po TF-Bus jest w repozytorium, ale żadne środowisko go nie buduje.

Płytki z ESP32-S3 muszą mieć PSRAM. Szczegóły celów i limity: [docs/targets.md](docs/targets.md), sprzęt i piny:
[HARDWARE.md](HARDWARE.md).

## Dokumentacja

| Dokument | Zawartość |
|---|---|
| [docs/instrukcja.md](docs/instrukcja.md) | instrukcja użytkownika |
| [HARDWARE.md](HARDWARE.md) | obsługiwane płytki i to, czym firmware na nich steruje: piny, ekspandery, zasilanie, pułapki |
| [docs/targets.md](docs/targets.md), [docs/boards/](docs/boards/) | cele kompilacji, limity, piny, kompilacja i wgrywanie, uwagi do płytek |
| [docs/clu-plugins.md](docs/clu-plugins.md) | wtyczki, czyli łączenie wejść i wyjść płytki z portami modułów |
| [docs/fixed-board-io.md](docs/fixed-board-io.md) | moduły o stałej konfiguracji, przypisane do zacisków płytki |
| [docs/web-connections.md](docs/web-connections.md) | połączenia strony WWW z urządzeniem |
| [docs/gate-modbus/](docs/gate-modbus/) | obiekty Gate Modbus |
| [docs/api.md](docs/api.md) | API HTTP, OTA, zrzut pamięci |
| [docs/architektura.md](docs/architektura.md) | budowa firmware: moduły, rdzenie, zadania, niezawodność |
| [docs/stack-audit.md](docs/stack-audit.md) | rozmiary stosów zadań |
| [docs/zgodnosc.md](docs/zgodnosc.md) | tabela zgodności z CLU |
| [docs/odstepstwa.md](docs/odstepstwa.md) | różnice względem CLU |
| [docs/grenton.md](docs/grenton.md), [docs/grenton-pomiary.md](docs/grenton-pomiary.md) | opis protokołów i zachowania CLU, pomiary na prawdziwym CLU |
| [docs/tfbus-spec.md](docs/tfbus-spec.md) | opis protokołu TF-Bus |
| [CHANGELOG.md](CHANGELOG.md) | historia zmian; pierwszy nagłówek to numer wersji firmware |

## Gotowe obrazy

Nie musisz kompilować. Każde wydanie ma gotowe obrazy wszystkich płytek na stronie
[Releases](https://github.com/maciejs20/openCluPub/releases): pobierz `openclu-<wersja>-<env>.zip` swojej płytki, rozpakuj i wgraj przez USB
poleceniem `esptool --port <port> --baud 921600 write-flash @flash_args` (wykonanym w katalogu archiwum,
`pip install esptool`; po kompilacji ze źródeł ten sam komplet zapisuje `./upload.sh --port <port>`) albo w
przeglądarce stroną [ESP Tool](https://espressif.github.io/esptool-js/). Działające
openClu zaktualizujesz samym `firmware.bin` w Serwis → Aktualizacja firmware. Szczegóły:
[docs/instrukcja.md](docs/instrukcja.md), rozdz. 5.1, 5.2 i 5.8. Wymagania i kroki dalej dotyczą kompilacji ze
źródeł.

## Wymagania

- [PlatformIO](https://platformio.org/): VS Code z PlatformIO IDE albo `pio` w wierszu poleceń. Platformę
  (pioarduino 55.03.38, Arduino 3.3.8 / ESP-IDF 5.5.4, własny SDK) PlatformIO pobierze sam.
- **Windows:** włącz długie ścieżki (raz, jako administrator). Bez tego rozpakowanie bibliotek ESP-IDF kończy się
  błędem `FileNotFoundError`:
  ```
  reg add HKLM\SYSTEM\CurrentControlSet\Control\FileSystem /v LongPathsEnabled /t REG_DWORD /d 1 /f
  ```
  Polecenia `pio` uruchamiaj z PowerShella albo terminala VS Code. Instalator narzędzi ESP-IDF nie działa
  w Git Bash/MSYS.
- Repozytorium sklonuj razem z podmodułem `platform/` (wspólna baza espPlatform):
  ```
  git clone --recurse-submodules https://github.com/maciejs20/openCluPub.git
  ```
  Po zwykłym klonowaniu katalog `platform/` jest pusty. Uzupełnisz go poleceniem `git submodule update --init`.
- Jeśli projekt leży na udziale sieciowym, skopiuj `platformio_local.ini.example` jako `platformio_local.ini`
  i ustaw w nim lokalny `workspace_dir`.

## Pierwsze uruchomienie

1. Podłącz płytkę przez USB. Na Waveshare Touch-LCD-4.3 użyj złącza **USB-C „UART”**.
2. Zbuduj jeden cel (albo pobierz gotowy obraz, jak wyżej):
   ```
   pio run -e esp32s3-devkit-n16r8
   ```
   albo wszystkie:
   ```
   bash platform/scripts/build/build_all.sh
   ```
3. Wgraj firmware:
   ```
   python3 platform/scripts/flash/flash.py <env> --port <port>
   ```
   Opis kompilacji, wgrywania przez USB i sieć oraz zrzutu pamięci jest w [docs/targets.md](docs/targets.md).
4. Skonfiguruj sieć i hasło administratora. Obraz nie zawiera żadnej sieci ani hasła.
   - **Płytki z Wi-Fi:** po pierwszym wgraniu i po przywróceniu ustawień fabrycznych openClu uruchamia punkt
     dostępowy **openClu-XXXX**. Połącz się z nim, otwórz `http://192.168.4.1` i w zakładce Ustawienia wpisz
     sieć Wi-Fi i hasło administratora.
   - **Płytki z Ethernetem** (KC868-A2v3, KC868-A8): nie mają Wi-Fi ani punktu dostępowego. Podłącz kabel,
     płytka pobierze adres z DHCP. Stronę WWW otwórz pod tym adresem.
5. Dalsza obsługa jest opisana w [docs/instrukcja.md](docs/instrukcja.md).

Stałe fabryczne CLU i login konsoli telnet są w pliku `src/app/grenton_secrets.h` (wzór:
`grenton_secrets.h.example`).

Jeśli przeglądarka pokazuje tylko „Header fields are too long”, ma zapisane duże ciasteczka innego urządzenia,
które wcześniej działało pod tym adresem. Usuń ciasteczka dla tego adresu albo otwórz okno prywatne.

Gotowe obrazy po każdej kompilacji trafiają do `bin/<lite|full|tfbus|gatealarm>/<env>/<wersja>/`: `firmware.bin` do
aktualizacji przez sieć, komplet plików z `flash_args`, `upload.sh`, `target.json` i `FLASH_USB.txt` do wgrania przez
USB oraz `firmware.elf` do analizy zrzutów pamięci.

## Ekran serwisowy (Waveshare)

Ekran serwisowy pokazuje diagnostykę, stan CLU i adres IP. Przydaje się, gdy płytka jest w sieci, ale nie da się
do niej dostać. Nie jest pomyślany jako stały skrót do diagnostyki.

Jak go otworzyć gestem:

- Po włączeniu płytki przez 20 s trwa okno startowe, liczone od pierwszego pokazania widoku SmartPanel.
  Dotyk rozpoczęty w tym oknie nie jest naciśnięciem przycisku panelu i nie trafia do CLU.
- Przytrzymaj palec na ekranie 10 s bez puszczania, a otworzy się ekran serwisowy.
- Jeśli puścisz wcześniej, nic się nie stanie. Po upływie 20 s dotyk działa już normalnie jako SmartPanel,
  a przytrzymanie palca nie otwiera nic serwisowego.
- Ekran serwisowy zostaje do restartu płytki. Z niego nie da się wrócić do panelu.

Ekran serwisowy pojawia się też sam, gdy nie ma sieci, czyli działa punkt dostępowy konfiguracji albo łącze
nie działa dłużej niż 60 s.

Na stałe ekran serwisowy włącza ustawienie „Tryb ekranu” (SmartPanel albo Serwisowy) w zakładce Ekran na stronie
WWW openClu.

## Aktualizacja przez sieć

- Strona WWW: Serwis → Aktualizacja firmware → plik `bin/<lite|full|tfbus|gatealarm>/<env>/<wersja>/firmware.bin`.
- Skrypt: `python3 platform/scripts/flash/flash.py <env> --ota <ip>`, hasło administratora w zmiennej
  `OPENCLU_ADMIN_PASSWORD`.

Nowy firmware jest potwierdzany po 60 s poprawnej pracy. Jeśli wcześniej wystąpi awaria, openClu sam wraca do
poprzedniej wersji.

## Testy

```
pio test -e native                          # logika na komputerze (wymaga g++)
pio test -e waveshare-s3-lcd43-n16r8-test   # testy sprzętowe na podłączonej płytce
```

Testy wspólnej bazy: `cd platform && pio test -e native`.

## Czcionki

Wbudowane czcionki LVGL nie mają polskich znaków, więc projekt ma własne (`src/ui/fonts/`, generowane
z `assets/fonts/`). Po zmianie zakresu znaków uruchom `python scripts/gen/ui_fonts.py` (wymaga Node.js). Zwykła
kompilacja Node.js nie potrzebuje.

## Licencje zasobów

- Montserrat – SIL Open Font License 1.1 (`assets/fonts/OFL.txt`).
- DejaVu Sans – licencja w `assets/fonts/DejaVuSans-LICENSE.txt`.
- FontAwesome 5 Free – SIL OFL 1.1 (czcionki) / MIT, w wersji dołączonej do repozytorium LVGL.

## Licencja

Kod źródłowy openClu jest udostępniony na licencji PolyForm Noncommercial 1.0.0 (plik [LICENSE](LICENSE)).
Wolno go używać, zmieniać i rozpowszechniać w celach niekomercyjnych. Użycie komercyjne wymaga osobnej zgody
autora. Zasoby wymienione wyżej mają własne licencje.
