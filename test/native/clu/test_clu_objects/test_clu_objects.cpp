// Registry of Grenton plugins: CLU, IO module, SmartPanel, Timer and known-but-stub classes.
// Also covers the CLU plugin's read() function for selected features (Z-94).
// Z-99: check_time_change() pure logic tests.
// Run: bash .claude/skills/openclu-coding/test.sh test_clu_objects

#include "class_catalog.h"
#include "clu/clu.h"
#include "clu_builtin.h"
#include "clu_registry.h"
#include "../../support/registry.h"
#include "io_din8/io_din8.h"

#include <unity.h>

#include <cstdint>
#include <cstring>
#include <cstdlib>

// Unity hook: nothing to set up (the plugins are registered in main and the second test).
void setUp() {}
// Unity hook: nothing to tear down.
void tearDown() {}

// Without extra registrations the catalogue has no SmartPanel class (PANEL 29, PANEL_PAGE 19, PANELSENSTEMP 20,
// PANELSENSLIGHT 21) and no SMART_PANEL_FM_4 module (type "03"); a null list with n > 0 is refused.
void test_registry_without_extras_has_no_panel_classes()
{
  TEST_ASSERT_NULL(grenton::runtime::find_class(29));
  TEST_ASSERT_NULL(grenton::runtime::find_class(19));
  TEST_ASSERT_NULL(grenton::runtime::find_class(20));
  TEST_ASSERT_NULL(grenton::runtime::find_class(21));
  for (int i = 0; i < grenton::runtime::module_count(); ++i)
  {
    TEST_ASSERT_NOT_EQUAL(0, std::strcmp(grenton::runtime::module_at(i)->type_id, "03"));
  }
  TEST_ASSERT_FALSE(clu_builtin::register_all(nullptr, 1));
  TEST_ASSERT_NULL(grenton::runtime::find_class(29));
}

// With the SmartPanel registration the PANEL classes appear; a repeated call registers nothing twice.
void test_registry_with_smartpanel_registration_has_panel_classes()
{
  const int before = grenton::runtime::class_count();
  TEST_ASSERT_TRUE(test_support::register_all_classes());
  const int after = grenton::runtime::class_count();
  TEST_ASSERT_TRUE(after > before);
  TEST_ASSERT_NOT_NULL(grenton::runtime::find_class(29));
  TEST_ASSERT_NOT_NULL(grenton::runtime::find_class(19));
  TEST_ASSERT_TRUE(test_support::register_all_classes());
  TEST_ASSERT_EQUAL_INT(after, grenton::runtime::class_count());
}

// Checks that the CLU plugin (class 0), three IO element classes (3, 4, 12) and the IO module
// are all registered after register_all().
void test_registry_lists_clu_and_io_module()
{
  const grenton::runtime::ClassPlugin *clu = grenton::runtime::find_class(0);
  TEST_ASSERT_NOT_NULL(clu);
  TEST_ASSERT_EQUAL_STRING("CLU", clu->name);
  TEST_ASSERT_TRUE(clu->feature_count > 0);
  TEST_ASSERT_NOT_NULL(clu->features);
  TEST_ASSERT_NOT_NULL(clu->seed);
  TEST_ASSERT_NOT_NULL(clu->read);

  const grenton::runtime::ClassPlugin *din = grenton::runtime::find_class(3);
  const grenton::runtime::ClassPlugin *dout = grenton::runtime::find_class(4);
  const grenton::runtime::ClassPlugin *voltage = grenton::runtime::find_class(12);
  TEST_ASSERT_NOT_NULL(din);
  TEST_ASSERT_NOT_NULL(dout);
  TEST_ASSERT_NOT_NULL(voltage);
  TEST_ASSERT_EQUAL_STRING("DIN", din->name);
  TEST_ASSERT_EQUAL_STRING("DOUT", dout->name);
  TEST_ASSERT_EQUAL_STRING("PowerSupplyVoltage", voltage->name);
  TEST_ASSERT_NULL(voltage->seed); // 0.2.22: the supply is an AnalogIN reported after the load (value_io)
  TEST_ASSERT_NULL(din->read);

  // Two modules registered: IO_MODULE_DIN_8 and SMART_PANEL_FM_4.
  TEST_ASSERT_EQUAL_INT(2, grenton::runtime::module_count());
  const grenton::runtime::ModulePlugin *module = grenton::runtime::module_at(0);
  TEST_ASSERT_NOT_NULL(module);
  TEST_ASSERT_EQUAL_STRING("IO_MODULE_DIN_8", module->name);
  TEST_ASSERT_EQUAL_STRING("1e", module->type_id);
  TEST_ASSERT_EQUAL_STRING("02", module->fw_type);
  TEST_ASSERT_EQUAL_STRING("02", module->fw_api_ver);
}

