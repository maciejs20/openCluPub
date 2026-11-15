// Native tests of the TFTP server like RTCS TFTPSRV (lib/proto/tftp_server): requests, read and write transactions,
// one transaction at a time with "Invalid TID" for other peers (a finished write yields to their new request, Z-888),
// the CLU error packets, the retransmission timer and the panel store limits.  pio test -e native

#include <unity.h>

#include "tftp_server.h"
#include "tftp_timer.h"

#include <cstdlib>
#include <cstring>

namespace
{

constexpr std::size_t kFileCap = 4096;
constexpr std::size_t kSlots = 8;
constexpr std::size_t kBuf = 1200;
const tftp::Peer kOm{0x0a000002u, 50000};
const tftp::Peer kOther{0x0a000003u, 50001};
const tftp::Peer kOmOtherPort{0x0a000002u, 50002};

// Copies `src` into `dst` of `cap` bytes, cut and always terminated.
void copy_name(char *dst, std::size_t cap, const char *src)
{
  std::size_t i = 0;
  while (src[i] != '\0' && i + 1 < cap)
  {
    dst[i] = src[i];
    ++i;
  }
  dst[i] = '\0';
}

// In-memory store with counters and failure switches for the tests.
class MemStore : public tftp::Store
{
public:
  struct Slot
  {
    bool used = false;
    // A file the panel generates; since 0.2.25 a write to it is accepted like any other (Z-217).
    bool generated = false;
    tftp::Volume volume = tftp::Volume::A;
    char name[tftp::kMaxNameLen + 1]{};
    std::uint8_t data[kFileCap]{};
    std::size_t size = 0;
  };

  // Reader over the slot opened last.
  class MemReader : public tftp::Reader
  {
  public:
    // Binds the reader to its store.
    explicit MemReader(MemStore *store) : store_(store) {}
    // Size of the opened file.
    std::size_t size() const override { return store_->read_size_; }
    // Copies the bytes; `short_read_` makes it return 0.
    std::size_t read(std::size_t offset, std::uint8_t *dst, std::size_t len) override
    {
      if (store_->short_read_ || offset > store_->read_size_ || len > store_->read_size_ - offset)
      {
        return 0;
      }
      std::memcpy(dst, store_->read_data_ + offset, len);
      return len;
    }
    // Counts the close.
    void close() override { ++store_->close_count; }

  private:
    MemStore *store_;
  };

  // Writer into a temporary buffer, committed into a slot.
  class MemWriter : public tftp::Writer
  {
  public:
    // Binds the writer to its store.
    explicit MemWriter(MemStore *store) : store_(store) {}
    // Opens the temporary buffer unless `begin_fails_`.
    bool begin() override
    {
      if (store_->begin_fails_)
      {
        return false;
      }
      store_->temp_size_ = 0;
      store_->writer_open_ = true;
      return true;
    }
    // Appends to the temporary buffer; false when full or `append_fails_`.  With `count_only_` only the size grows
    // (files larger than the buffer, for the board limit tests).
    bool append(const std::uint8_t *data, std::size_t len) override
    {
      const bool full = !store_->count_only_ && store_->temp_size_ + len > kFileCap;
      if (!store_->writer_open_ || store_->append_fails_ || full)
      {
        return false;
      }
      if (!store_->count_only_)
      {
        std::memcpy(store_->temp_ + store_->temp_size_, data, len);
      }
      store_->temp_size_ += len;
      return true;
    }
    // Moves the buffer into the slot; false when `commit_fails_`.
    bool commit() override
    {
      ++store_->commit_count;
      store_->writer_open_ = false;
      if (store_->commit_fails_)
      {
        return false;
      }
      return store_->add(store_->write_volume_, store_->write_name_, store_->temp_, store_->temp_size_, false);
    }
    // Drops the buffer.
    void abort() override
    {
      ++store_->abort_count;
      store_->writer_open_ = false;
    }

  private:
    MemStore *store_;
  };

  // Creates an empty active store.
  MemStore() : reader_(this), writer_(this) {}

  // True unless switched off.
  bool active() const override { return active_; }

  // Opens a slot for reading; nullptr when missing.
  tftp::Reader *read(tftp::Volume volume, const char *name) override
  {
    const Slot *slot = find(volume, name);
    if (slot == nullptr)
    {
      return nullptr;
    }
    read_data_ = slot->data;
    read_size_ = slot->size;
    return &reader_;
  }

  // Returns the writer for `name`.
  tftp::Writer *write(tftp::Volume volume, const char *name) override
  {
    write_volume_ = volume;
    copy_name(write_name_, sizeof(write_name_), name);
    return &writer_;
  }

  // Bytes of all files plus `extra_`.
  std::size_t store_bytes() const override
  {
    std::size_t sum = extra_;
    for (const Slot &slot : slots_)
    {
      sum += slot.used ? slot.size : 0;
    }
    return sum;
  }

  // Bytes of one file (0 when missing).
  std::size_t stored_file_bytes(tftp::Volume volume, const char *name) const override
  {
    const Slot *slot = find(volume, name);
    return slot == nullptr ? 0 : slot->size;
  }

  // Directories of the store: "<volume digit>/<path>" entries ("0/SUB" is SUB on a:).
  bool dir_exists(tftp::Volume volume, const char *dir) const override
  {
    for (std::size_t i = 0; i < dir_count; ++i)
    {
      if (dirs[i].volume == volume && std::strcmp(dirs[i].name, dir) == 0)
      {
        return true;
      }
    }
    return false;
  }

  // Adds the directory `dir` of `volume`.
  void add_dir(tftp::Volume volume, const char *dir)
  {
    if (dir_count < kSlots)
    {
      dirs[dir_count].volume = volume;
      copy_name(dirs[dir_count].name, sizeof(dirs[dir_count].name), dir);
      ++dir_count;
    }
  }

  // Adds or replaces a file; false when the table is full.
  bool add(tftp::Volume volume, const char *name, const std::uint8_t *data, std::size_t size, bool gen)
  {
    Slot *slot = const_cast<Slot *>(find(volume, name));
    for (std::size_t i = 0; slot == nullptr && i < kSlots; ++i)
    {
      slot = slots_[i].used ? nullptr : &slots_[i];
    }
    if (slot == nullptr)
    {
      return false;
    }
    slot->used = true;
    slot->generated = gen;
    slot->volume = volume;
    copy_name(slot->name, sizeof(slot->name), name);
    std::memcpy(slot->data, data, size);
    slot->size = size;
    return true;
  }

  // Slot of `name` on `volume`; nullptr when missing.
  const Slot *find(tftp::Volume volume, const char *name) const
  {
    for (const Slot &slot : slots_)
    {
      if (slot.used && slot.volume == volume && std::strcmp(slot.name, name) == 0)
      {
        return &slot;
      }
    }
    return nullptr;
  }

  bool active_ = true;
  bool begin_fails_ = false;
  bool append_fails_ = false;
  bool commit_fails_ = false;
  bool short_read_ = false;
  bool count_only_ = false;
  std::size_t extra_ = 0;
  int commit_count = 0;
  int abort_count = 0;
  int close_count = 0;
  // The directories of dir_exists().
  struct Dir
  {
    tftp::Volume volume = tftp::Volume::A;
    char name[tftp::kMaxNameLen + 1]{};
  };
  Dir dirs[kSlots]{};
  std::size_t dir_count = 0;
  // MFS current directories of a: and m: (current_dir()); the root unless a test sets one.
  const char *cur_dir[2] = {"\\", "\\"};

