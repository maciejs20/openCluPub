#pragma once
// Decisions of the full hardware test of openClu (Z-1016, src/diag/hwtest.cpp drives the hardware): which steps a
// board runs, the memory test patterns and their check, the size of the next memory chunk to take, the progress
// figure, the result list with its overall verdict and the start/finish state machine.
//
// Pure logic, no shared state: any task; one Job is used by one task at a time.

#include <cstddef>
#include <cstdint>

namespace hwtest_model
{

// Result of one step (API names "pass", "warn", "fail"); ordered by severity.
enum class Verdict : std::uint8_t
{
  Pass = 0,
  Warn,
  Fail,
};

// Steps of the test in their run order.  CluPause waits until the CLU emulation stopped; the others each give
// one result.
enum class Step : std::uint8_t
{
  CluPause = 0,
  InternalRam,
  Psram,
  Flash,
  AppImage,
  Partitions,
  I2c,
  Rtc,
  EthPhy,
  OneWire,
};

// Board parts the test covers besides internal RAM, flash, the app image and the partitions (every board).
struct Features
{
  bool psram;    // a PSRAM chip in the variant
  bool i2c;      // a board I2C bus
  bool rtc;      // a board RTC
  bool ethernet; // an Ethernet interface whose driver the build carries
  bool onewire;  // the 1-Wire feature
};

constexpr std::size_t kMaxSteps = 10;

// Ordered steps of one board.
struct Plan
{
  Step steps[kMaxSteps];
  std::uint8_t count;
};

// Plan of a board with `f`: CluPause, InternalRam, [Psram], Flash, AppImage, Partitions, [I2c], [Rtc], [EthPhy],
// [OneWire].
Plan plan(const Features &f);

// API name of a step ("clu_pause", "ram", "psram", "flash", "app_image", "partitions", "i2c", "rtc", "ethernet_phy",
// "onewire").
const char *step_name(Step s);

// API name of a verdict ("pass", "warn", "fail").
const char *verdict_name(Verdict v);

// Memory test patterns: every word 0x55555555, every word 0xAAAAAAAA, every word its own address.
enum class Pattern : std::uint8_t
{
  Fives = 0,
  Tens,
  Address,
};

constexpr std::uint8_t kPatternCount = 3;

// Value word `i` of a block at address `base` holds under `pat`.
constexpr std::uint32_t pattern_word(Pattern pat, std::uint32_t base, std::size_t i)
{
  switch (pat)
  {
  case Pattern::Fives:
    return 0x55555555u;
  case Pattern::Tens:
    return 0xAAAAAAAAu;
  case Pattern::Address:
    break;
  }
  return base + static_cast<std::uint32_t>(i * sizeof(std::uint32_t));
}

// Writes `pat` into the `words` words at `p`; `base` is the address the pattern uses (the block address).
void fill(std::uint32_t *p, std::size_t words, Pattern pat, std::uint32_t base);

// Number of the `words` words at `p` that differ from `pat` written by fill() with the same `base`.
std::size_t count_errors(const std::uint32_t *p, std::size_t words, Pattern pat, std::uint32_t base);

// Size of the next block to take from a heap with `free_bytes` free and `largest` as its largest block so that
// `reserve` bytes stay free: the smallest of `max_chunk`, `largest` and free_bytes - reserve, rounded down to 4 bytes;
// 0 when that is below `min_chunk` (the heap is used up).
std::size_t next_chunk(std::size_t free_bytes, std::size_t largest, std::size_t reserve, std::size_t max_chunk,
                       std::size_t min_chunk);

// Progress 0..100 of step `index` of `count` with `done` of `total` units of that step finished (total 0: the step
// just started).  100 only when index == count.
std::uint8_t progress(std::uint8_t index, std::uint8_t count, std::uint32_t done, std::uint32_t total);

// Verdict of a memory or flash pass: Fail with errors or when nothing was tested, Pass otherwise.
Verdict count_verdict(std::size_t tested, std::size_t errors);

// Verdict of the PSRAM step: Fail when the chip is smaller than the variant's `expected` bytes, else count_verdict().
Verdict psram_verdict(std::size_t chip, std::size_t expected, std::size_t tested, std::size_t errors);

// Verdict of the I2C step: Fail when the scan broke off on a bus error, Warn when no address answered, else Pass.
Verdict i2c_verdict(bool complete, unsigned found);

// Verdict of the RTC step: Fail when the chip does not answer, Warn when it holds no valid time, else Pass.
Verdict rtc_verdict(bool chip_ok, bool time_valid);

// Verdict of the 1-Wire step from the `enabled` buses and the `ok` ones (presence seen, devices answer): Pass when
// none is enabled or all are ok, Warn otherwise (a bus without presence may have nothing connected).
Verdict onewire_verdict(std::uint8_t enabled, std::uint8_t ok);

// State of the test (API names "idle", "running", "done").
enum class State : std::uint8_t
{
  Idle = 0,
  Running,
  Done,
};

// API name of a state.
const char *state_name(State s);

constexpr std::size_t kDetailCap = 72;

// One result row.
struct Result
{
  Step step;
  Verdict verdict;
  char detail[kDetailCap];
};

// State of one run: the plan, the current step, its progress units, the results and the overall verdict.
struct Job
{
  State state = State::Idle;
  Plan steps{};
  std::uint8_t index = 0;   // current step in `steps`
  std::uint32_t done = 0;   // units of the current step finished
  std::uint32_t total = 0;  // units of the current step (0 unknown)
  Result results[kMaxSteps]{};
  std::uint8_t result_count = 0;
  Verdict overall = Verdict::Pass;
  std::uint32_t started_ms = 0;
  std::uint32_t duration_ms = 0;
};

// Starts `job` with the plan of `f` at `now_ms` and returns true; false (job unchanged) while it runs.
bool start(Job &job, const Features &f, std::uint32_t now_ms);

// Adds a result of the current step, raises the overall verdict and moves to the next step (resetting its units);
// the job is Done at `now_ms` after the last step.  Ignored when the job does not run.
void finish_step(Job &job, Verdict v, const char *detail, std::uint32_t now_ms);

// Moves to the next step without a result (CluPause, which only waits).  Ignored when the job does not run.
void skip_step(Job &job, std::uint32_t now_ms);

// Current step of a running job (CluPause when it does not run).
Step current(const Job &job);

// Whether an effect seen at `now_ms` belongs to the hardware test (Z-1026, Z-1031): true while a run is going on
// (`running`) and for less than `after_ms` after the end of the last run at `ended_ms` (0 = no run ended yet).  The
// heap fault sys.heapLow and the late pin-sample gaps of that window are the test's own load, not faults.
bool in_test_window(bool running, std::uint32_t ended_ms, std::uint32_t now_ms, std::uint32_t after_ms);

} // namespace hwtest_model
