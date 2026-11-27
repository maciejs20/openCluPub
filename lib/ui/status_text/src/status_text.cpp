// Polish texts of device states for openClu's screen (status_text.h): lookup tables of the wake
// causes, reset reasons and restart reasons, the same as the lists of the web page.

#include "status_text.h"

#include <cstdio>
#include <cstring>

namespace status_text
{
namespace
{

// API name and its Polish text.
struct Pair
{
  const char *api;
  const char *pl;
};

// Wake causes of power_manager::wake_cause_name().
constexpr Pair kWakeCauses[] = {
    {"power-on/reset", "włączenie lub reset"},
    {"touch", "dotyk ekranu"},
    {"timer", "timer"},
    {"other", "inna"},
};

// Leading names of the reset reason text (supervisor reset_reason_str()).
constexpr Pair kResetNames[] = {
    {"power-on", "włączenie zasilania"},
    {"external reset", "przycisk reset"},
    {"software restart", "restart programowy"},
    {"panic/exception", "awaria (wyjątek)"},
    {"interrupt watchdog", "watchdog przerwań"},
    {"task watchdog", "watchdog zadań"},
    {"other watchdog", "watchdog"},
    {"deep sleep wake", "wybudzenie z uśpienia"},
    {"brownout", "spadek napięcia"},
    {"usb reset", "reset przez USB"},
    {"jtag reset", "reset przez JTAG"},
    {"unknown", "nieznana"},
};

// Restart reasons after "restart: " (supervisor::restart_reason_name()).
constexpr Pair kRestartNames[] = {
    {"user", "restart na żądanie"},
    {"ota", "restart po aktualizacji"},
    {"settings", "restart po zmianie ustawień"},
    {"heap_low", "restart z braku pamięci"},
    {"ota_rollback", "powrót do poprzedniego firmware"},
    {"board_function", "restart po zmianie funkcji płytki"},
    {"lua_script", "restart po błędzie skryptu"},
    {"telnet", "restart z konsoli telnet (reset/killme)"},
    {"net_uplink", "restart po zmianie łącza sieciowego"},
    {"lua_panic", "restart po awarii Lua (panic)"},
    {"identity", "restart po zmianie tożsamości w Object Managerze"},
};

// Prefix of a restart reason text.
constexpr char kRestartPrefix[] = "restart: ";

template <std::size_t N>
// Polish text of `api` in `table`, or nullptr when the table does not have it.
const char *find(const Pair (&table)[N], const char *api)
{
  for (const Pair &p : table)
  {
    if (std::strcmp(p.api, api) == 0)
    {
      return p.pl;
    }
  }
  return nullptr;
}

} // namespace

// Polish name of a wake cause (see the header).
const char *wake_cause(const char *name)
{
  if (name == nullptr)
  {
    return "";
  }
  const char *pl = find(kWakeCauses, name);
  return pl != nullptr ? pl : name;
}

// Polish form of a reset reason text (see the header).
const char *reset_reason(const char *text, char *out, std::size_t size)
{
  const char *in = text != nullptr ? text : "";
  // A restart the firmware asked for: the whole text is its reason.
  const std::size_t prefix_len = sizeof kRestartPrefix - 1;
  if (std::strncmp(in, kRestartPrefix, prefix_len) == 0)
  {
    const char *pl = find(kRestartNames, in + prefix_len);
    std::snprintf(out, size, "%s", pl != nullptr ? pl : in);
    return out;
  }
  // A known leading name, followed by nothing or by the details in brackets.
  for (const Pair &p : kResetNames)
  {
    const std::size_t len = std::strlen(p.api);
    if (std::strncmp(in, p.api, len) == 0 && (in[len] == '\0' || in[len] == ' '))
    {
      std::snprintf(out, size, "%s%s", p.pl, in + len);
      return out;
    }
  }
  std::snprintf(out, size, "%s", in);
  return out;
}

namespace
{

// Short Polish names of what the escalation left out, in API order (the screen line is narrow); returns the count.
std::size_t safe_mode_parts(const crash_escalation::Decision &d, const char *(&parts)[6])
{
  std::size_t n = 0;
  if (d.disabled(crash_escalation::Subsystem::Grenton))
  {
    parts[n++] = "CLU";
  }
  if (d.disabled(crash_escalation::Subsystem::Plugins))
  {
    parts[n++] = "wtyczki";
  }
  if (d.disabled(crash_escalation::Subsystem::Ui))
  {
    parts[n++] = "ekran";
  }
  if (d.web != crash_escalation::WebMode::Full)
  {
    parts[n++] = d.web == crash_escalation::WebMode::Off ? "WWW" : "część WWW";
  }
  if (d.net != crash_escalation::NetMode::Normal)
  {
    parts[n++] = d.net == crash_escalation::NetMode::ApOnly ? "sieć poza AP" : "zapisana sieć";
  }
  if (d.settings == crash_escalation::SettingsMode::Defaults)
  {
    parts[n++] = "zapisane ustawienia";
  }
  return n;
}

} // namespace

// Polish line of the crash escalation state (see the header).
const char *safe_mode(const crash_escalation::Decision &d, char *out, std::size_t size)
{
  if (d.level == crash_escalation::Level::Normal)
  {
    std::snprintf(out, size, "nie");
    return out;
  }
  const char *parts[6] = {};
  const std::size_t n = safe_mode_parts(d, parts);
  const char *level = d.level == crash_escalation::Level::Rescue ? "ratunkowy" : "częściowy";
  int used = std::snprintf(out, size, "%s, wył.:", level);
  for (std::size_t i = 0; i < n && used >= 0 && static_cast<std::size_t>(used) < size; ++i)
  {
    used += std::snprintf(out + used, size - static_cast<std::size_t>(used), "%s %s", i == 0 ? "" : ",", parts[i]);
  }
  return out;
}

// Polish word of a registration state, in the order of portal_reg::State.
const char *portal_state(portal_reg::State s)
{
  static constexpr const char *kWords[] = {"wyłączony",       "czeka na sieć",  "zła nazwa openClu",
                                           "adres spoza LAN", "szukam portalu", "nie znaleziono",
                                           "zarejestrowany",  "odrzucony",      "błąd połączenia"};
  const auto i = static_cast<std::size_t>(s);
  return i < sizeof(kWords) / sizeof(kWords[0]) ? kWords[i] : "?";
}

} // namespace status_text