  // The MFS current directory of `volume`.
  const char *current_dir(tftp::Volume volume) const override
  {
    return cur_dir[static_cast<int>(volume)];
  }

private:
  Slot slots_[kSlots]{};
  MemReader reader_;
  MemWriter writer_;
  const std::uint8_t *read_data_ = nullptr;
  std::size_t read_size_ = 0;
  std::uint8_t temp_[kFileCap]{};
  std::size_t temp_size_ = 0;
  bool writer_open_ = false;
  tftp::Volume write_volume_ = tftp::Volume::A;
  char write_name_[tftp::kMaxNameLen + 1]{};
};

int g_allocs = 0;
int g_releases = 0;

// Counting allocator of the transaction state.
void *count_alloc(std::size_t bytes)
{
  ++g_allocs;
  return std::malloc(bytes);
}

// Counting release of the transaction state.
void count_release(void *ptr)
{
  ++g_releases;
  std::free(ptr);
}

// Limits for the tests with the counting allocator.
tftp::Config test_config(std::size_t file_max = 2048, std::size_t store_max = 8192)
{
  tftp::Config cfg;
  cfg.max_file_bytes = file_max;
  cfg.max_store_bytes = store_max;
  cfg.alloc = count_alloc;
  cfg.release = count_release;
  return cfg;
}

// Builds an RRQ/WRQ packet: opcode, name, NUL, mode, NUL, then `extra` bytes (options) as given.
std::size_t request(std::uint8_t *buf, std::uint16_t op, const char *name, const char *mode,
                    const std::uint8_t *extra = nullptr, std::size_t extra_len = 0)
{
  buf[0] = 0;
  buf[1] = static_cast<std::uint8_t>(op);
  std::size_t n = 2;
  const std::size_t name_len = std::strlen(name) + 1;
  std::memcpy(buf + n, name, name_len);
  n += name_len;
  const std::size_t mode_len = std::strlen(mode) + 1;
  std::memcpy(buf + n, mode, mode_len);
  n += mode_len;
  if (extra_len > 0)
  {
    std::memcpy(buf + n, extra, extra_len);
    n += extra_len;
  }
  return n;
}

// Builds an ACK of `block`.
std::size_t ack(std::uint8_t *buf, std::uint16_t block)
{
  buf[0] = 0;
  buf[1] = tftp::kOpAck;
  buf[2] = static_cast<std::uint8_t>(block >> 8);
  buf[3] = static_cast<std::uint8_t>(block);
  return 4;
}

// Builds a DATA of `block` with `len` bytes of the value `fill`.
std::size_t data(std::uint8_t *buf, std::uint16_t block, std::size_t len, std::uint8_t fill = 'x')
{
  buf[0] = 0;
  buf[1] = tftp::kOpData;
  buf[2] = static_cast<std::uint8_t>(block >> 8);
  buf[3] = static_cast<std::uint8_t>(block);
  std::memset(buf + 4, fill, len);
  return 4 + len;
}

// Opcode of a sent packet.
std::uint16_t op_of(const std::uint8_t *out)
{
  return static_cast<std::uint16_t>((out[0] << 8) | out[1]);
}

// Block number (or error code) of a sent packet.
std::uint16_t word2(const std::uint8_t *out)
{
  return static_cast<std::uint16_t>((out[2] << 8) | out[3]);
}

// Asserts that `o` is the 29-byte CLU error packet `packet` for `to`.
void assert_error(const tftp::Out &o, const std::uint8_t *out, tftp::ErrorPacket packet, const tftp::Peer &to)
{
  TEST_ASSERT_EQUAL_UINT32(tftp::kErrorPacketSize, o.len);
  TEST_ASSERT_TRUE(o.to == to);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpError, op_of(out));
  TEST_ASSERT_EQUAL_UINT16(tftp::error_code(packet), word2(out));
  std::uint8_t expected[tftp::kErrorPacketSize];
  tftp::build_error(packet, expected);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, out, tftp::kErrorPacketSize);
}

// Adds a file of `size` bytes 0,1,2,... to the store.
void add_file(MemStore &store, const char *name, std::size_t size)
{
  std::uint8_t content[kFileCap];
  for (std::size_t i = 0; i < size; ++i)
  {
    content[i] = static_cast<std::uint8_t>(i);
  }
  TEST_ASSERT_TRUE(store.add(tftp::Volume::A, name, content, size, false));
}

} // namespace

// Resets the allocation counters before every test.
void setUp()
{
  g_allocs = 0;
  g_releases = 0;
}

// Nothing to clean after a test.
void tearDown() {}

