// Owner rules of one imitated TF-Bus module (tfbus_owner.h).
#include "tfbus_owner.h"

namespace tfbus::link
{

// Silent before tick 0; a reset request restarts the model first, so the link can restart at its new tick 0.
// A stale frame (more bytes waiting) never sets reset_request, so it restarts nothing.
Outcome Owner::on_byte(uint8_t byte, uint32_t now_ms, bool more_pending) noexcept
{
  if (model_ != nullptr && !model_->running(now_ms))
  {
    return Outcome{};
  }
  if (model_ != nullptr)
  {
    model_->set_time(now_ms);
  }
  const Outcome o = link_.on_byte(byte, now_ms, more_pending);
  if (o.reset_request)
  {
    if (model_ != nullptr)
    {
      model_->reset(now_ms);
      link_.reset(model_->tick_origin());
    }
    else
    {
      link_.reset(now_ms);
    }
  }
  return o;
}

// Z-820: no `tfb_poll` while the module's main loop is stopped.
bool Owner::poll_link(uint32_t now_ms) noexcept
{
  if (model_ != nullptr && model_->main_loop_blocked())
  {
    return false;
  }
  (void)link_.poll(now_ms);
  return true;
}

// The model's threads.
void Owner::poll_model(uint32_t now_ms, ReplySink &dl_sink) noexcept
{
  if (model_ != nullptr)
  {
    model_->poll(now_ms, dl_sink);
  }
}

// The link's deadline counts only while the link is polled.
uint32_t Owner::ms_to_next_poll(uint32_t now_ms) const noexcept
{
  if (model_ == nullptr)
  {
    return link_.ms_to_next_poll(now_ms);
  }
  const uint32_t m = model_->ms_to_next_poll(now_ms);
  if (model_->main_loop_blocked())
  {
    return m;
  }
  const uint32_t l = link_.ms_to_next_poll(now_ms);
  return l < m ? l : m;
}

}  // namespace tfbus::link
