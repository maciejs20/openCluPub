// Hardware tests on the board (Unity): pio test -e waveshare-s3-lcd43-n16r8-test
//
// Sprawdzają rzeczywisty sprzęt przez moduły firmware (src/bsp, src/core),
// bez uruchamiania aplikacji. Wymagają podłączonej płytki; ekran pokazuje
// kolejne plansze testowe (czerwony, zielony, niebieski) – obserwuj je.
// Test dotyku jest pasywny (odczyt bez błędu); test z palcem: UI -> Diagnostyka.

#include <Arduino.h>
#include <esp_flash.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <unity.h>

#include <cstring>

#include "bsp/board.h"
#include "bsp/ch422g/ch422g.h"
#include "bsp/display/display.h"
#include "bsp/gt911/gt911.h"
#include "bsp/i2c_bus.h"
#include "core/config_store.h"
#include "core/log.h"

namespace
{

constexpr uint8_t kCh422gConfigAddr = 0x24;

// Fills the single shown panel frame with `rgb565` and hands it to the driver as one area (the PARTIAL render
// path of the ui; the driver writes the cache back, the DMA sends the new pixels with its next pass).
void fill_screen(uint16_t rgb565)
{
  auto *px = static_cast<uint16_t *>(display::frame_buffer(0));
  TEST_ASSERT_NOT_NULL(px);
  const size_t count = display::frame_buffer_bytes() / sizeof(uint16_t);
  for (size_t i = 0; i < count; ++i)
  {
    px[i] = rgb565;
  }
  TEST_ASSERT_TRUE(display::draw(0, 0, static_cast<int32_t>(display::width()) - 1,
                                 static_cast<int32_t>(display::height()) - 1, px));
}

} // namespace

// Unity hooks: no per-test preparation or cleanup.
void setUp() {}
void tearDown() {}

// ---------------- moduł ESP32-S3 ----------------

// The module reports 16 MB of flash.
void test_flash_is_16mb()
{
  uint32_t size = 0;
  TEST_ASSERT_EQUAL(ESP_OK, esp_flash_get_size(nullptr, &size));
  TEST_ASSERT_EQUAL_UINT32(16u * 1024u * 1024u, size);
}

// At least 7 MB of PSRAM; a 1 MB block keeps a written pattern.
void test_psram_present_and_working()
{
  const size_t total = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(7u * 1024u * 1024u, total);
  constexpr size_t kBytes = 1024 * 1024;
  uint32_t *p = static_cast<uint32_t *>(heap_caps_malloc(kBytes, MALLOC_CAP_SPIRAM));
  TEST_ASSERT_NOT_NULL(p);
  for (size_t i = 0; i < kBytes / 4; ++i)
  {
    p[i] = static_cast<uint32_t>(i) * 2654435761u;
  }
  size_t errors = 0;
  for (size_t i = 0; i < kBytes / 4; ++i)
  {
    errors += p[i] != static_cast<uint32_t>(i) * 2654435761u;
  }
  heap_caps_free(p);
  TEST_ASSERT_EQUAL_size_t(0, errors);
}

// The flashed partition table has both 6 MB app slots and the core dump partition of the project.
void test_partition_table_matches_project()
{
  const esp_partition_t *app0 =
      esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);
  const esp_partition_t *app1 =
      esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, nullptr);
  const esp_partition_t *core =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, nullptr);
  TEST_ASSERT_NOT_NULL_MESSAGE(app0, "brak app0 – wgraj tablicę partycji przez USB");
  TEST_ASSERT_NOT_NULL(app1);
  TEST_ASSERT_NOT_NULL(core);
  TEST_ASSERT_EQUAL_UINT32(0x600000, app0->size);
  TEST_ASSERT_EQUAL_UINT32(0x600000, app1->size);
}

// ---------------- I2C, ekspander, dotyk ----------------

// The I2C bus driver starts.
void test_i2c_bus_starts()
{
  TEST_ASSERT_TRUE(i2c_bus::init());
}

// CH422G answers on its config address, starts, and keeps EXIO5 (USB select) high.
void test_ch422g_responds_and_configures()
{
  TEST_ASSERT_EQUAL_STRING("ok", i2c_bus::result_name(i2c_bus::probe(kCh422gConfigAddr)));
  TEST_ASSERT_TRUE(ch422g::init());
  // EXIO5 = 1 odcina natywne USB. Konsola testu jest na UART (CH343).
  TEST_ASSERT_TRUE(ch422g::get_cached(board::kExioUsbSel));
}

