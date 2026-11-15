// Information commands of the port 24 shell (see shell_info_commands.h): texts of the CLU 5.13.02 handlers with the
// panel data.  Pure logic, tested natively with a fake data source (test_telnet_shell_cmds).

#include "shell_info_commands.h"

#include "shell_file_commands.h"
#include "shell_net.h"

#include <cinttypes>
#include <cstring>

namespace telnetshell
{
namespace
{

// BSP_DEFAULT_ENET_DEVICE and BSP_ENET_DEVICE_COUNT of the CLU: one interface, number 0 (the usage prints "default
// 0"; the panel has one Wi-Fi interface).
constexpr std::uint32_t kEnetDefault = 0;
constexpr std::uint32_t kEnetCount = 1;
// luac_type of the three object kinds `lsmod` lists (LUAC_TFBUS_MODULE, LUAC_TFBUS_ITEM, LUAC_1WIRE_MODULE; values
// of the production CLU output, F-100).
constexpr std::uint8_t kLuacModule = 0x0b;
constexpr std::uint8_t kLuacItem = 0x01;
constexpr std::uint8_t kLuacOneWire = 0x0d;
// `lsmod` sections in Job::stage.
constexpr std::uint8_t kStageModules = 0;
constexpr std::uint8_t kStageItems = 1;
constexpr std::uint8_t kStageOneWire = 2;
// ENETERR_INITIALIZED_DEVICE: ipcfg_init_device on the running interface (ENET_initialize_ex 0x85606); the panel
// interface is always initialised while a client is connected.
constexpr std::uint32_t kEnetInitialized = 0xa419;
// Error codes of ipcfg (F-102): 0x1d01 the ipcfg lock is busy (ipcfg_unbind 0x8356c, ipcfg_bind_staticip 0x836ce;
// ipcfg_bind_dhcp_wait waits instead), 0x1d03 the interface is not initialised (0x83552, 0x836c8, 0x83938), 0x1d04
// the interface refused the address (RTCS_if_probe_and_bind 0x835d2, RTCS_if_bind_DHCP 0x83834, no lease and no
// fallback 0x838c2).  0x1d02 (device other than 0) cannot happen: Shell_ipconfig refuses the device first.
constexpr std::uint32_t kIpcfgBusy = 0x1d01;
constexpr std::uint32_t kIpcfgNotInit = 0x1d03;
constexpr std::uint32_t kIpcfgBindFailed = 0x1d04;
// spidisk_error_message (dump 0xcfd2e).
constexpr const char *kFlashError = "SPI FLASH ERROR\n\r";
// The file Shell_mem opens for writing, fopen("a:\\test", "w") (dump:460105); the panel store keeps names in upper
// case.
constexpr const char *kMemTestFile = "TEST";

// Usage of `ipconfig` (Shell_ipconfig 0xe94ea..0xe9556): the short form for the help list, else the full text.
void ipconfig_usage(const Output &out, bool short_help, const char *name)
{
  if (short_help)
  {
    print(out, "%s [<device>] [<command>]\n", name);
    return;
  }
  print(out, "Usage: %s [<device>] [<command>]\n", name);
  out.put("  Commands:\n");
  out.put("    init [<mac>]                            = Initialize ethernet device (once)\n");
  out.put("    task [start <priority> <period> | stop] = Manage link status checking task\n");
  out.put("    dns [add <ip> | del <ip>]               = Manage dns ip list\n");
  out.put("    staticip <ip> <mask> [<gateway>]        = Bind with static ip\n");
  out.put("    dhcp [<ip> <mask> [<gateway>]]          = Bind with dhcp [use <ip> & <mask> in case dhcp fails]\n");
  out.put("    autoip [<ip> <mask> [<gateway>]]        = Obsolete, use staticip instead\n");
  out.put("    unbind                                  = Unbind network interface\n");
  out.put("  Parameters:\n");
  print(out, "    <device>   = Ethernet device number (default %d)\n", static_cast<int>(kEnetDefault));
  out.put("    <mac>      = Ethernet MAC address\n");
  out.put("    <priority> = Link status task MQX priority\n");
  out.put("    <period>   = Link status task check period (ms)\n");
  out.put("    <ip>       = IP address to use \n");
  out.put("    <mask>     = Network mask to use \n");
  out.put("    <gateway>  = Network gateway to use\n");
}

// Result of an `ipconfig` subcommand: done, failed (the usage follows) or a bind job started (it prints its text and
// the usage itself when it ends).
enum class Outcome : std::uint8_t
{
  Ok,
  Error,
  Job,
};

// Outcome of a subcommand that finishes at once.
Outcome outcome(bool ok)
{
  return ok ? Outcome::Ok : Outcome::Error;
}

// Prints an address in the "%d.%d.%d.%d" of IPBYTES after the label.
void print_ip(const Output &out, const char *label, std::uint32_t ip)
{
  print(out, "%s%d.%d.%d.%d\n", label, static_cast<int>((ip >> 24) & 0xffu), static_cast<int>((ip >> 16) & 0xffu),
        static_cast<int>((ip >> 8) & 0xffu), static_cast<int>(ip & 0xffu));
}

// "Link status task running/stopped" of ipcfg_task_status().
void link_task_line(const Context &ctx)
{
  print(ctx.out, "Link status task %s\n", ctx.data->link_task() ? "running" : "stopped");
}

// Shell_ipconfig_status (dump:457406): the interface state, or "not yet initialized" in the init state; the last
// line is the state of the link status task (`ipconfig task`, stopped after a start like on the production CLU,
// F-100).
void ipconfig_status(const Context &ctx, std::uint32_t device)
{
  const NetInfo net = ctx.data->net();
  if (net.bind == BindState::Init)
  {
    print(ctx.out, "Ethernet device %d not yet initialized.\n", static_cast<int>(device));
    return;
  }
  print(ctx.out, "Eth#: %d\n", static_cast<int>(device));
  print(ctx.out, "Link: %s\n", net.link ? "on" : "off");
  print(ctx.out, "Bind: %s\n", bind_name(net.bind));
  print(ctx.out, "MAC : %02x:%02x:%02x:%02x:%02x:%02x\n", net.mac[0], net.mac[1], net.mac[2], net.mac[3], net.mac[4],
        net.mac[5]);
  print_ip(ctx.out, "IP  : ", net.ip);
  print_ip(ctx.out, "MASK: ", net.mask);
  print_ip(ctx.out, "GATE: ", net.gateway);
  print_ip(ctx.out, "DNS1: ", net.dns);
  link_task_line(ctx);
}

// Word `index` when it exists, else nullptr.
const char *arg_at(int argc, const char **argv, int index)
{
  return index < argc ? argv[index] : nullptr;
}

// Shell_ipconfig_init (dump:457546): an optional MAC (Shell_parse_enet_address), then ipcfg_init_device, which fails
// on the panel's running interface with ENETERR_INITIALIZED_DEVICE.  False on an error.
bool ipconfig_init(const Context &ctx, std::uint32_t device, int index, int argc, const char **argv)
{
  std::uint8_t mac[6] = {};
  const char *text = arg_at(argc, argv, index + 1);
  if (text != nullptr && !clu_parse_mac(text, mac))
  {
    print(ctx.out, "Error init ethernet device %d, invalid MAC address!\n", static_cast<int>(device));
    return false;
  }
  print(ctx.out, "Error init ethernet device %d, interface error %08" PRIx32 "!\n", static_cast<int>(device),
        kEnetInitialized);
  return false;
}

// Shell_ipcfg_phy_registers (dump:458156, asm 0xe9348..0xe9386): "Phy registers." and one line per register 0-31
// when ipcfg_phy_registers succeeds, else "Error reading phy registers!"; success code either way.  The CLU format
// "Register %2d (0x%02x) = 0x%04x" gets only the index and the value (B-7, also 5.15.24): the value lands in the
// second field and the third prints an uninitialised stack word, which the panel prints as 0x0000 (I-3).  A W5500
// board (no clause-22 registers, Z-858; accepted I-3, operator 2026-10-27) prints the header and one line in the same
// format with the PHYCFGR offset and its value; before PHYCFGR was read it gets the read error below.
void ipconfig_phyinfo(const Context &ctx)
{
  std::uint16_t regs[kPhyRegisters] = {};
  std::uint8_t cfg = 0;
  if (ctx.data->phy_cfg(cfg))
  {
    print(ctx.out, "Phy registers.\nRegister %2d (0x%02x) = 0x%04x\n", static_cast<int>(kW5500PhyCfgReg),
          static_cast<unsigned>(cfg), 0u);
    return;
  }
  if (!ctx.data->phy_registers(regs))
  {
    ctx.out.put("Error reading phy registers!\n");
    return;
  }
  ctx.out.put("Phy registers.\n");
  for (int i = 0; i < kPhyRegisters; ++i)
  {
    print(ctx.out, "Register %2d (0x%02x) = 0x%04x\n", i, static_cast<unsigned>(regs[i]), 0u);
  }
}

// `ipconfig task start <priority> <period>` (Shell_ipconfig_task 0xe8f44..0xe8fda in the order of the assembly):
// the priority, then the period (whose invalid text names the priority, like the CLU), then ipcfg_task_create,
// which fails with 37 when the task already runs.  False on an error.
bool ipconfig_task_start(const Context &ctx, int index, int argc, const char **argv)
{
  std::uint32_t value = 0;
  const char *priority = arg_at(argc, argv, index + 1);
  if (priority == nullptr)
  {
    ctx.out.put("Error in task command, missing priority parameter!\n");
    return false;
  }
  if (!parse_uint32(priority, value))
  {
    ctx.out.put("Error in task command, invalid priority parameter!\n");
    return false;
  }
  const char *period = arg_at(argc, argv, index + 2);
  if (period == nullptr)
  {
    ctx.out.put("Error in task command, missing period parameter!\n");
    return false;
  }
  if (!parse_uint32(period, value))
  {
    ctx.out.put("Error in task command, invalid priority parameter!\n");
    return false;
  }
  if (ctx.data->link_task())
  {
    ctx.out.put("Error in task command, create failed!\n");
    return false;
  }
  ctx.data->set_link_task(true);
  return true;
}

// Shell_ipconfig_task (dump:457606): "start", "stop" or nothing, then the task state line.  False on an error.
bool ipconfig_task(const Context &ctx, int index, int argc, const char **argv)
{
  const char *cmd = arg_at(argc, argv, index + 1);
  if (cmd != nullptr)
  {
    if (std::strcmp(cmd, "start") == 0)
    {
      if (!ipconfig_task_start(ctx, index + 1, argc, argv))
      {
        return false;
      }
    }
    else if (std::strcmp(cmd, "stop") == 0)
    {
      ctx.data->set_link_task(false);
    }
    else
    {
      ctx.out.put("Error in task command, invalid parameter!\n");
      return false;
    }
  }
  link_task_line(ctx);
  return true;
}

// `ipconfig dns add|del <ip>` (Shell_ipconfig_dns 0xe9042..0xe9114): the CLU keeps one DNS server; "add" replaces
// it, "del" clears it only when it is that address.  Both fail before the interface is initialised.
bool ipconfig_dns_change(const Context &ctx, bool add, const char *ip_text)
{
  std::uint32_t ip = 0;
  if (ip_text == nullptr)
  {
    ctx.out.put("Error in dns command, missing ip parameter!\n");
    return false;
  }
  if (!clu_parse_ip(ip_text, ip))
  {
    ctx.out.put("Error in dns command, invalid ip address!\n");
    return false;
  }
  const NetInfo net = ctx.data->net();
  const bool ok = net.bind != BindState::Init && (add || net.dns == ip) && ctx.data->set_dns(add ? ip : 0);
  if (add)
  {
    ctx.out.put(ok ? "Add dns ip successful.\n" : "Add dns ip failed!\n");
  }
  else
  {
    ctx.out.put(ok ? "Del dns ip successful.\n" : "Del dns ip failed!\n");
  }
  return ok;
}

// Shell_ipconfig_dns (dump:457731): "add", "del", another word (error) or nothing: the list "%d: a.b.c.d" of the
// DNS servers up to the first empty one (the CLU has one).
bool ipconfig_dns(const Context &ctx, int index, int argc, const char **argv)
{
  const char *cmd = arg_at(argc, argv, index + 1);
  if (cmd == nullptr)
  {
    const NetInfo net = ctx.data->net();
    if (net.bind != BindState::Init && net.dns != 0)
    {
      print(ctx.out, "%d: %d.%d.%d.%d\n", 1, static_cast<int>((net.dns >> 24) & 0xffu),
            static_cast<int>((net.dns >> 16) & 0xffu), static_cast<int>((net.dns >> 8) & 0xffu),
            static_cast<int>(net.dns & 0xffu));
    }
    return true;
  }
  if (std::strcmp(cmd, "add") == 0 || std::strcmp(cmd, "del") == 0)
  {
    return ipconfig_dns_change(ctx, cmd[0] == 'a', arg_at(argc, argv, index + 2));
  }
  ctx.out.put("Error in dns command, unknown parameter!\n");
  return false;
}

// The result text of a finished binding: the success line, or the error line with `code`.
void bind_result(const Output &out, BindKind kind, std::uint32_t code)
{
  const char *ok = "Unbind successful.\n";
  const char *what = "unbind";
  if (kind == BindKind::Static)
  {
    ok = "Static ip bind successful.\n";
    what = "static ip bind";
  }
  else if (kind == BindKind::Dhcp)
  {
    ok = "Bind via dhcp successful.\n";
    what = "dhcp bind";
  }
  if (code == 0)
  {
    out.put(ok);
    return;
  }
  print(out, "Error during %s %08" PRIx32 "!\n", what, code);
}

// Ends a bind job: the result text and, after an error, the full usage (Shell_ipconfig prints it for any error).
void bind_finish(Context &ctx, std::uint32_t code)
{
  bind_result(ctx.out, ctx.job.bind.kind, code);
  if (code != 0)
  {
    ipconfig_usage(ctx.out, false, "ipconfig");
  }
  ctx.job.kind = JobKind::None;
}

// Starts a binding in the order of ipcfg_unbind / ipcfg_bind_staticip / ipcfg_bind_dhcp_wait: an interface that is
// not initialised gives 0x1d03; a busy ipcfg lock gives 0x1d01, except for `dhcp`, which waits for it (the job tries
// again).  Otherwise the job waits for the network side.
Outcome bind_begin(Context &ctx, const BindRequest &req)
{
  if (ctx.data->net().bind == BindState::Init)
  {
    bind_result(ctx.out, req.kind, kIpcfgNotInit);
    return Outcome::Error;
  }
  const bool started = ctx.data->bind_start(req);
  if (!started && req.kind != BindKind::Dhcp)
  {
    bind_result(ctx.out, req.kind, kIpcfgBusy);
    return Outcome::Error;
  }
  ctx.job = Job{};
  ctx.job.kind = JobKind::Bind;
  ctx.job.bind = req;
  ctx.job.bind_started = started;
  return Outcome::Job;
}

// Shell_ipconfig_staticip (dump:457890): the address, the mask and an optional gateway (each parsed like the CLU),
// then ipcfg_bind_staticip on the running interface (no IParams, so a restart brings the saved address back, F-102).
// The CLU leaves the gateway of a missing argument uninitialised (stack value, not defined); the panel binds without a
// gateway, the case of RTCS_gate_add being skipped for 0 (0x835ee).
Outcome ipconfig_staticip(Context &ctx, int index, int argc, const char **argv)
{
  std::uint32_t ip = 0;
  std::uint32_t mask = 0;
  std::uint32_t gateway = 0;
  const char *ip_text = arg_at(argc, argv, index + 1);
  const char *mask_text = arg_at(argc, argv, index + 2);
  const char *gw_text = arg_at(argc, argv, index + 3);
  const char *error = nullptr;
  if (ip_text == nullptr)
  {
    error = "Error in static ip command, missing ip address parameter!\n";
  }
  else if (!clu_parse_ip(ip_text, ip))
  {
    error = "Error in static ip command, invalid ip address!\n";
  }
  else if (mask_text == nullptr)
  {
    error = "Error in static ip command, missing mask parameter!\n";
  }
  else if (!clu_parse_ip(mask_text, mask))
  {
    error = "Error in static ip command, invalid mask!\n";
  }
  else if (gw_text != nullptr && !clu_parse_ip(gw_text, gateway))
  {
    error = "Error in static ip command, invalid gateway!\n";
  }
  if (error != nullptr)
  {
    ctx.out.put(error);
    return Outcome::Error;
  }
  BindRequest req;
  req.kind = BindKind::Static;
  req.ip = ip;
  req.mask = mask;
  req.gateway = gateway;
  return bind_begin(ctx, req);
}

// The fallback address of Shell_ipconfig_dhcp (0xe9256..0xe92d4): address, mask and gateway are all required here
// (the usage calls the gateway optional).  Returns the error text, or nullptr when all three parse into `req`.
const char *dhcp_fallback_error(int index, int argc, const char **argv, BindRequest &req)
{
  if (!clu_parse_ip(argv[index + 1], req.ip))
  {
    return "Error in dhcp command, invalid ip address!\n";
  }
  const char *mask = arg_at(argc, argv, index + 2);
  if (mask == nullptr)
  {
    return "Error in dhcp command, missing mask parameter!\n";
  }
  if (!clu_parse_ip(mask, req.mask))
  {
    return "Error in dhcp command, invalid mask!\n";
  }
  const char *gateway = arg_at(argc, argv, index + 3);
  if (gateway == nullptr)
  {
    return "Error in dhcp command, missing gateway parameter!\n";
  }
  if (!clu_parse_ip(gateway, req.gateway))
  {
    return "Error dhcp command, invalid gateway!\n";
  }
  return nullptr;
}

// Shell_ipconfig_dhcp (dump:457992): nothing, "noauto" or the fallback address, then ipcfg_bind_dhcp_wait on the
// running interface (no IParams): the job waits for the lease without a time limit of its own (0x838e8 polls every
// 200 ms until the DHCP client reports a lease or a failure); a failure binds the fallback address when there is
// one, else gives 0x1d04.
Outcome ipconfig_dhcp(Context &ctx, int index, int argc, const char **argv)
{
  BindRequest req;
  req.kind = BindKind::Dhcp;
  const char *first = arg_at(argc, argv, index + 1);
  if (first != nullptr && std::strcmp(first, "noauto") != 0)
  {
    const char *error = dhcp_fallback_error(index, argc, argv, req);
    if (error != nullptr)
    {
      ctx.out.put(error);
      return Outcome::Error;
    }
    req.fallback = true;
  }
  return bind_begin(ctx, req);
}

// The subcommand at argv[index] (Shell_ipconfig 0xe93e2..0xe94d0).
Outcome ipconfig_command(Context &ctx, std::uint32_t device, int index, int argc, const char **argv)
{
  const char *cmd = argv[index];
  if (std::strcmp(cmd, "init") == 0)
  {
    return outcome(ipconfig_init(ctx, device, index, argc, argv));
  }
  if (std::strcmp(cmd, "task") == 0)
  {
    return outcome(ipconfig_task(ctx, index, argc, argv));
  }
  if (std::strcmp(cmd, "dns") == 0)
  {
    return outcome(ipconfig_dns(ctx, index, argc, argv));
  }
  if (std::strcmp(cmd, "staticip") == 0)
  {
    return ipconfig_staticip(ctx, index, argc, argv);
  }
  if (std::strcmp(cmd, "dhcp") == 0)
  {
    return ipconfig_dhcp(ctx, index, argc, argv);
  }
  if (std::strcmp(cmd, "autoip") == 0)
  {
    // Shell_ipconfig_autoip: the text has no line end.
    ctx.out.put("This command has been removed, please use ipconfig staticip commnad instead");
    return Outcome::Ok;
  }
  if (std::strcmp(cmd, "unbind") == 0)
  {
    // Shell_ipconfig_unbind (dump:458127): ipcfg_unbind drops the address of the running interface until a restart
    // or a later bind; the link stays.
    BindRequest req;
    req.kind = BindKind::Unbind;
    return bind_begin(ctx, req);
  }
  if (std::strcmp(cmd, "phyinfo") == 0)
  {
    ipconfig_phyinfo(ctx);
    return Outcome::Ok;
  }
  ctx.out.put("Unknown ipconfig command!\n");
  return Outcome::Error;
}

// Percentage of Shell_mem: (x * 100) / size in the 32-bit unsigned arithmetic of the CLU (it wraps for large x).
std::uint32_t mem_percent(std::uint32_t x, std::uint32_t size)
{
  return size == 0 ? 0 : (x * 100u) / size;
}

// _lsmod_print_luac (dump:460324): index, object address, luac_type, owner and the owner's Lua class.
void lsmod_luac(const Output &out, int index, std::uint32_t addr, std::uint8_t luac_type, std::uint32_t owner,
                std::uint8_t owner_type)
{
  print(out, "(%d) @%08" PRIx32 ": luac_type %02x, owner %08" PRIx32 " (type: %02x) ", index, addr, luac_type, owner,
        owner_type);
}

// The TF-Bus module line of Shell_lsmod.
void lsmod_module_line(const Output &out, int index, const ModuleInfo &m)
{
  lsmod_luac(out, index, m.addr, kLuacModule, m.owner, m.owner_type);
  print(out, "mclass: %02x, mtype: %02x, firmware: %02x, uaddr: %08" PRIx32 "\n", m.mclass, m.mtype, m.firmware,
        m.uaddr);
}

// The TF-Bus item line of Shell_lsmod.
void lsmod_item_line(const Output &out, int index, const ItemInfo &it)
{
  lsmod_luac(out, index, it.addr, kLuacItem, it.owner, it.owner_type);
  print(out, "lua_type %02x, parent_module %08" PRIx32 ", index %02x\n", it.lua_type, it.parent, it.index);
}

// The 1-Wire line of Shell_lsmod with its "%x02" quirk (tfb_index 0 prints "002"); parent_module is the sensor's own
// address (OneWire_AssignSensor dump:351807).
void lsmod_sensor_line(const Output &out, int index, const ModuleInfo &m)
{
  lsmod_luac(out, index, m.addr, kLuacOneWire, m.owner, m.owner_type);
  print(out,
        "mclass: %02x, mtype: %02x, firmware: %02x, uaddr: %08" PRIx32 ",\n"
        "\t\tsensor type: %02x, tfb_index: %x02, parent_module: %08" PRIx32 ", tfb_parent: %08" PRIx32 "\n",
        m.mclass, m.mtype, m.firmware, m.uaddr, m.sensor_type, m.tfb_index, m.addr, m.tfb_parent);
}

// The device of the kind (`one_wire`) with the smallest owner slot above `after` in the copy: the next pool entry
// (TFBus_CreateModule and OneWire_CreateModule take the first free slot and never free one during a run, so the pool
// index is the creation order of the module objects of om.lua).  False when none is left.
bool next_module(Provider &data, std::uint32_t devices, bool one_wire, std::int32_t after, ModuleInfo &out)
{
  bool found = false;
  for (std::uint32_t i = 0; i < devices; ++i)
  {
    ModuleInfo m;
    if (!data.module(i, m) || m.one_wire != one_wire || m.owner_slot <= after)
    {
      continue;
    }
    if (!found || m.owner_slot < out.owner_slot)
    {
      out = m;
      found = true;
    }
  }
  return found;
}

} // namespace

// The next pool entry of the module copy (see the header): next_module() for the other command files.
bool next_pool_module(Provider &data, std::uint32_t devices, bool one_wire, std::int32_t after, ModuleInfo &out)
{
  return next_module(data, devices, one_wire, after, out);
}

// One step of a bind job (see the header).  A `dhcp` refused as busy starts again; a running `dhcp` ends with 0x1d03
// when the interface goes down (Wi-Fi off), like the state check of every pass of ipcfg_bind_dhcp_wait.
void bind_step(Context &ctx)
{
  const bool dhcp = ctx.job.bind.kind == BindKind::Dhcp;
  if (dhcp && ctx.data->net().bind == BindState::Init)
  {
    bind_finish(ctx, kIpcfgNotInit);
    return;
  }
  if (!ctx.job.bind_started)
  {
    ctx.job.bind_started = ctx.data->bind_start(ctx.job.bind);
    return;
  }
  switch (ctx.data->bind_poll())
  {
  case BindProgress::Running:
    break;
  case BindProgress::Done:
    bind_finish(ctx, 0);
    break;
  case BindProgress::Failed:
    bind_finish(ctx, kIpcfgBindFailed);
    break;
  }
}

// Shell_ipconfig (dump:458200): an optional device number, then a subcommand or the status; any error is followed
// by the full usage (a bind job prints it when it ends).
void cmd_ipconfig(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  bool usage = help_request(argc, argv, short_help);
  bool error = false;
  if (!usage && ctx.data != nullptr)
  {
    std::uint32_t device = kEnetDefault;
    int index = 1;
    if (argc > index && parse_uint32(argv[index], device))
    {
      index += 1;
    }
    if (device >= kEnetCount)
    {
      print(ctx.out, "Wrong number of ethernet device (%d)!\n", static_cast<int>(device));
      error = true;
    }
    else if (argc > index)
    {
      error = ipconfig_command(ctx, device, index, argc, argv) == Outcome::Error;
    }
    else
    {
      ipconfig_status(ctx, device);
    }
  }
  if (usage || error)
  {
    ipconfig_usage(ctx.out, short_help, argv[0]);
  }
}

// Shell_netstat (dump:458967): only the help; the command itself prints nothing on the CLU 5.13.02.
void cmd_netstat(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    print(ctx.out, short_help ? "%s\n" : "Usage: %s\n", argv[0]);
  }
}

