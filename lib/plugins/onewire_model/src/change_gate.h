#pragma once

// Change gate of the 1-Wire thermometer correction (Z-767): a waiting change stays visible as pending until the
// worker has applied it.  Every settings change or file save draws a new ticket (note); the worker takes the newest
// ticket (begin), applies the change and only then marks that ticket done (finish).  A note during the work gives a
// newer ticket, so pending stays true after finish(old) and the next step works again; work that could not finish
// (busy lock) is simply not finished and the next begin returns the same or a newer ticket.
//
// Thread contract: note() and pending() from any task; begin() and finish() from one worker task only (cluio).
// Both counters are std::atomic and must live in internal RAM (static object, never in PSRAM: CAS on Xtensa).

#include <atomic>
#include <cstdint>

namespace onewire_model
{

class ChangeGate
{
public:
  // Records a new change to apply (any task).
  void note()
  {
    asked_.fetch_add(1, std::memory_order_acq_rel);
  }

  // Worker only: true with the newest ticket in `ticket` when a change waits, false when everything is applied.
  bool begin(uint32_t &ticket)
  {
    ticket = asked_.load(std::memory_order_acquire);
    return ticket != done_.load(std::memory_order_acquire);
  }

  // Worker only: the change up to `ticket` is applied.
  void finish(uint32_t ticket)
  {
    done_.store(ticket, std::memory_order_release);
  }

  // True while a noted change is not applied yet (any task).
  bool pending() const
  {
    return asked_.load(std::memory_order_acquire) != done_.load(std::memory_order_acquire);
  }

private:
  // 1 at start: the first step reads the switch, as if a change were noted.
  std::atomic<uint32_t> asked_{1};
  std::atomic<uint32_t> done_{0};
};

} // namespace onewire_model
