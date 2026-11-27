// Data source of the port 24 shell (see shell_provider.h).  Every function runs in the grenton task, reads copies or
// bounded data and returns at once: the heap numbers from ESP-IDF, the network state from the net snapshot, the
// module list copied once per `lsmod`, the Lua objects of the running script, the files and volume labels through the
// file store (one chunk per call), the TFTP server through the grenton runtime, the settings (key, serial number)
// through config_store, the `ipconfig` bindings as requests to the net task (until a restart, settings untouched) and
// the restart through the supervisor, the TF-Bus requests to the emulated modules, the `msg_debug` switch and the
// `sendto` test socket.

#include "grenton/script/shell/shell_provider.h"

#include "grenton/script/script.h"
#include "grenton/script/shell/shell_sendto.h"
#include "grenton/proto/telnet/telnet_shell_server.h"

#include <ArduinoJson.h>
#include <LittleFS.h>
#include <esp_heap_caps.h>

#include <cstring>

#include "app/app_config.h"
#include "core/config_store.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "grenton_descriptors.h"
#include "net/net.h"
#include "net/volatile_bind.h"
#include "shell_bus_commands.h"
#include "shell_items.h"
#include "shell_net.h"

namespace grenton::internal
{
namespace
{

constexpr const char *kTag = "telnet24";

// Copy of the module list taken by `lsmod` (kept while its output streams over several passes): a block of
// s_bus_count rows (PSRAM first), freed by the next `lsmod`.  Grenton task only.
devices::BusModule *s_bus = nullptr;
std::size_t s_bus_count = 0;

// The `ipconfig` name of the binding the net task holds for the shell.
telnetshell::NetOverride net_override(net::VolatileAddr addr)
{
  switch (addr)
  {
  case net::VolatileAddr::Static:
    return telnetshell::NetOverride::StaticIp;
  case net::VolatileAddr::DhcpNoAuto:
    return telnetshell::NetOverride::DhcpNoAuto;
  case net::VolatileAddr::Dhcp:
    return telnetshell::NetOverride::Dhcp;
  case net::VolatileAddr::Unbound:
    return telnetshell::NetOverride::Unbound;
  case net::VolatileAddr::None:
    break;
  }
  return telnetshell::NetOverride::None;
}

// File store volume of a shell volume.
tftp::Volume store_volume(telnetshell::Volume volume)
{
  return volume == telnetshell::Volume::M ? tftp::Volume::M : tftp::Volume::A;
}

// A pointer as the 32-bit address `lsmod` prints (the ESP32-S3 has 32-bit pointers).
std::uint32_t addr32(const void *p)
{
  return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p));
}

// Module record of openClu's module list with serial number `sn`, or nullptr.
const devices::Module *module_record(const Runtime &rt, std::uint32_t sn)
{
  if (rt.work == nullptr || sn == 0)
  {
    return nullptr;
  }
  const devices::List &list = rt.work->devices;
  for (std::uint8_t i = 0; i < list.count; ++i)
  {
    if (list.modules[i].sn == sn)
    {
      return &list.modules[i];
    }
  }
  return nullptr;
}

// Lua userdata of the module object (class 2) of `sn` in the running script, or nullptr; `index` gets its object
// slot (the creation order of om.lua), -1 without one.
const void *module_owner(std::uint32_t sn, std::int32_t &index)
{
  index = -1;
  runtime::Vm *vm = script().lua;
  if (vm == nullptr)
  {
    return nullptr;
  }
  for (int i = 0; i < vm->object_count(); ++i)
  {
    int class_id = 0;
    std::uint32_t address = 0;
    const char *symbol = "";
    const void *slot = nullptr;
    const void *lua = nullptr;
    if (vm->object_at(i, class_id, address, symbol) && class_id == runtime::kModuleClass && address == sn &&
        vm->object_ptrs(i, slot, lua))
    {
      index = i;
      return lua;
    }
  }
  return nullptr;
}

// Number of 1-Wire sensors of hub `hub` before `rec` in the module list: the sensor's number on its hub.
std::uint8_t hub_position(const Runtime &rt, const devices::Module *rec)
{
  std::uint8_t n = 0;
  const devices::List &list = rt.work->devices;
  for (std::uint8_t i = 0; i < list.count && &list.modules[i] != rec; ++i)
  {
    if (list.modules[i].hub == rec->hub)
    {
      n += 1;
    }
  }
  return n;
}

