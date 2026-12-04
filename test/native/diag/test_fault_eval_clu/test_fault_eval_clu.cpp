// Native tests of the CLU emulation area of the fault evaluation (lib/diag/diag_faults fault_eval_clu.cpp,
// evaluate_clu): every clu.* code on and off with its source, the union with the /health/ready issue, the task that
// does not run, the project state order, the engine and feature gates.
// Run: bash .claude/skills/openclu-coding/test.sh test_fault_eval_clu
#include <unity.h>

#include <functional>
#include <set>
#include <string>
#include <vector>

#include "fault_catalog.h"
#include "fault_eval.h"

using faults::CluEmergency;
using faults::CluInputs;
using grenton::task_loop::ReadyIssue;

namespace
{

// Sink that records "code|source" of every instance and "code+n" of every rest count.
class Collect final : public faults::Sink
{
public:
  std::vector<std::string> got;
  // Records one instance.
  void add(uint8_t code, const char *source) override
  {
    got.push_back(std::string(faults::kFull[code].code) + "|" + source);
  }
  // Records a rest count.
  void more(uint8_t code, uint16_t n) override
  {
    got.push_back(std::string(faults::kFull[code].code) + "+" + std::to_string(n));
  }
};

// A healthy running module of a Lua image with the SmartPanel feature.
CluInputs healthy()
{
  CluInputs c;
  c.present = true;
  c.lua = true;
  c.smartpanel = true;
  return c;
}

// The instances of `c`.
std::vector<std::string> run(const CluInputs &c)
{
  Collect s;
  faults::evaluate_clu(c, s);
  return s.got;
}

// One case: the single instance the setter must give.
struct Case
{
  const char *want;
  std::function<void(CluInputs &)> set;
};

// Every code with the change of a healthy module that turns it on (catalogue order).
const std::vector<Case> &cases()
{
  static const std::vector<Case> k = {
    { "clu.notRunning|clu", [](CluInputs &c) { c.running = false; } },
    { "clu.noMemory|clu", [](CluInputs &c) { c.workspace = false; c.udp = c.tftp_listen = c.tcp_listen = false; } },
    { "clu.noFactory|clu", [](CluInputs &c) { c.factory = false; } },
    { "clu.noSecretKey|clu", [](CluInputs &c) { c.enabled = false; } },
    { "clu.keyDerived|clu", [](CluInputs &c) { c.key_derived = true; } },
    { "clu.noProjectKey|clu", [](CluInputs &c) { c.project_key_set = false; } },
    { "clu.keyStoreFailed|clu", [](CluInputs &c) { c.key_store_failed = true; } },
    { "clu.noModules|clu", [](CluInputs &c) { c.devices = false; } },
    { "clu.devicesRejected|clu", [](CluInputs &c) { c.devices_file_rejected = true; } },
    { "clu.devicesReadError|clu", [](CluInputs &c) { c.devices_file_read_error = true; } },
    { "clu.sensorsDropped|clu", [](CluInputs &c) { c.sensors_dropped = true; } },
    { "clu.bindingsDropped|clu", [](CluInputs &c) { c.bindings_dropped = true; } },
    { "clu.outputsStale|clu", [](CluInputs &c) { c.outputs_refresh_skipped = true; } },
    { "clu.objectNoMemory|clu", [](CluInputs &c) { c.object_alloc_failed = true; } },
    { "clu.objectLimit|LAMP_KITCHEN", [](CluInputs &c) { c.overflow_name = "LAMP_KITCHEN"; } },
    { "clu.notListening|udp1234", [](CluInputs &c) { c.udp = false; } },
    { "clu.tcpClosed|tcp2001", [](CluInputs &c) { c.tcp_listen = false; } },
    { "clu.noProject|clu", [](CluInputs &c) { c.lua_loaded = false; } },
    { "clu.emergency|clu", [](CluInputs &c) { c.emergency = CluEmergency::LoadError; } },
    { "clu.projectReadError|clu", [](CluInputs &c) { c.emergency = CluEmergency::ReadError; } },
    { "clu.stubObjects|clu", [](CluInputs &c) { c.lua_stubs = 1; } },
    { "clu.modulesMissing|clu", [](CluInputs &c) { c.lua_missing_modules = 1; } },
    { "clu.eventsDropped|clu", [](CluInputs &c) { c.events_dropped = true; } },
    { "clu.eventLoop|clu", [](CluInputs &c) { c.event_loop = true; } },
    { "clu.eventNoMemory|lua", [](CluInputs &c) { c.event_no_memory = true; } },
    { "clu.scriptTimeout|lua", [](CluInputs &c) { c.script_timeout = true; } },
    { "clu.luaHostError|lua", [](CluInputs &c) { c.lua_host_error = true; } },
    { "clu.luaError|lua", [](CluInputs &c) { c.lua_error = true; } },
    { "clu.luaNoMemory|lua", [](CluInputs &c) { c.lua_no_memory = true; } },
    { "clu.luaNoPsram|lua", [](CluInputs &c) { c.lua_no_psram = true; } },
    { "clu.treeNames|clu", [](CluInputs &c) { c.tree_names = true; } },
    { "clu.telnetDropped|telnet23", [](CluInputs &c) { c.telnet_dropped = true; } },
    { "clu.fileNoMemory|clu", [](CluInputs &c) { c.file_no_memory = true; } },
    { "clu.frameNoMemory|clu", [](CluInputs &c) { c.frame_no_memory = true; } },
    { "clu.callRejected|clu", [](CluInputs &c) { c.call_rejected = true; } },
    { "clu.poolFull|clu", [](CluInputs &c) { c.pool_full = true; } },
    { "clu.freedrawOverflow|clu", [](CluInputs &c) { c.freedraw_overflow = true; } },
    { "clu.clientReportDropped|clu", [](CluInputs &c) { c.client_report_dropped = true; } },
    { "clu.thermNoScheduler|clu", [](CluInputs &c) { c.therm_no_scheduler = true; } },
    { "clu.storageLoadFailed|clu", [](CluInputs &c) { c.storage_load_failed = true; } },
    { "clu.storageSaveFailed|clu", [](CluInputs &c) { c.storage_save_failed = true; } },
    { "clu.objectSettingsFailed|clu", [](CluInputs &c) { c.object_settings_failed = true; } },
    { "clu.framesRejected|clu", [](CluInputs &c) { c.frames_rejected = true; } },
    { "clu.repliesLost|clu", [](CluInputs &c) { c.replies_lost = true; } },
    { "clu.spTouchLost|smartpanel", [](CluInputs &c) { c.sp_touch_lost = true; } },
    { "clu.spKeyNoScript|smartpanel", [](CluInputs &c) { c.sp_key_no_script = true; } },
    { "clu.spKeyErrors|smartpanel", [](CluInputs &c) { c.sp_key_errors = true; } },
    { "clu.spRemoteFailed|smartpanel", [](CluInputs &c) { c.sp_remote_failed = true; } },
    { "clu.spThermIdsRefused|smartpanel", [](CluInputs &c) { c.sp_therm_ids_refused = true; } },
    { "clu.spThermQueueFull|smartpanel", [](CluInputs &c) { c.sp_therm_queue_full = true; } },
    { "clu.valuePortsNoData|clu", [](CluInputs &c) { c.value_ports_no_data = true; } },
    { "clu.remoteTooLong|clu", [](CluInputs &c) { c.remote_too_long = true; } },
    { "clu.tcpDropped|tcp2001", [](CluInputs &c) { c.tcp_dropped = true; } },
    { "clu.udpSendFailed|udp1234", [](CluInputs &c) { c.udp_send_failed = true; } },
    { "clu.ipMismatch|clu", [](CluInputs &c) { c.ip_mismatch = true; } },
    { "clu.omIpRejected|clu", [](CluInputs &c) { c.om_ip_result = 2; } },
    { "clu.omIpInvalid|clu", [](CluInputs &c) { c.om_ip_result = 3; } },
    { "clu.omIpSaveFailed|clu", [](CluInputs &c) { c.om_ip_result = 4; } },
    { "clu.omIpUnassigned|clu", [](CluInputs &c) { c.om_ip_result = 5; } },
    { "clu.ipWaitTimeout|clu", [](CluInputs &c) { c.ip_mismatch_reason = 1; } },
    { "clu.ipNoLink|clu", [](CluInputs &c) { c.ip_mismatch_reason = 2; } },
    { "clu.portInputOverflow|clu", [](CluInputs &c) { c.port_input_overflow = true; } },
    { "clu.portUpdatesLost|clu", [](CluInputs &c) { c.port_updates_lost = true; } },
    { "clu.portQueueNoMemory|clu", [](CluInputs &c) { c.port_queue_no_memory = true; } },
    { "clu.shellClosed|telnet24", [](CluInputs &c) { c.shell_listen = false; } },
    { "clu.spThermNoMemory|smartpanel", [](CluInputs &c) { c.sp_therm_no_memory = true; } },
  };
  return k;
}

} // namespace

