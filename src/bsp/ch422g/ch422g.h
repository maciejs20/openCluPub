#pragma once

// Ekspander CH422G – linie EXIO0..7 jako wyjścia (reset dotyku i LCD,
// podświetlenie, CS karty SD, przełącznik USB/CAN).
//
// Protokół CH422G jest nietypowy: układ zajmuje kilka adresów I2C, a każdy
// adres to osobny "rejestr" (zapis 1 bajtu bez adresu rejestru):
//   0x24 – konfiguracja (bit0 IO_OE: EXIO jako wyjścia),
//   0x38 – stan wyjść EXIO0..7,
//   0x26 – odczyt wejść EXIO0..7.
// Stan wyjść nie jest odczytywalny, więc moduł trzyma jego kopię i zawsze
// zapisuje cały bajt. Zmiana jednej linii (wyliczenie bajtu, zapis, kopia)
// jest atomowa względem innych zadań – chroni ją muteks modułu.

#include <cstdint>

namespace ch422g
{

// Konfiguruje EXIO jako wyjścia i ustawia stan początkowy (bezpieczny:
// podświetlenie wyłączone, natywne USB odłączone, resety zwolnione).
bool init();
// True after a successful init(), set() or retry(); any task.
bool ready();

// While not ready, writes the configuration and the whole cached output byte again; true when the expander is ready.
// Takes the module mutex (200 ms wait); false for a busy lock or an I2C error.
bool retry();

// Sets one EXIO line; false for a bad line, a busy lock or an I2C error (cached copy unchanged).
bool set(uint8_t exio, bool high);

} // namespace ch422g
