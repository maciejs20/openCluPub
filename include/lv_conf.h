/**
 * Konfiguracja LVGL 9.2 dla panelu (800x480 RGB565, ESP32-S3).
 *
 * Tylko ustawienia różne od domyślnych – resztę uzupełnia lv_conf_internal.h.
 * LVGL jest wołany WYŁĄCZNIE z zadania UI (src/ui/ui.cpp), stąd LV_OS_NONE.
 */
#ifndef LV_CONF_H
#define LV_CONF_H

/* ---- kolory i pamięć ---- */
#define LV_COLOR_DEPTH 16

/* LVGL own pool (0.2.14, operator decision 2026-10-14): the builtin TLSF allocator on a PSRAM block reserved at
 * lv_init() (LV_MEM_POOL_ALLOC, src/ui/lv_port_mem.cpp) and grown in chunks by the ui task.  LVGL no longer takes
 * the shared PSRAM heap lock, which web-page heap walks on core 0 hold for up to 37 ms (hypothesis Z-507).
 * LV_MEM_SIZE = cfg::kLvglPoolInitialBytes (checked by a static_assert in lv_port_mem.cpp). */
#define LV_USE_STDLIB_MALLOC LV_STDLIB_BUILTIN
#define LV_MEM_SIZE (256U * 1024U)
#define LV_MEM_POOL_INCLUDE "lv_port_mem_pool.h"
#define LV_MEM_POOL_ALLOC lv_port_mem_pool_alloc
/* String functions: LVGL builtin.  The C library versions (0.2.12) were reverted on 2026-10-14: on the board the
 * full-screen render got slower (render_us_max 251.6 ms vs 207.8 ms in 0.2.11) and the screen lost sync during the
 * web capture; the IRAM placement of the draw code (board-fastmem, also reverted) cost 65 KB of internal RAM
 * (internal_free 46.0 KB vs 111.0 KB) and flickered more. */
#define LV_USE_STDLIB_STRING LV_STDLIB_BUILTIN
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_BUILTIN

/* ---- system ---- */
#define LV_USE_OS LV_OS_NONE
#define LV_DEF_REFR_PERIOD 20 /* ms; ramka RGB ~26 ms (16 MHz) */
#define LV_DPI_DEF 130

/* ---- rysowanie ---- */
#define LV_DRAW_SW_SUPPORT_RGB565 1
#define LV_DRAW_SW_COMPLEX 1

/* ---- logi i asercje ---- */
#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 0 /* własny callback -> dziennik aplikacji */
#define LV_USE_ASSERT_NULL 1
#define LV_USE_ASSERT_MALLOC 1
/* LV_ASSERT_HANDLER domyślnie zatrzymuje zadanie UI -> watchdog -> reset
 * ze zrzutem pamięci: błąd jest widoczny w diagnostyce, a panel wraca. */

/* ---- czcionki: własne z polskimi znakami (scripts/gen/ui_fonts.py) ---- */
#define LV_FONT_MONTSERRAT_14 0
#define LV_FONT_CUSTOM_DECLARE \
    LV_FONT_DECLARE(font_pl_14) \
    LV_FONT_DECLARE(font_pl_20) \
    LV_FONT_DECLARE(font_pl_28) \
    LV_FONT_DECLARE(font_clock_72)
#define LV_FONT_DEFAULT &font_pl_20

/* ---- motyw ---- */
#define LV_USE_THEME_DEFAULT 1
#define LV_THEME_DEFAULT_DARK 1
#define LV_THEME_DEFAULT_GROW 1
#define LV_THEME_DEFAULT_TRANSITION_TIME 80

/* ---- image decoders ---- */
#define LV_USE_TJPGD 0

/* ---- dodatki nieużywane ---- */
#define LV_USE_SYSMON 0
#define LV_BUILD_EXAMPLES 0
#define LV_USE_DEMO_WIDGETS 0

#endif /* LV_CONF_H */