// Fresh state per test (the cases are constant).
void setUp() {}
// Nothing to clean up.
void tearDown() {}

// A healthy module gives nothing; without the feature nothing at all, even with faults set.
void test_healthy_and_absent()
{
  TEST_ASSERT_EQUAL_UINT32(0, run(healthy()).size());
  CluInputs c = healthy();
  c.present = false;
  c.running = false;
  c.factory = false;
  TEST_ASSERT_EQUAL_UINT32(0, run(c).size());
}

// Every case gives exactly its instance; the healthy input before and after gives none.
void test_every_code_on_and_off()
{
  for (const Case &k : cases())
  {
    CluInputs c = healthy();
    k.set(c);
    const auto got = run(c);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(1, got.size(), k.want);
    TEST_ASSERT_EQUAL_STRING(k.want, got[0].c_str());
  }
}

// The cases cover all 66 clu.* codes of the catalogue.
void test_cases_cover_the_area()
{
  std::set<std::string> covered;
  for (const Case &k : cases())
  {
    const std::string w = k.want;
    covered.insert(w.substr(0, w.find('|')));
  }
  std::size_t area = 0;
  for (const auto &e : faults::kFull)
  {
    if (std::string(e.code).rfind("clu.", 0) == 0)
    {
      ++area;
      TEST_ASSERT_TRUE_MESSAGE(covered.count(e.code) == 1, e.code);
    }
  }
  TEST_ASSERT_EQUAL_UINT32(66, area);
  TEST_ASSERT_EQUAL_UINT32(66, covered.size());
}

