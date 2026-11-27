// beWave hub connection state (docs/gate-alarm/alarm.md 5.1, 5.3, D11): Satel State 0/1 from live system messages
// of the confirmed hub, the hub check, and LastError with its clear rules. Change sequence numbers let the gate
// objects fire OnConnected/OnDisconnected (state_seq) and OnError (error_seq). Not thread-safe; one owning task.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace bewave_map
{

// LastError codes (alarm.md 5.3; 1 documented on Satel, 2-6 openClu's own).
enum class LinkError : std::uint8_t
{
  None = 0,
  Code = 1,      // code mismatch or no local code
  Broker = 2,    // broker refused or unreachable, or MQTT off
  NoLive = 3,    // no live system message within the timeout, or another hub
  Dropped = 4,   // command dropped while State 0
  Refused = 5,   // command refused (switch off, queue full)
  NoSource = 6,  // target without source
};

// Result of Link::confirm_hub.
enum class ConfirmResult : std::uint8_t
{
  Ok,
  NotSeen, // the MAC is not the hub now seen (API: 409)
};

// Result of Link::system_message.
struct SystemResult
{
  bool hub_stored = false; // stored hub changed (store change; first hub seen with no stored hub)
  bool take_state = false; // message is from the stored hub: its state may be taken
};

class Link
{
public:
  // `live_timeout_ms`: State 1 falls to 0 when no live system message arrived for this long.
  explicit Link(std::uint32_t live_timeout_ms) : timeout_ms_(live_timeout_ms) {}

  // Sets the stored hub MAC (loaded mapping); empty = none.
  void set_hub(std::string_view mac) { hub_ = mac; }
  const std::string &hub() const { return hub_; }

  // Broker session up: clears LastError 2 and ends a session error episode.
  void session_up()
  {
    session_error_ = false;
    clear(LinkError::Broker);
  }
  // Broker session lost without an error (connecting): no state change (only the live timeout drops State); ends a
  // session error episode.
  void session_down() { session_error_ = false; }
  // Broker refused or unreachable, or MQTT switched off: LastError 2 on entering the episode only, so a command error
  // set while it lasts stays visible (R-10); the call repeats every loop pass.
  void session_error()
  {
    if (!session_error_)
    {
      session_error_ = true;
      set_error(LinkError::Broker);
    }
  }

  // Feeds one `<P>/system/tx` with its MAC (empty = no mac field: ignored, nothing changes).
  SystemResult system_message(std::string_view mac, bool retained, std::uint32_t now_ms);

  // Accepts `mac` as the hub when it is the MAC now seen; stores it and resumes mapping (State follows the next
  // live message).
  ConfirmResult confirm_hub(std::string_view mac);

  // Applies the live timeout.
  void tick(std::uint32_t now_ms);

  // Sets LastError; error_seq grows when it changes to a non-zero value.
  void set_error(LinkError e);
  // Clears LastError only while it is `e`.
  void clear(LinkError e);

  std::uint8_t state() const { return state_; }
  LinkError last_error() const { return error_; }
  // A hub is stored and no other hub is seen.
  bool hub_ok() const { return !hub_.empty() && !other_; }
  // The MAC of the last system message (shown to the user for confirmation).
  const std::string &seen() const { return seen_; }
  // True while another hub than the stored one is seen.
  bool other_hub() const { return other_; }
  // Time (now_ms clock) of the last live system message of the stored hub; false when none arrived yet.
  bool last_live_ms(std::uint32_t &out) const
  {
    out = last_live_ms_;
    return live_seen_;
  }
  std::uint32_t state_seq() const { return state_seq_; }
  std::uint32_t error_seq() const { return error_seq_; }

private:
  void set_state(std::uint8_t s);

  std::uint32_t timeout_ms_;
  std::string hub_;
  std::string seen_;
  bool other_ = false;
  std::uint8_t state_ = 0;
  LinkError error_ = LinkError::None;
  std::uint32_t last_live_ms_ = 0;
  bool live_seen_ = false;
  std::uint32_t state_seq_ = 0;
  std::uint32_t error_seq_ = 0;
  bool session_error_ = false; // a session error episode is running (LastError 2 already set for it)
};

} // namespace bewave_map
