# openClu

Firmware that emulates a Grenton CLU (`CLU_ZWAVE_2`) with its TF-Bus modules on an ESP32 board: Lua scripts from
Object Manager, UDP/TFTP/telnet like the CLU, simulated modules whose ports are bound to the board's IO through
plugins (ESP32 pins and ADC, PCF857x expanders, 1-Wire, RS485/Modbus RTU channels, MQTT with a port mirror), a web
page for configuration and diagnostics, OTA with rollback, watchdog. Build targets (0.2.57, details
[docs/targets.md](docs/targets.md)):

| Env | Board |
|---|---|
| `waveshare-s3-lcd43-n16r8` (default env) | Waveshare ESP32-S3-Touch-LCD-4.3 – 4,3" 800×480 touch screen, SmartPanel simulation |
| `esp32s3-devkit-n16r8` | ESP32-S3-DevKitC-1 N16R8, no display |

Compatibility with the CLU: [docs/zgodnosc.md](docs/zgodnosc.md), deviations [docs/odstepstwa.md](docs/odstepstwa.md).

| Dokument | Zawartość |
|---|---|
| [docs/instrukcja.md](docs/instrukcja.md) | instrukcja użytkownika |
| [HARDWARE.md](HARDWARE.md) | every supported target and what the firmware drives on it (Waveshare pins, expander, power, pitfalls) |
| [docs/targets.md](docs/targets.md), [docs/boards/](docs/boards/) | build targets, limits, pins; DevKitC notes; PSRAM required on every board |
| [docs/clu-plugins.md](docs/clu-plugins.md) | plugins: binding board IO to module ports |
| [docs/architektura.md](docs/architektura.md) | moduły, rdzenie, zadania, niezawodność |
| [docs/api.md](docs/api.md) | API HTTP, OTA, zrzut pamięci |
| [CHANGELOG.md](CHANGELOG.md) | historia zmian (źródło numeru wersji) |

## Wymagania

- [PlatformIO](https://platformio.org/) (VS Code + PlatformIO IDE albo `pio` CLI).
  Platforma (pioarduino 55.03.38, Arduino 3.3.8 / ESP-IDF 5.5.4, własny SDK z ustawieniami „high_perf”) pobierze się sama.
- **Windows:** włącz długie ścieżki (jednorazowo, jako administrator), inaczej rozpakowanie
  bibliotek ESP-IDF kończy się błędem `FileNotFoundError`:
  ```
  reg add HKLM\SYSTEM\CurrentControlSet\Control\FileSystem /v LongPathsEnabled /t REG_DWORD /d 1 /f
  ```
  Polecenia `pio` uruchamiaj z PowerShell albo terminala VS Code – instalator narzędzi ESP-IDF
  odmawia pracy w Git Bash/MSYS.
- Klonowanie razem z podmodułem `platform/` (wspólna baza espPlatform):
  ```
  git clone --recurse-submodules https://github.com/maciejs20/openCluPub.git
  ```
  Po zwykłym klonie katalog `platform/` jest pusty: `git submodule update --init`.
- Projekt na udziale sieciowym: skopiuj `platformio_local.ini.example` jako
  `platformio_local.ini` i ustaw lokalny `workspace_dir`.

## Pierwsze uruchomienie

1. Obraz nie zawiera żadnej sieci ani hasła (od 0.9.17): Wi-Fi i hasło administratora ustawia się w panelu.
   Stałe fabryczne CLU i login konsoli telnet są w `src/app/grenton_secrets.h` (w repozytorium; wzór
   `grenton_secrets.h.example`).
2. Podłącz płytkę przez USB (Waveshare: złącze **USB-C „UART”**, mostek CH343P – działa zawsze, z auto-resetem).
3. Zbuduj jeden cel (`pio run -e <env>`, np. `pio run -e esp32s3-devkit-n16r8`) albo wszystkie
   (`bash platform/scripts/build/build_all.sh`) i wgraj: `python3 platform/scripts/flash/flash.py <env> --port <port>`
   – build, flash (USB, OTA, macOS), versions and the core dump: [docs/targets.md](docs/targets.md) ch. 6
   „Build and flash”.
4. Po pierwszym wgraniu i po ustawieniach fabrycznych openClu na Wi-Fi startuje jako punkt dostępowy
   **openClu-XXXX** – połącz się i otwórz `http://192.168.4.1`, wpisz sieć i hasło administratora (Ustawienia).
   Obsługa openClu po pierwszym uruchomieniu: [docs/instrukcja.md](docs/instrukcja.md).
5. Jeśli przeglądarka pokazuje tylko „Header fields are too long”, ma zapisane duże obce ciasteczka dla adresu
   openClu (np. po innym urządzeniu pod tym adresem): usuń ciasteczka dla tego adresu albo otwórz okno prywatne
   (Z-860).

Gotowe obrazy po każdej kompilacji: `bin/<lite|full|tfbus>/<env>/<wersja>/` (`firmware.bin` do OTA, komplet + `target.json`, `FLASH_USB.txt`
do wgrania przez USB, `firmware.elf` do analizy zrzutów).

## Aktualizacja przez sieć

- WWW: Serwis → Aktualizacja firmware → `bin/<lite|full|tfbus>/<env>/<wersja>/firmware.bin`,
- PlatformIO: ustaw `upload_port` i hasło w `platformio_local.ini`, potem
  `pio run -e waveshare-s3-lcd43-n16r8-ota -t upload`,
- skrypt: `python3 platform/scripts/flash/flash.py <env> --ota <ip>` (hasło w `OPENCLU_ADMIN_PASSWORD`).

Nowy firmware jest potwierdzany po 60 s poprawnej pracy. Awaria wcześniej = automatyczny
powrót do poprzedniej wersji.

## Testy

```
pio test -e native       # logika na PC (wymaga g++)
pio test -e waveshare-s3-lcd43-n16r8-test   # sprzęt na podłączonej płytce
```
Testy narzędzi wspólnej bazy: `cd platform && pio test -e native`.

## Czcionki

Wbudowane czcionki LVGL nie mają polskich znaków – projekt ma własne (`src/ui/fonts/`,
generowane z `assets/fonts/`). Po zmianie zakresu znaków: `python scripts/gen/ui_fonts.py`
(wymaga Node.js). Zwykła kompilacja Node.js nie potrzebuje.

## Licencje zasobów

Montserrat – SIL Open Font License 1.1 (`assets/fonts/OFL.txt`); FontAwesome 5 Free – SIL OFL 1.1
(czcionki) / MIT, dołączony w wersji z repozytorium LVGL.

## Licencja

Kod źródłowy openClu jest udostępniony na licencji PolyForm Noncommercial 1.0.0 (plik [LICENSE](LICENSE)):
wolno go używać, zmieniać i rozpowszechniać w celach niekomercyjnych; użycie komercyjne wymaga osobnej zgody
autora. Zasoby opisane wyżej mają własne licencje.
