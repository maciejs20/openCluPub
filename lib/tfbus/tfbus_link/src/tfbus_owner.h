#pragma once

// Owner rules of one imitated TF-Bus module (docs/tfbus-spec.md §5.2): how the owner task (src/tfbus/task.cpp) drives
// the Link and the type model behind it, kept here so the native tests check the same code that runs on the board.
// - TypeModel: what a type model with its own timers offers its owner beyond link::Module (the SmartPanel model;
//   the IO8 and MINI models of stages 2 and 3): its restart, its boot silence, its timers and the main-loop block.
// - Owner: feeds the received bytes (none while the model is not running: the module is silent during its boot),
//   restarts model and link on Outcome::reset_request (RESET 0x07 and the SmartPanel restart on the CLU's return,
//   A-113: the link restarts at the model's tick 0), polls the link only while the model's main loop runs (Z-820:
//   the SmartPanel `io_task` 0x8454 cleaning loop and the boot block stop `tfb_poll` 0x6622, so no SEEK reply and no
//   receive reset then) and gives the time to the next deadline.  Without a type model (a listen-only type) the link
//   alone: a reset restarts it at the reset time.
//
// Not thread-safe: one owner calls every method; the link, the model and the sinks are called from it.

#include <cstdint>

#include "tfbus_link.h"
#include "tfbus_module.h"

namespace tfbus::link
{

// The owner side of a type model.
class TypeModel : public Module
{
public:
  // Power-on state after a restart at now_ms (RESET 0x07, restart on the CLU's return).
  virtual void reset(uint32_t now_ms) noexcept = 0;
  // The module runs (its tick 0 passed); before it no byte reaches the link.
  virtual bool running(uint32_t now_ms) const noexcept = 0;
  // Time of the module's tick 0 (the link restarts there).
  virtual uint32_t tick_origin() const noexcept = 0;
  // Runs every model timer at now_ms; the model's own transmissions (DistributedLogic frames) go to `dl_sink`.
  virtual void poll(uint32_t now_ms, ReplySink &dl_sink) noexcept = 0;
  // Milliseconds from now_ms until poll() has work (0: now).
  virtual uint32_t ms_to_next_poll(uint32_t now_ms) const noexcept = 0;
  // True while the module's main loop does not run (the link's main-loop part is skipped then, Z-820).
  virtual bool main_loop_blocked() const noexcept = 0;
  // The owner's clock at a received byte, before the link handles it, so a request handler that starts a module
  // timer (the IO8 BLINK deadline) knows the time of its request.  A model without such a handler ignores it.
  virtual void set_time(uint32_t now_ms) noexcept { (void)now_ms; }
};

// The owner rules over one link and its optional type model.
class Owner
{
public:
  // `link` was constructed with `model` (or with a listen-only Module when `model` is nullptr) and, with a model,
  // at the model's tick_origin().
  Owner(Link &link, TypeModel *model) noexcept : link_(link), model_(model) {}

  // One received byte at now_ms: dropped while the model is not running (Outcome all false); else the model gets the
  // time (TypeModel::set_time) and the byte goes to the link,
  // and a reset request restarts the model at now_ms and the link at the model's tick 0 (without a model: at now_ms).
  // The returned Outcome keeps reset_request for the caller's counters and log.
  Outcome on_byte(uint8_t byte, uint32_t now_ms) noexcept { return on_byte(byte, now_ms, false); }
  // The same with `more_pending`: further received bytes already wait behind this one, so a frame it completes is
  // stale and dropped by the link (Link::on_byte, Z-837).
  Outcome on_byte(uint8_t byte, uint32_t now_ms, bool more_pending) noexcept;
  // The link's deadlines (SEEK reply, receive reset, IO8 address loss) unless the model's main loop is blocked;
  // true when the link was polled.
  bool poll_link(uint32_t now_ms) noexcept;
  // The model's timers (nothing without a model); its frames go to `dl_sink`.
  void poll_model(uint32_t now_ms, ReplySink &dl_sink) noexcept;
  // Milliseconds until the next poll_link() or poll_model() has work: the smaller of the link's and the model's
  // time, the link's left out while the model's main loop is blocked (its due SEEK reply waits, so it must not
  // wake the owner at once).
  uint32_t ms_to_next_poll(uint32_t now_ms) const noexcept;

private:
  Link &link_;
  TypeModel *model_;
};

}  // namespace tfbus::link
