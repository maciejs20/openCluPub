// SSD1306 OLED service screen (lib/diag/diag_oled_service_view, Z-793): SSD1306 page order, line texts (address or
// "brak sieci", version, remaining time, Grenton state, faults), exact layout in the framebuffer, and the Controller's
// refresh / redraw-on-change / 5-minute off decisions, the S2 key wake (operator 2026-10-28) and the key debounce.
// Writes PBM dumps to .pio/oled_dumps/ for review.
// pio test -e native -f native/diag/test_oled_service_view

#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <system_error>

#include "oled_canvas.h"
#include "oled_service_view.h"

using namespace oled_service_view;

namespace
{

// Lit window of the tests: the 5 minutes of the operator decision (cfg::kOledLitMs, op. 2026-10-23).
constexpr std::uint32_t kLit = 300000;
// Refresh period of the tests (cfg::kOledRefreshMs).
constexpr std::uint32_t kPeriod = 1000;

// A healthy panel on Ethernet in the project phase.
Input healthy()
{
  Input in;
  in.uplink = net_uplink::Link::Eth;
  in.uplink_up = true;
  in.ip = "10.77.11.48";
  in.version = "0.5.28";
  in.grenton_present = true;
  in.grenton_running = true;
  in.grenton_phase = "project";
  in.elapsed_ms = 0;
  return in;
}

// Number of lit pixels in rows y0..y1 and columns x0..x1 (inclusive).
int lit_in(const Framebuffer &fb, int x0, int y0, int x1, int y1)
{
  int n = 0;
  for (int y = y0; y <= y1; ++y)
  {
    for (int x = x0; x <= x1; ++x)
    {
      n += fb.get_pixel(x, y) ? 1 : 0;
    }
  }
  return n;
}

// Writes `fb` as a PBM P1 file (1 = lit); true on success.
bool write_pbm(const Framebuffer &fb, const char *path)
{
  FILE *f = std::fopen(path, "wb");
  if (f == nullptr)
  {
    return false;
  }
  std::fprintf(f, "P1\n128 64\n");
  for (int y = 0; y < Framebuffer::kHeight; ++y)
  {
    for (int x = 0; x < Framebuffer::kWidth; ++x)
    {
      std::fprintf(f, "%c ", fb.get_pixel(x, y) ? '1' : '0');
    }
    std::fprintf(f, "\n");
  }
  const bool written = !std::ferror(f);
  return std::fclose(f) == 0 && written;
}

} // namespace

// Resets nothing: every test builds its own data.
void setUp() {}

// Nothing to clean up.
void tearDown() {}

// Page order: pixel (x, y) is bit y % 8 of byte (y / 8) * 128 + x; corners and an inner pixel.
void test_to_pages_maps_corners_and_bits()
{
  Framebuffer fb;
  fb.set_pixel(0, 0, true);
  fb.set_pixel(127, 63, true);
  fb.set_pixel(5, 10, true);
  std::uint8_t out[kFrameBytes];
  std::memset(out, 0xAA, sizeof out);
  to_pages(fb, out);
  TEST_ASSERT_EQUAL_HEX8(0x01, out[0]);
  TEST_ASSERT_EQUAL_HEX8(0x80, out[7 * 128 + 127]);
  TEST_ASSERT_EQUAL_HEX8(0x04, out[1 * 128 + 5]);
  int set = 0;
  for (std::uint8_t b : out)
  {
    set += b != 0 ? 1 : 0;
  }
  TEST_ASSERT_EQUAL_INT(3, set);
}

// The SSD1306 command bytes of the datasheet flow: init without display on, off sequence, address window.
void test_ssd1306_command_bytes()
{
  const std::uint8_t init[] = { 0xAE, 0xA8, 0x3F, 0xD3, 0x00, 0x40, 0xA1, 0xC8, 0xDA, 0x12, 0x81, 0x7F,
                                0xA4, 0xA6, 0xD5, 0x80, 0x8D, 0x14, 0x20, 0x00 };
  TEST_ASSERT_EQUAL_size_t(sizeof init, sizeof kInitCommands);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(init, kInitCommands, sizeof init);
  const std::uint8_t off[] = { 0xAE, 0x8D, 0x10 };
  TEST_ASSERT_EQUAL_HEX8_ARRAY(off, kOffCommands, sizeof off);
  const std::uint8_t window[] = { 0x21, 0x00, 0x7F, 0x22, 0x00, 0x07 };
  TEST_ASSERT_EQUAL_HEX8_ARRAY(window, kAddressWindow, sizeof window);
  TEST_ASSERT_EQUAL_HEX8(0xAF, kCmdDisplayOn);
  TEST_ASSERT_EQUAL_HEX8(0x00, kControlCommands);
  TEST_ASSERT_EQUAL_HEX8(0x40, kControlData);
}

