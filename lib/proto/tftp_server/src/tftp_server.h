#pragma once

// TFTP server of the panel like RTCS TFTPSRV of CLU 5.15.24 (N:155935-156740, R27-R29): one transaction at a time on
// the listen socket, blocks of 512 bytes, request options ignored (no OACK), the CLU retransmission timer
// (tftp_timer.h) with at most 20 resends, and the CLU error packets (always 29 bytes, texts and codes of
// error_text() / error_code()).  `netascii` is served like `octet` (F-19, P-08 - CRLF bytes stay).
//
// Behaviour:
//  - without a transaction every datagram is a request: no NUL after the file name or the mode, or an opcode other
//    than RRQ/WRQ -> "Illegal Operation"; a mode other than "netascii"/"octet" (case-sensitive strcmp) -> "Access
//    Violation"; a file that cannot be opened -> "File Not Found"; a write is accepted on both volumes and for every
//    name like the CLU (also m: and the files the panel generates, which are rewritten at their next regeneration,
//    Z-217); a store or memory failure -> "TFTP Server
//    Failure"; the names may hold directories (resolve_volume_path); a write whose directory is missing is accepted
//    and its last block answered with "TFTP Server Failure" (Z-560);
//  - during a transaction a datagram from another address or port gets "Invalid TID" and the transaction continues
//    (one exception below, a finished write);
//    one shorter than 4 bytes from the peer gets "Invalid TID" too; an ERROR from the peer ends it silently, any other
//    unexpected opcode (also a new RRQ/WRQ of the peer) ends it with "Illegal Operation";
//  - read: ACK of the current block sends the next DATA, ACK of the last one ends the transaction, other ACKs are
//    ignored; write: the expected DATA is stored and ACKed, the previous one re-ACKed (timer restarted), others
//    ignored; after the final ACK of a write the transaction stays until one timeout (a repeated last DATA is
//    re-ACKed); in that wait an RRQ/WRQ of at least 4 bytes from another address or port closes the finished write
//    and is handled as a new request, also when that refuses it (panel only, the CLU answers "Invalid TID":
//    op. 2026-10-31, A-81, Z-888); when the last DATA of a read times out the transaction ends without a resend
//    (TFTPSRV_service_timer);
//  - limits of the panel store (`Config`): over a limit, a failed append or commit -> "TFTP Server Failure" and the
//    transaction ends (the CLU fails like this over its 5 MB RAM buffer).
//
// Threads: one task only (the grenton task).  No sockets and no clock of its own: the caller passes the peer and the
// time and sends what `Out` names.  Memory: the transaction state with its packet buffer (about 600 B) is taken from
// `Config::alloc` when a request is accepted and released when the transaction ends (CLAUDE.md §4: buffers only for
// the duration of a transfer).  `Store` must outlive the `Server`.  While the store is inactive (TFTP stopped) every
// packet is ignored and a running transaction is dropped without an answer, like TFTPSRV_stop aborting the task.
//
// Reading is streamed (the file need not fit in RAM).  Writing: begin / append / commit / abort, so the LittleFS layer
// can write a `.tmp` and rename it atomically (D-05).

#include <cstddef>
#include <cstdint>

#include "tftp_timer.h"

