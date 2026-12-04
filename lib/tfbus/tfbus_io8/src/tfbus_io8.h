#pragma once

// IO_MODULE_DIN_8 2.0.2 model of openClu as one TF-Bus module (docs/tfbus-spec.md §4.2): the type side behind the
// IO8 link rules of lib/tfbus/tfbus_link (tfbus_link_io8.cpp).  Behaviour from the module code analysis
// (docs/module-firmware/, function names and addresses of IO_MODULE_DIN_8 2.0.2); own implementation:
// - inputs (`din_poll` 0x2DE0, `din_init` 0x2E34): one Inertion filter per input (din_module_filter, IO8 kind, on the
//   pin sample grid: deviations A-42, I-12, A-108); a changed filter output sets the change flag, which stays set
//   until the filtered mask is latched into the reported mask; a latch is allowed only after a STATUS reply
//   (`din_report_sent` 0x2EB2, `din_latch_mask` 0x2D18).  After a reset the reported mask is 0 and the change flag is
//   set;
// - outputs (`dout_on` 0x2F94, `dout_off` 0x2FDE, `dout_blink` 0x3032, `dout_poll` 0x3148): the commanded mask, one
//   BLINK deadline per output that toggles the output once; switched at once, no zero-cross sync (deviation A-133);
// - supply voltage (`volt_poll` 0x32E4): 24.0 V (A-4, D-38), reported once at the first conversion after tick 0 and
//   then only on FORCE_GET_STATUS 0x0B (the value never changes);
// - STATUS reply (`proto_send_status` 0x2256): records DIN `00 01 01 m`, DOUT `01 01 01 m`, voltage `02 02 10 lo hi`
//   when due;
// - DistributedLogic (`dl_poll` 0x2B70, `dl_din_edges` 0x2908, `dl_apply_local` 0x2A3A, `dl_apply_group` 0x29B8,
//   `dl_set_group` 0x28A8, `dl_clu_alive` 0x2890): DL mode after more than 5000 ms without CLU contact, a tick every
//   11 ms, the 200 ms hold rule, the latch re-armed every tick, the groups saved 500 ms after the last change (in NVS
//   instead of the module flash, deviation A-132).
// Malformed records (SET_INERTIA channel >= 8, a record shorter than its handler reads) are skipped without a reply
// (deviation A-134).
//
// Not thread-safe: one owner (the tfbus task) calls every method.

#include <cstddef>
#include <cstdint>

#include "din_module_filter.h"
#include "tfbus_owner.h"