// Checks that PANEL_BUTTON (30), PANEL (29), PANEL_PAGE (19), PANELSENSTEMP (20),
// PANELSENSLIGHT (21) are registered and the SMART_PANEL_FM_4 module is present.
void test_smart_panel_classes_and_module()
{
  const grenton::runtime::ClassPlugin *panel_button = grenton::runtime::find_class(30);
  TEST_ASSERT_NOT_NULL(panel_button);
  TEST_ASSERT_EQUAL_STRING("PANEL_BUTTON", panel_button->name);
  TEST_ASSERT_TRUE(panel_button->feature_count > 0);
  TEST_ASSERT_NOT_NULL(panel_button->seed);
  TEST_ASSERT_NOT_NULL(panel_button->execute);
  TEST_ASSERT_NOT_NULL(panel_button->write_results); // CLU setters with their own results (0.2.21)
  TEST_ASSERT_NOT_NULL(panel_button->construct);

  const grenton::runtime::ClassPlugin *panel = grenton::runtime::find_class(29);
  TEST_ASSERT_NOT_NULL(panel);
  TEST_ASSERT_EQUAL_STRING("PANEL", panel->name);
  TEST_ASSERT_TRUE(panel->feature_count > 0);

  const grenton::runtime::ClassPlugin *page = grenton::runtime::find_class(19);
  TEST_ASSERT_NOT_NULL(page);
  TEST_ASSERT_EQUAL_STRING("PANEL_PAGE", page->name);

  const grenton::runtime::ClassPlugin *sens_temp = grenton::runtime::find_class(20);
  TEST_ASSERT_NOT_NULL(sens_temp);
  TEST_ASSERT_EQUAL_STRING("PANELSENSTEMP", sens_temp->name);
  TEST_ASSERT_NOT_NULL(sens_temp->push_results); // Value is 0.0 before the first report (Z-110)

  const grenton::runtime::ClassPlugin *sens_light = grenton::runtime::find_class(21);
  TEST_ASSERT_NOT_NULL(sens_light);
  TEST_ASSERT_EQUAL_STRING("PANELSENSLIGHT", sens_light->name);
  TEST_ASSERT_NOT_NULL(sens_light->push_results);

  // SMART_PANEL_FM_4 module descriptor: type_id "03", fw_type "03", fw_api_ver "07".
  bool found = false;
  for (int i = 0; i < grenton::runtime::module_count(); ++i)
  {
    const grenton::runtime::ModulePlugin *m = grenton::runtime::module_at(i);
    if (m != nullptr && std::strcmp(m->name, "SMART_PANEL_FM_4") == 0)
    {
      TEST_ASSERT_EQUAL_STRING("03", m->type_id);
      TEST_ASSERT_EQUAL_STRING("03", m->fw_type);
      TEST_ASSERT_EQUAL_STRING("07", m->fw_api_ver);
      found = true;
    }
  }
  TEST_ASSERT_TRUE_MESSAGE(found, "SMART_PANEL_FM_4 module not registered");
}

