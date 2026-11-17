# Waveshare ESP32-S3-RS485-CAN

Specyfikacja: `src/bsp/boards/waveshare_s3_rs485can/board_spec.h`. Tabela celów, limity i piny dla wtyczek:
[targets.md](../targets.md). Opis sprzętu: [HARDWARE.md](../../HARDWARE.md). Płytka jest tylko kompilowana i objęta
testami automatycznymi; nie sprawdzono jej na sprzęcie.

## Środowiska

| Środowisko | Rodzaj obrazu | Zastosowanie |
|---|---|---|
| `waveshare-s3-rs485can-n16r8` | pełny | emulacja CLU z Lua |
| `waveshare-s3-rs485can-n16r8-ota` | pełny | to samo środowisko z wgrywaniem przez sieć |
| `waveshare-s3-rs485can-n16r8-tfbus` | moduł TF-Bus | płytka jako moduł `DIGITAL_INPUT_MINI_FM` na magistrali TF-Bus prawdziwego CLU (UART1, TX 17 / RX 18 / DE 21) |

## Sprzęt

- ESP32-S3R8 (8 MB PSRAM octal w układzie) z pamięcią flash W25Q128JVSI 16 MB. Zasilanie 7–36 V na złączu J2 albo
  5 V z USB-C.
- Piny dla wtyczek: GPIO1/2 na złączu J4, GPIO3–14 na złączu P1 (2×10, raster 2,0 mm). GPIO3 to pin rozruchowy
  i działa tylko jako wejście. GPIO11–14 mają tylko ADC2, więc przy włączonym Wi-Fi nie mierzą napięcia.
- Konsola UART0 jest tylko na P1-5 (TXD, GPIO43) i P1-7 (RXD, GPIO44), poziom 3,3 V, bez mostka USB-UART.
- USB-C to wyłącznie natywny port USB (USB-Serial-JTAG, GPIO19/20). Wgrywanie przez niego działa. Na macOS port
  nazywa się `/dev/cu.usbmodem*`.
- RS485: izolowany SP3485 na złączu J6 (A, B, SGND), TX GPIO17 / RX GPIO18 / DE GPIO21. Terminator 120 Ω załącza
  zworka H2 (fabrycznie wyłączony).
- CAN (TJA1051, złącze J5, zworka H1) nie jest używany.
- Zegar RTC PCF85063 (adres 0x51) na wewnętrznej magistrali I2C GPIO38/39, przerwanie na GPIO40. Do złącza J7
  wolno podłączyć tylko ogniwo ładowalne, bo płytka ładuje je z 3,3 V bez ograniczenia prądu.

## Firmware na tej płytce

- Płytka nie ma wyświetlacza, więc nie ma zadania `ui`, a zadanie `clu` działa na rdzeniu 1. Moduł
  `SMART_PANEL_FM_4` nie jest przyjmowany (I-28).
- Sieć: Wi-Fi, z punktem dostępowym konfiguracji w razie braku sieci.
- RS485: magistrala wtyczek `rs485-1` z `"uart":"board"` (UART1 z linią DE na GPIO21). W konfiguracji fabrycznej
  jest wyłączona.
- RTC (odstępstwo A-110): czas systemowy jest odtwarzany z układu przy starcie i zapisywany do niego po każdej
  synchronizacji SNTP oraz po `SetDateTime`. Stan widać w `/api/status` (`time.source`, `hw.rtc`) i w
  `/health/ready` (kontrola `rtc`).
- Limity i stosy są takie jak na DevKitC.

## Otwarte kwestie sprzętowe

- GPIO21 (DE) nie jest sterowany, gdy magistrala RS485 płytki jest wyłączona. Nie sprawdzono na płytce, czy
  nadajnik trzyma wtedy linię.
