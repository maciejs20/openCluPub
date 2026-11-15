// Native test of the "cpu" object of GET /api/status: the shared writer (platform lib core_cpu_load) with the panel's
// core label hook (lib/core/board_spec core_label) gives byte for byte the object of the 0.9.8 panel builder.  The
// fixtures test/native/fixtures/cpu_status/*.json were captured from that builder (api_status.cpp fill_cpu of 0.9.8)
// on the same snapshots as below.
// Run: bash .claude/skills/openclu-coding/test.sh test_cpu_status
#include <unity.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "board_status.h"
#include "cpu_load_json.h"

using cpuload::Snapshot;

namespace
{

// The panel's hook on a board with a display (api_status.cpp cpu_core_label with kFeatures.display true).
const char *label_display(uint8_t core)
{
  return board_model::core_label(core, true);
}

// The panel's hook on a board without a display.
const char *label_no_display(uint8_t core)
{
  return board_model::core_label(core, false);
}

// Contents of fixture `name` without its final newline; empty when it cannot be read (the test then fails).
std::string fixture(const char *name)
{
  const std::string path = std::string("test/native/fixtures/cpu_status/") + name;
  std::FILE *f = std::fopen(path.c_str(), "rb");
  TEST_ASSERT_NOT_NULL_MESSAGE(f, path.c_str());
  std::string out;
  char buf[256];
  size_t n = 0;
  while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
  {
    out.append(buf, n);
  }
  std::fclose(f);
  if (!out.empty() && out.back() == '\n')
  {
    out.pop_back();
  }
  return out;
}

// Appends task `name` to `s` with its core, priority and load.
void add_task(Snapshot &s, const char *name, int8_t core, uint8_t prio, uint16_t permille)
{
  cpuload::TaskLoad &t = s.tasks[s.task_count++];
  std::strncpy(t.name, name, sizeof(t.name) - 1);
  t.core = core;
  t.prio = prio;
  t.permille = permille;
}

// The snapshot of the capture: window 2003 ms, cores 87 / 412, tasks ui, IDLE0 and loopTask (no affinity).
Snapshot capture_snapshot()
{
  Snapshot s;
  s.valid = true;
  s.window_ms = 2003;
  s.core_permille[0] = 87;
  s.core_permille[1] = 412;
  add_task(s, "ui", 1, 4, 301);
  add_task(s, "IDLE0", 0, 0, 913);
  add_task(s, "loopTask", -1, 1, 5);
  return s;
}

// The serialized object the shared writer gives for `s` with `label`.
std::string render(const Snapshot &s, cpuload::CoreLabel label)
{
  JsonDocument doc;
  cpuload::fill_json(doc.to<JsonObject>(), s, label);
  std::string out;
  serializeJson(doc, out);
  return out;
}

} // namespace

// Nothing to reset: every test builds its own snapshot.
void setUp() {}
// Nothing to clean up.
void tearDown() {}

// Busy result lock: the same {"busy": true} as 0.9.8.
void test_busy_matches_098()
{
  Snapshot s;
  s.read_ok = false;
  TEST_ASSERT_EQUAL_STRING(fixture("busy.json").c_str(), render(s, label_display).c_str());
}

// No window yet: the same empty object as 0.9.8.
void test_invalid_matches_098()
{
  TEST_ASSERT_EQUAL_STRING(fixture("invalid.json").c_str(), render(Snapshot{}, label_display).c_str());
}

// A board with a display: the same object as 0.9.8, core 1 labelled "ekran".
void test_valid_display_matches_098()
{
  TEST_ASSERT_EQUAL_STRING(fixture("valid_display.json").c_str(), render(capture_snapshot(), label_display).c_str());
}

// A board without a display: the same object as 0.9.8, core 1 labelled "CLU" (since 0.10.0).
void test_valid_no_display_matches_098()
{
  TEST_ASSERT_EQUAL_STRING(fixture("valid_no_display.json").c_str(),
                           render(capture_snapshot(), label_no_display).c_str());
}

// A valid window without tasks: the same object as 0.9.8.
void test_valid_empty_matches_098()
{
  Snapshot s;
  s.valid = true;
  TEST_ASSERT_EQUAL_STRING(fixture("valid_empty.json").c_str(), render(s, label_no_display).c_str());
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_busy_matches_098);
  RUN_TEST(test_invalid_matches_098);
  RUN_TEST(test_valid_display_matches_098);
  RUN_TEST(test_valid_no_display_matches_098);
  RUN_TEST(test_valid_empty_matches_098);
  return UNITY_END();
}
