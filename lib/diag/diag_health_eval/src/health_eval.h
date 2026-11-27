#pragma once

// Verdict of GET /health/ready (docs/api.md): the checks report a severity and a reason; the evaluation keeps the
// worst severity and the first reason of that severity, and maps it to the "status" text and the HTTP code.
// Pure logic; no module state; an Evaluation belongs to the one task that runs the checks.

#include <cstdint>

namespace health_eval
{

// Severity of one failed check; the order is the order of badness.
enum class Severity : std::uint8_t
{
  Ok = 0,
  Degraded,
  Critical, // not-ready, HTTP 503
};

// Size of the formatted reason buffer (63 characters + terminator).
constexpr std::uint8_t kReasonBytes = 64;

// Worst severity found by /health/ready and the reason of the first check with that severity.
struct Evaluation
{
  Severity worst = Severity::Ok;
  const char *reason = "";
  // Storage of a formatted reason: it lives as long as the evaluation, so `reason` never points at a finished
  // check's local buffer.
  char reason_buf[kReasonBytes] = {};

  // Keeps `why` (a string literal or other static text) when `s` is worse than anything reported so far.
  void report(Severity s, const char *why);

  // Formats the reason into reason_buf (truncated to 63 characters) and keeps it when `s` is worse than anything
  // reported so far; otherwise nothing changes.
  [[gnu::format(printf, 3, 4)]] void report_fmt(Severity s, const char *fmt, ...);
};

// "status" text of /health/ready: "ready", "degraded" or "not-ready".
const char *status_text(Severity s);

// HTTP code of /health/ready: 503 only for Critical, otherwise 200.
int http_status(Severity s);

} // namespace health_eval
