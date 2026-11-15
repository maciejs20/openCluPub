#pragma once

// Service screen of the SSD1306 128x64 OLED on a board with the `oled_service` feature (KC868-A2v3; operator
// 2026-10-23 and 2026-10-27, Z-793): a read-only screen with the address, the firmware version, the Grenton state and
// the faults, lit only for the first minutes after start and then off for good (burn-in).  This library holds every
// decision of it: the text of each line, the layout in the 1-bit framebuffer of smartpanel_oled (MonoCanvas, font
// size 1), the SSD1306 command bytes and page format, and the Controller that decides when to refresh, when the
// shown lines changed and when to switch the panel off.  The bsp driver (src/bsp/ssd1306/) only sends the bytes; the
// app-loop glue (src/diag/oled_service/) only reads the snapshots and calls the driver.
//
// No hardware, OS or logging.  Not thread-safe: one owner (the app loop); the Controller and the line buffers live in
// the caller's memory.

#include <cstddef>
#include <cstdint>

#include "net_uplink.h"     // net_uplink::Link
#include "oled_renderer.h" // smartpanel_oled::Framebuffer128x64

namespace oled_service_view
{

using Framebuffer = smartpanel_oled::Framebuffer128x64;

// ---------------------------------------------------------------------------
// SSD1306 facts (Solomon Systech SSD1306 datasheet rev 1.1)

// Control byte before a command stream: Co = 0, D/C# = 0, every following byte is a command (section 8.1.5.2).
inline constexpr std::uint8_t kControlCommands = 0x00;
// Control byte before display RAM data: Co = 0, D/C# = 1 (section 8.1.5.2).
inline constexpr std::uint8_t kControlData = 0x40;

// Start sequence of the datasheet's software initialisation flow ("Application Example", rev 1.1 p. 64) for a 128x64
// panel, without its last step (display on, kCmdDisplayOn): the driver clears the display RAM first, so the random
// RAM content of power-up is never shown.  Added to the flow: horizontal addressing (20h 00h, section 10.1.3), so one
// address window (kAddressWindow) takes the whole frame in page order.
inline constexpr std::uint8_t kInitCommands[] = {
  0xAE,       // display off (sleep) while configuring (10.1.12)
  0xA8, 0x3F, // multiplex ratio 64 (10.1.11)
  0xD3, 0x00, // display offset 0 (10.1.15)
  0x40,       // display start line 0 (10.1.6)
  0xA1,       // segment re-map: column 127 -> SEG0, x = 0 on the left with the usual module mounting (10.1.8)
  0xC8,       // COM scan from COM63 to COM0: page 0 on top (10.1.14)
  0xDA, 0x12, // COM pins: alternative configuration, the 128x64 wiring (10.1.18)
  0x81, 0x7F, // contrast 7Fh, the datasheet flow value (10.1.7)
  0xA4,       // display follows the RAM content (10.1.9)
  0xA6,       // normal (not inverted) display (10.1.10)
  0xD5, 0x80, // clock divide 1, oscillator frequency 8h: the reset value (10.1.16)
  0x8D, 0x14, // charge pump on (application note "Charge Pump Regulator", 8Dh 14h before display on)
  0x20, 0x00, // horizontal addressing mode (10.1.3)
};
// Display on (10.1.12), sent after the cleared frame.
inline constexpr std::uint8_t kCmdDisplayOn = 0xAF;
// Display off, then charge pump off: the order of the charge pump application note (AEh before 8Dh 10h).
inline constexpr std::uint8_t kOffCommands[] = { 0xAE, 0x8D, 0x10 };
// Address window of a full frame in horizontal mode: columns 0..127 (21h, 10.1.4), pages 0..7 (22h, 10.1.5).
inline constexpr std::uint8_t kAddressWindow[] = { 0x21, 0x00, 0x7F, 0x22, 0x00, 0x07 };

// Display RAM layout (section 8.7): 8 pages of 8 rows; one byte per column and page, bit 0 the top row of the page.
inline constexpr int kPages = 8;
inline constexpr int kPageBytes = 128;
inline constexpr std::size_t kFrameBytes = static_cast<std::size_t>(kPages * kPageBytes);

// Converts the row-major framebuffer (bit 7 = left pixel) to the SSD1306 page order: byte `page * 128 + x`, bit
// `y % 8` = pixel (x, y) with y in page `y / 8`.
void to_pages(const Framebuffer &fb, std::uint8_t (&out)[kFrameBytes]);

// ---------------------------------------------------------------------------
// Screen content

// Fault bits in the order the screen lists them (the first set one is shown in full).  Network and Grenton are
// derived from Input by faults_of(); the glue passes the others in Input::faults.
enum Fault : std::uint16_t
{
  kFaultNetwork = 1u << 0,  // no uplink address
  kFaultGrenton = 1u << 1,  // the Grenton module does not run or the dashboard lists its issues
  kFaultRtc = 1u << 2,      // the board RTC did not answer (/health/ready "rtc")
  kFaultI2c = 1u << 3,      // the board I2C bus did not start
  kFaultBoard = 1u << 4,    // the boot check of the board has an error (/health/ready "board")
  kFaultSafeMode = 1u << 5, // the crash escalation left parts out (/health/ready "safe_mode")
  kFaultMemory = 1u << 6,   // little free internal RAM (/health/ready "memory")
};
// Number of Fault bits.
inline constexpr int kFaultKinds = 7;

// What the screen shows, copied by the glue from the snapshots.  Pointers may be nullptr (empty text).
struct Input
{
  net_uplink::Link uplink = net_uplink::Link::None; // uplink of the shown address (net::Status::uplink)
  bool uplink_up = false;          // the uplink has an address
  const char *ip = nullptr;        // the address of the uplink
  const char *version = nullptr;   // firmware version (first CHANGELOG.md header)
  bool grenton_present = false;    // the image has the CLU emulation (Features::clu)
  bool grenton_running = false;    // the Grenton task published a status
  const char *grenton_phase = nullptr; // "off", "factory" or "project" (grenton::Snapshot::phase)
  std::uint16_t grenton_issues = 0;    // entries of the dashboard's Grenton list (grenton_screen::issue_count)
  std::uint16_t faults = 0;        // Fault bits other than kFaultNetwork and kFaultGrenton
  std::uint32_t elapsed_ms = 0;    // time since start
};

// Texts of the screen, one per line; the remaining lit time sits right-aligned on the version line.
struct Lines
{
  char net[32] = {};
  char version[32] = {};
  char remaining[12] = {};
  char grenton[40] = {};
  char faults[24] = {};
  char fault[40] = {};
};

// Pen y (cap top) of line `i` (0..4) in font size 1: 1 + 12 i, so lower-case accents (-1) stay on screen and the
// descenders of the last line (+12) end at row 61.
inline constexpr int kLineY[] = { 1, 13, 25, 37, 49 };

// Every fault of `in`: Input::faults plus kFaultNetwork without an uplink address and kFaultGrenton when the image
// has the CLU emulation and its task does not run or has dashboard issues.
std::uint16_t faults_of(const Input &in);

// Number of set Fault bits in `faults` (bits above the known kinds are ignored).
int fault_count(std::uint16_t faults);

// Polish text of one fault bit; "" for a value that is not exactly one known bit.  kFaultGrenton has its own text
// with the count (format_lines()).
const char *fault_text(Fault f);

// Whole minutes the screen stays lit after `elapsed_ms`, rounded up (300 000 ms window: 5 at 0 ms, 1 at 299 999 ms);
// 0 at or after `lit_ms`.
std::uint32_t remaining_minutes(std::uint32_t elapsed_ms, std::uint32_t lit_ms);

// Fills every line from `in` (`lit_ms`: length of the lit window).  Texts: "LAN <ip>" / "Wi-Fi <ip>" / "AP <ip>" or
// "brak sieci"; "openClu <version>"; "<n> min"; "Grenton: <phase>" ("fabryczna", "projektu", "wyłączona"), "Grenton
// nie działa" or "Grenton: brak" (image without the CLU emulation); "Brak usterek" or "Usterki: <n>"; the first
// fault ("Grenton, problemy: <n>" for the Grenton one), empty without faults.
void format_lines(const Input &in, std::uint32_t lit_ms, Lines &out);

// True when both hold the same texts.
bool same(const Lines &a, const Lines &b);

// Draws `lines` into `fb` (cleared first): five lines of font size 1 at kLineY, the remaining time right-aligned on
// the version line over a cleared box, so a long version never runs under it.
void render(const Lines &lines, Framebuffer &fb);

// ---------------------------------------------------------------------------
// Refresh and lit window

// What the glue does on this call of Controller::next().
enum class Step : std::uint8_t
{
  Idle,    // nothing due
  Refresh, // read the snapshots, format the lines, compose()
  TurnOff, // send kOffCommands, then turned_off()
  Done,    // the panel is off: no I2C traffic to it until wake()
};

// Lit window and refresh decisions of the screen.  States: lit (Idle / Refresh by the period) until `lit_ms` after
// the window start (boot, or the last wake()), then TurnOff until the off commands went through or `off_attempts`
// attempts failed, then Done until the next wake() (S2 key, operator 2026-10-28).
class Controller
{
public:
  // `lit_ms`: lit window from start; `period_ms`: refresh period; `off_attempts`: off tries before giving up (>= 1).
  Controller(std::uint32_t lit_ms, std::uint32_t period_ms, std::uint8_t off_attempts);

