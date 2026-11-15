// Grenton screens (lib/ui/grenton_screen): status screen lines, the Secret Key only in the factory
// phase, the irregularity count that mirrors the dashboard list (web/js/status.js grentonIssues),
// and the snapshot acceptance after a lock timeout.
// Run: bash .claude/skills/openclu-coding/test.sh test_grenton_screen

#include <unity.h>

#include <string>

#include "status_view.h"

using grenton_screen::StatusInput;
using grenton_screen::StatusLines;

namespace
{

// A healthy module in the project phase: nothing for the dashboard to list.
StatusInput healthy()
{
  StatusInput in;
  in.running = true;
  in.workspace = true;
  in.factory = true;
  in.enabled = true;
  in.project_key_set = true;
  in.files = true;
  in.devices = true;
  in.udp = true;
  in.tftp_listen = true;
  in.lua_loaded = true;
  in.phase = "project";
  in.ip = "192.168.1.50";
  in.sn = 100000002;
  in.lua = "wczytana";
  in.lua_req = "";
  in.secret_key = "Ab3$efgh";
  return in;
}

} // namespace

// Unity hook before each test; nothing to prepare.
void setUp() {}
// Unity hook after each test; nothing to clean.
void tearDown() {}

// A healthy module has no irregularity and its lines show the phase, address, SN and Lua state.
void test_healthy_project_lines()
{
  StatusLines out;
  grenton_screen::format_status(healthy(), out);
  TEST_ASSERT_EQUAL_INT(0, grenton_screen::issue_count(healthy()));
  TEST_ASSERT_EQUAL_STRING("Faza: projektu", out.phase);
  TEST_ASSERT_EQUAL_STRING("IP: 192.168.1.50", out.ip);
  TEST_ASSERT_EQUAL_STRING("SN: 100000002", out.sn);
  TEST_ASSERT_EQUAL_STRING("", out.secret);
  TEST_ASSERT_EQUAL_STRING("Lua: wczytana", out.lua);
  TEST_ASSERT_EQUAL_STRING("Nieprawidłowości: brak", out.issues);
}

// The Secret Key is shown only in the factory phase; an empty one is reported as not set.
void test_secret_key_only_in_factory_phase()
{
  StatusInput in = healthy();
  in.phase = "factory";
  in.project_key_set = false;
  StatusLines out;
  grenton_screen::format_status(in, out);
  TEST_ASSERT_EQUAL_STRING("Faza: fabryczna", out.phase);
  TEST_ASSERT_EQUAL_STRING("Secret Key: Ab3$efgh", out.secret);
  in.secret_key = "";
  grenton_screen::format_status(in, out);
  TEST_ASSERT_EQUAL_STRING("Secret Key: nie ustawiony", out.secret);
  in.phase = "off";
  grenton_screen::format_status(in, out);
  TEST_ASSERT_EQUAL_STRING("Faza: wyłączona", out.phase);
  TEST_ASSERT_EQUAL_STRING("", out.secret);
  TEST_ASSERT_TRUE(grenton_screen::shows_secret_key("factory"));
  TEST_ASSERT_FALSE(grenton_screen::shows_secret_key("project"));
  TEST_ASSERT_FALSE(grenton_screen::shows_secret_key(nullptr));
}

// Missing address and SN are "brak", not empty; a module that does not run says so.
void test_missing_values_and_not_running()
{
  StatusInput in = healthy();
  in.ip = "0.0.0.0";
  in.sn = 0;
  in.lua = nullptr;
  StatusLines out;
  grenton_screen::format_status(in, out);
  TEST_ASSERT_EQUAL_STRING("IP: brak", out.ip);
  TEST_ASSERT_EQUAL_STRING("SN: brak", out.sn);
  TEST_ASSERT_EQUAL_STRING("Lua: brak danych", out.lua);
  StatusInput off;
  grenton_screen::format_status(off, out);
  TEST_ASSERT_EQUAL_STRING("Emulacja CLU nie działa", out.phase);
  TEST_ASSERT_EQUAL_INT(1, grenton_screen::issue_count(off));
  TEST_ASSERT_EQUAL_STRING("Nieprawidłowości: 1 – szczegóły na pulpicie WWW", out.issues);
}

// A Lua text cut at the line size never ends in half a UTF-8 character: 95 bytes of the line hold "Lua: " and 45
// two-byte letters; the 46th would need bytes 95 and 96 and is dropped whole.
void test_lua_line_cut_on_utf8_boundary()
{
  StatusInput in = healthy();
  std::string lua;
  for (int i = 0; i < 60; ++i)
  {
    lua += "\xc5\x82"; // U+0142
  }
  in.lua = lua.c_str();
  StatusLines out;
  grenton_screen::format_status(in, out);
  std::string want = "Lua: ";
  for (int i = 0; i < 45; ++i)
  {
    want += "\xc5\x82";
  }
  TEST_ASSERT_EQUAL_STRING(want.c_str(), out.lua);
}

