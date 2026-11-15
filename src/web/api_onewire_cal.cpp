// Web API of the 1-Wire thermometer correction (operator 2026-10-19, docs/api.md, docs/odstepstwa.md; logic in
// lib/plugins/onewire_model sensor_calibration.h):
//   GET /api/plugins/onewire/calibration  the switch ow_calibration as the plugin took it, the table state, the
//                                         coefficient ranges and the entries in memory,
//   PUT /api/plugins/onewire/calibration  {"items":[{"id","a","b","enabled"}]}: validated here, written to
//                                         /plugins/onewire-cal.json by the cluplug task (atomic .tmp and rename),
//                                         read again by the cluio task; accepted also while the switch is off (it
//                                         applies once the switch is on),
// plus the "calibration" member of the "onewire" section of GET /api/status.  Handlers run in the httpd task; they
// never touch the file themselves.

#include "web/api_onewire.h"

#include <cmath>
#include <cstdio>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "web/api_mqtt.h"
#include "web/http_util.h"
#include "web/routes.h"

namespace web
{
namespace
{

namespace ow = onewire_model;

constexpr const char *kTag = "api_onewire";
// Table size of the board (the plugin's table holds the same).
constexpr uint8_t kCap = static_cast<uint8_t>(board::kLimits.sensors);
// Longest API field of an error ("items[255].enabled").
constexpr std::size_t kFieldMax = 24;

// A coefficient rounded to the decimals of the file, so the reply shows what the file holds.
double rounded(float v)
{
  const double scale = std::pow(10.0, ow::kCalDecimals);
  return std::round(static_cast<double>(v) * scale) / scale;
}

// The state fields shared by GET and /api/status (docs/api.md).
void write_cal_state(JsonObject out, const plugins::OneWireCalStatus &st)
{
  out["enabled"] = st.enabled;
  out["active"] = st.active;
  out["pending"] = st.pending;
  out["no_memory"] = st.no_memory;
  if (st.active)
  {
    out["file"] = plugins::board_config_state_name(st.file);
  }
  out["count"] = st.count;
  out["applied"] = st.applied;
  out["max"] = st.max;
}

// GET: the state, the ranges and every entry of the table (none while off).  Read only.
esp_err_t handle_cal_get(httpd_req_t *req)
{
  const plugins::OneWireCalStatus st = plugins::onewire_cal_status();
  JsonDocument doc(psram::json());
  write_cal_state(doc.to<JsonObject>(), st);
  doc["a_min"] = ow::kCalAMin;
  doc["a_max"] = ow::kCalAMax;
  doc["b_min"] = ow::kCalBMin;
  doc["b_max"] = ow::kCalBMax;
  JsonArray items = doc["items"].to<JsonArray>();
  for (std::size_t i = 0; i < st.count; ++i)
  {
    ow::CalEntry e;
    if (!plugins::onewire_cal_entry_at(i, e))
    {
      break;
    }
    char id[ow::kRomTextLen + 1];
    ow::rom_to_text(e.rom, id);
    JsonObject o = items.add<JsonObject>();
    o["id"] = static_cast<const char *>(id);
    o["a"] = rounded(e.a);
    o["b"] = rounded(e.b);
    o["enabled"] = e.enabled;
  }
  return send_json(req, 200, doc);
}

// Validates the body (the file fields are added here), writes the file text and hands the save to the cluio task.
// 400 with the Polish reason and the field ("items[2].a"); 503 while the writer is busy.
esp_err_t handle_cal_put(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  JsonDocument doc(psram::json());
  if (!read_json(req, doc, cfg::kOneWireCalBodyMaxBytes))
  {
    return ESP_OK;
  }
  doc["type"] = static_cast<const char *>(ow::kCalType);
  doc["schema"] = ow::kCalSchema;
  const psram::Array<ow::CalEntry> table = psram::make_array<ow::CalEntry>(kCap);
  const psram::Array<char> text = psram::make_array<char>(ow::cal_text_max(kCap));
  if (!table || !text)
  {
    return send_error(req, 500, "brak pamięci");
  }
  uint8_t count = 0;
  const ow::CalResult r = ow::parse_calibration(doc.as<JsonVariantConst>(), table.get(), kCap, count);
  if (r.error != ow::CalError::Ok)
  {
    char field[kFieldMax];
    ow::cal_error_field(r, field, sizeof field);
    return send_error(req, 400, ow::cal_error_text(r.error), field[0] != '\0' ? field : nullptr);
  }
  const std::size_t n = ow::write_calibration(table.get(), count, text.get(), ow::cal_text_max(kCap));
  if (n == 0)
  {
    LOGE(kTag, "calibration text does not fit");
    return send_error(req, 500, "zapis pliku nieudany");
  }
  supervisor::WdtRequestGuard wdt("http_onewire_cal");
  const plugins::FileWriteResult written = plugins::write_file(plugins::kOneWireCalPath, text.get(), n, wdt);
  if (written != plugins::FileWriteResult::Ok)
  {
    LOGW(kTag, "calibration not saved (%u)", static_cast<unsigned>(written));
    const int code = written == plugins::FileWriteResult::Busy || written == plugins::FileWriteResult::Timeout
                         ? 503
                         : 500;
    return send_error(req, code, file_write_error_text(written));
  }
  plugins::note_onewire_cal_saved();
  LOGI(kTag, "calibration saved (%u entr(ies))", static_cast<unsigned>(count));
  JsonDocument resp(psram::json());
  resp["ok"] = true;
  resp["count"] = count;
  resp["enabled"] = plugins::onewire_cal_status().enabled;
  return send_json(req, 200, resp);
}

} // namespace

// The "calibration" object of the "onewire" section of /api/status.
void fill_onewire_cal_status(JsonObject out)
{
  write_cal_state(out, plugins::onewire_cal_status());
}

// The two routes of the correction.
void register_onewire_cal(httpd_handle_t server)
{
  static const httpd_uri_t cal_get = {"/api/plugins/onewire/calibration", HTTP_GET, handle_cal_get, nullptr};
  static const httpd_uri_t cal_put = {"/api/plugins/onewire/calibration", HTTP_PUT, handle_cal_put, nullptr};
  register_route(server, cal_get);
  register_route(server, cal_put);
}

} // namespace web