// The addresses of a module line: the module record, its Lua owner and, for a 1-Wire sensor, the hub.
void fill_addresses(const Runtime &rt, telnetshell::ModuleInfo &out)
{
  const devices::Module *rec = module_record(rt, out.uaddr);
  out.addr = addr32(rec);
  const void *owner = module_owner(out.uaddr, out.owner_slot);
  out.owner = addr32(owner);
  out.owner_type = owner != nullptr ? static_cast<std::uint8_t>(runtime::kModuleClass) : 0;
  if (!out.one_wire || rec == nullptr)
  {
    return;
  }
  out.sensor_type = out.mtype;
  out.tfb_index = hub_position(rt, rec);
  out.tfb_parent = addr32(module_record(rt, rec->hub));
}

// The provider over the grenton runtime.
class GrentonShellData final : public telnetshell::Provider
{
public:
  // The `ver` text of the CLU (SW_VERSION_FULL; the GATE text in GATE mode).
  const char *clu_version() override
  {
    return shell_version_text();
  }

  // The serial number of the CLU openClu imitates.
  std::uint32_t serial() override
  {
    return runtime().sn;
  }

  // The whole heap (internal RAM and PSRAM) as the CLU allocator: size, peak use and current use; the flash test is
  // the mounted LittleFS partition that holds a: and m:.
  telnetshell::MemInfo mem() override
  {
    // PSRAM part: zeros on a board without PSRAM.
    const psram::Stats ps = psram::sizes();
    const auto total = static_cast<std::uint32_t>(heap_caps_get_total_size(MALLOC_CAP_INTERNAL) + ps.total);
    const auto free_now = static_cast<std::uint32_t>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) + ps.free);
    const auto min_free =
        static_cast<std::uint32_t>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) + ps.min_free);
    telnetshell::MemInfo m;
    m.alloc_size = total;
    m.alloc_max = total - min_free;
    m.alloc_used = total - free_now;
    m.flash_error = 0;
    m.flash_ok = core_fs::is_mounted();
    if (m.flash_ok)
    {
      const std::uint64_t fs_total = LittleFS.totalBytes();
      const std::uint64_t fs_used = LittleFS.usedBytes();
      m.disk_free = fs_used <= fs_total ? fs_total - fs_used : 0;
    }
    return m;
  }

  // The net snapshot and the address mode of the settings, mapped by telnetshell::make_net_info.
  telnetshell::NetInfo net() override
  {
    const net::Status st = net::status();
    const settings::Settings cfg = config_store::get();
    telnetshell::NetInput in;
    in.wifi_off = st.mode == net::Mode::Off;
    in.uplink_up = st.uplink_up;
    in.mac = st.mac;
    in.ip = st.ip;
    in.mask = st.mask;
    in.gateway = st.gw;
    in.dns = st.dns1;
    in.ip_mode = cfg.ip_mode;
    in.om_ip_set = cfg.om_ip_addr[0] != '\0';
    in.override_kind = net_override(st.product.volatile_addr);
    return telnetshell::make_net_info(in);
  }

  // State of the link status task of `ipconfig task` (text only, see shell_data.h).
  bool link_task() override
  {
    return link_task_;
  }

  // Sets the state of the link status task.
  void set_link_task(bool running) override
  {
    link_task_ = running;
  }

  // `ipconfig phyinfo`: the PHY registers the net task read last (Ethernet boards); false on Wi-Fi boards.
  bool phy_registers(std::uint16_t (&regs)[telnetshell::kPhyRegisters]) override
  {
    static_assert(telnetshell::kPhyRegisters == net::kPhyRegCount, "PHY register count of shell and net differ");
    return net::phy_registers(regs);
  }

  // `ipconfig phyinfo` on a W5500 board: the PHYCFGR value the net task read last (it reads it again on this
  // request); false on other boards (Z-858).
  bool phy_cfg(std::uint8_t &value) override
  {
    return net::phy_cfg(value);
  }

  // `ipconfig staticip`, `dhcp`, `unbind`: the binding goes to the net task, which applies it to the running interface
  // until a restart (the settings are not touched, like the CLU writes no IParams, F-102).  False while the binding
  // started before still runs.
  bool bind_start(const telnetshell::BindRequest &req) override
  {
    net::VolatileBindRequest out;
    out.kind = req.kind == telnetshell::BindKind::Static ? net::VolatileBindKind::Static
               : req.kind == telnetshell::BindKind::Dhcp ? net::VolatileBindKind::Dhcp
                                                          : net::VolatileBindKind::Unbind;
    out.fallback = req.fallback;
    out.ip = req.ip;
    out.mask = req.mask;
    out.gw = req.gateway;
    return net::request_volatile_bind(out);
  }

  // Progress of the binding from the net task.
  telnetshell::BindProgress bind_poll() override
  {
    switch (net::volatile_bind_progress())
    {
    case net::VolatileBindProgress::Done:
      return telnetshell::BindProgress::Done;
    case net::VolatileBindProgress::Failed:
      return telnetshell::BindProgress::Failed;
    case net::VolatileBindProgress::Idle:
    case net::VolatileBindProgress::Running:
      break;
    }
    return telnetshell::BindProgress::Running;
  }

  // `ipconfig dns add/del`: the main DNS server of the running interface until a restart (0 clears it).
  bool set_dns(std::uint32_t dns) override
  {
    net::request_volatile_dns(dns);
    return true;
  }

  // `tftpd start`: opens the TFTP server like req_start_ftp.
  std::uint32_t tftp_start() override
  {
    return shell_tftp_start();
  }

  // `tftpd stop`: closes the TFTP server like req_tftp_stop.
  std::uint32_t tftp_stop() override
  {
    return shell_tftp_stop();
  }

  // Builds the diagnostic JSON for `diagnostic_pack` and opens it with the shell reader.
  bool open_diagnostic_pack(std::uint32_t &size) override
  {
    FileStore *files = runtime().files;
    return files != nullptr && files->shell_open_built(tftp::Volume::M, kDiagnosticPackPrint, size);
  }

  // Copies the module list (TF-Bus modules and 1-Wire sensors, as config.txt lists them) into a block of this module
  // sized to the list (the previous copy is freed); 0 rows without memory.
  std::size_t snapshot_modules() override
  {
    Runtime &rt = runtime();
    psram::release(s_bus);
    s_bus = nullptr;
    s_bus_count = 0;
    if (rt.work == nullptr)
    {
      return 0;
    }
    const std::size_t rows = rt.work->devices.count;
    if (rows == 0)
    {
      return 0;
    }
    s_bus = static_cast<devices::BusModule *>(psram::allocate(rows * sizeof(devices::BusModule)));
    std::size_t count = 0;
    if (s_bus == nullptr || !devices::export_bus(rt.work->devices, s_bus, rows, count))
    {
      count = 0;
    }
    s_bus_count = count;
    return count;
  }

  // Device `index` of the copy with the type bytes of its config.txt line and the addresses of its line.
  bool module(std::size_t index, telnetshell::ModuleInfo &out) override
  {
    if (index >= s_bus_count)
    {
      return false;
    }
    const devices::BusModule &b = s_bus[index];
    proto::TfbusModule mod;
    mod.sn = b.sn;
    mod.hw_type = b.hw_type;
    mod.fw_type = b.fw_type;
    mod.fw_api_ver = b.fw_api_ver;
    mod.one_wire = b.one_wire;
    const proto::ConfigLineFields f = proto::config_line_fields(mod);
    out = telnetshell::ModuleInfo{};
    out.uaddr = b.sn;
    out.mclass = f.hw_type;
    out.mtype = f.fw_type;
    out.firmware = f.fw_api;
    out.one_wire = b.one_wire;
    // The GET_VER answer of the emulated module: the version of its catalogue type (0.0.0 when the text is missing).
    if (b.fw_ver != nullptr && !telnetshell::parse_fw_version(b.fw_ver, out.fw_major, out.fw_minor, out.fw_fix))
    {
      out.fw_major = 0;
      out.fw_minor = 0;
      out.fw_fix = 0;
    }
    fill_addresses(runtime(), out);
    return true;
  }

  // Object slots of the running script.
  std::size_t item_slots() override
  {
    runtime::Vm *vm = script().lua;
    return vm != nullptr ? static_cast<std::size_t>(vm->object_count()) : 0;
  }

  // An element object of a TF-Bus module of the list whose class creates a TF-Bus item on the CLU.
  bool item(std::size_t slot, telnetshell::ItemInfo &out) override
  {
    const Runtime &rt = runtime();
    int class_id = 0;
    std::uint32_t sn = 0;
    std::uint8_t number = 0;
    const char *symbol = "";
    const void *slot_ptr = nullptr;
    const void *lua = nullptr;
    runtime::Vm *vm = script().lua;
    if (vm == nullptr || !vm->element_at(static_cast<int>(slot), class_id, sn, number, symbol))
    {
      return false;
    }
    const devices::Module *rec = module_record(rt, sn);
    if (rec == nullptr || rec->hub != 0 ||
        !telnetshell::tfbus_item(class_id, number, out.lua_type, out.index) ||
        !vm->object_ptrs(static_cast<int>(slot), slot_ptr, lua))
    {
      return false;
    }
    out.addr = addr32(slot_ptr);
    out.owner = addr32(lua);
    out.owner_type = static_cast<std::uint8_t>(class_id);
    out.parent = addr32(rec);
    return true;
  }

  // Entry `index` of directory `dir` of the volume from the file store.
  bool list_file(telnetshell::Volume volume, const char *dir, std::size_t index, telnetshell::FileEntry &out) override
  {
    FileStore *files = runtime().files;
    return files != nullptr &&
           files->shell_list(store_volume(volume), dir, index, out.name, sizeof out.name, out.size, out.dir, out.mtime);
  }

  // A directory of the store ("" the root of the volume).
  bool dir_exists(telnetshell::Volume volume, const char *dir) override
  {
    FileStore *files = runtime().files;
    return files != nullptr && files->shell_dir_exists(store_volume(volume), dir);
  }

  // `mkdir` in the store.
  bool make_dir(telnetshell::Volume volume, const char *dir) override
  {
    FileStore *files = runtime().files;
    return files != nullptr && files->shell_mkdir(store_volume(volume), dir);
  }

  // `rmdir` in the store.
  bool remove_dir(telnetshell::Volume volume, const char *dir) override
  {
    FileStore *files = runtime().files;
    return files != nullptr && files->shell_rmdir(store_volume(volume), dir);
  }

  // The empty file of `mem` (truncates an existing one).
  bool create_empty(telnetshell::Volume volume, const char *name) override
  {
    FileStore *files = runtime().files;
    return files != nullptr && files->shell_create_empty(store_volume(volume), name);
  }

  // Opens a file of the store with the shell reader.
  bool open_file(telnetshell::Volume volume, const char *name, std::uint32_t &size) override
  {
    FileStore *files = runtime().files;
    return files != nullptr && files->shell_open(store_volume(volume), name, size);
  }

  // One chunk of the open file.
  std::size_t read_file(std::uint32_t offset, std::uint8_t *dst, std::size_t len) override
  {
    FileStore *files = runtime().files;
    return files != nullptr ? files->shell_read(offset, dst, len) : 0;
  }

  // Closes the open file.
  void close_file() override
  {
    FileStore *files = runtime().files;
    if (files != nullptr)
    {
      files->shell_close();
    }
  }

  // Starts a copy in the file store.
  telnetshell::CopyOpen copy_open(telnetshell::Volume src_volume, const char *src, telnetshell::Volume dst_volume,
                                  const char *dst) override
  {
    FileStore *files = runtime().files;
    if (files == nullptr)
    {
      return telnetshell::CopyOpen::NoSource;
    }
    switch (files->shell_copy_open(store_volume(src_volume), src, store_volume(dst_volume), dst))
    {
    case FileStore::ShellCopyOpen::Ok:
      return telnetshell::CopyOpen::Ok;
    case FileStore::ShellCopyOpen::NoDest:
      return telnetshell::CopyOpen::NoDest;
    case FileStore::ShellCopyOpen::NoMemory:
      return telnetshell::CopyOpen::NoMemory;
    case FileStore::ShellCopyOpen::NoSource:
      break;
    }
    return telnetshell::CopyOpen::NoSource;
  }

  // One chunk of the copy.
  bool copy_step() override
  {
    FileStore *files = runtime().files;
    return files != nullptr && files->shell_copy_step();
  }

  // Drops an unfinished copy.
  void copy_abort() override
  {
    FileStore *files = runtime().files;
    if (files != nullptr)
    {
      files->shell_copy_abort();
    }
  }

  // Removes a stored file.
  bool delete_file(telnetshell::Volume volume, const char *name) override
  {
    FileStore *files = runtime().files;
    return files != nullptr && files->shell_delete(store_volume(volume), name);
  }

  // Renames or moves a stored file or directory.
  bool rename_file(telnetshell::Volume volume, const char *from, const char *to) override
  {
    FileStore *files = runtime().files;
    return files != nullptr && files->shell_rename(store_volume(volume), from, to);
  }

  // Formats a volume and stores its label; the removal of many files is a stage of its own for the watchdog, like
  // the forget.
  bool format_volume(telnetshell::Volume volume, const char *label, std::uint64_t &free_bytes) override
  {
    FileStore *files = runtime().files;
    if (files == nullptr)
    {
      return false;
    }
    supervisor::mark(supervisor::Task::Grenton, supervisor::Stage::GrentonStore);
    // A download or upload under the server ends first: a reader closed behind it would send a cut file as a
    // success (Z-862 audit A3-11).
    abort_tftp_transfer();
    const bool ok = files->shell_format(store_volume(volume), label, free_bytes);
    supervisor::feed(supervisor::Task::Grenton);
    LOGI(kTag, "format %s: %s", volume == telnetshell::Volume::M ? "m:" : "a:", ok ? "done" : "files left");
    return ok;
  }

  // The stored label of the volume.
  bool volume_label(telnetshell::Volume volume, char (&out)[telnetshell::kLabelLen + 1]) override
  {
    FileStore *files = runtime().files;
    return files != nullptr && files->load_label(store_volume(volume), out, sizeof out);
  }

  // Writes the serial number and key text through the same settings update as the web page.
  bool set_serial(std::uint32_t sn, const char *key8) override
  {
    JsonDocument patch;
    patch["clu_sn"] = sn;
    patch["clu_pass"] = key8;
    return apply(patch.as<JsonObjectConst>(), "setsn");
  }

  // Writes the key text through the same settings update as the web page.
  bool set_key(const char *key8) override
  {
    JsonDocument patch;
    patch["clu_pass"] = key8;
    return apply(patch.as<JsonObjectConst>(), "set_key");
  }

  // `reset`: restart at once.
  void restart_now() override
  {
    LOGW(kTag, "reset from the shell");
    supervisor::restart_now(supervisor::RestartReason::Telnet);
  }

  // `killme`, `update`: restart once the text is sent.
  void restart_after_output() override
  {
    LOGW(kTag, "restart from the shell (killme / update)");
    supervisor::restart_later(supervisor::RestartReason::Telnet, cfg::kRestartDelayAfterResponseMs);
  }

  // `force_ask`: the emulated module answers FORCE_GET_STATUS (script/modules/bus_requests.cpp).
  // No module objects in a gatealarm image: no module answers (as for a module not on the list).
  void force_status(std::uint32_t uaddr) override
  {
    if constexpr (kModuleObjects)
    {
      module_force_status(uaddr);
    }
  }

  // `reset_tfbus`: the emulated module takes RESET (script/modules/bus_requests.cpp).
  // No module objects in a gatealarm image: nothing to reset (as for a module not on the list).
  void reset_module(std::uint32_t uaddr) override
  {
    if constexpr (kModuleObjects)
    {
      module_reset(uaddr);
    }
  }

  // `msg_debug on/off`: the frame print switch of the port 24 server.
  void set_msg_debug(bool on) override
  {
    telnet_shell_set_msg_debug(on);
  }

  // `sendto`: the test socket of shell_sendto.cpp.
  telnetshell::SendtoOpen udp_open(std::uint32_t length, std::uint32_t count) override
  {
    return shell_udp_open(length, count);
  }

  // One datagram of `sendto`.
  void udp_send(std::uint32_t ip, std::uint16_t port) override
  {
    shell_udp_send(ip, port);
  }

  // End of `sendto`.
  void udp_close() override
  {
    shell_udp_close();
  }

private:
  // config_store::update_web of `patch`; logs a refusal (without the values: the key is a secret).
  static bool apply(JsonObjectConst patch, const char *what)
  {
    const config_store::UpdateResult r = config_store::update_web(patch);
    if (!r.ok())
    {
      LOGW(kTag, "%s: settings refused", what);
    }
    return r.ok();
  }

  // Link status task of `ipconfig task`: stopped at start like ipcfg_task_status on the production CLU (F-100).
  bool link_task_ = false;
};

GrentonShellData s_data;

} // namespace

// The single provider object.
telnetshell::Provider &shell_provider()
{
  return s_data;
}

} // namespace grenton::internal
