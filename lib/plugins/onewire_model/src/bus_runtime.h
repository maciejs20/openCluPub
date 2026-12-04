#pragma once

// Run-time decisions of the 1-Wire plugin without hardware (docs/clu-plugins.md 13):
//   - the bus cycle (scan, convert all sensors at once, wait for the conversion, read each sensor, idle),
//   - when a sensor counts as lost or back (bounded failed reads),
//   - the sensor table (scan results and bound ROMs, at most kSensorCap),
//   - whether a module port binding "onewire/<rom>" is valid,
//   - the dashboard level of the plugin.
// The firmware (src/plugins/onewire) performs the bus operations these functions ask for.
//
// Pure logic: callable from any task (no I/O, no shared state); one Cycle belongs to one task.

#include <cstddef>
#include <cstdint>

#include "channel_binding.h"
#include "onewire_proto.h"

namespace onewire_model
{

// Plugin id (file name, target prefix "onewire/<rom>").
inline constexpr char kPluginId[] = "onewire";

// Most sensors on the bus of openClu: 25, as many as one hub module takes (A-30, op. 2026-12-02; 20 before 1.39.0;
// the CLU limit is 160 for the whole controller, F-82; the module list limit is Z-172).
constexpr std::size_t kSensorCap = 25;

// --- Sensor tracking ---

// Connection state of one sensor as the plugin reports it to the CLU object.
struct Track
{
  bool present = false; // last report was a reading (OnConnect raised); false: never read or lost
  uint8_t fails = 0;    // consecutive failed reads (saturates at 255)
};

enum class TrackEvent : uint8_t
{
  None = 0,
  Connected, // first valid reading, or the first after a loss: report the value (the CLU raises OnConnect)
  Lost,      // `lost_after` failed reads in a row while present: report disconnect and "no data", once
};

// Records the result of one read cycle of the sensor.  A valid reading clears the failures; the
// failure that reaches `lost_after` (at least 1) while present reports Lost once.
TrackEvent track_read(Track &t, bool ok, uint8_t lost_after);

// --- Bus cycle ---

// What the task has to do now.
enum class Phase : uint8_t
{
  Off = 0, // plugin off or the driver not running: nothing on the bus
  Scan,    // one search step (RomSearch::next), then scan_step_done()
  Convert, // reset, skip ROM, convert T for all sensors, then converted()
  Wait,    // conversion running: do nothing until it ends
  Read,    // read the scratchpad of sensor `index`, then read_done()
  Idle,    // nothing until the next cycle
};

struct Step
{
  Phase phase = Phase::Off;
  uint8_t index = 0; // Read: sensor index
};

// Cycle of the bus: a scan at the start and on request, then repeatedly: convert all, wait, read each
// sensor one per step, idle until `period_ms` after the cycle start.  A scan pass without a presence pulse followed
// by a conversion the bus answers asks for one more scan (Z-885: a boot scan found nothing while every sensor
// answered); again only after a pass that saw devices, so a bus that never answers a search cannot loop.
//
// Automatic scan (A-131, op. 2026-12-02): with set_auto_scan(ms > 0) a pass is also due `ms` after the start of the
// previous pass (any kind).  Like a requested scan it is taken only in Idle, never between a conversion and the
// last read of its cycle.  An automatic pass that found no new ROM returns to Idle and keeps the cycle start, so the
// read rhythm (period_ms) and the reading average stay; a start pass, a requested pass, or an automatic pass that
// found a new ROM starts a read cycle at once.
//
// Transitions of next() and the callbacks (now = now_ms):
//   any, running false          -> Off (stop(): the next start scans first)
//   Off, running                -> Scan (start pass; last scan start = now)
//   Wait, conversion time over  -> Read index 0
//   Read, index >= sensors      -> Idle
//   Idle, scan requested        -> Scan (requested pass; last scan start = now)
//   Idle, auto scan due         -> Scan (automatic pass; last scan start = now)
//   Idle, sensors, period over  -> Convert (cycle start = now)
//   Scan, finished, start/requested pass or a new ROM -> Convert (cycle start = now)
//   Scan, finished, automatic pass without a new ROM  -> Idle (cycle start kept)
//   Convert, converted(ok)      -> Wait; converted(!ok) -> Read index 0
class Cycle
{
public:
  // Bus off (disabled, driver stopped): the next start scans first.
  void stop();
  // Asks for a scan; it runs when the current read cycle has finished (or at once when idle).
  void request_scan();
  // Period of the automatic scan in ms; 0 = no automatic scan (the default).
  void set_auto_scan(uint32_t every_ms) { auto_scan_ms_ = every_ms; }
  // True while a requested scan waits or runs.
  bool scan_pending() const { return scan_requested_ || phase_ == Phase::Scan; }
  // True while the pass that runs (or ran last) is an automatic one.
  bool auto_pass() const { return auto_pass_; }
  // Next step at `now_ms`.  `running` = the plugin is on and the driver works; `sensors` = entries of
  // the sensor table; `conversion_ms` = wait after a convert; `period_ms` = cycle period.
  Step next(uint32_t now_ms, bool running, uint8_t sensors, uint32_t conversion_ms, uint32_t period_ms);
  // The search step ended; `finished` = the pass is over (Done, NoDevices, error, table full); `no_devices` = the
  // pass ended without a presence pulse (SearchResult::NoDevices); `new_rom` = the pass added a ROM the table did
  // not hold.
  void scan_step_done(bool finished, uint32_t now_ms, bool no_devices = false, bool new_rom = false);
  // The convert command was sent (`ok`: the bus answered the reset) or the bus did not answer (the cycle is
  // skipped).  `ok` after an empty pass requests the one rescan of the class comment.
  void converted(bool ok, uint32_t now_ms);
  // The read of the current sensor ended (any result).
  void read_done();

private:
  // Idle: the scan to start now (requested first, then automatic), or none.
  bool start_scan(uint32_t now_ms);

