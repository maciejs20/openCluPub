// Native tests of the commands of the port 24 shell (lib/proto/telnet_shell): cls, version/ver, getsn, mem, ipconfig,
// netstat, lsmod, diagnostic_pack, cd, dir, read, hexdump, the file commands that change the store (copy, del,
// format, mkdir, ren, rmdir), the system commands (reset, killme, setsn, set_key, ...) and the TF-Bus / Z-Wave stubs
// with a fake data source; the path rules, the network state mapping, the streamed output in steps (chunk
// boundaries, prompt after the last step, abort on close) and the output bounds.  Expected texts come from the CLU
// formats in the dump (see the handlers' comments); data examples: SN 100000002 of the test project CLU, module
// lines of the production config.txt (F-83) and the a: header of config.txt (F-03).
// Run: bash .claude/skills/openclu-coding/test.sh test_telnet_shell_cmds

#include <unity.h>

#include "shell_fat_time.h"
#include "shell_bus_commands.h"
#include "shell_commands.h"
#include "shell_file_commands.h"
#include "shell_file_write_commands.h"
#include "shell_items.h"
#include "shell_msg_debug.h"
#include "shell_net.h"
#include "shell_path.h"
#include "shell_session.h"
#include "shell_update.h"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <cstring>
#include <string>
#include <vector>

namespace
{

using telnetshell::Volume;

std::string g_out;

// Output writer of the tests: appends to g_out.
void collect(void *, std::string_view text)
{
  g_out.append(text);
}

const telnetshell::Output kOut{collect, nullptr};

// One entry of the fake store: a file, or a directory when `dir` is set; `name` is the store path ("DIR/NAME").
struct FakeFile
{
  Volume volume;
  std::string name;
  std::string data;
  bool dir = false;
  std::int64_t mtime = 0; // last write, Unix seconds (0 = unknown)
};

// The directory part of a store path ("" at the root).
std::string parent_of(const std::string &name)
{
  const std::size_t slash = name.rfind('/');
  return slash == std::string::npos ? std::string() : name.substr(0, slash);
}

// Fake data source with fixed numbers and an in-memory store; counts open and close calls.
class FakeProvider final : public telnetshell::Provider
{
public:
  std::uint32_t sn = 100000002;
  telnetshell::MemInfo mem_info{};
  telnetshell::NetInfo net_info{};
  std::vector<telnetshell::ModuleInfo> modules;
  // Item slots: a slot without an item has no value.
  std::vector<std::pair<bool, telnetshell::ItemInfo>> items;
  std::vector<FakeFile> files;
  // Settings written by setsn / set_key and whether they are accepted.
  bool settings_ok = true;
  std::uint32_t stored_sn = 0;
  std::string stored_key;
  // Restarts requested by reset (now) and killme (after output).
  int restarts_now = 0;
  int restarts_later = 0;
  // Copy in progress: source data, target, position; chunk size of one step.
  std::string copy_data;
  Volume copy_volume = Volume::A;
  std::string copy_target;
  std::size_t copy_pos = 0;
  int copy_aborts = 0;
  // Result of format_volume; copy_open fails for lack of memory when set.
  bool format_ok = true;
  bool copy_no_memory = false;
  int opens = 0;
  int closes = 0;
  // create_empty: calls made, and a refusal to give.
  int creates = 0;
  bool create_fails = false;
  const FakeFile *open_ = nullptr;
  // ipconfig: link status task, the bindings started, refusals as busy still to give, the progress of the following
  // polls (Done once they are used up), the polls made; what set_dns wrote (0xffffffff = not called).
  bool link_running = false;
  // PHY registers of an Ethernet board (phy_ok) or none (Wi-Fi board).
  bool phy_ok = false;
  // W5500 board with PHYCFGR read (`phycfg` when `phycfg_ok`, Z-858).
  std::uint8_t phycfg = 0;
  bool phycfg_ok = false;
  std::uint16_t phy[telnetshell::kPhyRegisters] = {};
  std::string bound;
  int busy_refusals = 0;
  int bind_starts = 0;
  std::vector<telnetshell::BindProgress> polls;
  std::size_t polls_made = 0;
  // Wi-Fi goes off (init state) after this many polls; negative = never.
  int init_after_polls = -1;
  std::uint32_t dns_written = 0xffffffffu;
  // tftpd: server state.
  bool tftp_running = false;
  // diagnostic_pack: the JSON built for the command, false when it cannot be built.
  bool pack_ok = true;
  FakeFile pack_file{Volume::M, "", "{\"clu\":{\"sn\":100000002}}"};
  // Volume labels of a: and m: (empty = none).
  std::string labels[2];
  // TF-Bus requests reaching the emulated modules (serial numbers in order), the msg_debug switch (-1 never set).
  std::vector<std::uint32_t> forced;
  std::vector<std::uint32_t> resets;
  int msg_debug = -1;
  // sendto: the result of udp_open, its arguments, the datagrams sent ("ip:port") and the socket state.
  telnetshell::SendtoOpen udp_result = telnetshell::SendtoOpen::Ok;
  std::uint32_t udp_length = 0;
  std::uint32_t udp_count = 0;
  std::vector<std::string> udp_sent;
  bool udp_is_open = false;
  int udp_closes = 0;

  // Fixed CLU firmware version.
  const char *clu_version() override { return "05.15.24-2635"; }
  // The configured serial number.
  std::uint32_t serial() override { return sn; }
  // The configured memory numbers.
  telnetshell::MemInfo mem() override { return mem_info; }
  // The configured network state.
  telnetshell::NetInfo net() override { return net_info; }
  // Link status task state.
  bool link_task() override { return link_running; }
  // Sets the link status task state.
  void set_link_task(bool running) override { link_running = running; }
  // PHY registers of `ipconfig phyinfo`: the fixture when `phy_ok`, else none (a Wi-Fi board).
  bool phy_registers(std::uint16_t (&regs)[telnetshell::kPhyRegisters]) override
  {
    std::memcpy(regs, phy, sizeof regs);
    return phy_ok;
  }
  // W5500 PHYCFGR: `phycfg` when `phycfg_ok`.
  bool phy_cfg(std::uint8_t &value) override
  {
    value = phycfg;
    return phycfg_ok;
  }
  // Refuses as busy while busy_refusals last, else records the binding as "<kind> <fallback> ip mask gw" in
  // host-order hex.
  bool bind_start(const telnetshell::BindRequest &req) override
  {
    if (busy_refusals > 0)
    {
      busy_refusals -= 1;
      return false;
    }
    static const char *const kKinds[] = {"static", "dhcp", "unbind"};
    char text[80];
    std::snprintf(text, sizeof text, "%s %d %08x %08x %08x", kKinds[static_cast<int>(req.kind)], req.fallback ? 1 : 0,
                  static_cast<unsigned>(req.ip), static_cast<unsigned>(req.mask), static_cast<unsigned>(req.gateway));
    bound = text;
    bind_starts += 1;
    return true;
  }
  // The next scripted progress (Done after the script); turns Wi-Fi off after init_after_polls polls.
  telnetshell::BindProgress bind_poll() override
  {
    const std::size_t i = polls_made++;
    if (init_after_polls >= 0 && polls_made > static_cast<std::size_t>(init_after_polls))
    {
      net_info = telnetshell::NetInfo{};
    }
    return i < polls.size() ? polls[i] : telnetshell::BindProgress::Done;
  }
  // Records the DNS server written.
  bool set_dns(std::uint32_t dns) override
  {
    dns_written = dns;
    net_info.dns = dns;
    return true;
  }
  // TFTPSRV_init: 0x1140 while running.
  std::uint32_t tftp_start() override
  {
    if (tftp_running)
    {
      return 0x1140;
    }
    tftp_running = true;
    return 0;
  }
  // TFTPSRV_stop: 0x1141 while stopped.
  std::uint32_t tftp_stop() override
  {
    if (!tftp_running)
    {
      return 0x1141;
    }
    tftp_running = false;
    return 0;
  }
  // Opens the built diagnostic JSON.
  bool open_diagnostic_pack(std::uint32_t &size) override
  {
    if (!pack_ok)
    {
      return false;
    }
    open_ = &pack_file;
    size = static_cast<std::uint32_t>(pack_file.data.size());
    opens += 1;
    return true;
  }
  // Label of the volume; false without one.
  bool volume_label(Volume volume, char (&out)[telnetshell::kLabelLen + 1]) override
  {
    const std::string &l = labels[static_cast<int>(volume)];
    if (l.empty())
    {
      return false;
    }
    std::snprintf(out, sizeof out, "%s", l.c_str());
    return true;
  }
  // Number of configured modules.
  std::size_t snapshot_modules() override { return modules.size(); }
  // Module `index`; false past the end.
  bool module(std::size_t index, telnetshell::ModuleInfo &out) override
  {
    if (index >= modules.size())
    {
      return false;
    }
    out = modules[index];
    return true;
  }
  // Entry `index` among the entries of directory `dir` of `volume` (its name without the directory part).
  bool list_file(Volume volume, const char *dir, std::size_t index, telnetshell::FileEntry &out) override
  {
    if (!dir_exists(volume, dir))
    {
      return false;
    }
    std::size_t i = 0;
    for (const FakeFile &f : files)
    {
      if (f.volume != volume || parent_of(f.name) != dir)
      {
        continue;
      }
      if (i++ == index)
      {
        const std::size_t slash = f.name.rfind('/');
        const std::string base = slash == std::string::npos ? f.name : f.name.substr(slash + 1);
        std::snprintf(out.name, sizeof out.name, "%s", base.c_str());
        out.size = static_cast<std::uint32_t>(f.data.size());
        out.dir = f.dir;
        out.mtime = f.mtime;
        return true;
      }
    }
    return false;
  }
  // The root, or a directory entry of that path.
  bool dir_exists(Volume volume, const char *dir) override
  {
    const int i = find(volume, dir);
    return dir[0] == '\0' || (i >= 0 && files[static_cast<std::size_t>(i)].dir);
  }
  // A new directory below an existing one.
  bool make_dir(Volume volume, const char *dir) override
  {
    if (dir[0] == '\0' || find(volume, dir) >= 0 || !dir_exists(volume, parent_of(dir).c_str()))
    {
      return false;
    }
    files.push_back({volume, dir, "", true});
    return true;
  }
  // Removes an empty directory.
  bool remove_dir(Volume volume, const char *dir) override
  {
    const int i = find(volume, dir);
    if (i < 0 || !files[static_cast<std::size_t>(i)].dir)
    {
      return false;
    }
    for (const FakeFile &f : files)
    {
      if (f.volume == volume && parent_of(f.name) == dir)
      {
        return false;
      }
    }
    files.erase(files.begin() + i);
    return true;
  }
  // Creates or truncates a file unless `create_fails` is set; counts the calls.
  bool create_empty(Volume volume, const char *name) override
  {
    creates += 1;
    const int i = find(volume, name);
    if (create_fails || (i >= 0 && files[static_cast<std::size_t>(i)].dir))
    {
      return false;
    }
    if (i >= 0)
    {
      files[static_cast<std::size_t>(i)].data.clear();
    }
    else
    {
      files.push_back({volume, name, ""});
    }
    return true;
  }
  // Opens a file (not a directory) by exact store path.
  bool open_file(Volume volume, const char *name, std::uint32_t &size) override
  {
    for (const FakeFile &f : files)
    {
      if (f.volume == volume && f.name == name && !f.dir)
      {
        open_ = &f;
        size = static_cast<std::uint32_t>(f.data.size());
        opens += 1;
        return true;
      }
    }
    return false;
  }
  // Copies from the open file.
  std::size_t read_file(std::uint32_t offset, std::uint8_t *dst, std::size_t len) override
  {
    if (open_ == nullptr || offset >= open_->data.size())
    {
      return 0;
    }
    const std::size_t n = std::min(len, open_->data.size() - offset);
    std::memcpy(dst, open_->data.data() + offset, n);
    return n;
  }
  // Closes the open file.
  void close_file() override
  {
    if (open_ != nullptr)
    {
      closes += 1;
    }
    open_ = nullptr;
  }
  // Number of item slots.
  std::size_t item_slots() override { return items.size(); }
  // Item of slot `slot`, when that slot holds one.
  bool item(std::size_t slot, telnetshell::ItemInfo &out) override
  {
    if (slot >= items.size() || !items[slot].first)
    {
      return false;
    }
    out = items[slot].second;
    return true;
  }
  // Index of `name` in `volume`, or -1.
  int find(Volume volume, const std::string &name) const
  {
    for (std::size_t i = 0; i < files.size(); ++i)
    {
      if (files[i].volume == volume && files[i].name == name)
      {
        return static_cast<int>(i);
      }
    }
    return -1;
  }
  // Starts a copy: the source must exist, the target must not be generated ("CONFIG.JSON").
  telnetshell::CopyOpen copy_open(Volume sv, const char *src, Volume dv, const char *dst) override
  {
    if (copy_no_memory)
    {
      return telnetshell::CopyOpen::NoMemory;
    }
    const int i = find(sv, src);
    if (i < 0)
    {
      return telnetshell::CopyOpen::NoSource;
    }
    if (std::strcmp(dst, "CONFIG.JSON") == 0)
    {
      return telnetshell::CopyOpen::NoDest;
    }
    copy_data = files[static_cast<std::size_t>(i)].data;
    copy_volume = dv;
    copy_target = dst;
    copy_pos = 0;
    return telnetshell::CopyOpen::Ok;
  }
  // Copies 100 bytes per step; at the end the target replaces a file of the same name.
  bool copy_step() override
  {
    copy_pos = std::min(copy_pos + 100, copy_data.size());
    if (copy_pos < copy_data.size())
    {
      return true;
    }
    const int i = find(copy_volume, copy_target);
    if (i >= 0)
    {
      files[static_cast<std::size_t>(i)].data = copy_data;
    }
    else
    {
      files.push_back({copy_volume, copy_target, copy_data});
    }
    return false;
  }
  // Counts an aborted copy.
  void copy_abort() override { copy_aborts += 1; }
  // Removes a file; false when missing or a directory.
  bool delete_file(Volume volume, const char *name) override
  {
    const int i = find(volume, name);
    if (i < 0 || files[static_cast<std::size_t>(i)].dir)
    {
      return false;
    }
    files.erase(files.begin() + i);
    return true;
  }
  // Renames or moves a file or directory (with its entries); false when the source is missing, the target exists or
  // its directory is missing.
  bool rename_file(Volume volume, const char *from, const char *to) override
  {
    const int i = find(volume, from);
    if (i < 0 || find(volume, to) >= 0 || !dir_exists(volume, parent_of(to).c_str()))
    {
      return false;
    }
    const std::string prefix = std::string(from) + "/";
    for (FakeFile &f : files)
    {
      if (f.volume == volume && f.name.compare(0, prefix.size(), prefix) == 0)
      {
        f.name = std::string(to) + "/" + f.name.substr(prefix.size());
      }
    }
    files[static_cast<std::size_t>(i)].name = to;
    return true;
  }
  // Removes the files of the volume and stores the label; the free space is 2 MiB + 3 bytes.
  bool format_volume(Volume volume, const char *label, std::uint64_t &free_bytes) override
  {
    if (!format_ok)
    {
      return false;
    }
    labels[static_cast<int>(volume)] = label;
    std::vector<FakeFile> kept;
    for (const FakeFile &f : files)
    {
      if (f.volume != volume)
      {
        kept.push_back(f);
      }
    }
    files = kept;
    free_bytes = 2u * 1024u * 1024u + 3u;
    return true;
  }
  // Stores the serial number and key.
  bool set_serial(std::uint32_t new_sn, const char *key8) override
  {
    if (!settings_ok)
    {
      return false;
    }
    stored_sn = new_sn;
    stored_key = key8;
    return true;
  }
  // Stores the key.
  bool set_key(const char *key8) override
  {
    if (!settings_ok)
    {
      return false;
    }
    stored_key = key8;
    return true;
  }
  // Counts a restart at once.
  void restart_now() override { restarts_now += 1; }
  // Counts a restart after the output.
  void restart_after_output() override { restarts_later += 1; }

  void force_status(std::uint32_t uaddr) override { forced.push_back(uaddr); }

  void reset_module(std::uint32_t uaddr) override { resets.push_back(uaddr); }

  void set_msg_debug(bool on) override { msg_debug = on ? 1 : 0; }

  telnetshell::SendtoOpen udp_open(std::uint32_t length, std::uint32_t count) override
  {
    udp_length = length;
    udp_count = count;
    udp_is_open = udp_result == telnetshell::SendtoOpen::Ok;
    return udp_result;
  }

  void udp_send(std::uint32_t ip, std::uint16_t port) override
  {
    TEST_ASSERT_TRUE(udp_is_open);
    udp_sent.push_back(std::to_string(ip) + ":" + std::to_string(port));
  }

  void udp_close() override
  {
    udp_is_open = false;
    udp_closes += 1;
  }
};

FakeProvider g_data;
telnetshell::Context g_ctx;
telnetshell::MfsDirs g_mfs;
int g_steps = 0;

// Runs one line with the shared context and every job step; returns the output.  g_steps counts the steps.
std::string run(const char *line)
{
  g_out.clear();
  g_ctx.out = kOut;
  g_ctx.table = telnetshell::commands();
  g_ctx.data = &g_data;
  g_ctx.mfs = &g_mfs;
  char buf[telnetshell::kLineMax + 1];
  std::snprintf(buf, sizeof buf, "%s", line);
  telnetshell::dispatch(g_ctx, buf);
  g_steps = 0;
  while (telnetshell::job_active(g_ctx) && g_steps < 100000)
  {
    telnetshell::job_step(g_ctx);
    g_steps += 1;
  }
  return g_out;
}

// The full usage of `ipconfig` (Shell_ipconfig 0xe94f4..0xe9556).
const std::string kIpconfigUsage = "Usage: ipconfig [<device>] [<command>]\n"
                                   "  Commands:\n"
                                   "    init [<mac>]                            = Initialize ethernet device (once)\n"
                                   "    task [start <priority> <period> | stop] = Manage link status checking task\n"
                                   "    dns [add <ip> | del <ip>]               = Manage dns ip list\n"
                                   "    staticip <ip> <mask> [<gateway>]        = Bind with static ip\n"
                                   "    dhcp [<ip> <mask> [<gateway>]]          = Bind with dhcp [use <ip> & <mask> in "
                                   "case dhcp fails]\n"
                                   "    autoip [<ip> <mask> [<gateway>]]        = Obsolete, use staticip instead\n"
                                   "    unbind                                  = Unbind network interface\n"
                                   "  Parameters:\n"
                                   "    <device>   = Ethernet device number (default 0)\n"
                                   "    <mac>      = Ethernet MAC address\n"
                                   "    <priority> = Link status task MQX priority\n"
                                   "    <period>   = Link status task check period (ms)\n"
                                   "    <ip>       = IP address to use \n"
                                   "    <mask>     = Network mask to use \n"
                                   "    <gateway>  = Network gateway to use\n";

const std::string kReadUsage = "Usage: read <filename> <bytes> [<seek_mode>] [<offset>]\n"
                               "   <filename>   = filename to display\n"
                               "   <bytes>      = number of bytes to read\n"
                               "   <seek_mode>  = one of: begin, end or current\n"
                               "   <offset>     = seek offset\n";

// The a: header of config.txt (F-03) for the test CLU 100000002 = 0x05f5e102.
const std::string kConfigTxt = "00000000\r\n05f5e102\r\n";

// A connected Wi-Fi state with a DHCP lease.
telnetshell::NetInfo dhcp_net()
{
  telnetshell::NetInput in;
  in.wifi_off = false;
  in.uplink_up = true;
  in.mac = "24:0A:C4:12:34:56";
  in.ip = "192.168.1.50";
  in.mask = "255.255.255.0";
  in.gateway = "192.168.1.1";
  in.dns = "192.168.1.1";
  in.ip_mode = "dhcp";
  return telnetshell::make_net_info(in);
}

// Feeds `text` to the session as delivered characters; '\n' ends a line.
void type(telnetshell::Session &s, const std::string &text)
{
  for (const char c : text)
  {
    if (c == '\n')
    {
      s.on_line_end();
    }
    else
    {
      s.on_char(static_cast<std::uint8_t>(c));
    }
  }
}

// A TF-Bus module of the fake list with a module record address, an owner (class 2 when set) and its identity.
telnetshell::ModuleInfo module_info(std::uint32_t addr, std::uint32_t owner, std::uint32_t uaddr, std::uint8_t mclass,
                                    std::uint8_t mtype, std::uint8_t fw)
{
  telnetshell::ModuleInfo m;
  m.addr = addr;
  m.owner = owner;
  m.owner_type = owner != 0 ? 2 : 0;
  m.uaddr = uaddr;
  m.mclass = mclass;
  m.mtype = mtype;
  m.firmware = fw;
  return m;
}

// A 1-Wire sensor of the fake list (`<SN>:ff:28:03`) on hub `hub`.
telnetshell::ModuleInfo sensor_info(std::uint32_t addr, std::uint32_t owner, std::uint32_t uaddr, std::uint8_t index,
                                    std::uint32_t hub)
{
  telnetshell::ModuleInfo m = module_info(addr, owner, uaddr, 0xff, 0x28, 0x03);
  m.one_wire = true;
  m.sensor_type = 0x28;
  m.tfb_index = index;
  m.tfb_parent = hub;
  return m;
}

// Text of `n` bytes cycling through the printable characters.
std::string pattern_text(std::size_t n)
{
  std::string s;
  for (std::size_t i = 0; i < n; ++i)
  {
    s.push_back(static_cast<char>('A' + i % 26));
  }
  return s;
}

} // namespace

