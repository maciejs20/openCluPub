#pragma once

// Nakładka "Aktualizacja firmware" (warstwa górna LVGL) – postęp i wynik OTA.
// Funkcje wyłącznie z zadania UI.

namespace ui::service
{

void ota_overlay_create();
void ota_overlay_update(int percent);
void ota_overlay_finish(bool ok);
// Wołane co ~1 s: chowa nakładkę po wyświetleniu błędu.
void ota_overlay_tick();

} // namespace ui::service
