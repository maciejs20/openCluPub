# ESP32-S3-DevKitC-1 N16R8

Środowisko `esp32s3-devkit-n16r8`, obraz pełny. Specyfikacja: `src/bsp/boards/esp32s3_devkit/board_spec.h`. Tabela
celów, limity i piny dla wtyczek: [targets.md](../targets.md). Płytka jest tylko kompilowana i objęta testami
automatycznymi; nie sprawdzono jej na sprzęcie.

## Sprzęt

- Moduł ESP32-S3-WROOM-1 N16R8 albo zgodny moduł N16R8 (klony DevKitC-1 z takim modułem i rozkładem pinów też
  pasują): 16 MB flash, 8 MB PSRAM octal. GPIO26–32 zajmuje pamięć flash, GPIO35–37 PSRAM;
  wtyczki ich nie dostają.
- Nie ma wyświetlacza, dotyku, karty SD ani nadajnika RS485. Każdy wolny GPIO jest na listwach pinów.
- USB: USB-Serial-JTAG na GPIO19/20 oraz UART0 (GPIO43/44) przez mostek USB-UART.
- Piny rozruchowe: GPIO0 (przycisk BOOT), GPIO3 (JTAG, tylko wejście), GPIO45, GPIO46.
- GPIO1–10 mają ADC1, więc pomiar analogowy działa razem z Wi-Fi. GPIO11–20 mają tylko ADC2, który zajmuje Wi-Fi.
- Dioda RGB na GPIO38 (wersja płytki v1.1) albo GPIO48 (v1.0) obciąża tę linię.

## Firmware na tej płytce

- Płytka nie ma wyświetlacza, więc nie ma zadania `ui`, a zadanie `clu` działa na rdzeniu 1. Moduł
  `SMART_PANEL_FM_4` nie jest przyjmowany (I-28).
- Sieć: Wi-Fi, z punktem dostępowym konfiguracji w razie braku sieci.
- RS485 wymaga zewnętrznego nadajnika 3,3 V (podłączenie: [targets.md](../targets.md), „Uwagi o podłączeniu”).
  Domyślne magistrale są wyłączone.
- GPIO0 ma w specyfikacji rolę „przycisk BOOT – tryb serwisowy”, ale firmware nie odczytuje tego przycisku.

## Źródła

Karta katalogowa ESP32-S3 i instrukcja ESP32-S3-DevKitC-1 (Espressif); komentarz na początku `board_spec.h`.

## Otwarte kwestie sprzętowe

- Od wersji płytki (v1.0 albo v1.1) zależy, na którym GPIO jest dioda RGB.