  // Decision for `now_ms` (time since start): Done after the off step ended; TurnOff at or after `lit_ms` from the
  // window start, after a failed attempt again only `period_ms` after it (Idle until then); Refresh on the first
  // call of a window and when `period_ms` passed since the last Refresh; Idle otherwise.
  Step next(std::uint32_t now_ms);

  // Key press at `now_ms`: a new lit window of `lit_ms` starts at `now_ms` with a Refresh at the next call.  Returns
  // true when the panel has to be started again first (an off attempt was made: TurnOff or Done); false while lit
  // (only the window restarts, the shown lines stay).
  bool wake(std::uint32_t now_ms);

  // Time of the current lit window at `now_ms` (for the remaining-time line).
  std::uint32_t lit_elapsed(std::uint32_t now_ms) const { return now_ms - window_start_; }

  // Takes the freshly formatted `lines`; true when they differ from the shown ones (or nothing is shown, or the last
  // draw failed): the caller renders and draws them, then calls drawn().
  bool compose(const Lines &lines);

  // Result of the draw of the composed lines: on success they become the shown lines; a failure leaves nothing
  // shown, so the next Refresh draws again.  Returns true when the result differs from the previous one (the first
  // failure, the first success after failures): the caller logs only then.
  bool drawn(bool ok);

