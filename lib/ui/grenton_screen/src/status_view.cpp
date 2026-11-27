// Grenton status screen logic: line texts, with the irregularity count passed in from the fault list (status_view.h).

#include "status_view.h"

#include <cstdio>
#include <cstring>

namespace grenton_screen
{
namespace
{

// Text of a possibly null pointer.
const char *text_or_empty(const char *text)
{
  return text != nullptr ? text : "";
}

// Cuts an incomplete UTF-8 character from the end of `text` (left by a truncating snprintf), so the screen never
// gets half a Polish letter.
void trim_utf8_tail(char *text)
{
  const std::size_t len = std::strlen(text);
  if (len == 0)
  {
    return;
  }
  std::size_t start = len - 1;
  while (start > 0 && (static_cast<unsigned char>(text[start]) & 0xC0u) == 0x80u)
  {
    --start;
  }
  const auto lead = static_cast<unsigned char>(text[start]);
  const std::size_t need = lead >= 0xF0u ? 4 : (lead >= 0xE0u ? 3 : (lead >= 0xC0u ? 2 : 1));
  if (len - start < need)
  {
    text[start] = '\0';
  }
}

} // namespace

// Polish phase name for the screen.
const char *phase_text(const char *phase)
{
  const char *p = text_or_empty(phase);
  if (std::strcmp(p, "factory") == 0)
  {
    return "fabryczna";
  }
  if (std::strcmp(p, "project") == 0)
  {
    return "projektu";
  }
  return "wyłączona";
}

// The Secret Key is shown only while the CLU waits to be added to a project.
bool shows_secret_key(const char *phase)
{
  return std::strcmp(text_or_empty(phase), "factory") == 0;
}

// Builds every line; a missing value is shown as "brak", never as an empty placeholder.
void format_status(const StatusInput &in, StatusLines &out, std::uint16_t issues)
{
  if (!in.running)
  {
    std::snprintf(out.phase, sizeof out.phase, "%s", "Emulacja CLU nie działa");
  }
  else
  {
    std::snprintf(out.phase, sizeof out.phase, "Faza: %s", phase_text(in.phase));
  }
  // "0.0.0.0" is the address before the first connection (Runtime::ip).
  const char *ip = text_or_empty(in.ip);
  const bool has_ip = ip[0] != '\0' && std::strcmp(ip, "0.0.0.0") != 0;
  std::snprintf(out.ip, sizeof out.ip, "IP: %s", has_ip ? ip : "brak");
  if (in.sn != 0)
  {
    std::snprintf(out.sn, sizeof out.sn, "SN: %lu", static_cast<unsigned long>(in.sn));
  }
  else
  {
    std::snprintf(out.sn, sizeof out.sn, "%s", "SN: brak");
  }
  out.secret[0] = '\0';
  if (in.running && shows_secret_key(in.phase))
  {
    const char *key = text_or_empty(in.secret_key);
    std::snprintf(out.secret, sizeof out.secret, "Secret Key: %s", key[0] != '\0' ? key : "nie ustawiony");
  }
  const char *lua = text_or_empty(in.lua);
  std::snprintf(out.lua, sizeof out.lua, "%s: %s", in.static_engine ? "Projekt" : "Lua",
                lua[0] != '\0' ? lua : "brak danych");
  trim_utf8_tail(out.lua);
  if (issues == 0)
  {
    std::snprintf(out.issues, sizeof out.issues, "%s", "Nieprawidłowości: brak");
  }
  else
  {
    std::snprintf(out.issues, sizeof out.issues, "Nieprawidłowości: %u – szczegóły na pulpicie WWW",
                  static_cast<unsigned>(issues));
  }
}

// Keeps the shown data when a running module suddenly reads as not running (lock timeout).
bool accept_snapshot(bool shown_running, bool next_running)
{
  return next_running || !shown_running;
}

} // namespace grenton_screen
