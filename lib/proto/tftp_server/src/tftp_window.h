#pragma once

// How long TFTP stays open after req_start_ftp (pure logic, no clock of its own).  The CLU starts its
// TFTP server on req_start_ftp and its tftpd manager stops it TFTPD_SERVER_TIMEOUT = 120 000 ms later,
// counted from the start, not from the last packet; a second req_start_ftp while the server runs does
// not restart the count (TFTPSRV_init answers "already running" and tftpd_server_is_enable is not
// called).  While a file transfer is open the stop waits (SERVER_CLOSE_TIMEOUT) - F-71.  One task only.

#include <cstdint>

namespace tftp
{

// TFTPD_SERVER_TIMEOUT of the CLU (tftpd_manager_process, literal 0x1d4c0 at 0x91408).
constexpr std::uint32_t kCluOpenWindowMs = 120000;

// True when an open TFTP server (`enabled`, started at `opened_at_ms`) has to stop at `now_ms`: more
// than kCluOpenWindowMs have passed since the start (strictly more, as tickstamp_is_timeout) and no
// transfer is open.  Wraps of the millisecond clock are handled by unsigned difference.
constexpr bool close_due(bool enabled, std::uint32_t opened_at_ms, std::uint32_t now_ms, bool transfer_open)
{
  return enabled && !transfer_open && now_ms - opened_at_ms > kCluOpenWindowMs;
}

} // namespace tftp
