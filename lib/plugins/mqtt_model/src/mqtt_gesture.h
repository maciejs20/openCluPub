#pragma once

// Press gestures of an MQTT input channel bound to a binary input (DIN, SmartPanel button, any BinaryIn port).
//
// A gesture message names a whole press: "click", "short", "long" or "hold:<s>" (exact lowercase ASCII).  openClu
// generates the press and release edges with its own clock, so the module sees exact press times whatever the
// network and the broker delay (operator 2026-11-27).  The level messages 0/1/true/false stay unchanged.
//
// GestureRun is the state machine of one channel:
//   Idle --offer--> PressDue --press posted--> Pressed --time reached--> ReleaseDue --release posted--> Idle
//   (or PressDue again when a gesture waits in the queue).  An offer while a gesture runs is queued up to the
//   caller's depth; a fuller queue refuses it (Overflow).  A level message cancels everything (the level sets the
//   port); a pause, disconnect, settings or Lua reload aborts: a posted press is released at once, the queue goes.
// Times wrap like every millisecond clock (compared by signed difference).
//
// Pure logic: callable from any task; a GestureRun is used by one task at a time (its owner).

#include <cstddef>
#include <cstdint>

namespace mqtt_model
{

enum class GestureKind : uint8_t
{
  None = 0, // not a gesture (a level message)
  Click,
  Short,
  Long,
  Hold,     // held for a number of seconds
};

// Press times of the gestures (cfg::kMqttGesture*).
struct GestureTimes
{
  uint32_t click_ms = 0;
  uint32_t short_ms = 0;
  uint32_t long_ms = 0;
};

// Parses `len` bytes of `text` (not NUL-terminated) as a gesture: exactly "click", "short", "long" or "hold:<s>" with
// <s> a decimal integer 1..`hold_max_s` without a sign or leading zero.  Returns true and fills `kind` and `hold_s`
// (0 except for Hold); false leaves both unchanged.
bool parse_gesture(const char *text, std::size_t len, uint16_t hold_max_s, GestureKind &kind, uint16_t &hold_s);

// Press time of a gesture in ms: the time of `times` for Click/Short/Long, `hold_s` seconds for Hold, 0 for None.
uint32_t gesture_press_ms(GestureKind kind, uint16_t hold_s, const GestureTimes &times);

// Payload text of a gesture for the page ("click", "hold:5"); "" for None.  Writes at most `size` bytes with the NUL.
void format_gesture(GestureKind kind, uint16_t hold_s, char *out, std::size_t size);

// Largest queue depth a GestureRun holds (the caller's depth cfg::kMqttGestureQueue is checked against it).
constexpr std::size_t kGestureQueueCap = 4;

enum class GesturePhase : uint8_t
{
  Idle = 0,
  PressDue,   // the press edge waits to be posted
  Pressed,    // the press was posted; the release is due at release_at_ms
  ReleaseDue, // the release edge waits to be posted at once (abort)
};

struct GestureRun
{
  GesturePhase phase = GesturePhase::Idle;
  uint32_t press_ms = 0;      // press time of the running gesture
  uint32_t release_at_ms = 0; // Pressed: time the release becomes due
  uint32_t queue[kGestureQueueCap] = {}; // press times of the waiting gestures, oldest first
  uint8_t queued = 0;
};

enum class GestureOffer : uint8_t
{
  Started = 0, // no gesture ran: its press is due now
  Queued,      // another gesture runs: this one waits
  Overflow,    // the queue already holds `depth` gestures: refused, nothing changed
};

// Edge a GestureRun wants posted at a time.
enum class GestureEdge : uint8_t
{
  None = 0,
  Press,
  Release,
};

// A gesture with press time `press_ms` arrived; `depth` is the queue depth (at most kGestureQueueCap).
GestureOffer gesture_offer(GestureRun &r, uint32_t press_ms, uint8_t depth);

// Edge due at `now_ms`: Press in PressDue, Release in ReleaseDue or once the press time is over in Pressed, else None.
GestureEdge gesture_edge(const GestureRun &r, uint32_t now_ms);

// The edge gesture_edge() returned was posted at `now_ms`: a press starts the press time, a release starts the next
// queued gesture (PressDue) or ends in Idle.  No due edge: nothing changes.
void gesture_posted(GestureRun &r, uint32_t now_ms);

// A level message arrived: the running gesture and the queue are dropped without an edge (the level sets the port).
void gesture_cancel(GestureRun &r);

// Pause, disconnect, settings or Lua reload: a posted press is released at once (ReleaseDue), a press not yet posted
// is dropped (Idle); the queue is dropped.
void gesture_abort(GestureRun &r);

// True while a gesture runs or waits (any phase but Idle).
bool gesture_active(const GestureRun &r);

// --- Releases owed by a settings reload ---

// Largest number of owed releases (one per channel at most; cfg::kMqttMaxChannels is checked against it).
constexpr std::size_t kReleaseCap = 16;

// Port releases a settings reload owes to ports whose channel was rebuilt or removed: kept until the port input queue
// takes them, so no press stays stuck.  One entry per port (module `sn`, input `port`).
struct ReleaseList
{
  uint32_t sn[kReleaseCap] = {};
  uint8_t port[kReleaseCap] = {};
  uint8_t count = 0;
};

// Posts a release (level 0) of input `port` of module `sn`; returns false when the queue refused it.
using ReleasePost = bool (*)(uint32_t sn, uint8_t port);

// Owes a release of (`sn`, `port`).  An entry already owed is not added twice.  Returns false when the list already
// holds kReleaseCap other ports (possible only when owed releases of several reloads or binding changes stay refused);
// the caller logs it.
bool release_add(ReleaseList &l, uint32_t sn, uint8_t port);

// True while a release of (`sn`, `port`) is owed (a new gesture press on that port waits behind it).
bool release_owed(const ReleaseList &l, uint32_t sn, uint8_t port);

// True when a settings reload owes the binary port of a channel a release: its gesture holds a press
// (`gesture_held`), or the port sits at level 1 (`level_high`) and the channel is rebuilt or removed (not `kept`; a
// kept channel keeps its level).
bool owes_release(bool gesture_held, bool level_high, bool kept);

// Drops every owed release (Lua was loaded again: the new objects start released, a release would reach a port that
// is already at 0).
void release_clear(ReleaseList &l);

// True when module `sn` still exists (its owed releases are kept).
using ReleaseKeep = bool (*)(uint32_t sn);

// Drops the owed releases of modules `keep` refuses (a null `keep` drops none); keeps the order of the rest.
// Returns the number dropped.
uint8_t release_prune(ReleaseList &l, ReleaseKeep keep);

// Posts the owed releases in order through `post`; the ones it refuses stay owed, in order, for the next call.
// Returns the number posted.
uint8_t release_flush(ReleaseList &l, ReleasePost post);

} // namespace mqtt_model
