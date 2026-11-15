#pragma once

// Port-output updates waiting for the port-outputs lock (Z-933, G-02).  Part of lib/modules/grenton_devices; pure
// logic over the output state (devices::Outputs), no I/O, no RTOS.
//
// The grenton task writes every DOUT/AOUT value, DIN state and Inertion byte the CLU objects set into the published
// output state under a mutex with a timeout.  A timed-out write must not be lost (the cluplug task would keep driving
// the old value), so the update waits here and the next pass applies it.  Updates of the same port replace each
// other (only the last value matters); a full queue counts the update as lost.
//
// Threads: not thread-safe; one owner (the grenton task).  apply_pending() runs with the port-outputs lock held.

#include <array>
#include <cstddef>
#include <cstdint>

#include "grenton_devices.h"

namespace grenton::devices
{

// What a pending update changes.
enum class PendingKind : uint8_t
{
  DoutValue,    // value[] of a DOUT port (`number` = DOUT object number, `value` = the Lua value)
  AoutLevel,    // level[] of an AnalogOUT port (`number` = AnalogOUT number, `value` = volts)
  DinState,     // value[] of a DIN port (`value` 0 / 1)
  DinInertia,   // Inertion byte of a DIN port (`value` = the byte)
  ClearInertia, // every Inertion byte forgotten (sn, number, value unused)
};

// One update of the output state.
struct PendingUpdate
{
  PendingKind kind = PendingKind::DoutValue;
  uint32_t sn = 0;
  uint8_t number = 0;
  double value = 0.0;
};

// Which sequence counter the applied updates move: the outputs one (cluplug copies outputs) and/or the inputs one
// (DIN state readers).
struct AppliedSeq
{
  bool outputs = false;
  bool inputs = false;
};

// Stores the Lua value `value` of DOUT `number` of module `sn` (value[] of its port).  false = no such module or
// DOUT port; `outputs` is untouched.
bool set_output_value(Outputs &outputs, uint32_t sn, uint8_t number, int32_t value);

// Applies one update to `outputs`.  Returns which sequence moves: none when the module or port is not on the list
// (the update is dropped, as before Z-933).  Caller holds the port-outputs lock.
AppliedSeq apply_pending(Outputs &outputs, const PendingUpdate &update);

// Bounded queue of updates with coalescing per port.  `N` = capacity (cfg::kGrentonPendingUpdatesMax).
template <std::size_t N> class PendingUpdates
{
public:
  // Queues `update`.  An update of the same kind, module and number replaces the queued one (moved to the end, so
  // the order of different ports is kept); ClearInertia also removes every queued DinInertia before it.  Returns
  // false when the queue is full: the update is lost and counted (lost()).
  bool add(const PendingUpdate &update)
  {
    remove_superseded(update);
    if (count_ >= N)
    {
      if (lost_ < UINT32_MAX)
      {
        ++lost_;
      }
      return false;
    }
    items_[count_++] = update;
    return true;
  }

  // Number of queued updates.
  std::size_t size() const
  {
    return count_;
  }

  // Queued update `i` (0 = oldest), i < size().
  const PendingUpdate &at(std::size_t i) const
  {
    return items_[i];
  }

  // Empties the queue after the updates were applied; lost() stays.
  void clear()
  {
    count_ = 0;
  }

  // Updates refused by a full queue since start (saturating).
  uint32_t lost() const
  {
    return lost_;
  }

private:
  // True when queued `old` is made obsolete by the new `update`.
  static bool superseded(const PendingUpdate &old, const PendingUpdate &update)
  {
    if (update.kind == PendingKind::ClearInertia)
    {
      return old.kind == PendingKind::ClearInertia || old.kind == PendingKind::DinInertia;
    }
    return old.kind == update.kind && old.sn == update.sn && old.number == update.number;
  }

  // Removes the queued updates `update` makes obsolete, keeping the order of the rest.
  void remove_superseded(const PendingUpdate &update)
  {
    std::size_t kept = 0;
    for (std::size_t i = 0; i < count_; ++i)
    {
      if (!superseded(items_[i], update))
      {
        items_[kept++] = items_[i];
      }
    }
    count_ = kept;
  }

  std::array<PendingUpdate, N> items_{};
  std::size_t count_ = 0;
  uint32_t lost_ = 0;
};

} // namespace grenton::devices
