// Fault parts of the web API (web/api_faults.h, docs/api.md): the active fault instances of the last evaluation pass
// (diag/faults snapshot copy) in /api/status, and the fault catalogue of this image (GET /api/faults/catalog), both
// streamed element by element so only one small section document is alive. httpd task only.

#include "web/api_faults.h"

#include <cstdint>

#include "bsp/board.h"
#include "core/psram.h"
#include "diag/faults.h"
#include "notify_catalog.h"

namespace web
{

namespace
{

// Writes "faults" from the `n` copied instances of `entries`.
void put_fault_list(JsonReply &r, const faults::Entry *entries, uint8_t n)
{
  r.open_array("faults");
  for (uint8_t i = 0; i < n; ++i)
  {
    const faults::Entry &e = entries[i];
    const notify::CatalogEntry &c = faults::kFull[e.code];
    JsonDocument &d = r.doc();
    d["code"] = c.code;
    // The source is a char array of the copy: inserted as a pointer type, so ArduinoJson copies the text.
    d["source"] = static_cast<const char *>(e.source);
    d["severity"] = notify::severity_name(c.severity);
    d["since"] = e.first_seen_ms / 1000U;
    r.put_element();
  }
  r.close();
}

// Writes "faults_more": one element per code with instances the limits left out (`rest`, kFullCount values; nullptr
// = none known).
void put_fault_rest(JsonReply &r, const uint16_t *rest)
{
  r.open_array("faults_more");
  for (std::size_t i = 0; rest != nullptr && i < faults::kFullCount; ++i)
  {
    if (rest[i] == 0)
    {
      continue;
    }
    JsonDocument &d = r.doc();
    d["code"] = faults::kFull[i].code;
    d["count"] = rest[i];
    r.put_element();
  }
  r.close();
}

} // namespace

// See web/api_faults.h. The copy (board::kLimits.fault_entries instances and the rest counts) lives on the heap for
// the length of the call, never on the httpd stack.
void fill_faults(JsonReply &r)
{
  const uint8_t cap = board::kLimits.fault_entries;
  psram::Array<faults::Entry> entries = psram::make_array<faults::Entry>(cap);
  psram::Array<uint16_t> rest = psram::make_array<uint16_t>(faults::kFullCount);
  uint8_t n = 0;
  if (entries && rest)
  {
    n = faults::copy_entries(entries.get(), cap, rest.get());
  }
  put_fault_list(r, entries.get(), n);
  put_fault_rest(r, n > 0 ? rest.get() : nullptr);
}

// See web/api_faults.h.
esp_err_t handle_fault_catalog(httpd_req_t *req)
{
  JsonReply reply(req, 200);
  reply.open_array("catalog");
  for (const notify::CatalogEntry &c : faults::board_catalog())
  {
    JsonDocument &d = reply.doc();
    d["code"] = c.code;
    d["text"] = c.text;
    d["severity"] = notify::severity_name(c.severity);
    d["source"] = c.source;
    d["selectable"] = c.selectable;
    reply.put_element();
  }
  reply.close();
  return reply.finish();
}

} // namespace web