namespace tftp
{

constexpr std::uint16_t kOpRrq = 1;
constexpr std::uint16_t kOpWrq = 2;
constexpr std::uint16_t kOpData = 3;
constexpr std::uint16_t kOpAck = 4;
constexpr std::uint16_t kOpError = 5;

// TFTPSRV_build_DATA reads 0x200 bytes per block.
constexpr std::size_t kBlockSize = 512;
// Largest packet the server sends (DATA with a full block).
constexpr std::size_t kMaxPacketSize = 4 + kBlockSize;
// Receive buffer of TFTPSRV_service_request / _transaction (0x240): longer datagrams are cut to it.
constexpr std::size_t kReceiveCap = 576;
// Every CLU error packet is sent with length 0x1d: opcode, code and a 25-byte text area padded with zeros.
constexpr std::size_t kErrorPacketSize = 29;
constexpr std::size_t kErrorTextCap = kErrorPacketSize - 4;
// TFTPSRV_service_timer: the 21st expiry of one packet ends the transaction (0x14 < count).
constexpr std::uint8_t kMaxRetransmissions = 20;
// Longest store path of the panel store ("DIR/NAME" without the volume prefix).
constexpr std::size_t kMaxNameLen = 63;

// The eight error packets of the CLU (init data at img:0xf63f0).
enum class ErrorPacket : std::uint8_t
{
  InvalidTid,
  IllegalOperation,
  AccessViolation,
  ServerFailure,
  ServerBusy,
  ExcessiveRetransmissions,
  FileNotFound,
  FileAlreadyExists,
};

// TFTP error code of `packet` (codes of "Server Busy" and "Excessive Retransmissions": hypothesis 0, Z-215).
std::uint16_t error_code(ErrorPacket packet);
// Error text of `packet` as the CLU sends it ("Excessive Retransmissions" fills the 25 bytes without a NUL).
const char *error_text(ErrorPacket packet);
// Writes the 29-byte error packet into `out` (at least kErrorPacketSize) and returns its length.
std::size_t build_error(ErrorPacket packet, std::uint8_t *out);
// True when a file of `next` bytes exceeds `max_file`, or with the rest of the store (`store_bytes` minus the
// `existing_bytes` of the file it replaces, 0 when negative) exceeds `max_store`.  Exact limits are allowed.
bool exceeds_store_limits(std::size_t next, std::size_t store_bytes, std::size_t existing_bytes, std::size_t max_file,
                          std::size_t max_store);

// The two volumes of the panel store.
enum class Volume : std::uint8_t
{
  A = 0,
  M = 1,
};

// Result of resolving a request file name.
enum class PathResult : std::uint8_t
{
  Ok,
  // Not a name of the panel store: no "a:\" / "m:\" prefix, no file name, a character the store does not hold, or
  // too long.
  Invalid,
  // The CLU cannot open it: a directory of the path is missing (or a file), ".." at the root, or the file name is "."
  // or "..".
  Missing,
};

class Store;

// Request file name of the store: "a:\NAME" or "m:\NAME" (device letter in any case) with directories separated by
// '\' or '/' (empty names skipped), walked like MFS_Find_directory over the real directories of `store`: at the root
// "." ends the walk (the rest of the directories is ignored) and ".." fails; below it "." stays and ".." goes up; any
// other directory must exist (P-39 decoded, F-105).  `name` gets the store path "DIR/NAME" in upper case (characters
// by the MFS long-name rule, mfs::lfn_char, like the port 24 shell), below `name_cap`.  A name without a separator
// after the device ("a:X", "m:SUB\X") is taken after the MFS current directory of the volume (Store::current_dir;
// _io_fopen picks the device by the prefix and MFS drops it, F-104, P-43 decided 2026-10-17 „jak CLU”).
PathResult resolve_volume_path(const char *filename, const Store &store, Volume *volume, char *name,
                               std::size_t name_cap);

// Address and port of a datagram (any byte order, only compared).
struct Peer
{
  std::uint32_t addr = 0;
  std::uint16_t port = 0;

  bool operator==(const Peer &other) const = default;
};

// Packet to send: `len` bytes of the caller's buffer to `to`; len 0 = nothing.
struct Out
{
  std::size_t len = 0;
  Peer to{};
};

// Reader valid until `close()`; the server calls `close()` exactly once.
class Reader
{
public:
  virtual ~Reader() = default;
  // Size of the file in bytes.
  virtual std::size_t size() const = 0;
  // Copies up to `len` bytes from `offset` into `dst`; returns the count (a short count makes a short last block, as
  // a short `_io_read` does on the CLU).
  virtual std::size_t read(std::size_t offset, std::uint8_t *dst, std::size_t len) = 0;
  // Ends the reading.
  virtual void close() = 0;
};

// Bytes a Reader of `size` bytes copies for read(offset, len) by the contract above: up to `len`, the rest of the
// content from `offset` when that is shorter (the short last piece), 0 at or past the end.  The file store's reader
// takes its count from here, so a caller that asks a whole buffer at every offset also gets the last piece.
std::size_t read_span(std::size_t size, std::size_t offset, std::size_t len);

// After a successful `begin()` the server calls exactly one of `commit()` or `abort()`.  `begin() == false` and a
// failed `commit()` clean up the `.tmp` themselves - the server does not call `abort()` then.
class Writer
{
public:
  virtual ~Writer() = default;
  // Opens the temporary file; false when it cannot be created.
  virtual bool begin() = 0;
  // Appends `len` bytes; false on a write error.
  virtual bool append(const std::uint8_t *data, std::size_t len) = 0;
  // Replaces the target file with the written data; false on failure.
  virtual bool commit() = 0;
  // Drops the written data; the target file stays.
  virtual void abort() = 0;
};

// Names come in upper case without the volume prefix.  `read` returns nullptr when the file does not exist.
// `store_bytes` is the size of the committed
// files (without an open `.tmp`), `stored_file_bytes` the size of an existing file (0 when there is none); on a
// replacement the old size frees its space.
class Store
{
public:
  virtual ~Store() = default;
  // True while TFTP is enabled (after req_start_ftp, until it stops).
  virtual bool active() const = 0;
  // Opens `name` of `volume` for reading; nullptr when missing.
  virtual Reader *read(Volume volume, const char *name) = 0;
  // Writer for `name` of `volume`; nullptr when it cannot be written.
  virtual Writer *write(Volume volume, const char *name) = 0;
  // Bytes of all committed files.
  virtual std::size_t store_bytes() const = 0;
  // Bytes of the committed file `name` (0 when missing).
  virtual std::size_t stored_file_bytes(Volume volume, const char *name) const = 0;
  // True when `dir` ("DIR/SUB", upper case) is a directory of `volume`.
  virtual bool dir_exists(Volume volume, const char *dir) const = 0;
  // MFS current directory of `volume` ("\" or "\NAME\..."), the base of a request name without a separator after
  // the device (`a:X`, _io_fopen + MFS, P-43); the root unless the store keeps one.
  virtual const char *current_dir(Volume volume) const
  {
    (void)volume;
    return "\\";
  }
};

// Allocator of the transaction state (firmware: PSRAM); null members use std::malloc / std::free.
using AllocFn = void *(*)(std::size_t bytes);
using ReleaseFn = void (*)(void *ptr);

struct Config
{
  std::size_t max_file_bytes = 512 * 1024;
  std::size_t max_store_bytes = 2 * 1024 * 1024;
  AllocFn alloc = nullptr;
  ReleaseFn release = nullptr;
};

class Server
{
public:
  // Serves `store` with the limits and the allocator of `config`; no transaction runs.
  Server(Store &store, const Config &config);
  // Ends a running transaction (a write is not committed).
  ~Server();

