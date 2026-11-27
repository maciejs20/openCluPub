// Admin password fields of the settings model (lib/core/settings_model settings_admin.cpp, Z-915): stored hash
// round-trip, the load-only legacy clear password, a malformed stored hash, the store backend read table and the
// backup restore decision of POST /api/config.
// Run: bash .claude/skills/openclu-coding/test.sh test_settings_admin
#include <unity.h>

#include <ArduinoJson.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#include "settings_admin.h"
#include "settings_model.h"
#include "web_session.h"

using settings::PasswordRestore;
using settings::Settings;
using settings::RestoreParts;
using settings::plan_restore_parts;
using web_session::StoredHash;
using web_session::StoreRead;

namespace
{

uint8_t s_random_byte = 1;

// Deterministic mix of password, salt and iterations (stands in for PBKDF2).
bool fake_pbkdf2(std::string_view password, const uint8_t *salt, size_t salt_length, uint32_t iterations, uint8_t *out,
                 size_t out_length)
{
  for (size_t i = 0; i < out_length; ++i)
  {
    uint8_t value = static_cast<uint8_t>(i + iterations);
    for (const char c : password)
    {
      value = static_cast<uint8_t>(value * 31 + static_cast<uint8_t>(c));
    }
    out[i] = static_cast<uint8_t>(value ^ salt[i % salt_length]);
  }
  return true;
}

// Different bytes each call.
void fake_random(uint8_t *out, size_t length)
{
  for (size_t i = 0; i < length; ++i)
  {
    out[i] = s_random_byte++;
  }
}

// Factory settings without any password.
Settings defaults()
{
  return settings::make_defaults(settings::factory_seed("openclu", 0, "pool.ntp.org"));
}

// A hash of `password` made as the firmware makes it (hash_any, no rule).
StoredHash hash_of(const char *password)
{
  StoredHash h;
  TEST_ASSERT_TRUE(web_session::hash_any(password, fake_pbkdf2, fake_random, h));
  return h;
}

// True when two stored hashes are equal in every byte.
bool same(const StoredHash &a, const StoredHash &b)
{
  return a.iterations == b.iterations && a.salt == b.salt && a.hash == b.hash;
}

// Loads `doc` as the stored record over the defaults (lenient read) into `out`; returns the replaced fields.
settings::ReplacedFields load_stored(JsonDocument &doc, Settings &out)
{
  settings::ReplacedFields rep;
  TEST_ASSERT_TRUE(settings::apply_stored_json_lenient(defaults(), doc.as<JsonObject>(), out, rep).ok());
  return rep;
}

// A backup body as GET /api/config/backup writes it: the settings with secrets and the format member.
void backup_of(const Settings &s, JsonDocument &doc)
{
  settings::to_json(s, doc.to<JsonObject>(), settings::Secrets::Include);
  doc[settings::kBackupFormatKey] = settings::kBackupFormat;
}

} // namespace

// Resets the random source so every test sees the same salts.
void setUp()
{
  s_random_byte = 1;
}

// Nothing to clean up.
void tearDown()
{
}

// Stored record round-trip: save with a hash → fresh load → the same hash, no clear password written.
void test_admin_hash_stored_round_trip()
{
  Settings src = defaults();
  settings::set_admin_hash(src, hash_of("haslo-1!"));
  JsonDocument doc;
  settings::to_json(src, doc.to<JsonObject>(), settings::Secrets::Include);
  TEST_ASSERT_TRUE(doc["admin_pass"].isNull());
  TEST_ASSERT_EQUAL_UINT32(10000, doc["admin_hash"]["iterations"].as<uint32_t>());
  TEST_ASSERT_EQUAL_size_t(32, std::strlen(doc["admin_hash"]["salt"].as<const char *>()));
  TEST_ASSERT_EQUAL_size_t(64, std::strlen(doc["admin_hash"]["hash"].as<const char *>()));
  Settings dst{};
  const settings::ReplacedFields rep = load_stored(doc, dst);
  TEST_ASSERT_EQUAL_UINT8(0, rep.count);
  TEST_ASSERT_TRUE(same(src.admin_hash, dst.admin_hash));
  TEST_ASSERT_EQUAL(web_session::Verify::Ok, web_session::verify_password("haslo-1!", dst.admin_hash, fake_pbkdf2));
}