// Checks that an unregistered class returns null, that known-but-pending classes (Storage, Timer,
// Module, Remote) are present as stubs and that a second register_all() is idempotent.
void test_unknown_class_is_absent_and_pending_classes_stay_known()
{
  TEST_ASSERT_NULL(grenton::runtime::find_class(99));
  const grenton::runtime::ClassPlugin *storage = grenton::runtime::find_class(44);
  const grenton::runtime::ClassPlugin *timer = grenton::runtime::find_class(6);
  const grenton::runtime::ClassPlugin *module_object = grenton::runtime::find_class(2);
  TEST_ASSERT_NOT_NULL(storage);
  TEST_ASSERT_NOT_NULL(timer);
  TEST_ASSERT_NOT_NULL(module_object);
  // Storage has the two properties of lStorage_Properties (Keys, UsedSpace) since 0.2.27.
  TEST_ASSERT_EQUAL_INT(2, static_cast<int>(storage->feature_count));
  TEST_ASSERT_NOT_NULL(storage->features);
  TEST_ASSERT_NOT_NULL(storage->push_results);
  TEST_ASSERT_NOT_NULL(storage->execute);
  TEST_ASSERT_EQUAL_STRING("Timer", timer->name);
  TEST_ASSERT_TRUE(timer->feature_count >= 4);
  TEST_ASSERT_NOT_NULL(timer->features);
  TEST_ASSERT_NOT_NULL(timer->execute);
  TEST_ASSERT_NOT_NULL(timer->write);
  const grenton::runtime::ClassPlugin *remote = grenton::runtime::find_class(1);
  TEST_ASSERT_NOT_NULL(remote);
  TEST_ASSERT_NOT_NULL(remote->execute);
  TEST_ASSERT_EQUAL_STRING("Module", module_object->name);
  TEST_ASSERT_NOT_NULL(module_object->accept);
  TEST_ASSERT_TRUE(test_support::register_all_classes());
}

// Z-94: IsLocalPower (CLU feature index 3) must return true (dump:274283).
void test_clu_is_local_power_returns_true()
{
  const grenton::runtime::ClassPlugin *clu = grenton::runtime::find_class(0);
  TEST_ASSERT_NOT_NULL(clu);
  TEST_ASSERT_NOT_NULL(clu->read);
  grenton::runtime::LiveValue out;
  const grenton::runtime::HostClock clock{};
  clu->read(3, clock, out);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::LiveKind::Bool),
                        static_cast<int>(out.kind));
  TEST_ASSERT_TRUE(out.flag);
}

// CLU feature 2 (State): emergency mode returns 3, normal mode returns Absent (uses cell = 1).
// dump:445532 LuaRunEmergency calls l_local_clu_emergency() which sets the CLU state to 3.
void test_clu_state_emergency_is_3()
{
  const grenton::runtime::ClassPlugin *clu = grenton::runtime::find_class(0);
  TEST_ASSERT_NOT_NULL(clu);
  TEST_ASSERT_NOT_NULL(clu->read);
  grenton::runtime::LiveValue out;

  // Normal mode with telnet off: read() returns Absent (state comes from the feature cell = 1).
  const grenton::runtime::HostClock normal{};
  clu->read(2, normal, out);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::LiveKind::Absent),
                        static_cast<int>(out.kind));

  // Emergency mode: read() returns Int = 3.
  const grenton::runtime::HostClock emerg{.emergency = true};
  clu->read(2, emerg, out);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::LiveKind::Int),
                        static_cast<int>(out.kind));
  TEST_ASSERT_EQUAL_INT(3, static_cast<int>(out.integer));

  // Telnet mode (non-zero telnet_level, no emergency): read() returns Int = 2.
  const grenton::runtime::HostClock telnet{.telnet_level = 1};
  clu->read(2, telnet, out);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::LiveKind::Int),
                        static_cast<int>(out.kind));
  TEST_ASSERT_EQUAL_INT(2, static_cast<int>(out.integer));

  // Emergency takes precedence over telnet.
  const grenton::runtime::HostClock both{.telnet_level = 1, .emergency = true};
  clu->read(2, both, out);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::LiveKind::Int),
                        static_cast<int>(out.kind));
  TEST_ASSERT_EQUAL_INT(3, static_cast<int>(out.integer));
}

// Z-99 (F-77): check_time_change returns false on first call (prev_ts == 0).
void test_time_change_first_call_is_false()
{
  std::int64_t prev = 0;
  TEST_ASSERT_FALSE(clu_objects::clu::check_time_change(1000, prev));
  TEST_ASSERT_EQUAL_INT64(1000, prev); // prev updated even on first call
}

