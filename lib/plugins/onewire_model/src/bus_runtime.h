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

// Most sensors on the bus of the panel: 20 per hub (operator request with plan step 4.5; the CLU limit
// is 160 for the whole controller, F-82; the module list limit is Z-172).
constexpr std::size_t kSensorCap = 20;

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
class Cycle
{
public:
  // Bus off (disabled, driver stopped): the next start scans first.
  void stop();
  // Asks for a scan; it runs when the current read cycle has finished (or at once when idle).
  void request_scan();
  // True while a requested scan waits or runs.
  bool scan_pending() const { return scan_requested_ || phase_ == Phase::Scan; }
  // Next step at `now_ms`.  `running` = the plugin is on and the driver works; `sensors` = entries of
  // the sensor table; `conversion_ms` = wait after a convert; `period_ms` = cycle period.
  Step next(uint32_t now_ms, bool running, uint8_t sensors, uint32_t conversion_ms, uint32_t period_ms);
  // The search step ended; `finished` = the pass is over (Done, NoDevices, error, table full); `no_devices` = the
  // pass ended without a presence pulse (SearchResult::NoDevices).
  void scan_step_done(bool finished, uint32_t now_ms, bool no_devices = false);
  // The convert command was sent (`ok`: the bus answered the reset) or the bus did not answer (the cycle is
  // skipped).  `ok` after an empty pass requests the one rescan of the class comment.
  void converted(bool ok, uint32_t now_ms);
  // The read of the current sensor ended (any result).
  void read_done();

private:
  Phase phase_ = Phase::Off;
  bool scan_requested_ = true;
  uint32_t cycle_start_ms_ = 0;
  uint32_t convert_ms_ = 0;
  uint8_t index_ = 0;
  bool rescan_armed_ = false; // the last pass found no presence: a conversion with presence asks for a rescan
  bool rescan_used_ = false;  // that rescan was asked since the last pass that saw devices (or the start)
};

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
};

// Off when off; Err for a bus state other than Ok; Warn for lost sensors, binding issues, CRC errors, a
// full table or a ROM on two buses; else Ok.
Level health_level(const HealthInput &in);

// API texts (docs/api.md): "off", "ok", "warn", "err" and "off", "no_pin", "pin_conflict", "driver_error",
// "no_devices", "bus_error", "ok".
const char *level_name(Level level);
const char *bus_state_name(BusState s);

} // namespace onewire_model
