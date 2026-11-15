// System commands of the port 24 shell (see shell_system_commands.h) with the texts of the CLU 5.13.02 handlers.
// Pure logic, tested natively with a fake data source (test_telnet_shell_cmds).
//
// Polish texts with diacritics: the dump keeps them as U+FFFD (the original single byte is lost); the panel sends
// the CP1250 byte of the letter (hypothesis Z-186: the CLU sources were written in CP1250).

#include "shell_system_commands.h"

#include "shell_net.h"

#include <cstdio>
#include <cstring>

namespace telnetshell
{
namespace
{

constexpr const char *kInvalidParams = "Error, invalid number of parameters\n";
// Shell_setSecretKey and Shell_setSN without an argument (byte 0xb3 is the CP1250 letter l with stroke).
constexpr const char *kNoKeyText = "Brak podanego has\xb3" "a do generacji klucza!\n";
constexpr const char *kKeyError = "Blad generacji klucza\n";
constexpr const char *kBar1 = "\n ============================== \n";
constexpr const char *kBar2 = " ============================== \n";
// Block size of the CLU cipher the `testcr` length is aligned to.
constexpr int kCipherBlock = 16;

// The "%s \n" short help and the fixed full usage text shared by several handlers.
void usage_simple(const Output &out, bool short_help, const char *name, const char *full)
{
  if (short_help)
  {
    print(out, "%s \n", name);
    return;
  }
  out.put(full);
}

// The success lines of a new key (Shell_setSecretKey and Shell_setSN): first the two lines Crypt_genSecretKey writes
// to the shell output (0x8d842, 0x8d89c; its Crypt_DBG_PrintKey is empty, 0x8cc68), then the frame of the handler.
void key_updated(const Output &out)
{
  out.put("  stary klucz: \n");
  out.put("  NOWY klucz: \n");
  out.put(kBar1);
  out.put("Klucz szyfrujacy zaktualizowany.\n");
  out.put(kBar2);
}

// Usage of `sendto`.
void sendto_usage(const Output &out, bool short_help, const char *name)
{
  if (short_help)
  {
    print(out, "%s <host> <port> [<length>] [<count>]\n", name);
    return;
  }
  print(out, "Usage: %s <host> <port> [<length>] [<count>]\n", name);
  out.put("   <host>   = destination host\n");
  out.put("   <port>   = destination port\n");
  out.put("   <length> = number of bytes\n");
  out.put("   <count>  = number of messages\n");
}

// The numbers of Shell_sendto: length 64 and count 1 by default.
struct SendtoArgs
{
  std::uint32_t length = 64;
  std::uint32_t count = 1;
  std::uint32_t port = 0;
};

// The number checks of Shell_sendto in its order (count, length, port); each failed one prints its error.  True
// when all passed.
bool sendto_numbers(const Output &out, int argc, const char **argv, SendtoArgs &args)
{
  bool ok = true;
  if (argc > 4 && !parse_uint32(argv[4], args.count))
  {
    out.put("Error, invalid count\n");
    ok = false;
  }
  if (argc > 3 && !parse_uint32(argv[3], args.length))
  {
    out.put("Error, invalid length\n");
    ok = false;
  }
  if (!parse_uint32(argv[2], args.port))
  {
    out.put("Error, invalid port\n");
    ok = false;
  }
  return ok;
}

// Usage of `tftpd`.
void tftpd_usage(const Output &out, bool short_help, const char *name)
{
  print(out, short_help ? "%s [start|stop]\n" : "Usage: %s [start|stop]\n", name);
}

// The help of `killme` (killme_help dump:461659).
void killme_help(const Output &out, bool short_help)
{
  if (short_help)
  {
    out.put("killme <command>\n");
    return;
  }
  out.put("Usage:\n");
  out.put("\tkillme soft - creates and freezes a test task\n");
  out.put("\tkillme hard - freezes the entire CPU\n");
}

} // namespace

// buffer[i] = (uchar)(i & 0xff).
void sendto_payload(std::uint8_t *buf, std::size_t len)
{
  for (std::size_t i = 0; i < len; ++i)
  {
    buf[i] = static_cast<std::uint8_t>(i & 0xffu);
  }
}

// Shell_sendto (dump:459717): 2 to 4 arguments, the number checks, RTCS_resolve_ip_address ("Unable to resolve host"
// without an address), "Sending to %s [%ld.%ld.%ld.%ld]:\n", the buffer and a UDP socket bound to port 0 ("Error,
// unable to allocate resources for this command" / "Error, unable to bind socket"), "\n", then for each datagram
// "Sending  packet # %d\r" and sendto() to the (uint16) port, and "\n" at the end; the socket is closed after.
// Operator 2026-10-16: the panel really sends, length and count within its limits (Provider::udp_open, the count bound
// keeps the lines within kSyncOutputMax), one UDP socket at a time, opened and closed in this call.  The panel resolves
// dotted IPv4 addresses only and prints the text as the host name (P-42).
void cmd_sendto(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    sendto_usage(ctx.out, short_help, argv[0]);
    return;
  }
  if (argc < 3 || argc > 5)
  {
    ctx.out.put(kInvalidParams);
    sendto_usage(ctx.out, false, argv[0]);
    return;
  }
  SendtoArgs args;
  if (!sendto_numbers(ctx.out, argc, argv, args))
  {
    return;
  }
  std::uint32_t ip = 0;
  if (!parse_ipv4(argv[1], ip) || ip == 0)
  {
    ctx.out.put("Unable to resolve host\n");
    return;
  }
  print(ctx.out, "Sending to %s [%lu.%lu.%lu.%lu]:\n", argv[1], static_cast<unsigned long>(ip >> 24),
        static_cast<unsigned long>((ip >> 16) & 0xffu), static_cast<unsigned long>((ip >> 8) & 0xffu),
        static_cast<unsigned long>(ip & 0xffu));
  if (ctx.data == nullptr)
  {
    return;
  }
  // Above the panel count bound the command is refused like a failed allocation (the output stays bounded).
  const SendtoOpen opened =
      args.count > kSendtoCountMax ? SendtoOpen::NoResources : ctx.data->udp_open(args.length, args.count);
  if (opened != SendtoOpen::Ok)
  {
    ctx.out.put(opened == SendtoOpen::BindFailed ? "Error, unable to bind socket\n"
                                                 : "Error, unable to allocate resources for this command\n");
    ctx.data->udp_close();
    return;
  }
  ctx.out.put("\n");
  for (std::uint32_t i = 0; i < args.count; ++i)
  {
    print(ctx.out, "Sending  packet # %d\r", static_cast<int>(i + 1));
    ctx.data->udp_send(ip, static_cast<std::uint16_t>(args.port));
  }
  ctx.out.put("\n");
  ctx.data->udp_close();
}

