// TF-Bus and Z-Wave commands of the port 24 shell (see shell_bus_commands.h) with the texts of the CLU 5.13.02
// handlers; the TF-Bus commands act on the emulated modules (operator 2026-10-16).  Pure logic, tested natively
// (test_telnet_shell_cmds).  Diacritics: CP1250 bytes (hypothesis Z-186, see shell_system_commands.cpp).

#include "shell_bus_commands.h"

#include "shell_info_commands.h"
#include "shell_update.h"

#include <cstring>

namespace telnetshell
{
namespace
{

// Number of argv words of `zw_route` (Shell_zwave_set_route: argc != 7 prints the help).
constexpr int kRouteArgs = 7;
// Longest hex data of `zws` in bytes (a command line holds 79 characters).
constexpr std::size_t kZwsDataMax = 40;

// The two-part help of the Z-Wave handlers (zwave_*_help): `short_text` for the list, else "Usage:\n" and `full`.
void zw_help(const Output &out, bool short_help, const char *short_text, const char *full)
{
  if (short_help)
  {
    out.put(short_text);
    return;
  }
  out.put("Usage:\n");
  out.put(full);
}

// Value of one hex digit (convert_hex_char dump:462805); false for any other character.
bool hex_digit(char c, std::uint8_t &v)
{
  if (c >= '0' && c <= '9')
  {
    v = static_cast<std::uint8_t>(c - '0');
  }
  else if (c >= 'a' && c <= 'f')
  {
    v = static_cast<std::uint8_t>(c - 'a' + 10);
  }
  else if (c >= 'A' && c <= 'F')
  {
    v = static_cast<std::uint8_t>(c - 'A' + 10);
  }
  else
  {
    return false;
  }
  return true;
}

// convert_data_str (dump:462852): `len` bytes from 2 * len hex digits; false at the first other character.
bool hex_bytes(const char *str, std::uint8_t *data, std::size_t len)
{
  for (std::size_t i = 0; i < len; ++i)
  {
    std::uint8_t hi = 0;
    std::uint8_t lo = 0;
    if (!hex_digit(str[2 * i], hi) || !hex_digit(str[2 * i + 1], lo))
    {
      return false;
    }
    data[i] = static_cast<std::uint8_t>((hi << 4) | lo);
  }
  return true;
}

// The help of `force_ask` and `reset_tfbus` ("%s [LN modulu]\n" short, `full` in the usage).
void ln_help(const Output &out, bool short_help, const char *name, const char *full)
{
  if (short_help)
  {
    print(out, "%s [LN modulu]\n", name);
    return;
  }
  out.put(full);
}

} // namespace

// Shell_update: tfbus_update_request (dump:380026) opens a:\TFBUS_UPDATE.FW and checks it (tfbus_check_file: the
// 46-byte header, then the MD5 of the rest); without the file or with a wrong hash nothing happens and nothing is
// printed.  A valid file starts the TF-Bus update (TFBus_DoTaskSendStage 0xba72e: boot set and start of the modules
// of the header's class, type and hardware, erase, one line "%x - %x - %x - %x\n" per 16-byte write, two jumps to the
// application, then update_manager_reboot_system).  The argument is never read.  The panel plays this dialogue
// (operator 2026-10-16): the check and the lines from the file in job steps, no module is changed, then the restart;
// the CLU waits 1 s, 1 s and 2 s between the stages and 5 ms per write (timing not reproduced).
void cmd_update(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    if (short_help)
    {
      print(ctx.out, "%s [Typ modulu]\n", argv[0]);
      return;
    }
    ctx.out.put("Usage: Funkcja update urz\xb9" "dzenia \n");
    return;
  }
  if (ctx.data == nullptr)
  {
    return;
  }
  std::uint32_t size = 0;
  if (!ctx.data->open_file(Volume::A, kUpdateFileName, size))
  {
    return;
  }
  std::uint8_t raw[kUpdateHeaderLen];
  if (size < kUpdateHeaderLen || ctx.data->read_file(0, raw, sizeof raw) != sizeof raw)
  {
    ctx.data->close_file();
    return;
  }
  ctx.job = Job{};
  ctx.job.kind = JobKind::Update;
  ctx.job.volume = Volume::A;
  ctx.job.update = parse_update_header(raw);
  ctx.job.pos = kUpdateHeaderLen;
  ctx.job.end = size;
}