// GT911 starts, reports product id "911" and one of its two addresses.
void test_gt911_identity()
{
  TEST_ASSERT_TRUE(gt911::init());
  const gt911::Info &info = gt911::info();
  TEST_ASSERT_EQUAL_STRING("911", info.product_id);
  TEST_ASSERT_TRUE(info.address == board::kTouchAddr || info.address == board::kTouchAddrAlt);
}

// 20 touch reads without a bus error and with a point count within the limit.
void test_gt911_read_without_error()
{
  gt911::Point pts[gt911::kMaxPoints];
  for (int i = 0; i < 20; ++i)
  {
    uint8_t count = 0xFF;
    TEST_ASSERT_TRUE(gt911::read(pts, gt911::kMaxPoints, count));
    TEST_ASSERT_LESS_OR_EQUAL_UINT8(gt911::kMaxPoints, count);
    delay(20);
  }
}

// The touch INT line stays at one level without a touch.
void test_touch_int_idle_level_is_stable()
{
  const int level = gt911::int_idle_level(100);
  TEST_ASSERT_TRUE_MESSAGE(level == 0 || level == 1, "linia INT zmienia się bez dotyku (nie dotykaj ekranu)");
}

// ---------------- wyświetlacz ----------------

// The panel starts with the backlight on and shows red, green and blue planes (operator watches the screen).
void test_display_init_and_color_planes()
{
  TEST_ASSERT_TRUE(display::init());
  TEST_ASSERT_TRUE(display::set_backlight(true));
  fill_screen(0xF800); // czerwony
  delay(700);
  fill_screen(0x07E0); // zielony
  delay(700);
  fill_screen(0x001F); // niebieski
  delay(700);
  fill_screen(0x0000);
}

// The backlight switches off and on and reports its state.
void test_backlight_switching()
{
  TEST_ASSERT_TRUE(display::set_backlight(false));
  TEST_ASSERT_FALSE(display::backlight_on());
  delay(300);
  TEST_ASSERT_TRUE(display::set_backlight(true));
  TEST_ASSERT_TRUE(display::backlight_on());
}

// ---------------- ustawienia (NVS) ----------------

// A settings change survives a re-read from NVS; the original value is restored afterwards.
void test_config_store_roundtrip()
{
  config_store::init();
  const uint32_t original = config_store::get().screen_off_s;
  const uint32_t probe = original == 120 ? 130 : 120;

  JsonDocument patch;
  patch["screen_off_s"] = probe;
  config_store::UpdateResult r = config_store::update(patch.as<JsonObjectConst>());
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_EQUAL_UINT32(probe, config_store::get().screen_off_s);
  TEST_ASSERT_TRUE(config_store::init()); // ponowny odczyt z NVS
  TEST_ASSERT_EQUAL_UINT32(probe, config_store::get().screen_off_s);

  patch["screen_off_s"] = original; // przywrócenie
  r = config_store::update(patch.as<JsonObjectConst>());
  TEST_ASSERT_TRUE(r.ok());
}

// An out-of-range screen_off_s is refused with the field name.
void test_config_store_rejects_invalid()
{
  JsonDocument patch;
  patch["screen_off_s"] = 3;
  const config_store::UpdateResult r = config_store::update(patch.as<JsonObjectConst>());
  TEST_ASSERT_FALSE(r.ok());
  TEST_ASSERT_EQUAL_STRING("screen_off_s", r.validation.field);
}

// Arduino entry: runs all hardware tests once.
void setup()
{
  delay(2000); // czas na otwarcie portu przez pio test
  applog::init();
  UNITY_BEGIN();
  RUN_TEST(test_flash_is_16mb);
  RUN_TEST(test_psram_present_and_working);
  RUN_TEST(test_partition_table_matches_project);
  RUN_TEST(test_i2c_bus_starts);
  RUN_TEST(test_ch422g_responds_and_configures);
  RUN_TEST(test_gt911_identity);
  RUN_TEST(test_gt911_read_without_error);
  RUN_TEST(test_touch_int_idle_level_is_stable);
  RUN_TEST(test_display_init_and_color_planes);
  RUN_TEST(test_backlight_switching);
  RUN_TEST(test_config_store_roundtrip);
  RUN_TEST(test_config_store_rejects_invalid);
  UNITY_END();
}

// Arduino loop: nothing to do after the tests.
void loop()
{
  delay(1000);
}
