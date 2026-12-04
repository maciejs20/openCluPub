// Tests of the product lists app/platform_lists.h and lib/core/core_crash_parts (Z-927): every enumerator's number and
// name equal the table of 0.5.62, literally, so stored RTC data and logs cannot change silently.  A list change that is
// meant has to change this table too.  Run: .claude/skills/openclu-coding/test.sh test_platform_lists

#include <unity.h>

#include <cstddef>
#include <cstdint>

#include "core/sockets.h"
#include "core/supervisor_lists.h"
#include "crash_escalation.h"
#include "list_rows.h"
#include "socket_budget.h"

using platform_lists_test::Row;

// Unity hook: the tests hold no state.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

namespace
{

// Literal tables of 0.5.62: enumerator, name, number, last list column.
constexpr Row kWantTasks[] = {
    {"App", "app", 0, "cfg::kTaskLowPriority"},
    {"Ui", "ui", 1, "cfg::kTaskUi.priority"},
    {"Net", "net", 2, "cfg::kTaskNet.priority"},
    {"Grenton", "clu", 3, "cfg::kTaskGrenton.priority"},
    {"Log", "log", 4, "cfg::kTaskLog.priority"},
    {"CluPlug", "cluplug", 5, "cfg::kTaskCluPlug.priority"},
    {"CluIo", "cluio", 6, "cfg::kTaskCluIo.priority"},
    {"Tfbus", "tfbus", 7, "cfg::kTaskTfbus.priority"},
    {"Portal", "portal", 8, "cfg::kTaskPortal.priority"},
    {"MqttIo", "mqttio", 9, "cfg::kTaskMqttIo.priority"},
    {"FlashIo", "flash_io", 10, "cfg::kTaskFlashIo.priority"},
};

constexpr Row kWantStages[] = {
    {"Idle", "idle", 0, ""},
    {"Setup", "setup", 1, ""},
    {"Power", "power", 2, ""},
    {"Supervisor", "supervisor", 3, ""},
    {"UiRender", "ui_render", 4, ""},
    {"UiTouch", "ui_touch", 5, ""},
    {"UiSelftest", "ui_selftest", 6, ""},
    {"Wifi", "wifi", 7, ""},
    {"UiFlush", "ui_flush", 8, ""},
    {"GrentonNet", "clu_net", 9, ""},
    {"GrentonLua", "clu_lua", 10, ""},
    {"GrentonLuaLoad", "clu_load", 11, ""},
    {"GrentonTftp", "clu_tftp", 12, ""},
    {"GrentonStore", "clu_store", 13, ""},
    {"CluPluginPoll", "cluplug_poll", 14, ""},
    {"I2cScan", "i2c_scan", 15, ""},
    {"CluPluginFile", "cluplug_file", 16, ""},
    {"UiFrameHold", "ui_frame_hold", 17, ""},
    {"UiBackground", "ui_background", 18, ""},
    {"GrentonSmartPanelSnap", "clu_sp_snap", 19, ""},
    {"CluIoMqtt", "cluio_mqtt", 20, ""},
    {"CluIoMqttClient", "cluio_client", 21, ""},
    {"CluIoOneWire", "cluio_onewire", 22, ""},
    {"CluPlugI2c", "cluplug_i2c", 23, ""},
    {"CluIoRs485", "cluio_rs485", 24, ""},
    {"CluIoModbus", "cluio_modbus", 25, ""},
    {"FsUsage", "fs_usage", 26, ""},
    {"TfbusRx", "tfb_rx", 27, ""},
    {"TfbusTx", "tfb_tx", 28, ""},
    {"TfbusIdle", "tfb_idle", 29, ""},
    {"TfbusStore", "tfb_store", 30, ""},
    {"NetPortal", "net_portal", 31, ""},
    {"OledScreen", "oled", 32, ""},
    {"Services", "services", 33, ""},
    {"AdminMigrate", "admin_migrate", 34, ""},
    {"Faults", "faults", 35, ""},
    {"NotifyPass", "notify_pass", 36, ""},
    {"MqttIo", "mqttio", 37, ""},
    {"HwTest", "hwtest", 38, ""},
};

constexpr Row kWantRestarts[] = {
    {"None", "none", 0, "Other"},
    {"User", "user", 1, "User"},
    {"Ota", "ota", 2, "Ota"},
    {"Settings", "settings", 3, "Other"},
    {"HeapLow", "heap_low", 4, "HeapLow"},
    {"OtaRollback", "ota_rollback", 5, "Ota"},
    {"BoardFunction", "board_function", 6, "Other"},
    {"LuaScript", "lua_script", 7, "Other"},
    {"Telnet", "telnet", 8, "Other"},
    {"NetUplink", "net_uplink", 9, "Other"},
    {"Identity", "identity", 10, "Other"},
    {"LuaPanic", "lua_panic", 11, "LuaPanic"},
    {"FlashIo", "flash_io", 12, "Other"}, // 2.0.1: flash I/O task timeout (Z-1014)
    // Appended by espPlatform after the product list (PLATFORM_OWN_RESTART_REASONS, espPlatform 0.10.5, R01-01).
    {"CrashRetry", "crash_retry", 13, "Other"},
    {"WifiLost", "wifi_lost", 14, "Other"},
    {"WifiSetup", "wifi_setup", 15, "User"}, // espPlatform 0.31.0: the Wi-Fi setup wizard stored the network
};

constexpr Row kWantServices[] = {
    {"Http", "http", 0, "static_cast<std::uint8_t>(cfg::kSocketPlan.http_fixed + http_client_limit())"},
    {"GrentonUdp", "clu_udp", 1, "cfg::kSocketPlan.product_udp"},
    {"Tftp", "tftp", 2, "cfg::kSocketPlan.tftp"},
    {"TelnetLog", "telnet_log", 3, "cfg::kSocketPlan.telnet_log"},
    {"TelnetShell", "telnet_shell", 4, "cfg::kSocketPlan.telnet_shell"},
    {"Mqtt", "mqtt", 5, "cfg::kSocketPlan.mqtt"},
    {"GrentonTcp", "clu_tcp", 6, "cfg::kSocketPlan.product_tcp"},
    {"ModbusTcp", "modbus_tcp", 7, "cfg::kSocketPlan.reserve"},
    {"Portal", "portal", 8, "cfg::kPortalSockets"},
};

// One row of crash_parts: enumerator, API name, number.
struct PartRow
{
  crash_escalation::Subsystem subsystem;
  const char *name;
  int number;
};

constexpr PartRow kWantParts[] = {
    {crash_escalation::Subsystem::Grenton, "clu", 0}, {crash_escalation::Subsystem::Plugins, "plugins", 1},
    {crash_escalation::Subsystem::Ui, "ui", 2},           {crash_escalation::Subsystem::Web, "web", 3},
    {crash_escalation::Subsystem::Net, "net", 4},         {crash_escalation::Subsystem::Boot, "boot", 5},
    {crash_escalation::Subsystem::Unknown, "unknown", 6},
};

// Rows the lists expand to.
#define ROW_TASK(id, name, column) {#id, name, static_cast<int>(supervisor::Task::id), #column},
constexpr Row kTasks[] = {PLATFORM_TASKS(ROW_TASK)};
#undef ROW_TASK
#define ROW_STAGE(id, name) {#id, name, static_cast<int>(supervisor::Stage::id), ""},
constexpr Row kStages[] = {PLATFORM_STAGES(ROW_STAGE)};
#undef ROW_STAGE
#define ROW_RESTART(id, name, column) {#id, name, static_cast<int>(supervisor::RestartReason::id), #column},
constexpr Row kRestarts[] = {PLATFORM_RESTART_REASONS(ROW_RESTART) PLATFORM_OWN_RESTART_REASONS(ROW_RESTART)};
#undef ROW_RESTART
#define ROW_STACK(name, bytes, built) {#name, #bytes, 0, #built},
constexpr Row kStacks[] = {PLATFORM_KNOWN_STACKS(ROW_STACK)};

#define ROW_SERVICE(id, name, column) {#id, name, static_cast<int>(sockets::Service::id), #column},
constexpr Row kServices[] = {PLATFORM_SOCKET_SERVICES(ROW_SERVICE)};
#undef ROW_SERVICE

// Compares two whole tables row by row, and their sizes.
void check_rows(const Row *want, int want_n, const Row *got, int got_n)
{
  TEST_ASSERT_EQUAL_INT(want_n, got_n);
  for (int i = 0; i < want_n; ++i)
  {
    TEST_ASSERT_EQUAL_STRING(want[i].id, got[i].id);
    TEST_ASSERT_EQUAL_STRING(want[i].name, got[i].name);
    TEST_ASSERT_EQUAL_INT(want[i].number, got[i].number);
    TEST_ASSERT_EQUAL_STRING(want[i].column, got[i].column);
  }
}

// Number of rows of a table.
template <std::size_t N> constexpr int rows(const Row (&)[N])
{
  return static_cast<int>(N);
}

} // namespace