namespace
{

// Stage 0 of `update`: hashes the next chunk of the payload; at the end compares with the header (a mismatch ends
// the job silently, TFBUS_UPD_ERROR) and moves to the writes.
void update_check_step(Context &ctx)
{
  Job &job = ctx.job;
  std::uint8_t buf[kReadChunk];
  const std::uint32_t left = job.end - job.pos;
  const std::size_t want = left < sizeof buf ? left : sizeof buf;
  const std::size_t got = want > 0 ? ctx.data->read_file(job.pos, buf, want) : 0;
  job.md5.update(buf, got);
  job.pos += static_cast<std::uint32_t>(got);
  if (got == want && job.pos < job.end)
  {
    return;
  }
  std::uint8_t hash[16];
  job.md5.finish(hash);
  if (std::memcmp(hash, job.update.hash, sizeof hash) != 0)
  {
    job_abort(ctx);
    return;
  }
  job.stage = 1;
  job.pos = kUpdateHeaderLen;
}

// Stage 1 of `update`: tfbus_update_process for up to 8 chunks (one line each, kStepOutputMax): a read of 0 bytes
// ends the writes, a short read prints its line and ends them; then the file closes and the panel restarts like
// update_manager_reboot_system.
void update_write_step(Context &ctx)
{
  Job &job = ctx.job;
  for (int i = 0; i < 8; ++i)
  {
    std::uint8_t chunk[kUpdateChunk] = {};
    const std::uint32_t left = job.end > job.pos ? job.end - job.pos : 0;
    const std::size_t got = left > 0 ? ctx.data->read_file(job.pos, chunk, left < kUpdateChunk ? left : kUpdateChunk)
                                     : 0;
    if (got > 0)
    {
      char line[24];
      update_chunk_line(chunk, got, line, sizeof line);
      ctx.out.put(line);
      job.pos += static_cast<std::uint32_t>(got);
    }
    if (got != kUpdateChunk)
    {
      job_abort(ctx);
      ctx.data->restart_after_output();
      return;
    }
  }
}

} // namespace

// One step of `update`.
void update_step(Context &ctx)
{
  if (ctx.job.stage == 0)
  {
    update_check_step(ctx);
    return;
  }
  update_write_step(ctx);
}

// "x.y.z" of decimal numbers 0..255 (the catalogue text of a module type, its GET_VER bytes).
bool parse_fw_version(const char *text, std::uint8_t &major, std::uint8_t &minor, std::uint8_t &fix)
{
  std::uint8_t *parts[3] = {&major, &minor, &fix};
  const char *p = text;
  for (int i = 0; i < 3; ++i)
  {
    unsigned value = 0;
    const char *start = p;
    while (p != nullptr && *p >= '0' && *p <= '9' && value <= 255u)
    {
      value = value * 10u + static_cast<unsigned>(*p - '0');
      ++p;
    }
    const char end = i < 2 ? '.' : '\0';
    if (p == nullptr || p == start || value > 255u || *p != end)
    {
      return false;
    }
    *parts[i] = static_cast<std::uint8_t>(value);
    p += i < 2 ? 1 : 0;
  }
  return true;
}

// TFBus_ver_request (dump:353360): who gets TFB_REQ_GET_VER.  A module that is not TF-Bus 2.0 (check_tfbus_version
// 0xb7bae: mclass 9, or mtype 2 with mclass >= 10) gets it only as a SmartPanel (mclass 3) with firmware 5..8
// (check_if_get_version_is_supported_by_SP 0xba4c6); then check_if_get_version_is_supported (0xba4a4) refuses mclass 9
// and a SmartPanel below firmware 5.
bool get_ver_sent(const ModuleInfo &m)
{
  const bool tfbus2 = m.mclass == 9 || (m.mtype == 2 && m.mclass >= 10);
  const bool sp_pages = m.mclass == 3 && m.firmware >= 5 && m.firmware < 9;
  if (!tfbus2 && !sp_pages)
  {
    return false;
  }
  if (m.mclass == 9)
  {
    return false;
  }
  return m.mclass != 3 || m.firmware >= 5;
}

// The TF-Bus module with local address `laddr`: create_master_set_local_addr gives moduleIndex + 1 (dump:352706),
// the index of the module in the pool (TFBus_CreateModule, the creation order of om.lua).  False without one.
bool module_at_laddr(Provider &data, std::uint8_t laddr, ModuleInfo &out)
{
  const auto devices = static_cast<std::uint32_t>(data.snapshot_modules());
  std::int32_t after = -1;
  for (std::uint32_t index = 1; next_pool_module(data, devices, false, after, out); ++index)
  {
    if (index == laddr)
    {
      return true;
    }
    after = out.owner_slot;
  }
  return false;
}