// Before each test: empty output, a fresh context and the default fake data.
void setUp()
{
  g_out.clear();
  g_ctx = telnetshell::Context{};
  g_mfs = telnetshell::MfsDirs{};
  g_data = FakeProvider{};
  g_data.files = {{Volume::A, "MAIN.LUA", std::string(226, 'x')},
                  {Volume::A, "CONFIG.TXT", kConfigTxt},
                  {Volume::A, "USER_SCRIPT.LUA", std::string(1000, 'y')},
                  {Volume::M, "DIAGNOSTIC_PACK.JSON", "{\"clu\":{\"sn\":100000002}}"}};
}

// After each test: nothing to release.
void tearDown() {}

// `cls` prints a form feed (Shell_cls 0xea6d8).
void test_cls_form_feed()
{
  TEST_ASSERT_EQUAL_STRING("\x0c", run("cls").c_str());
}

// `help cls` prints the CLU usage text.
void test_cls_usage()
{
  TEST_ASSERT_EQUAL_STRING("Usage: clear screen\n", run("help cls").c_str());
}

// `ver` and `version` print only "%s \n" of the CLU firmware version (no panel line).
void test_version_prints_versions()
{
  TEST_ASSERT_EQUAL_STRING("05.15.24-2635 \n", run("ver").c_str());
  TEST_ASSERT_EQUAL_STRING("05.15.24-2635 \n", run("VERSION").c_str());
}

// `help ver` prints the usage of Shell_version.
void test_version_usage()
{
  TEST_ASSERT_EQUAL_STRING("version: prints the current firmware version\n", run("help ver").c_str());
}

// `getsn` prints the serial number with "%d"; a number above 2^31 prints negative like the CLU.
void test_getsn_prints_serial()
{
  TEST_ASSERT_EQUAL_STRING("Aktualny Nr SN: 100000002\n", run("getsn").c_str());
  g_data.sn = 0x80000001u;
  TEST_ASSERT_EQUAL_STRING("Aktualny Nr SN: -2147483647\n", run("getsn").c_str());
}

// `help getsn` prints the CLU usage text.
void test_getsn_usage()
{
  TEST_ASSERT_EQUAL_STRING("Usage: Zwraca numer SN CLU\n", run("help getsn").c_str());
}

// `mem` with the numbers of the production capture (F-100): the flash error "0" glued to "\tSystem allocator:", the
// values "%d" (negative above 2^31) and the percentages in the 32-bit unsigned arithmetic of the CLU.
void test_mem_capture_numbers()
{
  g_data.mem_info.alloc_size = 45918912u;
  g_data.mem_info.alloc_max = static_cast<std::uint32_t>(-8);
  g_data.mem_info.alloc_used = static_cast<std::uint32_t>(-5880032);
  g_data.mem_info.flash_ok = true;
  g_data.mem_info.disk_free = 679936;
  TEST_ASSERT_EQUAL_STRING("0\tSystem allocator:\nAllocator size 45918912 B\nMax allocated: -8 B -> 93 %"
                           "\nCurrent usage: -5880032 B -> 80 %\n---------------------------------\n"
                           "\t FLASH disk:\nDisk free space: 679936 B\n---------------------------------\n",
                           run("mem").c_str());
}

// openClu-sized numbers: the percentages wrap like the CLU when x * 100 exceeds 32 bits (60000000 * 100 mod 2^32).
void test_mem_panel_numbers()
{
  g_data.mem_info.alloc_size = 8800000u;
  g_data.mem_info.alloc_max = 6600000u;
  g_data.mem_info.alloc_used = 2200000u;
  g_data.mem_info.flash_ok = true;
  g_data.mem_info.disk_free = 1048576;
  TEST_ASSERT_EQUAL_STRING("0\tSystem allocator:\nAllocator size 8800000 B\nMax allocated: 6600000 B -> 75 %"
                           "\nCurrent usage: 2200000 B -> 25 %\n---------------------------------\n"
                           "\t FLASH disk:\nDisk free space: 1048576 B\n---------------------------------\n",
                           run("mem").c_str());
  g_data.mem_info.alloc_size = 100000000u;
  g_data.mem_info.alloc_max = 60000000u;
  const std::string out = run("mem");
  TEST_ASSERT_EQUAL_STRING(
      "0\tSystem allocator:\n"
      "Allocator size 100000000 B\n"
      "Max allocated: 60000000 B -> 17 %\n"
      "Current usage: 2200000 B -> 2 %\n"
      "---------------------------------\n"
      "\t FLASH disk:\n"
      "Disk free space: 1048576 B\n"
      "---------------------------------\n",
      out.c_str());
}

// A failed flash test prints the error code and "SPI FLASH ERROR\n\r" and stops; a disk with no free space prints
// the error after the disk block.
void test_mem_flash_errors()
{
  g_data.mem_info.flash_ok = false;
  TEST_ASSERT_EQUAL_STRING("0SPI FLASH ERROR\n\r", run("mem").c_str());
  g_data.mem_info.flash_ok = true;
  g_data.mem_info.alloc_size = 1000;
  TEST_ASSERT_EQUAL_STRING("0\tSystem allocator:\nAllocator size 1000 B\nMax allocated: 0 B -> 0 %"
                           "\nCurrent usage: 0 B -> 0 %\n---------------------------------\n"
                           "\t FLASH disk:\nDisk free space: 0 B\n---------------------------------\n"
                           "SPI FLASH ERROR\n\r",
                           run("mem").c_str());
}

// `mem` creates the empty file a:\test (fopen "w", upper case in the store), truncating an existing one; when it
// cannot be written the free space reads 0 and the flash error follows.
void test_mem_test_file()
{
  g_data.mem_info.flash_ok = true;
  g_data.mem_info.alloc_size = 1000;
  g_data.mem_info.disk_free = 4096;
  g_data.files.push_back({Volume::A, "TEST", "old"});
  TEST_ASSERT_EQUAL_STRING(
      "0\tSystem allocator:\n"
      "Allocator size 1000 B\n"
      "Max allocated: 0 B -> 0 %\n"
      "Current usage: 0 B -> 0 %\n"
      "---------------------------------\n"
      "\t FLASH disk:\n"
      "Disk free space: 4096 B\n"
      "---------------------------------\n",
      run("mem").c_str());
  TEST_ASSERT_EQUAL_INT(1, g_data.creates);
  const int i = g_data.find(Volume::A, "TEST");
  TEST_ASSERT_TRUE(i >= 0);
  TEST_ASSERT_EQUAL_STRING("", g_data.files[static_cast<std::size_t>(i)].data.c_str());
  g_data.create_fails = true;
  const std::string out = run("mem");
  TEST_ASSERT_TRUE(out.find("Disk free space: 0 B\n---------------------------------\nSPI FLASH ERROR\n\r") !=
                   std::string::npos);
  g_data.mem_info.flash_ok = false;
  g_data.create_fails = false;
  run("mem");
  TEST_ASSERT_EQUAL_INT(2, g_data.creates);
}

// `help mem` prints the two puts lines of Shell_mem.
void test_mem_usage()
{
  TEST_ASSERT_EQUAL_STRING("Usage:\n\tmem - wyswietl pamiec uzywana przez poszczegolne moduly\n",
                           run("help mem").c_str());
}