namespace tfbus::io8
{

// Inputs and outputs of the module (DIN1..8, DOUT1..8).
inline constexpr uint8_t kChannels = 8;
// Supply voltage the module reports, in 10 mV (record 0x02): 24.0 V for every module (A-4, D-38).
inline constexpr uint16_t kSupplyCentivolts = 2400;
// First voltage conversion when more than this has passed since tick 0 (`volt_poll`: `sys_tick_elapsed(last, 100)`
// with last 0 from `volt_init` 0x332C).
inline constexpr uint32_t kVoltFirstMs = 100;
// DL tick when more than this has passed since the last one (`dl_poll`: `sys_tick_elapsed(g_dl, 10)`).
inline constexpr uint32_t kDlTickMs = 10;
// DL mode when more than this has passed since the last CLU contact (`dl_poll`: `sys_tick_elapsed(seen, 5000)`).
inline constexpr uint32_t kDlCluSilenceMs = 5000;
// Hold rule (`dl_din_edges`, `dl_poll`): a press is a hold (event ON) after more than 200 ms, a release within 200 ms
// is a click (event TOGGLE).
inline constexpr uint32_t kDlHoldMs = 200;
// Groups saved when more than this has passed since the last change (`dl_poll`: `sys_tick_elapsed(dirty, 500)`).
inline constexpr uint32_t kDlSaveDelayMs = 500;
// DL events (TF2 §6): off, on, toggle.
inline constexpr uint8_t kDlOff = 0;
inline constexpr uint8_t kDlOn = 1;
inline constexpr uint8_t kDlToggle = 2;
// Group 0: none; group 1: the own output of the same number; groups 2..0xFEFF: broadcast groups (`dl_apply_group`).
inline constexpr uint16_t kDlLocalGroup = 1;
inline constexpr uint16_t kDlFirstGroup = 2;
inline constexpr uint16_t kDlGroupEnd = 0xFF00;
// Record types the module handles (`g_hwobj_table` 0x100002B8).
inline constexpr uint8_t kRecDin = 0x00;
inline constexpr uint8_t kRecDout = 0x01;
inline constexpr uint8_t kRecVoltage = 0x02;
inline constexpr uint8_t kRecSetInertia = 0x04;
inline constexpr uint8_t kRecSetOutOn = 0x08;
inline constexpr uint8_t kRecSetOutOff = 0x09;
inline constexpr uint8_t kRecBlink = 0x0A;
inline constexpr uint8_t kRecSetVoltageType = 0x0B;
inline constexpr uint8_t kRecSetSmGroup = 0x0F;
inline constexpr uint8_t kRecSetFrequency = 0x10;
inline constexpr uint8_t kRecSetVoltageValue = 0x11;
// Mains frequency after power-on (`app_init` calls `zc_set_mains_hz` with 50).
inline constexpr uint8_t kDefaultMainsHz = 50;
// Bytes of the stored groups: DIN1..8 then DOUT1..8, each u16 little endian.
inline constexpr std::size_t kGroupsBytes = 32;

// DistributedLogic groups of the inputs and the outputs.
struct Groups
{
  uint16_t din[kChannels] = {};
  uint16_t dout[kChannels] = {};
};

// Writes `g` into `out` (DIN groups, then DOUT groups, u16 little endian).
void pack_groups(const Groups &g, uint8_t (&out)[kGroupsBytes]) noexcept;

// Reads groups written by pack_groups(); false (and `g` unchanged) when `len` is not kGroupsBytes.
bool unpack_groups(const uint8_t *bytes, std::size_t len, Groups &g) noexcept;

// The model.
class Model final : public link::TypeModel
{
public:
  // Power-on state at now_ms with the stored groups (nullptr: none stored, every group 0); the inputs are sampled
  // every `sample_ms` (the pin sample grid, din_module_filter::grid_window).
  Model(const Groups *stored, uint8_t sample_ms, uint32_t now_ms) noexcept;

  // --- link::Module ---
  // STATUS / FORCE_GET_STATUS: the DIN, DOUT and (when due, always with `force`) voltage records; the latch may run
  // again after it.  Always true.
  bool on_status(bool force, link::Frame &reply) noexcept override;
  // One record of a record frame (types above; another type: Unknown).
  link::RecordResult on_record(const link::Record &record) noexcept override;
  // The IO8 has no type-only request (every code is a link handler): false.
  bool on_request(uint8_t, const uint8_t *, uint8_t, uint32_t, link::Frame &) noexcept override { return false; }
  // FORCEASK is ACK only on the IO8 (`proto_req_forceask` 0x22EE): nothing to do.
  void on_forceask() noexcept override {}
  // 0xF1 of another module: applied to the own outputs of that group in DL mode only.
  void on_dl_event(uint16_t group, uint8_t event) noexcept override;
  // Not a 1-Wire hub.
  bool hub() const noexcept override { return false; }
  // Not called for the IO8 flavor.
  void on_rx_activity() noexcept override {}
  // CLU contact: DL mode off, contact time taken; never a restart (false).
  bool on_contact(uint32_t now_ms) noexcept override;

  // --- link::TypeModel ---
  // Power-on state at now_ms (RESET 0x07): inputs, outputs, voltage and DL as after power-on, the groups read back
  // from the stored ones (a change not yet saved is lost, as in the module).
  void reset(uint32_t now_ms) noexcept override;
  // The module answers from its tick 0 on: always true.
  bool running(uint32_t) const noexcept override { return true; }
  // Time of the last power-on or reset.
  uint32_t tick_origin() const noexcept override { return tick0_ms_; }
  // The main loop at now_ms: the input latch, due BLINK toggles, the voltage conversion and the DL tick; DL
  // broadcasts go to `dl_sink`.
  void poll(uint32_t now_ms, link::ReplySink &dl_sink) noexcept override;
  // Milliseconds until poll() has work: 0 while a latch waits, else the nearest BLINK deadline, first voltage
  // conversion or DL tick.
  uint32_t ms_to_next_poll(uint32_t now_ms) const noexcept override;
  // The IO8 main loop never stops.
  bool main_loop_blocked() const noexcept override { return false; }
  // The time of the request a handler runs for (BLINK deadline).
  void set_time(uint32_t now_ms) noexcept override { now_ms_ = now_ms; }

