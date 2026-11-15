// Compile-time checks that the limits of the board spec (board::kLimits) do not exceed the capacities still fixed in
// lib/ and in the grenton module (TF-Bus modules, sensors; the object slots against the Vm slot table are checked by
// the Lua engine, src/grenton/script/start.cpp).  A board limit below a capacity is allowed;
// the firmware still uses the capacities for these values (Z-514).  The devices.json size reads the board limit
// itself (grenton::kDevicesJsonCap). Part of src/app because it ties several modules to the board; it holds no code,
// only static_assert.

#include <cstddef>

#include "bsp/board.h"
#include "grenton/grenton.h"
#include "grenton_descriptors.h"
#include "grenton_devices.h"

static_assert(board::kLimits.tfbus_modules <= grenton::devices::kMaxBusModules,
              "board tfbus_modules above kMaxBusModules");
static_assert(board::kLimits.tfbus_modules <= grenton::proto::kMaxTfBusModules,
              "board tfbus_modules above kMaxTfBusModules");
static_assert(board::kLimits.sensors <= grenton::devices::kMaxSensors,
              "board sensors above kMaxSensors");
