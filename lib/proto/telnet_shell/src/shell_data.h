#pragma once

// Data source of the port 24 service shell: the version, the serial number, the heap and disk numbers, the network
// snapshot and the network settings `ipconfig` changes, the module and item lists of `lsmod`, the Grenton file store
// volumes a: and m: with their directories (list, read, copy, delete, rename, make and remove a directory, format
// with its volume label, the empty a:\test file of `mem`), the diagnostic pack, the TFTP server
// of `tftpd`, the settings `setsn` and `set_key` write, the restart of `reset`, `killme` and `update`, the emulated
// TF-Bus modules of `tfbus_ver`, `force_ask` and `reset_tfbus`, the frame debug switch of `msg_debug` and the UDP test
// socket of `sendto`.
// The shell (lib/proto/telnet_shell) only formats what this interface returns; the grenton module implements it from
// public APIs and snapshots (src/grenton/proto/telnet/shell_provider.cpp) and the native tests use a fake.  Every call
// comes from the task that owns the session (the grenton task on the panel) and must return within a bounded time:
// the file calls read at most the requested bytes.

#include "shell_volume.h"

#include <cstddef>
#include <cstdint>

namespace telnetshell
{

// Volumes of the Grenton file store (D-05): "a:" and "m:".
enum class Volume : std::uint8_t
{
  A = 0,
  M = 1,
};

// Longest store path the shell handles ("DIR/NAME" inside a volume; the TFTP limit of the store, tftp::kMaxNameLen).
constexpr std::size_t kFileNameMax = 63;

// Numbers for `mem` in the terms of the CLU allocator (Shell_mem dump:460105): sys_get_size_of_memory_pools,
// sys_get_max_size and sys_get_used_size.  The panel gives the whole heap (internal RAM and PSRAM): its size, the
// peak use (size minus the lowest free) and the current use (size minus the free bytes).
struct MemInfo
{
  std::uint32_t alloc_size = 0;
  std::uint32_t alloc_max = 0;
  std::uint32_t alloc_used = 0;
  // Error field of the flash device that spidisk_test_spi prints first ("%d", 0 = no error).
  std::int32_t flash_error = 0;
  // False when the flash test fails (the CLU then prints "SPI FLASH ERROR" and stops); the panel: the file system
  // that holds a: and m: is not mounted.
  bool flash_ok = false;
  // Free bytes of that file system (IO_IOCTL_FREE_SPACE).
  std::uint64_t disk_free = 0;
};

// Binding state of the interface in the ipcfg names of the CLU (ipcfg_get_state_string, table ??ipcfg_states
// dump 0x83cdc: init, unbound, busy, staticip, dhcpnoauto, autoip, dhcp, boot).  The panel uses five of them:
// "dhcpnoauto" after `ipconfig dhcp` without a fallback address, "dhcp" after one with it (ipcfg_poll_dhcp_internal
// 0x838b6: state 4 or 6).
enum class BindState : std::uint8_t
{
  Init,
  Unbound,
  StaticIp,
  DhcpNoAuto,
  Dhcp,
};

// Kind of an `ipconfig` binding: ipcfg_bind_staticip, ipcfg_bind_dhcp_wait, ipcfg_unbind.  Like on the CLU it changes
// the running interface only; the saved settings stay and come back after a restart (F-102).
enum class BindKind : std::uint8_t
{
  Static,
  Dhcp,
  Unbind,
};

// One `ipconfig` binding; addresses in host order.  `fallback` (Dhcp): the address, mask and gateway are bound
// statically when the DHCP client fails (auto_ip of ipcfg_bind_dhcp_wait).  Static: gateway 0 = none.
struct BindRequest
{
  BindKind kind = BindKind::Unbind;
  bool fallback = false;
  std::uint32_t ip = 0;
  std::uint32_t mask = 0;
  std::uint32_t gateway = 0;
};

// Progress of the binding started last.
enum class BindProgress : std::uint8_t
{
  Running,
  // Bound (Static, Unbind; Dhcp: a lease, or the fallback address).
  Done,
  // The interface refused the address (RTCS_if_probe_and_bind / RTCS_if_bind_DHCP failed, IPCFG_ERROR 0x1d04).
  Failed,
};

// Interface state for `ipconfig`; addresses in host order (first octet in the top byte).
struct NetInfo
{
  BindState bind = BindState::Init;
  bool link = false;
  std::uint8_t mac[6] = {};
  std::uint32_t ip = 0;
  std::uint32_t mask = 0;
  std::uint32_t gateway = 0;
  std::uint32_t dns = 0;
};

// One device of the module list for `lsmod`: the TF-Bus identity of a `config.txt` line
// (`<uaddr>:<mclass>:<mtype>:<firmware>`, lSystem_ReadConfigTxt dump:374869, F-03) and the fields of
// _lsmod_print_luac (dump:460324).  Addresses are 32-bit pointers of panel objects (the CLU prints its own).
struct ModuleInfo
{
  // Address of the panel's module record ("@%08x") and of its Lua object ("owner", 0 when the script has none).
  std::uint32_t addr = 0;
  std::uint32_t owner = 0;
  // Lua class of the owner ("type: %02x"): 2, the module class of om.lua; 0 without an owner.
  std::uint8_t owner_type = 0;
  // Object slot of the owner in the running script (its creation order); -1 without an owner.  The CLU creates the
  // pool entry of a module only when om.lua creates its object (TFBus_CreateModule / OneWire_CreateModule from
  // lBaseClass_createModule, dump:270211), so `lsmod` lists owned modules in this order.
  std::int32_t owner_slot = -1;
  std::uint32_t uaddr = 0;
  std::uint8_t mclass = 0;
  std::uint8_t mtype = 0;
  std::uint8_t firmware = 0;
  // Firmware version the emulated module answers to GET_VER (0xF9, "Module: %d, Version v%d.%d.%d"): major, minor,
  // fix of its catalogue type.
  std::uint8_t fw_major = 0;
  std::uint8_t fw_minor = 0;
  std::uint8_t fw_fix = 0;
  // A 1-Wire sensor (`lsmod` lists it under "1wire modules:").
  bool one_wire = false;
  // 1-Wire only: ROM family, number on its hub and the address of the hub module record (0 without a hub).
  std::uint8_t sensor_type = 0;
  std::uint8_t tfb_index = 0;
  std::uint32_t tfb_parent = 0;
};

// One TF-Bus item (an element object of a module, TFBus_AddItem dump:349824) for `lsmod`.
struct ItemInfo
{
  std::uint32_t addr = 0;
  std::uint32_t owner = 0;
  // Lua class of the element (OBJECT:new class number).
  std::uint8_t owner_type = 0;
  std::uint8_t lua_type = 0;
  // Address of the module record the element belongs to (ModuleInfo::addr).
  std::uint32_t parent = 0;
  std::uint8_t index = 0;
};

// Result of opening a `copy`.
enum class CopyOpen : std::uint8_t
{
  Ok,
  // No memory for the copy (Shell_copy: MFS_alloc_path failed).
  NoMemory,
  NoSource,
  NoDest,
};

// One entry of a directory for `dir`: a file or a subdirectory (size 0).
struct FileEntry
{
  char name[kFileNameMax + 1] = {};
  std::uint32_t size = 0;
  bool dir = false;
  // Time of the last write (Unix seconds, LittleFS mtime); 0 = unknown (printed as 00-00-1980 00:00:00).
  std::int64_t mtime = 0;
};

// Result of opening the `sendto` test socket (Shell_sendto dump:459717).
enum class SendtoOpen : std::uint8_t
{
  Ok,
  // _mem_alloc of the buffer or socket() failed ("Error, unable to allocate resources for this command"); the panel
  // also refuses a length or count above its limits this way.
  NoResources,
  // bind() failed ("Error, unable to bind socket").
  BindFailed,
};

// Most datagrams one `sendto` sends on the panel (operator 2026-10-16: bounded): their lines ("Sending  packet # %d\r",
// at most 24 characters) stay within kSyncOutputMax.
constexpr std::uint32_t kSendtoCountMax = 50;

// The bytes Shell_sendto sends: buffer[i] = (uchar)(i & 0xff) (dump:459990).
void sendto_payload(std::uint8_t *buf, std::size_t len);

// Number of PHY registers `ipconfig phyinfo` prints (Shell_ipcfg_phy_registers asks ipcfg_phy_registers for 32).
constexpr std::uint8_t kPhyRegisters = 32;
// Offset of the W5500 PHY configuration register PHYCFGR in its common register block (WIZnet W5500 datasheet 1.0.9,
// section 3.1 "Common Register Block": 0x002E PHYCFGR); `ipconfig phyinfo` names it on a W5500 board (Z-858).
constexpr std::uint8_t kW5500PhyCfgReg = 0x2E;


// Source of the shell data.  One file at a time is open (open_file .. close_file).
class Provider
{
public:
  virtual ~Provider() = default;

