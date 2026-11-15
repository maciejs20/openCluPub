// Native tests of the telnet NVT layer of the CLU log port (lib/proto/telnet_log telnet_nvt.cpp): opening bytes, output
// encoding (CR LF, CR NUL, 0xFF doubling, 7-bit outside binary), option negotiation, echo, the log shell line rule
// and the accept rule, against the CLU 5.13.02 telnet device in the dump.
// Run: bash .claude/skills/openclu-coding/test.sh test_telnet_nvt

#include <unity.h>
#include "telnet_nvt.h"
#include <cstdint>
#include <string>
#include <vector>

namespace
{

telnetlog::Nvt g_nvt;
std::uint8_t g_reply[telnetlog::kReplyMax];
std::size_t g_reply_len = 0;

// Bytes as a std::string for exact comparisons.
std::string bytes(std::initializer_list<int> list)
{
  std::string out;
  for (const int b : list)
  {
    out.push_back(static_cast<char>(b));
  }
  return out;
}

// Feeds `in` byte by byte; returns the events and appends the raw replies to `replies`.
std::vector<telnetlog::InputEvent> feed(const std::string &in, std::string &replies)
{
  std::vector<telnetlog::InputEvent> events;
  for (const char c : in)
  {
    events.push_back(g_nvt.feed(static_cast<std::uint8_t>(c), g_reply, g_reply_len));
    replies.append(reinterpret_cast<const char *>(g_reply), g_reply_len);
  }
  return events;
}

// Encodes all of `text` with the current session state, as one write (`unit` Text) or one write per byte.
std::string encode(const std::string &text, telnetlog::WriteUnit unit = telnetlog::WriteUnit::Text)
{
  std::string out;
  std::size_t pos = 0;
  std::uint8_t buf[64];
  while (pos < text.size())
  {
    const std::size_t n = g_nvt.encode(text, pos, buf, sizeof buf, unit);
    out.append(reinterpret_cast<const char *>(buf), n);
  }
  return out;
}

// Counts `event` in `events`.
int count(const std::vector<telnetlog::InputEvent> &events, telnetlog::InputEvent event)
{
  int n = 0;
  for (const auto e : events)
  {
    n += e == event ? 1 : 0;
  }
  return n;
}

} // namespace

// Fresh session for every test (opening bytes discarded).
void setUp()
{
  std::uint8_t buf[telnetlog::kOpenBytes];
  g_nvt.open(buf, sizeof buf);
  g_reply_len = 0;
}

// Nothing to release.
void tearDown() {}

// The CLU opens with IAC WILL SGA, IAC DO SGA, IAC WILL ECHO, IAC WILL BINARY, IAC DO BINARY; too small a buffer
// gets nothing.
void test_open_bytes()
{
  std::uint8_t buf[telnetlog::kOpenBytes];
  const std::size_t n = g_nvt.open(buf, sizeof buf);
  TEST_ASSERT_EQUAL_size_t(15, n);
  const std::string got(reinterpret_cast<const char *>(buf), n);
  TEST_ASSERT_TRUE(got == bytes({255, 251, 3, 255, 253, 3, 255, 251, 1, 255, 251, 0, 255, 253, 0}));
  TEST_ASSERT_FALSE(g_nvt.remote_binary());
  TEST_ASSERT_FALSE(g_nvt.local_echo());
  std::uint8_t small[14];
  TEST_ASSERT_EQUAL_size_t(0, g_nvt.open(small, sizeof small));
}

// Outside binary mode: LF -> CR LF, CR LF kept, lone CR -> CR NUL (also at the end), 0xFF and bytes >= 0x80 dropped.
void test_encode_text_mode()
{
  TEST_ASSERT_TRUE(encode("a\nb") == "a\r\nb");
  TEST_ASSERT_TRUE(encode("x\r\ny") == "x\r\ny");
  TEST_ASSERT_TRUE(encode("a\rb") == bytes({'a', 13, 0, 'b'}));
  TEST_ASSERT_TRUE(encode("a\r") == bytes({'a', 13, 0}));
  TEST_ASSERT_TRUE(encode(bytes({'a', 255, 'b'})) == "ab");
  TEST_ASSERT_TRUE(encode("\xC5\xBC!") == "!");
  TEST_ASSERT_TRUE(encode("") == "");
}

