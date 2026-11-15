// Use of the board limits by the grenton module (grenton::usage()): the grenton task stores the engine counters and
// the module list counts here; any task (httpd for /api/status) reads them.  Plain loads and stores of atomics in
// internal RAM (no read-modify-write, so the PSRAM CAS restriction does not apply either).

#include "grenton/grenton.h"
#include "grenton/internal/runtime.h"

#include <atomic>
#include <cstdint>

namespace grenton
{

namespace
{

// Written by the grenton task, read by any task.
std::atomic<std::uint16_t> s_modules{0};
std::atomic<std::uint16_t> s_sensors{0};
std::atomic<std::uint16_t> s_objects{0};
std::atomic<std::uint16_t> s_objects_peak{0};
std::atomic<std::uint16_t> s_jobs{0};
std::atomic<std::uint16_t> s_jobs_peak{0};
std::atomic<std::uint32_t> s_devices_json{0};

// Narrows a non-negative count to 16 bits, saturating (the counts are bounded far below by the board limits).
std::uint16_t to_u16(std::size_t n)
{
  return static_cast<std::uint16_t>(n < 0xFFFFu ? n : 0xFFFFu);
}

} // namespace

// Copy of the counters.
Usage usage()
{
  Usage u;
  u.modules = s_modules.load(std::memory_order_relaxed);
  u.sensors = s_sensors.load(std::memory_order_relaxed);
  u.object_slots = s_objects.load(std::memory_order_relaxed);
  u.object_slots_peak = s_objects_peak.load(std::memory_order_relaxed);
  u.coroutines = s_jobs.load(std::memory_order_relaxed);
  u.coroutines_peak = s_jobs_peak.load(std::memory_order_relaxed);
  u.devices_json = s_devices_json.load(std::memory_order_relaxed);
  return u;
}

namespace internal
{

// Stores the engine counters (object slots and coroutine jobs with their peaks).  Grenton task.
void note_script_usage(std::size_t objects, std::size_t objects_peak, std::size_t jobs, std::size_t jobs_peak)
{
  s_objects.store(to_u16(objects), std::memory_order_relaxed);
  s_objects_peak.store(to_u16(objects_peak), std::memory_order_relaxed);
  s_jobs.store(to_u16(jobs), std::memory_order_relaxed);
  s_jobs_peak.store(to_u16(jobs_peak), std::memory_order_relaxed);
}

// Stores the module list counts and the size of its published JSON.  Grenton task.
void note_device_usage(const devices::List &list, std::size_t json_bytes)
{
  std::size_t bus = 0;
  std::size_t sensors = 0;
  devices::count_kinds(list, bus, sensors);
  s_modules.store(to_u16(bus), std::memory_order_relaxed);
  s_sensors.store(to_u16(sensors), std::memory_order_relaxed);
  s_devices_json.store(static_cast<std::uint32_t>(json_bytes), std::memory_order_relaxed);
}

} // namespace internal

} // namespace grenton
