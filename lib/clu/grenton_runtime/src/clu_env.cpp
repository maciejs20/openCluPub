// Pure functions of the CLU Lua environment (see clu_env.h): event vector check, module file names on the
// openClu volumes, the SYSTEM.Wait plan, hook pacing, the module pools and the load diagnostic text.  No state.

#include "clu_env.h"
#include "remote_call.h"

#include <cstdio>
#include <cstring>

namespace grenton::runtime::clu_env
{

// Low byte of `raw` (two's complement), the CLU's uint8 / char conversion.
std::uint8_t index_byte(std::int64_t raw)
{
  return static_cast<std::uint8_t>(static_cast<std::uint64_t>(raw) & 0xffu);
}

// Low byte of the add_event vector; false when it is outside the 16 vectors of an object.
bool event_vector(std::int64_t raw, std::uint8_t &vector)
{
  vector = index_byte(raw);
  return vector < kEventVectors;
}

namespace
{

// Reads the "a:\\" or "m:\\" prefix of `path` into `volume`; false for any other start.  The letter is matched
// in either case: package.path may be edited by a script.
bool volume_prefix(const char *path, Volume &volume)
{
  const char letter = path[0];
  if (letter == '\0' || path[1] != ':' || path[2] != '\\')
  {
    return false;
  }
  if (letter == 'a' || letter == 'A')
  {
    volume = Volume::A;
    return true;
  }
  if (letter == 'm' || letter == 'M')
  {
    volume = Volume::M;
    return true;
  }
  return false;
}

} // namespace

// Splits "a:\\name" / "m:\\name" into the volume and the upper-case store name.  False for anything the
// openClu store cannot hold (other prefix, empty name, sub-directory, too long).
bool module_file(const char *path, Volume &volume, char *name, std::size_t cap)
{
  if (path == nullptr || name == nullptr || cap == 0)
  {
    return false;
  }
  name[0] = '\0';
  if (!volume_prefix(path, volume))
  {
    return false;
  }
  const char *rest = path + 3;
  const std::size_t n = std::strlen(rest);
  // The store is flat (one directory per volume): "a:\\x/init.lua" never names a stored file.
  if (n == 0 || n >= cap || std::strchr(rest, '/') != nullptr || std::strchr(rest, '\\') != nullptr)
  {
    return false;
  }
  for (std::size_t i = 0; i < n; ++i)
  {
    const char c = rest[i];
    name[i] = (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
  }
  name[n] = '\0';
  return true;
}

// Strictly above the CLU threshold.
bool gc_due(int heap_kb)
{
  return heap_kb > kGcTriggerKb;
}

// Time SYSTEM.Wait blocks outside a coroutine: the timeout, cut to `cap_ms`; nothing for a negative one.
WaitPlan plan_wait(std::int32_t timeout_ms, std::uint32_t cap_ms)
{
  WaitPlan plan;
  if (timeout_ms <= 0)
  {
    return plan;
  }
  const auto want = static_cast<std::uint32_t>(timeout_ms);
  plan.shortened = want > cap_ms;
  plan.sleep_ms = plan.shortened ? cap_ms : want;
  return plan;
}

// True when `period_ms` or more passed since `last_ms` (unsigned difference, so the 49-day wrap is safe).
bool pace_due(std::uint32_t now_ms, std::uint32_t last_ms, std::uint32_t period_ms)
{
  return period_ms != 0 && now_ms - last_ms >= period_ms;
}

// Session life of a remote call: the rule of the shared core (remote_call::session_ms).
std::uint32_t remote_session_ms(const char *body)
{
  return remote_call::session_ms(body);
}

// Pool chosen by lBaseClass_createModule from the 64-bit hardware type (dump:270213: 0xFF, then 0x28).
ModulePool module_pool(std::uint64_t hw_type)
{
  if (hw_type == 0xffu)
  {
    return ModulePool::OneWire;
  }
  if (hw_type == 0x28u)
  {
    return ModulePool::DaliGear;
  }
  return ModulePool::TfBus;
}

// Slot count of `pool` on the CLU (constants in clu_env.h).
int pool_capacity(ModulePool pool)
{
  switch (pool)
  {
  case ModulePool::OneWire:
    return 160;
  case ModulePool::DaliGear:
    return 128;
  case ModulePool::TfBus:
    return 66;
  }
  return 66;
}

// Dashboard text of a load: stub count and module objects off the module list (see clu_env.h).
void format_load_diag(char *out, std::size_t cap, int stubs, int missing_modules)
{
  if (out == nullptr || cap == 0)
  {
    return;
  }
  if (stubs > 0 && missing_modules > 0)
  {
    std::snprintf(out, cap, "zaślepki %d, spoza listy %d", stubs, missing_modules);
  }
  else if (stubs > 0)
  {
    std::snprintf(out, cap, "zaślepki %d", stubs);
  }
  else if (missing_modules > 0)
  {
    std::snprintf(out, cap, "moduły spoza listy %d", missing_modules);
  }
  else
  {
    out[0] = '\0';
  }
}

// Wrapping sum of the clock and the span; 0 (= no deadline) moves by 1 ms.
std::uint32_t deadline_after(std::uint32_t now_ms, std::uint32_t span_ms)
{
  const std::uint32_t sum = now_ms + span_ms;
  return sum == 0 ? 1u : sum;
}

} // namespace grenton::runtime::clu_env