// Remaining minutes round up: 5 at the start, 5 just after, 4 at 60 s, 1 just below the end, 0 at and after it.
void test_remaining_minutes_boundaries()
{
  TEST_ASSERT_EQUAL_UINT32(5, remaining_minutes(0, kLit));
  TEST_ASSERT_EQUAL_UINT32(5, remaining_minutes(1, kLit));
  TEST_ASSERT_EQUAL_UINT32(5, remaining_minutes(59999, kLit));
  TEST_ASSERT_EQUAL_UINT32(4, remaining_minutes(60000, kLit));
  TEST_ASSERT_EQUAL_UINT32(1, remaining_minutes(299999, kLit));
  TEST_ASSERT_EQUAL_UINT32(0, remaining_minutes(300000, kLit));
  TEST_ASSERT_EQUAL_UINT32(0, remaining_minutes(300001, kLit));
}

// Fault texts: one per known bit, "" for no bit, two bits or an unknown bit.
void test_fault_texts()
{
  TEST_ASSERT_EQUAL_STRING("Brak sieci", fault_text(kFaultNetwork));
  TEST_ASSERT_EQUAL_STRING("CLU, problemy", fault_text(kFaultGrenton));
  TEST_ASSERT_EQUAL_STRING("Zegar RTC nie działa", fault_text(kFaultRtc));
  TEST_ASSERT_EQUAL_STRING("Błąd magistrali I2C", fault_text(kFaultI2c));
  TEST_ASSERT_EQUAL_STRING("Obraz nie pasuje", fault_text(kFaultBoard));
  TEST_ASSERT_EQUAL_STRING("Tryb awaryjny", fault_text(kFaultSafeMode));
  TEST_ASSERT_EQUAL_STRING("Mało pamięci RAM", fault_text(kFaultMemory));
  TEST_ASSERT_EQUAL_STRING("", fault_text(static_cast<Fault>(0)));
  TEST_ASSERT_EQUAL_STRING("", fault_text(static_cast<Fault>(kFaultRtc | kFaultI2c)));
  TEST_ASSERT_EQUAL_STRING("", fault_text(static_cast<Fault>(1u << kFaultKinds)));
}

// fault_count counts only the known bits.
void test_fault_count()
{
  TEST_ASSERT_EQUAL_INT(0, fault_count(0));
  TEST_ASSERT_EQUAL_INT(1, fault_count(kFaultMemory));
  TEST_ASSERT_EQUAL_INT(7, fault_count(0x7F));
  TEST_ASSERT_EQUAL_INT(7, fault_count(0xFFFF));
}

// Derived faults: network without an address (also uplink up with an empty address), Grenton not running or with
// issues, nothing for Grenton in an image without the CLU emulation; passed network/Grenton bits are ignored.
void test_faults_of_derived()
{
  Input in = healthy();
  TEST_ASSERT_EQUAL_HEX16(0, faults_of(in));
  in.faults = kFaultNetwork | kFaultGrenton | kFaultRtc;
  TEST_ASSERT_EQUAL_HEX16(kFaultRtc, faults_of(in));
  in = healthy();
  in.uplink_up = false;
  TEST_ASSERT_EQUAL_HEX16(kFaultNetwork, faults_of(in));
  in = healthy();
  in.ip = "";
  TEST_ASSERT_EQUAL_HEX16(kFaultNetwork, faults_of(in));
  in = healthy();
  in.ip = nullptr;
  TEST_ASSERT_EQUAL_HEX16(kFaultNetwork, faults_of(in));
  in = healthy();
  in.grenton_running = false;
  TEST_ASSERT_EQUAL_HEX16(kFaultGrenton, faults_of(in));
  in = healthy();
  in.grenton_issues = 2;
  TEST_ASSERT_EQUAL_HEX16(kFaultGrenton, faults_of(in));
  in.grenton_present = false;
  in.grenton_running = false;
  TEST_ASSERT_EQUAL_HEX16(0, faults_of(in));
}