  Server(const Server &) = delete;
  Server &operator=(const Server &) = delete;

  // Handles one datagram of `in_len` bytes from `from` received at `now_ms` (cut to kReceiveCap); the answer is
  // written into `out` (at least kMaxPacketSize; a smaller buffer: nothing happens) and returned with its target.
  Out on_packet(const std::uint8_t *in, std::size_t in_len, const Peer &from, std::uint32_t now_ms, std::uint8_t *out,
                std::size_t out_cap);

  // Runs the retransmission timer at `now_ms`: a resend of the last packet, "Excessive Retransmissions" to the peer
  // after the 20th resend, or nothing.  `out` as in on_packet().
  Out tick(std::uint32_t now_ms, std::uint8_t *out, std::size_t out_cap);

  // Ends a running transaction without a packet (a write is aborted, its `.tmp` dropped; a read is closed), like
  // TFTPSRV_stop aborting the server task; nothing without one.  Called on every end of the TFTP server (stop
  // request, end of the 120 s window, req_reset), so a transaction left by a silent peer cannot survive into the next
  // start and answer every new peer with "Invalid TID" (Z-583).
  void abort()
  {
    close_transfer();
  }
  // True while a transaction exists (also while a finished write waits for its last timeout).
  bool transfer_open() const
  {
    return transfer_ != nullptr;
  }

  // True when the last on_packet() closed a finished write for a new request of another peer (A-81), so the transaction
  // that ended is not visible through transfer_open(); the caller ends its per-transaction trace on it.
  bool linger_replaced() const
  {
    return linger_replaced_;
  }

  // Milliseconds until the timer of the running transaction runs out; UINT32_MAX without a transaction.
  std::uint32_t timer_left_ms(std::uint32_t now_ms) const;

private:
  struct Transfer;

  bool request_replaces_linger(const std::uint8_t *in, std::size_t len, const Peer &from) const;
  Out on_request(const std::uint8_t *in, std::size_t len, const Peer &from, std::uint32_t now_ms, std::uint8_t *out);
  bool open_transfer(bool writing, const char *filename, const Peer &from, ErrorPacket *error);
  bool open_read(const char *filename, ErrorPacket *error);
  bool open_write(const char *filename, ErrorPacket *error);
  Out on_transfer_packet(const std::uint8_t *in, std::size_t len, const Peer &from, std::uint32_t now_ms,
                         std::uint8_t *out);
  Out on_data(const std::uint8_t *in, std::size_t len, std::uint32_t now_ms, std::uint8_t *out);
  bool store_data(const std::uint8_t *data, std::size_t len);
  Out on_ack(std::uint16_t block, std::uint32_t now_ms, std::uint8_t *out);
  void build_data();
  void build_ack();
  Out send_packet(std::uint8_t *out) const;
  Out fail(ErrorPacket packet, const Peer &to, std::uint8_t *out);
  void close_transfer();
  bool over_limit(std::size_t next) const;

  Store &store_;
  Config config_;
  Transfer *transfer_ = nullptr;
  bool linger_replaced_ = false;
};

} // namespace tftp
