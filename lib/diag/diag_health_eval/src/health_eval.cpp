// Verdict of GET /health/ready (health_eval.h): reason keeping, status text and HTTP code.

#include "health_eval.h"

#include <cstdarg>
#include <cstdio>

namespace health_eval
{

// Keeps `why` only when `s` is strictly worse than the worst so far.
void Evaluation::report(Severity s, const char *why)
{
  if (s > worst)
  {
    worst = s;
    reason = why;
  }
}

// Formats into reason_buf only when `s` is strictly worse, so an older formatted reason is never overwritten.
void Evaluation::report_fmt(Severity s, const char *fmt, ...)
{
  if (s <= worst)
  {
    return;
  }
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(reason_buf, sizeof reason_buf, fmt, args);
  va_end(args);
  worst = s;
  reason = reason_buf;
}

// Maps the worst severity to the "status" text of the reply.
const char *status_text(Severity s)
{
  switch (s)
  {
  case Severity::Ok:
    return "ready";
  case Severity::Degraded:
    return "degraded";
  case Severity::Critical:
    break;
  }
  return "not-ready";
}

// Maps the worst severity to the HTTP code of the reply.
int http_status(Severity s)
{
  return s == Severity::Critical ? 503 : 200;
}

} // namespace health_eval
