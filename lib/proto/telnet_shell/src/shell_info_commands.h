#pragma once

// Information commands of the port 24 shell with the texts of the CLU 5.13.02 handlers: `ipconfig` (status and the
// subcommands, which change the running interface until a restart, like the CLU), `netstat`, `cls`,
// `version`/`ver`, `mem`, `lsmod`, `getsn` and `diagnostic_pack`.
// Each handler follows the CLU pattern: Shell_check_help_request first, then the short help ("help" listing) or the
// usage (`help <command>`), else the command.  Data comes from Context::data (shell_data.h).  Single-threaded: the
// task that owns the session.  Sources: docs/non-free/clu-firmware/code/topics/telnet-diagnostics-watchdog.c and the
// assembly of the dump at the lines named at each handler.

#include "shell_commands.h"

namespace telnetshell
{

void cmd_ipconfig(Context &ctx, int argc, const char **argv);
void cmd_netstat(Context &ctx, int argc, const char **argv);
void cmd_cls(Context &ctx, int argc, const char **argv);
void cmd_version(Context &ctx, int argc, const char **argv);
void cmd_mem(Context &ctx, int argc, const char **argv);
void cmd_lsmod(Context &ctx, int argc, const char **argv);

// The device of the module copy (snapshot_modules(), `devices` entries) of kind `one_wire` with the smallest owner
// slot above `after`: the next entry of the CLU module pool (TFBus_CreateModule takes the first free slot in the
// creation order of om.lua).  False when none is left.  `lsmod`, `tfbus_ver`, `force_ask` and `reset_tfbus` walk the
// pool with it.
bool next_pool_module(Provider &data, std::uint32_t devices, bool one_wire, std::int32_t after, ModuleInfo &out);
void cmd_getsn(Context &ctx, int argc, const char **argv);
void cmd_diagnostic_pack(Context &ctx, int argc, const char **argv);

// One `lsmod` step: the next device line or the next section header.
void lsmod_step(Context &ctx);

// One step of an `ipconfig staticip`, `dhcp` or `unbind` job: starts a `dhcp` the busy network side refused before
// (ipcfg_bind_dhcp_wait tries again every 200 ms), checks the progress and, when the binding has finished, prints the
// CLU result text (and the usage after an error); the job then ends.
void bind_step(Context &ctx);

} // namespace telnetshell