// A healthy panel: every line exact, no fault line.
void test_format_healthy()
{
  Lines l;
  format_lines(healthy(), kLit, l);
  TEST_ASSERT_EQUAL_STRING("LAN 10.77.11.48", l.net);
  TEST_ASSERT_EQUAL_STRING("openClu 0.5.28", l.version);
  TEST_ASSERT_EQUAL_STRING("5 min", l.remaining);
  TEST_ASSERT_EQUAL_STRING("CLU: projektu", l.grenton);
  TEST_ASSERT_EQUAL_STRING("Brak usterek", l.faults);
  TEST_ASSERT_EQUAL_STRING("", l.fault);
}

// Address line per uplink, and "brak sieci" without an address (also with the uplink up but no address text).
void test_format_net_line()
{
  Input in = healthy();
  Lines l;
  in.uplink = net_uplink::Link::WifiSta;
  format_lines(in, kLit, l);
  TEST_ASSERT_EQUAL_STRING("Wi-Fi 10.77.11.48", l.net);
  in.uplink = net_uplink::Link::WifiAp;
  in.ip = "192.168.4.1";
  format_lines(in, kLit, l);
  TEST_ASSERT_EQUAL_STRING("AP 192.168.4.1", l.net);
  in.uplink = net_uplink::Link::None;
  format_lines(in, kLit, l);
  TEST_ASSERT_EQUAL_STRING("192.168.4.1", l.net);
  in.uplink_up = false;
  format_lines(in, kLit, l);
  TEST_ASSERT_EQUAL_STRING("brak sieci", l.net);
  in.uplink_up = true;
  in.ip = nullptr;
  format_lines(in, kLit, l);
  TEST_ASSERT_EQUAL_STRING("brak sieci", l.net);
}

// No network: the address line and the fault lines name it.
void test_format_no_network()
{
  Input in = healthy();
  in.uplink_up = false;
  in.ip = "";
  Lines l;
  format_lines(in, kLit, l);
  TEST_ASSERT_EQUAL_STRING("brak sieci", l.net);
  TEST_ASSERT_EQUAL_STRING("Usterki: 1", l.faults);
  TEST_ASSERT_EQUAL_STRING("Brak sieci", l.fault);
}

// Grenton line: factory and off phases, not running, and an image without the CLU emulation.
void test_format_grenton_line()
{
  Input in = healthy();
  Lines l;
  in.grenton_phase = "factory";
  format_lines(in, kLit, l);
  TEST_ASSERT_EQUAL_STRING("CLU: fabryczna", l.grenton);
  in.grenton_phase = "off";
  format_lines(in, kLit, l);
  TEST_ASSERT_EQUAL_STRING("CLU: wyłączona", l.grenton);
  in.grenton_phase = nullptr;
  format_lines(in, kLit, l);
  TEST_ASSERT_EQUAL_STRING("CLU: wyłączona", l.grenton);
  in.grenton_running = false;
  in.grenton_issues = 1;
  format_lines(in, kLit, l);
  TEST_ASSERT_EQUAL_STRING("CLU nie działa", l.grenton);
  TEST_ASSERT_EQUAL_STRING("CLU, problemy: 1", l.fault);
  in.grenton_present = false;
  format_lines(in, kLit, l);
  TEST_ASSERT_EQUAL_STRING("CLU: brak", l.grenton);
  TEST_ASSERT_EQUAL_STRING("Brak usterek", l.faults);
}