// Shell_cls (dump:460849): a form feed.
void cmd_cls(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (!help_request(argc, argv, short_help))
  {
    ctx.out.put("\x0c");
    return;
  }
  if (short_help)
  {
    print(ctx.out, "%s \n", argv[0]);
    return;
  }
  ctx.out.put("Usage: clear screen\n");
}

// Shell_version (dump:460271), also `ver`: "%s \n" of SW_VERSION_FULL, the CLU firmware the panel reports.  The
// short help is "reg" for both names, as in the CLU.
void cmd_version(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    ctx.out.put(short_help ? "reg\n" : "version: prints the current firmware version\n");
    return;
  }
  if (ctx.data == nullptr)
  {
    return;
  }
  print(ctx.out, "%s \n", ctx.data->clu_version());
}

// Shell_mem (dump:460105): spidisk_test_spi prints the flash device error "%d" first (dump 0xcfd3a) and a failed
// test ends with "SPI FLASH ERROR\n\r"; then the allocator block with the values printed "%d" and the unsigned
// percentages, the empty file a:\test, and the free disk space ("SPI FLASH ERROR" again when it is 0).
void cmd_mem(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    if (short_help)
    {
      ctx.out.put("mem\n");
      return;
    }
    ctx.out.put("Usage:\n");
    ctx.out.put("\tmem - wyswietl pamiec uzywana przez poszczegolne moduly\n");
    return;
  }
  if (ctx.data == nullptr)
  {
    return;
  }
  const MemInfo m = ctx.data->mem();
  print(ctx.out, "%d", static_cast<int>(m.flash_error));
  if (!m.flash_ok)
  {
    ctx.out.put(kFlashError);
    return;
  }
  ctx.out.put("\tSystem allocator:");
  print(ctx.out, "\nAllocator size %d B", static_cast<int>(m.alloc_size));
  print(ctx.out, "\nMax allocated: %d B -> %d %%", static_cast<int>(m.alloc_max),
        static_cast<int>(mem_percent(m.alloc_max, m.alloc_size)));
  print(ctx.out, "\nCurrent usage: %d B -> %d %%", static_cast<int>(m.alloc_used),
        static_cast<int>(mem_percent(m.alloc_used, m.alloc_size)));
  ctx.out.put("\n---------------------------------\n");
  // fopen("a:\\test", "w") creates (or truncates) the file; the free space is read through it, so a failed open
  // leaves the CLU's space_64 at 0.
  const std::uint64_t disk_free = ctx.data->create_empty(Volume::A, kMemTestFile) ? ctx.data->mem().disk_free : 0;
  ctx.out.put("\t FLASH disk:");
  print(ctx.out, "\nDisk free space: %lld B", static_cast<long long>(disk_free));
  ctx.out.put("\n---------------------------------\n");
  if (disk_free == 0)
  {
    ctx.out.put(kFlashError);
  }
}

