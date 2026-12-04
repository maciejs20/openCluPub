// Decisions of the full hardware test (Z-1016): see hwtest_model.h.  Pure logic, any task.

#include "hwtest_model.h"

#include <cstdio>

namespace hwtest_model
{

namespace
{

// Appends `s` to `p`.
void push(Plan &p, Step s)
{
  p.steps[p.count++] = s;
}

// Moves `job` to its next step at `now_ms`; Done after the last one.
void advance(Job &job, std::uint32_t now_ms)
{
  ++job.index;
  job.done = 0;
  job.total = 0;
  if (job.index >= job.steps.count)
  {
    job.state = State::Done;
    job.duration_ms = now_ms - job.started_ms;
  }
}

} // namespace

// See hwtest_model.h.
Plan plan(const Features &f)
{
  Plan p{};
  push(p, Step::CluPause);
  push(p, Step::InternalRam);
  if (f.psram)
  {
    push(p, Step::Psram);
  }
  push(p, Step::Flash);
  push(p, Step::AppImage);
  push(p, Step::Partitions);
  if (f.i2c)
  {
    push(p, Step::I2c);
  }
  if (f.rtc)
  {
    push(p, Step::Rtc);
  }
  if (f.ethernet)
  {
    push(p, Step::EthPhy);
  }
  if (f.onewire)
  {
    push(p, Step::OneWire);
  }
  return p;
}

// See hwtest_model.h.
const char *step_name(Step s)
{
  switch (s)
  {
  case Step::CluPause:
    return "clu_pause";
  case Step::InternalRam:
    return "ram";
  case Step::Psram:
    return "psram";
  case Step::Flash:
    return "flash";
  case Step::AppImage:
    return "app_image";
  case Step::Partitions:
    return "partitions";
  case Step::I2c:
    return "i2c";
  case Step::Rtc:
    return "rtc";
  case Step::EthPhy:
    return "ethernet_phy";
  case Step::OneWire:
    return "onewire";
  }
  return "?";
}

// See hwtest_model.h.
const char *verdict_name(Verdict v)
{
  switch (v)
  {
  case Verdict::Pass:
    return "pass";
  case Verdict::Warn:
    return "warn";
  case Verdict::Fail:
    return "fail";
  }
  return "?";
}

// See hwtest_model.h.
const char *state_name(State s)
{
  switch (s)
  {
  case State::Idle:
    return "idle";
  case State::Running:
    return "running";
  case State::Done:
    return "done";
  }
  return "?";
}

// See hwtest_model.h.
void fill(std::uint32_t *p, std::size_t words, Pattern pat, std::uint32_t base)
{
  for (std::size_t i = 0; i < words; ++i)
  {
    p[i] = pattern_word(pat, base, i);
  }
}

// See hwtest_model.h.
std::size_t count_errors(const std::uint32_t *p, std::size_t words, Pattern pat, std::uint32_t base)
{
  std::size_t errors = 0;
  for (std::size_t i = 0; i < words; ++i)
  {
    if (p[i] != pattern_word(pat, base, i))
    {
      ++errors;
    }
  }
  return errors;
}

// See hwtest_model.h.
std::size_t next_chunk(std::size_t free_bytes, std::size_t largest, std::size_t reserve, std::size_t max_chunk,
                       std::size_t min_chunk)
{
  if (free_bytes <= reserve)
  {
    return 0;
  }
  std::size_t n = free_bytes - reserve;
  n = n < largest ? n : largest;
  n = n < max_chunk ? n : max_chunk;
  n &= ~static_cast<std::size_t>(3);
  return n < min_chunk ? 0 : n;
}

// See hwtest_model.h.
std::uint8_t progress(std::uint8_t index, std::uint8_t count, std::uint32_t done, std::uint32_t total)
{
  if (count == 0 || index >= count)
  {
    return 100;
  }
  std::uint64_t part = 0;
  if (total != 0)
  {
    part = (static_cast<std::uint64_t>(done < total ? done : total) * 100u) / total;
  }
  const std::uint64_t pct = (static_cast<std::uint64_t>(index) * 100u + part) / count;
  return static_cast<std::uint8_t>(pct > 99 ? 99 : pct);
}

// See hwtest_model.h.
Verdict count_verdict(std::size_t tested, std::size_t errors)
{
  return (tested == 0 || errors != 0) ? Verdict::Fail : Verdict::Pass;
}

// See hwtest_model.h.
Verdict psram_verdict(std::size_t chip, std::size_t expected, std::size_t tested, std::size_t errors)
{
  return chip < expected ? Verdict::Fail : count_verdict(tested, errors);
}

// See hwtest_model.h.
Verdict i2c_verdict(bool complete, unsigned found)
{
  if (!complete)
  {
    return Verdict::Fail;
  }
  return found == 0 ? Verdict::Warn : Verdict::Pass;
}

// See hwtest_model.h.
Verdict rtc_verdict(bool chip_ok, bool time_valid)
{
  if (!chip_ok)
  {
    return Verdict::Fail;
  }
  return time_valid ? Verdict::Pass : Verdict::Warn;
}

// See hwtest_model.h.
Verdict onewire_verdict(std::uint8_t enabled, std::uint8_t ok)
{
  return ok >= enabled ? Verdict::Pass : Verdict::Warn;
}

// See hwtest_model.h.
bool start(Job &job, const Features &f, std::uint32_t now_ms)
{
  if (job.state == State::Running)
  {
    return false;
  }
  job = Job{};
  job.state = State::Running;
  job.steps = plan(f);
  job.started_ms = now_ms;
  return true;
}

// See hwtest_model.h.
void finish_step(Job &job, Verdict v, const char *detail, std::uint32_t now_ms)
{
  if (job.state != State::Running)
  {
    return;
  }
  Result &r = job.results[job.result_count++];
  r.step = current(job);
  r.verdict = v;
  std::snprintf(r.detail, sizeof r.detail, "%s", detail != nullptr ? detail : "");
  if (v > job.overall)
  {
    job.overall = v;
  }
  advance(job, now_ms);
}

// See hwtest_model.h.
void skip_step(Job &job, std::uint32_t now_ms)
{
  if (job.state == State::Running)
  {
    advance(job, now_ms);
  }
}

// See hwtest_model.h.
Step current(const Job &job)
{
  if (job.state != State::Running)
  {
    return Step::CluPause;
  }
  return job.steps.steps[job.index];
}

// See hwtest_model.h; the clock wraps at 2^32 ms.  Any thread.
bool in_test_window(bool running, std::uint32_t ended_ms, std::uint32_t now_ms, std::uint32_t after_ms)
{
  return running || (ended_ms != 0 && now_ms - ended_ms < after_ms);
}

} // namespace hwtest_model