// `netstat` prints nothing (Shell_netstat of the CLU 5.13.02); `help netstat` its usage.
void test_netstat_prints_nothing()
{
  TEST_ASSERT_EQUAL_STRING("", run("netstat").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage: netstat\n", run("help netstat").c_str());
}

// `ipconfig` and `ipconfig 0` print the status lines of Shell_ipconfig_status; the link status task is "stopped"
// until `ipconfig task start`, like on the production CLU.
void test_ipconfig_status()
{
  g_data.net_info = dhcp_net();
  const char *expected = "Eth#: 0\nLink: on\nBind: dhcp\nMAC : 24:0a:c4:12:34:56\nIP  : 192.168.1.50\n"
                         "MASK: 255.255.255.0\nGATE: 192.168.1.1\nDNS1: 192.168.1.1\nLink status task stopped\n";
  TEST_ASSERT_EQUAL_STRING(expected, run("ipconfig").c_str());
  TEST_ASSERT_EQUAL_STRING(expected, run("ipconfig 0").c_str());
}

// With Wi-Fi off the interface is in the init state: "not yet initialized".
void test_ipconfig_not_initialized()
{
  TEST_ASSERT_EQUAL_STRING("Ethernet device 0 not yet initialized.\n", run("ipconfig").c_str());
}

// A device number other than 0 prints the CLU error and the usage.
void test_ipconfig_wrong_device()
{
  TEST_ASSERT_EQUAL_STRING(("Wrong number of ethernet device (1)!\n" + kIpconfigUsage).c_str(),
                           run("ipconfig 1").c_str());
}

// An unknown subcommand gets "Unknown ipconfig command!" and the usage, also after "0".
void test_ipconfig_unknown_subcommand()
{
  g_data.net_info = dhcp_net();
  const std::string expected = "Unknown ipconfig command!\n" + kIpconfigUsage;
  TEST_ASSERT_EQUAL_STRING(expected.c_str(), run("ipconfig foo").c_str());
  TEST_ASSERT_EQUAL_STRING(expected.c_str(), run("ipconfig 0 Dhcp").c_str());
}

// `ipconfig staticip`: the argument errors of Shell_ipconfig_staticip in its order (each with the usage), the
// optional gateway (0 when missing), the CLU parser quirk (too few dots give 0.0.0.0), a refusal, the success text.
void test_ipconfig_staticip()
{
  g_data.net_info = dhcp_net();
  const std::string u = kIpconfigUsage;
  TEST_ASSERT_EQUAL_STRING(("Error in static ip command, missing ip address parameter!\n" + u).c_str(),
                           run("ipconfig staticip").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error in static ip command, invalid ip address!\n" + u).c_str(),
                           run("ipconfig staticip 10.0.0.x 255.0.0.0").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error in static ip command, missing mask parameter!\n" + u).c_str(),
                           run("ipconfig staticip 10.0.0.2").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error in static ip command, invalid mask!\n" + u).c_str(),
                           run("ipconfig staticip 10.0.0.2 255.0.0.256").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error in static ip command, invalid gateway!\n" + u).c_str(),
                           run("ipconfig staticip 10.0.0.2 255.0.0.0 g").c_str());
  TEST_ASSERT_EQUAL_STRING("", g_data.bound.c_str());
  TEST_ASSERT_EQUAL_STRING("Static ip bind successful.\n", run("ipconfig staticip 10.0.0.2 255.0.0.0").c_str());
  TEST_ASSERT_EQUAL_STRING("static 0 0a000002 ff000000 00000000", g_data.bound.c_str());
  TEST_ASSERT_EQUAL_STRING("Static ip bind successful.\n",
                           run("ipconfig 0 staticip 10.0.0.2 255.0.0.0 10.0.0.1").c_str());
  TEST_ASSERT_EQUAL_STRING("static 0 0a000002 ff000000 0a000001", g_data.bound.c_str());
  TEST_ASSERT_EQUAL_STRING("Static ip bind successful.\n", run("ipconfig staticip 1.2.3 255.0.0.0").c_str());
  TEST_ASSERT_EQUAL_STRING("static 0 00000000 ff000000 00000000", g_data.bound.c_str());
}

// `ipconfig staticip` waits for the network side and prints the text after it; a busy ipcfg lock gives 0x1d01 at
// once, a refused address 0x1d04, an interface that is not initialised 0x1d03 (each with the usage).
void test_ipconfig_staticip_results()
{
  g_data.net_info = dhcp_net();
  const std::string u = kIpconfigUsage;
  g_data.polls = {telnetshell::BindProgress::Running, telnetshell::BindProgress::Running};
  TEST_ASSERT_EQUAL_STRING("Static ip bind successful.\n", run("ipconfig staticip 10.0.0.2 255.0.0.0").c_str());
  TEST_ASSERT_EQUAL_size_t(3, g_data.polls_made);
  g_data.busy_refusals = 1;
  TEST_ASSERT_EQUAL_STRING(("Error during static ip bind 00001d01!\n" + u).c_str(),
                           run("ipconfig staticip 10.0.0.2 255.0.0.0").c_str());
  TEST_ASSERT_EQUAL_INT(1, g_data.bind_starts);
  g_data.polls = {telnetshell::BindProgress::Failed};
  g_data.polls_made = 0;
  TEST_ASSERT_EQUAL_STRING(("Error during static ip bind 00001d04!\n" + u).c_str(),
                           run("ipconfig staticip 10.0.0.2 255.0.0.0").c_str());
  g_data.net_info = telnetshell::NetInfo{};
  TEST_ASSERT_EQUAL_STRING(("Error during static ip bind 00001d03!\n" + u).c_str(),
                           run("ipconfig staticip 10.0.0.2 255.0.0.0").c_str());
  TEST_ASSERT_EQUAL_INT(2, g_data.bind_starts);
}

// `ipconfig dhcp`: alone and with "noauto" it binds; a fallback address needs address, mask and gateway (the
// gateway errors of Shell_ipconfig_dhcp, one without "in"); a refusal prints the bind error.
void test_ipconfig_dhcp()
{
  g_data.net_info = dhcp_net();
  const std::string u = kIpconfigUsage;
  TEST_ASSERT_EQUAL_STRING("Bind via dhcp successful.\n", run("ipconfig dhcp").c_str());
  TEST_ASSERT_EQUAL_STRING("dhcp 0 00000000 00000000 00000000", g_data.bound.c_str());
  TEST_ASSERT_EQUAL_STRING("Bind via dhcp successful.\n", run("ipconfig dhcp noauto").c_str());
  TEST_ASSERT_EQUAL_STRING("dhcp 0 00000000 00000000 00000000", g_data.bound.c_str());
  TEST_ASSERT_EQUAL_STRING(("Error in dhcp command, invalid ip address!\n" + u).c_str(),
                           run("ipconfig dhcp x").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error in dhcp command, missing mask parameter!\n" + u).c_str(),
                           run("ipconfig dhcp 10.0.0.2").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error in dhcp command, invalid mask!\n" + u).c_str(),
                           run("ipconfig dhcp 10.0.0.2 m").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error in dhcp command, missing gateway parameter!\n" + u).c_str(),
                           run("ipconfig dhcp 10.0.0.2 255.0.0.0").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error dhcp command, invalid gateway!\n" + u).c_str(),
                           run("ipconfig dhcp 10.0.0.2 255.0.0.0 g").c_str());
  TEST_ASSERT_EQUAL_INT(2, g_data.bind_starts);
  TEST_ASSERT_EQUAL_STRING("Bind via dhcp successful.\n", run("ipconfig dhcp 10.0.0.2 255.0.0.0 10.0.0.1").c_str());
  TEST_ASSERT_EQUAL_STRING("dhcp 1 0a000002 ff000000 0a000001", g_data.bound.c_str());
}

// `ipconfig dhcp` waits for the lease without a limit of its own (every step one check, nothing printed meanwhile),
// waits for a busy ipcfg lock instead of failing, gives 0x1d04 when the DHCP client fails without a fallback, and
// 0x1d03 when the interface is not initialised before or during the wait.
void test_ipconfig_dhcp_wait()
{
  g_data.net_info = dhcp_net();
  const std::string u = kIpconfigUsage;
  g_data.polls.assign(500, telnetshell::BindProgress::Running);
  TEST_ASSERT_EQUAL_STRING("Bind via dhcp successful.\n", run("ipconfig dhcp").c_str());
  TEST_ASSERT_EQUAL_size_t(501, g_data.polls_made);
  g_data.polls.clear();
  g_data.polls_made = 0;
  g_data.busy_refusals = 3;
  TEST_ASSERT_EQUAL_STRING("Bind via dhcp successful.\n", run("ipconfig dhcp noauto").c_str());
  TEST_ASSERT_EQUAL_INT(2, g_data.bind_starts);
  TEST_ASSERT_EQUAL_INT(0, g_data.busy_refusals);
  g_data.polls = {telnetshell::BindProgress::Running, telnetshell::BindProgress::Failed};
  g_data.polls_made = 0;
  TEST_ASSERT_EQUAL_STRING(("Error during dhcp bind 00001d04!\n" + u).c_str(), run("ipconfig dhcp").c_str());
  g_data.polls.assign(10, telnetshell::BindProgress::Running);
  g_data.polls_made = 0;
  g_data.init_after_polls = 2;
  TEST_ASSERT_EQUAL_STRING(("Error during dhcp bind 00001d03!\n" + u).c_str(), run("ipconfig dhcp").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error during dhcp bind 00001d03!\n" + u).c_str(), run("ipconfig dhcp").c_str());
  TEST_ASSERT_EQUAL_INT(4, g_data.bind_starts);
}

// The text of a waiting `ipconfig dhcp` comes after the steps and the prompt only after it (CLU order: the result,
// then the prompt when Shell_ipconfig returns).
void test_ipconfig_dhcp_job_steps()
{
  g_data.net_info = dhcp_net();
  g_data.polls = {telnetshell::BindProgress::Running, telnetshell::BindProgress::Running};
  g_out.clear();
  g_ctx.out = kOut;
  g_ctx.table = telnetshell::commands();
  g_ctx.data = &g_data;
  char line[] = "ipconfig dhcp";
  telnetshell::dispatch(g_ctx, line);
  TEST_ASSERT_TRUE(telnetshell::job_active(g_ctx));
  TEST_ASSERT_EQUAL_STRING("", g_out.c_str());
  telnetshell::job_step(g_ctx);
  telnetshell::job_step(g_ctx);
  TEST_ASSERT_EQUAL_STRING("", g_out.c_str());
  telnetshell::job_step(g_ctx);
  TEST_ASSERT_FALSE(telnetshell::job_active(g_ctx));
  TEST_ASSERT_EQUAL_STRING("Bind via dhcp successful.\n", g_out.c_str());
  // A closed session leaves the binding to the network side.
  g_data.polls = {telnetshell::BindProgress::Running};
  g_data.polls_made = 0;
  telnetshell::dispatch(g_ctx, line);
  telnetshell::job_abort(g_ctx);
  TEST_ASSERT_FALSE(telnetshell::job_active(g_ctx));
}

// `ipconfig unbind`: "Unbind successful." after the network side; busy 0x1d01, not initialised 0x1d03, refused
// 0x1d04 (each with the usage).
void test_ipconfig_unbind()
{
  g_data.net_info = dhcp_net();
  const std::string u = kIpconfigUsage;
  TEST_ASSERT_EQUAL_STRING("Unbind successful.\n", run("ipconfig unbind").c_str());
  TEST_ASSERT_EQUAL_STRING("unbind 0 00000000 00000000 00000000", g_data.bound.c_str());
  g_data.busy_refusals = 1;
  TEST_ASSERT_EQUAL_STRING(("Error during unbind 00001d01!\n" + u).c_str(), run("ipconfig unbind").c_str());
  g_data.polls = {telnetshell::BindProgress::Failed};
  g_data.polls_made = 0;
  TEST_ASSERT_EQUAL_STRING(("Error during unbind 00001d04!\n" + u).c_str(), run("ipconfig unbind").c_str());
  g_data.net_info = telnetshell::NetInfo{};
  TEST_ASSERT_EQUAL_STRING(("Error during unbind 00001d03!\n" + u).c_str(), run("ipconfig unbind").c_str());
}

// `ipconfig dns`: the list of the one DNS server, add (replaces), del (only the same address), the errors; before
// the interface is initialised add and del fail.
void test_ipconfig_dns()
{
  g_data.net_info = dhcp_net();
  const std::string u = kIpconfigUsage;
  TEST_ASSERT_EQUAL_STRING("1: 192.168.1.1\n", run("ipconfig dns").c_str());
  TEST_ASSERT_EQUAL_STRING("Add dns ip successful.\n", run("ipconfig dns add 8.8.8.8").c_str());
  TEST_ASSERT_EQUAL_UINT32(0x08080808u, g_data.dns_written);
  TEST_ASSERT_EQUAL_STRING(("Del dns ip failed!\n" + u).c_str(), run("ipconfig dns del 1.1.1.1").c_str());
  TEST_ASSERT_EQUAL_STRING("Del dns ip successful.\n", run("ipconfig dns del 8.8.8.8").c_str());
  TEST_ASSERT_EQUAL_UINT32(0u, g_data.dns_written);
  TEST_ASSERT_EQUAL_STRING("", run("ipconfig dns").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error in dns command, missing ip parameter!\n" + u).c_str(),
                           run("ipconfig dns add").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error in dns command, invalid ip address!\n" + u).c_str(),
                           run("ipconfig dns del 1.x").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error in dns command, unknown parameter!\n" + u).c_str(),
                           run("ipconfig dns set 1.1.1.1").c_str());
  g_data.net_info = telnetshell::NetInfo{};
  TEST_ASSERT_EQUAL_STRING(("Add dns ip failed!\n" + u).c_str(), run("ipconfig dns add 8.8.8.8").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("ipconfig dns").c_str());
}

// `ipconfig task`: the state line, start with priority and period (the period error names the priority, like the
// CLU), a second start fails, stop, an unknown word; the status shows the task state.
void test_ipconfig_task()
{
  g_data.net_info = dhcp_net();
  const std::string u = kIpconfigUsage;
  TEST_ASSERT_EQUAL_STRING("Link status task stopped\n", run("ipconfig task").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error in task command, missing priority parameter!\n" + u).c_str(),
                           run("ipconfig task start").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error in task command, invalid priority parameter!\n" + u).c_str(),
                           run("ipconfig task start p 1000").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error in task command, missing period parameter!\n" + u).c_str(),
                           run("ipconfig task start 9").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error in task command, invalid priority parameter!\n" + u).c_str(),
                           run("ipconfig task start 9 t").c_str());
  TEST_ASSERT_EQUAL_STRING("Link status task running\n", run("ipconfig task start 9 1000").c_str());
  TEST_ASSERT_EQUAL_STRING(
      "Eth#: 0\n"
      "Link: on\n"
      "Bind: dhcp\n"
      "MAC : 24:0a:c4:12:34:56\n"
      "IP  : 192.168.1.50\n"
      "MASK: 255.255.255.0\n"
      "GATE: 192.168.1.1\n"
      "DNS1: 192.168.1.1\n"
      "Link status task running\n",
      run("ipconfig").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error in task command, create failed!\n" + u).c_str(),
                           run("ipconfig task start 9 1000").c_str());
  TEST_ASSERT_EQUAL_STRING("Link status task stopped\n", run("ipconfig task stop").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error in task command, invalid parameter!\n" + u).c_str(),
                           run("ipconfig task go").c_str());
}

// `ipconfig init` (bad MAC or the already initialised interface), `autoip` (text without a line end, no usage),
// `phyinfo` (no PHY, no usage).
void test_ipconfig_other_subcommands()
{
  g_data.net_info = dhcp_net();
  const std::string u = kIpconfigUsage;
  TEST_ASSERT_EQUAL_STRING(("Error init ethernet device 0, invalid MAC address!\n" + u).c_str(),
                           run("ipconfig init 24-0a-c4-12-34-56").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error init ethernet device 0, interface error 0000a419!\n" + u).c_str(),
                           run("ipconfig init").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error init ethernet device 0, interface error 0000a419!\n" + u).c_str(),
                           run("ipconfig init 24:0a:c4:12:34:56").c_str());
  TEST_ASSERT_EQUAL_STRING("This command has been removed, please use ipconfig staticip commnad instead",
                           run("ipconfig autoip 1.2.3.4 255.0.0.0").c_str());
  TEST_ASSERT_EQUAL_STRING("Error reading phy registers!\n", run("ipconfig phyinfo").c_str());
}

// `ipconfig phyinfo` on a W5500 board (Z-858, I-3): the CLU header and one CLU-format line with the PHYCFGR offset
// 46 and its value (0xbf: link up, 100 full, all capable), never the clause-22 registers even when they would read.
void test_ipconfig_phyinfo_w5500()
{
  g_data.phy_ok = true;
  g_data.phycfg = 0xbf;
  g_data.phycfg_ok = true;
  TEST_ASSERT_EQUAL_STRING("Phy registers.\nRegister 46 (0xbf) = 0x0000\n", run("ipconfig phyinfo").c_str());
  g_data.phycfg = 0x00;
  TEST_ASSERT_EQUAL_STRING("Phy registers.\nRegister 46 (0x00) = 0x0000\n", run("ipconfig 0 phyinfo").c_str());
}

// `ipconfig phyinfo` on a W5500 board before PHYCFGR was ever read (no clause-22 registers either): the CLU read
// error (Z-858).
void test_ipconfig_phyinfo_w5500_unread()
{
  TEST_ASSERT_EQUAL_STRING("Error reading phy registers!\n", run("ipconfig phyinfo").c_str());
}

// `ipconfig phyinfo` on an Ethernet board: the header and 32 lines from a LAN8720 register fixture (BMCR 0x3100,
// BMSR 0x782d, PHYID 0x0007 / 0xc0f1, register 31 0x1058); the value in the second field, the third (the CLU's
// uninitialised word, B-7) 0x0000; success code (no usage).  `ipconfig 0 phyinfo` names the device explicitly.
void test_ipconfig_phyinfo_ethernet()
{
  g_data.net_info = dhcp_net();
  g_data.phy_ok = true;
  g_data.phy[0] = 0x3100;
  g_data.phy[1] = 0x782d;
  g_data.phy[2] = 0x0007;
  g_data.phy[3] = 0xc0f1;
  g_data.phy[31] = 0x1058;
  std::string want = "Phy registers.\n";
  for (int i = 0; i < 32; ++i)
  {
    char line[48];
    std::snprintf(line, sizeof line, "Register %2d (0x%02x) = 0x0000\n", i, static_cast<unsigned>(g_data.phy[i]));
    want += line;
  }
  const std::string out = run("ipconfig phyinfo");
  TEST_ASSERT_EQUAL_STRING(want.c_str(), out.c_str());
  TEST_ASSERT_NOT_NULL(std::strstr(out.c_str(), "Register  0 (0x3100) = 0x0000\n"));
  TEST_ASSERT_NOT_NULL(std::strstr(out.c_str(), "Register  4 (0x00) = 0x0000\n"));
  TEST_ASSERT_NOT_NULL(std::strstr(out.c_str(), "Register 31 (0x1058) = 0x0000\n"));
  TEST_ASSERT_EQUAL_STRING(want.c_str(), run("ipconfig 0 phyinfo").c_str());
}

// Shell_parse_ip_address: a full address, the 0.0.0.0 quirk (too few or too many dots, more than 16 characters), a
// failed character, a part above 255.
void test_clu_parse_ip()
{
  std::uint32_t ip = 7;
  TEST_ASSERT_TRUE(telnetshell::clu_parse_ip("192.168.1.50", ip));
  TEST_ASSERT_EQUAL_HEX32(0xc0a80132u, ip);
  TEST_ASSERT_TRUE(telnetshell::clu_parse_ip("1.2.3", ip));
  TEST_ASSERT_EQUAL_HEX32(0u, ip);
  ip = 7;
  TEST_ASSERT_TRUE(telnetshell::clu_parse_ip("1.2.3.4.5", ip));
  TEST_ASSERT_EQUAL_HEX32(0u, ip);
  ip = 7;
  TEST_ASSERT_TRUE(telnetshell::clu_parse_ip("001.002.003.0004", ip));
  TEST_ASSERT_EQUAL_HEX32(0x01020304u, ip);
  TEST_ASSERT_TRUE(telnetshell::clu_parse_ip("001.002.003.00004", ip));
  TEST_ASSERT_EQUAL_HEX32(0u, ip);
  TEST_ASSERT_TRUE(telnetshell::clu_parse_ip("", ip));
  TEST_ASSERT_FALSE(telnetshell::clu_parse_ip("1.2.3.x", ip));
  TEST_ASSERT_FALSE(telnetshell::clu_parse_ip("1.2.3.256", ip));
  TEST_ASSERT_TRUE(telnetshell::clu_parse_ip("1.2.3.255", ip));
}

// Shell_parse_enet_address: 17 characters, ':' only.
void test_clu_parse_mac()
{
  std::uint8_t mac[6] = {};
  TEST_ASSERT_TRUE(telnetshell::clu_parse_mac("24:0A:c4:12:34:56", mac));
  TEST_ASSERT_EQUAL_HEX8(0x0a, mac[1]);
  TEST_ASSERT_EQUAL_HEX8(0x56, mac[5]);
  TEST_ASSERT_FALSE(telnetshell::clu_parse_mac("24-0a-c4-12-34-56", mac));
  TEST_ASSERT_FALSE(telnetshell::clu_parse_mac("24:0a:c4:12:34:5", mac));
  TEST_ASSERT_FALSE(telnetshell::clu_parse_mac("24:0a:c4:12:34:5g", mac));
}

// Wi-Fi off -> init; not connected (also the AP alone) -> unbound, link off, zero addresses, MAC kept.
void test_net_info_not_connected()
{
  telnetshell::NetInput in;
  TEST_ASSERT_TRUE(telnetshell::make_net_info(in).bind == telnetshell::BindState::Init);
  in.wifi_off = false;
  in.mac = "24:0a:c4:12:34:56";
  in.ip = "192.168.4.1";
  const telnetshell::NetInfo n = telnetshell::make_net_info(in);
  TEST_ASSERT_TRUE(n.bind == telnetshell::BindState::Unbound);
  TEST_ASSERT_FALSE(n.link);
  TEST_ASSERT_EQUAL_UINT32(0, n.ip);
  TEST_ASSERT_EQUAL_UINT8(0x56, n.mac[5]);
}

// Connected: "dhcp" for the mode dhcp and for grenton without an OM address; "staticip" for static and grenton
// with an OM address.
void test_net_info_bind_modes()
{
  telnetshell::NetInput in;
  in.wifi_off = false;
  in.uplink_up = true;
  in.ip_mode = "dhcp";
  TEST_ASSERT_TRUE(telnetshell::make_net_info(in).bind == telnetshell::BindState::Dhcp);
  in.ip_mode = "clu";
  TEST_ASSERT_TRUE(telnetshell::make_net_info(in).bind == telnetshell::BindState::Dhcp);
  in.om_ip_set = true;
  TEST_ASSERT_TRUE(telnetshell::make_net_info(in).bind == telnetshell::BindState::StaticIp);
  in.ip_mode = "static";
  in.om_ip_set = false;
  TEST_ASSERT_TRUE(telnetshell::make_net_info(in).bind == telnetshell::BindState::StaticIp);
  TEST_ASSERT_EQUAL_STRING("staticip", telnetshell::bind_name(telnetshell::BindState::StaticIp));
  TEST_ASSERT_EQUAL_STRING("unbound", telnetshell::bind_name(telnetshell::BindState::Unbound));
  TEST_ASSERT_EQUAL_STRING("dhcpnoauto", telnetshell::bind_name(telnetshell::BindState::DhcpNoAuto));
  TEST_ASSERT_EQUAL_STRING("dhcp", telnetshell::bind_name(telnetshell::BindState::Dhcp));
}

// A binding of `ipconfig` wins over the address mode until a restart: staticip, dhcpnoauto, dhcp; unbound keeps the
// link but no addresses (also while `dhcp` waits); Wi-Fi off stays init.
void test_net_info_override()
{
  telnetshell::NetInput in;
  in.wifi_off = false;
  in.uplink_up = true;
  in.ip_mode = "dhcp";
  in.ip = "10.0.0.2";
  in.mask = "255.0.0.0";
  in.gateway = "10.0.0.1";
  in.dns = "10.0.0.1";
  in.override_kind = telnetshell::NetOverride::StaticIp;
  TEST_ASSERT_TRUE(telnetshell::make_net_info(in).bind == telnetshell::BindState::StaticIp);
  in.ip_mode = "static";
  in.override_kind = telnetshell::NetOverride::DhcpNoAuto;
  TEST_ASSERT_TRUE(telnetshell::make_net_info(in).bind == telnetshell::BindState::DhcpNoAuto);
  in.override_kind = telnetshell::NetOverride::Dhcp;
  const telnetshell::NetInfo dhcp = telnetshell::make_net_info(in);
  TEST_ASSERT_TRUE(dhcp.bind == telnetshell::BindState::Dhcp);
  TEST_ASSERT_EQUAL_UINT32(0x0a000002u, dhcp.ip);
  in.override_kind = telnetshell::NetOverride::Unbound;
  const telnetshell::NetInfo unbound = telnetshell::make_net_info(in);
  TEST_ASSERT_TRUE(unbound.bind == telnetshell::BindState::Unbound);
  TEST_ASSERT_TRUE(unbound.link);
  TEST_ASSERT_EQUAL_UINT32(0u, unbound.ip);
  TEST_ASSERT_EQUAL_UINT32(0u, unbound.gateway);
  TEST_ASSERT_EQUAL_UINT32(0u, unbound.dns);
  in.uplink_up = false;
  TEST_ASSERT_FALSE(telnetshell::make_net_info(in).link);
  in.override_kind = telnetshell::NetOverride::StaticIp;
  TEST_ASSERT_TRUE(telnetshell::make_net_info(in).bind == telnetshell::BindState::Unbound);
  in.wifi_off = true;
  TEST_ASSERT_TRUE(telnetshell::make_net_info(in).bind == telnetshell::BindState::Init);
}

// The status of a `dhcp` binding with a fallback address prints "Bind: dhcp", without one "Bind: dhcpnoauto".
void test_ipconfig_status_override()
{
  telnetshell::NetInput in;
  in.wifi_off = false;
  in.uplink_up = true;
  in.mac = "24:0A:C4:12:34:56";
  in.ip = "192.168.1.50";
  in.ip_mode = "static";
  in.override_kind = telnetshell::NetOverride::DhcpNoAuto;
  g_data.net_info = telnetshell::make_net_info(in);
  TEST_ASSERT_EQUAL_STRING(
      "Eth#: 0\n"
      "Link: on\n"
      "Bind: dhcpnoauto\n"
      "MAC : 24:0a:c4:12:34:56\n"
      "IP  : 192.168.1.50\n"
      "MASK: 0.0.0.0\n"
      "GATE: 0.0.0.0\n"
      "DNS1: 0.0.0.0\n"
      "Link status task stopped\n",
      run("ipconfig").c_str());
  in.override_kind = telnetshell::NetOverride::Unbound;
  g_data.net_info = telnetshell::make_net_info(in);
  TEST_ASSERT_EQUAL_STRING(
      "Eth#: 0\n"
      "Link: on\n"
      "Bind: unbound\n"
      "MAC : 24:0a:c4:12:34:56\n"
      "IP  : 0.0.0.0\n"
      "MASK: 0.0.0.0\n"
      "GATE: 0.0.0.0\n"
      "DNS1: 0.0.0.0\n"
      "Link status task stopped\n",
      run("ipconfig").c_str());
}

// IPv4 parsing at the octet limits and with wrong shapes.
void test_parse_ipv4_limits()
{
  std::uint32_t v = 1;
  TEST_ASSERT_TRUE(telnetshell::parse_ipv4("255.255.255.255", v));
  TEST_ASSERT_EQUAL_HEX32(0xffffffffu, v);
  TEST_ASSERT_TRUE(telnetshell::parse_ipv4("0.0.0.0", v));
  TEST_ASSERT_EQUAL_HEX32(0, v);
  TEST_ASSERT_FALSE(telnetshell::parse_ipv4("256.0.0.1", v));
  TEST_ASSERT_FALSE(telnetshell::parse_ipv4("1.2.3", v));
  TEST_ASSERT_FALSE(telnetshell::parse_ipv4("1.2.3.4.5", v));
  TEST_ASSERT_FALSE(telnetshell::parse_ipv4("0001.2.3.4", v));
  TEST_ASSERT_FALSE(telnetshell::parse_ipv4("", v));
  TEST_ASSERT_FALSE(telnetshell::parse_ipv4(nullptr, v));
}

// MAC parsing: 17 characters with ':' or '-'; anything else gives zeros.
void test_parse_mac()
{
  std::uint8_t mac[6] = {};
  TEST_ASSERT_TRUE(telnetshell::parse_mac("24-0A-c4-12-34-FF", mac));
  TEST_ASSERT_EQUAL_UINT8(0x24, mac[0]);
  TEST_ASSERT_EQUAL_UINT8(0xff, mac[5]);
  TEST_ASSERT_FALSE(telnetshell::parse_mac("24:0a:c4:12:34", mac));
  TEST_ASSERT_EQUAL_UINT8(0, mac[0]);
  TEST_ASSERT_FALSE(telnetshell::parse_mac("24:0a:c4:12:34:5g", mac));
}

// `lsmod` lists the modules that have a Lua object, in the order om.lua created them (the pool index of
// TFBus_CreateModule / OneWire_CreateModule), numbered 0, 1, ... per pool; a module without an object has no pool
// entry; items are numbered in slot order.
void test_lsmod_lists_modules()
{
  telnetshell::ModuleInfo first = module_info(0x700f9744u, 0x701e2ac8u, 0x13ab7548u, 0x1e, 0x02, 0x02);
  first.owner_slot = 5;
  telnetshell::ModuleInfo sensor = sensor_info(0x7005bedcu, 0x701e36a8u, 0x035f8451u, 0, 0x700f9c4cu);
  sensor.owner_slot = 9;
  telnetshell::ModuleInfo later = module_info(0x700f9e00u, 0x701e1000u, 0x2001f8d2u, 0x37, 0x02, 0x01);
  later.owner_slot = 1;
  g_data.modules = {first, sensor, module_info(0x700f9c4cu, 0, 0x05f5e106u, 0x37, 0x02, 0x01), later};
  g_data.items = {{true, {0x700fac38u, 0x701ebd50u, 0x04, 0x01, 0x700f9744u, 0x00}},
                  {false, {}},
                  {true, {0x700fadc4u, 0x701f1838u, 0x03, 0x00, 0x700f9744u, 0x07}},
                  {true, {0x700faee4u, 0x701f21b8u, 0x0c, 0x08, 0x700f9744u, 0x00}}};
  TEST_ASSERT_EQUAL_STRING(
      "TFBus modules:\n"
      "(0) @700f9e00: luac_type 0b, owner 701e1000 (type: 02) mclass: 37, mtype: 02, firmware: 01, uaddr: 2001f8d2\n"
      "(1) @700f9744: luac_type 0b, owner 701e2ac8 (type: 02) mclass: 1e, mtype: 02, firmware: 02, uaddr: 13ab7548\n"
      "TFBus items:\n"
      "(0) @700fac38: luac_type 01, owner 701ebd50 (type: 04) lua_type 01, parent_module 700f9744, index 00\n"
      "(1) @700fadc4: luac_type 01, owner 701f1838 (type: 03) lua_type 00, parent_module 700f9744, index 07\n"
      "(2) @700faee4: luac_type 01, owner 701f21b8 (type: 0c) lua_type 08, parent_module 700f9744, index 00\n"
      "1wire modules:\n"
      "(0) @7005bedc: luac_type 0d, owner 701e36a8 (type: 02) mclass: ff, mtype: 28, firmware: 03, uaddr: 035f8451,\n"
      "\t\tsensor type: 28, tfb_index: 002, parent_module: 7005bedc, tfb_parent: 700f9c4c\n",
      run("lsmod").c_str());
}

// The item table of the constructor switch: DIN 3 -> 00, DOUT 4 -> 01, analog in 12 (PowerSupplyVoltage) -> 08 with
// the element number as index; a sensor class passes its class as the index; timers, 1-Wire sensors and Z-Wave
// classes are no items.
void test_tfbus_item_table()
{
  std::uint8_t type = 0xee;
  std::uint8_t index = 0xee;
  TEST_ASSERT_TRUE(telnetshell::tfbus_item(3, 5, type, index));
  TEST_ASSERT_EQUAL_UINT8(0x00, type);
  TEST_ASSERT_EQUAL_UINT8(5, index);
  TEST_ASSERT_TRUE(telnetshell::tfbus_item(4, 7, type, index));
  TEST_ASSERT_EQUAL_UINT8(0x01, type);
  TEST_ASSERT_TRUE(telnetshell::tfbus_item(12, 0, type, index));
  TEST_ASSERT_EQUAL_UINT8(0x08, type);
  TEST_ASSERT_TRUE(telnetshell::tfbus_item(0x22, 1, type, index));
  TEST_ASSERT_EQUAL_UINT8(0x14, type);
  TEST_ASSERT_EQUAL_UINT8(0x22, index);
  TEST_ASSERT_TRUE(telnetshell::tfbus_item(0x2d, 2, type, index));
  TEST_ASSERT_EQUAL_UINT8(0x02, type);
  const int none[] = {0, 1, 2, 6, 0x0e, 0x17, 0x19, 0x20, 0x2c, 0x33, 0x47, 0x48};
  for (const int c : none)
  {
    TEST_ASSERT_FALSE(telnetshell::tfbus_item(c, 0, type, index));
  }
}

// An empty module list prints the three headers only.
void test_lsmod_empty()
{
  TEST_ASSERT_EQUAL_STRING("TFBus modules:\nTFBus items:\n1wire modules:\n", run("lsmod").c_str());
}

// `help lsmod` prints the two puts lines of Shell_lsmod.
void test_lsmod_usage()
{
  TEST_ASSERT_EQUAL_STRING("Usage:\n\tlsmod - wyswietl liste zarejestrowanych modulow\n", run("help lsmod").c_str());
}

// `diagnostic_pack` prints "\n %s \n" of a JSON built for the command (not the file m:DIAGNOSTIC_PACK.JSON, which
// may be missing or renamed) and closes it.
void test_diagnostic_pack_prints_file()
{
  g_data.files.clear();
  TEST_ASSERT_EQUAL_STRING("\n {\"clu\":{\"sn\":100000002}} \n", run("diagnostic_pack").c_str());
  TEST_ASSERT_EQUAL_INT(1, g_data.opens);
  TEST_ASSERT_EQUAL_INT(1, g_data.closes);
}

// When the JSON cannot be built the text between the spaces is empty; `help diagnostic_pack` prints the usage.
void test_diagnostic_pack_missing_and_usage()
{
  g_data.pack_ok = false;
  TEST_ASSERT_EQUAL_STRING("\n  \n", run("diagnostic_pack").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage: diagnostic_pack\n", run("help diagnostic_pack").c_str());
}

// _io_get_dev_for_path: a device only with a separator after the ':' and no space before it; a long name is cut.
void test_split_device()
{
  char dev[telnetshell::kDeviceMax + 1];
  const char *rest = nullptr;
  TEST_ASSERT_TRUE(telnetshell::split_device("m:\\X.LUA", dev, sizeof dev, rest));
  TEST_ASSERT_EQUAL_STRING("m:", dev);
  TEST_ASSERT_EQUAL_STRING("\\X.LUA", rest);
  TEST_ASSERT_TRUE(telnetshell::split_device("a:/SUB", dev, sizeof dev, rest));
  TEST_ASSERT_EQUAL_STRING("a:", dev);
  TEST_ASSERT_FALSE(telnetshell::split_device("X.LUA", dev, sizeof dev, rest));
  TEST_ASSERT_EQUAL_STRING("", dev);
  TEST_ASSERT_EQUAL_STRING("X.LUA", rest);
  TEST_ASSERT_FALSE(telnetshell::split_device("m:", dev, sizeof dev, rest));
  TEST_ASSERT_EQUAL_STRING("m:", rest);
  TEST_ASSERT_FALSE(telnetshell::split_device("m:X.LUA", dev, sizeof dev, rest));
  TEST_ASSERT_FALSE(telnetshell::split_device("my m:\\X", dev, sizeof dev, rest));
  TEST_ASSERT_TRUE(telnetshell::split_device("longdevice:\\", dev, sizeof dev, rest));
  TEST_ASSERT_EQUAL_STRING("longdev", dev);
  TEST_ASSERT_EQUAL_STRING("X", telnetshell::strip_device("m:X"));
  TEST_ASSERT_EQUAL_STRING("\\*.*", telnetshell::strip_device("x:\\*.*"));
  TEST_ASSERT_EQUAL_STRING("*.*", telnetshell::strip_device("*.*"));
}

// _io_rel2abs: separators, components starting with '.' skipped, ".." (also "..x") removes one and fails at the root,
// a leading separator starts at the root, the size limit.
void test_rel_to_abs()
{
  char out[telnetshell::kPathMax + 1];
  TEST_ASSERT_TRUE(telnetshell::rel_to_abs("\\", "SUB/X", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("\\SUB\\X", out);
  TEST_ASSERT_TRUE(telnetshell::rel_to_abs("\\A\\B", "..", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("\\A", out);
  TEST_ASSERT_TRUE(telnetshell::rel_to_abs("\\A\\B", "..x\\C", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("\\A\\C", out);
  TEST_ASSERT_TRUE(telnetshell::rel_to_abs("\\A", "\\.", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("\\", out);
  TEST_ASSERT_TRUE(telnetshell::rel_to_abs("\\A", ".hidden\\X", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("\\A\\X", out);
  TEST_ASSERT_TRUE(telnetshell::rel_to_abs("\\A", "..", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("\\", out);
  TEST_ASSERT_FALSE(telnetshell::rel_to_abs("\\", "..", out, sizeof out));
  TEST_ASSERT_FALSE(telnetshell::rel_to_abs("\\A", "..\\..", out, sizeof out));
  TEST_ASSERT_FALSE(telnetshell::rel_to_abs("\\", "\\..\\X", out, sizeof out));
  TEST_ASSERT_TRUE(telnetshell::rel_to_abs("\\", "ABC", out, 5));
  TEST_ASSERT_FALSE(telnetshell::rel_to_abs("\\", "ABCD", out, 5));
}

// Volumes "a:" and "m:" only, case-sensitive; store paths in upper case with '/', the root as a directory only,
// names with characters MFS refuses and too long paths are refused.
void test_volume_dir_and_file()
{
  Volume v = Volume::A;
  TEST_ASSERT_TRUE(telnetshell::volume_of("m:", v));
  TEST_ASSERT_TRUE(v == Volume::M);
  TEST_ASSERT_FALSE(telnetshell::volume_of("A:", v));
  TEST_ASSERT_FALSE(telnetshell::volume_of("b:", v));
  char name[16];
  TEST_ASSERT_TRUE(telnetshell::store_path("\\main.lua", name, sizeof name));
  TEST_ASSERT_EQUAL_STRING("MAIN.LUA", name);
  TEST_ASSERT_TRUE(telnetshell::store_path("\\Sub\\x", name, sizeof name));
  TEST_ASSERT_EQUAL_STRING("SUB/X", name);
  TEST_ASSERT_FALSE(telnetshell::store_path("\\", name, sizeof name));
  TEST_ASSERT_TRUE(telnetshell::store_dir("\\", name, sizeof name));
  TEST_ASSERT_EQUAL_STRING("", name);
  TEST_ASSERT_FALSE(telnetshell::store_path("\\ABCDEFGHIJKLMNOP", name, sizeof name));
  TEST_ASSERT_FALSE(telnetshell::store_path("\\A*B", name, sizeof name));
  TEST_ASSERT_FALSE(telnetshell::store_path("\\M:X", name, sizeof name));
  TEST_ASSERT_FALSE(telnetshell::store_path("\\A\x01", name, sizeof name));
  TEST_ASSERT_FALSE(telnetshell::store_path("SUB", name, sizeof name));
  TEST_ASSERT_TRUE(telnetshell::same_path("\\sub\\X", "\\SUB\\x"));
  TEST_ASSERT_FALSE(telnetshell::same_path("\\SUB", "\\SUB2"));
}

// No path leaves its volume: ".." above the root fails, an absolute host path stays inside the volume, a device or a
// separator never ends up inside a store name.
void test_paths_never_leave_volume()
{
  Volume v = Volume::A;
  char name[telnetshell::kFileNameMax + 1];
  TEST_ASSERT_FALSE(telnetshell::resolve_file("..\\..\\etc\\passwd", "a:", "\\", v, name, sizeof name));
  TEST_ASSERT_FALSE(telnetshell::resolve_file("SUB\\..\\..\\X", "a:", "\\", v, name, sizeof name));
  TEST_ASSERT_FALSE(telnetshell::resolve_file("a:\\..\\X", "a:", "\\SUB", v, name, sizeof name));
  TEST_ASSERT_TRUE(telnetshell::resolve_file("/etc/passwd", "m:", "\\SUB", v, name, sizeof name));
  TEST_ASSERT_TRUE(v == Volume::M);
  TEST_ASSERT_EQUAL_STRING("ETC/PASSWD", name);
  TEST_ASSERT_TRUE(telnetshell::resolve_file("..\\X", "a:", "\\SUB", v, name, sizeof name));
  TEST_ASSERT_EQUAL_STRING("X", name);
  TEST_ASSERT_FALSE(telnetshell::resolve_file("C:/Windows", "a:", "\\", v, name, sizeof name));
  TEST_ASSERT_FALSE(telnetshell::resolve_file("m:X", "a:", "\\", v, name, sizeof name));
  TEST_ASSERT_EQUAL_STRING("Error deleting file ..\\..\\MAIN.LUA\n", run("del ..\\..\\MAIN.LUA").c_str());
  TEST_ASSERT_EQUAL_STRING("Error creating directory ..\\X\n", run("mkdir ..\\X").c_str());
  TEST_ASSERT_EQUAL_STRING("Invalid path ..\n", run("rmdir ..").c_str());
  TEST_ASSERT_EQUAL_STRING("Error changing directory ..\n", run("cd ..").c_str());
  TEST_ASSERT_EQUAL_STRING("Error, unable to open file ..\\CONFIG.TXT.\n", run("read ..\\CONFIG.TXT").c_str());
  TEST_ASSERT_EQUAL_STRING("Nie mozna otworzyc pliku: a:..\\CONFIG.TXT\n", run("hexdump a:..\\CONFIG.TXT").c_str());
  TEST_ASSERT_EQUAL_STRING("Error, unable to open source file\n", run("copy ..\\MAIN.LUA X").c_str());
}

// Wildcards: '*', '?', "*.*" for every name, case ignored.
void test_wildcard_match()
{
  TEST_ASSERT_TRUE(telnetshell::wildcard_match("*.*", "MAIN"));
  TEST_ASSERT_TRUE(telnetshell::wildcard_match("*.lua", "MAIN.LUA"));
  TEST_ASSERT_FALSE(telnetshell::wildcard_match("*.lua", "CONFIG.TXT"));
  TEST_ASSERT_TRUE(telnetshell::wildcard_match("M?IN.*", "MAIN.LUA"));
  TEST_ASSERT_FALSE(telnetshell::wildcard_match("M?N.*", "MAIN.LUA"));
  TEST_ASSERT_TRUE(telnetshell::wildcard_match("*", "X"));
  TEST_ASSERT_FALSE(telnetshell::wildcard_match("", "X"));
}

// 8.3 names stay; longer names become BASE6~1.EXT.
void test_short_name()
{
  char out[13];
  telnetshell::short_name("MAIN.LUA", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("MAIN.LUA", out);
  telnetshell::short_name("USER_SCRIPT.LUA", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("USER_S~1.LUA", out);
  telnetshell::short_name("DIAGNOSTIC_PACK.JSON", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("DIAGNO~1.JSO", out);
  telnetshell::short_name("CLOUD-PUBLIC.CRT", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("CLOUD-~1.CRT", out);
}

// `cd m:\` changes the device and the prompt follows it; `cd a:\` returns; `cd m:` without a separator names a
// directory "m:" of the current device (_io_get_dev_for_path) and fails.
void test_cd_changes_device_and_prompt()
{
  telnetshell::Session s;
  s.set_provider(&g_data);
  s.open(telnetshell::Credentials{"admin", "pw"}, kOut);
  type(s, "admin\npw\n");
  g_out.clear();
  type(s, "cd m:\\\ncd a:\\\n");
  TEST_ASSERT_EQUAL_STRING("m:\\> a:\\> ", g_out.c_str());
  g_out.clear();
  type(s, "cd m:\n");
  TEST_ASSERT_EQUAL_STRING("Error changing directory m:\na:\\> ", g_out.c_str());
}

// With share_mfs the session's `dir` after `cd` writes the MFS current directory into the shared table (the file
// store's, read by the TFTP names, P-43); without it the session keeps its own table and the shared one stays "\".
void test_session_share_mfs()
{
  telnetshell::MfsDirs shared{};
  telnetshell::Session s;
  s.set_provider(&g_data);
  s.share_mfs(&shared);
  s.open(telnetshell::Credentials{"admin", "pw"}, kOut);
  type(s, "admin\npw\nmkdir SUB\ncd SUB\ndir\n");
  TEST_ASSERT_EQUAL_STRING("\\SUB", shared.dir[0]);
  TEST_ASSERT_EQUAL_STRING("\\", shared.dir[1]);

  // share_mfs(nullptr) goes back to the session's own table: its `dir` at the root leaves the shared "\SUB".
  telnetshell::Session own;
  own.set_provider(&g_data);
  own.share_mfs(&shared);
  own.share_mfs(nullptr);
  own.open(telnetshell::Credentials{"admin", "pw"}, kOut);
  type(own, "admin\npw\ncd SUB\ncd \\\ndir\n");
  TEST_ASSERT_EQUAL_STRING("\\SUB", shared.dir[0]);
}

// Root forms are accepted and leave "\"; ".." at the root, a missing directory, a file and an unknown device print the
// CLU errors.
void test_cd_paths()
{
  TEST_ASSERT_EQUAL_STRING("", run("cd \\").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("cd .").c_str());
  TEST_ASSERT_EQUAL_STRING("\\", g_ctx.loc.dir);
  TEST_ASSERT_EQUAL_STRING("Error changing directory ..\n", run("cd ..").c_str());
  TEST_ASSERT_EQUAL_STRING("Error changing directory sub\n", run("cd sub").c_str());
  TEST_ASSERT_EQUAL_STRING("Error changing directory MAIN.LUA\n", run("cd MAIN.LUA").c_str());
  TEST_ASSERT_EQUAL_STRING("Device \"x:\" not available\n", run("cd x:\\").c_str());
  TEST_ASSERT_EQUAL_STRING("Device \"A:\" not available\n", run("cd A:\\").c_str());
  TEST_ASSERT_EQUAL_STRING("a:", g_ctx.loc.device);
}

// `cd` into a directory keeps the typed case in the prompt, works relative and with ".." and across devices; the
// relative path after a device change still starts from the current directory (_io_rel2abs with CURRENT_DIR).
void test_cd_into_directories()
{
  run("mkdir SUB");
  run("mkdir SUB\\DEEP");
  run("mkdir m:\\LOGS");
  TEST_ASSERT_EQUAL_STRING("", run("cd sub").c_str());
  TEST_ASSERT_EQUAL_STRING("\\sub", g_ctx.loc.dir);
  TEST_ASSERT_EQUAL_STRING("", run("cd deep").c_str());
  TEST_ASSERT_EQUAL_STRING("\\sub\\deep", g_ctx.loc.dir);
  TEST_ASSERT_EQUAL_STRING("", run("cd ..\\..").c_str());
  TEST_ASSERT_EQUAL_STRING("\\", g_ctx.loc.dir);
  TEST_ASSERT_EQUAL_STRING("", run("cd m:\\logs").c_str());
  TEST_ASSERT_EQUAL_STRING("m:", g_ctx.loc.device);
  TEST_ASSERT_EQUAL_STRING("\\logs", g_ctx.loc.dir);
  TEST_ASSERT_EQUAL_STRING("Error changing directory a:\\SUB\\NOPE\n", run("cd a:\\SUB\\NOPE").c_str());
  TEST_ASSERT_EQUAL_STRING("m:", g_ctx.loc.device);
  TEST_ASSERT_EQUAL_STRING("", run("cd a:\\SUB").c_str());
  TEST_ASSERT_EQUAL_STRING("a:", g_ctx.loc.device);
  TEST_ASSERT_EQUAL_STRING("\\SUB", g_ctx.loc.dir);
}

// `cd` without an argument or with two prints the parameter error and the usage.
void test_cd_parameter_count()
{
  const char *expected = "Error, invalid number of parameters\nUsage: cd <directory>\n"
                         "   <directory> = name of directory to change to\n";
  TEST_ASSERT_EQUAL_STRING(expected, run("cd").c_str());
  TEST_ASSERT_EQUAL_STRING(expected, run("cd a b").c_str());
}

// `dir` lists the current volume in the MS-DOS format (mode "m"): 8.3 column, size, zero date, the full name.
void test_dir_default_format()
{
  TEST_ASSERT_EQUAL_STRING("MAIN.LUA          226 00-00-1980 00:00:00      A MAIN.LUA\r\n"
                           "CONFIG.TXT         20 00-00-1980 00:00:00      A CONFIG.TXT\r\n"
                           "USER_S~1.LUA     1000 00-00-1980 00:00:00      A USER_SCRIPT.LUA\r\n",
                           run("dir").c_str());
}

// 0.5.1 (real CLU `dir` 2026-10-18): the time of the last write in local time with FAT 2-s seconds, A last of the
// attribute letters; the unix format with the month name of the CLU table.  TZ UTC for the test.
void test_dir_line_with_write_time()
{
  setenv("TZ", "UTC0", 1);
  tzset();
  g_data.files[0].mtime = 1761212915; // 2025-10-23 09:48:35 UTC -> FAT 09:48:34
  TEST_ASSERT_EQUAL_STRING("MAIN.LUA          226 10-23-2025 09:48:34      A MAIN.LUA\r\n",
                           run("dir MAIN.LUA").c_str());
  TEST_ASSERT_EQUAL_STRING("-rw-rw-rw-   1 ftp      ftp           226 Oct 23  2025 MAIN.LUA\r\n",
                           run("dir MAIN.LUA u").c_str());
}

// FAT stamp: zero stamp for 0 and before 1980 or after 2107; seconds rounded down to even; month names.
void test_fat_stamp_and_month_names()
{
  setenv("TZ", "UTC0", 1);
  tzset();
  telnetshell::FatStamp st = telnetshell::fat_stamp(0);
  TEST_ASSERT_TRUE(st.month == 0 && st.day == 0 && st.year == 1980 && st.hour == 0 && st.second == 0);
  st = telnetshell::fat_stamp(315532799); // 1979-12-31 23:59:59
  TEST_ASSERT_TRUE(st.month == 0 && st.year == 1980);
  st = telnetshell::fat_stamp(315532800); // 1980-01-01 00:00:00
  TEST_ASSERT_TRUE(st.month == 1 && st.day == 1 && st.year == 1980);
  st = telnetshell::fat_stamp(4354819199LL); // 2107-12-31 23:59:59
  TEST_ASSERT_TRUE(st.year == 2107 && st.second == 58);
  st = telnetshell::fat_stamp(4354819200LL); // 2108-01-01
  TEST_ASSERT_TRUE(st.month == 0 && st.year == 1980);
  TEST_ASSERT_EQUAL_STRING("Jan", telnetshell::month_name(1));
  TEST_ASSERT_EQUAL_STRING("Dec", telnetshell::month_name(12));
  TEST_ASSERT_EQUAL_STRING("", telnetshell::month_name(0));
  TEST_ASSERT_EQUAL_STRING("", telnetshell::month_name(13));
}

// Mode letters: 'u' unix, 'f' names only; attribute letters alone keep the starting type 1 (unix).
void test_dir_formats()
{
  const char *unix_line = "-rw-rw-rw-   1 ftp      ftp           226     00  1980 MAIN.LUA\r\n";
  TEST_ASSERT_EQUAL_STRING(unix_line, run("dir MAIN.LUA u").c_str());
  TEST_ASSERT_EQUAL_STRING(unix_line, run("dir MAIN.LUA r").c_str());
  TEST_ASSERT_EQUAL_STRING("MAIN.LUA\r\nUSER_SCRIPT.LUA\r\n", run("dir *.lua f").c_str());
}

// `dir` lists the current device whatever device the spec names (MFS drops it); a directory part lists that
// directory, a missing one or ".." above the root lists nothing.  `dir m:` is the empty name: nothing (P-41).
void test_dir_volume_and_pattern()
{
  TEST_ASSERT_EQUAL_STRING("CONFIG.TXT\r\n", run("dir a:\\*.txt f").c_str());
  TEST_ASSERT_EQUAL_STRING("CONFIG.TXT\r\n", run("dir m:\\*.txt f").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("dir \\SUB\\*.* f").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("dir ..\\*.* f").c_str());
  run("cd m:\\");
  TEST_ASSERT_EQUAL_STRING("DIAGNOSTIC_PACK.JSON\r\n", run("dir a:\\*.* f").c_str());
}

// A subdirectory lists "." and ".." first, then its entries; a directory is shown with D (MS-DOS), 'd' (unix) and
// size 0; the 'd' search lists directories only among the panel entries plus the files (no attributes), 'v' none.
void test_dir_subdirectory()
{
  run("mkdir SUB");
  run("mkdir SUB\\INNER");
  run("copy CONFIG.TXT SUB\\C.TXT");
  TEST_ASSERT_EQUAL_STRING(".                   0 00-00-1980 00:00:00     D  .\r\n"
                           "..                  0 00-00-1980 00:00:00     D  ..\r\n"
                           "INNER               0 00-00-1980 00:00:00     D  INNER\r\n"
                           "C.TXT              20 00-00-1980 00:00:00      A C.TXT\r\n",
                           run("dir SUB\\*.*").c_str());
  TEST_ASSERT_EQUAL_STRING("SUB\r\n", run("dir S* f").c_str());
  TEST_ASSERT_EQUAL_STRING("drw-rw-rw-   1 ftp      ftp             0     00  1980 SUB\r\n", run("dir SUB u").c_str());
  run("cd sub");
  TEST_ASSERT_EQUAL_STRING(".\r\n..\r\nINNER\r\nC.TXT\r\n", run("dir *.* f").c_str());
  TEST_ASSERT_EQUAL_STRING("MAIN.LUA\r\nCONFIG.TXT\r\nUSER_SCRIPT.LUA\r\nSUB\r\n", run("dir ..\\*.* f").c_str());
  TEST_ASSERT_EQUAL_STRING("\\sub", g_mfs.dir[0]);
  TEST_ASSERT_EQUAL_STRING("", run("dir *.* vf").c_str());
}

// P-41 decoded (MFS_Find_first_file 0x92aaa, MFS_Parse_pathname 0x958bc): an empty name (`dir m:`, `dir \\`, a
// double separator) finds nothing; one separator at the end makes the name before it the searched name in its
// parent, compared by its 8.3 key only (a long name is found by its alias, '*' fills its part with '?').
void test_dir_empty_name()
{
  run("mkdir SUB");
  run("copy CONFIG.TXT SUB\\C.TXT");
  TEST_ASSERT_EQUAL_STRING("", run("dir m: f").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("dir m:").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("dir \\ f").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("dir SUB\\\\ f").c_str());
  TEST_ASSERT_EQUAL_STRING("SUB\r\n", run("dir SUB\\ f").c_str());
  TEST_ASSERT_EQUAL_STRING("SUB\r\n", run("dir sub\\ f").c_str());
  TEST_ASSERT_EQUAL_STRING("C.TXT\r\n", run("dir SUB\\C.TXT\\ f").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("dir USER_SCRIPT.LUA\\ f").c_str());
  TEST_ASSERT_EQUAL_STRING("USER_SCRIPT.LUA\r\n", run("dir USER_S~1.LUA\\ f").c_str());
  TEST_ASSERT_EQUAL_STRING("MAIN.LUA\r\nUSER_SCRIPT.LUA\r\n", run("dir *.LUA\\ f").c_str());
}

// The 8.3 key of MFS_Expand_wildcard and its match.
void test_expand_83()
{
  char key[11];
  telnetshell::expand_83("main.lua", key);
  TEST_ASSERT_EQUAL_MEMORY("MAIN    LUA", key, 11);
  telnetshell::expand_83("*.*", key);
  TEST_ASSERT_EQUAL_MEMORY("???????????", key, 11);
  telnetshell::expand_83("AB*", key);
  TEST_ASSERT_EQUAL_MEMORY("AB??????   ", key, 11);
  telnetshell::expand_83("", key);
  TEST_ASSERT_EQUAL_MEMORY("           ", key, 11);
  telnetshell::expand_83("LONGNAME12.TEXT", key);
  TEST_ASSERT_EQUAL_MEMORY("LONGNAMETEX", key, 11);
  TEST_ASSERT_TRUE(telnetshell::match_83("m?in.lua", "MAIN.LUA"));
  TEST_ASSERT_FALSE(telnetshell::match_83("", "MAIN.LUA"));
  // ".." expands to the 11-space key (its dots are pads), which no entry has.
  TEST_ASSERT_FALSE(telnetshell::match_83("..", ".."));
}

// P-40 decoded (MFS_Rename_file 0x937c8..0x9385c): a rename in the same directory takes any new name; a move into
// another directory must keep the typed name exactly (case-sensitive), else error 0x3098 and nothing moves.
void test_ren_move_keeps_name()
{
  run("mkdir SUB");
  TEST_ASSERT_EQUAL_STRING("Error renaming file CONFIG.TXT\n", run("ren CONFIG.TXT SUB\\C.TXT").c_str());
  TEST_ASSERT_TRUE(g_data.find(Volume::A, "CONFIG.TXT") >= 0);
  TEST_ASSERT_EQUAL_STRING("", run("ren CONFIG.TXT SUB\\CONFIG.TXT").c_str());
  TEST_ASSERT_TRUE(g_data.find(Volume::A, "SUB/CONFIG.TXT") >= 0);
  TEST_ASSERT_EQUAL_STRING("", run("ren SUB\\CONFIG.TXT SUB\\NEW.TXT").c_str());
  TEST_ASSERT_EQUAL_STRING("Error renaming file SUB\\NEW.TXT\n", run("ren SUB\\NEW.TXT new.txt").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("ren SUB\\NEW.TXT \\NEW.TXT").c_str());
  TEST_ASSERT_TRUE(g_data.find(Volume::A, "NEW.TXT") >= 0);
  TEST_ASSERT_TRUE(telnetshell::rename_target_ok("\\A\\X", "\\a/Y"));
  TEST_ASSERT_FALSE(telnetshell::rename_target_ok("\\X", "\\A\\x"));
  TEST_ASSERT_TRUE(telnetshell::rename_target_ok("\\X", "\\A\\X"));
}

// When the current directory is gone (removed outside the shell), `dir` prints the CLU error.
void test_dir_missing_current_directory()
{
  run("mkdir SUB");
  run("cd SUB");
  g_data.files.pop_back();
  TEST_ASSERT_EQUAL_STRING("Error, directory does not exist.\n", run("dir").c_str());
}

// More than two arguments: parameter error and the usage; `help dir` short text has the CLU's extra ']'.
void test_dir_usage()
{
  TEST_ASSERT_EQUAL_STRING("Error, invalid number of parameters\nUsage: dir [<filespec> [<attr>]]\n"
                           "   <filespec>   = files to list\n   <attr>       = attributes of files: adhrsv*\n",
                           run("dir a b c").c_str());
  TEST_ASSERT_EQUAL_STRING("dir [<filespec>] [<attr>]]\n", run("dir help short").c_str());
}

// `read` of a whole file, relative to the current device, with "Reading from", the EOF of the last fgetc printed as
// 0xFF, and "Done."; the file is closed.
void test_read_whole_file()
{
  TEST_ASSERT_EQUAL_STRING(("Reading from config.txt:\n" + kConfigTxt + "\xff\nDone.\n").c_str(),
                           run("read config.txt").c_str());
  TEST_ASSERT_EQUAL_INT(1, g_data.closes);
  TEST_ASSERT_EQUAL_STRING(("Reading from a:\\CONFIG.TXT:\n" + kConfigTxt + "\xff\nDone.\n").c_str(),
                           run("read a:\\CONFIG.TXT 0").c_str());
}

// `read` with a count, and with begin/end/current seeks.
void test_read_count_and_seek()
{
  TEST_ASSERT_EQUAL_STRING("Reading from CONFIG.TXT:\n00000\nDone.\n", run("read CONFIG.TXT 5").c_str());
  TEST_ASSERT_EQUAL_STRING("Reading from CONFIG.TXT:\n5e102\nDone.\n", run("read CONFIG.TXT 5 end -7").c_str());
  TEST_ASSERT_EQUAL_STRING("Reading from CONFIG.TXT:\n0\r\n0\nDone.\n", run("read CONFIG.TXT 4 begin 7").c_str());
  TEST_ASSERT_EQUAL_STRING("Reading from CONFIG.TXT:\n00\nDone.\n", run("read CONFIG.TXT 2 current 0").c_str());
}

// A seek before the start fails with the CLU text and closes the file; a seek past the end lands at the end with EOF
// set (nothing printed); a seek exactly to the end prints the 0xFF of fgetc; a count that ends exactly at the end of
// the file prints no 0xFF, a larger one does.
void test_read_seek_limits()
{
  TEST_ASSERT_EQUAL_STRING("Error, unable to seek file CONFIG.TXT.\n", run("read CONFIG.TXT 1 begin -1").c_str());
  TEST_ASSERT_EQUAL_STRING("Error, unable to seek file CONFIG.TXT.\n", run("read CONFIG.TXT 1 current -1").c_str());
  TEST_ASSERT_EQUAL_STRING("Error, unable to seek file CONFIG.TXT.\n", run("read CONFIG.TXT 1 end -21").c_str());
  TEST_ASSERT_EQUAL_INT(3, g_data.closes);
  TEST_ASSERT_EQUAL_STRING("Reading from CONFIG.TXT:\n\nDone.\n", run("read CONFIG.TXT 1 end 1").c_str());
  TEST_ASSERT_EQUAL_STRING("Reading from CONFIG.TXT:\n\nDone.\n", run("read CONFIG.TXT 0 begin 100").c_str());
  TEST_ASSERT_EQUAL_INT(5, g_data.closes);
  TEST_ASSERT_EQUAL_STRING("Reading from CONFIG.TXT:\n\xff\nDone.\n", run("read CONFIG.TXT 1 end 0").c_str());
  TEST_ASSERT_EQUAL_STRING("Reading from CONFIG.TXT:\n\r\n\nDone.\n", run("read CONFIG.TXT 2 end -2").c_str());
  TEST_ASSERT_EQUAL_STRING("Reading from CONFIG.TXT:\n\r\n\xff\nDone.\n", run("read CONFIG.TXT 3 end -2").c_str());
  TEST_ASSERT_EQUAL_STRING("Reading from CONFIG.TXT:\n\r\n\xff\nDone.\n", run("read CONFIG.TXT 0 end -2").c_str());
}

// A missing file, a file on an unknown device and a directory path cannot be opened.
void test_read_open_errors()
{
  TEST_ASSERT_EQUAL_STRING("Error, unable to open file X.TXT.\n", run("read X.TXT").c_str());
  TEST_ASSERT_EQUAL_STRING("Error, unable to open file b:CONFIG.TXT.\n", run("read b:CONFIG.TXT").c_str());
  TEST_ASSERT_EQUAL_STRING("Error, unable to open file \\.\n", run("read \\").c_str());
}

// Argument errors of Shell_read, each followed by the usage.
void test_read_argument_errors()
{
  TEST_ASSERT_EQUAL_STRING(("Error, invalid number of parameters\n" + kReadUsage).c_str(), run("read").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error, invalid number of parameters\n" + kReadUsage).c_str(),
                           run("read a 1 begin 0 x").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error, invalid length\n" + kReadUsage).c_str(), run("read a -1").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error, invalid seek type\n" + kReadUsage).c_str(), run("read a 1 start 0").c_str());
  TEST_ASSERT_EQUAL_STRING(("Error, invalid seek value\n" + kReadUsage).c_str(), run("read a 1 end x").c_str());
}

// The stream moves kReadChunk bytes per step: 128 bytes in one step, 129 in two, 256 in two; the text is whole.
void test_read_chunk_boundaries()
{
  const std::size_t sizes[] = {telnetshell::kReadChunk, telnetshell::kReadChunk + 1, 2 * telnetshell::kReadChunk};
  const int steps[] = {1, 2, 2};
  for (int i = 0; i < 3; ++i)
  {
    const std::string body = pattern_text(sizes[i]);
    g_data.files = {{Volume::A, "BIG.TXT", body}};
    TEST_ASSERT_EQUAL_STRING(("Reading from BIG.TXT:\n" + body + "\xff\nDone.\n").c_str(), run("read BIG.TXT").c_str());
    TEST_ASSERT_EQUAL_INT(steps[i], g_steps);
  }
}

// hexdump lines: a partial line, exactly 8 bytes (the extra space before the padding), non-printable bytes.
void test_hexdump_partial_lines()
{
  g_data.files = {{Volume::A, "A.BIN", "MAIN\n"},
                  {Volume::A, "B.BIN", std::string("\x00\x01\x02\x03\x04\x05\x06\x07", 8)},
                  {Volume::A, "C.BIN", std::string("\x00\x1f\x7e\x7f\xff\x41", 6)}};
  TEST_ASSERT_EQUAL_STRING("00000000  4d 41 49 4e 0a                                   MAIN.\n",
                           run("hexdump a:\\A.BIN").c_str());
  TEST_ASSERT_EQUAL_STRING("00000000  00 01 02 03 04 05 06 07                           ........\n",
                           run("hexdump a:B.BIN").c_str());
  TEST_ASSERT_EQUAL_STRING("00000000  00 1f 7e 7f ff 41                                ..~..A\n",
                           run("hexdump a:\\c.bin").c_str());
}

// 16 bytes: a full line and then the offset line with blanks; 17 bytes: one byte on the second line; an empty
// file: one blank line.  One line per step.
void test_hexdump_line_boundaries()
{
  g_data.files = {{Volume::A, "S.BIN", "0123456789abcdef"},
                  {Volume::A, "T.BIN", "0123456789abcdefg"},
                  {Volume::A, "E.BIN", ""}};
  TEST_ASSERT_EQUAL_STRING("00000000  30 31 32 33 34 35 36 37  38 39 61 62 63 64 65 66  0123456789abcdef\n"
                           "00000010                                                   \n",
                           run("hexdump a:\\S.BIN").c_str());
  TEST_ASSERT_EQUAL_INT(2, g_steps);
  TEST_ASSERT_EQUAL_STRING("00000000  30 31 32 33 34 35 36 37  38 39 61 62 63 64 65 66  0123456789abcdef\n"
                           "00000010  67                                               g\n",
                           run("hexdump a:\\T.BIN").c_str());
  TEST_ASSERT_EQUAL_STRING("00000000                                                   \n",
                           run("hexdump a:\\E.BIN").c_str());
  TEST_ASSERT_EQUAL_INT(3, g_data.closes);
}

// hexdump opens the path as typed: without a device, or a missing file, it prints the CLU error; without an
// argument it prints the usage.
void test_hexdump_errors_and_usage()
{
  TEST_ASSERT_EQUAL_STRING("Nie mozna otworzyc pliku: CONFIG.TXT\n", run("hexdump CONFIG.TXT").c_str());
  TEST_ASSERT_EQUAL_STRING("Nie mozna otworzyc pliku: a:\\NONE.BIN\n", run("hexdump a:\\NONE.BIN").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage:\n\thexdump <file> - wyswietl plik w formacie szesnastkowym\n",
                           run("hexdump").c_str());
}

// hexdump takes a path after the device prefix relative to the MFS current directory of that volume, which `dir`
// sets to the shell directory; a leading separator starts at the root; a directory cannot be opened.
void test_hexdump_relative_to_mfs_dir()
{
  run("mkdir SUB");
  g_data.files.push_back({Volume::A, "SUB/X.BIN", "AB"});
  const std::string line = "00000000  41 42                                            AB\n";
  TEST_ASSERT_EQUAL_STRING(line.c_str(), run("hexdump a:SUB\\X.BIN").c_str());
  run("cd SUB");
  TEST_ASSERT_EQUAL_STRING("Nie mozna otworzyc pliku: a:X.BIN\n", run("hexdump a:X.BIN").c_str());
  run("dir");
  TEST_ASSERT_EQUAL_STRING(line.c_str(), run("hexdump a:X.BIN").c_str());
  TEST_ASSERT_EQUAL_STRING(line.c_str(), run("hexdump a:\\SUB\\X.BIN").c_str());
  TEST_ASSERT_EQUAL_STRING("Nie mozna otworzyc pliku: a:\\SUB\n", run("hexdump a:\\SUB").c_str());
  TEST_ASSERT_EQUAL_STRING("Nie mozna otworzyc pliku: A:\\SUB\\X.BIN\n", run("hexdump A:\\SUB\\X.BIN").c_str());
  run("format a:");
  TEST_ASSERT_EQUAL_STRING("\\", g_mfs.dir[0]);
}

// `sendto`: argument count, the number checks in the CLU order, a host that is not a dotted address, then the real
// datagrams (default length 64 and count 1, the (uint16) port, a line each, the socket closed after) and the two
// failures of opening the socket.
void test_sendto()
{
  const std::string usage = "Usage: sendto <host> <port> [<length>] [<count>]\n   <host>   = destination host\n"
                            "   <port>   = destination port\n   <length> = number of bytes\n"
                            "   <count>  = number of messages\n";
  TEST_ASSERT_EQUAL_STRING(("Error, invalid number of parameters\n" + usage).c_str(), run("sendto x").c_str());
  TEST_ASSERT_EQUAL_STRING("Error, invalid port\n", run("sendto host x").c_str());
  TEST_ASSERT_EQUAL_STRING("Error, invalid count\nError, invalid length\n", run("sendto h 80 x y").c_str());
  TEST_ASSERT_EQUAL_STRING("Unable to resolve host\n", run("sendto host 7").c_str());
  TEST_ASSERT_EQUAL_STRING("Unable to resolve host\n", run("sendto 0.0.0.0 7").c_str());
  TEST_ASSERT_TRUE(g_data.udp_sent.empty());
  TEST_ASSERT_EQUAL_STRING("Sending to 10.0.0.1 [10.0.0.1]:\n\nSending  packet # 1\r\n",
                           run("sendto 10.0.0.1 7").c_str());
  TEST_ASSERT_EQUAL_UINT32(64, g_data.udp_length);
  TEST_ASSERT_EQUAL_UINT32(1, g_data.udp_count);
  TEST_ASSERT_EQUAL_INT(1, static_cast<int>(g_data.udp_sent.size()));
  TEST_ASSERT_EQUAL_STRING("167772161:7", g_data.udp_sent[0].c_str());
  TEST_ASSERT_FALSE(g_data.udp_is_open);
  g_data.udp_sent.clear();
  TEST_ASSERT_EQUAL_STRING("Sending to 192.168.1.5 [192.168.1.5]:\n\nSending  packet # 1\rSending  packet # 2\r"
                           "Sending  packet # 3\r\n",
                           run("sendto 192.168.1.5 65543 10 3").c_str());
  TEST_ASSERT_EQUAL_UINT32(10, g_data.udp_length);
  TEST_ASSERT_EQUAL_INT(3, static_cast<int>(g_data.udp_sent.size()));
  TEST_ASSERT_EQUAL_STRING("3232235781:7", g_data.udp_sent[2].c_str());
  g_data.udp_result = telnetshell::SendtoOpen::NoResources;
  TEST_ASSERT_EQUAL_STRING("Sending to 10.0.0.1 [10.0.0.1]:\nError, unable to allocate resources for this command\n",
                           run("sendto 10.0.0.1 7 100000").c_str());
  g_data.udp_result = telnetshell::SendtoOpen::BindFailed;
  TEST_ASSERT_EQUAL_STRING("Sending to 10.0.0.1 [10.0.0.1]:\nError, unable to bind socket\n",
                           run("sendto 10.0.0.1 7").c_str());
  TEST_ASSERT_EQUAL_INT(3, static_cast<int>(g_data.udp_sent.size()));
}

// The CLU payload of `sendto`: byte i is i & 0xff.
void test_sendto_payload()
{
  std::uint8_t buf[300];
  telnetshell::sendto_payload(buf, sizeof buf);
  TEST_ASSERT_EQUAL_UINT8(0, buf[0]);
  TEST_ASSERT_EQUAL_UINT8(255, buf[255]);
  TEST_ASSERT_EQUAL_UINT8(0, buf[256]);
  TEST_ASSERT_EQUAL_UINT8(43, buf[299]);
}

// The count bound of the panel: 50 datagrams are sent (their lines within the one-call output), 51 are refused like a
// failed allocation without opening a socket.
void test_sendto_count_bound()
{
  const std::string out = run("sendto 255.255.255.255 9 1 50");
  TEST_ASSERT_EQUAL_INT(50, static_cast<int>(g_data.udp_sent.size()));
  TEST_ASSERT_TRUE(out.size() <= telnetshell::kSyncOutputMax);
  g_data.udp_count = 0;
  TEST_ASSERT_EQUAL_STRING("Sending to 10.0.0.1 [10.0.0.1]:\nError, unable to allocate resources for this command\n",
                           run("sendto 10.0.0.1 9 1 51").c_str());
  TEST_ASSERT_EQUAL_UINT32(0, g_data.udp_count);
  TEST_ASSERT_EQUAL_INT(50, static_cast<int>(g_data.udp_sent.size()));
}

// "stop" prints TFTPSRV_stop's "\nTFTP stop!" (no line end) and the handler text, or fails with 0x1141.
void test_tftpd_start_stop()
{
  TEST_ASSERT_EQUAL_STRING("Error, tftpd invoked with incorrect number of arguments\nUsage: tftpd [start|stop]\n",
                           run("tftpd").c_str());
  TEST_ASSERT_EQUAL_STRING("Error, tftpd invoked with incorrect option\nUsage: tftpd [start|stop]\n",
                           run("tftpd go").c_str());
  TEST_ASSERT_EQUAL_STRING("Unable to stop TFTP Server, error = 0x1141\n", run("tftpd stop").c_str());
  TEST_ASSERT_EQUAL_STRING("TFTP Server Started.\n", run("tftpd start").c_str());
  TEST_ASSERT_TRUE(g_data.tftp_running);
  TEST_ASSERT_EQUAL_STRING("Unable to start TFTP Server, error = 0x1140\n", run("tftpd start").c_str());
  TEST_ASSERT_EQUAL_STRING("\nTFTP stop!TFTP Server Stopped.\n", run("tftpd stop").c_str());
  TEST_ASSERT_FALSE(g_data.tftp_running);
  TEST_ASSERT_EQUAL_STRING("Usage: tftpd [start|stop]\n", run("help tftpd").c_str());
}

// `boot` fails like IParams_Write; `reset` prints nothing and restarts at once; their help does not restart.
void test_boot_and_reset()
{
  TEST_ASSERT_EQUAL_STRING("Error!\n", run("boot").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage: goes to bootloader after reset\n", run("help boot").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage: resets CPU\n", run("help reset").c_str());
  TEST_ASSERT_EQUAL_INT(0, g_data.restarts_now);
  TEST_ASSERT_EQUAL_STRING("", run("reset").c_str());
  TEST_ASSERT_EQUAL_INT(1, g_data.restarts_now);
}

// `mount`: m: is the CLU RAM disk "mfs_ram:" / "m:" (names compared over the given length), so the default and
// prefixes are "created"; other names would need a new RAM disk: "not created" (I-30); its two-line usage.
void test_mount()
{
  TEST_ASSERT_EQUAL_STRING("Disc mfs_ram: and part m: created\n", run("mount").c_str());
  TEST_ASSERT_EQUAL_STRING("Disc mfs and part m created\n", run("mount mfs m").c_str());
  TEST_ASSERT_EQUAL_STRING("Disc d: and part e: not created\n", run("mount d: e:").c_str());
  TEST_ASSERT_EQUAL_STRING("Disc mfs_ram: and part a: not created\n", run("mount mfs_ram: a:").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage:\n\tmount - zamontuj dysk m:\\\n", run("help mount").c_str());
}

// `testcr`: the lengths (aligned to the next full 16-byte block, also at 16) and the texts of Shell_crypttest.
void test_testcr()
{
  TEST_ASSERT_EQUAL_STRING("Brak tekstu do szyfrowania!\n", run("testcr").c_str());
  TEST_ASSERT_EQUAL_STRING("\n :: Dlugosc ciagu znakow (razem z null): 4\n :: Dlugosc po wyrownaniu: 16\n"
                           " :: Zaszyfrowano wiadomosc.\n"
                           " :: Deszyfrowanie zakonczone. Dlugosc odtworzonej wiadomosci: 1"
                           " :: Tresc:\n\"\"\n",
                           run("testcr abc").c_str());
  TEST_ASSERT_EQUAL_STRING(
      "\n"
      " :: Dlugosc ciagu znakow (razem z null): 16\n"
      " :: Dlugosc po wyrownaniu: 32\n"
      " :: Zaszyfrowano wiadomosc.\n"
      " :: Deszyfrowanie zakonczone. Dlugosc odtworzonej wiadomosci: 1 :: Tresc:\n"
      "\"\"\n",
      run("testcr 123456789012345").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage: \n", run("help testcr").c_str());
}

// `set_key`: no word, an 8-character key stored like the web page (with the two lines of Crypt_genSecretKey), another
// length (Crypt_genSecretKey takes exactly 8, 7 and 9 fail) or a refused save fail.
void test_set_key()
{
  TEST_ASSERT_EQUAL_STRING("Brak podanego has\xb3" "a do generacji klucza!\n", run("set_key").c_str());
  TEST_ASSERT_EQUAL_STRING("  stary klucz: \n  NOWY klucz: \n"
                           "\n ============================== \nKlucz szyfrujacy zaktualizowany.\n"
                           " ============================== \n",
                           run("set_key abcdefgh").c_str());
  TEST_ASSERT_EQUAL_STRING("abcdefgh", g_data.stored_key.c_str());
  TEST_ASSERT_EQUAL_STRING("Blad generacji klucza\n", run("set_key abc").c_str());
  TEST_ASSERT_EQUAL_STRING("Blad generacji klucza\n", run("set_key abcdefg").c_str());
  TEST_ASSERT_EQUAL_STRING("Blad generacji klucza\n", run("set_key abcdefghi").c_str());
  g_data.settings_ok = false;
  TEST_ASSERT_EQUAL_STRING("Blad generacji klucza\n", run("set_key 12345678").c_str());
}

// `setsn`: the range 220000000 .. 229999999 at both limits, the key "%08x" of the number, a refused save.
void test_setsn()
{
  const char *ok = "\n ============================== \nSN zmieniony\n ============================== \n"
                   "  stary klucz: \n  NOWY klucz: \n"
                   "\n ============================== \nKlucz szyfrujacy zaktualizowany.\n"
                   " ============================== \n";
  TEST_ASSERT_EQUAL_STRING("Brak podanego has\xb3" "a do generacji klucza!\n", run("setsn").c_str());
  TEST_ASSERT_EQUAL_STRING("Niepoprawny nr SN\n", run("setsn 219999999").c_str());
  TEST_ASSERT_EQUAL_STRING("Niepoprawny nr SN\n", run("setsn 230000000").c_str());
  TEST_ASSERT_EQUAL_STRING("Niepoprawny nr SN\n", run("setsn abc").c_str());
  TEST_ASSERT_EQUAL_STRING(ok, run("setsn 220000000").c_str());
  TEST_ASSERT_EQUAL_UINT32(220000000u, g_data.stored_sn);
  TEST_ASSERT_EQUAL_STRING("0d1cef00", g_data.stored_key.c_str());
  TEST_ASSERT_EQUAL_STRING(ok, run("setsn 229999999x").c_str());
  TEST_ASSERT_EQUAL_UINT32(229999999u, g_data.stored_sn);
  g_data.settings_ok = false;
  TEST_ASSERT_EQUAL_STRING("\n ============================== \nSN zmieniony\n ============================== \n"
                           "Blad generacji klucza\n",
                           run("setsn 220000001").c_str());
}

// atoi of the CLU: white space, sign, digits up to the first other character, 0 without digits.
void test_atoi32()
{
  TEST_ASSERT_EQUAL_INT32(-12, telnetshell::atoi32(" -12x"));
  TEST_ASSERT_EQUAL_INT32(7, telnetshell::atoi32("+7"));
  TEST_ASSERT_EQUAL_INT32(0, telnetshell::atoi32("abc"));
  TEST_ASSERT_EQUAL_INT32(0, telnetshell::atoi32(""));
}

// `test`, `gen_cert`, `update` and `tfbus_ver` with their failure texts and usages (CP1250 bytes for the letters).
void test_test_gen_cert_update()
{
  TEST_ASSERT_EQUAL_STRING("Z-Wave Fail\n", run("test").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage: Do testowania CLU\n", run("help test").c_str());
  TEST_ASSERT_EQUAL_STRING("Generate new certs\nFault during generation\n", run("gen_cert").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage: Funkcja generuj\xb9" "ca nowe certyfikaty \n", run("help gen_cert").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("update").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage: Funkcja update urz\xb9" "dzenia \n", run("help update").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("tfbus_ver").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage: Funkcja pobrania wersji urz\xb9" "dze\xf1 \n", run("help tfbus_ver").c_str());
}

// `msg_debug` and `stat_debug` (the operator's capture of the production CLU: on/off print nothing, another word
// "ERROR" without a line end, `help stat_debug` the usage); msg_debug on/off switch the frame debug, another word not.
void test_debug_switches()
{
  TEST_ASSERT_EQUAL_STRING("", run("msg_debug on").c_str());
  TEST_ASSERT_EQUAL_INT(1, g_data.msg_debug);
  TEST_ASSERT_EQUAL_STRING("", run("msg_debug off").c_str());
  TEST_ASSERT_EQUAL_INT(0, g_data.msg_debug);
  g_data.msg_debug = -1;
  TEST_ASSERT_EQUAL_STRING("ERROR", run("msg_debug x").c_str());
  TEST_ASSERT_EQUAL_INT(-1, g_data.msg_debug);
  TEST_ASSERT_EQUAL_STRING("ERROR", run("msg_debug").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage: msg_debug [on/off]\n", run("help msg_debug").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("stat_debug on").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("stat_debug off").c_str());
  TEST_ASSERT_EQUAL_STRING("ERROR", run("stat_debug x").c_str());
  TEST_ASSERT_EQUAL_STRING("ERROR", run("stat_debug").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage: stat_debug [on/off]\n", run("help stat_debug").c_str());
  TEST_ASSERT_EQUAL_STRING("stat_debug [on/off]\n", run("stat_debug help short").c_str());
}

// `killme`: the help for no word or an unknown one, the texts of soft and hard, a restart after the output for
// soft, hard and hf.
void test_killme()
{
  const char *help =
      "Usage:\n\tkillme soft - creates and freezes a test task\n\tkillme hard - freezes the entire CPU\n";
  TEST_ASSERT_EQUAL_STRING(help, run("killme").c_str());
  TEST_ASSERT_EQUAL_STRING(help, run("killme x").c_str());
  TEST_ASSERT_EQUAL_INT(0, g_data.restarts_later);
  TEST_ASSERT_EQUAL_STRING("Killme SOFT - Freezing the watchdog test task\n", run("killme soft").c_str());
  TEST_ASSERT_EQUAL_STRING("Killme HARD - Freezing the CPU\n", run("killme hard").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("killme hf").c_str());
  TEST_ASSERT_EQUAL_INT(3, g_data.restarts_later);
  TEST_ASSERT_EQUAL_INT(0, g_data.restarts_now);
}

// The emulated pool for the TF-Bus tests: modules with an owner in the creation order of their objects (slots 4, 1,
// 7), one without an object (no pool entry) and a 1-Wire sensor (not a TF-Bus module).
void tfbus_pool()
{
  telnetshell::ModuleInfo a = module_info(0x100, 0x200, 100000005, 0x1e, 0x02, 0x02);
  a.owner_slot = 4;
  a.fw_major = 2;
  a.fw_minor = 0;
  a.fw_fix = 2;
  telnetshell::ModuleInfo b = module_info(0x110, 0x210, 100000006, 0x03, 0x03, 0x07);
  b.owner_slot = 1;
  b.fw_major = 7;
  b.fw_minor = 0;
  b.fw_fix = 3;
  telnetshell::ModuleInfo c = module_info(0x120, 0x220, 300, 0x19, 0x02, 0x01);
  c.owner_slot = 7;
  c.fw_major = 1;
  c.fw_minor = 2;
  c.fw_fix = 13;
  const telnetshell::ModuleInfo orphan = module_info(0x130, 0, 400, 0x37, 0x02, 0x01);
  telnetshell::ModuleInfo sensor = sensor_info(0x140, 0x240, 500, 0, 0x120);
  sensor.owner_slot = 0;
  g_data.modules = {a, b, orphan, c, sensor};
}

// `force_ask` and `reset_tfbus`: the CLU texts (reset_tfbus prints argc, an unparsable number, the usages) and the
// emulated modules they reach: all modules of the pool for the broadcast (no argument or (uint8) 255), one module by
// its local address (pool index + 1, (uint8) of the number), none for an address without a module.
void test_tfbus_requests()
{
  tfbus_pool();
  TEST_ASSERT_EQUAL_STRING("Sending request: TFB_REQ_FORCE_GET_STATUS to all devices\n", run("force_ask").c_str());
  TEST_ASSERT_EQUAL_INT(3, static_cast<int>(g_data.forced.size()));
  TEST_ASSERT_EQUAL_UINT32(100000006, g_data.forced[0]);
  TEST_ASSERT_EQUAL_UINT32(100000005, g_data.forced[1]);
  TEST_ASSERT_EQUAL_UINT32(300, g_data.forced[2]);
  g_data.forced.clear();
  TEST_ASSERT_EQUAL_STRING("Sending request: TFB_REQ_FORCE_GET_STATUS do device 2\n", run("force_ask 2").c_str());
  TEST_ASSERT_EQUAL_STRING("Sending request: TFB_REQ_FORCE_GET_STATUS do device 259\n", run("force_ask 259").c_str());
  TEST_ASSERT_EQUAL_STRING("Sending request: TFB_REQ_FORCE_GET_STATUS do device 4\n", run("force_ask 4").c_str());
  TEST_ASSERT_EQUAL_STRING("Sending request: TFB_REQ_FORCE_GET_STATUS do device 0\n", run("force_ask 0").c_str());
  TEST_ASSERT_EQUAL_INT(2, static_cast<int>(g_data.forced.size()));
  TEST_ASSERT_EQUAL_UINT32(100000005, g_data.forced[0]);
  TEST_ASSERT_EQUAL_UINT32(300, g_data.forced[1]);
  g_data.forced.clear();
  run("force_ask 255");
  TEST_ASSERT_EQUAL_INT(3, static_cast<int>(g_data.forced.size()));
  TEST_ASSERT_EQUAL_STRING("Cannot parse string as number x\n", run("force_ask x").c_str());
  TEST_ASSERT_EQUAL_STRING("Reset reqest to all devices on tfbus\n", run("reset_tfbus").c_str());
  TEST_ASSERT_EQUAL_INT(3, static_cast<int>(g_data.resets.size()));
  g_data.resets.clear();
  TEST_ASSERT_EQUAL_STRING("Reset to TFBUS local address 2 \n", run("reset_tfbus 1").c_str());
  TEST_ASSERT_EQUAL_INT(1, static_cast<int>(g_data.resets.size()));
  TEST_ASSERT_EQUAL_UINT32(100000006, g_data.resets[0]);
  TEST_ASSERT_EQUAL_STRING("Cannot parse string as number 1a\n", run("reset_tfbus 1a").c_str());
  TEST_ASSERT_EQUAL_INT(1, static_cast<int>(g_data.resets.size()));
  TEST_ASSERT_EQUAL_STRING("Usage: Perform reset on TFBUS module. Two opitions are available\nNo parameter: sending "
                           "reset to all TFBUS devices\nOne parameter: sending reset to particular TFBUS device "
                           "(number from 0-255)",
                           run("help reset_tfbus").c_str());
}

// TFBus_ver_request: GET_VER for a TF-Bus 2.0 module (mclass 9 excluded, mtype 2 with mclass >= 10) and a SmartPanel
// (mclass 3) with firmware 5..8; nothing for other modules.
void test_get_ver_sent()
{
  TEST_ASSERT_TRUE(telnetshell::get_ver_sent(module_info(0, 0, 1, 0x1e, 2, 2)));
  TEST_ASSERT_TRUE(telnetshell::get_ver_sent(module_info(0, 0, 1, 10, 2, 0)));
  TEST_ASSERT_FALSE(telnetshell::get_ver_sent(module_info(0, 0, 1, 9, 2, 0)));
  TEST_ASSERT_FALSE(telnetshell::get_ver_sent(module_info(0, 0, 1, 9, 1, 0)));
  TEST_ASSERT_FALSE(telnetshell::get_ver_sent(module_info(0, 0, 1, 0x1e, 1, 2)));
  TEST_ASSERT_FALSE(telnetshell::get_ver_sent(module_info(0, 0, 1, 3, 3, 4)));
  TEST_ASSERT_TRUE(telnetshell::get_ver_sent(module_info(0, 0, 1, 3, 3, 5)));
  TEST_ASSERT_TRUE(telnetshell::get_ver_sent(module_info(0, 0, 1, 3, 3, 8)));
  TEST_ASSERT_FALSE(telnetshell::get_ver_sent(module_info(0, 0, 1, 3, 3, 9)));
  TEST_ASSERT_FALSE(telnetshell::get_ver_sent(module_info(0, 0, 1, 4, 2, 2)));
}

// `tfbus_ver` prints one "Module: %d, Version v%d.%d.%d" line per module of the pool that gets GET_VER, in the pool
// order, one per job step; a module without an object and the 1-Wire sensors are not in the TF-Bus pool.
void test_tfbus_ver_lines()
{
  tfbus_pool();
  TEST_ASSERT_EQUAL_STRING("Module: 100000006, Version v7.0.3\nModule: 100000005, Version v2.0.2\n"
                           "Module: 300, Version v1.2.13\n",
                           run("tfbus_ver").c_str());
  TEST_ASSERT_EQUAL_INT(4, g_steps);
  TEST_ASSERT_EQUAL_STRING("tfbus_ver\n", run("tfbus_ver help short").c_str());
}

// The catalogue version text of a module type gives its GET_VER bytes; anything else is refused.
void test_parse_fw_version()
{
  std::uint8_t a = 0;
  std::uint8_t b = 0;
  std::uint8_t c = 0;
  TEST_ASSERT_TRUE(telnetshell::parse_fw_version("1.2.13", a, b, c));
  TEST_ASSERT_EQUAL_UINT8(1, a);
  TEST_ASSERT_EQUAL_UINT8(2, b);
  TEST_ASSERT_EQUAL_UINT8(13, c);
  TEST_ASSERT_TRUE(telnetshell::parse_fw_version("255.0.255", a, b, c));
  TEST_ASSERT_FALSE(telnetshell::parse_fw_version("256.0.1", a, b, c));
  TEST_ASSERT_FALSE(telnetshell::parse_fw_version("1.2", a, b, c));
  TEST_ASSERT_FALSE(telnetshell::parse_fw_version("1.2.3.4", a, b, c));
  TEST_ASSERT_FALSE(telnetshell::parse_fw_version("1..3", a, b, c));
  TEST_ASSERT_FALSE(telnetshell::parse_fw_version("", a, b, c));
  TEST_ASSERT_FALSE(telnetshell::parse_fw_version(nullptr, a, b, c));
}

// msg_debug blocks: received and sent headers, the "%s" text up to the first NUL, the tail; key and IV bytes are
// printed as they are (operator 2026-10-17: nothing masked), a NUL among them ends the text like the CLU printf.
void test_msg_debug_text()
{
  const std::string frame = "resp:192.168.1.2:0000002a:OK";
  telnetshell::msg_debug_write(kOut, false, reinterpret_cast<const std::uint8_t *>(frame.data()), frame.size());
  TEST_ASSERT_EQUAL_STRING(("MSG rcv <- \n" + frame + " \n-------\n").c_str(), g_out.c_str());
  TEST_ASSERT_EQUAL_UINT32(g_out.size() + 1, telnetshell::msg_debug_size(
                                                 reinterpret_cast<const std::uint8_t *>(frame.data()), frame.size()));
  g_out.clear();
  const std::uint8_t cut[] = {'a', 'b', 0, 'c'};
  telnetshell::msg_debug_write(kOut, true, cut, sizeof cut);
  TEST_ASSERT_EQUAL_STRING("MSG send -> \nab \n-------\n", g_out.c_str());
  g_out.clear();
  std::string key = "req_set_key:192.168.1.2:00000001:";
  key.resize(33, '.');
  std::string secret(45, 'K');
  secret[3] = '\0';
  const std::string raw = key + secret;
  telnetshell::msg_debug_write(kOut, false, reinterpret_cast<const std::uint8_t *>(raw.data()), raw.size());
  TEST_ASSERT_EQUAL_STRING(("MSG rcv <- \n" + key + "KKK \n-------\n").c_str(), g_out.c_str());
  g_out.clear();
  const std::string answer = std::string(32, 'P') + ":" + std::string(16, 'V') + ":resp_discovery_clu:05f5e102:aabb";
  telnetshell::msg_debug_write(kOut, true, reinterpret_cast<const std::uint8_t *>(answer.data()), answer.size());
  TEST_ASSERT_EQUAL_STRING(("MSG send -> \n" + answer + " \n-------\n").c_str(), g_out.c_str());
}

// MD5 of the update check against the RFC 1321 vectors, also fed in pieces across a block boundary.
void test_md5_vectors()
{
  const auto hex = [](const char *text) {
    telnetshell::Md5 md5;
    md5.update(reinterpret_cast<const std::uint8_t *>(text), std::strlen(text));
    std::uint8_t out[16];
    md5.finish(out);
    char str[33];
    for (int i = 0; i < 16; ++i)
    {
      std::snprintf(str + 2 * i, 3, "%02x", out[i]);
    }
    return std::string(str);
  };
  TEST_ASSERT_EQUAL_STRING("d41d8cd98f00b204e9800998ecf8427e", hex("").c_str());
  TEST_ASSERT_EQUAL_STRING("900150983cd24fb0d6963f7d28e17f72", hex("abc").c_str());
  TEST_ASSERT_EQUAL_STRING("57edf4a22be3c955ac49da2e2107b67a",
                           hex("12345678901234567890123456789012345678901234567890123456789012345678901234567890")
                               .c_str());
  const std::string text = "12345678901234567890123456789012345678901234567890123456789012345678901234567890";
  telnetshell::Md5 md5;
  md5.update(reinterpret_cast<const std::uint8_t *>(text.data()), 60);
  md5.update(reinterpret_cast<const std::uint8_t *>(text.data()) + 60, 20);
  std::uint8_t out[16];
  md5.finish(out);
  TEST_ASSERT_EQUAL_HEX8(0x57, out[0]);
  TEST_ASSERT_EQUAL_HEX8(0x7a, out[15]);
}

// strtoul(.., 16) of the header fields and the header layout (class, type, hardware, length, hash).
void test_update_header()
{
  TEST_ASSERT_EQUAL_UINT32(0x1e, telnetshell::strtoul16("1e"));
  TEST_ASSERT_EQUAL_UINT32(0, telnetshell::strtoul16("0x"));
  TEST_ASSERT_EQUAL_UINT32(0xab, telnetshell::strtoul16("0xab"));
  TEST_ASSERT_EQUAL_UINT32(15, telnetshell::strtoul16(" +f"));
  TEST_ASSERT_EQUAL_UINT32(0xffffffffu, telnetshell::strtoul16("-1"));
  TEST_ASSERT_EQUAL_UINT32(0, telnetshell::strtoul16("zz"));
  TEST_ASSERT_EQUAL_UINT32(0x12, telnetshell::strtoul16("12g4"));
  const char *text = "1e0201000000280123456789abcdef0011223344556677";
  std::uint8_t raw[telnetshell::kUpdateHeaderLen];
  std::memcpy(raw, text, sizeof raw);
  const telnetshell::UpdateHeader h = telnetshell::parse_update_header(raw);
  TEST_ASSERT_EQUAL_UINT8(0x1e, h.dev_class);
  TEST_ASSERT_EQUAL_UINT8(0x02, h.dev_type);
  TEST_ASSERT_EQUAL_UINT8(0x01, h.dev_hw);
  TEST_ASSERT_EQUAL_UINT32(0x28, h.len);
  TEST_ASSERT_EQUAL_HEX8(0x01, h.hash[0]);
  TEST_ASSERT_EQUAL_HEX8(0xef, h.hash[7]);
  TEST_ASSERT_EQUAL_HEX8(0x77, h.hash[15]);
}

// a:\TFBUS_UPDATE.FW with `payload` after a header for IO_MODULE_DIN_8 whose hash is right (or broken).
void add_update_file(const std::string &payload, bool good_hash)
{
  telnetshell::Md5 md5;
  md5.update(reinterpret_cast<const std::uint8_t *>(payload.data()), payload.size());
  std::uint8_t hash[16];
  md5.finish(hash);
  char header[telnetshell::kUpdateHeaderLen + 1];
  int n = std::snprintf(header, sizeof header, "1e0201%08x", static_cast<unsigned>(payload.size()));
  for (int i = 0; i < 16; ++i)
  {
    const unsigned b = good_hash || i != 3 ? hash[i] : hash[i] ^ 0x01u;
    n += std::snprintf(header + n, sizeof header - static_cast<std::size_t>(n), "%02x", b);
  }
  g_data.files.push_back({Volume::A, "TFBUS_UPDATE.FW", std::string(header, telnetshell::kUpdateHeaderLen) + payload});
}

// `update`: no file, a file shorter than the header or a wrong hash -> nothing at all; a valid file -> one line per
// 16-byte write (the first four bytes, a short last write zero-padded, a read of 0 ends the writes), the file closed
// and the panel restarted after the output; the argument is not read.
void test_update_dialogue()
{
  TEST_ASSERT_EQUAL_STRING("", run("update").c_str());
  g_data.files.push_back({Volume::A, "TFBUS_UPDATE.FW", "1e02"});
  TEST_ASSERT_EQUAL_STRING("", run("update").c_str());
  g_data.files.pop_back();
  std::string payload;
  for (int i = 0; i < 40; ++i)
  {
    payload.push_back(static_cast<char>(i));
  }
  add_update_file(payload, false);
  TEST_ASSERT_EQUAL_STRING("", run("update").c_str());
  TEST_ASSERT_EQUAL_INT(0, g_data.restarts_later);
  TEST_ASSERT_EQUAL_INT(g_data.opens, g_data.closes);
  g_data.files.pop_back();
  add_update_file(payload, true);
  TEST_ASSERT_EQUAL_STRING("0 - 1 - 2 - 3\n10 - 11 - 12 - 13\n20 - 21 - 22 - 23\n", run("update IO8").c_str());
  TEST_ASSERT_EQUAL_INT(1, g_data.restarts_later);
  TEST_ASSERT_EQUAL_INT(g_data.opens, g_data.closes);
  g_data.files.pop_back();
  add_update_file(std::string("\xab\x01\x02\x03") + std::string(28, 'x'), true);
  TEST_ASSERT_EQUAL_STRING("ab - 1 - 2 - 3\n78 - 78 - 78 - 78\n", run("update").c_str());
  TEST_ASSERT_EQUAL_INT(2, g_data.restarts_later);
  g_data.files.pop_back();
  add_update_file("\x05\x06", true);
  TEST_ASSERT_EQUAL_STRING("5 - 6 - 0 - 0\n", run("update").c_str());
}

// Z-Wave without a controller: the empty node table, the request texts, the failures, the data checks of `zws`.
void test_zwave_stubs()
{
  TEST_ASSERT_EQUAL_STRING("  ID |    S/N     |    OM type   | Manuf. ID | Type. ID | Prod. ID | Driver type\n"
                           "-----+------------+--------------+-----------+----------+----------+"
                           "--------------------------------------\n",
                           run("zwls").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage:\n\tzwls - lists all known Z-Wave nodes\n", run("help zwls").c_str());
  TEST_ASSERT_EQUAL_STRING(" Set Z-wave SUC\n", run("zw_suc").c_str());
  TEST_ASSERT_EQUAL_STRING(" Set Z-wave replicate\n", run("zw_replicate").c_str());
  TEST_ASSERT_EQUAL_STRING(" Stop Z-wave replicate\n", run("zw_replicate_stop").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage:\n\tzwrm NODE_ID - forces a Z-Wave module node removal\n", run("zwrm").c_str());
  TEST_ASSERT_EQUAL_STRING("Failed to remove node 44\n", run("zwrm 300").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage:\n\tzw_route NODE_ID REPETER0 REPETER1 REPETER2 REPETER3 SPEED"
                           " - sets route to node\n",
                           run("zw_route 1 2").c_str());
  TEST_ASSERT_EQUAL_STRING("Failed to set route for node 5\n", run("zw_route 5 1 2 3 4 1").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage:\n\tzws NODE_ID TIMEOUT DATA - sends and receives data from a Z-Wave node\n",
                           run("zws 5").c_str());
  TEST_ASSERT_EQUAL_STRING("Data string length must be a multiple of 2\n", run("zws 5 abc").c_str());
  TEST_ASSERT_EQUAL_STRING("Data string must be a hex string (e.g. 010203DEADBEEF)\n", run("zws 5 zz").c_str());
  TEST_ASSERT_EQUAL_STRING("Sending 2 bytes to node 5:\n  01 FF \nFailed to enqueue data\n",
                           run("zws 5 01ff").c_str());
  TEST_ASSERT_EQUAL_STRING("Sending 1 bytes to node 5 endpoint 3:\n  0A \nFailed to enqueue data\n",
                           run("zws 5 0a 3").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("restore_nvm").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("restore_nvm help short").c_str());
}

// `copy`: the usage, a copy across volumes in several steps (nothing printed), the open errors.
void test_copy()
{
  TEST_ASSERT_EQUAL_STRING("Error, invalid number of parameters\nUsage: copy <source> <dest>\n"
                           "   <source> = source file to copy\n   <dest>   = name of new file\n",
                           run("copy x").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("copy USER_SCRIPT.LUA m:\\COPY.LUA").c_str());
  TEST_ASSERT_TRUE(g_steps > 1);
  TEST_ASSERT_TRUE(g_data.find(Volume::M, "COPY.LUA") >= 0);
  TEST_ASSERT_EQUAL_STRING("Error, unable to open source file\n", run("copy NOPE.LUA X.LUA").c_str());
  TEST_ASSERT_EQUAL_STRING("Error, unable to open source file\n", run("copy b:\\MAIN.LUA X.LUA").c_str());
  TEST_ASSERT_EQUAL_STRING("Error, unable to create destination file\n", run("copy MAIN.LUA CONFIG.JSON").c_str());
  TEST_ASSERT_EQUAL_STRING("Error, unable to create destination file\n", run("copy MAIN.LUA b:\\X.LUA").c_str());
  g_data.copy_no_memory = true;
  TEST_ASSERT_EQUAL_STRING("Error, unable to allocate memory for paths\n", run("copy MAIN.LUA X.LUA").c_str());
}

// A copy that a closed session ends drops its temporary file.
void test_copy_abort()
{
  g_ctx = telnetshell::Context{};
  g_ctx.out = kOut;
  g_ctx.table = telnetshell::commands();
  g_ctx.data = &g_data;
  char line[] = "copy MAIN.LUA NEW.LUA";
  telnetshell::dispatch(g_ctx, line);
  TEST_ASSERT_TRUE(telnetshell::job_active(g_ctx));
  telnetshell::job_abort(g_ctx);
  TEST_ASSERT_EQUAL_INT(1, g_data.copy_aborts);
  TEST_ASSERT_FALSE(telnetshell::job_active(g_ctx));
}

// `del`, `ren`, `mkdir` and `rmdir` with their CLU texts.
void test_del_ren_dirs()
{
  TEST_ASSERT_EQUAL_STRING("Error, invalid number of parameters\nUsage: del <file>\n"
                           "   <file> = name of file to delete\n",
                           run("del").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("del main.lua").c_str());
  TEST_ASSERT_TRUE(g_data.find(Volume::A, "MAIN.LUA") < 0);
  TEST_ASSERT_EQUAL_STRING("Error deleting file main.lua\n", run("del main.lua").c_str());
  TEST_ASSERT_EQUAL_STRING("Error, file system not mounted\n", run("del b:\\X").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("ren CONFIG.TXT NEW.TXT").c_str());
  TEST_ASSERT_TRUE(g_data.find(Volume::A, "NEW.TXT") >= 0);
  TEST_ASSERT_EQUAL_STRING("Error, rename is possible only within one device\n",
                           run("ren a:\\NEW.TXT m:\\X").c_str());
  TEST_ASSERT_EQUAL_STRING("Error renaming file NOPE\n", run("ren NOPE A").c_str());
  TEST_ASSERT_EQUAL_STRING("Error renaming file NEW.TXT\n", run("ren NEW.TXT USER_SCRIPT.LUA").c_str());
  TEST_ASSERT_EQUAL_STRING("Error, file system not mounted\n", run("ren b:\\A b:\\B").c_str());
  TEST_ASSERT_EQUAL_STRING("Error, file system not mounted\n", run("mkdir b:\\X").c_str());
  TEST_ASSERT_EQUAL_STRING("Error removing directory a:\\X\n", run("rmdir X").c_str());
  TEST_ASSERT_EQUAL_STRING("Error, file system not mounted\n", run("rmdir b:\\X").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage: rmdir <directory>\n   <directory> = name of directory to remove\n",
                           run("help rmdir").c_str());
}

// `mkdir` creates below an existing directory only and never twice or over a file; `rmdir` removes an empty
// directory, not a file, a non-empty one, the root or the MFS current directory; `del` refuses a directory; `ren`
// renames and moves files and directories within the volume.
void test_mkdir_rmdir()
{
  TEST_ASSERT_EQUAL_STRING("", run("mkdir sub").c_str());
  TEST_ASSERT_TRUE(g_data.dir_exists(Volume::A, "SUB"));
  TEST_ASSERT_EQUAL_STRING("Error creating directory SUB\n", run("mkdir SUB").c_str());
  TEST_ASSERT_EQUAL_STRING("Error creating directory MAIN.LUA\n", run("mkdir MAIN.LUA").c_str());
  TEST_ASSERT_EQUAL_STRING("Error creating directory NOPE\\X\n", run("mkdir NOPE\\X").c_str());
  TEST_ASSERT_EQUAL_STRING("Error creating directory \\\n", run("mkdir \\").c_str());
  TEST_ASSERT_EQUAL_STRING("Error creating directory A*B\n", run("mkdir A*B").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("mkdir m:\\LOGS").c_str());
  TEST_ASSERT_TRUE(g_data.dir_exists(Volume::M, "LOGS"));
  TEST_ASSERT_EQUAL_STRING("", run("mkdir a:/sub/inner").c_str());
  TEST_ASSERT_EQUAL_STRING("Error deleting file SUB\n", run("del SUB").c_str());
  TEST_ASSERT_EQUAL_STRING("Error removing directory a:\\SUB\n", run("rmdir SUB").c_str());
  TEST_ASSERT_EQUAL_STRING("Error removing directory a:\\MAIN.LUA\n", run("rmdir MAIN.LUA").c_str());
  TEST_ASSERT_EQUAL_STRING("Error removing directory a:\\\n", run("rmdir \\").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("ren MAIN.LUA SUB\\INNER\\MAIN.LUA").c_str());
  TEST_ASSERT_TRUE(g_data.find(Volume::A, "SUB/INNER/MAIN.LUA") >= 0);
  TEST_ASSERT_EQUAL_STRING("Error renaming file CONFIG.TXT\n", run("ren CONFIG.TXT NOPE\\C.TXT").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("ren SUB TOP").c_str());
  TEST_ASSERT_TRUE(g_data.find(Volume::A, "TOP/INNER/MAIN.LUA") >= 0);
  TEST_ASSERT_EQUAL_STRING("", run("del TOP\\INNER\\MAIN.LUA").c_str());
  // The shell directory becomes the MFS current directory in rmdir, so it cannot be removed.
  run("cd TOP\\INNER");
  TEST_ASSERT_EQUAL_STRING("Error removing directory a:\\TOP\\INNER\n", run("rmdir \\TOP\\INNER").c_str());
  TEST_ASSERT_EQUAL_STRING("\\TOP\\INNER", g_mfs.dir[0]);
  run("cd \\");
  TEST_ASSERT_EQUAL_STRING("", run("rmdir top\\inner").c_str());
  TEST_ASSERT_FALSE(g_data.dir_exists(Volume::A, "TOP/INNER"));
  TEST_ASSERT_EQUAL_STRING("", run("rmdir a:\\TOP").c_str());
  TEST_ASSERT_EQUAL_STRING("", run("rmdir m:\\LOGS").c_str());
  TEST_ASSERT_FALSE(g_data.dir_exists(Volume::M, "LOGS"));
}

// `format`: the usage, an unknown drive, the format of m: without a question, a label (stored in the 8.3 form and shown
// by `dir`), a format without a label removes it, a failure.
void test_format()
{
  TEST_ASSERT_EQUAL_STRING("Error, invalid number of parameters\nUsage: format <drive:> [<volume label>]\n"
                           "   <drive:> = specifies the drive name (followed by a colon)\n"
                           "   <volume label>  = specifies the volume label\n",
                           run("format").c_str());
  TEST_ASSERT_EQUAL_STRING("Error, file system b: not found\n", run("format b:").c_str());
  TEST_ASSERT_EQUAL_STRING("\nFormating...\nDone. Volume name is \nFree disk space: 2 MB\n", run("format m:").c_str());
  TEST_ASSERT_TRUE(g_data.find(Volume::M, "DIAGNOSTIC_PACK.JSON") < 0);
  TEST_ASSERT_TRUE(g_data.find(Volume::A, "MAIN.LUA") >= 0);
  TEST_ASSERT_EQUAL_STRING("\nFormating...\nDone. Volume name is PANEL      \nFree disk space: 2 MB\n",
                           run("format a: panel").c_str());
  TEST_ASSERT_EQUAL_STRING("PANEL      ", g_data.labels[0].c_str());
  TEST_ASSERT_EQUAL_STRING("PANEL               0 00-00-1980 00:00:00    V   PANEL\r\n", run("dir").c_str());
  TEST_ASSERT_EQUAL_STRING("\nFormating...\nDone. Volume name is \nFree disk space: 2 MB\n", run("format a:").c_str());
  TEST_ASSERT_EQUAL_STRING("", g_data.labels[0].c_str());
  g_data.format_ok = false;
  TEST_ASSERT_EQUAL_STRING("\nFormating...\nError while formatting: 0xffffffff\n", run("format a:").c_str());
}

// MFS_Expand_dotfile: upper case, padding, the extension after '.', a base longer than 8 runs into the extension, a
// leading '.', the 0xE5 escape; MFS_Compress_nondotfile gives the `dir` name.
void test_label_expand_compress()
{
  char l[telnetshell::kLabelLen + 1];
  char n[telnetshell::kLabelLen + 2];
  telnetshell::expand_label("panel", l);
  TEST_ASSERT_EQUAL_STRING("PANEL      ", l);
  telnetshell::compress_label(l, n);
  TEST_ASSERT_EQUAL_STRING("PANEL", n);
  telnetshell::expand_label("my.lab", l);
  TEST_ASSERT_EQUAL_STRING("MY      LAB", l);
  telnetshell::compress_label(l, n);
  TEST_ASSERT_EQUAL_STRING("MY.LAB", n);
  telnetshell::expand_label("verylonglabel", l);
  TEST_ASSERT_EQUAL_STRING("VERYLONGLAB", l);
  telnetshell::expand_label("a.b.c", l);
  TEST_ASSERT_EQUAL_STRING("A       B  ", l);
  telnetshell::expand_label(".x", l);
  TEST_ASSERT_EQUAL_STRING(".X         ", l);
  telnetshell::expand_label("\xe5z", l);
  TEST_ASSERT_EQUAL_HEX8(0x05, static_cast<std::uint8_t>(l[0]));
}

// The `dir` search attribute and MFS_Attribute_match for the volume entry and a plain file.
void test_dir_attr_match()
{
  using telnetshell::attr_match;
  using telnetshell::dir_search_attr;
  TEST_ASSERT_EQUAL_HEX8(0x00, dir_search_attr("m"));
  TEST_ASSERT_EQUAL_HEX8(0x08, dir_search_attr("v"));
  TEST_ASSERT_EQUAL_HEX8(0x80, dir_search_attr("a*"));
  TEST_ASSERT_EQUAL_HEX8(0x29, dir_search_attr("arv"));
  TEST_ASSERT_TRUE(attr_match(0x08, 0x00));
  TEST_ASSERT_TRUE(attr_match(0x08, 0x08));
  TEST_ASSERT_TRUE(attr_match(0x08, 0x80));
  TEST_ASSERT_TRUE(attr_match(0x08, 0x09));
  TEST_ASSERT_FALSE(attr_match(0x08, 0x10));
  TEST_ASSERT_FALSE(attr_match(0x08, 0x20));
  TEST_ASSERT_FALSE(attr_match(0x00, 0x08));
  TEST_ASSERT_TRUE(attr_match(0x0f, 0x0f));
  TEST_ASSERT_FALSE(attr_match(0x02, 0x00));
  TEST_ASSERT_TRUE(attr_match(0x10, 0x10));
  TEST_ASSERT_TRUE(attr_match(0x21, 0x61));
  TEST_ASSERT_FALSE(attr_match(0x20, 0x61));
}

// `dir` lists the label first in every format when the search accepts it and the spec matches; not for 'd' or a spec
// that does not match.
void test_dir_label_entry()
{
  g_data.labels[0] = "MY      LAB";
  const std::string all = run("dir");
  TEST_ASSERT_EQUAL_INT(0, static_cast<int>(all.find("MY.LAB              0 00-00-1980 00:00:00    V   MY.LAB\r\n")));
  TEST_ASSERT_EQUAL_STRING("MY.LAB\r\n", run("dir *.* fv").c_str());
  TEST_ASSERT_EQUAL_INT(0, static_cast<int>(run("dir *.* *f").find("MY.LAB\r\nMAIN.LUA\r\n")));
  TEST_ASSERT_TRUE(run("dir *.* df").find("MY.LAB") == std::string::npos);
  TEST_ASSERT_TRUE(run("dir *.lua f").find("MY.LAB") == std::string::npos);
  run("mkdir SUB");
  TEST_ASSERT_TRUE(run("dir SUB\\*.* f").find("MY.LAB") == std::string::npos);
}

// The unit loop of Shell_format: 1024 stays bytes, above it the next unit; 1048577 shifts once to 1024 and stays kB.
void test_disk_size_units()
{
  const std::uint64_t values[] = {0, 1024, 1025, 1048577, 5ull << 40};
  const char *texts[] = {"0 bytes\n", "1024 bytes\n", "1 kB\n", "1024 kB\n", "5 TB\n"};
  for (std::size_t i = 0; i < 5; ++i)
  {
    g_out.clear();
    telnetshell::print_disk_size(kOut, values[i]);
    TEST_ASSERT_EQUAL_STRING(texts[i], g_out.c_str());
  }
}

// A session runs a streaming command without the prompt until its last step, takes no command meanwhile (busy),
// then prints the prompt.
void test_session_stream_then_prompt()
{
  telnetshell::Session s;
  s.set_provider(&g_data);
  s.open(telnetshell::Credentials{"admin", "pw"}, kOut);
  type(s, "admin\npw\n");
  g_out.clear();
  type(s, "read CONFIG.TXT\n");
  TEST_ASSERT_TRUE(s.busy());
  TEST_ASSERT_EQUAL_STRING("Reading from CONFIG.TXT:\n", g_out.c_str());
  s.pump();
  TEST_ASSERT_FALSE(s.busy());
  TEST_ASSERT_EQUAL_STRING(("Reading from CONFIG.TXT:\n" + kConfigTxt + "\xff\nDone.\na:\\> ").c_str(), g_out.c_str());
}

// Closing a session during a stream ends the job and closes the file once.
void test_session_close_aborts_stream()
{
  telnetshell::Session s;
  s.set_provider(&g_data);
  s.open(telnetshell::Credentials{"admin", "pw"}, kOut);
  type(s, "admin\npw\nhexdump a:\\MAIN.LUA\n");
  s.pump();
  TEST_ASSERT_TRUE(s.busy());
  s.close();
  TEST_ASSERT_FALSE(s.busy());
  TEST_ASSERT_EQUAL_INT(1, g_data.closes);
  s.close();
  TEST_ASSERT_EQUAL_INT(1, g_data.closes);
}

// Output bounds: every job step writes at most kStepOutputMax characters (the longest dir line with a name of
// kFileNameMax, a 1-Wire lsmod line, a hexdump line, a read chunk with "Done"), and the longest one-call output
// (`help`, the ipconfig usage) stays within kSyncOutputMax.
void test_output_bounds()
{
  const std::string long_name(telnetshell::kFileNameMax, 'N');
  g_data.files = {{Volume::A, long_name, std::string(300, 'z')}};
  g_data.modules = {sensor_info(0xffffffffu, 0xffffffffu, 0xffffffffu, 0xff, 0xffffffffu)};
  g_data.items = {{true, {0xffffffffu, 0xffffffffu, 0xff, 0xff, 0xffffffffu, 0xff}}};
  const std::string lines[] = {"dir", "dir *.* u", "lsmod", "hexdump a:\\" + long_name, "read " + long_name};
  for (const std::string &line : lines)
  {
    g_out.clear();
    g_ctx = telnetshell::Context{};
    g_ctx.out = kOut;
    g_ctx.table = telnetshell::commands();
    g_ctx.data = &g_data;
    char buf[telnetshell::kLineMax + 1];
    std::snprintf(buf, sizeof buf, "%s", line.c_str());
    telnetshell::dispatch(g_ctx, buf);
    TEST_ASSERT_TRUE(telnetshell::job_active(g_ctx));
    while (telnetshell::job_active(g_ctx))
    {
      const std::size_t before = g_out.size();
      telnetshell::job_step(g_ctx);
      TEST_ASSERT_TRUE(g_out.size() - before <= telnetshell::kStepOutputMax);
    }
  }
  TEST_ASSERT_TRUE(run("help").size() <= telnetshell::kSyncOutputMax);
  TEST_ASSERT_TRUE(run("ipconfig 5").size() <= telnetshell::kSyncOutputMax);
  g_data.mem_info = {0xffffffffu, 0xffffffffu, 0xffffffffu, -2147483647 - 1, true, 0xffffffffffffffffull};
  TEST_ASSERT_TRUE(run("mem").size() <= telnetshell::kSyncOutputMax);
}

// Runs the tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_cls_form_feed);
  RUN_TEST(test_dir_line_with_write_time);
  RUN_TEST(test_fat_stamp_and_month_names);
  RUN_TEST(test_cls_usage);
  RUN_TEST(test_version_prints_versions);
  RUN_TEST(test_version_usage);
  RUN_TEST(test_getsn_prints_serial);
  RUN_TEST(test_getsn_usage);
  RUN_TEST(test_mem_capture_numbers);
  RUN_TEST(test_mem_panel_numbers);
  RUN_TEST(test_mem_flash_errors);
  RUN_TEST(test_mem_test_file);
  RUN_TEST(test_mem_usage);
  RUN_TEST(test_netstat_prints_nothing);
  RUN_TEST(test_ipconfig_status);
  RUN_TEST(test_ipconfig_not_initialized);
  RUN_TEST(test_ipconfig_wrong_device);
  RUN_TEST(test_ipconfig_unknown_subcommand);
  RUN_TEST(test_ipconfig_staticip);
  RUN_TEST(test_ipconfig_staticip_results);
  RUN_TEST(test_ipconfig_dhcp);
  RUN_TEST(test_ipconfig_dhcp_wait);
  RUN_TEST(test_ipconfig_dhcp_job_steps);
  RUN_TEST(test_ipconfig_unbind);
  RUN_TEST(test_ipconfig_dns);
  RUN_TEST(test_ipconfig_task);
  RUN_TEST(test_ipconfig_other_subcommands);
  RUN_TEST(test_ipconfig_phyinfo_ethernet);
  RUN_TEST(test_ipconfig_phyinfo_w5500);
  RUN_TEST(test_ipconfig_phyinfo_w5500_unread);
  RUN_TEST(test_clu_parse_ip);
  RUN_TEST(test_clu_parse_mac);
  RUN_TEST(test_net_info_not_connected);
  RUN_TEST(test_net_info_bind_modes);
  RUN_TEST(test_net_info_override);
  RUN_TEST(test_ipconfig_status_override);
  RUN_TEST(test_parse_ipv4_limits);
  RUN_TEST(test_parse_mac);
  RUN_TEST(test_lsmod_lists_modules);
  RUN_TEST(test_tfbus_item_table);
  RUN_TEST(test_lsmod_empty);
  RUN_TEST(test_lsmod_usage);
  RUN_TEST(test_diagnostic_pack_prints_file);
  RUN_TEST(test_diagnostic_pack_missing_and_usage);
  RUN_TEST(test_split_device);
  RUN_TEST(test_rel_to_abs);
  RUN_TEST(test_volume_dir_and_file);
  RUN_TEST(test_paths_never_leave_volume);
  RUN_TEST(test_wildcard_match);
  RUN_TEST(test_short_name);
  RUN_TEST(test_cd_changes_device_and_prompt);
  RUN_TEST(test_cd_paths);
  RUN_TEST(test_cd_into_directories);
  RUN_TEST(test_session_share_mfs);
  RUN_TEST(test_cd_parameter_count);
  RUN_TEST(test_dir_default_format);
  RUN_TEST(test_dir_formats);
  RUN_TEST(test_dir_volume_and_pattern);
  RUN_TEST(test_dir_empty_name);
  RUN_TEST(test_expand_83);
  RUN_TEST(test_dir_subdirectory);
  RUN_TEST(test_dir_missing_current_directory);
  RUN_TEST(test_dir_usage);
  RUN_TEST(test_read_whole_file);
  RUN_TEST(test_read_count_and_seek);
  RUN_TEST(test_read_seek_limits);
  RUN_TEST(test_read_open_errors);
  RUN_TEST(test_read_argument_errors);
  RUN_TEST(test_read_chunk_boundaries);
  RUN_TEST(test_hexdump_partial_lines);
  RUN_TEST(test_hexdump_line_boundaries);
  RUN_TEST(test_hexdump_errors_and_usage);
  RUN_TEST(test_hexdump_relative_to_mfs_dir);
  RUN_TEST(test_sendto);
  RUN_TEST(test_sendto_payload);
  RUN_TEST(test_sendto_count_bound);
  RUN_TEST(test_tftpd_start_stop);
  RUN_TEST(test_boot_and_reset);
  RUN_TEST(test_mount);
  RUN_TEST(test_testcr);
  RUN_TEST(test_set_key);
  RUN_TEST(test_setsn);
  RUN_TEST(test_atoi32);
  RUN_TEST(test_test_gen_cert_update);
  RUN_TEST(test_debug_switches);
  RUN_TEST(test_killme);
  RUN_TEST(test_tfbus_requests);
  RUN_TEST(test_get_ver_sent);
  RUN_TEST(test_tfbus_ver_lines);
  RUN_TEST(test_md5_vectors);
  RUN_TEST(test_parse_fw_version);
  RUN_TEST(test_msg_debug_text);
  RUN_TEST(test_update_header);
  RUN_TEST(test_update_dialogue);
  RUN_TEST(test_zwave_stubs);
  RUN_TEST(test_copy);
  RUN_TEST(test_copy_abort);
  RUN_TEST(test_del_ren_dirs);
  RUN_TEST(test_mkdir_rmdir);
  RUN_TEST(test_ren_move_keeps_name);
  RUN_TEST(test_format);
  RUN_TEST(test_label_expand_compress);
  RUN_TEST(test_dir_attr_match);
  RUN_TEST(test_dir_label_entry);
  RUN_TEST(test_disk_size_units);
  RUN_TEST(test_session_stream_then_prompt);
  RUN_TEST(test_session_close_aborts_stream);
  RUN_TEST(test_output_bounds);
  return UNITY_END();
}