// Shell_lsmod (dump:460343): "TFBus modules:" with a line per TF-Bus module, "TFBus items:" with a line per element
// object of those modules and "1wire modules:" with a line per 1-Wire sensor.  Streamed: the header here, one line
// per job step.
void cmd_lsmod(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    if (short_help)
    {
      ctx.out.put("lsmod\n");
      return;
    }
    ctx.out.put("Usage:\n");
    ctx.out.put("\tlsmod - wyswietl liste zarejestrowanych modulow\n");
    return;
  }
  if (ctx.data == nullptr)
  {
    return;
  }
  ctx.out.put("TFBus modules:\n");
  ctx.job = Job{};
  ctx.job.kind = JobKind::Lsmod;
  ctx.job.end = static_cast<std::uint32_t>(ctx.data->snapshot_modules());
}

namespace
{

// Next item line from slot `job.pos`; false when the slots are done.
bool lsmod_item_step(Context &ctx)
{
  Job &job = ctx.job;
  while (job.pos < job.end)
  {
    ItemInfo it;
    const std::uint32_t slot = job.pos++;
    if (ctx.data->item(slot, it))
    {
      lsmod_item_line(ctx.out, static_cast<int>(job.count++), it);
      return true;
    }
  }
  return false;
}

// Next module line of the current section (TF-Bus or 1-Wire): the module whose object om.lua created next, numbered
// by its pool index; a module without an object has no pool entry on the CLU and is not listed.  False when the
// section is done.
bool lsmod_module_step(Context &ctx)
{
  Job &job = ctx.job;
  const bool one_wire = job.stage == kStageOneWire;
  ModuleInfo m;
  if (!next_module(*ctx.data, job.end, one_wire, job.after, m))
  {
    return false;
  }
  job.after = m.owner_slot;
  const int index = static_cast<int>(job.count++);
  if (one_wire)
  {
    lsmod_sensor_line(ctx.out, index, m);
  }
  else
  {
    lsmod_module_line(ctx.out, index, m);
  }
  return true;
}

} // namespace

