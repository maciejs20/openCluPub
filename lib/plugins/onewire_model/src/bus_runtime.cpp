// Run-time decisions of the 1-Wire plugin: sensor tracking, bus cycle, sensor table, bindings,
// dashboard level.  See bus_runtime.h.

#include "bus_runtime.h"

#include <cstring>

#include "target_parse.h"

namespace onewire_model
{

// A valid reading clears the failures; the loss is reported once, by the failure that reaches the limit.
TrackEvent track_read(Track &t, bool ok, uint8_t lost_after)
{
  if (ok)
  {
    t.fails = 0;
    if (t.present)
    {
      return TrackEvent::None;
    }
    t.present = true;
    return TrackEvent::Connected;
  }
  if (t.fails < UINT8_MAX)
  {
    ++t.fails;
  }
  const uint8_t limit = lost_after == 0 ? 1 : lost_after;
  if (t.present && t.fails >= limit)
  {
    t.present = false;
    return TrackEvent::Lost;
  }
  return TrackEvent::None;
}

// The next start scans before the first conversion.
void Cycle::stop()
{
  phase_ = Phase::Off;
  scan_requested_ = true;
  auto_pass_ = false;
  index_ = 0;
  rescan_armed_ = false;
  rescan_used_ = false;
}

// Served in Idle (a read cycle in progress finishes first).
void Cycle::request_scan()
{
  scan_requested_ = true;
}

// Transitions of the header comment; a scan request is taken only between cycles.
Step Cycle::next(uint32_t now_ms, bool running, uint8_t sensors, uint32_t conversion_ms, uint32_t period_ms)
{
  if (!running)
  {
    if (phase_ != Phase::Off)
    {
      stop();
    }
    return Step{Phase::Off, 0};
  }
  if (phase_ == Phase::Off)
  {
    phase_ = Phase::Scan;
    scan_requested_ = false;
    auto_pass_ = false;
    last_scan_ms_ = now_ms;
  }
  if (phase_ == Phase::Wait && now_ms - convert_ms_ >= conversion_ms)
  {
    phase_ = Phase::Read;
    index_ = 0;
  }
  if (phase_ == Phase::Read && index_ >= sensors)
  {
    phase_ = Phase::Idle;
  }
  if (phase_ == Phase::Idle && !start_scan(now_ms))
  {
    if (sensors > 0 && now_ms - cycle_start_ms_ >= period_ms)
    {
      phase_ = Phase::Convert;
      cycle_start_ms_ = now_ms;
    }
  }
  return Step{phase_, phase_ == Phase::Read ? index_ : static_cast<uint8_t>(0)};
}

// Idle: a requested scan first, then a due automatic one; each records the start of the pass.
bool Cycle::start_scan(uint32_t now_ms)
{
  if (scan_requested_)
  {
    scan_requested_ = false;
    auto_pass_ = false;
  }
  else if (auto_scan_ms_ > 0 && now_ms - last_scan_ms_ >= auto_scan_ms_)
  {
    auto_pass_ = true;
  }
  else
  {
    return false;
  }
  phase_ = Phase::Scan;
  last_scan_ms_ = now_ms;
  return true;
}

// A finished pass starts a read cycle at once (the sensors found get a value without waiting a period), except an
// automatic pass without a new ROM, which goes back to Idle with the cycle start kept.  An empty pass arms the
// rescan unless it was already used; a pass that saw devices makes it available again.
void Cycle::scan_step_done(bool finished, uint32_t now_ms, bool no_devices, bool new_rom)
{
  if (phase_ == Phase::Scan && finished)
  {
    if (auto_pass_ && !new_rom)
    {
      phase_ = Phase::Idle;
    }
    else
    {
      phase_ = Phase::Convert;
      cycle_start_ms_ = now_ms;
    }
    rescan_armed_ = no_devices && !rescan_used_;
    if (!no_devices)
    {
      rescan_used_ = false;
    }
  }
}

// Without a conversion the reads still run, so the sensors count their failures (a bus without presence
// loses its sensors).
void Cycle::converted(bool ok, uint32_t now_ms)
{
  if (phase_ != Phase::Convert)
  {
    return;
  }
  if (ok)
  {
    phase_ = Phase::Wait;
    convert_ms_ = now_ms;
    // The bus answers now although the last pass found nobody: scan again after this read cycle.
    if (rescan_armed_)
    {
      scan_requested_ = true;
      rescan_armed_ = false;
      rescan_used_ = true;
    }
  }
  else
  {
    phase_ = Phase::Read;
    index_ = 0;
  }
}

// Next sensor.
void Cycle::read_done()
{
  if (phase_ == Phase::Read && index_ < UINT8_MAX)
  {
    ++index_;
  }
}

// Linear search: at most kSensorCap entries.
AddResult table_add(Rom *roms, uint8_t &count, const Rom &rom, uint8_t &index)
{
  for (uint8_t i = 0; i < count; ++i)
  {
    if (rom_equal(roms[i], rom))
    {
      index = i;
      return AddResult::Known;
    }
  }
  if (count >= kSensorCap)
  {
    return AddResult::Full;
  }
  roms[count] = rom;
  index = count;
  ++count;
  return AddResult::Added;
}

// The channel part must be exactly the lower-case text of a valid ROM (the web page writes it so).
bool target_rom(const char *target, Rom &out)
{
  if (!plugins::target_in_plugin(target, kPluginId))
  {
    return false;
  }
  plugins::TargetParts parts;
  if (plugins::parse_target(target, parts) != plugins::TargetParseError::Ok ||
      std::strlen(parts.channel) != kRomTextLen || !rom_from_text(parts.channel, out) || !rom_valid(out))
  {
    return false;
  }
  char text[kRomTextLen + 1];
  rom_to_text(out, text);
  return std::strcmp(text, parts.channel) == 0;
}

// Syntax, then the port, then the plugin state.
plugins::BindingIssue binding_issue(const char *target, bool sensor_port, bool enabled)
{
  if (!plugins::target_in_plugin(target, kPluginId))
  {
    return plugins::BindingIssue::None;
  }
  Rom rom;
  if (!target_rom(target, rom))
  {
    return plugins::BindingIssue::BadTarget;
  }
  if (!sensor_port)
  {
    return plugins::BindingIssue::KindMismatch;
  }
  return enabled ? plugins::BindingIssue::None : plugins::BindingIssue::ChannelDisabled;
}

// Disconnect report of an entry may go: pending and bound, or pending on a removed bus (see header).
bool post_lost(bool lost_pending, bool bound, bool bus_removed)
{
  return lost_pending && (bound || bus_removed);
}

// A binding is new when the entry was unbound before the check or names another module or port.
bool binding_moved(bool was_bound, uint32_t old_sn, uint8_t old_position, uint32_t sn, uint8_t position)
{
  return !was_bound || old_sn != sn || old_position != position;
}

// Off, then bus errors, then warnings.
Level health_level(const HealthInput &in)
{
  if (in.bus == BusState::Off)
  {
    return Level::Off;
  }
  if (in.bus != BusState::Ok && !(in.bus == BusState::NoDevices && in.awaiting_sensors))
  {
    return Level::Err;
  }
  if (in.lost > 0 || in.binding_issues > 0 || in.crc_errors > 0 || in.too_many || in.duplicate_roms > 0)
  {
    return Level::Warn;
  }
  return Level::Ok;
}

// See bus_runtime.h.
bool awaiting_sensors(bool config_missing, uint16_t sensors)
{
  return config_missing && sensors == 0;
}

// Names of docs/api.md.
const char *level_name(Level level)
{
  switch (level)
  {
  case Level::Off: return "off";
  case Level::Ok: return "ok";
  case Level::Warn: return "warn";
  case Level::Err: return "err";
  }
  return "err";
}

// Names of docs/api.md.
const char *bus_state_name(BusState s)
{
  switch (s)
  {
  case BusState::Off: return "off";
  case BusState::NoPin: return "no_pin";
  case BusState::PinConflict: return "pin_conflict";
  case BusState::DriverError: return "driver_error";
  case BusState::NoDevices: return "no_devices";
  case BusState::BusError: return "bus_error";
  case BusState::Ok: return "ok";
  }
  return "bus_error";
}

} // namespace onewire_model