namespace
{

// Runs `fn` on the TF-Bus module of local address `laddr`, or on every module for the broadcast address 0xFF (the
// handlers pass (uint8)addr, so 255 is the broadcast too).
void for_laddr(Provider &data, std::uint8_t laddr, void (Provider::*fn)(std::uint32_t))
{
  ModuleInfo m;
  if (laddr != kTfbBroadcast)
  {
    if (module_at_laddr(data, laddr, m))
    {
      (data.*fn)(m.uaddr);
    }
    return;
  }
  const auto devices = static_cast<std::uint32_t>(data.snapshot_modules());
  for (std::int32_t after = -1; next_pool_module(data, devices, false, after, m); after = m.owner_slot)
  {
    (data.*fn)(m.uaddr);
  }
}

} // namespace

// Shell_tfbus_ver: TFBus_ver_request sends GET_VER to the modules of the pool that support it; each answer prints
// "Module: %d, Version v%d.%d.%d\n" (the response handler at dump:352516, uaddr and the three version bytes).  The CLU
// prints the answers from its TF-Bus task after the prompt; the panel prints the emulated answers (the version of
// each module's catalogue type) one per job step before it (operator 2026-10-16).  No emulated module is in the
// bootloader, so the "Module: %d, in Bootloader" loop prints nothing.
void cmd_tfbus_ver(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    if (short_help)
    {
      print(ctx.out, "%s\n", argv[0]);
      return;
    }
    ctx.out.put("Usage: Funkcja pobrania wersji urz\xb9" "dze\xf1 \n");
    return;
  }
  if (ctx.data == nullptr)
  {
    return;
  }
  ctx.job = Job{};
  ctx.job.kind = JobKind::TfbusVer;
  ctx.job.end = static_cast<std::uint32_t>(ctx.data->snapshot_modules());
}

// One `tfbus_ver` step: the next module of the pool, its line when GET_VER reaches it; the end after the last one.
void tfbus_ver_step(Context &ctx)
{
  Job &job = ctx.job;
  ModuleInfo m;
  if (!next_pool_module(*ctx.data, job.end, false, job.after, m))
  {
    job.kind = JobKind::None;
    return;
  }
  job.after = m.owner_slot;
  if (get_ver_sent(m))
  {
    print(ctx.out, "Module: %d, Version v%d.%d.%d\n", static_cast<int>(m.uaddr), m.fw_major, m.fw_minor, m.fw_fix);
  }
}

// Shell_forceAsk: TFBus_ForceGetStusReq with the broadcast address without an argument, else (uint8) of the number;
// a number that does not parse prints "Cannot parse string as number".  The emulated module(s) answer like their
// firmware (Provider::force_status, operator 2026-10-16).
void cmd_force_ask(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    ln_help(ctx.out, short_help, argv[0],
            "Usage: Funkcja pytajaca o stan modulow wejsciowych. Po jej otrzymaniu moduly wysylaja swoj stan nawet "
            "jezeli nie zaszla jego zmiana. Mozliwe jest zapytanie bez parametru (broadcast) lub z adresem lokalnym "
            "urzadzenia docelowego. \n");
    return;
  }
  if (argc < 2)
  {
    if (ctx.data != nullptr)
    {
      for_laddr(*ctx.data, kTfbBroadcast, &Provider::force_status);
    }
    ctx.out.put("Sending request: TFB_REQ_FORCE_GET_STATUS to all devices\n");
    return;
  }
  std::uint32_t addr = 0;
  if (parse_uint32(argv[1], addr))
  {
    if (ctx.data != nullptr)
    {
      for_laddr(*ctx.data, static_cast<std::uint8_t>(addr), &Provider::force_status);
    }
    print(ctx.out, "Sending request: TFB_REQ_FORCE_GET_STATUS do device %d\n", static_cast<int>(addr));
    return;
  }
  print(ctx.out, "Cannot parse string as number %s\n", argv[1]);
}

// Shell_forceReset: TFBus_ResetReq like force_ask; the one-module text prints argc instead of the address (CLU quirk)
// and the full usage has no line end.  The emulated module(s) take the reset (Provider::reset_module, operator
// 2026-10-16).
void cmd_reset_tfbus(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    ln_help(ctx.out, short_help, argv[0],
            "Usage: Perform reset on TFBUS module. Two opitions are available"
            "\nNo parameter: sending reset to all TFBUS devices"
            "\nOne parameter: sending reset to particular TFBUS device (number from 0-255)");
    return;
  }
  if (argc < 2)
  {
    if (ctx.data != nullptr)
    {
      for_laddr(*ctx.data, kTfbBroadcast, &Provider::reset_module);
    }
    ctx.out.put("Reset reqest to all devices on tfbus\n");
    return;
  }
  std::uint32_t addr = 0;
  if (parse_uint32(argv[1], addr))
  {
    if (ctx.data != nullptr)
    {
      for_laddr(*ctx.data, static_cast<std::uint8_t>(addr), &Provider::reset_module);
    }
    print(ctx.out, "Reset to TFBUS local address %d \n", argc);
    return;
  }
  print(ctx.out, "Cannot parse string as number %s\n", argv[1]);
}

