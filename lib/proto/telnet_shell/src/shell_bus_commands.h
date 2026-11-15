#pragma once

// TF-Bus and Z-Wave commands of the port 24 shell with the texts of the CLU 5.13.02 handlers: `update`
// (Shell_update dump:461882), `tfbus_ver` (Shell_tfbus_ver dump:461925), `force_ask` (Shell_forceAsk dump:461975),
// `reset_tfbus` (Shell_forceReset dump:462066), `zwls` (Shell_zwave_list dump:462351), `zw_suc`, `zw_replicate`,
// `zw_replicate_stop` (dump:462399..462514), `zwrm` (Shell_zwave_remove dump:462696), `zw_route`
// (Shell_zwave_set_route dump:462562), `zws` (Shell_zwave_send dump:462940) and `restore_nvm` (Shell_restore_nvm
// dump:463279).  The panel has no TF-Bus line and no Z-Wave controller: the TF-Bus commands print the CLU texts and
// act on the emulated modules (operator 2026-10-16: `tfbus_ver` prints their versions, `force_ask` and `reset_tfbus`
// reach them by the CLU local address, `update` plays the update dialogue of a:\TFBUS_UPDATE.FW); the Z-Wave
// commands answer like a controller without nodes (out of scope, D-22).  Single-threaded: the task that owns the
// session.

#include "shell_commands.h"

namespace telnetshell
{

// Broadcast local address of TF-Bus requests (TFB_ADDRESS_BROADCAST).
constexpr std::uint8_t kTfbBroadcast = 0xFF;

// The three numbers of a firmware version text "x.y.z" (each 0..255); false for any other text.
bool parse_fw_version(const char *text, std::uint8_t &major, std::uint8_t &minor, std::uint8_t &fix);

// True when TFBus_ver_request sends GET_VER to the module (its mclass, mtype and firmware byte).
bool get_ver_sent(const ModuleInfo &m);

// The TF-Bus module of local address `laddr` (pool index + 1); false without one.
bool module_at_laddr(Provider &data, std::uint8_t laddr, ModuleInfo &out);

// One step of a `tfbus_ver` job: the next module line; one step of an `update` job: the hash check or the writes.
void tfbus_ver_step(Context &ctx);
void update_step(Context &ctx);

void cmd_update(Context &ctx, int argc, const char **argv);
void cmd_tfbus_ver(Context &ctx, int argc, const char **argv);
void cmd_force_ask(Context &ctx, int argc, const char **argv);
void cmd_reset_tfbus(Context &ctx, int argc, const char **argv);
void cmd_zwls(Context &ctx, int argc, const char **argv);
void cmd_zw_suc(Context &ctx, int argc, const char **argv);
void cmd_zw_replicate(Context &ctx, int argc, const char **argv);
void cmd_zw_replicate_stop(Context &ctx, int argc, const char **argv);
void cmd_zwrm(Context &ctx, int argc, const char **argv);
void cmd_zw_route(Context &ctx, int argc, const char **argv);
void cmd_zws(Context &ctx, int argc, const char **argv);
void cmd_restore_nvm(Context &ctx, int argc, const char **argv);

} // namespace telnetshell