// A task that does not run gives only clu.notRunning (page rule and health issue NotRunning).
void test_not_running_only()
{
  CluInputs c = healthy();
  c.running = false;
  c.factory = false;
  c.lua_loaded = false;
  c.udp = false;
  const auto got = run(c);
  TEST_ASSERT_EQUAL_UINT32(1, got.size());
  TEST_ASSERT_EQUAL_STRING("clu.notRunning|clu", got[0].c_str());
  c = healthy();
  c.issue = ReadyIssue::NotRunning;
  c.devices = false;
  TEST_ASSERT_EQUAL_STRING("clu.notRunning|clu", run(c)[0].c_str());
  TEST_ASSERT_EQUAL_UINT32(1, run(c).size());
}

// The health issues alone turn their codes on once; with the page condition too the code stays one instance.
void test_union_with_health_issue()
{
  const std::pair<ReadyIssue, const char *> rows[] = {
    { ReadyIssue::Off, "clu.noSecretKey|clu" },   { ReadyIssue::NoProject, "clu.noProject|clu" },
    { ReadyIssue::Emergency, "clu.emergency|clu" }, { ReadyIssue::NoUdp, "clu.notListening|udp1234" },
    { ReadyIssue::KeyStore, "clu.keyStoreFailed|clu" },
  };
  for (const auto &[issue, want] : rows)
  {
    CluInputs c = healthy();
    c.issue = issue;
    auto got = run(c);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(1, got.size(), want);
    TEST_ASSERT_EQUAL_STRING(want, got[0].c_str());
  }
  CluInputs c = healthy();
  c.issue = ReadyIssue::NoUdp;
  c.udp = false;
  TEST_ASSERT_EQUAL_UINT32(1, run(c).size());
  c = healthy();
  c.issue = ReadyIssue::Emergency;
  c.emergency_read_error = true;
  TEST_ASSERT_EQUAL_STRING("clu.projectReadError|clu", run(c)[0].c_str());
  c = healthy();
  c.issue = ReadyIssue::Off;
  c.enabled = false;
  TEST_ASSERT_EQUAL_UINT32(1, run(c).size());
  // The health issue NoUdp counts without the workspace; the page rules of the ports need it.
  c = healthy();
  c.workspace = false;
  c.udp = c.tftp_listen = c.tcp_listen = false;
  c.issue = ReadyIssue::NoUdp;
  const auto got = run(c);
  TEST_ASSERT_EQUAL_UINT32(2, got.size());
  TEST_ASSERT_EQUAL_STRING("clu.noMemory|clu", got[0].c_str());
  TEST_ASSERT_EQUAL_STRING("clu.notListening|udp1234", got[1].c_str());
}

// UDP and TFTP closed: two instances of clu.notListening, one per channel.
void test_not_listening_two_channels()
{
  CluInputs c = healthy();
  c.udp = false;
  c.tftp_listen = false;
  const auto got = run(c);
  TEST_ASSERT_EQUAL_UINT32(2, got.size());
  TEST_ASSERT_EQUAL_STRING("clu.notListening|udp1234", got[0].c_str());
  TEST_ASSERT_EQUAL_STRING("clu.notListening|tftp69", got[1].c_str());
}

