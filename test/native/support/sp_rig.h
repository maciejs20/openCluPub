#pragma once

// Test rig of the SmartPanel module model (lib/tfbus/tfbus_smartpanel) for the native suites test_tfbus_smartpanel*:
// the model behind a SmartPanel tfbus_link Link with the house panel's SN 250006139 (docs/tf-bus/README.md §2), a
// sink collecting every transmitted frame, the owner rules of src/tfbus (a reset request resets link and model; poll
// both; wait min(ms_to_next_poll)) and frame builders.  Test-only; one rig per test.

#include <unity.h>

#include <cstdint>
#include <initializer_list>
#include <memory>
#include <vector>

#include "tfbus_link.h"
#include "tfbus_smartpanel.h"
#include "tfbus_xor.h"

namespace sprig
{

namespace sp = tfbus::smartpanel;
namespace tl = tfbus::link;
using Bytes = std::vector<uint8_t>;

// The house panel at address 5 (docs/tf-bus/README.md §2).
constexpr uint32_t kSn = 250006139;
constexpr uint8_t kAddr = 5;

// Appends the XOR to the bytes.
inline Bytes with_xor(Bytes b)
{
  b.push_back(tfbus::link::xor_of(b.data(), b.size()));
  return b;
}

// ACK and "ACK 0".
inline Bytes ack() { return {0xAA, 0x00, 0x01, 0xAB}; }
inline Bytes nack() { return {0xAA, 0x00, 0x00, 0xAA}; }

// Status reply `AA 00 0E <13 B> XOR`.
inline Bytes block(std::initializer_list<uint8_t> data)
{
  Bytes b{0xAA, 0x00, 0x0E};
  b.insert(b.end(), data.begin(), data.end());
  b.resize(16, 0);
  return with_xor(b);
}

// Request to the panel's address: code and payload (padded with zeros to `len`).
inline Bytes request(uint8_t code, std::initializer_list<uint8_t> payload = {}, std::size_t len = 0)
{
  Bytes b{0xAA, kAddr, code};
  b.insert(b.end(), payload.begin(), payload.end());
  if (len != 0)
  {
    b.resize(3 + len, 0);
  }
  return with_xor(b);
}

// 0x31 sub-command (22 payload bytes).
inline Bytes cmd31(std::initializer_list<uint8_t> payload) { return request(0x31, payload, 22); }

// 0x30 text: button, id, text.
inline Bytes cmd30(uint8_t button, uint8_t id, const char *text)
{
  Bytes b{0xAA, kAddr, 0x30, button, id};
  for (const char *c = text; *c != 0; ++c)
  {
    b.push_back(static_cast<uint8_t>(*c));
  }
  b.resize(3 + 22, 0);
  return with_xor(b);
}

// SETLOCADDR of the panel's SN to address 5 (broadcast).
inline Bytes setlocaddr()
{
  return with_xor({0xAA, 0xFF, 0x02, static_cast<uint8_t>(kSn), static_cast<uint8_t>(kSn >> 8),
                   static_cast<uint8_t>(kSn >> 16), static_cast<uint8_t>(kSn >> 24), kAddr});
}

// Collects the transmitted frames.
struct Sink : tl::ReplySink
{
  std::vector<Bytes> sent;

  // Stores a copy of the frame.
  void send(const tl::Frame &frame) noexcept override
  {
    sent.emplace_back(frame.bytes.begin(), frame.bytes.begin() + frame.len);
  }
};

// Reset time of a rig whose UI starts at t = 0: the module's tick 0 comes kBootMs after the reset, the first
// `ui_task` pass ends kBootSdMs later and starts the logo (the timings of the tests count from there).
constexpr uint32_t kBootAt = 0u - (sp::detail::kBootMs + sp::detail::kBootSdMs);

// Model, link and sink with the owner rules.
struct Rig
{
  Sink sink;
  std::unique_ptr<sp::Model> model;
  std::unique_ptr<tl::Link> link;
  uint32_t t = 0;
  int resets = 0;

  // Power-on (reset) at t0 with an optional stored flash copy; the link starts at the module's tick 0.
  explicit Rig(const sp::FlashCopy *stored = nullptr, uint32_t t0 = kBootAt)
      : model(std::make_unique<sp::Model>(stored, t0)),
        link(std::make_unique<tl::Link>(kSn, tl::kIdentitySmartPanel, *model, sink, model->tick_origin())), t(t0)
  {
  }

  // One owner wake at the current time: link poll (SEEK reply, receive reset) and model poll.
  void poll_once()
  {
    link->poll(t);
    model->poll(t, sink);
  }

