#pragma once

// Evaluation of the fault model (sms-alerts-impl.md §Faults and severities, O0 catalogue §1-§4, operator
// 2026-11-25): one pass turns the plain input values of one moment into the active fault instances (full-catalogue
// index + source text) handed to a Sink, and into the /health/ready verdict (worst severity, first reason, per-check
// results). The areas sys, storage, net, portal, display, board, clu (fault_eval_clu.cpp) and the plugin areas plugin,
// mqtt, onewire, rs485 and modbus (fault_eval_bus.cpp) and the areas tfbus and gate (fault_eval_gate.cpp) give every
// code.
// The former page derivations live here: Ethernet without link or address, board limit ratio, time rules (D16).
// Pure: any task; the caller owns the inputs and the sink.

#include <cstddef>
#include <cstdint>

#include "board_check.h"
#include "fault_inputs.h"
#include "health_eval.h"
#include "net_uplink.h"
#include "portal_reg.h"
#include "task_loop.h"
#include "ui_display_state.h"

namespace faults
{

// Most board limits checked for the near-full ratio.
constexpr uint8_t kMaxLimits = 8;

// sys: supervisor, settings store, web server, log.
struct SysInputs
{
  bool safe_mode = false;           // the crash escalation left something out (supervisor::safe_mode())
  bool rescue = false;              // its level is Rescue
  bool settings_unreadable = false; // stored settings record not usable
  bool nvs_erased = false;          // NVS erased under existing files at this start
  bool nvs_low = false;             // few free NVS entries
  bool fields_reset = false;        // stored fields replaced by defaults
  bool crash_restart = false;       // the last restart was a crash (diag.prev)
  bool coredump = false;            // a core dump is stored
  bool coredump_foreign = false;    // that dump was written by an image that never ran here (Z-997): no fault
  bool heap_low = false;
  bool stack_low = false; // any task below its stack threshold (/health/ready)
  bool psram_low = false;
  bool admin_password_set = false;
  bool ota_pending = false;        // health only (D6): not a fault
  bool settings_no_memory = false; // the settings store got no memory at start
  bool web_server_down = false;    // the web server did not start
  uint32_t web_reply_nomem = 0;    // refused replies since start
  uint32_t web_request_nomem = 0;  // refused requests since start
  uint32_t login_locked = 0;       // locked logins since start
  uint32_t log_raw_idf = 0;        // ESP-IDF messages kept as a raw pattern
  Names low_stack;                 // tasks below the stack threshold
  Names listener_missing;          // modules whose settings listener is missing
};

// Time sources for D16.
struct TimeInputs
{
  bool rtc_present = false;    // the board has an RTC (`rtc` feature)
  bool rtc_working = false;    // it answered
  bool rtc_time_valid = false; // it holds a valid time
  bool sntp_valid = false;     // the system clock was set from SNTP
  uint32_t uptime_s = 0;
  uint32_t grace_s = 0; // cfg::kTimeInvalidGraceS
};

// storage: the LittleFS partition.
struct StorageInputs
{
  bool mounted = true;
  const char *fault_name = ""; // fs_recovery fault name of an unmounted partition
  bool formatted = false;      // formatted at this boot
  uint32_t fd_exhausted = 0;   // opens refused by a full descriptor table since start
};

// net: uplink and sockets.
struct NetInputs
{
  Names socket_failed;     // services that could not get a socket since start
  bool eth_present = false; // the board has an Ethernet link
  bool eth_uplink = false;  // Ethernet is the uplink
  net_uplink::LinkState eth_state = net_uplink::LinkState::Unused;
  bool eth_has_ip = false;
  bool eth_no_phy = false;   // link fault phy_not_found
  bool eth_unstable = false; // phy_unstable
  uint8_t ip_config_error = 0;
};

// portal: the startupPortal registration (images with PLATFORM_STARTUP_PORTAL only).
struct PortalInputs
{
  bool present = false;
  bool read = false; // the net snapshot was read (else the state is unknown)
  portal_reg::State state = portal_reg::State::Disabled;
};

// display: screen, touch, ui, assets, SmartPanel skin.
struct DisplayInputs
{
  ui_display_state::DisplayState state = ui_display_state::DisplayState::None;
  bool ui_disabled = false; // the crash escalation left the screen UI out
  bool hw_display = true;   // bsp: display driver works
  bool hw_touch = true;     // bsp: touch answers
  bool has_touch = false;   // `touch` feature
  bool hw_ui = true;        // ui task runs
  bool ui_memory_low = false;
  uint32_t switch_late = 0;
  bool assets_present = false;   // `assets` feature
  bool assets_ok = false;        // start check state Ok
  bool assets_unchecked = true;  // state NotChecked (the check has not run)
  bool assets_updating = false;  // state Updating (an upload rewrites the partition; not a fault, D6)
  const char *skin = nullptr; // requested image skin, nullptr when none
  bool skin_ready = false;
  bool skin_error = false; // skin_bg.error != none
  bool skin_failed = false;
  bool sp_no_memory = false; // the SmartPanel screen got no memory
};

// One board limit: page key, use, maximum, filled by a fixed module set by design.
struct LimitUse
{
  const char *key = "";
  uint32_t used = 0;
  uint32_t max = 0;
  bool fixed = false;
};

// board: boot check, board buses and chips, limits.
struct BoardInputs
{
  board_model::CheckReport checks;
  bool has_i2c = false, i2c = true;
  bool has_expander = false, expander = true;
  bool has_rtc = false, rtc = true;
  bool has_oled = false, oled = true;
  bool oled_failed = false; // the service screen got no memory
  LimitUse limits[kMaxLimits] = {};
  uint8_t limit_count = 0;
  uint16_t warn_permille = 1000; // cfg::kBoardLimitWarnPermille
};

// Fault kind of the TF-Bus module (tfbus::fault_kind()).
enum class TfbusFault : uint8_t
{
  None,
  NotStarted,
  UartFailed,
  NoMemory,
  GuardTripped,
  ScreenNoSnapshot,
};

// Inputs of the TF-Bus module (area tfbus): the 1.21.0 /health/ready inputs first (unchanged), then the anomaly bits
// of the published status snapshot and the start flags (tfbus::anomaly_bits(), not_started(), status_no_memory()).
struct TfbusInputs
{
  bool present = false;
  TfbusFault kind = TfbusFault::None;
  const char *reason = "";        // tfbus::fault() text
  uint32_t anomalies = 0;         // tfbus::status anomaly bits (bit n = kTfbusAnomalyCode[n])
  bool not_started = false;       // the module never started (a start error other than the status memory)
  bool status_no_memory = false;  // the task runs, but its status block got no memory (D9)
};

// Everything one pass reads.
struct Inputs
{
  SysInputs sys;
  TimeInputs time;
  StorageInputs storage;
  NetInputs net;
  PortalInputs portal;
  DisplayInputs display;
  BoardInputs board;
  PluginInputs plugins;
  CluInputs clu;
  TfbusInputs tfbus;
  GateInputs gate;
};

// Receiver of the active instances of one pass.
class Sink
{
public:
  // One active instance: full-catalogue index and source text (static or copied at once by the sink).
  virtual void add(uint8_t code, const char *source) = 0;
  // Instances of `code` the evaluator's input lists could not hold (Names::extra): added to its rest count.
  virtual void more(uint8_t code, uint16_t n) = 0;

protected:
  ~Sink() = default;
};

// Hands every active instance of `in` to `sink`, area by area in catalogue order.
void evaluate(const Inputs &in, Sink &sink);

// Every code of the CLU emulation area (fault_eval_clu.cpp), in catalogue order; nothing without the feature.
void evaluate_clu(const CluInputs &c, Sink &sink);

// Every code of the areas plugin, mqtt, onewire, rs485 and modbus (fault_eval_bus.cpp), area by area in catalogue
// order; nothing without the CLU emulation (plugin host), an area only with its feature.
void evaluate_bus(const PluginInputs &p, Sink &sink);

// Every code of the areas tfbus and gate (fault_eval_gate.cpp), area by area in catalogue order; an area only with
// its `present` input.
void evaluate_gate(const TfbusInputs &t, const GateInputs &g, Sink &sink);

// Full-catalogue index of the code of each TF-Bus anomaly bit: entry n for bit 1 << n of the tfbus::status anomaly
// bits (lib/tfbus/tfbus_status tfbus_snapshot.h kAnomaly*; the native test checks every bit against its API name).
extern const uint8_t kTfbusAnomalyCode[17];

// D16: neither a valid RTC time nor SNTP, once the grace time after boot has passed.
bool time_invalid(const TimeInputs &t);
// D16: a working RTC without a valid time while the SNTP time is valid.
bool rtc_invalid(const TimeInputs &t);
// A limit at or above `permille` of its maximum, unless a fixed module set fills it by design; false without a max.
bool limit_near_full(const LimitUse &l, uint16_t permille);
// Ethernet uplink without a link.
bool eth_no_link(const NetInputs &n);
// Ethernet uplink with a link but without an address.
bool eth_no_ip(const NetInputs &n);

// Checks of /health/ready in check order (= reason order at one severity).
enum class Check : uint8_t
{
  Display,
  Touch,
  SafeMode,
  Memory,
  Stack,
  Auth,
  Firmware,
  Plugins,
  Mqtt,
  Onewire,
  Rs485,
  Clu,
  Board,
  Storage,
  Nvs,
  I2c,
  Expander,
  Rtc,
  Oled,
  Tfbus,
  Count,
};

// JSON key of a check in "checks" ("display", "firmware_confirmed", ...).
const char *check_key(Check c);

// Bytes of the verdict reason: the longest static reason (UTF-8) is about 75 bytes, a formatted one at most
// health_eval::kReasonBytes; none is cut.
constexpr std::size_t kVerdictReasonBytes = 128;

// Verdict of /health/ready: worst severity, the first reason of it, and per check whether it applies and passed.
struct HealthVerdict
{
  health_eval::Severity worst = health_eval::Severity::Ok;
  char reason[kVerdictReasonBytes] = {};
  uint32_t present = 0; // bit per Check
  uint32_t ok = 0;      // bit per Check

  // True when check `c` is part of this image's answer.
  bool has(Check c) const;
  // True when check `c` passed.
  bool passed(Check c) const;
};

// The /health/ready verdict of `in` (the 1.20.1 checks, reasons and severities: Critical only display and touch).
HealthVerdict evaluate_health(const Inputs &in);

} // namespace faults
