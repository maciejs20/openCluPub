#pragma once

// Test helpers of the IO_MODULE_DIN_8 model (lib/tfbus/tfbus_io8) for the native suite test_tfbus_io8: a sink that
// collects every transmitted frame, record builders and the frame bytes of a reply.  Test-only.

#include <cstdint>
#include <initializer_list>
#include <vector>

#include "tfbus_io8.h"
#include "tfbus_link.h"
#include "tfbus_xor.h"

namespace io8rig
{

namespace tl = tfbus::link;
using Bytes = std::vector<uint8_t>;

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

// The bytes of a frame.
inline Bytes bytes_of(const tl::Frame &f)
{
  return Bytes(f.bytes.begin(), f.bytes.begin() + f.len);
}

// Appends the XOR to the bytes.
inline Bytes with_xor(Bytes b)
{
  b.push_back(tl::xor_of(b.data(), b.size()));
  return b;
}

// A record over `data` (kept by the caller): type, byte_nr = data size, bit_nr.
inline tl::Record record(uint8_t type, const Bytes &data, uint8_t bit_nr = 0)
{
  return tl::Record{ type, static_cast<uint8_t>(data.size()), bit_nr, data.data() };
}

}  // namespace io8rig
