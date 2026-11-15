// Plugin health decision and load state texts (see plugin_health.h).

#include "plugin_health.h"

namespace plugins
{

// Fixed API text of each state.
const char *board_config_state_name(BoardConfigState state)
{
  switch (state)
  {
  case BoardConfigState::Missing: return "missing";
  case BoardConfigState::Loaded: return "ok";
  case BoardConfigState::Invalid: return "invalid";
  case BoardConfigState::OtherBoard: return "other_board";
  case BoardConfigState::ReadError: return "read_error";
  case BoardConfigState::NoFiles: return "no_files";
  }
  return "?";
}

// A missing file is the normal default, a valid one is used; every other state lost the file.
bool config_state_failed(BoardConfigState state)
{
  return state != BoardConfigState::Missing && state != BoardConfigState::Loaded;
}

// Counts every irregularity once per item (each file, channel and binding is its own entry on the
// dashboard; the overflow is one entry whatever its count).
PluginHealth plugin_health(const PluginHealthInput &in)
{
  PluginHealth out;
  const bool esp32_failed = config_state_failed(in.esp32_config);
  out.not_started = esp32_failed || in.file_issues > 0;
  out.degraded = out.not_started;
  uint32_t count = (esp32_failed ? 1u : 0u) + in.file_issues + in.unavailable + in.binding_issues +
                   (in.input_overflow > 0 ? 1u : 0u) + in.adc_errors + in.expander_faults;
  out.issue_count = static_cast<uint16_t>(count > UINT16_MAX ? UINT16_MAX : count);
  return out;
}

// Not started outranks the other irregularities.
const char *plugin_health_level(const PluginHealth &h)
{
  if (h.not_started)
  {
    return "err";
  }
  return h.issue_count > 0 ? "warn" : "ok";
}

} // namespace plugins