// Z-99: forward jump > 60 s returns true.
void test_time_change_forward_jump_detected()
{
  std::int64_t prev = 1000;
  TEST_ASSERT_TRUE(clu_objects::clu::check_time_change(1062, prev)); // +62 > 60
  TEST_ASSERT_EQUAL_INT64(1062, prev);
}

// Z-99: backward jump > 60 s returns true.
void test_time_change_backward_jump_detected()
{
  std::int64_t prev = 1000;
  TEST_ASSERT_TRUE(clu_objects::clu::check_time_change(938, prev)); // -62 < -60
  TEST_ASSERT_EQUAL_INT64(938, prev);
}

// Z-99: jump of exactly 60 s returns false (condition is > 60, not >= 60, dump:275966 CMP #61).
void test_time_change_exactly_60_is_false()
{
  std::int64_t prev = 1000;
  TEST_ASSERT_FALSE(clu_objects::clu::check_time_change(1060, prev)); // +60, not > 60
}

// Z-99: jump of exactly 61 s returns true (>= 61 means > 60, CMP R0,#61 BLT in dump:275966).
void test_time_change_exactly_61_is_true()
{
  std::int64_t prev = 1000;
  TEST_ASSERT_TRUE(clu_objects::clu::check_time_change(1061, prev)); // +61 > 60
}

// Z-99: jump within 60 s returns false.
void test_time_change_within_60_is_false()
{
  std::int64_t prev = 1000;
  TEST_ASSERT_FALSE(clu_objects::clu::check_time_change(1030, prev)); // +30, within range
}

// Calls of the injected io_din8 allocator and warning hook during register_all().
static int s_test_alloc_count = 0;
static int s_test_warn_count = 0;

// Allocator injected into io_din8: counts calls and fails the second one (the DIN array).
static void *test_allocator(std::size_t bytes, const char *name)
{
  (void)name;
  s_test_alloc_count++;
  if (s_test_alloc_count == 2)
  {
    // Return null for the second allocation (din_states) to trigger the warning hook.
    return nullptr;
  }
  return std::calloc(1, bytes);
}

// Warning hook injected into io_din8: counts the allocation-failure warnings.
static void test_warn_hook(const char *msg)
{
  (void)msg;
  s_test_warn_count++;
}

// register_all() asked the injected allocator twice and warned once for the failed allocation.
void test_io_din8_allocator_hooks()
{
  // Since register_all() was called in main(), the allocator should have been called twice.
  // One succeeded (dout_timers), one failed (din_states, returned nullptr).
  TEST_ASSERT_EQUAL_INT(2, s_test_alloc_count);
  // Warning hook should have fired exactly once for the failed allocation.
  TEST_ASSERT_EQUAL_INT(1, s_test_warn_count);
}

// Entry point: registers the built-in plugins once, then runs all test cases (the second adds SmartPanel).
int main()
{
  modules_objects::io_din8::set_io_allocator(test_allocator);
  modules_objects::io_din8::set_io_alloc_warn(test_warn_hook);

  // Built-in classes only: the SmartPanel classes come with their registration in the second test.
  if (!clu_builtin::register_all(nullptr, 0))
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_registry_without_extras_has_no_panel_classes);
  RUN_TEST(test_registry_with_smartpanel_registration_has_panel_classes);
  RUN_TEST(test_registry_lists_clu_and_io_module);
  RUN_TEST(test_smart_panel_classes_and_module);
  RUN_TEST(test_unknown_class_is_absent_and_pending_classes_stay_known);
  RUN_TEST(test_clu_is_local_power_returns_true);
  RUN_TEST(test_clu_state_emergency_is_3);
  RUN_TEST(test_time_change_first_call_is_false);
  RUN_TEST(test_time_change_forward_jump_detected);
  RUN_TEST(test_time_change_backward_jump_detected);
  RUN_TEST(test_time_change_exactly_60_is_false);
  RUN_TEST(test_time_change_exactly_61_is_true);
  RUN_TEST(test_time_change_within_60_is_false);
  RUN_TEST(test_io_din8_allocator_hooks);
  return UNITY_END();
}
