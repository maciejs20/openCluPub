// The CLU object (class 0) of the static engine (static_engine.h): reads through the shared core (model and status
// features, clu_status.h), the panel's settings and log through the platform, the setters and methods of
// lLocalCluClass with their argument checks, and its 100 ms timer (clu_timer.h).  The same rules as the Lua CLU object
// (clu_objects clu.cpp), which uses the same core.

#include "static_engine.h"

#include "engine_cells.h"

#include <cstdio>
#include <cstring>

#include "lua_args.h"
#include "time_zones.h"

namespace grenton::static_engine
{
namespace
{

namespace clu = grenton::runtime::clu_object;

// Highest telnet log level the CLU setters take (lLocalCluClass_TelnetLogLevel / Dev, 0..4).
constexpr std::int64_t kTelnetLevelMax = 4;

} // namespace

// Status and model features of the core, then Log (the text of a:\LOG.TXT, nil without it), then the cell.
bool Engine::get_clu(int slot, std::uint8_t feature, ss::Value &out)
{
  clu::StatusInput in;
  pf_.status_input(pf_.ctx, in);
  in.clock_synced = timer_.clock_synced;
  in.module_missing = module_missing_;
  clu::StatusValue v;
  clu::read_status(clu_, feature, in, v);
  switch (v.kind)
  {
  case clu::StatusKind::Nil:
    out = nil_value();
    return true;
  case clu::StatusKind::Int:
    out = int_value(v.integer);
    return true;
  case clu::StatusKind::Number:
    out = float_value(v.number);
    return true;
  case clu::StatusKind::Bool:
    out = bool_value(v.flag);
    return true;
  case clu::StatusKind::Text:
    std::snprintf(result_text_, sizeof result_text_, "%s", v.text);
    out = text_value(result_text_);
    return true;
  case clu::StatusKind::Absent:
    break;
  }
  if (feature == clu::kLogIndex)
  {
    // The answer of a req: holds less than ss::kReqAnswerCap bytes (F-32): a longer log reads as that many bytes,
    // which the answer gives as an empty value like the whole text would (Z-723 for a client report).
    if (log_buf_ == nullptr)
    {
      log_buf_ = static_cast<char *>(pf_.allocate(pf_.ctx, ss::kReqAnswerCap, "static log read"));
    }
    std::size_t len = 0;
    out = nil_value();
    if (log_buf_ != nullptr && pf_.log_read(pf_.ctx, log_buf_, ss::kReqAnswerCap, len))
    {
      out = text_value(std::string_view(log_buf_, len < ss::kReqAnswerCap ? len : ss::kReqAnswerCap));
    }
    return true;
  }
  std::size_t at = 0;
  out = cell(slot, feature, at) ? cell_value(at) : nil_value();
  return true;
}

// The setters of the panel features: telnet levels 0..4 (checkinteger), NTPServer (checkstring; 100 characters or
// more change nothing and give no value, which a req: answers as nil), TimeZone (checkinteger, a zone outside
// timezone_lut changes nothing).  `handled` false for any other feature; the result is false for a Lua error.
bool Engine::set_clu_panel(std::uint8_t feature, const ss::Value &value, bool &handled)
{
  std::int64_t integer = 0;
  char buf[kNumberTextMax];
  std::string_view text;
  handled = true;
  if (feature == clu::kTelnetLogLevelIndex || feature == clu::kTelnetLogLevelDevIndex)
  {
    if (!check_integer(value, integer))
    {
      return false;
    }
    if (integer >= 0 && integer <= kTelnetLevelMax)
    {
      pf_.set_telnet_level(pf_.ctx, feature == clu::kTelnetLogLevelDevIndex, static_cast<std::int8_t>(integer));
    }
    return true;
  }
  if (feature == clu::kNtpServerIndex)
  {
    if (!check_string(value, buf, text))
    {
      return false;
    }
    if (text.size() <= clu::kNtpServerMax)
    {
      char ntp[clu::kNtpServerMax + 1];
      std::memcpy(ntp, text.data(), text.size());
      ntp[text.size()] = '\0';
      pf_.store_time(pf_.ctx, ntp, -1);
    }
    return true;
  }
  if (feature == clu::kTimeZoneIndex)
  {
    if (!check_integer(value, integer))
    {
      return false;
    }
    if (time_zones::valid(integer))
    {
      pf_.store_time(pf_.ctx, nullptr, integer);
    }
    return true;
  }
  handled = false;
  return true;
}

// The argument of a model setter converted as model_arg() says (the luaL_check* of the CLU setter); a text is copied
// NUL-terminated into the result buffer (the key keeps at most 32 characters, store_measurement_key).
bool Engine::model_arg_of(std::uint8_t feature, const ss::Value &value, grenton::runtime::clu_object::Arg &arg)
{
  char buf[kNumberTextMax];
  std::string_view text;
  switch (clu::model_arg(feature))
  {
  case clu::ArgKind::Number:
    return check_number(value, arg.number);
  case clu::ArgKind::Integer:
    return check_integer(value, arg.integer);
  case clu::ArgKind::Text:
    if (!check_string(value, buf, text))
    {
      return false;
    }
    std::snprintf(result_text_, sizeof result_text_, "%.*s", static_cast<int>(text.size()), text.data());
    arg.text = result_text_;
    return true;
  default:
    return true;
  }
}

// lLocalCluClass setters: the panel features, the model features (reply nil or the number 1, the ZWaveRouting and
// QoS cells), any other writable cell.
bool Engine::set_clu(int slot, std::uint8_t feature, const ss::Value &value, ss::Value &out)
{
  out = nil_value();
  bool handled = false;
  const bool ok = set_clu_panel(feature, value, handled);
  if (handled)
  {
    return ok;
  }
  if (clu::model_arg(feature) == clu::ArgKind::Unhandled)
  {
    std::size_t at = 0;
    if (cell(slot, feature, at) && (flags_[at] & cells::kWritable) != 0)
    {
      write_cell(at, value);
    }
    return true;
  }
  clu::Arg arg{};
  if (!model_arg_of(feature, value, arg))
  {
    return false;
  }
  const clu::Write w = clu::write_model(clu_, feature, arg);
  if (w.cell)
  {
    write_int(slot, feature, w.cell_value);
  }
  if (w.reply == clu::Reply::NumberOne)
  {
    out = float_value(1.0);
  }
  return true;
}

// lLocalCluClass methods: AddToLog (checklstring; a:\LOG.TXT when a:\LOGS.ON opened at the creation of the CLU
// object, else the console line "Log PRINT ONLY: [<text>]"), SetDateTime (checknumber; the emulated CLU clock shows
// the system time from then on), ClearLog and the Z-Wave methods change nothing (D-22).  Every method replies nil.
bool Engine::execute_clu(std::uint8_t method, const ss::Value *args, std::uint8_t argc)
{
  static const ss::Value kNil{};
  const ss::Value &a0 = argc > 0 ? args[0] : kNil;
  const clu::Method effect = clu::method(method);
  if (effect == clu::Method::AddToLog)
  {
    char buf[kNumberTextMax];
    std::string_view text;
    if (!check_string(a0, buf, text))
    {
      return false;
    }
    if (log_enabled_)
    {
      pf_.log_append(pf_.ctx, text.data(), text.size());
    }
    else
    {
      char line[sizeof result_text_ + 24];
      std::snprintf(line, sizeof line, "Log PRINT ONLY: [%.*s]", static_cast<int>(text.size()), text.data());
      pf_.console(pf_.ctx, line);
    }
  }
  else if (effect == clu::Method::SetDateTime)
  {
    double wall = 0;
    if (!check_number(a0, wall))
    {
      return false;
    }
    if (pf_.set_wall_time(pf_.ctx, wall))
    {
      timer_.clock_synced = true;
    }
  }
  return true;
}

// One CLU timer step: OnTimeChange, the poll tick (the client poll handled by poll_clients, the Storage poll of the
// registered variables now, run_poll_ticks of the Lua engine), then the bus events of the measurement.  Nothing
// without a CLU object.
void Engine::clu_tick(std::uint32_t)
{
  if (clu_slot_ < 0)
  {
    return;
  }
  clu::TickClock clock;
  clock.has_clock = pf_.clock(pf_.ctx, clock.epoch, clock.uptime_s);
  const clu::TickResult r = clu::timer_tick(timer_, clu_, clock);
  if (r.time_change)
  {
    queue(clu_slot_, clu::kOnTimeChangeEvent, false);
  }
  if (r.poll)
  {
    polls_due_ += 1;
    storage_poll();
  }
  int events[3];
  const int n = clu::bus_event_list(r.bus, events);
  for (int i = 0; i < n; ++i)
  {
    queue(clu_slot_, events[i], false);
  }
}

} // namespace grenton::static_engine
