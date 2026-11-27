// Identity and keys of the emulated CLU: serial number from the MAC or settings, the factory and
// project keys (rebuilt when the Secret Key changes), the settings listener and the comparison of
// openClu's address with the address Object Manager gave or om.lua names (D-06).
// Everything except the settings listener callback runs in the grenton task.

#include "grenton/internal/runtime.h"

#include <Arduino.h>
#include <esp_random.h>

#include <cstring>

#include "app/app_config.h"
#include "bsp/board.h"
#include "clu_version.h"
#include "core/config_store.h"
#include "core/log.h"
#include "core/supervisor.h"
#include "grenton/proto/keys/keys_nvs.h"
#include "power/power_manager.h"
#include "net/net.h"
#include "net_text.h"

// Grenton factory constants and the telnet port 24 login: src/app/grenton_secrets.h (in the repository, operator
// 2026-10-13).
#if __has_include("app/grenton_secrets.h")
#include "app/grenton_secrets.h"
#endif

namespace grenton::internal
{
namespace
{
constexpr const char *kTag = "clu";

#ifdef SECRET_GRENTON_FACTORY_KEY
// Random source for the key store (new project keys): fills `dest` from the hardware RNG.
// Returns false for an empty buffer.  Defined only with the factory constants because
// rebuild_keys() is its only user; without grenton_secrets.h it would be an unused function.
bool fill_random(void *, std::span<std::uint8_t> dest)
{
  esp_fill_random(dest.data(), dest.size());
  return dest.size() > 0;
}
#endif

// Secret Key derived from the STA MAC, the factory constants and the random device seed of NVS
// (settings::derive_grenton_pass): stable across restarts while the stored settings are unreadable, and not
// computable from public data.  Sets rt.key_seed_volatile when the seed could not be stored (key differs per boot).
// False without the factory constants.  Grenton task.
bool derived_secret(Runtime &rt, char (&out)[proto::kSecretLength + 1])
{
#ifdef SECRET_GRENTON_FACTORY_KEY
  const std::uint8_t factory_key[] = SECRET_GRENTON_FACTORY_KEY;
  const std::uint8_t factory_iv[] = SECRET_GRENTON_FACTORY_IV;
  const std::uint8_t mix_base[] = SECRET_GRENTON_FACTORY_MIX;
  std::uint8_t seed[sizeof rt.mac + sizeof factory_key + sizeof factory_iv + sizeof mix_base];
  std::uint8_t *p = seed;
  std::memcpy(p, rt.mac, sizeof rt.mac);
  p += sizeof rt.mac;
  std::memcpy(p, factory_key, sizeof factory_key);
  p += sizeof factory_key;
  std::memcpy(p, factory_iv, sizeof factory_iv);
  p += sizeof factory_iv;
  std::memcpy(p, mix_base, sizeof mix_base);
  std::uint8_t device[keys_nvs::kSeedLength];
  rt.key_seed_volatile = keys_nvs::device_seed(device) == keys_nvs::SeedState::Volatile;
  const bool ok = settings::derive_grenton_pass(seed, sizeof seed, device, sizeof device, out);
  std::memset(device, 0, sizeof device);
  return ok;
#else
  (void)rt;
  out[0] = '\0';
  return false;
#endif
}

// Rebuilds the key store from the factory constants and the Secret Key in `rt.pass`, then restores
// the project key pair from NVS like Crypt_Init.  Without the factory constants (no grenton_secrets.h) it only logs
// that the integration is off.  Called from apply_config() in the grenton task.
void rebuild_keys(Runtime &rt)
{
#ifdef SECRET_GRENTON_FACTORY_KEY
  const std::uint8_t factory_key[] = SECRET_GRENTON_FACTORY_KEY;
  const std::uint8_t factory_iv[] = SECRET_GRENTON_FACTORY_IV;
  const std::uint8_t mix_base[] = SECRET_GRENTON_FACTORY_MIX;
  std::uint8_t secret[proto::kSecretLength] = {};
  std::memcpy(secret, rt.pass, proto::kSecretLength);
  std::uint8_t private_key[proto::kAesBlock] = {};
  if (!proto::mix(mix_base, secret, private_key))
  {
    LOGW(kTag, "private key mix failed");
    return;
  }
  if (rt.keys != nullptr)
  {
    rt.keys->~KeyStore();
    rt.keys = nullptr;
  }
  rt.keys = new (rt.keys_buf) proto::KeyStore(factory_key, factory_iv, private_key, fill_random, nullptr);
  // Crypt_Init with the stored pair: a key that is not blank becomes the current key (A-1 uses the same state).
  proto::KeyPair stored;
  if (keys_nvs::load(stored))
  {
    rt.keys->init(&stored);
    LOGI(kTag, "project key restored (key %u)", static_cast<unsigned>(rt.keys->current_key()));
  }
#else
  LOGW(kTag, "factory constants missing, integration off");
  (void)rt;
#endif
}

// Settings listener (runs in the task that saved the settings): only sets the dirty flags; the
// grenton task applies the change (CLAUDE.md §2, callbacks only set flags) and checks a new grenton_identity there
// (apply_config, CR-5).
void on_config(std::uint32_t changed)
{
  if ((changed & config_store::kChangedGrenton) != 0)
  {
    runtime().cfg_dirty = true;
  }
  if ((changed & config_store::kChangedTime) != 0)
  {
    runtime().time_dirty = true;
  }
  // The dashboard shows the address mode and the OM address (Z-104: copied only after a change).
  if ((changed & (config_store::kChangedIpOnly | config_store::kChangedNetwork)) != 0)
  {
    note_ip_settings_changed();
  }
}

} // namespace

namespace
{

// The firmware text of the running GATE identity into `text`: the GATE ALARM text in a gatealarm image, the GATE
// MODBUS text in GATE MODBUS mode; false (text untouched) in CLU mode.
bool gate_text(const char *&text)
{
  if constexpr (kGateAlarm)
  {
    text = gate_alarm_firmware_text();
    return true;
  }
  else if constexpr (kGateAvailable)
  {
    if (gate_mode())
    {
      text = gate_firmware_text();
      return true;
    }
  }
  return false;
}

} // namespace

// The GATE text in GATE mode, else the CLU text of clu_version.h.
const char *firmware_text()
{
  const char *text = grenton::clu_version::kFirmware;
  gate_text(text);
  return text;
}

// The GATE text in GATE mode, else the CLU JSON form (createJsonBody, without leading zeros).
const char *json_firmware_text()
{
  const char *text = grenton::clu_version::kJsonFirmware;
  gate_text(text);
  return text;
}

// The GATE text in GATE mode, else the CLU shell version.
const char *shell_version_text()
{
  const char *text = grenton::clu_version::kShell;
  gate_text(text);
  return text;
}

// kGateAlarmType in a gatealarm image, kGateModbusType in GATE MODBUS mode, else kCluType (config.txt and the
// discovery answers).
proto::TypeIdentity gate_type()
{
  if constexpr (kGateAlarm)
  {
    return proto::kGateAlarmType;
  }
  return gate_mode() ? proto::kGateModbusType : proto::kCluType;
}

// Registers the settings listener.  Called once from grenton::start().
void listen_config()
{
  config_store::add_listener(on_config);
}

// Passes the current network address to the pending-IP state machine (D-06), logs a mismatch only
// when its state changes, copies the confirmed address to `rt.ip` and re-checks the om.lua address.
// Also refreshes the reported MAC (Z-869).  Called from the grenton task loop.
void note_ip_from_net()
{
  Runtime &rt = runtime();
  const net::Status net_st = net::status();
  net_text::pick_report_mac(net_st.mac, net_st.links[net::kLinkEth].mac, board::kFeatures.ethernet, rt.mac,
                            rt.report_mac);
  const char *net_ip = net_st.uplink_up ? net_st.ip : (net_st.ap_active ? net_st.ap_ip : nullptr);
  const uint32_t now = static_cast<uint32_t>(millis());

  const grenton_ip::IpMismatch prev_mismatch = rt.pending_ip.mismatch();
  rt.pending_ip.on_net_ip(net_ip, now);
  const grenton_ip::IpMismatch mismatch = rt.pending_ip.mismatch();

  // Loguj rozbieżność tylko przy zmianie stanu
  if (mismatch != prev_mismatch && mismatch != grenton_ip::IpMismatch::None)
  {
    if (mismatch == grenton_ip::IpMismatch::Timeout)
    {
      LOGW(kTag, "pending IP timeout: net has %s", net_ip ? net_ip : "none");
    }
    else if (mismatch == grenton_ip::IpMismatch::TimeoutNoNet)
    {
      LOGW(kTag, "pending IP timeout: no net address");
    }
  }
  else if (prev_mismatch != grenton_ip::IpMismatch::None && mismatch == grenton_ip::IpMismatch::None &&
           rt.pending_ip.state() == grenton_ip::PendingIpState::Idle)
  {
    LOGI(kTag, "pending IP confirmed: %s", rt.pending_ip.ip());
  }

  // Synchronizuj rt.ip z pending_ip
  const char *new_ip = rt.pending_ip.ip();
  if (new_ip != nullptr && new_ip[0] != '\0')
  {
    std::snprintf(rt.ip, sizeof rt.ip, "%s", new_ip);
  }
  check_clu_ip();
}

// Compares the address from OBJECT:new(0, ip, ...) with openClu's address and logs only a change
// of the comparison result (D-06).  Called from the grenton task.
void check_clu_ip()
{
  Runtime &rt = runtime();
  const grenton_ip::CluIpCompare next = grenton_ip::compare_clu_ip(rt.clu_ip, rt.ip);
  const grenton_ip::CluIpLog entry = grenton_ip::clu_ip_log(rt.clu_ip_cmp, next);
  rt.clu_ip_cmp = next;
  if (entry == grenton_ip::CluIpLog::Mismatch)
  {
    LOGW(kTag, "CLU constructor IP mismatch: om.lua %s, panel ip=%s", rt.clu_ip, rt.ip);
  }
  else if (entry == grenton_ip::CluIpLog::Restored)
  {
    LOGI(kTag, "CLU constructor IP matches panel ip=%s", rt.ip);
  }
}

namespace
{

// A new grenton_identity asks for a restart (like net_uplink): the identity is decided only at boot.  Checked on the
// newest settings copy of the grenton task (CR-5); at boot the copy matches gate_mode(), which was read from the same
// settings.  Grenton task.
void check_identity_restart(const settings::Settings &cfg)
{
  if constexpr (kGateAlarm)
  {
    // The gatealarm image has no identity setting (FieldSet::identity off): its identity never changes.
    return;
  }
  const bool gate_saved = kGateAvailable && settings::identity_is_gate(cfg);
  if (gate_saved != gate_mode())
  {
    LOGI(kTag, "identity '%s' saved - restart", gate_saved ? "gate-modbus" : "clu");
    supervisor::restart_later(supervisor::RestartReason::Identity, cfg::kRestartDelayAfterResponseMs);
  }
}

} // namespace

// Applies Grenton settings after a change (flag set by on_config()): Secret Key and serial number.  The
// integration is on whenever the factory constants are present and the Secret Key is valid (no on/off setting).
// A new Secret Key or a missing key store rebuilds the keys and stops TFTP; a disabled integration also clears the
// pending IP state.  Publishes the status at the end.
// Called from the grenton task only.
void apply_config()
{
  Runtime &rt = runtime();
  if (!rt.cfg_dirty.exchange(false))
  {
    return;
  }
  settings::Settings cfg = config_store::get();
  check_identity_restart(cfg);
  // Stored settings unreadable, or the stored key reset at start (Z-870), and no key: a key derived from the MAC,
  // kept in memory only (the stored record is never overwritten).  Runs once: afterwards the settings hold the key.
  const bool derived_now = cfg.grenton_pass[0] == '\0' && config_store::key_derived_only() &&
                           derived_secret(rt, cfg.grenton_pass) && config_store::set_derived_secret(cfg.grenton_pass);
  if (derived_now)
  {
    LOGW(kTag, "Secret Key derived (stored settings unreadable or stored key invalid)");
  }
  const bool pass_changed = std::strcmp(rt.pass, cfg.grenton_pass) != 0;
  // The dashboard shows the derived key until another key replaces it.
  if (derived_now || pass_changed)
  {
    rt.key_derived = derived_now;
  }
  std::snprintf(rt.pass, sizeof rt.pass, "%s", cfg.grenton_pass);
  rt.enabled = factory_ready() && proto::secret_valid(rt.pass);
  rt.sn = cfg.grenton_sn != 0 ? cfg.grenton_sn : grenton::devices::sn_from_mac(rt.mac);
  if (pass_changed || rt.keys == nullptr)
  {
    rt.pending.armed = false;
    // A transaction under the old key ends with the window (Z-862 audit A3-01).
    stop_tftp();
    if (rt.enabled)
    {
      rebuild_keys(rt);
    }
  }
  if (!rt.enabled)
  {
    stop_tftp();
  }
  if (!rt.enabled)
  {
    // Wyłączenie integracji czyści stan oczekiwania na adres z OM (D-06)
    rt.pending_ip.on_disable();
  }
  power_manager::set_grenton_inhibit(rt.enabled);
  LOGI(kTag, "integration %s, sn %08lx", rt.enabled ? "on" : "off", static_cast<unsigned long>(rt.sn));
  publish_status();
}

} // namespace grenton::internal
