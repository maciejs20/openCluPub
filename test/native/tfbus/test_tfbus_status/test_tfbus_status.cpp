// Native tests of lib/tfbus/tfbus_status: the module type mapping (identity, names, keys, unknown value, transmit
// rule per type), the loop decisions (address events, wait), and the status snapshot (mode, every anomaly at its
// limit, names, last frame hex, the GET /api/tfbus and /api/status JSON).
// Run: bash .claude/skills/openclu-coding/test.sh test_tfbus_status
#include <unity.h>

#include <ArduinoJson.h>

#include <cstdlib>
#include <cstring>

#include "tfbus_module_type.h"
#include "tfbus_snapshot.h"
#include "tfbus_watch.h"

using namespace tfbus;

// No shared state: every test builds its own snapshot.
void setUp() {}
// Nothing to clean up.
void tearDown() {}

namespace
{

// Each type maps to its identity (flavor and hwType of tfbus_identity.h), its OM name and its settings text.
void test_module_types()
{
  TEST_ASSERT_TRUE(&status::identity_of(settings::TfbusModule::SmartPanel) == &link::kIdentitySmartPanel);
  TEST_ASSERT_TRUE(&status::identity_of(settings::TfbusModule::Io8) == &link::kIdentityIo8);
  TEST_ASSERT_TRUE(&status::identity_of(settings::TfbusModule::DinMini) == &link::kIdentityMini);
  TEST_ASSERT_EQUAL_STRING("SMART_PANEL_FM_4", status::module_name(settings::TfbusModule::SmartPanel));
  TEST_ASSERT_EQUAL_STRING("IO_MODULE_DIN_8", status::module_name(settings::TfbusModule::Io8));
  TEST_ASSERT_EQUAL_STRING("DIGITAL_INPUT_MINI_FM", status::module_name(settings::TfbusModule::DinMini));
  TEST_ASSERT_EQUAL_STRING("smartpanel", status::module_key(settings::TfbusModule::SmartPanel));
  TEST_ASSERT_EQUAL_STRING("io_din8", status::module_key(settings::TfbusModule::Io8));
  TEST_ASSERT_EQUAL_STRING("din_mini", status::module_key(settings::TfbusModule::DinMini));
}

// A value outside the enum: SmartPanel identity, "?" names.
void test_unknown_type()
{
  const auto bad = static_cast<settings::TfbusModule>(9);
  TEST_ASSERT_TRUE(&status::identity_of(bad) == &link::kIdentitySmartPanel);
  TEST_ASSERT_EQUAL_STRING("?", status::module_name(bad));
  TEST_ASSERT_EQUAL_STRING("?", status::module_key(bad));
}

// Transmit rule: a type transmits only when its own model is in the image; every type with each single model set,
// none with no model, and a value outside the enum never.
void test_transmits_per_type()
{
  using settings::TfbusModule;
  const settings::TfbusChoices none{};
  const settings::TfbusChoices sp{false, false, true};
  const settings::TfbusChoices io8{true, false, false};
  const settings::TfbusChoices mini{false, true, false};
  TEST_ASSERT_FALSE(status::transmits(TfbusModule::SmartPanel, none));
  TEST_ASSERT_FALSE(status::transmits(TfbusModule::Io8, none));
  TEST_ASSERT_FALSE(status::transmits(TfbusModule::DinMini, none));
  TEST_ASSERT_TRUE(status::transmits(TfbusModule::SmartPanel, sp));
  TEST_ASSERT_FALSE(status::transmits(TfbusModule::Io8, sp));
  TEST_ASSERT_FALSE(status::transmits(TfbusModule::DinMini, sp));
  TEST_ASSERT_TRUE(status::transmits(TfbusModule::Io8, io8));
  TEST_ASSERT_FALSE(status::transmits(TfbusModule::SmartPanel, io8));
  TEST_ASSERT_TRUE(status::transmits(TfbusModule::DinMini, mini));
  TEST_ASSERT_FALSE(status::transmits(TfbusModule::Io8, mini));
  const settings::TfbusChoices all{true, true, true};
  TEST_ASSERT_FALSE(status::transmits(static_cast<TfbusModule>(9), all));
}

// The RS485-CAN tfbus image (MINI offered, no model built): every type listens, so its mode stays "listen".
void test_rs485can_stays_listen()
{
  const settings::TfbusChoices built{};
  const bool tx = status::transmits(settings::TfbusModule::DinMini, built);
  TEST_ASSERT_EQUAL(status::Mode::Listen, status::mode_of(tx, 0xFF));
  TEST_ASSERT_EQUAL(status::Mode::Listen, status::mode_of(tx, 23));
}

// Address events: unchanged, addressed, changed, lost.
void test_address_event()
{
  TEST_ASSERT_EQUAL(status::AddressEvent::None, status::address_event(0xFF, 0xFF));
  TEST_ASSERT_EQUAL(status::AddressEvent::None, status::address_event(9, 9));
  TEST_ASSERT_EQUAL(status::AddressEvent::Addressed, status::address_event(0xFF, 9));
  TEST_ASSERT_EQUAL(status::AddressEvent::Changed, status::address_event(9, 23));
  TEST_ASSERT_EQUAL(status::AddressEvent::Lost, status::address_event(9, 0xFF));
}

// Wait: the deadline below the limit, the limit otherwise (also for "never").
void test_wait_ms()
{
  TEST_ASSERT_EQUAL_UINT32(0, status::wait_ms(0, 100));
  TEST_ASSERT_EQUAL_UINT32(57, status::wait_ms(57, 100));
  TEST_ASSERT_EQUAL_UINT32(100, status::wait_ms(100, 100));
  TEST_ASSERT_EQUAL_UINT32(100, status::wait_ms(UINT32_MAX, 100));
}

// The dashboard limits of openClu (app_config.h).
status::Limits limits()
{
  status::Limits l;
  l.clu_silence_ms = 5000;
  l.xor_rising_ms = 60000;
  l.latency_us = 15000;
  l.rise_window_ms = 60000;
  return l;
}

// The limit-th zero wait in a row becomes one tick; a non-zero wait resets the run.
void test_limit_zero_waits()
{
  uint8_t run = 0;
  TEST_ASSERT_EQUAL_UINT32(0, status::limit_zero_waits(0, run, 4));
  TEST_ASSERT_EQUAL_UINT32(0, status::limit_zero_waits(0, run, 4));
  TEST_ASSERT_EQUAL_UINT32(0, status::limit_zero_waits(0, run, 4));
  TEST_ASSERT_EQUAL_UINT32(1, status::limit_zero_waits(0, run, 4));
  TEST_ASSERT_EQUAL_UINT8(0, run);
  TEST_ASSERT_EQUAL_UINT32(0, status::limit_zero_waits(0, run, 4));
  TEST_ASSERT_EQUAL_UINT32(30, status::limit_zero_waits(30, run, 4));
  TEST_ASSERT_EQUAL_UINT8(0, run);
}

// One rising-counter anomaly: off, on when its counter rises, on just inside the window, off at its end.
void check_rise(uint32_t stats::Counters::*counter, uint16_t bit, const char *name)
{
  status::RiseTracker t;
  status::Snapshot s;
  stats::Counters c;
  t.update(c, 1000);
  s.rises = t.rises();
  s.taken_ms = 1000;
  TEST_ASSERT_EQUAL_UINT16(0, status::anomalies(s, limits()));
  c.*counter = 1;
  t.update(c, 2000);
  t.update(c, 3000);
  s.rises = t.rises();
  s.taken_ms = 2000 + 59999;
  TEST_ASSERT_EQUAL_UINT16(bit, status::anomalies(s, limits()));
  s.taken_ms = 2000 + 60000;
  TEST_ASSERT_EQUAL_UINT16(0, status::anomalies(s, limits()));
  TEST_ASSERT_EQUAL_STRING(name, status::anomaly_name(bit));
}

// Late replies rising give replies_late, cleared after the window.
void test_replies_late_anomaly()
{
  check_rise(&stats::Counters::replies_late, status::kAnomalyRepliesLate, "replies_late");
}

// Stale requests rising give stale_requests, cleared after the window.
void test_stale_requests_anomaly()
{
  check_rise(&stats::Counters::stale_requests, status::kAnomalyStaleRequests, "stale_requests");
}

// Line errors rising give line_errors, cleared after the window.
void test_line_errors_anomaly()
{
  check_rise(&stats::Counters::line_errors, status::kAnomalyLineErrors, "line_errors");
}

// FIFO overflows rising give fifo_overflows, cleared after the window.
void test_fifo_overflows_anomaly()
{
  check_rise(&stats::Counters::fifo_overflows, status::kAnomalyFifoOverflows, "fifo_overflows");
}

// The latency of a reply refused for the closed window reaches the histogram and raises latency_high.
void test_refused_reply_latency()
{
  stats::Latency lat;
  const tfbus::guard::Verdict v = tfbus::guard::Verdict::OutsideWindow;
  if (tfbus::guard::latency_counts(tfbus::guard::Reason::Reply, v))
  {
    lat.add(16000);
  }
  status::Snapshot s;
  s.latency = lat.summary();
  TEST_ASSERT_EQUAL_UINT32(1, s.latency.count);
  TEST_ASSERT_EQUAL_UINT16(status::kAnomalyLatencyHigh, status::anomalies(s, limits()));
}

// Mode: listen without transmitting, else by the address.
void test_mode_of()
{
  TEST_ASSERT_EQUAL(status::Mode::Listen, status::mode_of(false, 9));
  TEST_ASSERT_EQUAL(status::Mode::Unaddressed, status::mode_of(true, 0xFF));
  TEST_ASSERT_EQUAL(status::Mode::Addressed, status::mode_of(true, 9));
}

// SmartPanel NO CLU: the mode no_clu while transmitting (also with an address); listen wins without transmitting.
void test_mode_no_clu()
{
  TEST_ASSERT_EQUAL(status::Mode::NoClu, status::mode_of(true, 0xFF, true));
  TEST_ASSERT_EQUAL(status::Mode::NoClu, status::mode_of(true, 5, true));
  TEST_ASSERT_EQUAL(status::Mode::Listen, status::mode_of(false, 5, true));
  TEST_ASSERT_EQUAL(status::Mode::Addressed, status::mode_of(true, 5, false));
  TEST_ASSERT_EQUAL_STRING("no_clu", status::mode_name(status::Mode::NoClu));
}

// A fresh snapshot in listen mode has no anomaly.
void test_no_anomaly()
{
  const status::Snapshot s;
  TEST_ASSERT_EQUAL_UINT8(0, status::anomalies(s, limits()));
}

// Every anomaly at its limit: UART failed; model without memory; no CLU at 5000 ms not yet, 5001 ms and never yes
// (addressed only); an address loss; an XOR error 59 999 ms old yes, 60 000 ms no; the guard; latency 14 999 no,
// 15 000 yes.
void test_anomalies_at_limits()
{
  status::Snapshot s;
  s.uart = status::UartState::Failed;
  TEST_ASSERT_EQUAL_UINT8(status::kAnomalyUartFailed, status::anomalies(s, limits()));
  s.uart = status::UartState::NoMemory;
  TEST_ASSERT_EQUAL_UINT8(status::kAnomalyNoMemory, status::anomalies(s, limits()));
  s = status::Snapshot{};
  s.mode = status::Mode::Addressed;
  s.contact_age_ms = 5000;
  TEST_ASSERT_EQUAL_UINT8(0, status::anomalies(s, limits()));
  s.contact_age_ms = 5001;
  TEST_ASSERT_EQUAL_UINT8(status::kAnomalyNoClu, status::anomalies(s, limits()));
  s.contact_age_ms = status::kNever;
  TEST_ASSERT_EQUAL_UINT8(status::kAnomalyNoClu, status::anomalies(s, limits()));
  s.mode = status::Mode::Listen;
  TEST_ASSERT_EQUAL_UINT8(0, status::anomalies(s, limits()));
  s.address_losses = 1;
  TEST_ASSERT_EQUAL_UINT8(status::kAnomalyAddressLost, status::anomalies(s, limits()));
  s = status::Snapshot{};
  s.taken_ms = 100000;
  s.xor_rise_ms = 40001;
  TEST_ASSERT_EQUAL_UINT8(status::kAnomalyXorRising, status::anomalies(s, limits()));
  s.xor_rise_ms = 40000;
  TEST_ASSERT_EQUAL_UINT8(0, status::anomalies(s, limits()));
  s = status::Snapshot{};
  s.tripped = true;
  TEST_ASSERT_EQUAL_UINT8(status::kAnomalyGuardTripped, status::anomalies(s, limits()));
  s = status::Snapshot{};
  s.latency.count = 1;
  s.latency.max_us = 14999;
  TEST_ASSERT_EQUAL_UINT8(0, status::anomalies(s, limits()));
  s.latency.max_us = 15000;
  TEST_ASSERT_EQUAL_UINT8(status::kAnomalyLatencyHigh, status::anomalies(s, limits()));
  // Broadcast replies (FORCEASK collision) are no anomaly.
  s = status::Snapshot{};
  s.counters.broadcast_replies = 5;
  TEST_ASSERT_EQUAL_UINT8(0, status::anomalies(s, limits()));
}

// Names of the modes, UART states and anomalies, "?" outside.
void test_names()
{
  TEST_ASSERT_EQUAL_STRING("listen", status::mode_name(status::Mode::Listen));
  TEST_ASSERT_EQUAL_STRING("unaddressed", status::mode_name(status::Mode::Unaddressed));
  TEST_ASSERT_EQUAL_STRING("addressed", status::mode_name(status::Mode::Addressed));
  TEST_ASSERT_EQUAL_STRING("?", status::mode_name(static_cast<status::Mode>(7)));
  TEST_ASSERT_EQUAL_STRING("starting", status::uart_name(status::UartState::Starting));
  TEST_ASSERT_EQUAL_STRING("up", status::uart_name(status::UartState::Up));
  TEST_ASSERT_EQUAL_STRING("failed", status::uart_name(status::UartState::Failed));
  TEST_ASSERT_EQUAL_STRING("no_memory", status::uart_name(status::UartState::NoMemory));
  TEST_ASSERT_EQUAL_STRING("?", status::uart_name(static_cast<status::UartState>(7)));
  TEST_ASSERT_EQUAL_STRING("uart_failed", status::anomaly_name(status::kAnomalyUartFailed));
  TEST_ASSERT_EQUAL_STRING("no_clu", status::anomaly_name(status::kAnomalyNoClu));
  TEST_ASSERT_EQUAL_STRING("address_lost", status::anomaly_name(status::kAnomalyAddressLost));
  TEST_ASSERT_EQUAL_STRING("xor_rising", status::anomaly_name(status::kAnomalyXorRising));
  TEST_ASSERT_EQUAL_STRING("guard_tripped", status::anomaly_name(status::kAnomalyGuardTripped));
  TEST_ASSERT_EQUAL_STRING("latency_high", status::anomaly_name(status::kAnomalyLatencyHigh));
  TEST_ASSERT_EQUAL_STRING("no_memory", status::anomaly_name(status::kAnomalyNoMemory));
  TEST_ASSERT_EQUAL_STRING("?", status::anomaly_name(0));
  TEST_ASSERT_EQUAL_STRING("?", status::anomaly_name(status::kAnomalyNoClu | status::kAnomalyUartFailed));
}

// Hex of the last frame: upper case, no separators; empty; a length above 32 clipped.
void test_frame_hex()
{
  status::Snapshot s;
  char hex[65];
  status::frame_hex(s, hex);
  TEST_ASSERT_EQUAL_STRING("", hex);
  const uint8_t v1[] = {0xAA, 0x0B, 0x04, 0xA5};
  std::memcpy(s.last_frame, v1, sizeof v1);
  s.last_frame_len = 4;
  status::frame_hex(s, hex);
  TEST_ASSERT_EQUAL_STRING("AA0B04A5", hex);
  s.last_frame_len = 40;
  status::frame_hex(s, hex);
  TEST_ASSERT_EQUAL_UINT32(64, std::strlen(hex));
}

// A snapshot of the RS485-CAN tfbus image after some traffic.
status::Snapshot sample()
{
  status::Snapshot s;
  s.uart = status::UartState::Up;
  s.module = settings::TfbusModule::DinMini;
  s.serial = 0x2246A9C0u;
  s.baud = 115200;
  s.counters.frames_received = 120;
  s.counters.xor_errors = 2;
  s.latency.count = 3;
  s.latency.min_us = 300;
  s.latency.avg_us = 350;
  s.latency.max_us = 430;
  s.latency.p999_us = 450;
  s.loop_busy_max_us = 9000;
  const uint8_t v1[] = {0xAA, 0x0B, 0x04, 0xA5};
  std::memcpy(s.last_frame, v1, sizeof v1);
  s.last_frame_len = 4;
  s.last_frame_ms = 9900;
  s.taken_ms = 10000;
  return s;
}

// SmartPanel anomalies: mode no_clu gives no_clu (whatever the contact age); the configuration wait over without a
// configuration gives config_missing, not before the wait ended, not with the configuration, not for another type.
void test_smartpanel_anomalies()
{
  status::Snapshot s;
  s.mode = status::Mode::NoClu;
  s.contact_age_ms = 10;
  TEST_ASSERT_EQUAL_UINT16(status::kAnomalyNoClu, status::anomalies(s, limits()));
  s = status::Snapshot{};
  s.mode = status::Mode::Unaddressed;
  s.sp.present = true;
  TEST_ASSERT_EQUAL_UINT16(0, status::anomalies(s, limits()));
  s.sp.config_wait_over = true;
  TEST_ASSERT_EQUAL_UINT16(status::kAnomalyConfigMissing, status::anomalies(s, limits()));
  s.sp.config_received = true;
  TEST_ASSERT_EQUAL_UINT16(0, status::anomalies(s, limits()));
  s.sp.config_received = false;
  s.sp.present = false;
  TEST_ASSERT_EQUAL_UINT16(0, status::anomalies(s, limits()));
  TEST_ASSERT_EQUAL_STRING("config_missing", status::anomaly_name(status::kAnomalyConfigMissing));
}

// GET /api/tfbus smartpanel object with every field; absent for another type; /api/status adds config_received and
// page only for the SmartPanel.
void test_smartpanel_json()
{
  status::Snapshot s = sample();
  s.module = settings::TfbusModule::SmartPanel;
  JsonDocument none;
  status::to_json(s, limits(), none.to<JsonObject>());
  TEST_ASSERT_TRUE(none["smartpanel"].isNull());
  JsonDocument sum0;
  status::summary_json(s, limits(), sum0.to<JsonObject>());
  TEST_ASSERT_TRUE(sum0["config_received"].isNull());
  s.sp.present = true;
  s.sp.no_clu = true;
  s.sp.config_received = true;
  s.sp.config_wait_over = true;
  s.sp.shown_page = 2;
  const uint8_t types[4] = {1, 2, 0, 4};
  std::memcpy(s.sp.page_types, types, sizeof types);
  s.sp.pending_b = true;
  s.sp.output_mask = 0xA0;
  s.sp.main_loop_blocked = true;
  JsonDocument doc;
  status::to_json(s, limits(), doc.to<JsonObject>());
  char out[256];
  serializeJson(doc["smartpanel"], out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("{\"no_clu\":true,\"config_received\":true,\"config_wait_over\":true,\"page\":2,"
                           "\"page_types\":[1,2,0,4],\"pending\":{\"a\":false,\"b\":true,\"c\":false},"
                           "\"output_mask\":160,\"main_loop_blocked\":true,\"input_dropped\":0,"
                           "\"screen_no_snapshot\":false}",
                           out);
  JsonDocument sum;
  status::summary_json(s, limits(), sum.to<JsonObject>());
  TEST_ASSERT_TRUE(sum["config_received"].as<bool>());
  TEST_ASSERT_EQUAL_UINT32(2, sum["page"].as<uint32_t>());
}

// Service screen text: before the first snapshot; a listening MINI without address; a failed UART and a model
// without memory; an addressed SmartPanel with and without configuration and page; NO CLU; a small buffer is cut and
// terminated; cap 0 writes nothing.
void test_service_text()
{
  char out[160];
  status::Snapshot s = sample();
  status::service_text(s, false, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("Moduł TF-Bus: uruchamia się", out);
  status::service_text(s, true, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("Moduł TF-Bus: DIGITAL_INPUT_MINI_FM, SN 575056320\nAdres: brak, tryb: nasłuch", out);
  s.uart = status::UartState::Failed;
  status::service_text(s, true, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("Moduł TF-Bus: DIGITAL_INPUT_MINI_FM, SN 575056320\nUART: nie działa", out);
  s.uart = status::UartState::NoMemory;
  status::service_text(s, true, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("Moduł TF-Bus: DIGITAL_INPUT_MINI_FM, SN 575056320\nUART: brak pamięci na model", out);
  s = sample();
  s.module = settings::TfbusModule::SmartPanel;
  s.serial = 250006139;
  s.mode = status::Mode::Addressed;
  s.address = 5;
  s.sp.present = true;
  status::service_text(s, true, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("Moduł TF-Bus: SMART_PANEL_FM_4, SN 250006139\nAdres: 5, tryb: z adresem\n"
                           "Konfiguracja z CLU: brak, strona żadna",
                           out);
  s.sp.config_received = true;
  s.sp.shown_page = 3;
  status::service_text(s, true, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("Moduł TF-Bus: SMART_PANEL_FM_4, SN 250006139\nAdres: 5, tryb: z adresem\n"
                           "Konfiguracja z CLU: otrzymana, strona 3",
                           out);
  s.address = link::kUnassigned;
  s.mode = status::Mode::Unaddressed;
  status::service_text(s, true, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("Moduł TF-Bus: SMART_PANEL_FM_4, SN 250006139\nAdres: brak, tryb: bez adresu\n"
                           "Konfiguracja z CLU: otrzymana, strona 3",
                           out);
  s.mode = status::Mode::NoClu;
  status::service_text(s, true, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("Moduł TF-Bus: SMART_PANEL_FM_4, SN 250006139\nAdres: brak, tryb: brak CLU (NO CLU)\n"
                           "Konfiguracja z CLU: otrzymana, strona 3",
                           out);
  char small[20];
  status::service_text(s, true, small, sizeof small);
  TEST_ASSERT_EQUAL_STRING("Moduł TF-Bus: SMAR", small);
  char mid[60];
  status::service_text(s, true, mid, sizeof mid);
  TEST_ASSERT_EQUAL_UINT32(59, std::strlen(mid));
  char line2[80];
  status::service_text(s, true, line2, sizeof line2);
  TEST_ASSERT_EQUAL_UINT32(79, std::strlen(line2));
  char keep[4] = {'x', 'y', 'z', 0};
  status::service_text(s, true, keep, 0);
  TEST_ASSERT_EQUAL_STRING("xyz", keep);
  s.mode = static_cast<status::Mode>(9);
  status::service_text(s, true, out, sizeof out);
  TEST_ASSERT_NOT_NULL(std::strstr(out, "tryb: ?"));
}

// The start-up read of the flash copy: not found = none (whatever the length); found with the expected size = stored;
// one byte shorter or longer = another size.
void test_copy_read()
{
  TEST_ASSERT_EQUAL(status::CopyRead::None, status::copy_read(false, 0, 452));
  TEST_ASSERT_EQUAL(status::CopyRead::None, status::copy_read(false, 452, 452));
  TEST_ASSERT_EQUAL(status::CopyRead::Stored, status::copy_read(true, 452, 452));
  TEST_ASSERT_EQUAL(status::CopyRead::WrongSize, status::copy_read(true, 451, 452));
  TEST_ASSERT_EQUAL(status::CopyRead::WrongSize, status::copy_read(true, 453, 452));
  TEST_ASSERT_EQUAL(status::CopyRead::WrongSize, status::copy_read(true, 0, 452));
}

// A failed flash-copy write is the anomaly copy_write_failed (alone); a stored copy is none.
void test_copy_write_failed_anomaly()
{
  status::Snapshot s;
  s.copy.stored = true;
  s.copy.bytes = 452;
  TEST_ASSERT_EQUAL_UINT16(0, status::anomalies(s, limits()));
  s.copy.write_failed = true;
  TEST_ASSERT_EQUAL_UINT16(status::kAnomalyCopyWriteFailed, status::anomalies(s, limits()));
  TEST_ASSERT_EQUAL_STRING("copy_write_failed", status::anomaly_name(status::kAnomalyCopyWriteFailed));
}

// A UART write or flush error gives uart_errors (Z-933, U-09); none gives no anomaly.
void test_uart_errors_anomaly()
{
  status::Snapshot s;
  TEST_ASSERT_EQUAL_UINT16(0, status::anomalies(s, limits()));
  s.counters.uart_errors = 1;
  TEST_ASSERT_EQUAL_UINT16(status::kAnomalyUartErrors, status::anomalies(s, limits()));
  TEST_ASSERT_EQUAL_STRING("uart_errors", status::anomaly_name(status::kAnomalyUartErrors));
}

// The SmartPanel screen anomalies: one dropped input gives input_dropped, a missing snapshot screen_no_snapshot;
// both appear in the smartpanel object.
void test_screen_anomalies()
{
  status::Snapshot s;
  s.sp.present = true;
  TEST_ASSERT_EQUAL_UINT16(0, status::anomalies(s, limits()));
  s.sp.input_dropped = 1;
  TEST_ASSERT_EQUAL_UINT16(status::kAnomalyInputDropped, status::anomalies(s, limits()));
  s.sp.input_dropped = 0;
  s.sp.screen_no_snapshot = true;
  TEST_ASSERT_EQUAL_UINT16(status::kAnomalyScreenNoSnapshot, status::anomalies(s, limits()));
  s.sp.input_dropped = 7;
  TEST_ASSERT_EQUAL_STRING("input_dropped", status::anomaly_name(status::kAnomalyInputDropped));
  TEST_ASSERT_EQUAL_STRING("screen_no_snapshot", status::anomaly_name(status::kAnomalyScreenNoSnapshot));
  JsonDocument doc;
  status::to_json(s, limits(), doc.to<JsonObject>());
  TEST_ASSERT_EQUAL_UINT32(7, doc["smartpanel"]["input_dropped"].as<uint32_t>());
  TEST_ASSERT_TRUE(doc["smartpanel"]["screen_no_snapshot"].as<bool>());
}

// GET /api/tfbus flash_copy: the four store figures as stored; the anomaly listed.
void test_flash_copy_json()
{
  status::Snapshot s = sample();
  s.copy.stored = true;
  s.copy.bytes = 452;
  s.copy.writes = 3;
  s.copy.write_failed = true;
  JsonDocument doc;
  status::to_json(s, limits(), doc.to<JsonObject>());
  char out[160];
  serializeJson(doc["flash_copy"], out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("{\"stored\":true,\"bytes\":452,\"writes\":3,\"write_failed\":true}", out);
  TEST_ASSERT_EQUAL_STRING("copy_write_failed", doc["anomalies"][0].as<const char *>());
}

// GET /api/tfbus: every object with the exact values; no frame and no contact as null; address as null.
void test_full_json()
{
  JsonDocument doc;
  status::to_json(sample(), limits(), doc.to<JsonObject>());
  char out[1024];
  serializeJson(doc, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING(
      "{\"module\":{\"type\":\"din_mini\",\"name\":\"DIGITAL_INPUT_MINI_FM\",\"hw_type\":55,\"fw_type\":2,"
      "\"fw_api_ver\":1,\"fw_ver\":\"1.1.10\",\"sn\":575056320},\"uart\":\"up\","
      "\"link\":{\"mode\":\"listen\",\"address\":null,\"clu_seen_ms\":null,\"baud\":115200,"
      "\"address_losses\":0},"
      "\"counters\":{\"frames_received\":120,\"frames_for_us\":0,\"replies_sent\":0,\"xor_errors\":2,"
      "\"broadcast_replies\":0,\"guard_trips\":0,\"sends_refused\":0,\"fifo_overflows\":0,"
      "\"line_errors\":0,\"resets\":0,\"stale_requests\":0,\"uart_errors\":0,"
      "\"replies_late\":0,\"tx_wait_timeouts\":0},"
      "\"latency_us\":{\"count\":3,\"min\":300,\"avg\":350,\"max\":430,\"p999\":450},\"loop_busy_max_us\":9000,"
      "\"guard\":{\"tripped\":false,\"last_tx_us\":0},"
      "\"last_frame\":{\"hex\":\"AA0B04A5\",\"age_ms\":100},"
      "\"flash_copy\":{\"stored\":false,\"bytes\":0,\"writes\":0,\"write_failed\":false},\"anomalies\":[]}",
      out);
  status::Snapshot none = sample();
  none.last_frame_len = 0;
  none.address = 9;
  none.contact_age_ms = 1200;
  JsonDocument d2;
  status::to_json(none, limits(), d2.to<JsonObject>());
  TEST_ASSERT_TRUE(d2["last_frame"].isNull());
  TEST_ASSERT_EQUAL_UINT32(9, d2["link"]["address"].as<uint32_t>());
  TEST_ASSERT_EQUAL_UINT32(1200, d2["link"]["clu_seen_ms"].as<uint32_t>());
  none.last_frame_len = 4;
  none.last_frame_ms = status::kNever;
  JsonDocument d3;
  status::to_json(none, limits(), d3.to<JsonObject>());
  TEST_ASSERT_TRUE(d3["last_frame"].isNull());
}

// /api/status summary: the exact keys and values, anomalies in the fixed order.
void test_summary_json()
{
  status::Snapshot s = sample();
  s.tripped = true;
  s.uart = status::UartState::Failed;
  JsonDocument doc;
  status::summary_json(s, limits(), doc.to<JsonObject>());
  char out[512];
  serializeJson(doc, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING(
      "{\"type\":\"din_mini\",\"sn\":575056320,\"uart\":\"failed\",\"mode\":\"listen\",\"address\":null,"
      "\"clu_seen_ms\":null,\"frames\":120,\"xor_errors\":2,\"broadcast_replies\":0,\"stale_requests\":0,"
      "\"latency_max_us\":430,\"loop_busy_max_us\":9000,"
      "\"guard_tripped\":true,\"anomalies\":[\"uart_failed\",\"guard_tripped\"]}",
      out);
}

// IO8 state: no "io8" object and no summary fields for another type; with the model the full object, the summary
// fields din/dout/dl_active, and outputs_failed as the anomaly of the same name (bit 16).
void test_io8_json_and_anomaly()
{
  status::Snapshot s = sample();
  JsonDocument none;
  status::to_json(s, limits(), none.to<JsonObject>());
  TEST_ASSERT_TRUE(none["io8"].isNull());
  s.io8.present = true;
  s.io8.inputs = 0x81;
  s.io8.reported = 0x01;
  s.io8.outputs = 0x0F;
  s.io8.dl_active = true;
  s.io8.direct = 0x02;
  s.io8.mains_hz = 50;
  s.io8.output_writes = 7;
  JsonDocument doc;
  status::to_json(s, limits(), doc.to<JsonObject>());
  char out[256];
  serializeJson(doc["io8"], out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("{\"inputs\":129,\"reported\":1,\"outputs\":15,\"dl_active\":true,\"direct\":2,"
                           "\"mains_hz\":50,\"outputs_failed\":false,\"output_writes\":7,\"output_failures\":0}",
                           out);
  JsonDocument sum;
  status::summary_json(s, limits(), sum.to<JsonObject>());
  TEST_ASSERT_EQUAL_UINT8(0x81, sum["din"].as<uint8_t>());
  TEST_ASSERT_EQUAL_UINT8(0x0F, sum["dout"].as<uint8_t>());
  TEST_ASSERT_TRUE(sum["dl_active"].as<bool>());
  TEST_ASSERT_EQUAL_UINT32(0, status::anomalies(s, limits()) & status::kAnomalyOutputsFailed);
  s.io8.outputs_failed = true;
  TEST_ASSERT_EQUAL_UINT32(status::kAnomalyOutputsFailed,
                           status::anomalies(s, limits()) & status::kAnomalyOutputsFailed);
  TEST_ASSERT_EQUAL_STRING("outputs_failed", status::anomaly_name(status::kAnomalyOutputsFailed));
  s.io8.present = false;
  TEST_ASSERT_EQUAL_UINT32(0, status::anomalies(s, limits()) & status::kAnomalyOutputsFailed);
}

// Allocator that grants `left` blocks and then refuses every further one, so a writer runs out of memory at every
// point of its output in turn.
struct LimitedMemory : ArduinoJson::Allocator
{
  int left = 0;

  // A heap block while blocks are left, else nullptr.
  void *allocate(size_t n) override { return left-- > 0 ? std::malloc(n) : nullptr; }
  // Frees a granted block.
  void deallocate(void *p) override { std::free(p); }
  // Grows a granted block while blocks are left, else nullptr.
  void *reallocate(void *p, size_t n) override { return left-- > 0 ? std::realloc(p, n) : nullptr; }
};

// Out of memory at every point, and on a null object: both writers stop writing without failing, and with enough
// blocks the output is complete.
void test_json_without_memory()
{
  status::Snapshot s = sample();
  s.address = 9;
  s.contact_age_ms = 10;
  s.xor_rise_ms = 9999;
  for (int blocks = 0; blocks < 40; ++blocks)
  {
    LimitedMemory mem;
    mem.left = blocks;
    JsonDocument full(&mem);
    status::to_json(s, limits(), full.to<JsonObject>());
    mem.left = blocks;
    JsonDocument sum(&mem);
    status::summary_json(s, limits(), sum.to<JsonObject>());
  }
  LimitedMemory plenty;
  plenty.left = 1000;
  JsonDocument doc(&plenty);
  status::to_json(s, limits(), doc.to<JsonObject>());
  TEST_ASSERT_FALSE(doc.overflowed());
  TEST_ASSERT_EQUAL_STRING("xor_rising", doc["anomalies"][0].as<const char *>());
  status::to_json(sample(), limits(), JsonObject{});
  status::summary_json(sample(), limits(), JsonObject{});
}

}  // namespace

// A6-02: the API name of every start error, "none" and "?" outside the table.
void test_start_error_names()
{
  using status::StartError;
  TEST_ASSERT_EQUAL_STRING("none", status::start_error_name(StartError::None));
  TEST_ASSERT_EQUAL_STRING("hold_failed", status::start_error_name(StartError::HoldFailed));
  TEST_ASSERT_EQUAL_STRING("disabled", status::start_error_name(StartError::Disabled));
  TEST_ASSERT_EQUAL_STRING("no_memory", status::start_error_name(StartError::NoMemory));
  TEST_ASSERT_EQUAL_STRING("task_failed", status::start_error_name(StartError::TaskFailed));
  TEST_ASSERT_EQUAL_STRING("status_no_memory", status::start_error_name(StartError::StatusNoMemory));
  TEST_ASSERT_EQUAL_STRING("?", status::start_error_name(static_cast<StartError>(99)));
}

// A6-02: the health reason of each start error; none for None or an unknown value.
void test_start_error_faults()
{
  using status::StartError;
  TEST_ASSERT_NULL(status::start_error_fault(StartError::None));
  TEST_ASSERT_NULL(status::start_error_fault(static_cast<StartError>(99)));
  TEST_ASSERT_EQUAL_STRING("TF-Bus: moduł nie wystartował (linia nie przełączona na odbiór)",
                           status::start_error_fault(StartError::HoldFailed));
  TEST_ASSERT_EQUAL_STRING("TF-Bus: moduł nie wystartował (wyłączony po serii awarii)",
                           status::start_error_fault(StartError::Disabled));
  TEST_ASSERT_EQUAL_STRING("TF-Bus: moduł nie wystartował (brak pamięci)",
                           status::start_error_fault(StartError::NoMemory));
  TEST_ASSERT_EQUAL_STRING("TF-Bus: moduł nie wystartował (nie utworzono zadania)",
                           status::start_error_fault(StartError::TaskFailed));
  TEST_ASSERT_EQUAL_STRING("TF-Bus: brak pamięci na stan modułu",
                           status::start_error_fault(StartError::StatusNoMemory));
}

// A6-02: the whole status object of a module that never started.
void test_not_started_json()
{
  JsonDocument doc;
  status::not_started_json(status::StartError::NoMemory, doc.to<JsonObject>());
  char out[128];
  serializeJson(doc, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("{\"uart\":\"not_started\",\"start_error\":\"no_memory\","
                           "\"anomalies\":[\"not_started\"]}",
                           out);
}

// Runs every test of the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_module_types);
  RUN_TEST(test_unknown_type);
  RUN_TEST(test_transmits_per_type);
  RUN_TEST(test_rs485can_stays_listen);
  RUN_TEST(test_address_event);
  RUN_TEST(test_wait_ms);
  RUN_TEST(test_limit_zero_waits);
  RUN_TEST(test_replies_late_anomaly);
  RUN_TEST(test_stale_requests_anomaly);
  RUN_TEST(test_line_errors_anomaly);
  RUN_TEST(test_fifo_overflows_anomaly);
  RUN_TEST(test_refused_reply_latency);
  RUN_TEST(test_mode_of);
  RUN_TEST(test_mode_no_clu);
  RUN_TEST(test_no_anomaly);
  RUN_TEST(test_anomalies_at_limits);
  RUN_TEST(test_names);
  RUN_TEST(test_frame_hex);
  RUN_TEST(test_full_json);
  RUN_TEST(test_copy_read);
  RUN_TEST(test_copy_write_failed_anomaly);
  RUN_TEST(test_screen_anomalies);
  RUN_TEST(test_uart_errors_anomaly);
  RUN_TEST(test_flash_copy_json);
  RUN_TEST(test_smartpanel_anomalies);
  RUN_TEST(test_smartpanel_json);
  RUN_TEST(test_service_text);
  RUN_TEST(test_summary_json);
  RUN_TEST(test_json_without_memory);
  RUN_TEST(test_start_error_names);
  RUN_TEST(test_start_error_faults);
  RUN_TEST(test_not_started_json);
  RUN_TEST(test_io8_json_and_anomaly);
  return UNITY_END();
}
