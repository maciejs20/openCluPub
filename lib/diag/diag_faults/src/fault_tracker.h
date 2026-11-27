#pragma once

// Tracker of the active fault instances (D8, operator 2026-11-25): one pass of the evaluator (begin(), add() per
// instance, end()) updates a table owned by the caller. An instance is code + source; it keeps the uptime it was
// first seen while it stays active, and gets a new first-seen time after it cleared. At most `per_code` instances of
// one code and the table size in total are tracked, in catalogue order then input order; every further instance is
// only counted per code (the rest of this pass). Pure: the owner task only; readers get copies of the table.

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

#include "fault_catalog.h"
#include "fault_eval.h"

namespace faults
{

// One tracked instance.
struct Entry
{
  uint8_t code = kNoIndex;         // full-catalogue index
  char source[kSourceBytes] = {}; // source text, cut to 23 characters
  uint32_t first_seen_ms = 0;      // uptime of the first pass that saw it in this occurrence
  bool seen = false;               // seen by the running pass
};

// Instances of the active faults, fed by evaluate().
class Tracker final : public Sink
{
public:
  // A tracker on `table` (its size is the total limit, D8 fault_entries) listing at most `per_code` instances of one
  // code (fault_instances).
  Tracker(std::span<Entry> table, uint8_t per_code);

  // Starts a pass at uptime `now_ms`: marks every instance unseen and clears the rest counts.
  void begin(uint32_t now_ms);
  // One active instance of the pass (Sink): a known one is marked seen, a new one is tracked when the limits allow,
  // otherwise counted in rest(); a repeat within the pass changes nothing.
  void add(uint8_t code, const char *source) override;
  // Instances of `code` the evaluator's lists could not hold (Sink): added to rest(), saturating at 65535.
  void more(uint8_t code, uint16_t n) override;
  // Ends the pass: drops every instance not seen (cleared).
  void end();

  // The tracked instances, in catalogue order then the order they were first added.
  std::span<const Entry> entries() const;
  // Instances of `code` the limits left out in the last pass.
  uint16_t rest(uint8_t code) const;

private:
  // Index of the instance (code, source), or count_ when absent.
  uint8_t find(uint8_t code, const char *source) const;
  // Number of tracked instances of `code`.
  uint8_t count_of(uint8_t code) const;
  // Inserts a new instance after the last one with a code not above `code`.
  void insert(uint8_t code, const char *source);

  std::span<Entry> table_;
  uint8_t per_code_;
  uint8_t count_ = 0;
  uint32_t now_ms_ = 0;
  std::array<uint16_t, kFullCount> rest_{};
};

// Number of fault instances in `entries` plus the rest counts (`rest`: kFullCount values, or empty) of every code whose
// area (the code text before the first '.') is one of `areas`; saturates at 65535. The count of a screen that shows
// those areas of the fault list (the Grenton tab: areas clu and gate).
uint16_t count_areas(std::span<const Entry> entries, std::span<const uint16_t> rest,
                     std::span<const std::string_view> areas);

} // namespace faults
