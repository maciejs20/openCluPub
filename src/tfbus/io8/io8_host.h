#pragma once

// Host of the IO_MODULE_DIN_8 module model (lib/tfbus/tfbus_io8) in the tfbus task (docs/tfbus-spec.md §5.1, Z-992):
// the one model object in PSRAM, the inputs DIN1..DIN8 on the board pins of BoardDef::tfbus_io8 sampled on the pin
// sample grid (cfg::kPinSampleMs), the outputs DOUT1..DOUT8 written to the board's output device over the board I2C
// bus (the same port writes as bsp::outputs_off), the DistributedLogic groups handed to the NVS store.  Thin header:
// declarations only, so src/tfbus/task.cpp compiles on every tfbus image; the code (io8_host.cpp) is built only where
// scripts/build/features.py "tfbus_io8" is on, and every call sits under `if constexpr (internal::kModels.io_din8)`.
//
// Threads: every function only from the tfbus task (create() from its start in setup(), before the task runs).

#include <cstddef>
#include <cstdint>

// The owner side of a type model (lib/tfbus/tfbus_link tfbus_owner.h), declared only.
namespace tfbus::link
{
class TypeModel;
}
// The IO8 part of the status snapshot (lib/tfbus/tfbus_status tfbus_io8_status.h), declared only.
namespace tfbus::status
{
struct Io8Status;
}

namespace tfbus::io8_host
{

// Size of the stored groups block (tfbus::io8::kGroupsBytes; checked in io8_host.cpp).
inline constexpr std::size_t kGroupsBytes = 32;
// NVS key of the groups block (copy_store, namespace "tfbus").
inline constexpr char kGroupsKey[] = "io8_groups";

// Creates the model once in PSRAM in its power-on state at now_ms with the stored groups (`stored`: kGroupsBytes
// bytes, nullptr when none) and sets the input pins up (input with pull-up).  nullptr without memory (logged).
link::TypeModel *create(const uint8_t *stored, uint32_t now_ms);

// Samples the inputs into the model when the pin sample is due (nothing before create()).
void sample(uint32_t now_ms);

// Milliseconds until the next pin sample (UINT32_MAX before create()).
uint32_t ms_to_next(uint32_t now_ms);

// Writes the commanded outputs to the board when due (start, change, retry after a failure); a failure is logged
// once until a write succeeds again.
void drive_outputs(uint32_t now_ms);

// True and the groups block in `out` (kGroupsBytes bytes) when the model saves its groups now.
bool take_groups(uint8_t *out);

// The model state for the status snapshot (present true); `out` unchanged before create().
void fill_status(status::Io8Status &out);

}  // namespace tfbus::io8_host