// Shell_TFTPd: exactly "start" or "stop".  "start" runs TFTPSRV_init: the panel opens its TFTP server like
// req_start_ftp (closed again by the 120 s window, F-71), or fails with RTCSERR_SERVER_ALREADY_RUNNING.  "stop" runs
// TFTPSRV_stop, which prints "\nTFTP stop!" (no line end, 0x91144) before the handler's text, or fails with
// RTCSERR_SERVER_NOT_RUNNING (F-102).
void cmd_tftpd(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    tftpd_usage(ctx.out, short_help, argv[0]);
    return;
  }
  if (argc != 2)
  {
    print(ctx.out, "Error, %s invoked with incorrect number of arguments\n", argv[0]);
    tftpd_usage(ctx.out, false, argv[0]);
    return;
  }
  const bool start = std::strcmp(argv[1], "start") == 0;
  if (!start && std::strcmp(argv[1], "stop") != 0)
  {
    print(ctx.out, "Error, %s invoked with incorrect option\n", argv[0]);
    tftpd_usage(ctx.out, false, argv[0]);
    return;
  }
  if (ctx.data == nullptr)
  {
    return;
  }
  const std::uint32_t result = start ? ctx.data->tftp_start() : ctx.data->tftp_stop();
  if (result != 0)
  {
    print(ctx.out, "Unable to %s TFTP Server, error = 0x%x\n", start ? "start" : "stop", static_cast<unsigned>(result));
    return;
  }
  ctx.out.put(start ? "TFTP Server Started.\n" : "\nTFTP stop!TFTP Server Stopped.\n");
}

