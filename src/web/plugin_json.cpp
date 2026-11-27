// Shared reply pieces of the plugin and board routes (web/plugin_json.h).  Part of the web module; httpd task only.

#include "web/plugin_json.h"

#include <Arduino.h>

#include <cstdio>

#include "adc_value.h"
#include "core/log.h"
#include "web/http_util.h"

namespace web
{

namespace
{

// Log tag of the board routes, which are the only callers that pass a path (the log key stays as before).
constexpr const char *kTag = "api_board";

} // namespace

// Answer text for a failed write_file() (Polish, web UI).
const char *file_write_error_text(plugins::FileWriteResult r)
{
  switch (r)
  {
  case plugins::FileWriteResult::Busy: return "poprzedni zapis pliku jeszcze trwa";
  case plugins::FileWriteResult::NotRunning: return "zadanie wtyczek nie działa";
  case plugins::FileWriteResult::NoFiles: return "pamięć plików niedostępna";
  case plugins::FileWriteResult::Timeout: return "zapis pliku nie zdążył";
  case plugins::FileWriteResult::TooLarge: return "plik za duży";
  case plugins::FileWriteResult::BadPath: return "niedozwolona ścieżka pliku";
  case plugins::FileWriteResult::NoMemory: return "brak pamięci na zapis pliku";
  default: return "zapis pliku nieudany";
  }
}

// Sends 503 (retryable) or 500 with the Polish text; logs `path` when given.
esp_err_t send_write_error(httpd_req_t *req, plugins::FileWriteResult written, const char *path)
{
  if (path != nullptr)
  {
    LOGW(kTag, "%s not saved (%u)", path, static_cast<unsigned>(written));
  }
  return send_error(req, plugins::write_retryable(written) ? 503 : 500, file_write_error_text(written));
}

// Appends the common issue fields; returns the object.
JsonObject write_issue(JsonArray list, const plugins::BindingIssueView &v)
{
  JsonObject o = list.add<JsonObject>();
  o["sn"] = v.sn;
  o["port"] = static_cast<const char *>(v.port != nullptr ? v.port : "");
  o["target"] = static_cast<const char *>(v.target);
  o["issue"] = plugins::binding_issue_name(v.issue);
  return o;
}

// Reads issues one at a time with `at` and appends them.
void write_issue_list(JsonArray list, std::size_t count, BindingIssueAt at, IssueExtra extra)
{
  for (std::size_t i = 0; i < count; ++i)
  {
    plugins::BindingIssueView v;
    if (!at(i, v))
    {
      break;
    }
    const JsonObject o = write_issue(list, v);
    if (extra != nullptr)
    {
      extra(o, v);
    }
  }
}

// Range fields and the inputs that fit, only for RangeMismatch.
void write_range_mismatch(JsonObject o, const plugins::BindingIssueView &v)
{
  if (v.issue != plugins::BindingIssue::RangeMismatch)
  {
    return;
  }
  o["port_range"] = v.port_v;
  o["channel_range"] = static_cast<double>(v.channel_mv) / 1000.0;
  write_ain_fit(o, v.channel_mv);
}

// The inputs this channel would fit, for the advice on the page ("ain4", "ain5").
void write_ain_fit(JsonObject o, uint16_t channel_mv)
{
  JsonArray fit = o["fit"].to<JsonArray>();
  const uint8_t mask = plugins::ain_fit_mask(channel_mv);
  for (uint8_t a = 0; a < plugins::kAinBindableCount; ++a)
  {
    if ((mask & (1u << a)) != 0)
    {
      char id[8];
      std::snprintf(id, sizeof id, "ain%u", static_cast<unsigned>(a));
      fit.add(static_cast<const char *>(id));
    }
  }
}

// Scan header and the answering addresses 0x08..0x77 (the 7-bit range a scan probes) with their owners.
void write_i2c_scan(JsonDocument &doc, const I2cScanData &scan, I2cOwnerFn owner, const void *ctx)
{
  doc["seq"] = scan.seq;
  doc["started_ms"] = scan.started_ms;
  doc["now_ms"] = static_cast<uint32_t>(millis());
  doc["duration_ms"] = scan.duration_ms;
  doc["complete"] = scan.complete;
  JsonArray addrs = doc["addresses"].to<JsonArray>();
  for (unsigned addr = 0x08; addr <= 0x77; ++addr)
  {
    if ((scan.found[addr / 8] & (1u << (addr % 8))) == 0)
    {
      continue;
    }
    JsonObject entry = addrs.add<JsonObject>();
    entry["addr"] = addr;
    owner(addr, ctx, entry);
  }
}

} // namespace web
