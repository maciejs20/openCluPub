#pragma once

// Shared reply pieces of the plugin and board routes (docs/api.md).  Internal to web/: the plugin, board, expander,
// 1-Wire, Modbus and MQTT handlers and api_status.cpp use these instead of copies.  Called from httpd handlers only.

#include <ArduinoJson.h>
#include <esp_http_server.h>

#include <cstddef>
#include <cstdint>

#include "plugins/plugins.h"

namespace web
{

// Polish answer text of a failed write_file() (web UI).
const char *file_write_error_text(plugins::FileWriteResult r);

// Sends the answer of a failed file write: 503 when plugins::write_retryable(), 500 otherwise, with
// file_write_error_text().  A non-null `path` is logged first ("<path> not saved").  Returns the sent result.
esp_err_t send_write_error(httpd_req_t *req, plugins::FileWriteResult written, const char *path = nullptr);

// Appends one binding issue {"sn","port" (or ""),"target","issue"} to `list` (shape shared by /api/status and
// /api/plugins/state for every plugin) and returns the new object for extra fields.
JsonObject write_issue(JsonArray list, const plugins::BindingIssueView &v);

// Getter of the binding issue `index` of one plugin (plugins::*binding_issue_at); false past the end.
using BindingIssueAt = bool (*)(std::size_t index, plugins::BindingIssueView &out);

// Extra fields of one written issue (e.g. write_range_mismatch); may be nullptr.
using IssueExtra = void (*)(JsonObject o, const plugins::BindingIssueView &v);

// Appends the first `count` issues read with `at` to `list` (stops at the first missing one), each followed by
// `extra` when given.  One view on the stack.
void write_issue_list(JsonArray list, std::size_t count, BindingIssueAt at, IssueExtra extra = nullptr);

// ESP32 issue extra: for RangeMismatch "port_range" (V), "channel_range" (V) and write_ain_fit(); nothing otherwise.
void write_range_mismatch(JsonObject o, const plugins::BindingIssueView &v);

// "fit": the bindable analog inputs ("ain4") a channel of `channel_mv` full scale fits (plugins::ain_fit_mask).
void write_ain_fit(JsonObject o, uint16_t channel_mv);

// One finished I2C scan, whichever bus it came from (board bus snapshot or own bus view).
struct I2cScanData
{
  uint32_t seq = 0;
  uint32_t started_ms = 0;
  uint32_t duration_ms = 0;
  bool complete = false;
  const uint8_t *found = nullptr; // bit addr%8 of found[addr/8] = the address answered (16 bytes)
};

// Writes "owner" and "owner_type" of the answering address `addr` into `entry`; `ctx` is the caller's data.
using I2cOwnerFn = void (*)(unsigned addr, const void *ctx, JsonObject entry);

// Appends "seq", "started_ms", "now_ms", "duration_ms", "complete" and "addresses" ([{"addr", owner fields}] for every
// answering address 0x08..0x77) to `doc`, after whatever the caller wrote first ("bus", "running").
void write_i2c_scan(JsonDocument &doc, const I2cScanData &scan, I2cOwnerFn owner, const void *ctx);

} // namespace web