// Shell_boot: the panel has no bootloader parameters to write, so IParams_Write fails: "Error!".
void cmd_boot(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    usage_simple(ctx.out, short_help, argv[0], "Usage: goes to bootloader after reset\n");
    return;
  }
  ctx.out.put("Error!\n");
}

// Shell_reset: sys_cpu_reset at once, without a text; the panel restarts.
void cmd_reset(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    usage_simple(ctx.out, short_help, argv[0], "Usage: resets CPU\n");
    return;
  }
  if (ctx.data != nullptr)
  {
    ctx.data->restart_now();
  }
}

// Shell_mount: ramdisk_create of the RAM disk "mfs_ram:" with partition "m:" (or the names given), 6 MB.  The CLU
// answers "created" when a disc whose names start with the given ones exists (find_disc_with_part_name, strncmp over
// the length of the given names, dump:254001): the panel volume m: is that disc (D-05).  Other names would make a new
// RAM disk, which the panel cannot: "not created" (I-30).
void cmd_mount(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    if (short_help)
    {
      print(ctx.out, "%s \n", argv[0]);
      return;
    }
    ctx.out.put("Usage:\n");
    ctx.out.put("\tmount - zamontuj dysk m:\\\n");
    return;
  }
  const char *disc = argc >= 2 ? argv[1] : "mfs_ram:";
  const char *part = argc >= 3 ? argv[2] : "m:";
  const bool exists = std::strncmp(disc, "mfs_ram:", std::strlen(disc)) == 0 &&
                      std::strncmp(part, "m:", std::strlen(part)) == 0;
  print(ctx.out, "Disc %s and part %s %s\n", disc, part, exists ? "created" : "not created");
}

// Shell_crypttest: the length with the NUL, the length aligned to the next full block ((n / 16 + 1) * 16, dump
// 0xea744), then the texts.  This build never encrypts: the "decrypted" buffer is fresh _mem_alloc memory that
// nothing writes (dump 0xea75a..0xea788, no cipher call), so the CLU prints whatever the heap held there; the panel
// prints it as empty (length 1), docs/odstepstwa.md I-entry of 0.3.32.
void cmd_testcr(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    usage_simple(ctx.out, short_help, argv[0], "Usage: \n");
    return;
  }
  if (argc < 2)
  {
    ctx.out.put("Brak tekstu do szyfrowania!\n");
    return;
  }
  const int n = static_cast<int>(std::strlen(argv[1])) + 1;
  print(ctx.out, "\n :: Dlugosc ciagu znakow (razem z null): %d\n", n);
  print(ctx.out, " :: Dlugosc po wyrownaniu: %d\n", (n / kCipherBlock + 1) * kCipherBlock);
  ctx.out.put(" :: Zaszyfrowano wiadomosc.\n");
  print(ctx.out, " :: Deszyfrowanie zakonczone. Dlugosc odtworzonej wiadomosci: %d", 1);
  print(ctx.out, " :: Tresc:\n\"%s\"\n", "");
}

// Shell_setSecretKey: Crypt_genSecretKey accepts only a text of exactly 8 characters (strlen != 8 fails, 0x8d834,
// F-102); the text becomes the key of the settings (the web page field).  A refusal of the settings prints the same
// failure text.
void cmd_set_key(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    usage_simple(ctx.out, short_help, argv[0], "Usage: \n");
    return;
  }
  if (argc < 2)
  {
    ctx.out.put(kNoKeyText);
    return;
  }
  if (std::strlen(argv[1]) != kKeyLen || ctx.data == nullptr || !ctx.data->set_key(argv[1]))
  {
    ctx.out.put(kKeyError);
    return;
  }
  key_updated(ctx.out);
}