// Every condition of grentonIssues counts once.
void test_each_condition_counts_once()
{
  struct Case
  {
    void (*apply)(StatusInput &);
  };
  const Case cases[] = {
      {[](StatusInput &in) { in.workspace = false; in.udp = false; }}, // listening is checked only with a workspace
      {[](StatusInput &in) { in.factory = false; }},
      {[](StatusInput &in) { in.files = false; }},
      {[](StatusInput &in) { in.fs_formatted = true; }},
      {[](StatusInput &in) { in.devices = false; }},
      {[](StatusInput &in) { in.tftp_listen = false; }},
      {[](StatusInput &in) { in.lua_loaded = false; }},
      {[](StatusInput &in) { in.lua = "zaślepki: 3"; }},
      {[](StatusInput &in) { in.events_dropped = 2; }},
      {[](StatusInput &in) { in.tree_name_issues = 1; }},
      {[](StatusInput &in) { in.telnet_dropped = 1; }},
      {[](StatusInput &in) { in.lua_heap_denied = 1; }},
      {[](StatusInput &in) { in.lua_heap_failed = 3; }},
      {[](StatusInput &in) { in.psram_low = true; }},
      {[](StatusInput &in) { in.lua_req = "brak obiektu"; }},
      {[](StatusInput &in) { in.remote_too_long = 1; }},
      {[](StatusInput &in) { in.ip_mismatch = true; }},
      {[](StatusInput &in) { in.om_ip_result = 4; }},
      {[](StatusInput &in) { in.ip_mismatch_reason = 2; }},
      {[](StatusInput &in) { in.ip_config_error = 1; }},
      {[](StatusInput &in) { in.om_ip_result = 5; }},
      {[](StatusInput &in) { in.devices_file_rejected = true; }},
      {[](StatusInput &in) { in.devices_file_read_error = true; }},
      {[](StatusInput &in) { in.sensors_dropped = true; }},
      {[](StatusInput &in) { in.outputs_refresh_skipped = true; }},
      {[](StatusInput &in) { in.object_alloc_failed = true; }},
      {[](StatusInput &in) { in.lua_emergency = true; }},
      {[](StatusInput &in) { in.lua = "wczytana, moduły spoza listy 2"; }},
      {[](StatusInput &in) { in.gate_tcp_map_failed = true; }},
      {[](StatusInput &in) { in.static_engine = true; in.script_load_error = true; }},
      {[](StatusInput &in) { in.static_engine = true; in.script_anomalies = true; }},
      {[](StatusInput &in) { in.static_engine = true; in.script_text_cut = true; }},
      {[](StatusInput &in) { in.static_engine = true; in.script_action_errors = true; }},
      {[](StatusInput &in) { in.events_no_memory = true; }},
      {[](StatusInput &in) { in.lua_slice_timeouts = true; }},
      {[](StatusInput &in) { in.lua_host_errors = true; }},
      {[](StatusInput &in) { in.lua_error = true; }},
      {[](StatusInput &in) { in.file_buffer_no_memory = true; }},
      {[](StatusInput &in) { in.frame_no_memory = true; }},
      {[](StatusInput &in) { in.pool_full = true; }},
      {[](StatusInput &in) { in.freedraw_overflow = true; }},
      {[](StatusInput &in) { in.key_store_failed = true; }},
      {[](StatusInput &in) { in.client_reports_cloud = true; }},
      {[](StatusInput &in) { in.client_reports_dropped = true; }},
      {[](StatusInput &in) { in.therm_no_scheduler = true; }},
      {[](StatusInput &in) { in.storage_load_failed = true; }},
      {[](StatusInput &in) { in.object_settings_failed = true; }},
      {[](StatusInput &in) { in.frames_refused = true; }},
      {[](StatusInput &in) { in.req_queue_full = true; }},
      {[](StatusInput &in) { in.storage_save_failed = true; }},
      {[](StatusInput &in) { in.smartpanel_input_dropped = true; }},
      {[](StatusInput &in) { in.smartpanel_key_undelivered = true; }},
      {[](StatusInput &in) { in.smartpanel_key_handler_errors = true; }},
      {[](StatusInput &in) { in.smartpanel_key_remote_failed = true; }},
      {[](StatusInput &in) { in.smartpanel_therm_ids_refused = true; }},
      {[](StatusInput &in) { in.smartpanel_therm_req_dropped = true; }},
      {[](StatusInput &in) { in.value_ports_no_data = true; }},
      {[](StatusInput &in) { in.tcp_not_listening = true; }},
      {[](StatusInput &in) { in.tcp_dropped = true; }},
      {[](StatusInput &in) { in.udp_send_failed = true; }},
  };
  for (const Case &c : cases)
  {
    StatusInput in = healthy();
    c.apply(in);
    TEST_ASSERT_EQUAL_INT(1, grenton_screen::issue_count(in));
  }
}