// Project state: not loaded wins over emergency, read error over the load error, the GATE float cause gives no clu
// code, and the stub and module counts count only for loaded scripts without emergency.
void test_project_state_order()
{
  CluInputs c = healthy();
  c.lua_loaded = false;
  c.emergency = CluEmergency::LoadError;
  c.lua_stubs = 3;
  TEST_ASSERT_EQUAL_STRING("clu.noProject|clu", run(c)[0].c_str());
  TEST_ASSERT_EQUAL_UINT32(1, run(c).size());
  c = healthy();
  c.emergency = CluEmergency::GateFloat;
  c.issue = ReadyIssue::Emergency;
  c.lua_stubs = 3;
  TEST_ASSERT_EQUAL_UINT32(0, run(c).size());
  c = healthy();
  c.emergency = CluEmergency::LoadError;
  c.lua_missing_modules = 2;
  TEST_ASSERT_EQUAL_UINT32(1, run(c).size());
  c = healthy();
  c.lua_stubs = 2;
  c.lua_missing_modules = 1;
  const auto got = run(c);
  TEST_ASSERT_EQUAL_UINT32(2, got.size());
  TEST_ASSERT_EQUAL_STRING("clu.stubObjects|clu", got[0].c_str());
  TEST_ASSERT_EQUAL_STRING("clu.modulesMissing|clu", got[1].c_str());
}

// Awaiting the first project (no MAIN.LUA, no project key): the emergency script, the missing key and the
// not-loaded state give no fault; the same board with a key gives clu.emergency again (A-130).
void test_awaiting_project_is_no_fault()
{
  CluInputs c = healthy();
  c.project_key_set = false;
  c.emergency = CluEmergency::LoadError;
  c.awaiting_project = true;
  TEST_ASSERT_EQUAL_UINT32(0, run(c).size());
  c.lua_loaded = false;
  TEST_ASSERT_EQUAL_UINT32(0, run(c).size());
  c.lua_loaded = true;
  c.awaiting_project = false;
  c.project_key_set = true;
  const auto got = run(c);
  TEST_ASSERT_EQUAL_UINT32(1, got.size());
  TEST_ASSERT_EQUAL_STRING("clu.emergency|clu", got[0].c_str());
}

// Awaiting a project does not hide a fault of another kind (the UDP port).
void test_awaiting_project_keeps_other_faults()
{
  CluInputs c = healthy();
  c.project_key_set = false;
  c.emergency = CluEmergency::LoadError;
  c.awaiting_project = true;
  c.udp = false;
  const auto got = run(c);
  TEST_ASSERT_EQUAL_UINT32(1, got.size());
  TEST_ASSERT_EQUAL_STRING("clu.notListening|udp1234", got[0].c_str());
}

// Engine and feature gates: Lua rows and the port 24 shell only with Lua, the
// SmartPanel rows only with the feature, no module list on a GATE identity, ports only with the workspace, the shell
// not while a client is served.
void test_engine_and_feature_gates()
{
  CluInputs c = healthy();
  c.lua = false;
  c.event_no_memory = c.script_timeout = c.lua_host_error = c.lua_error = c.lua_no_memory = c.lua_no_psram = true;
  c.shell_listen = false;
  TEST_ASSERT_EQUAL_UINT32(0, run(c).size());
  c = healthy();
  c.smartpanel = false;
  c.sp_touch_lost = c.sp_key_no_script = c.sp_key_errors = c.sp_remote_failed = true;
  c.sp_therm_ids_refused = c.sp_therm_queue_full = c.sp_therm_no_memory = true;
  TEST_ASSERT_EQUAL_UINT32(0, run(c).size());
  c = healthy();
  c.gate_identity = true;
  c.devices = false;
  TEST_ASSERT_EQUAL_UINT32(0, run(c).size());
  c = healthy();
  c.shell_listen = false;
  c.shell_client = true;
  TEST_ASSERT_EQUAL_UINT32(0, run(c).size());
  c = healthy();
  c.enabled = false;
  c.project_key_set = false;
  TEST_ASSERT_EQUAL_UINT32(1, run(c).size());
}

// Address results and reasons outside the fault values give nothing (0 success, 1 skipped, 0xFF none, reason 0, 3).
void test_address_values_off()
{
  for (const uint8_t v : { 0, 1, 6, 0xFF })
  {
    CluInputs c = healthy();
    c.om_ip_result = v;
    TEST_ASSERT_EQUAL_UINT32(0, run(c).size());
  }
  for (const uint8_t v : { 0, 3 })
  {
    CluInputs c = healthy();
    c.ip_mismatch_reason = v;
    TEST_ASSERT_EQUAL_UINT32(0, run(c).size());
  }
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_healthy_and_absent);
  RUN_TEST(test_every_code_on_and_off);
  RUN_TEST(test_cases_cover_the_area);
  RUN_TEST(test_not_running_only);
  RUN_TEST(test_union_with_health_issue);
  RUN_TEST(test_not_listening_two_channels);
  RUN_TEST(test_project_state_order);
  RUN_TEST(test_awaiting_project_is_no_fault);
  RUN_TEST(test_awaiting_project_keeps_other_faults);
  RUN_TEST(test_engine_and_feature_gates);
  RUN_TEST(test_address_values_off);
  return UNITY_END();
}