// Shell_setSN: atoi of the argument in 220000000 .. 229999999, then the new key from "%08x" of the number; the
// panel stores both in the settings of the web page.  The CLU then copies CLU_Pwd from the address equal to the
// second hex character of the text (LDRB [SP,#9] used as the memcpy source, dump 0xeaa68), 8 bytes of its vector
// table; the panel stores the key text instead (A-13).
void cmd_setsn(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    usage_simple(ctx.out, short_help, argv[0], "Usage: \n");
    return;
  }
  if (argc < 2)
  {
    ctx.out.put(kNoKeyText);
    return;
  }
  const auto sn = static_cast<std::uint32_t>(atoi32(argv[1]));
  if (sn < kSnMin || sn >= kSnEnd)
  {
    ctx.out.put("Niepoprawny nr SN\n");
    return;
  }
  ctx.out.put(kBar1);
  ctx.out.put("SN zmieniony\n");
  ctx.out.put(kBar2);
  char key[kKeyLen + 1];
  std::snprintf(key, sizeof key, "%08x", static_cast<unsigned>(sn));
  if (ctx.data == nullptr || !ctx.data->set_serial(sn, key))
  {
    ctx.out.put(kKeyError);
    return;
  }
  key_updated(ctx.out);
}

// Shell_test: the panel has no Z-Wave controller, so the home id is 0: "Z-Wave Fail".
void cmd_test(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    usage_simple(ctx.out, short_help, argv[0], "Usage: Do testowania CLU\n");
    return;
  }
  ctx.out.put("Z-Wave Fail\n");
}

// Shell_gen_certs: the short help is printf("%s\n") without an argument (an empty line on the production CLU,
// F-100); the panel does not regenerate certificates, so regenerate_certificates fails.
void cmd_gen_cert(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    ctx.out.put(short_help ? "\n" : "Usage: Funkcja generuj\xb9" "ca nowe certyfikaty \n");
    return;
  }
  ctx.out.put("Generate new certs\n");
  ctx.out.put("Fault during generation\n");
}

// Shell_msg_debug: "on" and "off" switch UDPs_debug and mqtt_use_debug and print nothing; from then on every frame
// the panel receives and sends is printed to the session (Provider::set_msg_debug, operator 2026-10-16); any other
// word prints "ERROR" without a line end.  Without a word strcmp reads argv[1] == NULL (the vector table of the
// CLU), which is neither, so "ERROR" too (hypothesis Z-186).
void cmd_msg_debug(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    if (short_help)
    {
      print(ctx.out, "%s [on/off]\n", argv[0]);
      return;
    }
    ctx.out.put("Usage: msg_debug [on/off]\n");
    return;
  }
  const bool on = argc >= 2 && std::strcmp(argv[1], "on") == 0;
  const bool off = argc >= 2 && std::strcmp(argv[1], "off") == 0;
  if (!on && !off)
  {
    ctx.out.put("ERROR");
    return;
  }
  if (ctx.data != nullptr)
  {
    ctx.data->set_msg_debug(on);
  }
}

// `stat_debug` exists only on the production CLU (F-100; no handler in the 5.13.02 dump).  The operator's capture
// (2026-10-13): the usage "Usage: stat_debug [on/off]", "on" and "off" print nothing, another word prints "ERROR"
// without a line end; the short help is "%s [on/off]" of the `help` list.  Without a word the panel prints "ERROR" as
// for another word (hypothesis Z-186, like msg_debug).  The panel has no statistics debug output to switch.
void cmd_stat_debug(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    if (short_help)
    {
      print(ctx.out, "%s [on/off]\n", argv[0]);
      return;
    }
    ctx.out.put("Usage: stat_debug [on/off]\n");
    return;
  }
  const bool known = argc >= 2 && (std::strcmp(argv[1], "on") == 0 || std::strcmp(argv[1], "off") == 0);
  if (!known)
  {
    ctx.out.put("ERROR");
  }
}

// Shell_killme: "soft" and "hard" print their text, "hf" none; on the CLU each ends in a watchdog reset or a fault,
// the panel restarts once the text is sent.  Any other word, no word or a help request prints the help.
void cmd_killme(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help) || argc < 2)
  {
    killme_help(ctx.out, short_help);
    return;
  }
  const char *cmd = argv[1];
  if (std::strcmp(cmd, "soft") == 0)
  {
    ctx.out.put("Killme SOFT - Freezing the watchdog test task\n");
  }
  else if (std::strcmp(cmd, "hard") == 0)
  {
    ctx.out.put("Killme HARD - Freezing the CPU\n");
  }
  else if (std::strcmp(cmd, "hf") != 0)
  {
    killme_help(ctx.out, short_help);
    return;
  }
  if (ctx.data != nullptr)
  {
    ctx.data->restart_after_output();
  }
}

} // namespace telnetshell