// No hash set: the stored record has no admin_hash key and admin_pass_set is false.
void test_no_hash_writes_nothing()
{
  JsonDocument doc;
  settings::to_json(defaults(), doc.to<JsonObject>(), settings::Secrets::Include);
  TEST_ASSERT_TRUE(doc["admin_hash"].isNull());
  TEST_ASSERT_TRUE(doc["admin_pass"].isNull());
  JsonDocument omit;
  settings::to_json(defaults(), omit.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_FALSE(omit["admin_pass_set"].as<bool>());
}

// A stored clear admin_pass (firmware up to 0.10.x) loads into legacy_admin_pass only from the stored record and sets
// admin_pass_set; the API view (Omit) never shows it.
void test_legacy_admin_pass_only_from_stored()
{
  JsonDocument doc;
  doc["admin_pass"] = "stare-haslo";
  Settings s{};
  load_stored(doc, s);
  TEST_ASSERT_EQUAL_STRING("stare-haslo", s.legacy_admin_pass);
  TEST_ASSERT_TRUE(settings::admin_password_set(s));
  TEST_ASSERT_TRUE(settings::needs_password_migration(s));
  JsonDocument omit;
  settings::to_json(s, omit.to<JsonObject>(), settings::Secrets::Omit);
  TEST_ASSERT_TRUE(omit["admin_pass_set"].as<bool>());
  Settings patched{};
  TEST_ASSERT_TRUE(settings::apply_json(defaults(), doc.as<JsonObjectConst>(), patched).ok());
  TEST_ASSERT_EQUAL_STRING("", patched.legacy_admin_pass);
  TEST_ASSERT_TRUE(settings::apply_web_json(defaults(), doc.as<JsonObjectConst>(), patched).ok());
  TEST_ASSERT_EQUAL_STRING("", patched.legacy_admin_pass);
}

// While no hash is set, every save of the record writes the legacy password back unchanged (a failed migration
// followed by an automatic save keeps it); a fresh load of that record holds the same password.
void test_legacy_admin_pass_kept_until_hash()
{
  JsonDocument doc;
  doc["admin_pass"] = "stare-haslo";
  Settings s{};
  load_stored(doc, s);
  s.screen_off_s = 120;
  JsonDocument out;
  settings::to_json(s, out.to<JsonObject>(), settings::Secrets::Include);
  TEST_ASSERT_EQUAL_STRING("stare-haslo", out["admin_pass"].as<const char *>());
  TEST_ASSERT_TRUE(out["admin_hash"].isNull());
  Settings again{};
  load_stored(out, again);
  TEST_ASSERT_EQUAL_STRING("stare-haslo", again.legacy_admin_pass);
  TEST_ASSERT_TRUE(settings::needs_password_migration(again));
}

// Once a hash is set the legacy password is dropped from the saved record: only admin_hash is written.
void test_legacy_admin_pass_dropped_after_hash()
{
  JsonDocument doc;
  doc["admin_pass"] = "stare-haslo";
  Settings s{};
  load_stored(doc, s);
  settings::set_admin_hash(s, hash_of("stare-haslo"));
  JsonDocument out;
  settings::to_json(s, out.to<JsonObject>(), settings::Secrets::Include);
  TEST_ASSERT_TRUE(out["admin_pass"].isNull());
  TEST_ASSERT_FALSE(out["admin_hash"].isNull());
}

// set_admin_hash clears the legacy password; the migration is then no longer needed.
void test_set_admin_hash_clears_legacy()
{
  Settings s = defaults();
  std::strcpy(s.legacy_admin_pass, "stare-haslo");
  settings::set_admin_hash(s, hash_of("stare-haslo"));
  TEST_ASSERT_EQUAL_STRING("", s.legacy_admin_pass);
  TEST_ASSERT_FALSE(settings::needs_password_migration(s));
  TEST_ASSERT_TRUE(settings::admin_password_set(s));
}

// A malformed stored admin_hash is replaced by "none" and named in the replaced fields; the rest of the record loads.
void test_malformed_stored_hash_replaced()
{
  const char *const kBad[] = {
      R"({"iterations":9999,"salt":"00000000000000000000000000000000","hash":"%s"})",
      R"({"iterations":10000,"salt":"0000000000000000000000000000000","hash":"%s"})",
      R"({"iterations":10000,"salt":"000000000000000000000000000000000","hash":"%s"})",
      R"({"iterations":10000,"salt":"0000000000000000000000000000000g","hash":"%s"})",
      R"({"iterations":"10000","salt":"00000000000000000000000000000000","hash":"%s"})",
      R"({"iterations":10000,"salt":"00000000000000000000000000000000","hash":"%s0"})",
      R"("text%s")",
  };
  const std::string hash64(64, 'a');
  for (const char *bad : kBad)
  {
    char text[256];
    std::snprintf(text, sizeof text, bad, hash64.c_str());
    JsonDocument value;
    TEST_ASSERT_FALSE(deserializeJson(value, text));
    JsonDocument doc;
    doc["admin_hash"] = value;
    doc["hostname"] = "zostaje";
    Settings s{};
    const settings::ReplacedFields rep = load_stored(doc, s);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(1, rep.count, text);
    TEST_ASSERT_EQUAL_STRING("admin_hash", rep.names[0]);
    TEST_ASSERT_TRUE(settings::admin_hash_reset(rep));
    TEST_ASSERT_EQUAL_UINT32(0, s.admin_hash.iterations);
    TEST_ASSERT_EQUAL_STRING("zostaje", s.hostname);
  }
  TEST_ASSERT_FALSE(settings::admin_hash_reset(settings::ReplacedFields{}));
  TEST_ASSERT_EQUAL_STRING("hasło administratora: nieprawidłowy zapis skrótu hasła",
                           settings::error_message(settings::Error::AdminHashInvalid));
}

// Hex of the stored form: exactly 10000 iterations accepted, upper-case hex accepted.
void test_hash_json_boundaries()
{
  JsonDocument doc;
  doc["iterations"] = 10000;
  doc["salt"] = "000102030405060708090A0B0C0D0E0F";
  doc["hash"] = std::string(64, 'F');
  StoredHash h;
  TEST_ASSERT_TRUE(settings::admin_hash_from_json(doc.as<JsonVariantConst>(), h));
  TEST_ASSERT_EQUAL_UINT32(10000, h.iterations);
  TEST_ASSERT_EQUAL_UINT8(0x0F, h.salt[15]);
  TEST_ASSERT_EQUAL_UINT8(0xFF, h.hash[31]);
  JsonDocument back;
  settings::admin_hash_to_json(h, back.to<JsonObject>());
  TEST_ASSERT_EQUAL_STRING("000102030405060708090a0b0c0d0e0f", back["salt"].as<const char *>());
}

// Backend read table: untrusted store or legacy waiting → Failed; no hash → NotFound; hash → Ok with its size.
void test_backend_read_table()
{
  StoredHash out;
  size_t size = 0;
  Settings s = defaults();
  TEST_ASSERT_EQUAL(StoreRead::NotFound, settings::admin_hash_read(s, true, out, size));
  TEST_ASSERT_EQUAL(StoreRead::Failed, settings::admin_hash_read(s, false, out, size));
  std::strcpy(s.legacy_admin_pass, "stare-haslo");
  TEST_ASSERT_EQUAL(StoreRead::Failed, settings::admin_hash_read(s, true, out, size));
  settings::set_admin_hash(s, hash_of("stare-haslo"));
  TEST_ASSERT_EQUAL(StoreRead::Ok, settings::admin_hash_read(s, true, out, size));
  TEST_ASSERT_EQUAL_size_t(sizeof(StoredHash), size);
  TEST_ASSERT_TRUE(same(s.admin_hash, out));
  TEST_ASSERT_EQUAL(StoreRead::Failed, settings::admin_hash_read(s, false, out, size));
  TEST_ASSERT_EQUAL(web_session::PasswordState::Set, web_session::password_state(StoreRead::Ok, size, out));
}

// Setup write over a damaged record (op. 2026-11-21): a record read as defaults after an unreadable store, whose read
// failed while untrusted, takes the new hash and reads it back once the store counts as loaded.
void test_setup_write_over_damaged_record()
{
  StoredHash out;
  size_t size = 0;
  Settings s = defaults();
  TEST_ASSERT_EQUAL(StoreRead::Failed, settings::admin_hash_read(s, false, out, size));
  const StoredHash fresh = hash_of("nowe-haslo-1!");
  settings::set_admin_hash(s, fresh);
  TEST_ASSERT_EQUAL(StoreRead::Ok, settings::admin_hash_read(s, true, out, size));
  TEST_ASSERT_TRUE(same(fresh, out));
}

// Setup write after a reset admin_hash: the reset is listed, the reset hash is empty; the new hash is stored and read.
void test_setup_write_after_reset_hash()
{
  StoredHash out;
  size_t size = 0;
  Settings s = defaults();
  settings::ReplacedFields rep{};
  std::strcpy(rep.names[0], "admin_hash");
  rep.count = 1;
  TEST_ASSERT_TRUE(settings::admin_hash_reset(rep));
  TEST_ASSERT_EQUAL_UINT32(0, s.admin_hash.iterations);
  const StoredHash fresh = hash_of("nowe-haslo-1!");
  settings::set_admin_hash(s, fresh);
  TEST_ASSERT_EQUAL(StoreRead::Ok, settings::admin_hash_read(s, true, out, size));
  TEST_ASSERT_TRUE(same(fresh, out));
}

// Setup write over a legacy clear password whose migration waits: the legacy text is cleared, the hash is read.
void test_setup_write_clears_legacy()
{
  StoredHash out;
  size_t size = 0;
  Settings s = defaults();
  std::strcpy(s.legacy_admin_pass, "stare-haslo");
  TEST_ASSERT_EQUAL(StoreRead::Failed, settings::admin_hash_read(s, true, out, size));
  const StoredHash fresh = hash_of("nowe-haslo-1!");
  settings::set_admin_hash(s, fresh);
  TEST_ASSERT_EQUAL_STRING("", s.legacy_admin_pass);
  TEST_ASSERT_EQUAL(StoreRead::Ok, settings::admin_hash_read(s, true, out, size));
}

// Healthy record: not found before the first setup; a later write replaces the stored hash.
void test_setup_write_healthy_and_not_found()
{
  StoredHash out;
  size_t size = 0;
  Settings s = defaults();
  TEST_ASSERT_EQUAL(StoreRead::NotFound, settings::admin_hash_read(s, true, out, size));
  settings::set_admin_hash(s, hash_of("haslo-1!"));
  const StoredHash second = hash_of("haslo-2!");
  settings::set_admin_hash(s, second);
  TEST_ASSERT_EQUAL(StoreRead::Ok, settings::admin_hash_read(s, true, out, size));
  TEST_ASSERT_TRUE(same(second, out));
}

// Backup round-trip: backup → restore decision on a fresh store → the same hash, the old password verifies.
void test_restore_backup_with_hash()
{
  Settings src = defaults();
  settings::set_admin_hash(src, hash_of("haslo-1!"));
  JsonDocument doc;
  backup_of(src, doc);
  const settings::PasswordRestorePlan plan = settings::plan_password_restore(doc.as<JsonObjectConst>());
  TEST_ASSERT_EQUAL(PasswordRestore::Hash, plan.kind);
  Settings fresh = defaults();
  settings::set_admin_hash(fresh, plan.hash);
  TEST_ASSERT_TRUE(same(src.admin_hash, fresh.admin_hash));
  TEST_ASSERT_EQUAL(web_session::Verify::Ok, web_session::verify_password("haslo-1!", fresh.admin_hash, fake_pbkdf2));
}

// Restore of an old backup with a clear admin_pass: hashed, the clear text verifies, nothing clear is kept.
void test_restore_old_backup_clear_password()
{
  JsonDocument doc;
  doc["hostname"] = "panel";
  doc["admin_pass"] = "stare";
  doc[settings::kBackupFormatKey] = settings::kBackupFormat;
  const settings::PasswordRestorePlan plan = settings::plan_password_restore(doc.as<JsonObjectConst>());
  TEST_ASSERT_EQUAL(PasswordRestore::Clear, plan.kind);
  TEST_ASSERT_EQUAL_STRING("stare", plan.clear);
  Settings s = defaults();
  settings::set_admin_hash(s, hash_of(plan.clear));
  TEST_ASSERT_EQUAL(web_session::Verify::Ok, web_session::verify_password("stare", s.admin_hash, fake_pbkdf2));
  JsonDocument out;
  settings::to_json(s, out.to<JsonObject>(), settings::Secrets::Include);
  TEST_ASSERT_TRUE(out["admin_pass"].isNull());
  TEST_ASSERT_EQUAL_STRING("", s.legacy_admin_pass);
}

// A body without any password field (or an empty admin_pass, as an old form sent) leaves the password unchanged.
void test_restore_without_password_unchanged()
{
  JsonDocument doc;
  doc["hostname"] = "panel";
  TEST_ASSERT_EQUAL(PasswordRestore::None, settings::plan_password_restore(doc.as<JsonObjectConst>()).kind);
  doc[settings::kBackupFormatKey] = settings::kBackupFormat;
  TEST_ASSERT_EQUAL(PasswordRestore::None, settings::plan_password_restore(doc.as<JsonObjectConst>()).kind);
  doc["admin_pass"] = "";
  TEST_ASSERT_EQUAL(PasswordRestore::None, settings::plan_password_restore(doc.as<JsonObjectConst>()).kind);
}

// A password field in a body that is no backup is refused with the exact text.
void test_password_field_outside_backup_refused()
{
  JsonDocument doc;
  doc["admin_pass"] = "nowe-haslo-1!";
  TEST_ASSERT_EQUAL(PasswordRestore::NotBackup, settings::plan_password_restore(doc.as<JsonObjectConst>()).kind);
  doc.clear();
  doc["admin_hash"]["iterations"] = 10000;
  TEST_ASSERT_EQUAL(PasswordRestore::NotBackup, settings::plan_password_restore(doc.as<JsonObjectConst>()).kind);
  doc.clear();
  doc["admin_pass"] = 5;
  doc[settings::kBackupFormatKey] = settings::kBackupFormat;
  TEST_ASSERT_EQUAL(PasswordRestore::NotBackup, settings::plan_password_restore(doc.as<JsonObjectConst>()).kind);
  TEST_ASSERT_EQUAL_STRING("hasło zmienia się w Ustawienia → Dostęp", settings::kPasswordNotHereText);
}

// An invalid admin_hash in a backup is refused; it wins over a clear admin_pass beside it.
void test_restore_invalid_hash_refused()
{
  JsonDocument doc;
  doc[settings::kBackupFormatKey] = settings::kBackupFormat;
  doc["admin_hash"]["iterations"] = 9999;
  doc["admin_hash"]["salt"] = std::string(32, '0');
  doc["admin_hash"]["hash"] = std::string(64, '0');
  doc["admin_pass"] = "stare";
  TEST_ASSERT_EQUAL(PasswordRestore::InvalidHash, settings::plan_password_restore(doc.as<JsonObjectConst>()).kind);
}

// strip_password_fields removes both password fields and the format member, nothing else.
void test_strip_password_fields()
{
  JsonDocument doc;
  doc["admin_pass"] = "x";
  doc["admin_hash"]["iterations"] = 1;
  doc[settings::kBackupFormatKey] = 1;
  doc["hostname"] = "panel";
  settings::strip_password_fields(doc.as<JsonObject>());
  TEST_ASSERT_EQUAL_size_t(1, doc.as<JsonObjectConst>().size());
  TEST_ASSERT_EQUAL_STRING("panel", doc["hostname"].as<const char *>());
}

// Runs the tests of this suite.
// Parts of a backup with "plugins" and "gate_alarm_map" (a gatealarm backup, B1): each image restores what it has.
void test_restore_parts_both_keys()
{
  JsonDocument d;
  deserializeJson(d, "{\"plugins\":{\"esp32\":{}},\"gate_alarm_map\":{\"v\":1}}");
  const JsonObjectConst b = d.as<JsonObjectConst>();
  const RestoreParts gate = plan_restore_parts(b, true, true);
  TEST_ASSERT_TRUE(gate.plugins);
  TEST_ASSERT_TRUE(gate.gate_map);
  const RestoreParts full = plan_restore_parts(b, true, false);
  TEST_ASSERT_TRUE(full.plugins);
  TEST_ASSERT_FALSE(full.gate_map);
  const RestoreParts tfbus = plan_restore_parts(b, false, false);
  TEST_ASSERT_FALSE(tfbus.plugins);
  TEST_ASSERT_FALSE(tfbus.gate_map);
}

// Missing or null parts are not restored.
void test_restore_parts_absent_or_null()
{
  JsonDocument d;
  deserializeJson(d, "{\"plugins\":null,\"wifi_ssid\":\"x\"}");
  const RestoreParts p = plan_restore_parts(d.as<JsonObjectConst>(), true, true);
  TEST_ASSERT_FALSE(p.plugins);
  TEST_ASSERT_FALSE(p.gate_map);
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_admin_hash_stored_round_trip);
  RUN_TEST(test_no_hash_writes_nothing);
  RUN_TEST(test_legacy_admin_pass_only_from_stored);
  RUN_TEST(test_legacy_admin_pass_kept_until_hash);
  RUN_TEST(test_legacy_admin_pass_dropped_after_hash);
  RUN_TEST(test_set_admin_hash_clears_legacy);
  RUN_TEST(test_malformed_stored_hash_replaced);
  RUN_TEST(test_hash_json_boundaries);
  RUN_TEST(test_backend_read_table);
  RUN_TEST(test_setup_write_over_damaged_record);
  RUN_TEST(test_setup_write_after_reset_hash);
  RUN_TEST(test_setup_write_clears_legacy);
  RUN_TEST(test_setup_write_healthy_and_not_found);
  RUN_TEST(test_restore_backup_with_hash);
  RUN_TEST(test_restore_old_backup_clear_password);
  RUN_TEST(test_restore_without_password_unchanged);
  RUN_TEST(test_password_field_outside_backup_refused);
  RUN_TEST(test_restore_invalid_hash_refused);
  RUN_TEST(test_strip_password_fields);
  RUN_TEST(test_restore_parts_both_keys);
  RUN_TEST(test_restore_parts_absent_or_null);
  return UNITY_END();
}