// Several faults: the count and the first one in bit order; the Grenton fault with its issue count.
void test_format_faults_present()
{
  Input in = healthy();
  in.faults = kFaultMemory | kFaultRtc;
  Lines l;
  format_lines(in, kLit, l);
  TEST_ASSERT_EQUAL_STRING("Usterki: 2", l.faults);
  TEST_ASSERT_EQUAL_STRING("Zegar RTC nie działa", l.fault);
  in.grenton_issues = 3;
  format_lines(in, kLit, l);
  TEST_ASSERT_EQUAL_STRING("Usterki: 3", l.faults);
  TEST_ASSERT_EQUAL_STRING("CLU, problemy: 3", l.fault);
  in.faults = kFaultSafeMode;
  in.grenton_issues = 0;
  format_lines(in, kLit, l);
  TEST_ASSERT_EQUAL_STRING("Tryb awaryjny", l.fault);
}

// Remaining time text at the window boundaries: "1 min" just below 5:00, "0 min" at it.
void test_format_remaining_boundary()
{
  Input in = healthy();
  Lines l;
  in.elapsed_ms = 60000;
  format_lines(in, kLit, l);
  TEST_ASSERT_EQUAL_STRING("4 min", l.remaining);
  in.elapsed_ms = 299999;
  format_lines(in, kLit, l);
  TEST_ASSERT_EQUAL_STRING("1 min", l.remaining);
  in.elapsed_ms = 300000;
  format_lines(in, kLit, l);
  TEST_ASSERT_EQUAL_STRING("0 min", l.remaining);
}

// same() compares every line.
void test_same_lines()
{
  Lines a;
  format_lines(healthy(), kLit, a);
  Lines b = a;
  TEST_ASSERT_TRUE(same(a, b));
  b.fault[0] = 'x';
  b.fault[1] = '\0';
  TEST_ASSERT_FALSE(same(a, b));
  b = a;
  b.remaining[0] = '4';
  TEST_ASSERT_FALSE(same(a, b));
}

// Layout: each line drawn at x 0 and its kLineY (1, 13, 25, 37, 49), the remaining time right-aligned; the render
// equals the same texts drawn on a MonoCanvas at those positions.
void test_render_positions_exact()
{
  TEST_ASSERT_EQUAL_INT(1, kLineY[0]);
  TEST_ASSERT_EQUAL_INT(13, kLineY[1]);
  TEST_ASSERT_EQUAL_INT(25, kLineY[2]);
  TEST_ASSERT_EQUAL_INT(37, kLineY[3]);
  TEST_ASSERT_EQUAL_INT(49, kLineY[4]);
  Input in = healthy();
  in.faults = kFaultRtc;
  Lines l;
  format_lines(in, kLit, l);
  Framebuffer fb;
  render(l, fb);
  Framebuffer ref;
  smartpanel_oled::MonoCanvas c(ref);
  c.text(0, 1, l.net, 1);
  c.text(0, 13, l.version, 1);
  c.text(128 - smartpanel_oled::text_width("5 min", 1), 13, "5 min", 1);
  c.text(0, 25, l.grenton, 1);
  c.text(0, 37, l.faults, 1);
  c.text(0, 49, l.fault, 1);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(ref.pixels, fb.pixels, Framebuffer::kTotalBytes);
  // Nothing lit on the edge rows outside the text: row 0 (above the first cap) and rows 62..63.
  TEST_ASSERT_EQUAL_INT(0, lit_in(fb, 0, 62, 127, 63));
}

// The longest IPv4 address with the Ethernet prefix fits the 128 px width (no glyph clipped).
void test_render_long_ip_fits()
{
  TEST_ASSERT_LESS_OR_EQUAL_INT(128, smartpanel_oled::text_width("LAN 255.255.255.255", 1));
  Input in = healthy();
  in.ip = "255.255.255.255";
  Lines l;
  format_lines(in, kLit, l);
  TEST_ASSERT_EQUAL_STRING("LAN 255.255.255.255", l.net);
  Framebuffer fb;
  render(l, fb);
  Framebuffer ref;
  smartpanel_oled::MonoCanvas c(ref);
  // Drawn without the right clip: the same pixels as with it, so nothing was cut.
  c.text(0, 1, l.net, 1, false);
  TEST_ASSERT_EQUAL_INT(lit_in(ref, 0, 0, 127, 11), lit_in(fb, 0, 0, 127, 11));
  TEST_ASSERT_GREATER_THAN_INT(0, lit_in(fb, 0, 0, 127, 11));
}

