#pragma once

// Pełnoekranowe testy sprzętu (warstwa górna LVGL):
//  - test kolorów: kolejne plansze (R, G, B, biel, czerń, gradienty) – stuknięcie
//    przechodzi dalej; wykrywa martwe piksele i zamienione linie RGB,
//  - test dotyku: znacznik podąża za palcem, współrzędne na ekranie;
//    wykrywa martwe strefy i złą kalibrację osi.
// W trakcie testu panel nie wygasza ekranu (blokada zasilania UiHold).
// Funkcje wyłącznie z zadania UI.

namespace ui::service
{

void show_color_test();
void show_touch_test();

} // namespace ui::service