// The eight CLU error packets: codes and texts, always 29 bytes zero-padded; "Excessive Retransmissions" has no NUL.
void test_error_packets_like_clu()
{
  TEST_ASSERT_EQUAL_UINT16(5, tftp::error_code(tftp::ErrorPacket::InvalidTid));
  TEST_ASSERT_EQUAL_STRING("Invalid TID", tftp::error_text(tftp::ErrorPacket::InvalidTid));
  TEST_ASSERT_EQUAL_UINT16(4, tftp::error_code(tftp::ErrorPacket::IllegalOperation));
  TEST_ASSERT_EQUAL_STRING("Illegal Operation", tftp::error_text(tftp::ErrorPacket::IllegalOperation));
  TEST_ASSERT_EQUAL_UINT16(2, tftp::error_code(tftp::ErrorPacket::AccessViolation));
  TEST_ASSERT_EQUAL_STRING("Access Violation", tftp::error_text(tftp::ErrorPacket::AccessViolation));
  TEST_ASSERT_EQUAL_UINT16(0, tftp::error_code(tftp::ErrorPacket::ServerFailure));
  TEST_ASSERT_EQUAL_STRING("TFTP Server Failure", tftp::error_text(tftp::ErrorPacket::ServerFailure));
  TEST_ASSERT_EQUAL_STRING("Server Busy", tftp::error_text(tftp::ErrorPacket::ServerBusy));
  TEST_ASSERT_EQUAL_UINT16(1, tftp::error_code(tftp::ErrorPacket::FileNotFound));
  TEST_ASSERT_EQUAL_STRING("File Not Found", tftp::error_text(tftp::ErrorPacket::FileNotFound));
  TEST_ASSERT_EQUAL_UINT16(6, tftp::error_code(tftp::ErrorPacket::FileAlreadyExists));
  TEST_ASSERT_EQUAL_STRING("File Already Exists", tftp::error_text(tftp::ErrorPacket::FileAlreadyExists));
  std::uint8_t out[tftp::kErrorPacketSize + 4];
  std::memset(out, 0xee, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(29, tftp::build_error(tftp::ErrorPacket::InvalidTid, out));
  const std::uint8_t tid[29] = {0, 5, 0, 5, 'I', 'n', 'v', 'a', 'l', 'i', 'd', ' ', 'T', 'I', 'D'};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(tid, out, 29);
  TEST_ASSERT_EQUAL_UINT8(0xee, out[29]);
  tftp::build_error(tftp::ErrorPacket::ExcessiveRetransmissions, out);
  TEST_ASSERT_EQUAL_MEMORY("Excessive Retransmissions", out + 4, 25);
}

// Read of 1000 bytes: DATA 1 of 512, ACK 1 -> DATA 2 of 488, ACK 2 closes; memory only during the transaction.
void test_read_two_blocks()
{
  MemStore store;
  add_file(store, "USER.LUA", 1000);
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  tftp::Out o = server.on_packet(in, request(in, tftp::kOpRrq, "a:\\user.lua", "octet"), kOm, 0, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(516, o.len);
  TEST_ASSERT_TRUE(o.to == kOm);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpData, op_of(out));
  TEST_ASSERT_EQUAL_UINT16(1, word2(out));
  TEST_ASSERT_EQUAL_UINT8(5, out[4 + 5]);
  TEST_ASSERT_EQUAL_INT(1, g_allocs);
  o = server.on_packet(in, ack(in, 1), kOm, 10, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(4 + 488, o.len);
  TEST_ASSERT_EQUAL_UINT16(2, word2(out));
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(512), out[4]);
  o = server.on_packet(in, ack(in, 2), kOm, 20, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(0, o.len);
  TEST_ASSERT_FALSE(server.transfer_open());
  TEST_ASSERT_EQUAL_INT(1, store.close_count);
  TEST_ASSERT_EQUAL_INT(1, g_releases);
}

// A file of exactly 512 bytes ends with an empty DATA 2; an empty file is one empty DATA 1.
void test_read_full_block_then_empty()
{
  MemStore store;
  add_file(store, "A.TXT", 512);
  add_file(store, "E.TXT", 0);
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpRrq, "a:\\A.TXT", "netascii"), kOm, 0, out, sizeof out);
  tftp::Out o = server.on_packet(in, ack(in, 1), kOm, 5, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(4, o.len);
  TEST_ASSERT_EQUAL_UINT16(2, word2(out));
  server.on_packet(in, ack(in, 2), kOm, 6, out, sizeof out);
  TEST_ASSERT_FALSE(server.transfer_open());
  o = server.on_packet(in, request(in, tftp::kOpRrq, "a:\\E.TXT", "octet"), kOm, 7, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(4, o.len);
  TEST_ASSERT_EQUAL_UINT16(1, word2(out));
}

// Options are ignored (R27): an RRQ with blksize 1024 gets plain DATA of 512, a WRQ with blksize gets ACK 0.
void test_options_ignored()
{
  MemStore store;
  add_file(store, "BIG.LUA", 2000);
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  const std::uint8_t opt[] = {'b', 'l', 'k', 's', 'i', 'z', 'e', 0, '1', '0', '2', '4', 0};
  tftp::Out o = server.on_packet(in, request(in, tftp::kOpRrq, "a:\\BIG.LUA", "octet", opt, sizeof opt), kOm, 0, out,
                                 sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpData, op_of(out));
  TEST_ASSERT_EQUAL_UINT32(516, o.len);
  server.on_packet(in, ack(in, 1), kOm, 1, out, sizeof out);
  server.on_packet(in, ack(in, 2), kOm, 2, out, sizeof out);
  server.on_packet(in, ack(in, 3), kOm, 3, out, sizeof out);
  server.on_packet(in, ack(in, 4), kOm, 4, out, sizeof out);
  TEST_ASSERT_FALSE(server.transfer_open());
  o = server.on_packet(in, request(in, tftp::kOpWrq, "a:\\NEW.LUA", "octet", opt, sizeof opt), kOm, 5, out,
                       sizeof out);
  TEST_ASSERT_EQUAL_UINT32(4, o.len);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
  TEST_ASSERT_EQUAL_UINT16(0, word2(out));
}

// Write of 700 bytes: ACK 0, DATA 1 (512) -> ACK 1, DATA 2 (188) -> commit and ACK 2; the transaction stays one timeout
// and re-ACKs a repeated last DATA, then closes on the timer.
void test_write_and_linger()
{
  MemStore store;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\user.lua", "octet"), kOm, 0, out, sizeof out);
  tftp::Out o = server.on_packet(in, data(in, 1, 512), kOm, 10, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
  TEST_ASSERT_EQUAL_UINT16(1, word2(out));
  o = server.on_packet(in, data(in, 2, 188), kOm, 20, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(4, o.len);
  TEST_ASSERT_EQUAL_UINT16(2, word2(out));
  TEST_ASSERT_EQUAL_INT(1, store.commit_count);
  TEST_ASSERT_EQUAL_UINT32(700, store.stored_file_bytes(tftp::Volume::A, "USER.LUA"));
  TEST_ASSERT_TRUE(server.transfer_open());
  o = server.on_packet(in, data(in, 2, 188), kOm, 30, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(4, o.len);
  TEST_ASSERT_EQUAL_UINT16(2, word2(out));
  TEST_ASSERT_EQUAL_INT(1, store.commit_count);
  const std::uint32_t left = server.timer_left_ms(30);
  TEST_ASSERT_TRUE(left > 0 && left != UINT32_MAX);
  o = server.tick(30 + left, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(0, o.len);
  TEST_ASSERT_FALSE(server.transfer_open());
  TEST_ASSERT_EQUAL_INT(0, store.abort_count);
  TEST_ASSERT_EQUAL_INT(g_allocs, g_releases);
}

// Opens a one-block write of `size` bytes of MAIN.LUA from kOm finished at 20 ms: committed, final ACK sent, lingering.
void finish_short_write(tftp::Server &server, std::size_t size, std::uint8_t *in, std::uint8_t *out)
{
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\MAIN.LUA", "octet"), kOm, 0, out, kBuf);
  server.on_packet(in, data(in, 1, size), kOm, 20, out, kBuf);
}

// Z-888, the OM sequence: MAIN.LUA of 206 B, at once a WRQ of OM.LUA from a new port, its complete write; both stored.
void test_linger_new_write_from_new_port_stores_both_files()
{
  MemStore store;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  finish_short_write(server, 206, in, out);
  tftp::Out o = server.on_packet(in, request(in, tftp::kOpWrq, "a:\\OM.LUA", "octet"),
      kOmOtherPort, 24, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(4, o.len);
  TEST_ASSERT_TRUE(o.to == kOmOtherPort);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
  TEST_ASSERT_EQUAL_UINT16(0, word2(out));
  o = server.on_packet(in, data(in, 1, 512), kOmOtherPort, 30, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(1, word2(out));
  o = server.on_packet(in, data(in, 2, 88), kOmOtherPort, 40, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(4, o.len);
  TEST_ASSERT_TRUE(o.to == kOmOtherPort);
  TEST_ASSERT_EQUAL_UINT16(2, word2(out));
  TEST_ASSERT_EQUAL_UINT32(206, store.stored_file_bytes(tftp::Volume::A, "MAIN.LUA"));
  TEST_ASSERT_EQUAL_UINT32(600, store.stored_file_bytes(tftp::Volume::A, "OM.LUA"));
  TEST_ASSERT_EQUAL_INT(2, store.commit_count);
  TEST_ASSERT_EQUAL_INT(0, store.abort_count);
}

// A write ended by an empty last block lingers too and is replaced the same way.
void test_linger_after_empty_last_block_is_replaced()
{
  MemStore store;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\MAIN.LUA", "octet"), kOm, 0, out, sizeof out);
  server.on_packet(in, data(in, 1, 512), kOm, 5, out, sizeof out);
  server.on_packet(in, data(in, 2, 0), kOm, 10, out, sizeof out);
  const tftp::Out o = server.on_packet(in, request(in, tftp::kOpWrq, "a:\\OM.LUA", "octet"),
      kOther, 12, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(4, o.len);
  TEST_ASSERT_TRUE(o.to == kOther);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
  TEST_ASSERT_EQUAL_UINT32(512, store.stored_file_bytes(tftp::Volume::A, "MAIN.LUA"));
}

// An RRQ of a new peer in the linger is served: DATA 1 of the file just written; the old peer is then a stranger.
void test_linger_read_from_new_peer_served()
{
  MemStore store;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  finish_short_write(server, 206, in, out);
  tftp::Out o = server.on_packet(in, request(in, tftp::kOpRrq, "a:\\MAIN.LUA", "octet"), kOther, 22, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(4 + 206, o.len);
  TEST_ASSERT_TRUE(o.to == kOther);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpData, op_of(out));
  TEST_ASSERT_EQUAL_UINT16(1, word2(out));
  o = server.on_packet(in, data(in, 1, 206), kOm, 23, out, sizeof out);
  assert_error(o, out, tftp::ErrorPacket::InvalidTid, kOm);
  TEST_ASSERT_EQUAL_INT(1, store.commit_count);
}

// The memory of the finished write is released before the new one is taken: one transaction at a time.
void test_linger_replacement_releases_before_alloc()
{
  MemStore store;
  const int allocs = g_allocs;
  const int releases = g_releases;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  finish_short_write(server, 206, in, out);
  TEST_ASSERT_EQUAL_INT(allocs + 1, g_allocs);
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\OM.LUA", "octet"), kOther, 22, out, sizeof out);
  TEST_ASSERT_EQUAL_INT(allocs + 2, g_allocs);
  TEST_ASSERT_EQUAL_INT(releases + 1, g_releases);
}

// The same peer repeating the last DATA is re-ACKed each time, one commit, and the linger stays replaceable.
void test_linger_same_peer_repeated_data_reacked_twice()
{
  MemStore store;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  finish_short_write(server, 206, in, out);
  for (std::uint32_t now = 21; now <= 22; ++now)
  {
    const tftp::Out o = server.on_packet(in, data(in, 1, 206), kOm, now, out, sizeof out);
    TEST_ASSERT_EQUAL_UINT32(4, o.len);
    TEST_ASSERT_TRUE(o.to == kOm);
    TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
    TEST_ASSERT_EQUAL_UINT16(1, word2(out));
    TEST_ASSERT_EQUAL_INT(1, store.commit_count);
    TEST_ASSERT_FALSE(server.linger_replaced());
  }
  TEST_ASSERT_TRUE(server.transfer_open());
}

// A new RRQ/WRQ of the same peer in the linger still gets "Illegal Operation" and ends it; the next request is served.
void test_linger_same_peer_request_illegal()
{
  MemStore store;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  finish_short_write(server, 206, in, out);
  tftp::Out o = server.on_packet(in, request(in, tftp::kOpWrq, "a:\\OM.LUA", "octet"), kOm, 21, out, sizeof out);
  assert_error(o, out, tftp::ErrorPacket::IllegalOperation, kOm);
  TEST_ASSERT_FALSE(server.transfer_open());
  TEST_ASSERT_FALSE(server.linger_replaced());
  TEST_ASSERT_EQUAL_INT(0, store.abort_count);
  o = server.on_packet(in, request(in, tftp::kOpWrq, "a:\\OM.LUA", "octet"), kOm, 22, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
  TEST_ASSERT_EQUAL_UINT16(0, word2(out));
}

// Another peer's ACK, DATA and ERROR in the linger get "Invalid TID", twice over; the write still re-ACKs its peer.
void test_linger_other_peer_non_request_invalid_tid()
{
  MemStore store;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  finish_short_write(server, 206, in, out);
  for (int pass = 0; pass < 2; ++pass)
  {
    tftp::Out o = server.on_packet(in, ack(in, 0), kOther, 21, out, sizeof out);
    assert_error(o, out, tftp::ErrorPacket::InvalidTid, kOther);
    o = server.on_packet(in, data(in, 1, 10), kOther, 22, out, sizeof out);
    assert_error(o, out, tftp::ErrorPacket::InvalidTid, kOther);
    const std::size_t error_len = tftp::build_error(tftp::ErrorPacket::FileNotFound, in);
    o = server.on_packet(in, error_len, kOther, 23, out, sizeof out);
    assert_error(o, out, tftp::ErrorPacket::InvalidTid, kOther);
    TEST_ASSERT_TRUE(server.transfer_open());
  }
  const tftp::Out o = server.on_packet(in, data(in, 1, 206), kOm, 24, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
  TEST_ASSERT_EQUAL_UINT32(4, o.len);
  TEST_ASSERT_EQUAL_INT(1, store.commit_count);
}

// A datagram below 4 bytes from another peer stays "Invalid TID" in the linger: 0, 1, 2 and 3 bytes, WRQ opcode in both
// bytes when it fits.
void test_linger_other_peer_short_packet_invalid_tid()
{
  MemStore store;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  finish_short_write(server, 206, in, out);
  in[0] = 0;
  in[1] = tftp::kOpWrq;
  in[2] = 'x';
  for (std::size_t len = 0; len < 4; ++len)
  {
    const tftp::Out o = server.on_packet(in, len, kOther, 21, out, sizeof out);
    assert_error(o, out, tftp::ErrorPacket::InvalidTid, kOther);
    TEST_ASSERT_TRUE(server.transfer_open());
    TEST_ASSERT_FALSE(server.linger_replaced());
  }
}

// A WRQ/RRQ of another peer before the last block of a write gets "Invalid TID" twice; the write completes.
void test_running_write_other_peer_request_invalid_tid()
{
  MemStore store;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\MAIN.LUA", "octet"), kOm, 0, out, sizeof out);
  server.on_packet(in, data(in, 1, 512), kOm, 5, out, sizeof out);
  tftp::Out o = server.on_packet(in, request(in, tftp::kOpWrq, "a:\\OM.LUA", "octet"), kOther, 6, out, sizeof out);
  assert_error(o, out, tftp::ErrorPacket::InvalidTid, kOther);
  o = server.on_packet(in, request(in, tftp::kOpRrq, "a:\\OM.LUA", "octet"), kOther, 7, out, sizeof out);
  assert_error(o, out, tftp::ErrorPacket::InvalidTid, kOther);
  o = server.on_packet(in, data(in, 2, 10), kOm, 8, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(2, word2(out));
  TEST_ASSERT_EQUAL_UINT32(522, store.stored_file_bytes(tftp::Volume::A, "MAIN.LUA"));
  TEST_ASSERT_EQUAL_INT(0, store.abort_count);
}

// During a read, also with its last DATA sent, a request of another peer gets "Invalid TID" and the read continues.
void test_read_other_peer_request_invalid_tid()
{
  MemStore store;
  add_file(store, "F.LUA", 100);
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpRrq, "a:\\F.LUA", "octet"), kOm, 0, out, sizeof out);
  for (std::uint32_t now = 1; now <= 2; ++now)
  {
    const tftp::Out o = server.on_packet(in, request(in, tftp::kOpWrq, "a:\\G.LUA", "octet"),
      kOther, now, out, sizeof out);
    assert_error(o, out, tftp::ErrorPacket::InvalidTid, kOther);
  }
  TEST_ASSERT_TRUE(server.transfer_open());
  TEST_ASSERT_EQUAL_INT(0, store.close_count);
  server.on_packet(in, ack(in, 1), kOm, 3, out, sizeof out);
  TEST_ASSERT_FALSE(server.transfer_open());
  TEST_ASSERT_EQUAL_INT(1, store.close_count);
}

// After a replacement the timer belongs to the new transaction: fresh value, and its expiry resends ACK 0 to the new
// peer, not closing as the finished write would.
void test_linger_tick_after_replacement_concerns_new_transaction()
{
  MemStore store;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  finish_short_write(server, 206, in, out);
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\OM.LUA", "octet"), kOther, 21, out, sizeof out);
  tftp::Timer fresh;
  fresh.init(21);
  const std::uint32_t left = server.timer_left_ms(21);
  TEST_ASSERT_EQUAL_UINT32(fresh.left_ms(21), left);
  tftp::Out o = server.tick(21 + left - 1, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(0, o.len);
  TEST_ASSERT_TRUE(server.transfer_open());
  o = server.tick(21 + left, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(4, o.len);
  TEST_ASSERT_TRUE(o.to == kOther);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
  TEST_ASSERT_EQUAL_UINT16(0, word2(out));
  TEST_ASSERT_TRUE(server.transfer_open());
  TEST_ASSERT_EQUAL_INT(0, store.abort_count);
}

// A malformed request of a new peer (no NUL) closes the finished write and is refused by the request path; the file
// stays and the next request is served.
void test_linger_malformed_request_from_new_peer()
{
  MemStore store;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  finish_short_write(server, 206, in, out);
  in[0] = 0;
  in[1] = tftp::kOpWrq;
  std::memset(in + 2, 'x', 8);
  tftp::Out o = server.on_packet(in, 10, kOther, 21, out, sizeof out);
  assert_error(o, out, tftp::ErrorPacket::IllegalOperation, kOther);
  TEST_ASSERT_FALSE(server.transfer_open());
  TEST_ASSERT_TRUE(server.linger_replaced());
  TEST_ASSERT_EQUAL_UINT32(206, store.stored_file_bytes(tftp::Volume::A, "MAIN.LUA"));
  TEST_ASSERT_EQUAL_INT(0, store.abort_count);
  o = server.on_packet(in, request(in, tftp::kOpWrq, "a:\\OM.LUA", "octet"), kOther, 22, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
  TEST_ASSERT_TRUE(server.transfer_open());
}

// linger_replaced() is true only for the call that replaced, and false again on the next call.
void test_linger_replaced_flag_only_on_that_call()
{
  MemStore store;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  finish_short_write(server, 206, in, out);
  TEST_ASSERT_FALSE(server.linger_replaced());
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\OM.LUA", "octet"), kOther, 21, out, sizeof out);
  TEST_ASSERT_TRUE(server.linger_replaced());
  server.on_packet(in, data(in, 1, 5), kOther, 22, out, sizeof out);
  TEST_ASSERT_FALSE(server.linger_replaced());
}

// Like the CLU a write to volume m: and to a file the panel generates is accepted (ACK 0) and committed (Z-217).
void test_write_m_volume_and_generated_file_accepted()
{
  MemStore store;
  const std::uint8_t one = 1;
  TEST_ASSERT_TRUE(store.add(tftp::Volume::A, "CONFIG.JSON", &one, 1, true));
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  tftp::Out o = server.on_packet(in, request(in, tftp::kOpWrq, "m:\\X.TXT", "octet"), kOm, 0, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(4, o.len);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
  TEST_ASSERT_EQUAL_UINT16(0, word2(out));
  o = server.on_packet(in, data(in, 1, 10), kOm, 10, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(1, word2(out));
  TEST_ASSERT_EQUAL_UINT32(10, store.stored_file_bytes(tftp::Volume::M, "X.TXT"));
  o = server.tick(10 + server.timer_left_ms(10), out, sizeof out);
  TEST_ASSERT_FALSE(server.transfer_open());
  o = server.on_packet(in, request(in, tftp::kOpWrq, "a:\\CONFIG.JSON", "octet"), kOm, 20, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
  TEST_ASSERT_EQUAL_UINT16(0, word2(out));
  server.on_packet(in, data(in, 1, 5), kOm, 30, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(5, store.stored_file_bytes(tftp::Volume::A, "CONFIG.JSON"));
  TEST_ASSERT_EQUAL_INT(2, store.commit_count);
}

// During a write: a duplicate of the previous DATA is re-ACKed, a DATA from the future is ignored.
void test_write_duplicate_and_future_block()
{
  MemStore store;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\X.LUA", "octet"), kOm, 0, out, sizeof out);
  server.on_packet(in, data(in, 1, 512), kOm, 1, out, sizeof out);
  tftp::Out o = server.on_packet(in, data(in, 1, 512), kOm, 2, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(1, word2(out));
  TEST_ASSERT_EQUAL_UINT32(4, o.len);
  o = server.on_packet(in, data(in, 5, 10), kOm, 3, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(0, o.len);
  o = server.on_packet(in, data(in, 2, 0), kOm, 4, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(2, word2(out));
  TEST_ASSERT_EQUAL_UINT32(512, store.stored_file_bytes(tftp::Volume::A, "X.LUA"));
}

// N2: a packet from another address or port during a transaction gets "Invalid TID" and the transaction continues.
void test_stray_peer_invalid_tid()
{
  MemStore store;
  add_file(store, "F.LUA", 1000);
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpRrq, "a:\\F.LUA", "octet"), kOm, 0, out, sizeof out);
  tftp::Out o = server.on_packet(in, request(in, tftp::kOpRrq, "a:\\F.LUA", "octet"), kOther, 1, out, sizeof out);
  assert_error(o, out, tftp::ErrorPacket::InvalidTid, kOther);
  o = server.on_packet(in, ack(in, 1), kOmOtherPort, 2, out, sizeof out);
  assert_error(o, out, tftp::ErrorPacket::InvalidTid, kOmOtherPort);
  TEST_ASSERT_TRUE(server.transfer_open());
  o = server.on_packet(in, ack(in, 1), kOm, 3, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(2, word2(out));
}

// A packet shorter than 4 bytes from the peer gets "Invalid TID"; the transaction continues.
void test_short_packet_from_peer_invalid_tid()
{
  MemStore store;
  add_file(store, "F.LUA", 1000);
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpRrq, "a:\\F.LUA", "octet"), kOm, 0, out, sizeof out);
  tftp::Out o = server.on_packet(in, 3, kOm, 1, out, sizeof out);
  assert_error(o, out, tftp::ErrorPacket::InvalidTid, kOm);
  TEST_ASSERT_TRUE(server.transfer_open());
}

// N2: a new RRQ of the same peer ends the transaction with "Illegal Operation" (and is not served); the next RRQ is.
void test_new_request_from_peer_illegal()
{
  MemStore store;
  add_file(store, "F.LUA", 1000);
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\G.LUA", "octet"), kOm, 0, out, sizeof out);
  tftp::Out o = server.on_packet(in, request(in, tftp::kOpRrq, "a:\\F.LUA", "octet"), kOm, 1, out, sizeof out);
  assert_error(o, out, tftp::ErrorPacket::IllegalOperation, kOm);
  TEST_ASSERT_FALSE(server.transfer_open());
  TEST_ASSERT_EQUAL_INT(1, store.abort_count);
  o = server.on_packet(in, request(in, tftp::kOpRrq, "a:\\F.LUA", "octet"), kOm, 2, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpData, op_of(out));
}

// An ERROR of the peer ends the transaction without an answer; an unexpected ACK during a write gives "Illegal
// Operation".
void test_peer_error_and_wrong_opcode()
{
  MemStore store;
  add_file(store, "F.LUA", 1000);
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpRrq, "a:\\F.LUA", "octet"), kOm, 0, out, sizeof out);
  const std::uint8_t err[] = {0, 5, 0, 0, 'x', 0};
  std::memcpy(in, err, sizeof err);
  tftp::Out o = server.on_packet(in, sizeof err, kOm, 1, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(0, o.len);
  TEST_ASSERT_FALSE(server.transfer_open());
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\G.LUA", "octet"), kOm, 2, out, sizeof out);
  o = server.on_packet(in, ack(in, 0), kOm, 3, out, sizeof out);
  assert_error(o, out, tftp::ErrorPacket::IllegalOperation, kOm);
  TEST_ASSERT_FALSE(server.transfer_open());
}

// Read: an ACK of another block is ignored (no resend), the timer resends instead.
void test_read_wrong_ack_ignored()
{
  MemStore store;
  add_file(store, "F.LUA", 1000);
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpRrq, "a:\\F.LUA", "octet"), kOm, 0, out, sizeof out);
  tftp::Out o = server.on_packet(in, ack(in, 0), kOm, 1, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(0, o.len);
  TEST_ASSERT_TRUE(server.transfer_open());
}

// Request refusals: no NUL after the mode or a non-request opcode -> Illegal Operation; mode in upper case or
// unknown -> Access Violation; missing file or bad name -> File Not Found; a writer that does not start -> TFTP
// Server Failure.  Nothing stays allocated.
void test_request_errors()
{
  MemStore store;
  const std::uint8_t one = 1;
  TEST_ASSERT_TRUE(store.add(tftp::Volume::A, "GEN.TXT", &one, 1, true));
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  std::size_t n = request(in, tftp::kOpRrq, "a:\\GEN.TXT", "octet");
  assert_error(server.on_packet(in, n - 1, kOm, 0, out, sizeof out), out, tftp::ErrorPacket::IllegalOperation, kOm);
  assert_error(server.on_packet(in, ack(in, 1), kOm, 0, out, sizeof out), out, tftp::ErrorPacket::IllegalOperation,
               kOm);
  n = request(in, tftp::kOpData, "a:\\GEN.TXT", "octet");
  assert_error(server.on_packet(in, n, kOm, 0, out, sizeof out), out, tftp::ErrorPacket::IllegalOperation, kOm);
  n = request(in, tftp::kOpRrq, "a:\\GEN.TXT", "OCTET");
  assert_error(server.on_packet(in, n, kOm, 0, out, sizeof out), out, tftp::ErrorPacket::AccessViolation, kOm);
  n = request(in, tftp::kOpWrq, "a:\\X.TXT", "mail");
  assert_error(server.on_packet(in, n, kOm, 0, out, sizeof out), out, tftp::ErrorPacket::AccessViolation, kOm);
  n = request(in, tftp::kOpRrq, "a:\\NONE.TXT", "octet");
  assert_error(server.on_packet(in, n, kOm, 0, out, sizeof out), out, tftp::ErrorPacket::FileNotFound, kOm);
  n = request(in, tftp::kOpRrq, "c:\\X", "octet");
  assert_error(server.on_packet(in, n, kOm, 0, out, sizeof out), out, tftp::ErrorPacket::FileNotFound, kOm);
  store.begin_fails_ = true;
  n = request(in, tftp::kOpWrq, "a:\\NEW.TXT", "octet");
  assert_error(server.on_packet(in, n, kOm, 0, out, sizeof out), out, tftp::ErrorPacket::ServerFailure, kOm);
  TEST_ASSERT_FALSE(server.transfer_open());
  TEST_ASSERT_EQUAL_INT(g_allocs, g_releases);
}

// Request names with directories (P-39 decoded, F-105): both separators, empty names skipped, upper case store paths;
// the directories are walked like MFS_Find_directory over the real ones: at the root "." ends the walk and ".." fails,
// below it "." stays and ".." goes up, any other directory must exist (also before a ".."); the file name is never
// "." or "..".  A name without a separator after the device, an empty name, a bad character, a device inside the
// path or a path longer than the store limit are invalid, so no name leaves its volume.
void test_resolve_volume_path_walk()
{
  MemStore store;
  store.add_dir(tftp::Volume::A, "SUB");
  store.add_dir(tftp::Volume::M, "LOGS");
  add_file(store, "MAIN.LUA", 4);
  tftp::Volume v = tftp::Volume::A;
  char name[tftp::kMaxNameLen + 1];
  const auto resolve = [&](const char *text) { return tftp::resolve_volume_path(text, store, &v, name, sizeof name); };
  TEST_ASSERT_TRUE(resolve("m:\\Logs\\day.txt") == tftp::PathResult::Ok);
  TEST_ASSERT_TRUE(v == tftp::Volume::M);
  TEST_ASSERT_EQUAL_STRING("LOGS/DAY.TXT", name);
  TEST_ASSERT_TRUE(resolve("A:/sub/./x.lua") == tftp::PathResult::Ok);
  TEST_ASSERT_TRUE(v == tftp::Volume::A);
  TEST_ASSERT_EQUAL_STRING("SUB/X.LUA", name);
  TEST_ASSERT_TRUE(resolve("a:\\SUB\\..\\MAIN.LUA") == tftp::PathResult::Ok);
  TEST_ASSERT_EQUAL_STRING("MAIN.LUA", name);
  TEST_ASSERT_TRUE(resolve("a:\\\\X") == tftp::PathResult::Ok);
  TEST_ASSERT_EQUAL_STRING("X", name);
  TEST_ASSERT_TRUE(resolve("a:\\.\\NOPE\\X") == tftp::PathResult::Ok);
  TEST_ASSERT_EQUAL_STRING("X", name);
  TEST_ASSERT_TRUE(resolve("a:\\SUB\\.\\..\\SUB\\Y") == tftp::PathResult::Ok);
  TEST_ASSERT_EQUAL_STRING("SUB/Y", name);
  TEST_ASSERT_TRUE(resolve("a:\\NOPE\\..\\X") == tftp::PathResult::Missing);
  TEST_ASSERT_TRUE(resolve("a:\\NOPE\\X") == tftp::PathResult::Missing);
  TEST_ASSERT_TRUE(resolve("a:\\MAIN.LUA\\X") == tftp::PathResult::Missing);
  TEST_ASSERT_TRUE(resolve("a:\\..\\X") == tftp::PathResult::Missing);
  TEST_ASSERT_TRUE(resolve("a:\\SUB\\..\\..\\X") == tftp::PathResult::Missing);
  TEST_ASSERT_TRUE(resolve("a:\\SUB\\..") == tftp::PathResult::Missing);
  TEST_ASSERT_TRUE(resolve("a:\\.") == tftp::PathResult::Missing);
  TEST_ASSERT_TRUE(resolve("/etc/passwd") == tftp::PathResult::Invalid);
  TEST_ASSERT_TRUE(resolve("a:\\") == tftp::PathResult::Invalid);
  TEST_ASSERT_TRUE(resolve("a:\\SUB\\m:\\X") == tftp::PathResult::Invalid);
  TEST_ASSERT_TRUE(resolve("a:\\A*B") == tftp::PathResult::Invalid);
  TEST_ASSERT_TRUE(resolve("a:\\A B") == tftp::PathResult::Ok);
  char longer[80] = "a:\\";
  std::memset(longer + 3, 'X', 64);
  TEST_ASSERT_TRUE(resolve(longer) == tftp::PathResult::Invalid);
  longer[3 + 63] = '\0';
  TEST_ASSERT_TRUE(resolve(longer) == tftp::PathResult::Ok);
}

// P-43 (operator 2026-10-17, like the CLU): a name without a separator after the device is taken after the MFS
// current directory of its volume – the root by default, the directory the shell `dir` set otherwise – and walked
// like an absolute one; "a:" alone names no file.
void test_resolve_relative_to_current_dir()
{
  MemStore store;
  store.add_dir(tftp::Volume::A, "SUB");
  store.add_dir(tftp::Volume::M, "LOGS");
  tftp::Volume v = tftp::Volume::M;
  char name[tftp::kMaxNameLen + 1];
  const auto resolve = [&](const char *text) { return tftp::resolve_volume_path(text, store, &v, name, sizeof name); };
  TEST_ASSERT_TRUE(resolve("a:X") == tftp::PathResult::Ok);
  TEST_ASSERT_TRUE(v == tftp::Volume::A);
  TEST_ASSERT_EQUAL_STRING("X", name);
  TEST_ASSERT_TRUE(resolve("a:SUB\\Y") == tftp::PathResult::Ok);
  TEST_ASSERT_EQUAL_STRING("SUB/Y", name);
  store.cur_dir[0] = "\\Sub";
  TEST_ASSERT_TRUE(resolve("A:x.lua") == tftp::PathResult::Ok);
  TEST_ASSERT_EQUAL_STRING("SUB/X.LUA", name);
  TEST_ASSERT_TRUE(resolve("a:..\\Z") == tftp::PathResult::Ok);
  TEST_ASSERT_EQUAL_STRING("Z", name);
  TEST_ASSERT_TRUE(resolve("a:\\X") == tftp::PathResult::Ok);
  TEST_ASSERT_EQUAL_STRING("X", name);
  store.cur_dir[1] = "\\LOGS";
  TEST_ASSERT_TRUE(resolve("m:day.txt") == tftp::PathResult::Ok);
  TEST_ASSERT_TRUE(v == tftp::Volume::M);
  TEST_ASSERT_EQUAL_STRING("LOGS/DAY.TXT", name);
  TEST_ASSERT_TRUE(resolve("a:NOPE\\X") == tftp::PathResult::Missing);
  TEST_ASSERT_TRUE(resolve("a:") == tftp::PathResult::Invalid);
  TEST_ASSERT_TRUE(resolve("x:Y") == tftp::PathResult::Invalid);
}

// A read and a write of a name with a directory reach the store under its store path; a read below a missing
// directory is "File Not Found".
void test_directory_transfer_names()
{
  MemStore store;
  store.add_dir(tftp::Volume::A, "SUB");
  add_file(store, "SUB/F.LUA", 10);
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  tftp::Out o = server.on_packet(in, request(in, tftp::kOpRrq, "a:\\sub\\f.lua", "octet"), kOm, 0, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpData, op_of(out));
  TEST_ASSERT_EQUAL_UINT32(4 + 10, o.len);
  tftp::Server other(store, test_config());
  const std::size_t n = request(in, tftp::kOpRrq, "a:\\NOPE\\..\\SUB\\F.LUA", "octet");
  assert_error(other.on_packet(in, n, kOm, 0, out, sizeof out), out, tftp::ErrorPacket::FileNotFound, kOm);
}

// Z-560: a write into a missing directory is accepted like on the CLU (the name is only kept, TFTPSRV_open_device
// 0x90c4e), every block but the last is ACKed and stored nowhere, and the last block gets "TFTP Server Failure" instead
// of its ACK (the open after the last block fails, 0x90e1c..0x90e8e); the transaction ends, nothing is written.
void test_write_into_missing_directory()
{
  MemStore store;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  tftp::Out o = server.on_packet(in, request(in, tftp::kOpWrq, "a:\\NOPE\\X.TXT", "octet"), kOm, 0, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
  TEST_ASSERT_EQUAL_UINT32(4, o.len);
  o = server.on_packet(in, data(in, 1, tftp::kBlockSize), kOm, 1, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
  TEST_ASSERT_EQUAL_UINT32(4, o.len);
  assert_error(server.on_packet(in, data(in, 2, 10), kOm, 2, out, sizeof out), out, tftp::ErrorPacket::ServerFailure,
               kOm);
  TEST_ASSERT_FALSE(server.transfer_open());
  TEST_ASSERT_EQUAL_INT(0, store.commit_count);
  TEST_ASSERT_EQUAL_UINT32(0, store.stored_file_bytes(tftp::Volume::A, "NOPE/X.TXT"));
  TEST_ASSERT_EQUAL_INT(g_allocs, g_releases);
}

// No memory for the transaction -> TFTP Server Failure.
void test_alloc_failure()
{
  MemStore store;
  add_file(store, "F.LUA", 10);
  tftp::Config cfg = test_config();
  cfg.alloc = [](std::size_t) -> void * { return nullptr; };
  tftp::Server server(store, cfg);
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  const std::size_t n = request(in, tftp::kOpRrq, "a:\\F.LUA", "octet");
  assert_error(server.on_packet(in, n, kOm, 0, out, sizeof out), out, tftp::ErrorPacket::ServerFailure, kOm);
}

// Store limits of the panel and a failed append or commit -> TFTP Server Failure and the write aborted.
void test_write_limits_and_failures()
{
  MemStore store;
  tftp::Server server(store, test_config(600, 8192));
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\A.LUA", "octet"), kOm, 0, out, sizeof out);
  server.on_packet(in, data(in, 1, 512), kOm, 1, out, sizeof out);
  assert_error(server.on_packet(in, data(in, 2, 100), kOm, 2, out, sizeof out), out, tftp::ErrorPacket::ServerFailure,
               kOm);
  TEST_ASSERT_EQUAL_INT(1, store.abort_count);
  store.append_fails_ = true;
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\A.LUA", "octet"), kOm, 3, out, sizeof out);
  assert_error(server.on_packet(in, data(in, 1, 10), kOm, 4, out, sizeof out), out, tftp::ErrorPacket::ServerFailure,
               kOm);
  store.append_fails_ = false;
  store.commit_fails_ = true;
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\A.LUA", "octet"), kOm, 5, out, sizeof out);
  assert_error(server.on_packet(in, data(in, 1, 10), kOm, 6, out, sizeof out), out, tftp::ErrorPacket::ServerFailure,
               kOm);
  TEST_ASSERT_FALSE(server.transfer_open());
  TEST_ASSERT_EQUAL_INT(g_allocs, g_releases);
}

// The store limit counts the other files without the old version of the same file.
void test_store_limit_replaces_old_size()
{
  MemStore store;
  add_file(store, "A.LUA", 1000);
  tftp::Server server(store, test_config(4096, 1500));
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\A.LUA", "octet"), kOm, 0, out, sizeof out);
  server.on_packet(in, data(in, 1, 512), kOm, 1, out, sizeof out);
  server.on_packet(in, data(in, 2, 512), kOm, 2, out, sizeof out);
  tftp::Out o = server.on_packet(in, data(in, 3, 100), kOm, 3, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
  TEST_ASSERT_EQUAL_UINT32(4, o.len);
  server.tick(5000, out, sizeof out);
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\B.LUA", "octet"), kOm, 5000, out, sizeof out);
  assert_error(server.on_packet(in, data(in, 1, 512), kOm, 5001, out, sizeof out), out,
               tftp::ErrorPacket::ServerFailure, kOm);
}

// Small store limits (128 KB per file, 256 KB store): a write of exactly 128 KB is acknowledged, one byte more is a
// TFTP Server Failure; with 255 KB of other files 1 KB fits and 1 KB + 1 byte fails.
void test_small_store_limits()
{
  constexpr std::size_t kFile = 128u * 1024u;
  constexpr std::size_t kStore = 256u * 1024u;
  MemStore store;
  store.count_only_ = true;
  tftp::Server server(store, test_config(kFile, kStore));
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  std::uint32_t now = 0;
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\A.LUA", "octet"), kOm, now, out, sizeof out);
  const std::uint16_t blocks = static_cast<std::uint16_t>(kFile / 512);
  for (std::uint16_t b = 1; b <= blocks; ++b)
  {
    server.on_packet(in, data(in, b, 512), kOm, ++now, out, sizeof out);
    TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
  }
  assert_error(server.on_packet(in, data(in, static_cast<std::uint16_t>(blocks + 1), 1), kOm, ++now, out, sizeof out),
               out, tftp::ErrorPacket::ServerFailure, kOm);
  store.extra_ = kStore - 1024;
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\B.LUA", "octet"), kOm, ++now, out, sizeof out);
  server.on_packet(in, data(in, 1, 512), kOm, ++now, out, sizeof out);
  server.on_packet(in, data(in, 2, 512), kOm, ++now, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
  assert_error(server.on_packet(in, data(in, 3, 1), kOm, ++now, out, sizeof out), out,
               tftp::ErrorPacket::ServerFailure, kOm);
  TEST_ASSERT_FALSE(server.transfer_open());
}

// Timer table: 100, 200, 400, 800, 1000 ms...; resend on every expiry, the 21st expiry sends "Excessive
// Retransmissions" to the peer and closes (100+200+400+800+17*1000 = 18.5 s).
void test_retransmission_sequence()
{
  MemStore store;
  add_file(store, "F.LUA", 1000);
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpRrq, "a:\\F.LUA", "octet"), kOm, 0, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(100, server.timer_left_ms(0));
  TEST_ASSERT_EQUAL_UINT32(0, server.tick(99, out, sizeof out).len);
  std::uint32_t now = 0;
  const std::uint32_t waits[] = {100, 200, 400, 800, 1000};
  for (unsigned i = 0; i < 20; ++i)
  {
    now += waits[i < 4 ? i : 4];
    const tftp::Out o = server.tick(now, out, sizeof out);
    TEST_ASSERT_EQUAL_UINT32(516, o.len);
    TEST_ASSERT_TRUE(o.to == kOm);
    TEST_ASSERT_EQUAL_UINT16(1, word2(out));
  }
  now += 1000;
  TEST_ASSERT_EQUAL_UINT32(18500, now);
  assert_error(server.tick(now, out, sizeof out), out, tftp::ErrorPacket::ExcessiveRetransmissions, kOm);
  TEST_ASSERT_FALSE(server.transfer_open());
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, server.timer_left_ms(now));
}

// A new block resets the resend count; the last DATA of a read that times out closes without a resend.
void test_resend_count_reset_and_read_last_timeout()
{
  MemStore store;
  add_file(store, "F.LUA", 600);
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpRrq, "a:\\F.LUA", "octet"), kOm, 0, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(516, server.tick(100, out, sizeof out).len);
  server.on_packet(in, ack(in, 1), kOm, 150, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(2, word2(out));
  const std::uint32_t left = server.timer_left_ms(150);
  TEST_ASSERT_EQUAL_UINT32(0, server.tick(150 + left, out, sizeof out).len);
  TEST_ASSERT_FALSE(server.transfer_open());
}

// Karn/Jacobson update: a measured round trip of 20 ms after the first packet gives srtt 90, rttvar 20, timeout 170;
// a restart keeps the timeout and the next update does not measure.
void test_timer_update_math()
{
  tftp::Timer t;
  TEST_ASSERT_EQUAL_UINT32(100, t.init(1000));
  TEST_ASSERT_EQUAL_UINT32(170, t.update(1020));
  TEST_ASSERT_EQUAL_UINT32(170, t.restart(1100));
  TEST_ASSERT_EQUAL_UINT32(170, t.update(1500));
  TEST_ASSERT_FALSE(t.expire(1669));
  TEST_ASSERT_TRUE(t.expire(1670));
  TEST_ASSERT_EQUAL_UINT32(340, t.timeout());
  TEST_ASSERT_EQUAL_UINT32(340, t.update(1700));
  TEST_ASSERT_EQUAL_UINT32(34, t.left_ms(2006));
}

// The timeout doubles to 1000 at most; an expiry far past the deadline counts once.
void test_timer_cap()
{
  tftp::Timer t;
  t.init(0);
  TEST_ASSERT_TRUE(t.expire(5000));
  TEST_ASSERT_EQUAL_UINT32(200, t.timeout());
  TEST_ASSERT_FALSE(t.expire(5199));
  TEST_ASSERT_TRUE(t.expire(5200));
  TEST_ASSERT_TRUE(t.expire(5600));
  TEST_ASSERT_TRUE(t.expire(6400));
  TEST_ASSERT_EQUAL_UINT32(1000, t.timeout());
  TEST_ASSERT_TRUE(t.expire(7400));
  TEST_ASSERT_EQUAL_UINT32(1000, t.timeout());
}

// TFTP stopped (store inactive): packets are ignored and a running transaction is dropped silently at the next
// packet or tick.
void test_inactive_store_drops_transfer()
{
  MemStore store;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\A.LUA", "octet"), kOm, 0, out, sizeof out);
  store.active_ = false;
  TEST_ASSERT_EQUAL_UINT32(0, server.tick(1000, out, sizeof out).len);
  TEST_ASSERT_FALSE(server.transfer_open());
  TEST_ASSERT_EQUAL_INT(1, store.abort_count);
  TEST_ASSERT_EQUAL_UINT32(0, server.on_packet(in, ack(in, 1), kOm, 0, out, sizeof out).len);
  TEST_ASSERT_EQUAL_INT(g_allocs, g_releases);
}

// Z-583: a write left by a silent client (WRQ, ACK 0, DATA 1 / ACK 1, then nothing) is ended by abort() (the TFTP
// stop): no transaction, the writer aborted once, nothing stored; abort() again does nothing; a read from another
// port is then served with DATA 1 instead of "Invalid TID".
void test_abort_ends_abandoned_write()
{
  MemStore store;
  add_file(store, "CONFIG.TXT", 100);
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  tftp::Out o = server.on_packet(in, request(in, tftp::kOpWrq, "a:\\B8TEST.TXT", "octet"), kOm, 0, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
  TEST_ASSERT_EQUAL_UINT16(0, word2(out));
  o = server.on_packet(in, data(in, 1, 512), kOm, 10, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(1, word2(out));
  TEST_ASSERT_TRUE(server.transfer_open());
  server.abort();
  TEST_ASSERT_FALSE(server.transfer_open());
  TEST_ASSERT_EQUAL_INT(1, store.abort_count);
  TEST_ASSERT_EQUAL_INT(0, store.commit_count);
  TEST_ASSERT_EQUAL_UINT32(0, store.stored_file_bytes(tftp::Volume::A, "B8TEST.TXT"));
  TEST_ASSERT_EQUAL_INT(g_allocs, g_releases);
  server.abort();
  TEST_ASSERT_EQUAL_INT(1, store.abort_count);
  o = server.on_packet(in, request(in, tftp::kOpRrq, "a:\\CONFIG.TXT", "octet"), kOmOtherPort, 20, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpData, op_of(out));
  TEST_ASSERT_EQUAL_UINT16(1, word2(out));
  TEST_ASSERT_TRUE(o.to == kOmOtherPort);
  TEST_ASSERT_EQUAL_UINT32(104, o.len);
}

// Z-583: with the store active and no packet after ACK 1, the resend chain alone ends the abandoned write with
// "Excessive Retransmissions" 19309 ms after the last ACK, and the writer is aborted.
void test_silent_writer_ends_by_resend_chain()
{
  MemStore store;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\B8TEST.TXT", "octet"), kOm, 0, out, sizeof out);
  server.on_packet(in, data(in, 1, 512), kOm, 0, out, sizeof out);
  std::uint32_t now = 0;
  tftp::Out o;
  while (server.transfer_open() && now <= 30000)
  {
    const std::uint32_t left = server.timer_left_ms(now);
    now += left > 0 ? left : 1;
    o = server.tick(now, out, sizeof out);
  }
  TEST_ASSERT_FALSE(server.transfer_open());
  // Each expiry doubles the timeout up to 1000 ms (tftp_timer.h); with the 0 ms round trip measured on DATA 1 the
  // chain of 20 resends and the 21st expiry ends 19309 ms after the last ACK (the hypothesis "about 19 s" of Z-583).
  TEST_ASSERT_EQUAL_UINT32(19309, now);
  assert_error(o, out, tftp::ErrorPacket::ExcessiveRetransmissions, kOm);
  TEST_ASSERT_EQUAL_INT(1, store.abort_count);
  TEST_ASSERT_EQUAL_INT(g_allocs, g_releases);
}

// Z-590 (panel side): start_ftp, three RRQs that never get an ACK (the first opens the transaction, the other two
// from other ports get "Invalid TID"), then the TFTP stop: no transaction is left and the one reader opened is
// closed, so no file stays held open for the script task (the CLU-side hipoteza of Z-590).
void test_unacked_reads_then_stop_leave_nothing_open()
{
  MemStore store;
  add_file(store, "CONFIG.TXT", 1000);
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpRrq, "a:\\CONFIG.TXT", "octet"), kOm, 0, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpData, op_of(out));
  tftp::Out o = server.on_packet(in, request(in, tftp::kOpRrq, "a:\\CONFIG.TXT", "octet"), kOmOtherPort, 5, out,
                                 sizeof out);
  assert_error(o, out, tftp::ErrorPacket::InvalidTid, kOmOtherPort);
  o = server.on_packet(in, request(in, tftp::kOpRrq, "a:\\CONFIG.TXT", "octet"), kOther, 6, out, sizeof out);
  assert_error(o, out, tftp::ErrorPacket::InvalidTid, kOther);
  server.abort();
  TEST_ASSERT_FALSE(server.transfer_open());
  TEST_ASSERT_EQUAL_INT(1, store.close_count);
  TEST_ASSERT_EQUAL_INT(g_allocs, g_releases);
}

// Z-862 (A3-11): a format or forget during a download aborts the server transaction first; the next ACK of the
// client gets no further DATA, only "Illegal Operation" as a stray ACK without a transaction (before the fix the
// closed reader gave a 0-byte last block, a cut file as success).
void test_abort_mid_read_sends_no_more_data()
{
  MemStore store;
  add_file(store, "CONFIG.TXT", 1000);
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpRrq, "a:\\CONFIG.TXT", "octet"), kOm, 0, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpData, op_of(out));
  server.abort();
  TEST_ASSERT_FALSE(server.transfer_open());
  TEST_ASSERT_EQUAL_INT(1, store.close_count);
  std::memset(out, 0, sizeof out);
  const tftp::Out o = server.on_packet(in, ack(in, 1), kOm, 10, out, sizeof out);
  assert_error(o, out, tftp::ErrorPacket::IllegalOperation, kOm);
  TEST_ASSERT_FALSE(server.transfer_open());
}

// A datagram longer than 576 bytes is cut like the CLU receive buffer: DATA keeps 572 bytes.
void test_long_datagram_cut()
{
  MemStore store;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  server.on_packet(in, request(in, tftp::kOpWrq, "a:\\A.LUA", "octet"), kOm, 0, out, sizeof out);
  server.on_packet(in, data(in, 1, 700), kOm, 1, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(1, word2(out));
  server.on_packet(in, data(in, 2, 0), kOm, 2, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(572, store.stored_file_bytes(tftp::Volume::A, "A.LUA"));
}

// A too small output buffer: nothing happens.
void test_small_out_buffer()
{
  MemStore store;
  add_file(store, "F.LUA", 10);
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  const std::size_t n = request(in, tftp::kOpRrq, "a:\\F.LUA", "octet");
  TEST_ASSERT_EQUAL_UINT32(0, server.on_packet(in, n, kOm, 0, out, tftp::kMaxPacketSize - 1).len);
  TEST_ASSERT_FALSE(server.transfer_open());
}

// A short read of the store gives a short (last) block like `_io_read`.
void test_short_read_is_last_block()
{
  MemStore store;
  add_file(store, "F.LUA", 1000);
  store.short_read_ = true;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  const tftp::Out o =
      server.on_packet(in, request(in, tftp::kOpRrq, "a:\\F.LUA", "octet"), kOm, 0, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(4, o.len);
  server.on_packet(in, ack(in, 1), kOm, 1, out, sizeof out);
  TEST_ASSERT_FALSE(server.transfer_open());
}


// TFTP names follow the MFS long-name rule like the port 24 shell: a WRQ of a:\A+B(1).LUA stores A+B(1).LUA and an
// RRQ of it reads it back.
void test_mfs_long_name_write_and_read()
{
  MemStore store;
  tftp::Server server(store, test_config());
  std::uint8_t in[kBuf];
  std::uint8_t out[kBuf];
  tftp::Out o = server.on_packet(in, request(in, tftp::kOpWrq, "a:\\A+B(1).LUA", "octet"), kOm, 0, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
  o = server.on_packet(in, data(in, 1, 100), kOm, 10, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpAck, op_of(out));
  TEST_ASSERT_EQUAL_UINT32(100, store.stored_file_bytes(tftp::Volume::A, "A+B(1).LUA"));
  o = server.tick(10 + server.timer_left_ms(10), out, sizeof out);
  TEST_ASSERT_FALSE(server.transfer_open());
  o = server.on_packet(in, request(in, tftp::kOpRrq, "a:\\A+B(1).LUA", "octet"), kOm, 20000, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT16(tftp::kOpData, op_of(out));
  TEST_ASSERT_EQUAL_UINT32(104, o.len);
}

// Store limits shared with the port 24 copy: file limit, store limit, the replaced file's bytes not counted, exact
// limits allowed.
void test_exceeds_store_limits()
{
  TEST_ASSERT_FALSE(tftp::exceeds_store_limits(512, 0, 0, 512, 2048));
  TEST_ASSERT_TRUE(tftp::exceeds_store_limits(513, 0, 0, 512, 2048));
  TEST_ASSERT_FALSE(tftp::exceeds_store_limits(500, 1548, 0, 512, 2048));
  TEST_ASSERT_TRUE(tftp::exceeds_store_limits(500, 1549, 0, 512, 2048));
  TEST_ASSERT_FALSE(tftp::exceeds_store_limits(500, 1848, 300, 512, 2048));
  TEST_ASSERT_TRUE(tftp::exceeds_store_limits(100, 0, 0, 512, 64));
  TEST_ASSERT_FALSE(tftp::exceeds_store_limits(10, 5, 20, 512, 2048));
}

// read_span (the count a Reader copies): the whole request inside the content, the short last piece when the request
// passes the end (113 B asked in 64 B pieces: 64, then 49), 0 at and past the end and for an empty file, 0 for len 0.
void test_read_span()
{
  TEST_ASSERT_EQUAL_size_t(64, tftp::read_span(113, 0, 64));
  TEST_ASSERT_EQUAL_size_t(49, tftp::read_span(113, 64, 64));
  TEST_ASSERT_EQUAL_size_t(1, tftp::read_span(113, 112, 64));
  TEST_ASSERT_EQUAL_size_t(0, tftp::read_span(113, 113, 64));
  TEST_ASSERT_EQUAL_size_t(0, tftp::read_span(113, 114, 64));
  TEST_ASSERT_EQUAL_size_t(64, tftp::read_span(128, 64, 64));
  TEST_ASSERT_EQUAL_size_t(0, tftp::read_span(0, 0, 64));
  TEST_ASSERT_EQUAL_size_t(0, tftp::read_span(113, 10, 0));
}

// Runs the TFTP server tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_read_span);
  RUN_TEST(test_error_packets_like_clu);
  RUN_TEST(test_read_two_blocks);
  RUN_TEST(test_read_full_block_then_empty);
  RUN_TEST(test_options_ignored);
  RUN_TEST(test_write_and_linger);
  RUN_TEST(test_linger_new_write_from_new_port_stores_both_files);
  RUN_TEST(test_linger_after_empty_last_block_is_replaced);
  RUN_TEST(test_linger_read_from_new_peer_served);
  RUN_TEST(test_linger_replacement_releases_before_alloc);
  RUN_TEST(test_linger_same_peer_repeated_data_reacked_twice);
  RUN_TEST(test_linger_same_peer_request_illegal);
  RUN_TEST(test_linger_other_peer_non_request_invalid_tid);
  RUN_TEST(test_linger_other_peer_short_packet_invalid_tid);
  RUN_TEST(test_running_write_other_peer_request_invalid_tid);
  RUN_TEST(test_read_other_peer_request_invalid_tid);
  RUN_TEST(test_linger_tick_after_replacement_concerns_new_transaction);
  RUN_TEST(test_linger_malformed_request_from_new_peer);
  RUN_TEST(test_linger_replaced_flag_only_on_that_call);
  RUN_TEST(test_write_duplicate_and_future_block);
  RUN_TEST(test_stray_peer_invalid_tid);
  RUN_TEST(test_short_packet_from_peer_invalid_tid);
  RUN_TEST(test_new_request_from_peer_illegal);
  RUN_TEST(test_peer_error_and_wrong_opcode);
  RUN_TEST(test_read_wrong_ack_ignored);
  RUN_TEST(test_request_errors);
  RUN_TEST(test_write_m_volume_and_generated_file_accepted);
  RUN_TEST(test_alloc_failure);
  RUN_TEST(test_write_limits_and_failures);
  RUN_TEST(test_store_limit_replaces_old_size);
  RUN_TEST(test_small_store_limits);
  RUN_TEST(test_retransmission_sequence);
  RUN_TEST(test_resend_count_reset_and_read_last_timeout);
  RUN_TEST(test_timer_update_math);
  RUN_TEST(test_timer_cap);
  RUN_TEST(test_inactive_store_drops_transfer);
  RUN_TEST(test_abort_ends_abandoned_write);
  RUN_TEST(test_silent_writer_ends_by_resend_chain);
  RUN_TEST(test_unacked_reads_then_stop_leave_nothing_open);
  RUN_TEST(test_abort_mid_read_sends_no_more_data);
  RUN_TEST(test_long_datagram_cut);
  RUN_TEST(test_small_out_buffer);
  RUN_TEST(test_short_read_is_last_block);
  RUN_TEST(test_resolve_volume_path_walk);
  RUN_TEST(test_resolve_relative_to_current_dir);
  RUN_TEST(test_directory_transfer_names);
  RUN_TEST(test_write_into_missing_directory);
  RUN_TEST(test_exceeds_store_limits);
  RUN_TEST(test_mfs_long_name_write_and_read);
  return UNITY_END();
}
