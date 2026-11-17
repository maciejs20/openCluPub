# Waveshare ESP32-S3-Touch-LCD-4.3

Specyfikacja: `src/bsp/boards/waveshare_s3_lcd43/board_spec.h`. Tabela celów, limity i piny dla wtyczek:
[targets.md](../targets.md). Pełny opis sprzętu (piny, ekspander, zasilanie, pułapki): [HARDWARE.md](../../HARDWARE.md).
Płytka jest sprawdzona na sprzęcie.

## Środowiska

| Środowisko | Rodzaj obrazu | Zastosowanie |
|---|---|---|
| `waveshare-s3-lcd43-n16r8` (domyślne) | pełny | emulacja CLU z Lua i symulacją panelu `SMART_PANEL_FM_4` na ekranie |
| `waveshare-s3-lcd43-n16r8-ota` | pełny | to samo środowisko z wgrywaniem przez sieć |
| `waveshare-s3-lcd43-n16r8-test` | pełny | testy sprzętowe na podłączonej płytce (`pio test`) |

Wszystkie używają tablicy partycji `platform/partitions/16mb_ota_assets.csv` (z partycją na grafikę i czcionki).

## Sprzęt

- Moduł ESP32-S3-WROOM-1-N16R8: 16 MB flash, 8 MB PSRAM octal.
- Ekran RGB 800×480 (ST7262) z dotykiem GT911 i ekspanderem CH422G na magistrali I2C płytki (GPIO8/9).
- RS485: układ SP3485 na GPIO15 (TX) / GPIO16 (RX), kierunek przełączany automatycznie, bez linii DE.
- Gniazdo karty microSD.
- Jedyny wolny pin dla wtyczek to GPIO6 na złączu Sensor.
- Do wgrywania służy złącze USB-C „UART”.

## Firmware na tej płytce

- Obraz pełny: ekran pokazuje SmartPanel albo ekrany serwisowe. Zadanie `ui` obsługuje ekran i dotyk.
- Sieć: Wi-Fi. Przy braku sieci uruchamia się punkt dostępowy konfiguracji.
- RS485 płytki jest dostępny dla wtyczek jako magistrala `"uart":"board"`. Domyślna magistrala 1-Wire `ow1` na
  GPIO6 jest wyłączona.
- Zegara RTC nie ma.
