// SSD1306 OLED service screen (Z-793): line texts, layout, SSD1306 page format and the lit-window Controller.
// Declarations and the contract in oled_service_view.h.

#include "oled_service_view.h"

#include <cstdio>
#include <cstring>

#include "oled_canvas.h"
#include "status_view.h"

namespace oled_service_view
{

namespace
{

// Font size of every line (smartpanel_oled font 1, cap height 10 px, Polish letters included).
constexpr int kFont = 1;
// Gap in pixels left of the right-aligned remaining time, cleared so the version text never touches it.
constexpr int kRightGap = 3;
// Milliseconds per minute of the remaining-time text.
constexpr std::uint32_t kMinuteMs = 60000;

// Polish texts of the fault bits, in bit order (kFaultGrenton is formatted with its count in format_lines()).
constexpr const char *kFaultTexts[kFaultKinds] = {
  "Brak sieci",
  "CLU, problemy",
  "Zegar RTC nie działa",
  "Błąd magistrali I2C",
  "Obraz nie pasuje",
  "Tryb awaryjny",
  "Mało pamięci RAM",
};

// Mask of the known fault bits.
constexpr std::uint16_t kFaultMask = static_cast<std::uint16_t>((1u << kFaultKinds) - 1u);

// `text` or "" for nullptr.
const char *or_empty(const char *text)
{
  return text != nullptr ? text : "";
}

// Address line: uplink prefix and address while the uplink has one, "brak sieci" otherwise.
void format_net(const Input &in, Lines &out)
{
  const char *ip = or_empty(in.ip);
  if (!in.uplink_up || ip[0] == '\0')
  {
    std::snprintf(out.net, sizeof out.net, "%s", "brak sieci");
    return;
  }
  const char *prefix = "";
  switch (in.uplink)
  {
  case net_uplink::Link::Eth:
    prefix = "LAN ";
    break;
  case net_uplink::Link::WifiSta:
    prefix = "Wi-Fi ";
    break;
  case net_uplink::Link::WifiAp:
    prefix = "AP ";
    break;
  case net_uplink::Link::None:
    break;
  }
  std::snprintf(out.net, sizeof out.net, "%s%s", prefix, ip);
}

// Grenton line: absent in an image without the CLU emulation, not running, or its phase.
void format_grenton(const Input &in, Lines &out)
{
  if (!in.grenton_present)
  {
    std::snprintf(out.grenton, sizeof out.grenton, "%s", "CLU: brak");
  }
  else if (!in.grenton_running)
  {
    std::snprintf(out.grenton, sizeof out.grenton, "%s", "CLU nie działa");
  }
  else
  {
    std::snprintf(out.grenton, sizeof out.grenton, "CLU: %s", grenton_screen::phase_text(in.grenton_phase));
  }
}

// Fault count line and the text of the first fault (empty without faults).
void format_faults(const Input &in, Lines &out)
{
  const std::uint16_t faults = faults_of(in);
  const int n = fault_count(faults);
  if (n == 0)
  {
    std::snprintf(out.faults, sizeof out.faults, "%s", "Brak usterek");
    out.fault[0] = '\0';
    return;
  }
  std::snprintf(out.faults, sizeof out.faults, "Usterki: %d", n);
  for (int bit = 0; bit < kFaultKinds; ++bit)
  {
    const auto f = static_cast<Fault>(1u << bit);
    if ((faults & f) == 0)
    {
      continue;
    }
    if (f == kFaultGrenton)
    {
      std::snprintf(out.fault, sizeof out.fault, "%s: %u", fault_text(f), static_cast<unsigned>(in.grenton_issues));
    }
    else
    {
      std::snprintf(out.fault, sizeof out.fault, "%s", fault_text(f));
    }
    return;
  }
}

} // namespace

// Page order of section 8.7: column x of page p holds rows 8p..8p+7, bit 0 on top.
void to_pages(const Framebuffer &fb, std::uint8_t (&out)[kFrameBytes])
{
  for (int page = 0; page < kPages; ++page)
  {
    for (int x = 0; x < kPageBytes; ++x)
    {
      std::uint8_t b = 0;
      for (int bit = 0; bit < 8; ++bit)
      {
        if (fb.get_pixel(x, page * 8 + bit))
        {
          b = static_cast<std::uint8_t>(b | (1u << bit));
        }
      }
      out[page * kPageBytes + x] = b;
    }
  }
}

// Input faults plus the two derived ones.
std::uint16_t faults_of(const Input &in)
{
  std::uint16_t f = static_cast<std::uint16_t>(in.faults & kFaultMask & ~(kFaultNetwork | kFaultGrenton));
  if (!in.uplink_up || or_empty(in.ip)[0] == '\0')
  {
    f = static_cast<std::uint16_t>(f | kFaultNetwork);
  }
  if (in.grenton_present && (!in.grenton_running || in.grenton_issues > 0))
  {
    f = static_cast<std::uint16_t>(f | kFaultGrenton);
  }
  return f;
}

// Counts the known bits.
int fault_count(std::uint16_t faults)
{
  int n = 0;
  for (int bit = 0; bit < kFaultKinds; ++bit)
  {
    n += (faults >> bit) & 1u;
  }
  return n;
}

// Text of exactly one known bit.
const char *fault_text(Fault f)
{
  for (int bit = 0; bit < kFaultKinds; ++bit)
  {
    if (static_cast<std::uint16_t>(f) == (1u << bit))
    {
      return kFaultTexts[bit];
    }
  }
  return "";
}

// Ceiling of the remaining milliseconds in minutes.
std::uint32_t remaining_minutes(std::uint32_t elapsed_ms, std::uint32_t lit_ms)
{
  if (elapsed_ms >= lit_ms)
  {
    return 0;
  }
  const std::uint32_t left = lit_ms - elapsed_ms;
  return left / kMinuteMs + (left % kMinuteMs != 0 ? 1u : 0u);
}

// Fills every line (see the header for the texts).
void format_lines(const Input &in, std::uint32_t lit_ms, Lines &out)
{
  format_net(in, out);
  std::snprintf(out.version, sizeof out.version, "openClu %s", or_empty(in.version));
  std::snprintf(out.remaining, sizeof out.remaining, "%u min",
                static_cast<unsigned>(remaining_minutes(in.elapsed_ms, lit_ms)));
  format_grenton(in, out);
  format_faults(in, out);
}

// Compares every text.
bool same(const Lines &a, const Lines &b)
{
  return std::strcmp(a.net, b.net) == 0 && std::strcmp(a.version, b.version) == 0
         && std::strcmp(a.remaining, b.remaining) == 0 && std::strcmp(a.grenton, b.grenton) == 0
         && std::strcmp(a.faults, b.faults) == 0 && std::strcmp(a.fault, b.fault) == 0;
}

// Five lines at kLineY; the remaining time right-aligned over a cleared box on the version line.
void render(const Lines &lines, Framebuffer &fb)
{
  fb.clear();
  smartpanel_oled::MonoCanvas canvas(fb);
  canvas.text(0, kLineY[0], lines.net, kFont);
  canvas.text(0, kLineY[1], lines.version, kFont);
  const int right_x = Framebuffer::kWidth - smartpanel_oled::text_width(lines.remaining, kFont);
  canvas.box(right_x - kRightGap, kLineY[1] - 1, Framebuffer::kWidth - 1, kLineY[2] - 2, 0);
  canvas.text(right_x, kLineY[1], lines.remaining, kFont);
  canvas.text(0, kLineY[2], lines.grenton, kFont);
  canvas.text(0, kLineY[3], lines.faults, kFont);
  canvas.text(0, kLineY[4], lines.fault, kFont);
}

// Stores the window, period and off attempts (at least one).
Controller::Controller(std::uint32_t lit_ms, std::uint32_t period_ms, std::uint8_t off_attempts)
  : lit_ms_(lit_ms), period_ms_(period_ms), off_attempts_(off_attempts > 0 ? off_attempts : 1)
{
}

// Done, TurnOff (failed attempts spaced by the period), Refresh or Idle in that priority (see the header).
Step Controller::next(std::uint32_t now_ms)
{
  if (done_)
  {
    return Step::Done;
  }
  if (now_ms - window_start_ >= lit_ms_)
  {
    // A failed attempt is retried only one period later (A6-04): a bus held by another task for a few hundred ms
    // must not use up all attempts at once.
    if (off_tries_ > 0 && now_ms - last_off_ < period_ms_)
    {
      return Step::Idle;
    }
    last_off_ = now_ms;
    return Step::TurnOff;
  }
  if (!refreshed_ || now_ms - last_refresh_ >= period_ms_)
  {
    refreshed_ = true;
    last_refresh_ = now_ms;
    return Step::Refresh;
  }
  return Step::Idle;
}

// Starts a new window at `now_ms`; after an off attempt the panel is blank (or off), so nothing counts as shown.
bool Controller::wake(std::uint32_t now_ms)
{
  const bool restart = done_ || off_tries_ > 0;
  window_start_ = now_ms;
  refreshed_ = false;
  if (restart)
  {
    done_ = false;
    off_tries_ = 0;
    shown_valid_ = false;
    draw_ok_ = true;
  }
  return restart;
}

// Keeps the lines for drawn(); a draw is needed when nothing valid is shown or the texts changed.
bool Controller::compose(const Lines &lines)
{
  pending_ = lines;
  return !shown_valid_ || !same(shown_, lines);
}

// Records the draw result; true on a change of the result.
bool Controller::drawn(bool ok)
{
  if (ok)
  {
    shown_ = pending_;
  }
  shown_valid_ = ok;
  const bool changed = ok != draw_ok_;
  draw_ok_ = ok;
  return changed;
}

// Counts the attempt; Done after success or the last allowed attempt.
void Controller::turned_off(bool ok)
{
  ++off_tries_;
  if (ok || off_tries_ >= off_attempts_)
  {
    done_ = true;
  }
}

// Debounce: the state flips after kKeySamples consecutive samples that differ from it; a flip to pressed is a press.
bool KeyPress::sample(bool pressed)
{
  if (pressed == down_)
  {
    run_ = 0;
    return false;
  }
  if (++run_ < kKeySamples)
  {
    return false;
  }
  run_ = 0;
  down_ = pressed;
  return pressed;
}

} // namespace oled_service_view