// Shell_zwave_list: the table header; the panel has no Z-Wave nodes, so no rows follow.
void cmd_zwls(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    zw_help(ctx.out, short_help, "zwls\n", "\tzwls - lists all known Z-Wave nodes\n");
    return;
  }
  ctx.out.put("  ID |    S/N     |    OM type   | Manuf. ID | Type. ID | Prod. ID | Driver type\n");
  ctx.out.put("-----+------------+--------------+-----------+----------+----------+"
              "--------------------------------------\n");
}

// Shell_zwave_set_SUC: the text, then the request (no failure text).
void cmd_zw_suc(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    zw_help(ctx.out, short_help, "zw_suc\n", "\tzw_SUC - sets Z_wave controller into SUC mode\n");
    return;
  }
  ctx.out.put(" Set Z-wave SUC\n");
}

// Shell_zwave_set_controller_change: the text, then the request.
void cmd_zw_replicate(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    zw_help(ctx.out, short_help, "zw_replicate\n", "\tzw_replicate - sets Z_wave controller into replicate mode\n");
    return;
  }
  ctx.out.put(" Set Z-wave replicate\n");
}

// Shell_zwave_stop_controller_change: the text, then the request.
void cmd_zw_replicate_stop(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    zw_help(ctx.out, short_help, "zw_replicate_stop\n",
            "\tzw_replicate_stop - stops Z_wave controller into replicate mode\n");
    return;
  }
  ctx.out.put(" Stop Z-wave replicate\n");
}

// Shell_zwave_remove: a node number (atoi to uint8); without nodes the removal fails.
void cmd_zwrm(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help) || argc < 2)
  {
    zw_help(ctx.out, short_help, "zwrm NODE_ID\n", "\tzwrm NODE_ID - forces a Z-Wave module node removal\n");
    return;
  }
  const auto node = static_cast<std::uint8_t>(atoi32(argv[1]));
  print(ctx.out, "Failed to remove node %d\n", static_cast<int>(node));
}

// Shell_zwave_set_route: exactly six arguments; without nodes the route cannot be set.
void cmd_zw_route(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help) || argc != kRouteArgs)
  {
    zw_help(ctx.out, short_help, "zw_route NODE_ID REPETER0 REPETER1 REPETER2 REPETER3 SPEED \n",
            "\tzw_route NODE_ID REPETER0 REPETER1 REPETER2 REPETER3 SPEED - sets route to node\n");
    return;
  }
  const auto node = static_cast<std::uint8_t>(atoi32(argv[1]));
  print(ctx.out, "Failed to set route for node %d\n", static_cast<int>(node));
}

// Shell_zwave_send: node, hex data and an optional endpoint (the TIMEOUT of the help is never read); the data
// checks, the "Sending ..." line with the bytes, then the enqueue, which fails without nodes.
void cmd_zws(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help) || argc < 3)
  {
    zw_help(ctx.out, short_help, "zws NODE_ID TIMEOUT DATA\n",
            "\tzws NODE_ID TIMEOUT DATA - sends and receives data from a Z-Wave node\n");
    return;
  }
  const auto node = static_cast<std::uint8_t>(atoi32(argv[1]));
  const char *data_str = argv[2];
  const std::size_t chars = std::strlen(data_str);
  if (chars % 2 != 0)
  {
    ctx.out.put("Data string length must be a multiple of 2\n");
    return;
  }
  std::uint8_t data[kZwsDataMax];
  const std::size_t len = chars / 2;
  if (len > kZwsDataMax || !hex_bytes(data_str, data, len))
  {
    ctx.out.put("Data string must be a hex string (e.g. 010203DEADBEEF)\n");
    return;
  }
  if (argc >= 4)
  {
    const auto endpoint = static_cast<std::uint8_t>(atoi32(argv[3]));
    print(ctx.out, "Sending %d bytes to node %d endpoint %d:\n  ", static_cast<int>(len), static_cast<int>(node),
          static_cast<int>(endpoint));
  }
  else
  {
    print(ctx.out, "Sending %d bytes to node %d:\n  ", static_cast<int>(len), static_cast<int>(node));
  }
  for (std::size_t i = 0; i < len; ++i)
  {
    print(ctx.out, "%02X ", static_cast<unsigned>(data[i]));
  }
  ctx.out.put("\n");
  ctx.out.put("Failed to enqueue data\n");
}

// Shell_restore_nvm: no help check and no text in any case (the CLU starts the TF-Bus boot even for "help"); out of
// scope (Z-Wave NVM restore, operator 2026-10-16): nothing happens.
void cmd_restore_nvm(Context &, int, const char **)
{
}

} // namespace telnetshell