// A version long enough to reach the right edge never runs under the remaining time: the cleared box keeps only the
// remaining text's pixels there.
void test_render_long_version_cleared_under_remaining()
{
  Lines l;
  format_lines(healthy(), kLit, l);
  std::snprintf(l.version, sizeof l.version, "%s", "openClu 0.5.28-rc.1234567");
  Framebuffer fb;
  render(l, fb);
  const int right_x = 128 - smartpanel_oled::text_width(l.remaining, 1);
  Framebuffer only;
  smartpanel_oled::MonoCanvas c(only);
  c.text(right_x, 13, l.remaining, 1);
  TEST_ASSERT_EQUAL_INT(lit_in(only, right_x - 3, 12, 127, 23), lit_in(fb, right_x - 3, 12, 127, 23));
}

// Controller: Refresh on the first call, Idle inside the period, Refresh at it (from the last Refresh).
void test_controller_refresh_period()
{
  Controller c(kLit, kPeriod, 3);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Refresh), static_cast<int>(c.next(0)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Idle), static_cast<int>(c.next(999)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Refresh), static_cast<int>(c.next(1000)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Idle), static_cast<int>(c.next(1999)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Refresh), static_cast<int>(c.next(2500)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Idle), static_cast<int>(c.next(3499)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Refresh), static_cast<int>(c.next(3500)));
}

// 5-minute boundary: a Refresh just below 300 000 ms, TurnOff at and above it, Done for good after a successful off.
void test_controller_off_boundary()
{
  Controller c(kLit, kPeriod, 3);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Refresh), static_cast<int>(c.next(299999)));
  Controller at(kLit, kPeriod, 3);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::TurnOff), static_cast<int>(at.next(300000)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::TurnOff), static_cast<int>(c.next(300001)));
  c.turned_off(true);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Done), static_cast<int>(c.next(300002)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Done), static_cast<int>(c.next(400000)));
  // After a millis() wrap the panel stays off.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Done), static_cast<int>(c.next(5)));
}

// A failed off is tried again up to the limit, then Done (no endless traffic to a dead display).
void test_controller_off_retries_bounded()
{
  Controller c(kLit, kPeriod, 3);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::TurnOff), static_cast<int>(c.next(300000)));
  c.turned_off(false);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::TurnOff), static_cast<int>(c.next(301000)));
  c.turned_off(false);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::TurnOff), static_cast<int>(c.next(302000)));
  c.turned_off(false);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Done), static_cast<int>(c.next(303000)));
  Controller zero(kLit, kPeriod, 0);
  zero.turned_off(false);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Done), static_cast<int>(zero.next(300000)));
}

// A failed off is retried only one refresh period later (A6-04): Idle below the period, TurnOff at it.
void test_controller_off_retry_one_period_apart()
{
  Controller c(kLit, kPeriod, 3);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::TurnOff), static_cast<int>(c.next(300000)));
  c.turned_off(false);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Idle), static_cast<int>(c.next(300050)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Idle), static_cast<int>(c.next(300999)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::TurnOff), static_cast<int>(c.next(301000)));
  c.turned_off(false);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Idle), static_cast<int>(c.next(301999)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::TurnOff), static_cast<int>(c.next(302000)));
  c.turned_off(true);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Done), static_cast<int>(c.next(302001)));
}

// Redraw only on change: the first compose draws, the same lines after a successful draw do not, changed lines do.
void test_controller_redraw_only_on_change()
{
  Controller c(kLit, kPeriod, 3);
  Lines a;
  format_lines(healthy(), kLit, a);
  TEST_ASSERT_FALSE(c.shown());
  TEST_ASSERT_TRUE(c.compose(a));
  TEST_ASSERT_FALSE(c.drawn(true));
  TEST_ASSERT_TRUE(c.shown());
  TEST_ASSERT_TRUE(same(a, c.shown_lines()));
  TEST_ASSERT_FALSE(c.compose(a));
  TEST_ASSERT_FALSE(c.compose(a));
  Input in = healthy();
  in.elapsed_ms = 60000;
  Lines b;
  format_lines(in, kLit, b);
  TEST_ASSERT_TRUE(c.compose(b));
  c.drawn(true);
  TEST_ASSERT_TRUE(same(b, c.shown_lines()));
  TEST_ASSERT_FALSE(c.compose(b));
}

