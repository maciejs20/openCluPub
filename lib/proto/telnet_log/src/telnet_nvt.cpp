// Telnet NVT layer of the CLU log port (see telnet_nvt.h): opening bytes, output encoding, input decoding with
// option negotiation and echo, the log shell line rule and the accept rule.  Every branch follows the CLU 5.13.02
// dump addresses named in the comments.  Pure logic, tested natively (test_telnet_log).

#include "telnet_nvt.h"

namespace telnetlog
{
namespace
{

constexpr std::uint8_t kCr = '\r';
constexpr std::uint8_t kLf = '\n';
constexpr std::uint8_t kBackspace = 8;
// Mask of the data test in local binary mode without remote binary (ANDS.W R0, R1, #0x50 at 0xcc708): a byte
// with any of these bits is dropped.  Kept as the CLU code has it.
constexpr std::uint8_t kLocalBinaryDropMask = 0x50;

// Appends the three-byte command IAC `cmd` `opt` to `reply`.
void put_command(std::uint8_t cmd, std::uint8_t opt, std::uint8_t *reply, std::size_t &reply_len)
{
  reply[reply_len++] = kIac;
  reply[reply_len++] = cmd;
  reply[reply_len++] = opt;
}

// Appends one byte to `reply`.
void put_byte(std::uint8_t c, std::uint8_t *reply, std::size_t &reply_len)
{
  reply[reply_len++] = c;
}

// Encodes one byte of log text (_io_telnet_write 0xcc35a..0xcc41a with the device flags 1 the open sets) into `out`
// (two bytes free); `next` is the byte after it (0 at the end of the text).  Returns the bytes written.
std::size_t encode_byte(std::uint8_t c, std::uint8_t next, bool binary, std::uint8_t *out)
{
  if (c == kLf)
  {
    // 0xcc3ae: CR, then LF (binary option or flag bit 0).
    out[0] = kCr;
    out[1] = kLf;
    return 2;
  }
  if (c == kCr)
  {
    // 0xcc3d2: CR before LF of the same write is skipped (the LF brings CR LF); another CR becomes CR NUL.
    if (next == kLf)
    {
      return 0;
    }
    out[0] = kCr;
    out[1] = 0;
    return 2;
  }
  if (c == kIac)
  {
    // 0xcc38e: doubled in binary mode, dropped otherwise.
    if (!binary)
    {
      return 0;
    }
    out[0] = kIac;
    out[1] = kIac;
    return 2;
  }
  // 0xcc3f8/0xcc40a: outside binary mode a byte with bit 7 set is dropped.
  if (!binary && (c & 0x80u) != 0)
  {
    return 0;
  }
  out[0] = c;
  return 1;
}

} // namespace

// Accept rule of TELNETSRV_child (0xc6994: a client already registered -> exit; 0xc69ac: logging off -> exit);
// the parent then aborts the connection (RTCS_shutdown flag 0x10 at 0xc693a).
AcceptDecision accept_decision(bool logging_enabled, bool has_client)
{
  if (has_client || !logging_enabled)
  {
    return AcceptDecision::Abort;
  }
  return AcceptDecision::Accept;
}

// Resets the session (all options off, data state, empty line) and writes what the CLU sends when it opens the
// telnet device and sets the ECHO flag: IAC WILL SGA, IAC DO SGA, IAC WILL ECHO, IAC WILL BINARY, IAC DO BINARY.
// Returns the bytes written (0 when `cap` < kOpenBytes).
std::size_t Nvt::open(std::uint8_t *out, std::size_t cap)
{
  *this = Nvt{};
  if (out == nullptr || cap < kOpenBytes)
  {
    return 0;
  }
  std::size_t n = 0;
  // _io_telnet_open: _io_write at 0xcc282 and 0xcc29a.
  put_command(kWill, kOptSga, out, n);
  put_command(kDo, kOptSga, out, n);
  // _io_telnet_ioctl SET_FLAGS (0xcc50c): local echo off and remote echo off -> WILL ECHO only (no DONT ECHO);
  // local binary off -> WILL BINARY; remote binary off -> DO BINARY.  The flags stay off until the client answers.
  put_command(kWill, kOptEcho, out, n);
  put_command(kWill, kOptBinary, out, n);
  put_command(kDo, kOptBinary, out, n);
  return n;
}

// Encodes `text` from `pos` into `out` byte by byte (see encode_byte) while two bytes are free; the byte after the
// text counts as 0 for the CR rule, and so does every next byte with WriteUnit::Byte (each byte its own write).
// Advances `pos` and returns the bytes written.
std::size_t Nvt::encode(std::string_view text, std::size_t &pos, std::uint8_t *out, std::size_t cap,
                        WriteUnit unit) const
{
  std::size_t n = 0;
  while (pos < text.size() && cap - n >= 2)
  {
    const auto c = static_cast<std::uint8_t>(text[pos]);
    const bool same_write = unit == WriteUnit::Text && pos + 1 < text.size();
    const auto next = same_write ? static_cast<std::uint8_t>(text[pos + 1]) : std::uint8_t{0};
    n += encode_byte(c, next, remote_binary(), out + n);
    pos += 1;
  }
  return n;
}

// Processes one received byte in the current input state (_io_telnet_process_char 0xcc674, table at 0xcc68a).
InputEvent Nvt::feed(std::uint8_t byte, std::uint8_t *reply, std::size_t &reply_len)
{
  reply_len = 0;
  has_delivered_ = false;
  switch (state_)
  {
  case State::Data:
    return feed_data(byte, reply, reply_len);
  case State::Iac:
    return feed_iac(byte, reply, reply_len);
  case State::Will:
    state_ = State::Data;
    feed_will(byte, reply, reply_len);
    return InputEvent::None;
  case State::Do:
    state_ = State::Data;
    feed_do(byte, reply, reply_len);
    return InputEvent::None;
  case State::Wont:
    state_ = State::Data;
    feed_wont(byte, reply, reply_len);
    return InputEvent::None;
  case State::Dont:
    state_ = State::Data;
    feed_dont(byte, reply, reply_len);
    return InputEvent::None;
  case State::Cr:
    return feed_cr(byte, reply, reply_len);
  }
  return InputEvent::None;
}

// A character reaches the log shell (_io_fgetline 0xd21b0): LF or CR ends the line, and a character arriving when
// 79 are stored ends the line too and starts the next one (it is pushed back, 0xd21f4).  The character is also
// kept for delivered().  Returns Line or None.
InputEvent Nvt::deliver(std::uint8_t c)
{
  has_delivered_ = true;
  delivered_char_ = c;
  if (c == kLf || c == kCr)
  {
    line_len_ = 0;
    return InputEvent::Line;
  }
  if (line_len_ >= kLineMax)
  {
    line_len_ = 1;
    return InputEvent::Line;
  }
  line_len_ += 1;
  return InputEvent::None;
}

// Data state (0xcc698 with device flags 1).  Without local binary: CR waits for its pair, IAC starts a command,
// bytes with bit 7 are dropped, others are echoed and delivered.  With local binary: CR is delivered as LF (echo
// CR LF), IAC starts a command, and the rest depends on remote binary (0xcc6f8).
InputEvent Nvt::feed_data(std::uint8_t c, std::uint8_t *reply, std::size_t &reply_len)
{
  if (c == kIac)
  {
    state_ = State::Iac;
    return InputEvent::None;
  }
  if (!local_[kOptBinary])
  {
    if (c == kCr)
    {
      // 0xcc71e: echo of CR straight to the socket, then the CR state.
      if (local_echo())
      {
        put_byte(kCr, reply, reply_len);
      }
      state_ = State::Cr;
      return InputEvent::None;
    }
    if ((c & 0x80u) != 0)
    {
      return InputEvent::None;
    }
    echo(c, reply, reply_len);
    return deliver(c);
  }
  if (c == kCr)
  {
    // 0xcc6c4: echo CR LF, deliver LF.
    if (local_echo())
    {
      put_byte(kCr, reply, reply_len);
      put_byte(kLf, reply, reply_len);
    }
    return deliver(kLf);
  }
  if (!remote_binary())
  {
    if ((c & kLocalBinaryDropMask) != 0)
    {
      return InputEvent::None;
    }
  }
  else if (c == kLf)
  {
    // Device flag bit 0 set: LF after the CR translation is dropped.
    return InputEvent::None;
  }
  echo(c, reply, reply_len);
  return deliver(c);
}

// Byte after IAC (0xcc73a): AYT prints the server banner, EC delivers a backspace, WILL/WONT/DO/DONT wait for the
// option, IAC IAC is a data 0xFF only with binary both ways (echoed twice), anything else is ignored.
InputEvent Nvt::feed_iac(std::uint8_t c, std::uint8_t *reply, std::size_t &reply_len)
{
  state_ = State::Data;
  switch (c)
  {
  case kAreYouThere:
    return InputEvent::Ayt;
  case kEraseChar:
    return deliver(kBackspace);
  case kWill:
    state_ = State::Will;
    return InputEvent::None;
  case kWont:
    state_ = State::Wont;
    return InputEvent::None;
  case kDo:
    state_ = State::Do;
    return InputEvent::None;
  case kDont:
    state_ = State::Dont;
    return InputEvent::None;
  case kIac:
    if (!local_[kOptBinary] || !remote_binary())
    {
      return InputEvent::None;
    }
    if (local_echo())
    {
      put_byte(kIac, reply, reply_len);
      put_byte(kIac, reply, reply_len);
    }
    return deliver(kIac);
  default:
    return InputEvent::None;
  }
}

// Byte after CR outside local binary (0xcc8de): NUL delivers CR (echoed), LF delivers LF (echoed), anything else
// makes the read fail with the state left at CR.  A failed read returns the partial line when there is one
// (_io_fgets 0xde2f0); with an empty line fgets returns NULL and the log shell ends.
InputEvent Nvt::feed_cr(std::uint8_t c, std::uint8_t *reply, std::size_t &reply_len)
{
  if (c == 0)
  {
    state_ = State::Data;
    echo(kCr, reply, reply_len);
    return deliver(kCr);
  }
  if (c == kLf)
  {
    state_ = State::Data;
    if (local_echo())
    {
      put_byte(kLf, reply, reply_len);
    }
    return deliver(kLf);
  }
  if (line_len_ > 0)
  {
    line_len_ = 0;
    return InputEvent::Line;
  }
  return InputEvent::End;
}

// IAC WILL `opt` (0xcc7c8): BINARY and SGA are accepted once with DO; ECHO is accepted with DO unless the CLU
// echoes itself (then DONT); other options get DONT.
void Nvt::feed_will(std::uint8_t opt, std::uint8_t *reply, std::size_t &reply_len)
{
  if (opt == kOptBinary || opt == kOptSga)
  {
    if (!remote_[opt])
    {
      remote_[opt] = true;
      put_command(kDo, opt, reply, reply_len);
    }
    return;
  }
  if (opt == kOptEcho)
  {
    if (remote_[kOptEcho])
    {
      return;
    }
    if (local_[kOptEcho])
    {
      put_command(kDont, opt, reply, reply_len);
      return;
    }
    remote_[kOptEcho] = true;
    put_command(kDo, opt, reply, reply_len);
    return;
  }
  put_command(kDont, opt, reply, reply_len);
}

// IAC DO `opt` (0xcc82c): BINARY and SGA are accepted once with WILL; ECHO is accepted with WILL unless the
// client echoes (then WONT); other options get WONT.
void Nvt::feed_do(std::uint8_t opt, std::uint8_t *reply, std::size_t &reply_len)
{
  if (opt == kOptBinary || opt == kOptSga)
  {
    if (!local_[opt])
    {
      local_[opt] = true;
      put_command(kWill, opt, reply, reply_len);
    }
    return;
  }
  if (opt == kOptEcho)
  {
    if (local_[kOptEcho])
    {
      return;
    }
    if (remote_[kOptEcho])
    {
      put_command(kWont, opt, reply, reply_len);
      return;
    }
    local_[kOptEcho] = true;
    put_command(kWill, opt, reply, reply_len);
    return;
  }
  put_command(kWont, opt, reply, reply_len);
}

// IAC WONT `opt` (0xcc85c): an option 0..3 the client did is turned off with DONT; others are ignored.
void Nvt::feed_wont(std::uint8_t opt, std::uint8_t *reply, std::size_t &reply_len)
{
  if (opt >= 4 || !remote_[opt])
  {
    return;
  }
  remote_[opt] = false;
  put_command(kDont, opt, reply, reply_len);
}

// IAC DONT `opt` (0xcc8c2): an option 0..3 the CLU did is turned off with WONT; others are ignored.
void Nvt::feed_dont(std::uint8_t opt, std::uint8_t *reply, std::size_t &reply_len)
{
  if (opt >= 4 || !local_[opt])
  {
    return;
  }
  local_[opt] = false;
  put_command(kWont, opt, reply, reply_len);
}

// Echo of a delivered character while the CLU echoes (_io_telnet_echo 0xcc63e): backspace as "\b \b", other bytes
// as they are; raw to the socket.
void Nvt::echo(std::uint8_t c, std::uint8_t *reply, std::size_t &reply_len) const
{
  if (!local_echo())
  {
    return;
  }
  if (c == kBackspace)
  {
    put_byte(kBackspace, reply, reply_len);
    put_byte(' ', reply, reply_len);
  }
  put_byte(c, reply, reply_len);
}

} // namespace telnetlog