// Task numbers, names and priorities of every firmware.
void test_tasks_equal_table()
{
  check_rows(kWantTasks, rows(kWantTasks), kTasks, rows(kTasks));
  TEST_ASSERT_EQUAL_INT(11, static_cast<int>(supervisor::Task::Count));
}

// Stack list of the memory page: the tasks of 0.5.69 without the TF-Bus sniffer (removed in 0.16.0), in its order,
// with their stack sizes and build switches.
void test_known_stacks_equal_table()
{
  static constexpr Row kWant[] = {
      {"cfg::kTaskUi.name", "cfg::kTaskUi.stack_bytes", 0, "cfg::kTaskUiBuilt"},
      {"cfg::kTaskNet.name", "cfg::kTaskNet.stack_bytes", 0, "true"},
      {"cfg::kTaskGrenton.name", "cfg::kTaskGrenton.stack_bytes", 0, "true"},
      {"cfg::kTaskLog.name", "cfg::kTaskLog.stack_bytes", 0, "board::kConsole != board_model::Console::None"},
      {"cfg::kTaskCluPlug.name", "cfg::kTaskCluPlug.stack_bytes", 0, "true"},
      {"cfg::kTaskCluIo.name", "cfg::kTaskCluIo.stack_bytes", 0, "true"},
      {"\"httpd\"", "cfg::kHttpdStackBytes", 0, "true"},
      {"\"loopTask\"", "cfg::kLoopTaskStackBytes", 0, "true"},
      {"cfg::kTaskMqttClient.name", "cfg::kTaskMqttClient.stack_bytes", 0, "true"},
      {"cfg::kTaskTfbus.name", "cfg::kTaskTfbus.stack_bytes", 0, "cfg::kTaskTfbusBuilt"},
      {"cfg::kTaskPortal.name", "cfg::kTaskPortal.stack_bytes", 0, "true"},
      {"cfg::kTaskMqttIo.name", "cfg::kTaskMqttIo.stack_bytes", 0, "cfg::kTaskMqttIoBuilt"},
      {"cfg::kTaskFlashIo.name", "cfg::kTaskFlashIo.stack_bytes", 0,
       "board_model::flash_proxy(board::kSpec.chip, cfg::kPsramStacks)"},
  };
  check_rows(kWant, rows(kWant), kStacks, rows(kStacks));
}

