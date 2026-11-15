#pragma once

// The TF-Bus module update file of `update` (tfbus_update_request dump:380026, tfbus_check_file dump:379787,
// tfbus_update_process dump:380191): the 46-byte ASCII header of a:\TFBUS_UPDATE.FW, the MD5 the CLU checks over the
// rest of the file and the line the CLU prints for every 16 bytes it sends to the modules.  Pure logic (with a
// self-contained MD5, RFC 1321), any thread; the shell keeps the state in its job.

#include <cstddef>
#include <cstdint>

namespace telnetshell
{

// File the CLU opens (string ?_0 at 0x369e8 of the dump).
constexpr const char *kUpdateFileName = "TFBUS_UPDATE.FW";
// Header size: one fread of 46 bytes (tfbus_check_file 0xc5648).
constexpr std::size_t kUpdateHeaderLen = 46;
// Bytes of one module write: _io_read of 16 in tfbus_update_process (0xc5926).
constexpr std::size_t kUpdateChunk = 16;

// upd_ctx.meta: class, type and hardware version of the target modules (2 hex characters each at 0, 2, 4), the
// application length (8 at 6) and its MD5 (16 bytes as 32 hex characters at 14), each field parsed with strtoul(16).
struct UpdateHeader
{
  std::uint8_t dev_class = 0;
  std::uint8_t dev_type = 0;
  std::uint8_t dev_hw = 0;
  std::uint32_t len = 0;
  std::uint8_t hash[16] = {};
};

// Parses the 46 header bytes like tfbus_check_file: each field copied into a zeroed 9-byte buffer and converted with
// strtoul(.., 16) (leading spaces, a sign and a "0x" prefix accepted, digits up to the first other character, 0
// without digits), the results stored into the field widths.  Never fails: any text gives some header.
UpdateHeader parse_update_header(const std::uint8_t (&raw)[kUpdateHeaderLen]);

// strtoul(text, nullptr, 16) of the C library on a NUL-terminated text (wrapping in 32 bits).
std::uint32_t strtoul16(const char *text);

// The line tfbus_update_process prints for one chunk: "%x - %x - %x - %x\n" of its first four bytes (the chunk is
// zeroed before the read, so a short last chunk prints zeros past its end).  `out` must hold 24 bytes.
void update_chunk_line(const std::uint8_t *chunk, std::size_t len, char *out, std::size_t cap);

// Incremental MD5 (mbedtls_md5_starts / update / finish of tfbus_check_file).
class Md5
{
public:
  Md5();
  // Adds `len` bytes.
  void update(const std::uint8_t *data, std::size_t len);
  // Ends the hash into `out`; the object must be reset (assigned a new Md5) before reuse.
  void finish(std::uint8_t (&out)[16]);

private:
  void block(const std::uint8_t *p);

  std::uint32_t state_[4];
  std::uint64_t bytes_ = 0;
  std::uint8_t buf_[64] = {};
};

} // namespace telnetshell