  // Runs the owner loop up to `until` (inclusive), waking at every deadline; fails on a busy loop.
  void run_to(uint32_t until)
  {
    int zeros = 0;
    while (true)
    {
      poll_once();
      const uint32_t a = link->ms_to_next_poll(t);
      const uint32_t b = model->ms_to_next_poll(t);
      const uint32_t n = a < b ? a : b;
      if (n == 0)
      {
        TEST_ASSERT_LESS_THAN_INT(50, ++zeros);
        continue;
      }
      zeros = 0;
      if (static_cast<int32_t>(t - until) >= 0)
      {
        return;
      }
      t = (until - t < n) ? until : t + n;
    }
  }

  // Runs to `at`, feeds the frame there (nothing while the module is not running; a reset request resets the model
  // and restarts the link at the model's tick 0) and returns the frames it caused.
  std::vector<Bytes> send(const Bytes &frame, uint32_t at)
  {
    run_to(at);
    sink.sent.clear();
    for (const uint8_t b : frame)
    {
      if (!model->running(t))
      {
        continue;
      }
      const tl::Outcome o = link->on_byte(b, t);
      if (o.reset_request)
      {
        model->reset(t);
        link->reset(model->tick_origin());
        ++resets;
      }
    }
    std::vector<Bytes> out = sink.sent;
    sink.sent.clear();
    return out;
  }

  // The single reply of a frame (fails when it is not exactly one).
  Bytes reply(const Bytes &frame, uint32_t at)
  {
    const std::vector<Bytes> r = send(frame, at);
    TEST_ASSERT_EQUAL_UINT32(1, r.size());
    return r[0];
  }

  // Runs to `at`, then a key input there.
  void key(uint8_t q, bool pressed, uint32_t at)
  {
    run_to(at);
    model->key(q, pressed, t);
  }

  // STATUS at `at`, its reply.
  Bytes status(uint32_t at) { return reply(request(0x04), at); }
};

// Checks two frames byte by byte.
inline void assert_frame(const Bytes &want, const Bytes &got)
{
  TEST_ASSERT_EQUAL_UINT32(want.size(), got.size());
  TEST_ASSERT_EQUAL_HEX8_ARRAY(want.data(), got.data(), want.size());
}

// Page field 0x31 sub 0x12: page, field, object, data bytes.
inline Bytes page_field(uint8_t page, uint8_t field, uint8_t obj, std::initializer_list<uint8_t> data)
{
  Bytes b{0xAA, kAddr, 0x31, 0x12, page, field, obj};
  b.insert(b.end(), data.begin(), data.end());
  b.resize(3 + 22, 0);
  return with_xor(b);
}

// Page text field (1 page name, 4 object name, 6 custom icon).
inline Bytes page_text(uint8_t page, uint8_t field, uint8_t obj, const char *text)
{
  Bytes b{0xAA, kAddr, 0x31, 0x12, page, field, obj};
  for (const char *c = text; *c != 0; ++c)
  {
    b.push_back(static_cast<uint8_t>(*c));
  }
  b.resize(3 + 22, 0);
  return with_xor(b);
}

// A buttons page 1 (objects 1..4 = buttons 1..4) and pages 2..4 off, from `at` one frame every 3 ms; returns the
// time after the last frame.  The configuration is complete with the 4th type.
inline uint32_t configure_buttons(Rig &r, uint32_t at)
{
  for (uint8_t o = 1; o <= 4; ++o)
  {
    r.reply(page_field(1, 3, o, {o}), at);
    at += 3;
  }
  r.reply(page_field(1, 0, 0, {1}), at);
  for (uint8_t p = 2; p <= 4; ++p)
  {
    at += 3;
    r.reply(page_field(p, 0, 0, {0}), at);
  }
  return at + 3;
}

// Page types t[0..3] for pages 1..4 (objects of every page = buttons 1..4 per quarter), from `at` one frame every
// 3 ms (types last, page 1 first); returns the time after the last frame.
inline uint32_t configure_pages(Rig &r, uint32_t at, std::initializer_list<uint8_t> types)
{
  for (uint8_t p = 1; p <= 4; ++p)
  {
    for (uint8_t o = 1; o <= 4; ++o)
    {
      r.reply(page_field(p, 3, o, {o}), at);
      at += 3;
    }
  }
  uint8_t p = 1;
  for (const uint8_t t : types)
  {
    r.reply(page_field(p++, 0, 0, {t}), at);
    at += 3;
  }
  return at;
}

// Keeps the CLU contact: STATUS every `step` ms from `from` to `to` (replies dropped).
inline void keep_contact(Rig &r, uint32_t from, uint32_t to, uint32_t step = 1000)
{
  for (uint32_t at = from; at <= to; at += step)
  {
    r.send(request(0x04), at);
  }
}

}  // namespace sprig