  // Result of one off attempt: Done after a success or after `off_attempts` attempts.
  void turned_off(bool ok);

  // Lines last drawn successfully (valid while shown() is true).
  const Lines &shown_lines() const { return shown_; }
  // True while the panel shows shown_lines().
  bool shown() const { return shown_valid_; }

private:
  std::uint32_t lit_ms_;
  std::uint32_t period_ms_;
  std::uint32_t window_start_ = 0; // start of the lit window: 0 at boot, the last wake() after
  std::uint8_t off_attempts_;
  std::uint8_t off_tries_ = 0;
  std::uint32_t last_off_ = 0; // time of the last TurnOff (spaces retries by period_ms_)
  bool done_ = false;
  bool refreshed_ = false;     // a Refresh was returned at least once
  std::uint32_t last_refresh_ = 0;
  bool shown_valid_ = false;
  bool draw_ok_ = true;        // result of the last draw (true before the first)
  Lines pending_{};
  Lines shown_{};
};

// Press detection of a key sampled at a fixed period (S2 on the KC868-A2v3, operator 2026-10-28): a press counts once
// it reads pressed for kKeySamples consecutive samples, and the key re-arms only after kKeySamples consecutive released
// samples, so a held key counts once and a single bouncing sample neither presses nor re-arms.
inline constexpr std::uint8_t kKeySamples = 2;

class KeyPress
{
public:
  // One sample (`pressed`: the key reads pressed now); true exactly once per press.
  bool sample(bool pressed);

private:
  std::uint8_t run_ = 0;  // consecutive samples that differ from the debounced state
  bool down_ = false;     // debounced state: pressed
};

} // namespace oled_service_view