// One step: the next line of the current section, or the next section header once the section is done.
void lsmod_step(Context &ctx)
{
  Job &job = ctx.job;
  const bool printed = job.stage == kStageItems ? lsmod_item_step(ctx) : lsmod_module_step(ctx);
  if (printed)
  {
    return;
  }
  switch (job.stage)
  {
  case kStageModules:
    ctx.out.put("TFBus items:\n");
    job.stage = kStageItems;
    job.pos = 0;
    job.count = 0;
    job.end = static_cast<std::uint32_t>(ctx.data->item_slots());
    break;
  case kStageItems:
    ctx.out.put("1wire modules:\n");
    job.stage = kStageOneWire;
    job.pos = 0;
    job.count = 0;
    job.after = -1;
    job.end = static_cast<std::uint32_t>(ctx.data->snapshot_modules());
    break;
  default:
    job.kind = JobKind::None;
    break;
  }
}

// Shell_getSN (dump:461402): "Aktualny Nr SN: %d\n" (signed, as the CLU prints the stored number).
void cmd_getsn(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    if (short_help)
    {
      print(ctx.out, "%s \n", argv[0]);
      return;
    }
    ctx.out.put("Usage: Zwraca numer SN CLU\n");
    return;
  }
  if (ctx.data == nullptr)
  {
    return;
  }
  print(ctx.out, "Aktualny Nr SN: %d\n", static_cast<int>(static_cast<std::int32_t>(ctx.data->serial())));
}

// Shell_diagnostic_pack (dump:461614) -> diagnosticPackPrint (dump:387226): "\n %s \n" of the diagnostic JSON
// built for the command (createJsonBody, not the file m:DIAGNOSTIC_PACK.JSON) in the cJSON_Print layout the
// provider gives, streamed in chunks; when it cannot be built the text between the spaces is empty.
void cmd_diagnostic_pack(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    if (short_help)
    {
      print(ctx.out, "%s\n", argv[0]);
      return;
    }
    ctx.out.put("Usage: diagnostic_pack\n");
    return;
  }
  if (ctx.data == nullptr)
  {
    return;
  }
  ctx.out.put("\n ");
  std::uint32_t size = 0;
  if (!ctx.data->open_diagnostic_pack(size))
  {
    ctx.out.put(" \n");
    return;
  }
  start_stream(ctx, JobKind::Pack, Volume::M, 0, size);
}

} // namespace telnetshell
