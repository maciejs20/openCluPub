#pragma once

// Telnet NVT layer of the CLU log port (port 23), taken from the CLU 5.13.02 dump (MQX RTCS telnet device and
// the log shell): the bytes sent when a session opens, the encoding of log text for the client, the decoding of
// received bytes with option negotiation and local echo, the line rule of the log shell and the accept decision.
// Pure logic, no sockets; the telnet server of the grenton task owns one Nvt per session and calls it from the
// grenton task only.
//
// Sources (docs/non-free/clu-firmware/dump/dump_CLU_ZWAVE_2-19-1-3-5.13.02-2419):
//  - _io_telnet_open 0xcc240..0xcc2a0: IAC WILL SGA, IAC DO SGA (the _io_write at 0xcc282 and 0xcc29a);
//  - TELNETSRV_child 0xc6a02: IO_IOCTL_SERIAL_SET_FLAGS(ECHO) -> _io_telnet_ioctl 0xcc50c..0xcc582:
//    IAC WILL ECHO, IAC WILL BINARY, IAC DO BINARY while the options are still off;
//  - _io_telnet_write 0xcc34c..0xcc424: LF -> CR LF, CR -> CR NUL (CR LF kept), 0xFF doubled in binary mode,
//    0xFF and bytes >= 0x80 dropped outside binary mode;
//  - _io_telnet_process_char 0xcc674..0xcc920 and _io_telnet_echo 0xcc63e: input states and replies;
//  - _io_fgetline 0xd218c: a line ends on LF or CR or after 79 characters (Shell CMD_LINE of 80 bytes);
//  - Shell 0xdd7d8..0xdd83c (SHELL_MODE_OUTPUT_ONLY): after each line the session ends when logging is off;
//    on exit "\n" "\n" "Terminating shell.\n" (0xdd98e, 0xdd9c2, 0xddb36);
//  - TELNETSRV_child 0xc6994..0xc69bc and TELNETSRV_task 0xc693a: a new debug client is aborted
//    (RTCS_shutdown with flag 0x10) when a client already exists or logging is off.

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace telnetlog
{

// Telnet command and option codes (RFC 854/855) used by the CLU.
constexpr std::uint8_t kIac = 0xFF;
constexpr std::uint8_t kDont = 0xFE;
constexpr std::uint8_t kDo = 0xFD;
constexpr std::uint8_t kWont = 0xFC;
constexpr std::uint8_t kWill = 0xFB;
constexpr std::uint8_t kEraseChar = 0xF7;
constexpr std::uint8_t kAreYouThere = 0xF6;
constexpr std::uint8_t kOptBinary = 0;
constexpr std::uint8_t kOptEcho = 1;
constexpr std::uint8_t kOptSga = 3;

// Bytes the CLU sends when a session opens (see the sources above).
constexpr std::size_t kOpenBytes = 15;

// Line limit of the log shell: fgets into the 80-byte CMD_LINE keeps 79 characters (0xdd7e4, 0xd219a).
constexpr std::size_t kLineMax = 79;

// Text the log shell prints when it ends (goes through encode() like the log text).
constexpr std::string_view kTerminateText = "\n\nTerminating shell.\n";

// Text the telnet device prints on IAC AYT (?_5 at 0xcc934, written through the telnet device).
constexpr std::string_view kAytText = "\nRTCS Telnet server online.\n";

// Most raw bytes one received byte can produce (echo "\b \b" or one negotiation reply).
constexpr std::size_t kReplyMax = 4;

// What happens to a new connection on the log port.
enum class AcceptDecision : std::uint8_t
{
  Accept,
  Abort
};

// Accept rule of TELNETSRV_child: abort when a client already exists or logging is off.
AcceptDecision accept_decision(bool logging_enabled, bool has_client);

// Result of one received byte for the server.
enum class InputEvent : std::uint8_t
{
  None,       // nothing for the server (raw replies may still be in the reply buffer)
  Line,       // the log shell got a line: the server checks whether logging is still on
  Ayt,        // send kAytText through encode()
  End         // the read failed with no partial line: the log shell ends
};

// How the CLU hands the text to _io_telnet_write, which skips a CR only when the NEXT byte of the same write is LF
// (0xcc3de): Text = the whole text in one write (a CR before LF is skipped, the LF brings CR LF); Byte = one write
// per byte, as MQX printf (_io_doprint -> _io_fputc) does for the port 24 shell, so every CR becomes CR NUL and a
// source "\r\n" goes out as CR NUL CR LF (real CLU 5.15.24 capture of `dir` and `read`, 2026-10-18).
enum class WriteUnit : std::uint8_t
{
  Text,
  Byte,
};

// Telnet session state of one client: option flags as in the CLU device context, input state and line length.
class Nvt
{
public:
  // Resets the session and writes the opening bytes to `out` (at least kOpenBytes); returns the count.
  std::size_t open(std::uint8_t *out, std::size_t cap);

  // Encodes `text` from `pos` for the client into `out` and advances `pos`; stops when `out` has less than two
  // free bytes or the text ends.  `unit`: see WriteUnit.  Returns the bytes written.
  std::size_t encode(std::string_view text, std::size_t &pos, std::uint8_t *out, std::size_t cap,
                     WriteUnit unit = WriteUnit::Text) const;

  // Processes one received byte; raw bytes to send at once (negotiation replies, echo) go to `reply`
  // (kReplyMax bytes) with their count in `reply_len`.
  InputEvent feed(std::uint8_t byte, std::uint8_t *reply, std::size_t &reply_len);

  // True when the client agreed to send binary (IAC WILL BINARY): the output is 8-bit with 0xFF doubled.
  bool remote_binary() const { return remote_[kOptBinary]; }
  // True when the server echoes (the client asked IAC DO ECHO).
  bool local_echo() const { return local_[kOptEcho]; }

  // The character the last feed() delivered to the reader (data byte, CR/LF line end, backspace from EC); false
  // when it delivered none (negotiation, CR waiting for its pair, a failed read).  The service shell of port 24
  // builds its own line from these characters.
  bool delivered(std::uint8_t &c) const
  {
    c = delivered_char_;
    return has_delivered_;
  }

private:
  enum class State : std::uint8_t
  {
    Data,
    Iac,
    Will,
    Do,
    Wont,
    Dont,
    Cr
  };

  InputEvent deliver(std::uint8_t c);
  InputEvent feed_data(std::uint8_t c, std::uint8_t *reply, std::size_t &reply_len);
  InputEvent feed_iac(std::uint8_t c, std::uint8_t *reply, std::size_t &reply_len);
  InputEvent feed_cr(std::uint8_t c, std::uint8_t *reply, std::size_t &reply_len);
  void feed_will(std::uint8_t opt, std::uint8_t *reply, std::size_t &reply_len);
  void feed_do(std::uint8_t opt, std::uint8_t *reply, std::size_t &reply_len);
  void feed_wont(std::uint8_t opt, std::uint8_t *reply, std::size_t &reply_len);
  void feed_dont(std::uint8_t opt, std::uint8_t *reply, std::size_t &reply_len);
  void echo(std::uint8_t c, std::uint8_t *reply, std::size_t &reply_len) const;

  // Options 0..3 the client does ([+0x8..+0xb] in the CLU device context) and the CLU does ([+0xc..+0xf]).
  bool remote_[4] = {};
  bool local_[4] = {};
  State state_ = State::Data;
  std::size_t line_len_ = 0;
  bool has_delivered_ = false;
  std::uint8_t delivered_char_ = 0;
};

} // namespace telnetlog