// Stage numbers and names of every firmware.
void test_stages_equal_table()
{
  check_rows(kWantStages, rows(kWantStages), kStages, rows(kStages));
  TEST_ASSERT_EQUAL_INT(39, static_cast<int>(supervisor::Stage::Count));
}

// Restart reason numbers, names and escalation classes.
void test_restart_reasons_equal_table()
{
  check_rows(kWantRestarts, rows(kWantRestarts), kRestarts, rows(kRestarts));
  TEST_ASSERT_EQUAL_INT(16, static_cast<int>(supervisor::RestartReason::Count));
}

// Socket service numbers (the order of /api/status), API ids and planned maxima.
void test_socket_services_equal_table()
{
  check_rows(kWantServices, rows(kWantServices), kServices, rows(kServices));
  TEST_ASSERT_EQUAL_INT(9, static_cast<int>(sockets::Service::Count));
}

// crash_by[] indices in the RTC header and the API names of /api/status.
void test_subsystems_equal_table()
{
  for (const PartRow &p : kWantParts)
  {
    TEST_ASSERT_EQUAL_INT(p.number, static_cast<int>(p.subsystem));
    TEST_ASSERT_EQUAL_STRING(p.name, crash_escalation::subsystem_name(p.subsystem));
  }
  TEST_ASSERT_EQUAL_INT(7, crash_escalation::kSubsystems);
}

// The numbers of the restart classes, with the product's fault restart between HeapLow and Other.
void test_restart_classes_equal_table()
{
  TEST_ASSERT_EQUAL_INT(0, static_cast<int>(crash_escalation::Restart::User));
  TEST_ASSERT_EQUAL_INT(1, static_cast<int>(crash_escalation::Restart::Ota));
  TEST_ASSERT_EQUAL_INT(2, static_cast<int>(crash_escalation::Restart::HeapLow));
  TEST_ASSERT_EQUAL_INT(3, static_cast<int>(crash_escalation::Restart::LuaPanic));
  TEST_ASSERT_EQUAL_INT(4, static_cast<int>(crash_escalation::Restart::Other));
}

// openClu's 17 byte hash and 7 parts fill 24 bytes exactly, so RtcDiag keeps the layout of 0.5.62.
void test_padded_slots_panel_layout()
{
  TEST_ASSERT_EQUAL_size_t(7, crash_escalation::padded_slots(17, crash_escalation::kSubsystems));
}

// Fewer parts than the room keep the same end of the field (below the limit).
void test_padded_slots_fewer_parts()
{
  TEST_ASSERT_EQUAL_size_t(7, crash_escalation::padded_slots(17, 0));
  TEST_ASSERT_EQUAL_size_t(7, crash_escalation::padded_slots(17, 1));
  TEST_ASSERT_EQUAL_size_t(7, crash_escalation::padded_slots(17, 6));
}

// One part above the room moves to the next 8-byte boundary.
void test_padded_slots_more_parts()
{
  TEST_ASSERT_EQUAL_size_t(15, crash_escalation::padded_slots(17, 8));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_tasks_equal_table);
  RUN_TEST(test_known_stacks_equal_table);
  RUN_TEST(test_stages_equal_table);
  RUN_TEST(test_restart_reasons_equal_table);
  RUN_TEST(test_socket_services_equal_table);
  RUN_TEST(test_subsystems_equal_table);
  RUN_TEST(test_restart_classes_equal_table);
  RUN_TEST(test_padded_slots_panel_layout);
  RUN_TEST(test_padded_slots_fewer_parts);
  RUN_TEST(test_padded_slots_more_parts);
  return UNITY_END();
}
