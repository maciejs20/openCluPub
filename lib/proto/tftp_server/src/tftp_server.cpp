// TFTP server like RTCS TFTPSRV of CLU 5.15.24 (see tftp_server.h): request parsing (TFTPSRV_service_request), the
// read and write transaction over the Store (TFTPSRV_service_transaction), the retransmission timer
// (TFTPSRV_service_timer) and the CLU error packets.  No sockets and no clock of its own; one task.  Tested natively.

#include "tftp_server.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include "mfs_dirs.h"
#include "mfs_name.h"

namespace tftp
{

namespace
{

// A relative request name joined to the MFS current directory: the longest directory of the shell
// (mfs::kPathMax characters) with its NUL, the separator and the request name (at most the received datagram).
constexpr std::size_t kRelativePathMax = mfs::kPathMax + 1 + 1 + kReceiveCap;
static_assert(kRelativePathMax == 97 + kReceiveCap, "same size as before the constant was named");

// Code and text of one CLU error packet.
struct ErrorDef
{
  std::uint16_t code;
  const char *text;
};

// The error packets in ErrorPacket order (texts from the CLU init data at img:0xf63f0; codes of "Server Busy" and
// "Excessive Retransmissions" are a hypothesis, Z-215).
constexpr ErrorDef kErrors[] = {
    {5, "Invalid TID"},
    {4, "Illegal Operation"},
    {2, "Access Violation"},
    {0, "TFTP Server Failure"},
    {0, "Server Busy"},
    {0, "Excessive Retransmissions"},
    {1, "File Not Found"},
    {6, "File Already Exists"},
};

// Big-endian 16-bit value at `p`.
std::uint16_t be16(const std::uint8_t *p)
{
  return static_cast<std::uint16_t>((static_cast<std::uint16_t>(p[0]) << 8) | p[1]);
}

// Writes `value` big-endian at `p`.
void put_be16(std::uint8_t *p, std::uint32_t value)
{
  p[0] = static_cast<std::uint8_t>((value >> 8) & 0xffu);
  p[1] = static_cast<std::uint8_t>(value & 0xffu);
}

// ASCII lower case of `c` (other bytes unchanged).
char ascii_lower(char c)
{
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

// ASCII upper case of `c` (other bytes unchanged).
char ascii_upper(char c)
{
  return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
}

// Appends one directory or file name to the store path `name` at `n` in upper case: false for a character the
// MFS long-name rule (mfs::lfn_char, like the port 24 shell) refuses or a path that does not fit `name_cap`.
bool push_name(const char *comp, std::size_t len, char *name, std::size_t &n, std::size_t name_cap)
{
  const std::size_t sep = n > 0 ? 1 : 0;
  if (n + sep + len + 1 > name_cap)
  {
    return false;
  }
  if (sep != 0)
  {
    name[n++] = '/';
  }
  for (std::size_t i = 0; i < len; ++i)
  {
    if (!mfs::lfn_char(comp[i]))
    {
      return false;
    }
    name[n++] = ascii_upper(comp[i]);
  }
  name[n] = '\0';
  return true;
}

// Removes the last name of the store path `name` (length `n`).
void pop_name(char *name, std::size_t &n)
{
  while (n > 0 && name[n - 1] != '/')
  {
    --n;
  }
  n = n > 0 ? n - 1 : 0;
  name[n] = '\0';
}

// Length of the name at `p` (up to a separator or the end).
std::size_t name_len(const char *p)
{
  std::size_t len = 0;
  while (p[len] != '\0' && p[len] != '\\' && p[len] != '/')
  {
    ++len;
  }
  return len;
}

// True for "." (len 1) or ".." (len 2).
bool dot_name(const char *comp, std::size_t len, std::size_t dots)
{
  return len == dots && comp[0] == '.' && (dots == 1 || comp[1] == '.');
}

// One directory name of the walk of MFS_Find_directory (0x94d3e) from the store directory `name`: at the root "."
// ends the walk there (the rest of the directories is not read, 0x94dd4) and ".." fails (0x94e40); below it "." and
// ".." are the real dot entries of the directory; any other name must be an existing directory of the store.
PathResult walk_dir(const Store &store, Volume volume, const char *comp, std::size_t len, char *name, std::size_t &n,
                    std::size_t name_cap, bool &stop)
{
  if (dot_name(comp, len, 1))
  {
    stop = n == 0;
    return PathResult::Ok;
  }
  if (dot_name(comp, len, 2))
  {
    if (n == 0)
    {
      return PathResult::Missing;
    }
    pop_name(name, n);
    return PathResult::Ok;
  }
  if (!push_name(comp, len, name, n, name_cap))
  {
    return PathResult::Invalid;
  }
  return store.dir_exists(volume, name) ? PathResult::Ok : PathResult::Missing;
}

// The "a:" or "m:" prefix (volume letter in any case); false for any other start.
bool volume_prefix(const char *filename, Volume *volume)
{
  if (filename[0] == '\0' || filename[1] != ':')
  {
    return false;
  }
  const char vol = ascii_lower(filename[0]);
  *volume = vol == 'm' ? Volume::M : Volume::A;
  return vol == 'a' || vol == 'm';
}

} // namespace

// The rest of the content from `offset`, at most `len`; 0 at or past the end.
std::size_t read_span(std::size_t size, std::size_t offset, std::size_t len)
{
  if (offset >= size)
  {
    return 0;
  }
  const std::size_t rest = size - offset;
  return len < rest ? len : rest;
}

// "a:\" or "m:\" (volume letter in any case), or "a:"/"m:" and a name taken after the MFS current directory of the
// volume (P-43), then the names separated by '\' or '/' (MFS_Parse_next_filename);
// empty names are skipped.  Every name but the last is a directory walked like MFS_Find_directory (walk_dir); the
// last is the file, which "." and ".." never are (the CLU finds the dot entry, a directory, and the open fails).
PathResult resolve_volume_path(const char *filename, const Store &store, Volume *volume, char *name,
                               std::size_t name_cap)
{
  if (name_cap == 0 || !volume_prefix(filename, volume))
  {
    return PathResult::Invalid;
  }
  // A relative name goes after the MFS current directory of the volume: "<dir>\<rest>" walked from the root.
  char joined[kRelativePathMax];
  const char *p = filename + 2;
  if (*p == '\0')
  {
    // "a:" alone: the directory itself, which no transfer opens.
    return PathResult::Invalid;
  }
  if (*p != '\\' && *p != '/')
  {
    const int len = std::snprintf(joined, sizeof joined, "%s\\%s", store.current_dir(*volume), p);
    if (len < 0 || static_cast<std::size_t>(len) >= sizeof joined)
    {
      return PathResult::Invalid;
    }
    p = joined;
  }
  std::size_t n = 0;
  name[0] = '\0';
  const char *file = nullptr;
  std::size_t file_len = 0;
  bool stop = false;
  while (*p != '\0')
  {
    const std::size_t len = name_len(p);
    if (len > 0)
    {
      // The previous name was a directory: walk it before taking this one.
      if (file != nullptr && !stop)
      {
        const PathResult r = walk_dir(store, *volume, file, file_len, name, n, name_cap, stop);
        if (r != PathResult::Ok)
        {
          return r;
        }
      }
      file = p;
      file_len = len;
    }
    p += len;
    if (*p != '\0')
    {
      ++p;
    }
  }
  if (file == nullptr)
  {
    return PathResult::Invalid;
  }
  if (dot_name(file, file_len, 1) || dot_name(file, file_len, 2))
  {
    return PathResult::Missing;
  }
  return push_name(file, file_len, name, n, name_cap) ? PathResult::Ok : PathResult::Invalid;
}

namespace
{

// TFTPSRV_service_request field check: the file name from byte 2 and the mode after it must both end with a NUL
// inside the `len` received bytes; `mode` receives the offset of the mode.  False -> "Illegal Operation".
bool request_fields(const std::uint8_t *in, std::size_t len, std::size_t *mode)
{
  std::size_t i = 2;
  while (i < len && in[i] != 0)
  {
    ++i;
  }
  *mode = i + 1;
  for (std::size_t j = i + 1; j < len; ++j)
  {
    if (in[j] == 0)
    {
      return true;
    }
  }
  return false;
}

// Default allocator of the transaction state.
void *default_alloc(std::size_t bytes)
{
  return std::malloc(bytes);
}

// Default release of the transaction state.
void default_release(void *ptr)
{
  std::free(ptr);
}

} // namespace

// TFTP error code of `packet`.
std::uint16_t error_code(ErrorPacket packet)
{
  return kErrors[static_cast<std::size_t>(packet)].code;
}

// Error text of `packet` as the CLU sends it.
const char *error_text(ErrorPacket packet)
{
  return kErrors[static_cast<std::size_t>(packet)].text;
}

// Writes the 29-byte CLU error packet of `packet` into `out`: opcode 5, code, text zero-padded to 25 bytes.
std::size_t build_error(ErrorPacket packet, std::uint8_t *out)
{
  std::memset(out, 0, kErrorPacketSize);
  put_be16(out, kOpError);
  put_be16(out + 2, error_code(packet));
  const char *text = error_text(packet);
  const std::size_t n = std::strlen(text);
  std::memcpy(out + 4, text, n < kErrorTextCap ? n : kErrorTextCap);
  return kErrorPacketSize;
}

// State of one transaction (CLU transaction block of 0x24c bytes), allocated per transaction.
struct Server::Transfer
{
  Peer peer{};
  bool writing = false;
  // 0x44: the last DATA was sent (read) or received (write).
  bool last = false;
  std::uint8_t retransmissions = 0;
  Volume volume = Volume::A;
  // 0x24: the next block number (incremented by building DATA, after building an ACK).
  std::uint32_t block = 0;
  Timer timer{};
  Reader *reader = nullptr;
  Writer *writer = nullptr;
  // Write whose file cannot be opened (a missing directory, Z-560): the blocks are ACKed but not stored, and the last
  // one gets "TFTP Server Failure" instead of its ACK, like the CLU that opens the file only then.
  bool doomed = false;
  std::size_t offset = 0;
  std::size_t received = 0;
  std::size_t existing_bytes = 0;
  std::size_t store_snapshot = 0;
  char name[kMaxNameLen + 1]{};
  std::size_t packet_len = 0;
  std::uint8_t packet[kMaxPacketSize]{};
};

// Binds the server to `store` and the limits; null allocator members use malloc/free.
Server::Server(Store &store, const Config &config) : store_(store), config_(config)
{
  if (config_.alloc == nullptr || config_.release == nullptr)
  {
    config_.alloc = default_alloc;
    config_.release = default_release;
  }
}

// Ends a running transaction (a write is aborted).
Server::~Server()
{
  close_transfer();
}

// Handles one datagram: ignored while the store is inactive (a running transaction is dropped silently); a request
// without a transaction, otherwise a packet of the transaction.
Out Server::on_packet(const std::uint8_t *in, std::size_t in_len, const Peer &from, std::uint32_t now_ms,
                      std::uint8_t *out, std::size_t out_cap)
{
  linger_replaced_ = false;
  if (out == nullptr || out_cap < kMaxPacketSize || in == nullptr)
  {
    return {};
  }
  if (!store_.active())
  {
    close_transfer();
    return {};
  }
  // RTCS recvfrom into the 0x240-byte buffer cuts a longer datagram.
  const std::size_t len = in_len < kReceiveCap ? in_len : kReceiveCap;
  if (transfer_ != nullptr && request_replaces_linger(in, len, from))
  {
    close_transfer();
    linger_replaced_ = true;
  }
  if (transfer_ == nullptr)
  {
    return on_request(in, len, from, now_ms, out);
  }
  return on_transfer_packet(in, len, from, now_ms, out);
}

// True when the datagram is an RRQ/WRQ of a peer other than the writer of a committed write that only waits for its
// last timeout (op. 2026-10-31, A-81, Z-888): nothing is left to lose but the re-ACK of a repeated last DATA.  A packet
// shorter than 4 bytes never qualifies, it stays "Invalid TID".  A doomed or failed write has closed before this.
bool Server::request_replaces_linger(const std::uint8_t *in, std::size_t len, const Peer &from) const
{
  const Transfer &t = *transfer_;
  if (!t.writing || !t.last || t.writer != nullptr || from == t.peer || len < 4)
  {
    return false;
  }
  const std::uint16_t op = be16(in);
  return op == kOpRrq || op == kOpWrq;
}

// Retransmission timer: on expiry a finished transaction closes, otherwise the last packet goes again; after the 20th
// resend "Excessive Retransmissions" goes to the peer and the transaction closes.
Out Server::tick(std::uint32_t now_ms, std::uint8_t *out, std::size_t out_cap)
{
  if (transfer_ == nullptr || out == nullptr || out_cap < kMaxPacketSize)
  {
    return {};
  }
  if (!store_.active())
  {
    close_transfer();
    return {};
  }
  if (!transfer_->timer.expire(now_ms))
  {
    return {};
  }
  if (transfer_->last)
  {
    close_transfer();
    return {};
  }
  ++transfer_->retransmissions;
  if (transfer_->retransmissions > kMaxRetransmissions)
  {
    return fail(ErrorPacket::ExcessiveRetransmissions, transfer_->peer, out);
  }
  return send_packet(out);
}

// Milliseconds left on the timer of the running transaction; UINT32_MAX without one.
std::uint32_t Server::timer_left_ms(std::uint32_t now_ms) const
{
  return transfer_ == nullptr ? UINT32_MAX : transfer_->timer.left_ms(now_ms);
}

// TFTPSRV_service_request: checks the fields and the opcode, takes the transaction memory, checks the mode, opens the
// file and sends the first DATA (read) or ACK 0 (write); every refusal answers the sender with its error packet.
Out Server::on_request(const std::uint8_t *in, std::size_t len, const Peer &from, std::uint32_t now_ms,
                       std::uint8_t *out)
{
  std::size_t mode_at = 0;
  if (!request_fields(in, len, &mode_at))
  {
    return fail(ErrorPacket::IllegalOperation, from, out);
  }
  const std::uint16_t op = be16(in);
  if (op != kOpRrq && op != kOpWrq)
  {
    return fail(ErrorPacket::IllegalOperation, from, out);
  }
  const char *filename = reinterpret_cast<const char *>(in + 2);
  const char *mode = reinterpret_cast<const char *>(in + mode_at);
  ErrorPacket error = ErrorPacket::ServerFailure;
  if (std::strcmp(mode, "netascii") != 0 && std::strcmp(mode, "octet") != 0)
  {
    error = ErrorPacket::AccessViolation;
  }
  else if (open_transfer(op == kOpWrq, filename, from, &error))
  {
    transfer_->timer.init(now_ms);
    return send_packet(out);
  }
  return fail(error, from, out);
}

// Takes the transaction memory and opens the file; on success the first packet is built.  False with `error` set
// (the memory released).
bool Server::open_transfer(bool writing, const char *filename, const Peer &from, ErrorPacket *error)
{
  void *mem = config_.alloc(sizeof(Transfer));
  if (mem == nullptr)
  {
    *error = ErrorPacket::ServerFailure;
    return false;
  }
  transfer_ = new (mem) Transfer();
  transfer_->peer = from;
  transfer_->writing = writing;
  const bool opened = writing ? open_write(filename, error) : open_read(filename, error);
  if (!opened)
  {
    close_transfer();
    return false;
  }
  if (writing)
  {
    build_ack();
  }
  else
  {
    build_data();
  }
  return true;
}

// Opens the file of a read (RTCS_io_open at the request, TFTPSRV_open_device 0x90c46); a bad name, a missing directory
// or file -> "File Not Found".
bool Server::open_read(const char *filename, ErrorPacket *error)
{
  Transfer &t = *transfer_;
  *error = ErrorPacket::FileNotFound;
  if (resolve_volume_path(filename, store_, &t.volume, t.name, sizeof(t.name)) != PathResult::Ok)
  {
    return false;
  }
  t.reader = store_.read(t.volume, t.name);
  return t.reader != nullptr;
}

// Opens the file of a write: a bad name -> "File Not Found", a writer that does not start -> "TFTP Server Failure";
// every volume and name is writable like on the CLU (Z-217).  A name the CLU cannot open (a missing directory, ".."
// at the root) is accepted: TFTPSRV_open_device (0x90c4e) only keeps the name for a write and the file is opened after
// the last block (0x90e1c), whose failure answers "TFTP Server Failure" (0x90e5a..0x90e8e) - Z-560.
bool Server::open_write(const char *filename, ErrorPacket *error)
{
  Transfer &t = *transfer_;
  const PathResult path = resolve_volume_path(filename, store_, &t.volume, t.name, sizeof(t.name));
  if (path == PathResult::Invalid)
  {
    *error = ErrorPacket::FileNotFound;
    return false;
  }
  t.store_snapshot = store_.store_bytes();
  if (path == PathResult::Missing)
  {
    t.doomed = true;
    return true;
  }
  Writer *writer = store_.write(t.volume, t.name);
  if (writer == nullptr || !writer->begin())
  {
    *error = ErrorPacket::ServerFailure;
    return false;
  }
  t.writer = writer;
  t.existing_bytes = store_.stored_file_bytes(t.volume, t.name);
  return true;
}

// TFTPSRV_service_transaction: another sender or a short packet -> "Invalid TID" (the transaction continues); an
// ERROR of the peer closes silently, another unexpected opcode closes with "Illegal Operation"; DATA / ACK go on.
Out Server::on_transfer_packet(const std::uint8_t *in, std::size_t len, const Peer &from, std::uint32_t now_ms,
                               std::uint8_t *out)
{
  if (!(from == transfer_->peer) || len < 4)
  {
    std::size_t n = build_error(ErrorPacket::InvalidTid, out);
    return Out{n, from};
  }
  const std::uint16_t op = be16(in);
  const std::uint16_t expected = transfer_->writing ? kOpData : kOpAck;
  if (op != expected)
  {
    if (op == kOpError)
    {
      close_transfer();
      return {};
    }
    return fail(ErrorPacket::IllegalOperation, from, out);
  }
  if (transfer_->writing)
  {
    return on_data(in, len, now_ms, out);
  }
  return on_ack(be16(in + 2), now_ms, out);
}

// DATA of a write: the expected block is stored (when the writer is still open) and ACKed, a short block (< 512)
// commits the file before its ACK; the previous block restarts the timer and is re-ACKed; other blocks are ignored.
// A doomed write counts the blocks against the limits without storing them and fails at its last block.
Out Server::on_data(const std::uint8_t *in, std::size_t len, std::uint32_t now_ms, std::uint8_t *out)
{
  Transfer &t = *transfer_;
  const std::uint32_t block = be16(in + 2);
  if (block != t.block)
  {
    if (block + 1u != t.block)
    {
      return {};
    }
    t.timer.restart(now_ms);
    return send_packet(out);
  }
  const std::size_t data_len = len - 4;
  if ((t.writer != nullptr || t.doomed) && !store_data(in + 4, data_len))
  {
    return fail(ErrorPacket::ServerFailure, t.peer, out);
  }
  t.last = data_len < kBlockSize;
  if (t.last && t.doomed)
  {
    return fail(ErrorPacket::ServerFailure, t.peer, out);
  }
  build_ack();
  t.timer.update(now_ms);
  if (t.last && t.writer != nullptr)
  {
    Writer *writer = t.writer;
    t.writer = nullptr;
    // A failed commit cleans its own `.tmp`; the final ACK is not sent (CLU: "ERR write len").
    if (!writer->commit())
    {
      return fail(ErrorPacket::ServerFailure, t.peer, out);
    }
  }
  return send_packet(out);
}

// Appends one DATA block within openClu's limits; false over a limit or on a write error.
bool Server::store_data(const std::uint8_t *data, std::size_t len)
{
  Transfer &t = *transfer_;
  const std::size_t next = t.received + len;
  if (over_limit(next))
  {
    return false;
  }
  if (len > 0 && t.writer != nullptr && !t.writer->append(data, len))
  {
    return false;
  }
  t.received = next;
  return true;
}

// ACK of a read: only the current block counts; after the last DATA it closes the transaction, otherwise the next
// DATA goes out with an updated timer.
Out Server::on_ack(std::uint16_t block, std::uint32_t now_ms, std::uint8_t *out)
{
  Transfer &t = *transfer_;
  if (block != t.block)
  {
    return {};
  }
  if (t.last)
  {
    close_transfer();
    return {};
  }
  build_data();
  t.timer.update(now_ms);
  return send_packet(out);
}

// TFTPSRV_build_DATA: reads the next block (a short read gives a short block), numbers it, marks it last when it is
// shorter than 512 bytes and resets the resend count.
void Server::build_data()
{
  Transfer &t = *transfer_;
  const std::size_t size = t.reader->size();
  const std::size_t remain = size > t.offset ? size - t.offset : 0;
  const std::size_t want = remain < kBlockSize ? remain : kBlockSize;
  const std::size_t got = want > 0 ? t.reader->read(t.offset, t.packet + 4, want) : 0;
  const std::size_t n = got < want ? got : want;
  t.offset += n;
  ++t.block;
  put_be16(t.packet, kOpData);
  put_be16(t.packet + 2, t.block);
  t.packet_len = 4 + n;
  t.last = n < kBlockSize;
  t.retransmissions = 0;
}

// TFTPSRV_build_ACK: acknowledges the current block number, then counts it up; resets the resend count.
void Server::build_ack()
{
  Transfer &t = *transfer_;
  put_be16(t.packet, kOpAck);
  put_be16(t.packet + 2, t.block);
  ++t.block;
  t.packet_len = 4;
  t.retransmissions = 0;
}

// Copies the last built packet of the transaction into `out` for the peer.
Out Server::send_packet(std::uint8_t *out) const
{
  std::memcpy(out, transfer_->packet, transfer_->packet_len);
  return Out{transfer_->packet_len, transfer_->peer};
}

// Closes the transaction (if any) and answers `to` with the error packet `packet`.  `to` is copied first: it may be
// the peer field of the transaction that closes.
Out Server::fail(ErrorPacket packet, const Peer &to, std::uint8_t *out)
{
  const Peer target = to;
  close_transfer();
  return Out{build_error(packet, out), target};
}

// TFTPSRV_close_transaction: closes the reader, aborts an open writer and releases the transaction memory.
void Server::close_transfer()
{
  if (transfer_ == nullptr)
  {
    return;
  }
  if (transfer_->reader != nullptr)
  {
    transfer_->reader->close();
  }
  if (transfer_->writer != nullptr)
  {
    transfer_->writer->abort();
  }
  transfer_->~Transfer();
  config_.release(transfer_);
  transfer_ = nullptr;
}

// True when `next` bytes of the file exceed the file limit or, with the rest of the store (minus the old version of
// this file), the store limit.
bool Server::over_limit(std::size_t next) const
{
  const Transfer &t = *transfer_;
  return exceeds_store_limits(next, t.store_snapshot, t.existing_bytes, config_.max_file_bytes,
                              config_.max_store_bytes);
}

// File limit first, then the store without the replaced file's old bytes (see the header).
bool exceeds_store_limits(std::size_t next, std::size_t store_bytes, std::size_t existing_bytes, std::size_t max_file,
                          std::size_t max_store)
{
  if (next > max_file || next > max_store)
  {
    return true;
  }
  const std::size_t base = store_bytes >= existing_bytes ? store_bytes - existing_bytes : 0;
  return base > max_store - next;
}

} // namespace tftp