// Port 24 (one CLU write per byte): every CR is CR NUL, also before LF; the bytes of the real CLU `dir` line and of
// `read a:\CONFIG.TXT` (capture 2026-10-18); LF alone stays CR LF (the `ver` line).
void test_encode_byte_writes_like_clu_shell()
{
  using telnetlog::WriteUnit;
  TEST_ASSERT_TRUE(encode("CONFIG.TXT\r\n", WriteUnit::Byte) == bytes({'C', 'O', 'N', 'F', 'I', 'G', '.', 'T', 'X',
                                                                     'T', 13, 0, 13, 10}));
  TEST_ASSERT_TRUE(encode("00000000\r\n0d1cef01\r\n", WriteUnit::Byte) ==
                   std::string("00000000\r") + std::string(1, '\0') + "\r\n0d1cef01\r" + std::string(1, '\0') +
                       "\r\n");
  TEST_ASSERT_TRUE(encode("5.15.24-2635-0-g84d87dde \n", WriteUnit::Byte) == "5.15.24-2635-0-g84d87dde \r\n");
  TEST_ASSERT_TRUE(encode("x\r\ny", WriteUnit::Text) == "x\r\ny");
}

// After IAC WILL BINARY from the client (answered with IAC DO BINARY): 0xFF doubled, 8-bit bytes kept, LF -> CR LF.
void test_encode_binary_mode()
{
  std::string replies;
  feed(bytes({255, 251, 0}), replies);
  TEST_ASSERT_TRUE(replies == bytes({255, 253, 0}));
  TEST_ASSERT_TRUE(g_nvt.remote_binary());
  TEST_ASSERT_TRUE(encode(bytes({'a', 255, 'b'})) == bytes({'a', 255, 255, 'b'}));
  TEST_ASSERT_TRUE(encode("\xC5\xBC\n") == "\xC5\xBC\r\n");
  TEST_ASSERT_TRUE(encode("a\rb") == bytes({'a', 13, 0, 'b'}));
}

// encode() stops when less than two bytes are free and continues from `pos`.
void test_encode_partial_output()
{
  const std::string text = "ab\n";
  std::size_t pos = 0;
  std::uint8_t buf[3];
  TEST_ASSERT_EQUAL_size_t(2, g_nvt.encode(text, pos, buf, sizeof buf));
  TEST_ASSERT_EQUAL_size_t(2, pos);
  TEST_ASSERT_EQUAL_size_t(2, g_nvt.encode(text, pos, buf, sizeof buf));
  TEST_ASSERT_EQUAL_UINT8(13, buf[0]);
  TEST_ASSERT_EQUAL_UINT8(10, buf[1]);
  TEST_ASSERT_EQUAL_size_t(3, pos);
  TEST_ASSERT_EQUAL_size_t(0, g_nvt.encode(text, pos, buf, 1));
}

// DO/WILL for SGA and BINARY are answered once; unknown options are refused; DONT/WONT turn an active option off.
void test_negotiation_replies()
{
  std::string r;
  feed(bytes({255, 253, 3}), r);
  TEST_ASSERT_TRUE(r == bytes({255, 251, 3}));
  r.clear();
  feed(bytes({255, 253, 3}), r);
  TEST_ASSERT_TRUE(r.empty());
  feed(bytes({255, 251, 3}), r);
  TEST_ASSERT_TRUE(r == bytes({255, 253, 3}));
  r.clear();
  feed(bytes({255, 253, 24}), r);
  TEST_ASSERT_TRUE(r == bytes({255, 252, 24}));
  r.clear();
  feed(bytes({255, 251, 31}), r);
  TEST_ASSERT_TRUE(r == bytes({255, 254, 31}));
  r.clear();
  feed(bytes({255, 254, 3}), r);
  TEST_ASSERT_TRUE(r == bytes({255, 252, 3}));
  r.clear();
  feed(bytes({255, 254, 3}), r);
  TEST_ASSERT_TRUE(r.empty());
  feed(bytes({255, 251, 0}), r);
  r.clear();
  feed(bytes({255, 252, 0}), r);
  TEST_ASSERT_TRUE(r == bytes({255, 254, 0}));
  TEST_ASSERT_FALSE(g_nvt.remote_binary());
  r.clear();
  feed(bytes({255, 252, 2}), r);
  feed(bytes({255, 254, 7}), r);
  TEST_ASSERT_TRUE(r.empty());
}

