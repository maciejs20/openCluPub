#pragma once

// System commands of the port 24 shell with the texts of the CLU 5.13.02 handlers: `sendto` (Shell_sendto
// dump:459717), `tftpd` (Shell_TFTPd dump:266061), `boot` (Shell_boot dump:461017), `reset` (Shell_reset
// dump:460804), `mount` (Shell_mount dump:460714), `testcr` (Shell_crypttest dump:460899), `set_key`
// (Shell_setSecretKey dump:461102), `setsn` (Shell_setSN dump:461236), `test` (Shell_test dump:461456), `gen_cert`
// (Shell_gen_certs dump:461824), `msg_debug` (Shell_msg_debug dump:461522), `stat_debug` (production CLU only,
// operator capture F-100) and `killme` (Shell_killme dump:461741).  What the panel cannot do (bootloader mode, a new
// RAM disk, certificate generation, Z-Wave) answers with the text the CLU prints when that operation fails; `sendto`
// sends its UDP test datagrams, `msg_debug` prints the frames, `mount` finds m: as the
// CLU RAM disk, `tftpd` starts and stops the panel TFTP server, `reset` and `killme` restart the panel, `setsn` and
// `set_key` write the settings of the web page.  Single-threaded: the task that owns the session.

#include "shell_commands.h"

namespace telnetshell
{

// RTCSERR_SERVER_ALREADY_RUNNING (dump 0xbd3a4): TFTPSRV_init of a running server.
constexpr std::uint32_t kTftpAlreadyRunning = 0x1140;
// RTCSERR_SERVER_NOT_RUNNING (TFTPSRV_stop 0x9113e): TFTPSRV_stop without a running server.
constexpr std::uint32_t kTftpNotRunning = 0x1141;
// Shell_setSN: the accepted serial numbers are 220000000 .. 229999999.
constexpr std::uint32_t kSnMin = 220000000u;
constexpr std::uint32_t kSnEnd = 230000000u;
// Length of the key text the settings keep (CLU_Pwd, 8 bytes; settings grenton_pass).
constexpr std::size_t kKeyLen = 8;

void cmd_sendto(Context &ctx, int argc, const char **argv);
void cmd_tftpd(Context &ctx, int argc, const char **argv);
void cmd_boot(Context &ctx, int argc, const char **argv);
void cmd_reset(Context &ctx, int argc, const char **argv);
void cmd_mount(Context &ctx, int argc, const char **argv);
void cmd_testcr(Context &ctx, int argc, const char **argv);
void cmd_set_key(Context &ctx, int argc, const char **argv);
void cmd_setsn(Context &ctx, int argc, const char **argv);
void cmd_test(Context &ctx, int argc, const char **argv);
void cmd_gen_cert(Context &ctx, int argc, const char **argv);
void cmd_msg_debug(Context &ctx, int argc, const char **argv);
void cmd_stat_debug(Context &ctx, int argc, const char **argv);
void cmd_killme(Context &ctx, int argc, const char **argv);

} // namespace telnetshell
