// Module filter of one ESP32 input channel (see din_channel_filter.h).

#include "din_channel_filter.h"

#include <cstring>

namespace plugins
{

// Type names of the module list.
bool din_filter_kind(const char *module_type, din_module_filter::FilterKind &out)
{
  if (module_type == nullptr)
  {
    return false;
  }
  if (std::strcmp(module_type, "IO_MODULE_DIN_8") == 0)
  {
    out = din_module_filter::FilterKind::Io8;
    return true;
  }
  if (std::strcmp(module_type, "DIGITAL_INPUT_MINI_FM") == 0)
  {
    out = din_module_filter::FilterKind::DigitalInFm;
    return true;
  }
  return false;
}

// Power-up state of the bound module type; the level is offered again.
void din_filter_bind(DinChannelFilter &f, din_module_filter::FilterKind kind, uint8_t sample_ms)
{
  f.filter.reset_power_up(kind, sample_ms);
  f.last_seq = 0;
  f.posted_valid = false;
}

// The module resets with the CLU restart (same kind and pin sample grid).
void din_filter_lua_unloaded(DinChannelFilter &f)
{
  f.filter.reset_power_up(f.filter.kind(), f.filter.sample_ms());
  f.last_seq = 0;
}

// The next sample posts the output even when it equals the last post.
void din_filter_lua_loaded(DinChannelFilter &f)
{
  f.posted_valid = false;
}

// Every send applied once: the counter changes with every send, 0 is the cleared state after a load.
bool din_filter_inertia(DinChannelFilter &f, uint8_t byte, uint8_t seq)
{
  if (seq == f.last_seq)
  {
    return false;
  }
  f.last_seq = seq;
  if (seq == 0)
  {
    return false;
  }
  f.filter.set_inertia(byte);
  return true;
}

// Filter step, then the post decision.
bool din_filter_sample(DinChannelFilter &f, bool level, bool &post_level)
{
  f.filter.sample(level);
  const bool out = f.filter.output();
  if (f.posted_valid && out == f.posted)
  {
    return false;
  }
  f.posted = out;
  f.posted_valid = true;
  post_level = out;
  return true;
}

} // namespace plugins