// ECHO: DO ECHO turns the CLU echo on (WILL ECHO); WILL ECHO from the client is then refused with DONT; the other
// way round DO ECHO gets WONT.  Echo sends typed characters back and a backspace as "\b \b".
void test_echo_negotiation_and_echo()
{
  std::string r;
  feed(bytes({255, 253, 1}), r);
  TEST_ASSERT_TRUE(r == bytes({255, 251, 1}));
  TEST_ASSERT_TRUE(g_nvt.local_echo());
  r.clear();
  feed(bytes({255, 251, 1}), r);
  TEST_ASSERT_TRUE(r == bytes({255, 254, 1}));
  r.clear();
  feed("a", r);
  TEST_ASSERT_TRUE(r == "a");
  r.clear();
  feed(bytes({8}), r);
  TEST_ASSERT_TRUE(r == bytes({8, ' ', 8}));
  r.clear();
  feed(bytes({13, 10}), r);
  TEST_ASSERT_TRUE(r == bytes({13, 10}));

  setUp();
  r.clear();
  feed(bytes({255, 251, 1}), r);
  TEST_ASSERT_TRUE(r == bytes({255, 253, 1}));
  r.clear();
  feed(bytes({255, 253, 1}), r);
  TEST_ASSERT_TRUE(r == bytes({255, 252, 1}));
  TEST_ASSERT_FALSE(g_nvt.local_echo());
  r.clear();
  feed("a", r);
  TEST_ASSERT_TRUE(r.empty());
}

// A line ends on CR LF, CR NUL, a bare LF, or the 80th character; nothing before that.
void test_line_rule()
{
  std::string r;
  auto ev = feed("abc\r\n", r);
  TEST_ASSERT_EQUAL_INT(1, count(ev, telnetlog::InputEvent::Line));
  TEST_ASSERT_TRUE(ev.back() == telnetlog::InputEvent::Line);
  ev = feed(bytes({'x', 13, 0}), r);
  TEST_ASSERT_TRUE(ev.back() == telnetlog::InputEvent::Line);
  ev = feed("y\n", r);
  TEST_ASSERT_TRUE(ev.back() == telnetlog::InputEvent::Line);
  ev = feed(std::string(79, 'z'), r);
  TEST_ASSERT_EQUAL_INT(0, count(ev, telnetlog::InputEvent::Line));
  ev = feed("z", r);
  TEST_ASSERT_TRUE(ev.back() == telnetlog::InputEvent::Line);
  ev = feed(std::string(78, 'z'), r);
  TEST_ASSERT_EQUAL_INT(0, count(ev, telnetlog::InputEvent::Line));
  ev = feed("z", r);
  TEST_ASSERT_TRUE(ev.back() == telnetlog::InputEvent::Line);
  TEST_ASSERT_TRUE(r.empty());
}

// CR followed by another byte fails the read: a partial line is returned as a line, an empty one ends the shell.
void test_cr_followed_by_other_byte()
{
  std::string r;
  auto ev = feed(bytes({'a', 13, 'b'}), r);
  TEST_ASSERT_TRUE(ev.back() == telnetlog::InputEvent::Line);
  ev = feed("c", r);
  TEST_ASSERT_TRUE(ev.back() == telnetlog::InputEvent::End);
}

// Commands without data: negotiation bytes, IAC IAC outside binary and 8-bit bytes in text mode make no line; AYT
// asks for the banner; EC delivers a backspace.
void test_commands_are_not_data()
{
  std::string r;
  auto ev = feed(bytes({255, 251, 3, 255, 255, 0xC5}), r);
  TEST_ASSERT_EQUAL_INT(0, count(ev, telnetlog::InputEvent::Line));
  TEST_ASSERT_TRUE(g_nvt.feed(255, g_reply, g_reply_len) == telnetlog::InputEvent::None);
  TEST_ASSERT_TRUE(g_nvt.feed(246, g_reply, g_reply_len) == telnetlog::InputEvent::Ayt);
  TEST_ASSERT_TRUE(telnetlog::kAytText == "\nRTCS Telnet server online.\n");
  ev = feed(std::string(78, 'q'), r);
  ev = feed(bytes({255, 247}), r);
  TEST_ASSERT_TRUE(ev.back() == telnetlog::InputEvent::None);
  ev = feed("q", r);
  TEST_ASSERT_TRUE(ev.back() == telnetlog::InputEvent::Line);
}