  // Firmware version the panel reports as its CLU firmware (fwVer of CONFIG.JSON).
  virtual const char *clu_version() = 0;
  // Serial number of the CLU the panel imitates.
  virtual std::uint32_t serial() = 0;
  virtual MemInfo mem() = 0;
  virtual NetInfo net() = 0;
  // State of the link status task of `ipconfig task` (ipcfg_task_status).  The panel has no such task: the state is
  // kept for the texts of `ipconfig` only, the Wi-Fi link is watched by the net task in either state.
  virtual bool link_task() = 0;
  virtual void set_link_task(bool running) = 0;
  // `ipconfig phyinfo`: the PHY registers 0-31 of the Ethernet interface into `regs` (ipcfg_phy_registers); false
  // when they cannot be read (a board without an Ethernet PHY, the driver not running).
  virtual bool phy_registers(std::uint16_t (&regs)[kPhyRegisters]) = 0;
  // `ipconfig phyinfo` on a W5500 board (no clause-22 registers, Z-858): the PHYCFGR value read last into `value`;
  // false on any other board or before it was read (phy_registers() is then asked).
  virtual bool phy_cfg(std::uint8_t &value) = 0;
  // `ipconfig staticip`, `dhcp`, `unbind`: hands the binding to the network side, which applies it to the running
  // interface only (until a restart).  False when the binding started before has not finished (the ipcfg lock is
  // busy); then nothing is started.
  virtual bool bind_start(const BindRequest &req) = 0;
  // Progress of the binding started last by bind_start().
  virtual BindProgress bind_poll() = 0;
  // `ipconfig dns add/del`: the DNS server of the running interface (0 clears it), until a restart; false when
  // refused.
  virtual bool set_dns(std::uint32_t dns) = 0;
  // `tftpd start` / `tftpd stop`: the RTCS result of TFTPSRV_init / TFTPSRV_stop (0, or 0x1140 when the server
  // already runs, 0x1141 when it does not run).
  virtual std::uint32_t tftp_start() = 0;
  virtual std::uint32_t tftp_stop() = 0;
  // `diagnostic_pack`: builds the diagnostic JSON (createJsonBody) in the cJSON_Print layout of diagnosticPackPrint
  // and opens it for read_file(); `size` gets its length.  False when it cannot be built.
  virtual bool open_diagnostic_pack(std::uint32_t &size) = 0;
  // Takes a copy of the module list for the following module() calls; returns the number of devices.
  virtual std::size_t snapshot_modules() = 0;
  // Device `index` of the copy; false past the end.
  virtual bool module(std::size_t index, ModuleInfo &out) = 0;
  // Number of object slots of the running script (the candidates for items).
  virtual std::size_t item_slots() = 0;
  // Object slot `slot` as a TF-Bus item; false when that object is not an item of a TF-Bus module.
  virtual bool item(std::size_t slot, ItemInfo &out) = 0;
  // Store paths below: upper case, '/' between names, no volume ("DIR/NAME"; "" is the root of the volume).
  // Entry `index` (file or subdirectory) of directory `dir` of `volume` in the store order; false past the end or
  // when the directory is missing.
  virtual bool list_file(Volume volume, const char *dir, std::size_t index, FileEntry &out) = 0;
  // True when `dir` is a directory of `volume` ("" is the root, which exists while the store is mounted).
  virtual bool dir_exists(Volume volume, const char *dir) = 0;
  // `mkdir`: creates directory `dir`; false when it exists (as a file or directory), its parent is missing or the
  // store refuses.
  virtual bool make_dir(Volume volume, const char *dir) = 0;
  // `rmdir`: removes the empty directory `dir`; false for the root, a file, a missing or non-empty directory.
  virtual bool remove_dir(Volume volume, const char *dir) = 0;
  // `mem`: fopen("a:\\test", "w") of Shell_mem: creates `name` of `volume` empty (an existing file is truncated);
  // false when it cannot be written.
  virtual bool create_empty(Volume volume, const char *name) = 0;
  // Opens file `name` of `volume` for reading; `size` gets its length.  False when missing or a directory.
  virtual bool open_file(Volume volume, const char *name, std::uint32_t &size) = 0;
  // Copies at most `len` bytes of the open file from `offset`; returns the bytes copied (0 at the end or on error).
  virtual std::size_t read_file(std::uint32_t offset, std::uint8_t *dst, std::size_t len) = 0;
  // Closes the open file (no effect without one).
  virtual void close_file() = 0;
  // `copy`: opens `src` for reading and starts `dst` (written through a temporary file); Ok when both are open.
  virtual CopyOpen copy_open(Volume src_volume, const char *src, Volume dst_volume, const char *dst) = 0;
  // Copies one chunk; false when the copy ended (end of the source or a short write), the target then has its name.
  virtual bool copy_step() = 0;
  // Ends a copy that has not finished (closed session): the temporary file is removed.
  virtual void copy_abort() = 0;
  // `del`: removes a stored file; false when it is missing, a directory or cannot be removed (MFS_Delete_file refuses
  // a directory, attribute 0x10).
  virtual bool delete_file(Volume volume, const char *name) = 0;
  // `ren`: renames or moves a file or directory within the volume; false when `from` is missing, `to` exists, the
  // parent of `to` is missing or the store refuses.
  virtual bool rename_file(Volume volume, const char *from, const char *to) = 0;
  // `format`: removes every file and directory and the label of the volume and stores `label` (kLabelLen characters of
  // expand_label, or empty for none); false on a failure.  `free_bytes` gets the free space afterwards.
  virtual bool format_volume(Volume volume, const char *label, std::uint64_t &free_bytes) = 0;
  // Label of the volume (kLabelLen characters as stored); false when the volume has none.
  virtual bool volume_label(Volume volume, char (&out)[kLabelLen + 1]) = 0;
  // `setsn`: stores the serial number and the 8-character key text, like the web page; false when refused.
  virtual bool set_serial(std::uint32_t sn, const char *key8) = 0;
  // `set_key`: stores the 8-character key text, like the web page; false when refused.
  virtual bool set_key(const char *key8) = 0;
  // `reset`: restarts the panel at once (no further output).
  virtual void restart_now() = 0;
  // `killme`, `update`: restarts the panel after the text already written has been sent.
  virtual void restart_after_output() = 0;
  // `force_ask`: the emulated TF-Bus module with serial `uaddr` answers FORCE_GET_STATUS (0x0B) like its firmware
  // (docs/module-firmware): it reports its state again.
  virtual void force_status(std::uint32_t uaddr) = 0;
  // `reset_tfbus`: the emulated TF-Bus module with serial `uaddr` takes RESET (0x07): the state its firmware has after
  // a reset, as the CLU sees it when the module answers again.
  virtual void reset_module(std::uint32_t uaddr) = 0;
  // `msg_debug on/off`: the decrypted frames the panel receives and sends are printed to the session (UDPs_debug).
  virtual void set_msg_debug(bool on) = 0;
  // `sendto`: takes the buffer of `length` bytes and opens the UDP test socket (bound to any address, port 0) for
  // `count` datagrams within the panel limits (count at most kSendtoCountMax) and socket budget.
  virtual SendtoOpen udp_open(std::uint32_t length, std::uint32_t count) = 0;
  // Sends one datagram of the opened length with the bytes of sendto_payload() to `ip` (host order) and `port` (the
  // CLU ignores the result of sendto).
  virtual void udp_send(std::uint32_t ip, std::uint16_t port) = 0;
  // Closes the test socket and frees the buffer (no effect without them).
  virtual void udp_close() = 0;
};

} // namespace telnetshell