  // --- host side ---
  // One sample of the inputs at now_ms: bit n of `active` = DIN n+1 active.
  void sample(uint8_t active, uint32_t now_ms) noexcept;
  // The commanded outputs (bit n = DOUT n+1 on), what the host drives.
  uint8_t outputs() const noexcept { return dout_; }
  // The filtered inputs and the mask the last STATUS reply could report.
  uint8_t inputs() const noexcept { return levels_; }
  uint8_t reported() const noexcept { return reported_; }
  // DL mode on.
  bool dl_active() const noexcept { return dl_active_; }
  // Groups in effect.
  const Groups &groups() const noexcept { return groups_; }
  // Outputs set to direct writing by SET_VOLTAGE_TYPE and the mains frequency of SET_FREQUENCY: stored without
  // effect (A-133).
  uint8_t direct_mask() const noexcept { return direct_; }
  uint8_t mains_hz() const noexcept { return mains_hz_; }
  // True once per save the module would write (`dl_save` 0x2A9A, only when the block differs from the stored one),
  // with the groups in `out`; they count as stored from then on.
  bool take_groups(Groups &out) noexcept;

private:
  // DL state of one input (`g_dl_din`, 16 B per input).
  struct DinDl
  {
    bool level = false;        // the filtered level the last edge check saw
    bool ready = false;        // an event waits for the next tick
    bool hold = false;         // a press waits for the hold time
    uint8_t event = kDlOff;
    uint32_t press_ms = 0;
  };

  // Inputs (tfbus_io8_din.cpp).
  void din_reset() noexcept;
  void din_step(uint32_t now_ms) noexcept;
  void dl_edges(uint8_t levels, uint32_t now_ms) noexcept;
  link::RecordResult set_inertia(const link::Record &r) noexcept;
  // Outputs (tfbus_io8_dout.cpp).
  void dout_reset() noexcept;
  void dout_on(uint8_t mask) noexcept;
  void dout_off(uint8_t mask) noexcept;
  void dout_blink(uint8_t mask, uint32_t ms, uint8_t mode) noexcept;
  void dout_poll(uint32_t now_ms) noexcept;
  link::RecordResult output_record(const link::Record &r) noexcept;
  link::RecordResult switch_record(const link::Record &r) noexcept;
  link::RecordResult voltage_type_record(const link::Record &r) noexcept;
  // DistributedLogic (tfbus_io8_dl.cpp).
  void dl_reset() noexcept;
  void dl_poll(uint32_t now_ms, link::ReplySink &sink) noexcept;
  void dl_dispatch(uint8_t ch, link::ReplySink &sink) noexcept;
  void dl_apply_local(uint8_t ch, uint8_t event) noexcept;
  void dl_apply(uint8_t ch, uint8_t event) noexcept;
  link::RecordResult set_group(const link::Record &r) noexcept;

  // Inputs.
  din_module_filter::ModuleFilter filters_[kChannels];
  uint8_t sample_ms_;
  uint8_t levels_ = 0;  // filtered levels; 0 after reset (the first `din_poll` pass evaluates the cleared windows)
  uint8_t reported_ = 0;
  bool din_changed_ = true;
  bool report_sent_ = false;
  // Outputs.
  uint8_t dout_ = 0;
  uint8_t direct_ = 0;
  uint8_t mains_hz_ = kDefaultMainsHz;
  bool blink_armed_[kChannels] = {};
  uint32_t blink_due_ms_[kChannels] = {};
  // Voltage.
  bool volt_converted_ = false;
  bool volt_changed_ = false;
  // DistributedLogic.
  Groups groups_;
  Groups stored_;
  DinDl din_dl_[kChannels];
  bool dout_dl_[kChannels] = {};
  bool dl_active_ = false;
  bool dl_dirty_ = false;
  bool save_due_ = false;
  uint32_t dl_dirty_ms_ = 0;
  uint32_t dl_tick_ms_ = 0;
  uint32_t clu_seen_ms_ = 0;
  // Clocks.
  uint32_t tick0_ms_ = 0;
  uint32_t now_ms_ = 0;
};

}  // namespace tfbus::io8
