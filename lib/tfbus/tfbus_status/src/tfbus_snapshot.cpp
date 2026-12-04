// Status snapshot of the TF-Bus module (tfbus_snapshot.h): mode, anomalies, names, the hex of the last frame and the
// two JSON forms.
#include "tfbus_snapshot.h"

#include <cstddef>
#include <cstdio>

#include "tfbus_module_type.h"

namespace tfbus::status
{

namespace
{

// Anomaly bits with their API names, in output order.
struct AnomalyName
{
  uint32_t bit;
  const char *name;
};
constexpr AnomalyName kAnomalies[] = {
    {kAnomalyUartFailed, "uart_failed"},     {kAnomalyNoClu, "no_clu"},
    {kAnomalyAddressLost, "address_lost"},   {kAnomalyXorRising, "xor_rising"},
    {kAnomalyGuardTripped, "guard_tripped"}, {kAnomalyLatencyHigh, "latency_high"},
    {kAnomalyNoMemory, "no_memory"},       {kAnomalyCopyWriteFailed, "copy_write_failed"},
    {kAnomalyConfigMissing, "config_missing"}, {kAnomalyInputDropped, "input_dropped"},
    {kAnomalyScreenNoSnapshot, "screen_no_snapshot"}, {kAnomalyUartErrors, "uart_errors"},
    {kAnomalyRepliesLate, "replies_late"}, {kAnomalyStaleRequests, "stale_requests"},
    {kAnomalyLineErrors, "line_errors"}, {kAnomalyFifoOverflows, "fifo_overflows"},
    {kAnomalyOutputsFailed, "outputs_failed"},
};

// One JSON write per helper (noexcept, so the writers below have no exception edges per field): a number, a text, a
// flag, null, a number or null for a "none" value, and a nested object.
void put(JsonObject out, const char *key, uint32_t v) noexcept
{
  out[key] = v;
}

// A text: passed as const char *, so ArduinoJson copies it (the version string is on the stack).
void put_text(JsonObject out, const char *key, const char *v) noexcept
{
  out[key] = v;
}

// A flag.
void put_flag(JsonObject out, const char *key, bool v) noexcept
{
  out[key] = v;
}

// The number, or null when it equals `none`.
void put_or_null(JsonObject out, const char *key, uint32_t v, uint32_t none) noexcept
{
  if (v == none)
  {
    out[key] = nullptr;
  }
  else
  {
    out[key] = v;
  }
}

// A nested object under `key`.
JsonObject child(JsonObject out, const char *key) noexcept
{
  return out[key].to<JsonObject>();
}

// A uint32_t field of a struct with its JSON key.
template <typename T> struct Field
{
  const char *key;
  uint32_t T::*member;
};

// The counters in output order.
constexpr Field<stats::Counters> kCounterFields[] = {
    {"frames_received", &stats::Counters::frames_received},
    {"frames_for_us", &stats::Counters::frames_for_us},
    {"replies_sent", &stats::Counters::replies_sent},
    {"xor_errors", &stats::Counters::xor_errors},
    {"broadcast_replies", &stats::Counters::broadcast_replies},
    {"guard_trips", &stats::Counters::guard_trips},
    {"sends_refused", &stats::Counters::sends_refused},
    {"fifo_overflows", &stats::Counters::fifo_overflows},
    {"line_errors", &stats::Counters::line_errors},
    {"resets", &stats::Counters::resets},
    {"stale_requests", &stats::Counters::stale_requests},
    {"uart_errors", &stats::Counters::uart_errors},
    {"replies_late", &stats::Counters::replies_late},
    {"tx_wait_timeouts", &stats::Counters::tx_wait_timeouts},
};

// The latency figures in output order.
constexpr Field<stats::Summary> kLatencyFields[] = {
    {"count", &stats::Summary::count}, {"min", &stats::Summary::min_us}, {"avg", &stats::Summary::avg_us},
    {"max", &stats::Summary::max_us},  {"p999", &stats::Summary::p999_us},
};

// Every field of the table from `v`.
template <typename T, std::size_t N> void put_fields(JsonObject out, const T &v, const Field<T> (&table)[N]) noexcept
{
  for (const Field<T> &f : table)
  {
    put(out, f.key, v.*f.member);
  }
}

// The anomaly names of the snapshot as an array.
void put_anomalies(const Snapshot &s, const Limits &limits, JsonObject out) noexcept
{
  JsonArray a = out["anomalies"].to<JsonArray>();
  const uint32_t bits = anomalies(s, limits);
  for (const AnomalyName &row : kAnomalies)
  {
    if ((bits & row.bit) != 0)
    {
      a.add(row.name);
    }
  }
}

// The module object: type key, OM name, identity bytes, reported firmware version and serial number.
void put_module(const Snapshot &s, JsonObject out) noexcept
{
  const link::Identity &id = identity_of(s.module);
  put_text(out, "type", module_key(s.module));
  put_text(out, "name", module_name(s.module));
  put(out, "hw_type", id.hw_type);
  put(out, "fw_type", id.fw_type);
  put(out, "fw_api_ver", id.fw_api_ver);
  char ver[12];
  std::snprintf(ver, sizeof ver, "%u.%u.%u", static_cast<unsigned>(id.ver[0]), static_cast<unsigned>(id.ver[1]),
                static_cast<unsigned>(id.ver[2]));
  put_text(out, "fw_ver", static_cast<const char *>(ver));
  put(out, "sn", s.serial);
}

// The last frame (hex and age), or null before the first one.
void put_last_frame(const Snapshot &s, JsonObject out) noexcept
{
  if (s.last_frame_len == 0 || s.last_frame_ms == kNever)
  {
    out["last_frame"] = nullptr;
    return;
  }
  char hex[2 * link::kFrameCapacity + 1];
  frame_hex(s, hex);
  JsonObject f = child(out, "last_frame");
  put_text(f, "hex", static_cast<const char *>(hex));
  put(f, "age_ms", s.taken_ms - s.last_frame_ms);
}

// The SmartPanel object: NO CLU, configuration, shown page, page types, pending blocks, outputs, main-loop block,
// the screen's dropped inputs and missing snapshot.
void put_smartpanel(const SpStatus &sp, JsonObject out) noexcept
{
  put_flag(out, "no_clu", sp.no_clu);
  put_flag(out, "config_received", sp.config_received);
  put_flag(out, "config_wait_over", sp.config_wait_over);
  put(out, "page", sp.shown_page);
  JsonArray types = out["page_types"].to<JsonArray>();
  for (const uint8_t t : sp.page_types)
  {
    types.add(t);
  }
  JsonObject p = child(out, "pending");
  put_flag(p, "a", sp.pending_a);
  put_flag(p, "b", sp.pending_b);
  put_flag(p, "c", sp.pending_c);
  put(out, "output_mask", sp.output_mask);
  put_flag(out, "main_loop_blocked", sp.main_loop_blocked);
  put(out, "input_dropped", sp.input_dropped);
  put_flag(out, "screen_no_snapshot", sp.screen_no_snapshot);
}

}  // namespace

// Not found: none; found with the expected size: stored; another size: not usable.
CopyRead copy_read(bool found, std::size_t len, std::size_t expected) noexcept
{
  if (!found)
  {
    return CopyRead::None;
  }
  return len == expected ? CopyRead::Stored : CopyRead::WrongSize;
}

// Listen without transmitting; NO CLU before the address; else by the address.
Mode mode_of(bool transmit, uint8_t address, bool no_clu) noexcept
{
  if (!transmit)
  {
    return Mode::Listen;
  }
  if (no_clu)
  {
    return Mode::NoClu;
  }
  return address == link::kUnassigned ? Mode::Unaddressed : Mode::Addressed;
}

namespace
{

// The module-side anomalies: UART state, SmartPanel configuration, flash-copy write, the SmartPanel screen, UART
// write or flush errors, the IO8 output write.
uint32_t module_anomalies(const Snapshot &s) noexcept
{
  uint32_t bits = 0;
  if (s.uart == UartState::Failed)
  {
    bits |= kAnomalyUartFailed;
  }
  if (s.uart == UartState::NoMemory)
  {
    bits |= kAnomalyNoMemory;
  }
  if (s.sp.present && s.sp.config_wait_over && !s.sp.config_received)
  {
    bits |= kAnomalyConfigMissing;
  }
  if (s.copy.write_failed)
  {
    bits |= kAnomalyCopyWriteFailed;
  }
  if (s.sp.input_dropped != 0)
  {
    bits |= kAnomalyInputDropped;
  }
  if (s.sp.screen_no_snapshot)
  {
    bits |= kAnomalyScreenNoSnapshot;
  }
  if (s.counters.uart_errors != 0)
  {
    bits |= kAnomalyUartErrors;
  }
  if (s.io8.present && s.io8.outputs_failed)
  {
    bits |= kAnomalyOutputsFailed;
  }
  return bits;
}

// True when a rise stamped at `rise_ms` is younger than the window at `taken_ms`.
bool rose_recently(uint32_t rise_ms, uint32_t taken_ms, uint32_t window_ms) noexcept
{
  return rise_ms != kNever && taken_ms - rise_ms < window_ms;
}

// The four counters reported while they keep rising.
uint32_t rise_anomalies(const Snapshot &s, uint32_t window_ms) noexcept
{
  uint32_t bits = 0;
  bits |= rose_recently(s.rises.replies_late_ms, s.taken_ms, window_ms) ? kAnomalyRepliesLate : 0;
  bits |= rose_recently(s.rises.stale_requests_ms, s.taken_ms, window_ms) ? kAnomalyStaleRequests : 0;
  bits |= rose_recently(s.rises.line_errors_ms, s.taken_ms, window_ms) ? kAnomalyLineErrors : 0;
  bits |= rose_recently(s.rises.fifo_overflows_ms, s.taken_ms, window_ms) ? kAnomalyFifoOverflows : 0;
  return bits;
}

}  // namespace

// Each counter that differs from the previous call gets the clock.
void RiseTracker::update(const stats::Counters &c, uint32_t now_ms) noexcept
{
  rises_.replies_late_ms = c.replies_late != prev_.replies_late ? now_ms : rises_.replies_late_ms;
  rises_.stale_requests_ms = c.stale_requests != prev_.stale_requests ? now_ms : rises_.stale_requests_ms;
  rises_.line_errors_ms = c.line_errors != prev_.line_errors ? now_ms : rises_.line_errors_ms;
  rises_.fifo_overflows_ms = c.fifo_overflows != prev_.fifo_overflows ? now_ms : rises_.fifo_overflows_ms;
  prev_ = c;
}

// One test per anomaly: the link-side ones here, the module-side ones in module_anomalies().
uint32_t anomalies(const Snapshot &s, const Limits &limits) noexcept
{
  uint32_t bits = module_anomalies(s) | rise_anomalies(s, limits.rise_window_ms);
  const bool silent = s.contact_age_ms == kNever || s.contact_age_ms > limits.clu_silence_ms;
  if ((s.mode == Mode::Addressed && silent) || s.mode == Mode::NoClu)
  {
    bits |= kAnomalyNoClu;
  }
  if (s.address_losses != 0)
  {
    bits |= kAnomalyAddressLost;
  }
  if (s.xor_rise_ms != kNever && s.taken_ms - s.xor_rise_ms < limits.xor_rising_ms)
  {
    bits |= kAnomalyXorRising;
  }
  if (s.tripped)
  {
    bits |= kAnomalyGuardTripped;
  }
  if (s.latency.count != 0 && s.latency.max_us >= limits.latency_us)
  {
    bits |= kAnomalyLatencyHigh;
  }
  return bits;
}

// The four modes.
const char *mode_name(Mode m) noexcept
{
  switch (m)
  {
  case Mode::Listen:
    return "listen";
  case Mode::Unaddressed:
    return "unaddressed";
  case Mode::Addressed:
    return "addressed";
  case Mode::NoClu:
    return "no_clu";
  }
  return "?";
}

// The four UART states.
const char *uart_name(UartState u) noexcept
{
  switch (u)
  {
  case UartState::Starting:
    return "starting";
  case UartState::Up:
    return "up";
  case UartState::Failed:
    return "failed";
  case UartState::NoMemory:
    return "no_memory";
  }
  return "?";
}

// The name of one anomaly bit.
const char *anomaly_name(uint32_t bit) noexcept
{
  for (const AnomalyName &row : kAnomalies)
  {
    if (row.bit == bit)
    {
      return row.name;
    }
  }
  return "?";
}

// Two hex digits per byte of the last frame (length clipped to the buffer).
void frame_hex(const Snapshot &s, char (&out)[2 * link::kFrameCapacity + 1]) noexcept
{
  constexpr char kDigits[] = "0123456789ABCDEF";
  const uint8_t len = s.last_frame_len > link::kFrameCapacity ? link::kFrameCapacity : s.last_frame_len;
  for (uint8_t i = 0; i < len; ++i)
  {
    out[2 * i] = kDigits[s.last_frame[i] >> 4];
    out[2 * i + 1] = kDigits[s.last_frame[i] & 0x0F];
  }
  out[2 * len] = '\0';
}

// Full status of GET /api/tfbus.
void to_json(const Snapshot &s, const Limits &limits, JsonObject out) noexcept
{
  put_module(s, child(out, "module"));
  put_text(out, "uart", uart_name(s.uart));
  JsonObject l = child(out, "link");
  put_text(l, "mode", mode_name(s.mode));
  put_or_null(l, "address", s.address, link::kUnassigned);
  put_or_null(l, "clu_seen_ms", s.contact_age_ms, kNever);
  put(l, "baud", s.baud);
  put(l, "address_losses", s.address_losses);
  put_fields(child(out, "counters"), s.counters, kCounterFields);
  put_fields(child(out, "latency_us"), s.latency, kLatencyFields);
  put(out, "loop_busy_max_us", s.loop_busy_max_us);
  JsonObject g = child(out, "guard");
  put_flag(g, "tripped", s.tripped);
  put(g, "last_tx_us", s.last_tx_us);
  put_last_frame(s, out);
  JsonObject c = child(out, "flash_copy");
  put_flag(c, "stored", s.copy.stored);
  put(c, "bytes", s.copy.bytes);
  put(c, "writes", s.copy.writes);
  put_flag(c, "write_failed", s.copy.write_failed);
  if (s.sp.present)
  {
    put_smartpanel(s.sp, child(out, "smartpanel"));
  }
  if (s.io8.present)
  {
    io8_json(s.io8, child(out, "io8"));
  }
  put_anomalies(s, limits, out);
}

// Summary of /api/status.
void summary_json(const Snapshot &s, const Limits &limits, JsonObject out) noexcept
{
  put_text(out, "type", module_key(s.module));
  put(out, "sn", s.serial);
  put_text(out, "uart", uart_name(s.uart));
  put_text(out, "mode", mode_name(s.mode));
  put_or_null(out, "address", s.address, link::kUnassigned);
  put_or_null(out, "clu_seen_ms", s.contact_age_ms, kNever);
  put(out, "frames", s.counters.frames_received);
  put(out, "xor_errors", s.counters.xor_errors);
  put(out, "broadcast_replies", s.counters.broadcast_replies);
  put(out, "stale_requests", s.counters.stale_requests);
  put(out, "latency_max_us", s.latency.max_us);
  put(out, "loop_busy_max_us", s.loop_busy_max_us);
  put_flag(out, "guard_tripped", s.tripped);
  if (s.sp.present)
  {
    put_flag(out, "config_received", s.sp.config_received);
    put(out, "page", s.sp.shown_page);
  }
  if (s.io8.present)
  {
    io8_summary_json(s.io8, out);
  }
  put_anomalies(s, limits, out);
}

namespace
{

// Polish name of a mode for the service screen.
const char *mode_text(Mode m) noexcept
{
  switch (m)
  {
  case Mode::Listen:
    return "nasłuch";
  case Mode::Unaddressed:
    return "bez adresu";
  case Mode::Addressed:
    return "z adresem";
  case Mode::NoClu:
    return "brak CLU (NO CLU)";
  }
  return "?";
}

// The second line: the UART state when it is not up, else address and mode.
int link_line(const Snapshot &s, char *out, std::size_t cap) noexcept
{
  if (s.uart == UartState::Failed)
  {
    return std::snprintf(out, cap, "\nUART: nie działa");
  }
  if (s.uart == UartState::NoMemory)
  {
    return std::snprintf(out, cap, "\nUART: brak pamięci na model");
  }
  char addr[8];
  if (s.address == link::kUnassigned)
  {
    std::snprintf(addr, sizeof addr, "brak");
  }
  else
  {
    std::snprintf(addr, sizeof addr, "%u", static_cast<unsigned>(s.address));
  }
  return std::snprintf(out, cap, "\nAdres: %s, tryb: %s", addr, mode_text(s.mode));
}

}  // namespace

// Header line, link line, SmartPanel line; each appended while it fits (snprintf truncates the last one).
void service_text(const Snapshot &s, bool valid, char *out, std::size_t cap) noexcept
{
  if (cap == 0)
  {
    return;
  }
  if (!valid)
  {
    std::snprintf(out, cap, "Moduł TF-Bus: uruchamia się");
    return;
  }
  int n = std::snprintf(out, cap, "Moduł TF-Bus: %s, SN %lu", module_name(s.module),
                        static_cast<unsigned long>(s.serial));
  if (n < 0 || static_cast<std::size_t>(n) >= cap)
  {
    return;
  }
  const int l = link_line(s, out + n, cap - static_cast<std::size_t>(n));
  if (l < 0 || static_cast<std::size_t>(n + l) >= cap || !s.sp.present)
  {
    return;
  }
  n += l;
  char page[8];
  if (s.sp.shown_page == 0)
  {
    std::snprintf(page, sizeof page, "żadna");
  }
  else
  {
    std::snprintf(page, sizeof page, "%u", static_cast<unsigned>(s.sp.shown_page));
  }
  std::snprintf(out + n, cap - static_cast<std::size_t>(n), "\nKonfiguracja z CLU: %s, strona %s",
                s.sp.config_received ? "otrzymana" : "brak", page);
}

// API name and Polish fault text of one start error.
struct StartErrorText
{
  StartError e;
  const char *name;
  const char *fault;
};
constexpr StartErrorText kStartErrors[] = {
    {StartError::HoldFailed, "hold_failed", "TF-Bus: moduł nie wystartował (linia nie przełączona na odbiór)"},
    {StartError::Disabled, "disabled", "TF-Bus: moduł nie wystartował (wyłączony po serii awarii)"},
    {StartError::NoMemory, "no_memory", "TF-Bus: moduł nie wystartował (brak pamięci)"},
    {StartError::TaskFailed, "task_failed", "TF-Bus: moduł nie wystartował (nie utworzono zadania)"},
    {StartError::StatusNoMemory, "status_no_memory", "TF-Bus: brak pamięci na stan modułu"},
};

// The table row of `e`; nullptr for None and unknown values.
const StartErrorText *start_error_row(StartError e) noexcept
{
  for (const StartErrorText &row : kStartErrors)
  {
    if (row.e == e)
    {
      return &row;
    }
  }
  return nullptr;
}

// "none" for None, "?" for a value outside the table.
const char *start_error_name(StartError e) noexcept
{
  if (e == StartError::None)
  {
    return "none";
  }
  const StartErrorText *row = start_error_row(e);
  return row != nullptr ? row->name : "?";
}

// nullptr for None (and an unknown value).
const char *start_error_fault(StartError e) noexcept
{
  const StartErrorText *row = start_error_row(e);
  return row != nullptr ? row->fault : nullptr;
}

// Three keys; the anomaly list holds one entry.
void not_started_json(StartError e, JsonObject out) noexcept
{
  out["uart"] = "not_started";
  out["start_error"] = start_error_name(e);
  out["anomalies"].to<JsonArray>().add("not_started");
}

}  // namespace tfbus::status