  Phase phase_ = Phase::Off;
  bool scan_requested_ = true;
  uint32_t cycle_start_ms_ = 0;
  uint32_t convert_ms_ = 0;
  uint32_t auto_scan_ms_ = 0;    // 0 = off
  uint32_t last_scan_ms_ = 0;    // start of the last pass
  bool auto_pass_ = false;       // the pass that runs is an automatic one
  uint8_t index_ = 0;
  bool rescan_armed_ = false; // the last pass found no presence: a conversion with presence asks for a rescan
  bool rescan_used_ = false;  // that rescan was asked since the last pass that saw devices (or the start)
};

// Entries of a bus table kept when a scan pass starts or ends: every bound entry (`Entry::bound`), and with
// `keep_found` also every entry the pass found (`Entry::found`); the rest are dropped and the kept ones move up in
// their order.  A bound ROM a pass misses therefore stays in the table and bound: its loss is decided by the
// failed reads (track_read), never by a scan.  Returns the new count.  Entry is the plugin's per-sensor state.
template <typename Entry> uint8_t keep_entries(Rom *roms, Entry *s, uint8_t count, bool keep_found)
{
  uint8_t kept = 0;
  for (uint8_t i = 0; i < count; ++i)
  {
    if (!s[i].bound && !(keep_found && s[i].found))
    {
      continue;
    }
    if (kept != i)
    {
      roms[kept] = roms[i];
      s[kept] = s[i];
    }
    ++kept;
  }
  return kept;
}

// --- Sensor table ---

// Result of table_add().
enum class AddResult : uint8_t
{
  Added = 0,
  Known, // already in the table (index returned)
  Full,  // kSensorCap entries already: not added
};

// Adds `rom` to `roms` (`count` entries, capacity kSensorCap) when not there.  `index` = its position.
AddResult table_add(Rom *roms, uint8_t &count, const Rom &rom, uint8_t &index);

// --- Bindings ---

// Checks a module port binding.  `target` not of this plugin -> None.  The channel must be the 16-digit
// lower-case text of a valid ROM (BadTarget otherwise), the port the temperature port of a 1-Wire sensor
// module or of a SmartPanel (`sensor_port`; KindMismatch otherwise), and the plugin on (ChannelDisabled
// otherwise).
plugins::BindingIssue binding_issue(const char *target, bool sensor_port, bool enabled);

// True when a waiting disconnect report of a sensor entry is posted now: pending and either still bound or
// on a bus that was removed.  `lost_pending` is only ever set while the entry is bound, so its sn / position
// still name the object even after the binding check cleared `bound` on a removed bus; on a live bus an
// unbound entry is not posted (its port may name another sensor now).
bool post_lost(bool lost_pending, bool bound, bool bus_removed);

// True when a binding check gives a sensor entry a new object: it was not bound before the check, or the
// module serial number or the port differ.  An unchanged binding keeps the link (no new value or identity).
bool binding_moved(bool was_bound, uint32_t old_sn, uint8_t old_position, uint32_t sn, uint8_t position);

// ROM of a binding of this plugin; false = another plugin or an invalid channel text.
bool target_rom(const char *target, Rom &out);

// --- Dashboard ---

enum class Level : uint8_t
{
  Off = 0,
  Ok,
  Warn,
  Err,
};

// Bus state of the dashboard.
enum class BusState : uint8_t
{
  Off = 0,     // the plugin is off
  NoPin,       // on, but no pin chosen or the pin is not allowed
  PinConflict, // the pin is a channel of the ESP32 plugin too: neither uses it
  DriverError, // the RMT driver did not start
  NoDevices,   // no presence pulse (nothing connected, or the pull-up resistor is missing)
  BusError,    // the bus does not answer or a search broke off
  Ok,          // devices answer
};

struct HealthInput
{
  BusState bus = BusState::Off;
  uint16_t lost = 0;           // bound or found sensors that stopped answering (or never answered)
  uint16_t binding_issues = 0;
  uint32_t crc_errors = 0;     // since the start
  bool too_many = false;       // the scan found more than kSensorCap devices
  uint16_t duplicate_roms = 0; // ROMs seen on two buses (kept on the first)
  bool awaiting_sensors = false; // awaiting_sensors(): none configured or bound, none seen since start
};

// True while no sensor was seen since start and none is configured or bound: no configuration file
// (`config_missing`) and no entry in any sensor table (`sensors` 0).  An empty bus is then the information state
// „brak czujników”, not a fault; a configured or bound sensor, or one seen since start, makes an empty bus a
// fault.
// The tables live in RAM, so after a restart a bus whose sensors were only found by a scan (not in onewire.json, not
// bound) reads „brak czujników” until a scan finds them again.
bool awaiting_sensors(bool config_missing, uint16_t sensors);

// Off when off; Ok for NoDevices while `awaiting_sensors`; Err for any other bus state than Ok; Warn for lost
// sensors, binding issues, CRC errors, a full table or a ROM on two buses; else Ok.
Level health_level(const HealthInput &in);

// API texts (docs/api.md): "off", "ok", "warn", "err" and "off", "no_pin", "pin_conflict", "driver_error",
// "no_devices", "bus_error", "ok".
const char *level_name(Level level);
const char *bus_state_name(BusState s);

} // namespace onewire_model
