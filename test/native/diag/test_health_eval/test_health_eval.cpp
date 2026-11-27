// Native tests of the /health/ready verdict (lib/diag/diag_health_eval): worst severity, first reason, status text
// and HTTP code.
// Run: bash .claude/skills/openclu-coding/test.sh test_health_eval
#include <unity.h>

#include <cstring>
#include <string>

#include "health_eval.h"

using health_eval::Evaluation;
using health_eval::Severity;

// Nothing to reset: every test makes its own Evaluation.
void setUp() {}
// Nothing to clean up.
void tearDown() {}

// No report: ready, empty reason, 200.
void test_empty_evaluation_is_ready_200()
{
  const Evaluation ev;
  TEST_ASSERT_TRUE(ev.worst == Severity::Ok);
  TEST_ASSERT_EQUAL_STRING("", ev.reason);
  TEST_ASSERT_EQUAL_STRING("ready", health_eval::status_text(ev.worst));
  TEST_ASSERT_EQUAL_INT(200, health_eval::http_status(ev.worst));
}

// A Degraded report: "degraded", 200.
void test_degraded_gives_degraded_200()
{
  Evaluation ev;
  ev.report(Severity::Degraded, "a");
  TEST_ASSERT_EQUAL_STRING("degraded", health_eval::status_text(ev.worst));
  TEST_ASSERT_EQUAL_INT(200, health_eval::http_status(ev.worst));
}

// A Critical report: "not-ready", 503.
void test_critical_gives_not_ready_503()
{
  Evaluation ev;
  ev.report(Severity::Critical, "a");
  TEST_ASSERT_EQUAL_STRING("not-ready", health_eval::status_text(ev.worst));
  TEST_ASSERT_EQUAL_INT(503, health_eval::http_status(ev.worst));
}

// The first reason of the worst severity is kept when a lighter one follows.
void test_first_reason_of_worst_kept()
{
  Evaluation ev;
  ev.report(Severity::Critical, "display");
  ev.report(Severity::Degraded, "memory");
  TEST_ASSERT_TRUE(ev.worst == Severity::Critical);
  TEST_ASSERT_EQUAL_STRING("display", ev.reason);
}

// A second report of the same severity does not replace the first reason.
void test_equal_severity_keeps_first_reason()
{
  Evaluation ev;
  ev.report(Severity::Degraded, "first");
  ev.report(Severity::Degraded, "second");
  TEST_ASSERT_EQUAL_STRING("first", ev.reason);
}

// A worse report replaces the reason of a lighter one.
void test_worse_replaces_reason()
{
  Evaluation ev;
  ev.report(Severity::Degraded, "light");
  ev.report(Severity::Critical, "heavy");
  TEST_ASSERT_TRUE(ev.worst == Severity::Critical);
  TEST_ASSERT_EQUAL_STRING("heavy", ev.reason);
}

// A formatted reason is cut at 63 characters (62, 63 and 64 character texts).
void test_report_fmt_truncates_at_63_chars()
{
  for (const std::size_t len : {62U, 63U, 64U})
  {
    const std::string text(len, 'x');
    Evaluation ev;
    ev.report_fmt(Severity::Degraded, "%s", text.c_str());
    TEST_ASSERT_EQUAL_STRING(text.substr(0, 63).c_str(), ev.reason);
    TEST_ASSERT_EQUAL_PTR(ev.reason_buf, ev.reason);
  }
}

// A formatted report that is not worse leaves the old reason and the buffer untouched.
void test_report_fmt_not_worse_keeps_old_reason()
{
  Evaluation ev;
  ev.report_fmt(Severity::Degraded, "storage: %s", "a");
  ev.report_fmt(Severity::Degraded, "storage: %s", "b");
  TEST_ASSERT_EQUAL_STRING("storage: a", ev.reason);
  Evaluation lit;
  lit.report(Severity::Critical, "display");
  lit.report_fmt(Severity::Degraded, "x %d", 1);
  TEST_ASSERT_EQUAL_STRING("display", lit.reason);
  TEST_ASSERT_EQUAL_STRING("", lit.reason_buf);
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_empty_evaluation_is_ready_200);
  RUN_TEST(test_degraded_gives_degraded_200);
  RUN_TEST(test_critical_gives_not_ready_503);
  RUN_TEST(test_first_reason_of_worst_kept);
  RUN_TEST(test_equal_severity_keeps_first_reason);
  RUN_TEST(test_worse_replaces_reason);
  RUN_TEST(test_report_fmt_truncates_at_63_chars);
  RUN_TEST(test_report_fmt_not_worse_keeps_old_reason);
  return UNITY_END();
}