// Disabled integration is one entry and hides the missing project key; values outside the listed
// result codes do not count; stub and not-loaded Lua are one entry together.
void test_count_edges()
{
  StatusInput in = healthy();
  in.enabled = false;
  in.project_key_set = false;
  TEST_ASSERT_EQUAL_INT(1, grenton_screen::issue_count(in));
  in = healthy();
  in.project_key_set = false;
  TEST_ASSERT_EQUAL_INT(1, grenton_screen::issue_count(in));
  in = healthy();
  in.om_ip_result = 0;
  in.ip_mismatch_reason = 3;
  TEST_ASSERT_EQUAL_INT(0, grenton_screen::issue_count(in));
  in.om_ip_result = 0xffu;
  TEST_ASSERT_EQUAL_INT(0, grenton_screen::issue_count(in));
  in.lua_loaded = false;
  in.lua = "zaślepki: 1";
  TEST_ASSERT_EQUAL_INT(1, grenton_screen::issue_count(in));
}

// Entries the dashboard decides together (Z-933, U-05): no factory constants and no Secret Key are one entry; a
// gateway without modules is no entry; the emergency script hides the loaded-script entries; the static-engine
// entries count only on the static engine; stubs and modules outside the list are two entries; "spoza listy 0" none.
void test_count_matches_dashboard_grouping()
{
  StatusInput in = healthy();
  in.factory = false;
  in.enabled = false;
  TEST_ASSERT_EQUAL_INT(1, grenton_screen::issue_count(in));
  in = healthy();
  in.devices = false;
  in.gate_identity = true;
  TEST_ASSERT_EQUAL_INT(0, grenton_screen::issue_count(in));
  in = healthy();
  in.lua_emergency = true;
  in.lua = "zaślepki: 1, moduły spoza listy 3";
  TEST_ASSERT_EQUAL_INT(1, grenton_screen::issue_count(in));
  in.lua_emergency = false;
  TEST_ASSERT_EQUAL_INT(2, grenton_screen::issue_count(in));
  in.lua = "wczytana, moduły spoza listy 0";
  TEST_ASSERT_EQUAL_INT(0, grenton_screen::issue_count(in));
  in = healthy();
  in.script_load_error = true;
  in.script_anomalies = true;
  in.script_text_cut = true;
  in.script_action_errors = true;
  TEST_ASSERT_EQUAL_INT(0, grenton_screen::issue_count(in));
  in.static_engine = true;
  TEST_ASSERT_EQUAL_INT(4, grenton_screen::issue_count(in));
}

// A not-running copy after a running one is a lock timeout and is skipped; otherwise accepted.
void test_accept_snapshot()
{
  TEST_ASSERT_FALSE(grenton_screen::accept_snapshot(true, false));
  TEST_ASSERT_TRUE(grenton_screen::accept_snapshot(true, true));
  TEST_ASSERT_TRUE(grenton_screen::accept_snapshot(false, false));
  TEST_ASSERT_TRUE(grenton_screen::accept_snapshot(false, true));
}

// LITE has no Lua: the same line names the project; the default stays "Lua" (Z-902).
void test_static_engine_line_says_project()
{
  grenton_screen::StatusInput in;
  in.running = true;
  in.lua = "wczytany";
  in.static_engine = true;
  grenton_screen::StatusLines out = {};
  grenton_screen::format_status(in, out);
  TEST_ASSERT_EQUAL_STRING("Projekt: wczytany", out.lua);
  in.lua = nullptr;
  grenton_screen::format_status(in, out);
  TEST_ASSERT_EQUAL_STRING("Projekt: brak danych", out.lua);
}

// Runs every test of the suite.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_static_engine_line_says_project);
  RUN_TEST(test_healthy_project_lines);
  RUN_TEST(test_secret_key_only_in_factory_phase);
  RUN_TEST(test_missing_values_and_not_running);
  RUN_TEST(test_each_condition_counts_once);
  RUN_TEST(test_count_edges);
  RUN_TEST(test_count_matches_dashboard_grouping);
  RUN_TEST(test_accept_snapshot);
  RUN_TEST(test_lua_line_cut_on_utf8_boundary);
  return UNITY_END();
}
