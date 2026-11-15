#pragma once

// Project key pair and the device seed of the fallback Secret Key in NVS (own namespace, not in the settings JSON).
// Call from the `grenton` task only.  Key and seed bytes never reach the log.

#include <cstdint>

#include "grenton_keys.h"

namespace grenton::keys_nvs
{

// Loads the stored project key pair; false when none is stored or it cannot be read.
bool load(proto::KeyPair &out);
// Stores the project key pair; false on an NVS error (logged).
bool save(const proto::KeyPair &pair);
// Removes the stored project key pair (the device seed stays); true when it is gone.
bool clear();

// Length of the random device seed (bytes).
inline constexpr std::size_t kSeedLength = 16;
// Where the device seed lives.
enum class SeedState : std::uint8_t
{
  Stored = 0, // read from or written to NVS: the same on every boot
  Volatile    // NVS write failed: new random seed in RAM for this boot only
};
// Reads the device seed, creating and storing it on first use.
SeedState device_seed(std::uint8_t (&out)[kSeedLength]);

} // namespace grenton::keys_nvs