// A failed draw leaves nothing shown, so the same lines are drawn again; drawn() reports only result changes.
void test_controller_failed_draw_redraws_and_reports_once()
{
  Controller c(kLit, kPeriod, 3);
  Lines a;
  format_lines(healthy(), kLit, a);
  TEST_ASSERT_TRUE(c.compose(a));
  TEST_ASSERT_TRUE(c.drawn(false));
  TEST_ASSERT_FALSE(c.shown());
  TEST_ASSERT_TRUE(c.compose(a));
  TEST_ASSERT_FALSE(c.drawn(false));
  TEST_ASSERT_TRUE(c.compose(a));
  TEST_ASSERT_TRUE(c.drawn(true));
  TEST_ASSERT_FALSE(c.compose(a));
  TEST_ASSERT_FALSE(c.drawn(true));
}

namespace
{
// Step of `c` at `now` as int (Unity compares ints).
int step_at(Controller &c, std::uint32_t now)
{
  return static_cast<int>(c.next(now));
}

// Runs `c` through a successful off at the end of the first window; leaves it Done.
void run_to_done(Controller &c)
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::TurnOff), step_at(c, kLit));
  c.turned_off(true);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Done), step_at(c, kLit + 1));
}
} // namespace

// Press while dark: the panel must be started again, a Refresh follows at once, nothing counts as shown (redraw).
void test_wake_while_dark_restarts_panel()
{
  Controller c(kLit, kPeriod, 3);
  Lines l;
  std::snprintf(l.version, sizeof l.version, "openClu 1");
  TEST_ASSERT_TRUE(c.compose(l));
  c.drawn(true);
  run_to_done(c);
  TEST_ASSERT_TRUE(c.wake(400000));
  TEST_ASSERT_FALSE(c.shown());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Refresh), step_at(c, 400000));
  TEST_ASSERT_TRUE(c.compose(l));
  TEST_ASSERT_FALSE(c.drawn(true));
  TEST_ASSERT_EQUAL_UINT32(0, c.lit_elapsed(400000));
}

// After a wake the window is 5 minutes from the press: lit below, TurnOff at and above, Done again after the off.
void test_wake_window_boundaries()
{
  Controller c(kLit, kPeriod, 3);
  run_to_done(c);
  const std::uint32_t t = 400000;
  c.wake(t);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Refresh), step_at(c, t));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Refresh), step_at(c, t + kLit - 1));
  TEST_ASSERT_EQUAL_UINT32(kLit - 1, c.lit_elapsed(t + kLit - 1));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::TurnOff), step_at(c, t + kLit));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::TurnOff), step_at(c, t + kLit + 1));
  c.turned_off(true);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Done), step_at(c, t + kLit + 2));
}

// Press while lit: only the window restarts (no panel start, shown lines kept), off 5 minutes after the press.
void test_wake_while_lit_restarts_window()
{
  Controller c(kLit, kPeriod, 3);
  Lines l;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Refresh), step_at(c, 0));
  c.compose(l);
  c.drawn(true);
  TEST_ASSERT_FALSE(c.wake(200000));
  TEST_ASSERT_TRUE(c.shown());
  TEST_ASSERT_FALSE(c.compose(l));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Refresh), step_at(c, 200000));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Refresh), step_at(c, kLit));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::TurnOff), step_at(c, 200000 + kLit));
}

// Press after a failed off attempt: the panel is started again and the off attempt counter starts from zero.
void test_wake_after_failed_off_resets_attempts()
{
  Controller c(kLit, kPeriod, 2);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::TurnOff), step_at(c, kLit));
  c.turned_off(false);
  TEST_ASSERT_TRUE(c.wake(kLit + 10));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::TurnOff), step_at(c, 2 * kLit + 10));
  c.turned_off(false);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::TurnOff), step_at(c, 2 * kLit + 10 + kPeriod));
  c.turned_off(false);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Step::Done), step_at(c, 2 * kLit + 11 + kPeriod));
}