// Binary both ways: CR becomes a line end at once, IAC IAC is a data byte, 8-bit bytes are data.
void test_input_binary_both_ways()
{
  std::string r;
  feed(bytes({255, 253, 0, 255, 251, 0}), r);
  TEST_ASSERT_TRUE(r == bytes({255, 251, 0, 255, 253, 0}));
  auto ev = feed(bytes({13}), r);
  TEST_ASSERT_TRUE(ev.back() == telnetlog::InputEvent::Line);
  ev = feed(bytes({10}), r);
  TEST_ASSERT_TRUE(ev.back() == telnetlog::InputEvent::None);
  ev = feed(std::string(78, 'q'), r);
  ev = feed(bytes({255, 255}), r);
  TEST_ASSERT_TRUE(ev.back() == telnetlog::InputEvent::None);
  ev = feed(bytes({0xC5}), r);
  TEST_ASSERT_TRUE(ev.back() == telnetlog::InputEvent::Line);
}

// Local binary only: a byte with bit 0x40 or 0x10 is dropped (CLU mask 0x50), others are data.
void test_input_local_binary_only()
{
  std::string r;
  feed(bytes({255, 253, 0}), r);
  auto ev = feed(std::string(79, ' '), r);
  TEST_ASSERT_EQUAL_INT(0, count(ev, telnetlog::InputEvent::Line));
  ev = feed("a", r);
  TEST_ASSERT_TRUE(ev.back() == telnetlog::InputEvent::None);
  ev = feed(" ", r);
  TEST_ASSERT_TRUE(ev.back() == telnetlog::InputEvent::Line);
}

// A new client is aborted when one exists or logging is off.
void test_accept_decision()
{
  using telnetlog::AcceptDecision;
  TEST_ASSERT_TRUE(telnetlog::accept_decision(true, false) == AcceptDecision::Accept);
  TEST_ASSERT_TRUE(telnetlog::accept_decision(true, true) == AcceptDecision::Abort);
  TEST_ASSERT_TRUE(telnetlog::accept_decision(false, false) == AcceptDecision::Abort);
  TEST_ASSERT_TRUE(telnetlog::accept_decision(false, true) == AcceptDecision::Abort);
}

// The shell's closing text, encoded for a text-mode client.
void test_terminate_text()
{
  TEST_ASSERT_TRUE(encode(std::string(telnetlog::kTerminateText)) == "\r\n\r\nTerminating shell.\r\n");
}

// delivered(): a data byte, CR/LF and the backspace of IAC EC are reported; negotiation and a CR waiting for its
// pair report nothing.
void test_delivered_char()
{
  telnetlog::Nvt nvt;
  std::uint8_t open_bytes[telnetlog::kOpenBytes];
  nvt.open(open_bytes, sizeof open_bytes);
  std::uint8_t reply[telnetlog::kReplyMax];
  std::size_t reply_len = 0;
  std::uint8_t c = 0;
  nvt.feed('a', reply, reply_len);
  TEST_ASSERT_TRUE(nvt.delivered(c));
  TEST_ASSERT_EQUAL_UINT8('a', c);
  nvt.feed(telnetlog::kIac, reply, reply_len);
  TEST_ASSERT_FALSE(nvt.delivered(c));
  nvt.feed(telnetlog::kEraseChar, reply, reply_len);
  TEST_ASSERT_TRUE(nvt.delivered(c));
  TEST_ASSERT_EQUAL_UINT8(8, c);
  nvt.feed('\r', reply, reply_len);
  TEST_ASSERT_FALSE(nvt.delivered(c));
  nvt.feed('\n', reply, reply_len);
  TEST_ASSERT_TRUE(nvt.delivered(c));
  TEST_ASSERT_EQUAL_UINT8('\n', c);
}

// Runs the telnet NVT tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_open_bytes);
  RUN_TEST(test_encode_text_mode);
  RUN_TEST(test_encode_byte_writes_like_clu_shell);
  RUN_TEST(test_encode_binary_mode);
  RUN_TEST(test_encode_partial_output);
  RUN_TEST(test_negotiation_replies);
  RUN_TEST(test_echo_negotiation_and_echo);
  RUN_TEST(test_line_rule);
  RUN_TEST(test_cr_followed_by_other_byte);
  RUN_TEST(test_commands_are_not_data);
  RUN_TEST(test_input_binary_both_ways);
  RUN_TEST(test_input_local_binary_only);
  RUN_TEST(test_accept_decision);
  RUN_TEST(test_terminate_text);
  RUN_TEST(test_delivered_char);
  return UNITY_END();
}