// A press counts at the kKeySamples-th pressed sample (not before), once while held, again only after a release.
void test_key_press_once_per_hold()
{
  KeyPress k;
  TEST_ASSERT_EQUAL_UINT8(2, kKeySamples);
  TEST_ASSERT_FALSE(k.sample(false));
  TEST_ASSERT_FALSE(k.sample(true));
  TEST_ASSERT_TRUE(k.sample(true));
  for (int i = 0; i < 50; ++i)
  {
    TEST_ASSERT_FALSE(k.sample(true));
  }
  TEST_ASSERT_FALSE(k.sample(false));
  TEST_ASSERT_FALSE(k.sample(false));
  TEST_ASSERT_FALSE(k.sample(true));
  TEST_ASSERT_TRUE(k.sample(true));
}

// Bounce: single pressed samples never press; a single released sample in a hold neither re-arms nor presses again.
void test_key_bounce_ignored()
{
  KeyPress k;
  for (int i = 0; i < 10; ++i)
  {
    TEST_ASSERT_FALSE(k.sample(true));
    TEST_ASSERT_FALSE(k.sample(false));
  }
  TEST_ASSERT_FALSE(k.sample(true));
  TEST_ASSERT_TRUE(k.sample(true));
  TEST_ASSERT_FALSE(k.sample(false));
  TEST_ASSERT_FALSE(k.sample(true));
  TEST_ASSERT_FALSE(k.sample(true));
}

// Dumps three screens (healthy, no network with faults, image without Grenton) for review; each must light pixels.
void test_dump_screens()
{
  std::error_code ec;
  std::filesystem::create_directories(".pio/oled_dumps", ec);
  TEST_ASSERT_FALSE(ec);
  Lines l;
  Framebuffer fb;
  format_lines(healthy(), kLit, l);
  render(l, fb);
  TEST_ASSERT_GREATER_THAN_INT(0, lit_in(fb, 0, 0, 127, 63));
  TEST_ASSERT_TRUE(write_pbm(fb, ".pio/oled_dumps/service_healthy.pbm"));
  Input in = healthy();
  in.uplink_up = false;
  in.grenton_running = false;
  in.grenton_issues = 1;
  in.faults = kFaultRtc | kFaultMemory;
  in.elapsed_ms = 299999;
  format_lines(in, kLit, l);
  render(l, fb);
  TEST_ASSERT_TRUE(write_pbm(fb, ".pio/oled_dumps/service_faults.pbm"));
  in = healthy();
  in.ip = "255.255.255.255";
  in.grenton_phase = "off";
  in.faults = kFaultI2c;
  format_lines(in, kLit, l);
  render(l, fb);
  TEST_ASSERT_TRUE(write_pbm(fb, ".pio/oled_dumps/service_long_ip.pbm"));
}

// Runs every test of this file.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_to_pages_maps_corners_and_bits);
  RUN_TEST(test_ssd1306_command_bytes);
  RUN_TEST(test_remaining_minutes_boundaries);
  RUN_TEST(test_fault_texts);
  RUN_TEST(test_fault_count);
  RUN_TEST(test_faults_of_derived);
  RUN_TEST(test_format_healthy);
  RUN_TEST(test_format_net_line);
  RUN_TEST(test_format_no_network);
  RUN_TEST(test_format_grenton_line);
  RUN_TEST(test_format_faults_present);
  RUN_TEST(test_format_remaining_boundary);
  RUN_TEST(test_same_lines);
  RUN_TEST(test_render_positions_exact);
  RUN_TEST(test_render_long_ip_fits);
  RUN_TEST(test_render_long_version_cleared_under_remaining);
  RUN_TEST(test_controller_refresh_period);
  RUN_TEST(test_controller_off_boundary);
  RUN_TEST(test_controller_off_retries_bounded);
  RUN_TEST(test_controller_off_retry_one_period_apart);
  RUN_TEST(test_controller_redraw_only_on_change);
  RUN_TEST(test_controller_failed_draw_redraws_and_reports_once);
  RUN_TEST(test_wake_while_dark_restarts_panel);
  RUN_TEST(test_wake_window_boundaries);
  RUN_TEST(test_wake_while_lit_restarts_window);
  RUN_TEST(test_wake_after_failed_off_resets_attempts);
  RUN_TEST(test_key_press_once_per_hold);
  RUN_TEST(test_key_bounce_ignored);
  RUN_TEST(test_dump_screens);
  return UNITY_END();
}
