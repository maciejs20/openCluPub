#pragma once

// Internal runtime state for the grenton task.  Visible only to files in this module.  Engine-neutral: it includes no
// engine library and compiles on every board; the state of the Lua engine is in src/grenton/script/script.h, the
// engine is reached through grenton/engine.h.
// The port_outputs_snap is allocated once in ensure_devices() in PSRAM.
// port_outputs_seq is an atomic in SRAM (CAS on Xtensa doesn't work from PSRAM).

#include "grenton/grenton.h"
#include "grenton_ip.h"

#include "telnet_log.h"

#include <Arduino.h>
#include <lwip/sockets.h>

#include "app/app_config.h"
#include "core/psram.h"
#include "grenton/engine.h"
#include "grenton/proto/crypto/aes_mbedtls.h"
#include "grenton/clu/files/file_store.h"
#include "grenton/proto/keys/keys_nvs.h"
#include "client_source.h"
#include "delayed_reply.h"
#include "grenton_descriptors.h"
#include "grenton_devices.h"
#include "pending_updates.h"
#include "clu_emergency.h"
#include "save_retry.h"
#include "send_failures.h"
#include "drop_burst.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace grenton::internal
{

// Largest UDP datagram read and built: the CLU receive buffer UDPS_MAX_MESSAGE_SIZE (Udp_Task,
// useful-asm.txt 0xc9586).
constexpr std::size_t kDatagram = 2047;
// Largest devices.json: the board limit (grenton.h).
constexpr std::size_t kDevicesJsonCap = grenton::kDevicesJsonCap;
// "resp:" + IPv4 + ":" + 8-digit session + ":" + value of a req: answer (F-16, F-32).
constexpr std::size_t kRespFrameCap = engine::kReqResultCap + 48;

// Kind of the connection a frame came on (CLU connection_def.conn_type 1 = UDP, 3 = accepted TCP connection, 4 =
// outgoing TCP connection of QoS, U:11389-11409); answers go back on the same kind.
enum class RouteKind : std::uint8_t
{
  Udp = 1,
  TcpIn = 3,
  TcpOut = 4,
};

// Where a frame came from and where its answer goes: the connection kind, the sender (UDP: the datagram source; TCP:
// 0.0.0.0:0 like the CLU, which passes no address for a TCP frame) and for TcpIn the client slot (the CLU keeps only
// the slot index, so an answer for a slot reused by a new client goes to that client).
struct Route
{
  RouteKind kind = RouteKind::Udp;
  // Next to `kind`, in the padding before `peer` (Route sits in the internal-RAM Runtime object).
  std::int8_t slot = -1;
  sockaddr_in peer{};
};

// Buffers one frame is opened and handled in: the zero-extended decrypted frame (`plain_cap` >= cipher length +
// proto::kRawExtra) and the two req:/resp: body rewrite buffers of `sub_cap` bytes each.  UDP frames use the
// workspace, TCP frames a block taken for that frame only.
struct FrameBuffers
{
  std::uint8_t *plain = nullptr;
  std::size_t plain_cap = 0;
  char *sub = nullptr;
  char *sub_tmp = nullptr;
  std::size_t sub_cap = 0;
};

struct Workspace
{
  char telnet_buf[cfg::kGrentonTelnetQueueBytes]{};
  // Output of the telnet log session (raw replies and encoded log text waiting for send()).
  std::uint8_t telnet_out[cfg::kGrentonTelnetOutBytes]{};
  devices::List devices{};
  // Received datagram (UDP 1234 and TFTP).  The decrypted frame and its req:/resp: rewrite buffers are a block of that
  // frame only (handle_udp, like a TCP frame; Z-515).
  std::uint8_t rx[kDatagram]{};
  // TFTP packet to send (DATA of 512 bytes at most, R27).
  std::uint8_t tx[tftp::kMaxPacketSize]{};
  // req_set_clu_ip waiting for its address bind (R18): the decision saved after the bind and the wait that holds the
  // UDP frames meanwhile.
  grenton_ip::OmIpDecision set_clu_ip{};
  grenton_ip::OmBindWait set_clu_ip_wait{cfg::kGrentonPendingIpTimeoutMs};
  // JSON copy guarded by the status mutex (a block of devices_pub_len + 1 bytes, PSRAM, replaced by every
  // publish). The grenton task writes, the web server reads.
  char *devices_pub = nullptr;
  // Write request from the web server: the body parsed by the web server through devices::put_filter() (Z-772), a
  // document allocated with new (its memory PSRAM first) that the grenton task deletes after the request.  Order:
  // content first, then put_seq.
  JsonDocument *put_doc = nullptr;
  std::uint32_t put_seen = 0;
  std::uint8_t put_status = 0;
  char put_message[80]{};
  char put_field[64]{};
  // Answer buffers of a req: (the text of a finished deferred answer and the result of an immediate one); no room for
  // them on the stack next to the Lua parser.  The frame of an execute(0, lua) to another CLU and the resp: frame of a
  // req: answer are blocks of that send only (send_remote_req, send_resp).
  char req_text[engine::kReqResultCap]{};
  char req_result[engine::kReqResultCap]{};
  // Client report frames (Z-13): resp: text and its ciphertext, grown in PSRAM to the longest report
  // sent so far and kept.  Grenton task only.
  std::uint8_t *report_plain = nullptr;
  std::size_t report_plain_cap = 0;
  std::uint8_t *report_cipher = nullptr;
  std::size_t report_cipher_cap = 0;
  // Client reports not sent because no PSRAM was left for their frame.  Grenton task only.
  std::uint32_t client_report_no_memory = 0;
  // Retry of a failed user Storage save (Z-154): backoff, one log per failure episode, dashboard flag.
  // Grenton task only (the status snapshot is built there too).
  task_loop::SaveRetry storage_save{cfg::kGrentonStorageRetryMs};
  // Failed UDP sends (0.2.7): counted for the dashboard, the first of a burst and the recovery logged once.
  // Grenton task only (send_to() and the status snapshot run there).
  task_loop::SendFailures udp_send;
  // Frames not handled or not sent because their buffer block could not be allocated (a received UDP frame, a resp:
  // answer, an execute(0, lua) to another CLU; Z-515): counted for the dashboard, the first of a burst and the
  // recovery logged once (the burst state of the failed UDP sends).  Grenton task only.
  task_loop::SendFailures frame_memory;
  // Frames dropped before their handler (Z-864, audit A3-02): a datagram no key opens (e.g. an Object Manager with
  // another project) and a frame the key phase forbids; counted for the dashboard, the first of a burst and the end of
  // the burst (the next handled frame) logged once, with the sender of the last one.  Grenton task only.
  task_loop::SendFailures frames_not_opened;
  task_loop::SendFailures frames_rejected;
  // Running burst of both kinds of dropped frames, ended by a handled frame or cfg::kCluDropBurstWindowMs without a
  // drop (Z-1027); feeds the fault clu.framesRejected.  Grenton task only.
  task_loop::DropBurst frames_drop_burst{cfg::kCluDropBurstWindowMs};
  // IPv4 address of the sender of the last dropped frame (network order; 0 = none yet).
  std::uint32_t frames_refused_from = 0;
  // Period of the emergency telnet line (logging_emergency_task, Z-106).  Grenton task only.
  clu_emergency::Ticker emergency_log{};
};

// Discovery answer waiting for the CLU delay (F-13).  The answer is built and sealed when it is sent (the CLU seals
// it with the IV of that moment) and goes to Runtime::control_peer.  Grenton task only.
struct PendingDiscovery
{
  bool armed = false;
  std::uint32_t send_at = 0;
};

// resp_refresh_config waiting for the CLU delay (handle_config_generate _time_delay(1500), F-102): the route of the
// request.  Grenton task only.
struct PendingRefreshConfig
{
  bool armed = false;
  std::uint32_t send_at = 0;
  Route route{};
};

// Store of the 1-Wire automatic binding (A-131): the request slot the cluio task fills and the view the httpd task
// copies, both under Runtime::ow_bind_mu; the work copies belong to the grenton task.  One PSRAM block, allocated in
// grenton::start() on a board with 1-Wire.
struct OneWireBindBox
{
  grenton::OneWireBindRequest request{};
  bool request_full = false;  // `request` waits for the grenton task
  grenton::OneWireBindView view{};
  // Grenton task only: the request taken from the slot and the view being built.
  grenton::OneWireBindRequest work_request{};
  grenton::OneWireBindView work_view{};
  std::uint32_t last_check_ms = 0; // last recheck of the new sensors (cfg::kOneWireNewCheckMs)
  bool checked = false;            // a recheck ran since start
  bool commit_failed = false;      // a binding was not saved; logged once until a save succeeds
  // Hub modules created by the automatic binding since start (RAM only; the warning of a new sensor names them).
  std::uint32_t created_hubs[cfg::kOneWireNewHubsMax] = {};
  std::uint8_t created_count = 0;
  // Grenton task only: the result of each thermometer of the work request.
  devices::AutoBind results[cfg::kOneWireBindMax] = {};
};

struct Runtime
{
  bool files_ok = false;
  bool udp_ok = false;
  bool tftp_listen_ok = false;
  bool devices_ok = false;
  // Outcome of the last devices.json load (ensure_devices; grenton task writes, publish_status reads).
  devices::FileLoad devices_file = devices::FileLoad::NoFile;
  // Polish reason of a ParseError / Rejected load (empty otherwise); written by the grenton task under status_mu,
  // read by any task through grenton::copy_devices_file_reason.
  char devices_file_reason[64] = {};
  // 1-Wire sensors without a hub removed at the last load (saturating 255).  Grenton task.
  std::uint8_t sensors_dropped = 0;
  // Port sources the locked fixed module set removed at the last load (Z-936, saturating 255).  Grenton task.
  std::uint8_t bindings_dropped = 0;
  // The port-outputs refresh was skipped for lack of memory and no refresh succeeded since (logged once per
  // episode).  Grenton task.
  bool outputs_refresh_skipped = false;
  bool workspace_ok = false;
  std::atomic<bool> cfg_dirty{true};
  // Time zone or NTP changed in the web UI; the Vm receives new values of CLU features 22/23 (D-23).
  std::atomic<bool> time_dirty{true};
  // Atomics in SRAM: on Xtensa, CAS does not work on PSRAM (IDF esp_cpu_compare_and_set).
  std::atomic<std::uint32_t> put_seq{0};
  std::atomic<std::uint32_t> put_done{0};
  std::atomic<bool> put_gate{false};
  // Port-input queue in SRAM (FreeRTOS static buffer).
  // Initialised in runtime.cpp before the grenton task starts.
  QueueHandle_t port_input_queue = nullptr;
  StaticQueue_t port_input_queue_buf{};
  // Queue storage in SRAM (must be ready before the workspace is allocated).
  std::uint8_t port_input_storage[cfg::kGrentonPortQueueLen * sizeof(grenton::PortInputEvent)]{};
  // Overflow counter: incremented by the cluplug task when post_port_input() finds the queue full,
  // read by the grenton task when it builds the status snapshot.
  std::atomic<std::uint32_t> port_input_overflow{0};
  // Value-input queue of the numeric ports (cluio -> grenton).  Created in PSRAM in grenton::start()
  // (xQueueCreateWithCaps; tasks only, never an ISR); internal RAM with a log line only when that fails.
  QueueHandle_t port_value_queue = nullptr;
  // Output snapshot in PSRAM.  Allocated once in ensure_devices() (grenton task) and published with a
  // release store; the cluplug and ui tasks read the pointer with an acquire load before taking
  // port_outputs_mu, so they never see it before the object is built (load/store only: SRAM not needed).
  std::atomic<grenton::PortOutputsSnapshot *> port_outputs_snap{nullptr};
  SemaphoreHandle_t port_outputs_mu = nullptr;
  StaticSemaphore_t port_outputs_mu_buf{};
  // Incremented atomically on every DOUT value change or device-list change (SRAM).
  std::atomic<std::uint32_t> port_outputs_seq{0};
  // Port-output updates waiting for port_outputs_mu after a lock timeout (Z-933, G-02), the count of such timeouts
  // (saturating) and the "already logged" flag of the episode.  Grenton task only.
  devices::PendingUpdates<cfg::kGrentonPendingUpdatesMax> pending_updates{};
  std::uint32_t port_updates_deferred = 0;
  bool pending_updates_logged = false;
  SemaphoreHandle_t status_mu = nullptr;
  StaticSemaphore_t status_mu_buf{};
  Snapshot status{};
  // Last finished window of the loop diagnostics (Z-104); written by the grenton task, read by copy_loop_report(),
  // both under status_mu.
  task_loop::LoopReport loop_report{};

  MbedAes aes{};
  FileStore *files = nullptr;
  // TFTP server of the task loop (built in task(), lives as long as the task); stop_tftp() aborts its transaction
  // (Z-583).  Grenton task only.
  tftp::Server *tftp_server = nullptr;
  alignas(proto::KeyStore) unsigned char keys_buf[sizeof(proto::KeyStore)]{};
  proto::KeyStore *keys = nullptr;
  Workspace *work = nullptr;
  // Set once (release) after `work` is built; the httpd functions check it (acquire) before using
  // `work`, so they never read the pointer while the grenton task writes it.
  std::atomic<bool> work_ready{false};
  // 1-Wire automatic binding (A-131): PSRAM store and its mutex, created in grenton::start() on a board with 1-Wire
  // before the cluio task posts.
  OneWireBindBox *ow_bind = nullptr;
  SemaphoreHandle_t ow_bind_mu = nullptr;
  StaticSemaphore_t ow_bind_mu_buf{};

  // Wi-Fi station MAC: the identity seed of the serial number and the derived Secret Key (kept on Ethernet boards so
  // SN and key do not change, Z-869).  Written once at task start.
  std::uint8_t mac[6] = {};
  // MAC of the active interface reported in discovery, CONFIG.JSON and CONFIG.TXT (Z-869, op. 2026-10-28); refreshed
  // from net::status() every loop pass.  Grenton task only.
  std::uint8_t report_mac[6] = {};
  // Address announced in UDP frames and shown on openClu.
  // Synchronised with pending_ip.ip() after every note_ip_from_net() call.
  // "0.0.0.0" until the first connection.
  char ip[16] = "0.0.0.0";
  // Result of the last req_set_clu_ip (shown on openClu)
  grenton_ip::OmIpResult om_ip_result = grenton_ip::OmIpResult::Applied;
  bool om_ip_result_set = false; // false = no req_set_clu_ip yet
  char om_req_ip[16] = {};       // address from the last req_set_clu_ip (F-68)
  // State machine waiting for the address confirmation from OM (D-06)
  grenton_ip::PendingIp pending_ip{cfg::kGrentonPendingIpTimeoutMs};
  // Address from OBJECT:new(0, ip, ...) - compared with rt.ip (D-06)
  char clu_ip[16] = {};
  // Last result of comparing clu_ip with ip - the log entry is written only on change (D-06).
  // A script reload returns to NoCluIp together with clearing clu_ip.
  grenton_ip::CluIpCompare clu_ip_cmp = grenton_ip::CluIpCompare::NoCluIp;
  std::uint32_t sn = 1;
  char pass[9] = {};
  // Remote calls to another CLU that did not fit their frame (saturating; the engine counts, the snapshot shows).
  std::uint16_t remote_too_long = 0;
  bool lua_ready = false;
  bool scripts_loaded = false;
  // True when the grenton task loaded the emergency script after a load_scripts() error (dump:445532).
  bool emergency_mode = false;
  int udp_fd = -1;
  char lua_note[48] = {};
  char req_note[48] = {};
  bool enabled = false;
  std::size_t devices_pub_len = 0;
  bool tftp = false;
  // millis() when req_start_ftp opened TFTP (not restarted while it stays open, F-71).
  std::uint32_t tftp_opened_at = 0;
  PendingDiscovery pending{};
  // Delayed resp_refresh_modules (F-09b): counts only while no discovery answer waits; sent from the
  // task loop as a broadcast to the port of control_peer.
  proto::PausableCountdown refresh_modules{};
  // Shared control target of the CLU (DiscoveryIP/Port): set by req_discovery_clu, req_refresh_modules and
  // every parsed req_set_clu_ip (before its SN check); the delayed discovery answer, resp_refresh_modules (port) and
  // resp_set_clu_ip go there.  Grenton task only.
  sockaddr_in control_peer{};
  // The last write of the project key to NVS for req_start_ftp failed (dashboard key_store_failed).
  bool key_store_failed = false;
  // The Secret Key in use is the derived fallback (stored settings unreadable or stored key invalid), and its device
  // seed could not be stored so it differs per boot (dashboard key_derived, key_seed_volatile).  Grenton task only.
  bool key_derived = false;
  bool key_seed_volatile = false;
  // Stubs and module objects off the module list of the last successful Lua load (Vm::stub_count,
  // Vm::missing_modules), for the snapshot fields lua_stubs and lua_missing_modules.  Grenton task only.
  std::uint16_t lua_stubs = 0;
  std::uint16_t lua_missing_modules = 0;
  // The user Storage file could not be read at start (Z-864, audit A3-03), and its saves wait because it could not be
  // kept aside as /user-storage.bad either (the next save would replace the only copy).  Grenton task only.
  bool storage_load_failed = false;
  bool storage_save_blocked = false;
  // req: answers lost to a full deferred queue since start (Z-864, audit A3-08).  Grenton task only.
  std::uint32_t req_queue_full = 0;
  // resp_refresh_config due 1500 ms after its request; the UDP frames wait in the socket meanwhile.
  PendingRefreshConfig refresh_config{};
  telnetlog::Queue telnet{};
};

// The one runtime state of the module (static).  Grenton task, other tasks only through its atomics and locks.
Runtime &runtime();

// One pass of the CLU emulation pause (grenton::set_paused, Z-1016): true while paused (the pass fed the watchdog,
// dropped the waiting UDP datagrams, drained the port queues keeping the latest value per port and slept), false
// when the loop runs normally; the first false pass after a pause delivers the changed ports.  Grenton task only.
bool pause_step();
// True from the pause request until the grenton task has left the pause: port queue refusals then do not count
// toward the overflow fault (task_loop::counts_port_overflow).  Any task.
bool pause_active();

// True when the build contains the factory key, so factory-phase frames can be decrypted.
bool factory_ready();
// Publishes the dashboard snapshot of the module.  Grenton task.
void publish_status();
// True when the loop pass should publish: nothing published for cfg::kGrentonStatusPublishMs (Z-104).
// Grenton task.
bool status_publish_due(std::uint32_t now);
// Settings listener hook: the address mode or the OM address may have changed; the next publication
// copies them from the settings (Z-104).  Any task, only sets a flag.
void note_ip_settings_changed();

// Registers the settings listener.  Called once from grenton::start().
void listen_config();
// Applies changed settings (integration on/off, Secret Key, serial number).  Grenton task.
void apply_config();
// Passes the current network address to the pending-IP state machine and copies the announced address.  Grenton task.
void note_ip_from_net();
// Compares the address from OBJECT:new(0, ip, ...) with openClu's address and logs a change of result (D-06).
// Only from the grenton task: after loading scripts and after every note_ip_from_net().
void check_clu_ip();

// Loads the module list (devices.json) and allocates the port-outputs snapshot on the first call.  Grenton task.
void ensure_devices();
// Applies a module list the web server queued and signals the result back.  Grenton task loop.
void poll_device_update();
// Outcome of commit_list().
enum class CommitOutcome : std::uint8_t
{
  Ok = 0,
  NotRead, // the stored list was not read at start (Z-891): nothing saved
  Publish, // the list does not fit its JSON copy: nothing changed
  Save,    // devices.json not written: the live list stays and is published again
};
// Publishes and saves `next` and makes it the live list (catalog.cpp).  Grenton task.
CommitOutcome commit_list(Runtime &rt, devices::List &next);
// The 1-Wire automatic binding (A-131): applies a bind request of the bus plugin and refreshes the view of new and
// unbound thermometers (modules/onewire_bind.cpp).  Grenton task loop, on boards with 1-Wire.
void poll_onewire_bind(std::uint32_t now_ms);
// Refusal of a write that removes a 1-Wire bus thermometer answering now (devices::check_sensor_removal with the
// bus plugin's sensor views; op. 2026-12-02); ok on a board without 1-Wire.  Grenton task (modules/onewire_bind.cpp).
devices::ValidationResult check_bus_sensor_removal(const devices::List &base, const devices::List &next);
// Updates one DOUT value in the port-outputs snapshot under mutex.
// dout_number is the number of the DOUT object within its class (0-7).
// Called from the grenton task when io_din8 fires the dout_change_cb.
void update_output_value(std::uint32_t sn, std::uint8_t dout_number, std::int32_t value);
// Applies the port-output updates a lock timeout left waiting (Z-933, G-02).  Grenton task loop and every update.
void apply_pending_updates();
// Stores one AnalogOUT value (volts) in the port-outputs snapshot under mutex; `number` is the
// AnalogOUT number within its class.  Called from the grenton task via the value_io callback.
void update_output_level(std::uint32_t sn, std::uint8_t number, double volts);

// Stores the state `on` given to DIN `din_number` of module `sn` in the port-outputs snapshot under mutex and moves
// the input seq (the MQTT mirror reads it).  Grenton task, after the DIN object got the input.
void update_din_state(std::uint32_t sn, std::uint8_t din_number, bool on);

// Turns a value event into the report of the Lua object (devices::value_report) and sets the
// port's "reported" flag and its last value in the port-outputs snapshot under its mutex (false for has_value ==
// false), moving the input seq.
// Returns true with `out` filled when Lua has to be told (has_value and the port has a sink).  Called
// from the grenton task.
bool take_value_report(const grenton::PortValueEvent &ev, devices::ValueReport &out);

// Stores the Inertion byte the CLU sent for DIN `din_number` of module `sn` in the port-outputs snapshot under
// mutex (the ESP32 plugin's module filter reads it).  Called from the grenton task via the io_din8 callback.
void update_din_inertia(std::uint32_t sn, std::uint8_t din_number, std::uint8_t byte);
// Forgets every Inertion byte in the snapshot (the io_din8 reset hook at every Lua load).  Grenton task.
void clear_din_inertia();
// Hub module type of the 1-Wire sensor `sensor_sn` from the snapshot (under mutex; None when unknown or the lock
// timed out).  Grenton task.
devices::HubType sensor_hub_type(std::uint32_t sensor_sn);
// ANALOG_DIN modules whose supply input (devices::kAnalogDinSupplyInput) has no binding, copied from the port-outputs
// snapshot under its mutex into `sns` (`cap` entries); their count, 0 without a snapshot or on a lock timeout (logged
// with `what`).  Grenton task, for the fixed supply reports of the engine.
std::size_t copy_unbound_supply_inputs(std::uint32_t *sns, std::size_t cap, const char *what);
// Held source values (devices::held_value_reports) copied out of the port-outputs snapshot into a fresh block
// (on-demand, freed by the caller's Array); 0 with no snapshot, nothing held, a lock timeout (logged with `what`) or
// no memory (logged).  Grenton task, for the engine's reports after a load.
std::size_t copy_held_reports(psram::Array<devices::HeldValueReport> &out, const char *what);

// Counts one successful script load (Snapshot::lua_loads, kept outside Runtime so the internal-RAM object does not
// grow).  Grenton task only, where rt.scripts_loaded becomes true.
void count_lua_load();

// Name the generated-file callback takes for the diagnostic JSON of the console `diagnostic_pack` (m:): the text of
// DIAGNOSTIC_PACK.JSON in the cJSON_Print layout of diagnosticPackPrint (dump:387226).  It contains a space, which
// no stored name holds, so it never names a file of the store.
constexpr const char *kDiagnosticPackPrint = "DIAGNOSTIC_PACK.JSON print";

// Generated-file callback of the file store (CONFIG.TXT, CONFIG.JSON, DIAGNOSTIC_PACK.JSON, kDiagnosticPackPrint,
// DEBUG.BIN): fills `dst` (`cap` bytes) and sets `size`; false on error.  Grenton task.
bool generated_file(tftp::Volume volume, const char *name, std::uint8_t *dst, std::size_t cap, std::size_t &size,
                    void *);

// Seals `plain` with the current key and IV of the key store into `out` (`cap` bytes); true with `len` set.
// Grenton task.
bool seal_bytes(std::span<const std::uint8_t> plain, std::uint8_t *out, std::size_t cap, std::size_t &len);
// Opens a non-blocking UDP socket bound to `port`; -1 on failure (logged when `log_failure`).  Grenton task.
int open_udp(std::uint16_t port, bool log_failure = true);
// Sends one datagram (retries a full Wi-Fi queue, counts failures for the dashboard).  Grenton task.
bool send_to(int fd, const sockaddr_in &to, const std::uint8_t *data, std::size_t len);
// Sends already sealed bytes on `route` (UDP: rt.udp_fd to route.peer, nothing to 0.0.0.0; TcpIn: the client of the
// slot without blocking; TcpOut: nothing, the CLU answers such a frame to 0.0.0.0); false when nothing went out.
// Grenton task.
bool send_route(const Route &route, const std::uint8_t *data, std::size_t len);
// Seals `text` with the current key and IV and sends it on `route` (UDPs_WrapCryptedSend).  Grenton task.
void send_frame(const Route &route, std::string_view text);
// openClu's current address (rt.ip) in host order, 0 without one.  Grenton task.
std::uint32_t own_ip();
// True when `route` is openClu's own address: a req:/resp: frame there is not sent.  Grenton task.
bool to_own_address(const Route &route);
// Seals a req:/resp: frame and sends it on `route` unless that is the own address.  Grenton task.
void send_resp_bytes(const Route &route, std::span<const std::uint8_t> plain, std::uint8_t *cipher, std::size_t cap);
// Builds "resp:<ip>:<session>:<result>" and sends it like send_resp_bytes().  Grenton task.
void send_resp(const Route &route, std::uint32_t session, std::string_view result);
// Remote call to another CLU of either engine (proto/udp/remote_send.cpp, UDPs_SendReq): "req:<ip>:<session>:<body>"
// sealed and sent to `ip` over the QoS link when `qos` is 1, else by UDP; true also for openClu's own address (not
// sent); false when nothing was sent (counted when too long).  Grenton task.
bool send_remote_call(std::uint32_t ip, std::uint32_t session, const char *body, std::uint8_t qos);
// Publishes the project engine report for the dashboard (internal/script_report.cpp; the engine's fill_status calls
// it).  Grenton task.
void publish_script_report(const ScriptReport &report);
// CLU object host functions of the engine (clu/clu_host.cpp): NTPServer / TimeZone into openClu's settings
// (nullptr / a negative zone: unchanged; true when accepted, D-23), the a:\LOGS.ON check and the append of one entry
// with CRLF to a:\LOG.TXT (false past the store limits, like a full CLU disk).  Grenton task.
bool store_time_config(const char *ntp_server, std::int64_t time_zone);
bool clu_log_enabled();
bool clu_log_append(const char *text, std::size_t n);
// One client report of either engine as a "resp" frame with session 0 to ip:port (proto/udp/client_reports.cpp);
// nothing for a bad address or openClu's own address, counted without memory for the frame.  Grenton task.
void send_client_report(const char *ip, std::uint16_t port, std::string_view text);
// The module list has module `sn` with hardware type `hw` (low byte; 0 = any type) (modules/catalog.cpp).  Grenton
// task.
bool module_on_list(std::uint32_t sn, std::uint32_t hw);
// Ends the running TFTP transaction without switching the server off (proto/udp/tftp_frames.cpp).  Grenton task.
void abort_tftp_transfer();
// Switches the TFTP server off: aborts its transaction and tells the file store (proto/udp/tftp_frames.cpp).  Grenton
// task.
void stop_tftp();
// Traces a received datagram.  Grenton task.
void log_peer(const char *what, const sockaddr_in &from, int bytes);
// Takes a block of `bytes` for one frame (PSRAM first); nullptr without memory, counted (frame_no_memory) and logged
// once per episode with `what`.  A later successful block ends the episode.  Grenton task.
std::uint8_t *take_frame_block(std::size_t bytes, const char *what);
// Sends the due discovery answer to control_peer and switches the keys (whether or not it was sent).  Grenton task.
void flush_discovery();
// Opens the TFTP socket (UDP 69) of the open window when the web server's share allows it (task.cpp); true when the
// socket is open.  req_start_ftp and `tftpd start` call it before they answer, like TFTPSRV_init on the CLU.
// Grenton task, while runtime().tftp is set.
bool ensure_tftp_socket(std::uint32_t now);

// Port 24 `tftpd start` / `tftpd stop` (tftp_frames.cpp): open the TFTP server like req_start_ftp (0, or 0x1140 while
// it runs) / close it like req_tftp_stop (0, or 0x1141 while it does not run).  Grenton task.
std::uint32_t shell_tftp_start();
std::uint32_t shell_tftp_stop();
// Files the CLU writes itself, written when the CLU would (files/regen.cpp, F-102).  Grenton task.
// create_config_file of a discovery or refresh_modules answer: CONFIG.JSON and CONFIG.TXT.
void write_config_files();
// diagnosticPackRefresh: m:DIAGNOSTIC_PACK.JSON; false when it was not written.
bool write_diagnostic_pack();
// Arms the CONFIG.JSON request (handle_config_generate) at `now`.
void arm_config_json(std::uint32_t now);
// Writes CONFIG.JSON when the armed request is due; at the first one also DEBUG.BIN and CLOUD-PUBLIC.CRT when they
// are missing.
void step_config_json(std::uint32_t now);
// Sends the due resp_refresh_modules (F-09b) as a broadcast to the port of control_peer.  Grenton task, when
// rt.refresh_modules fires.
void flush_refresh_modules();
// Sends the armed resp_refresh_config with openClu's address of the moment (the CLU reads it after its delay) and
// disarms it.  Grenton task, when it is due.
void flush_refresh_config();
// Follows the net bind of an applied req_set_clu_ip (set_clu_ip.cpp): saves the settings after the bind and answers
// with the bound address, or answers with the current address when it failed or timed out.  Grenton task, every pass.
void step_set_clu_ip_bind(std::uint32_t now);
// True while a req_set_clu_ip waits for its bind: the UDP frames wait in the socket (the CLU receive task is blocked
// in ipcfg_bind_staticip).  Grenton task.
bool set_clu_ip_holds_frames();
// Opens one frame received on `route` with the current key in `buf` and hands it to the handler of its kind (gate,
// Grenton key retry for discovery).  Grenton task.
void handle_frame(const Route &route, const std::uint8_t *cipher, std::size_t cipher_len, const FrameBuffers &buf);
// Opens and handles one datagram received on the Grenton socket from `from` (handle_frame() with the workspace
// buffers).  Grenton task.
void handle_udp(const std::uint8_t *cipher, std::size_t cipher_len, const sockaddr_in &from);
// Reads the waiting datagrams of `fd`: TFTP packets go to `server`, the others to handle_udp().  Returns true when
// the read budget ran out before the socket was empty.  Grenton task.
bool drain_socket(tftp::Server &server, int fd, bool tftp_sock);

// Body of the grenton task.
void task(void *);
// Millisecond clock of the engine and the telnet log (millis(), wraps after ~49 days).  Any task.
std::uint32_t host_now_ms();
// Unix time of openClu, or 0 while the clock is not synchronised.  Any task.
std::int64_t panel_epoch();
// Records the cause of the emergency script for the snapshot (LoadError for every failed start).  Grenton task.
void note_emergency_cause(EmergencyCause cause);
// The cause recorded by the last note_emergency_cause() (LoadError before any).  Grenton task.
EmergencyCause emergency_cause();
// FirmwareVersion text of the GATE identity (gate_objects::kFirmwareVersion; src/grenton/script/gate/, defined only
// where grenton::kGateAvailable: call only under `if constexpr`).  Any task.
const char *gate_firmware_text();
// FirmwareVersion text of the GATE ALARM identity (gate_objects::kAlarmFirmwareVersion; src/grenton/script/gate_alarm/,
// defined only where grenton::kGateAlarm: call only under `if constexpr`).  Any task.
const char *gate_alarm_firmware_text();
// Object Manager type numbers of the running identity (config.txt first line, fwType, fwApiVer, hwType, hwVer):
// proto::kGateAlarmType in a gatealarm image, proto::kGateModbusType in GATE MODBUS mode, else proto::kCluType.
// Any task.
proto::TypeIdentity gate_type();
// Firmware version openClu reports as the CLU feature FirmwareVersion (Object Manager): the CLU text, or the GATE
// text in GATE mode.  Any task.
const char *firmware_text();
// fwVer of CONFIG.JSON, DIAGNOSTIC_PACK.JSON and `diagnostic_pack`: the CLU's JSON form (createJsonBody), or the GATE
// text in GATE mode.  Any task.
const char *json_firmware_text();
// Port 24 `ver` / `version`: the CLU's SW_VERSION_FULL, or the GATE text in GATE mode (no GATE capture).  Any task.
const char *shell_version_text();
// CLU emergency mode (src/grenton/clu/emergency/emergency.cpp, Z-106); grenton task only.
// Writes the default a:\EMERGNCY.LUA when it is missing; true when the file exists afterwards.
bool ensure_emergency_script();
// Removes a:\ERROR_LUA.TXT (logging_delete_lua_error_file, F-99).
void remove_lua_error_history();
// Appends a Lua load error to a:\ERROR_LUA.TXT unless it is already there.
void save_lua_error(const char *error);
// After every script load: arms the emergency telnet line or (normal start) removes the error file.
void note_emergency_state(std::uint32_t now);
// Queues the emergency telnet line every 2 s while in emergency mode.
void step_emergency_log(std::uint32_t now);
// True when `name` of volume a: opens for reading (stored or generated file).
bool file_opens(FileStore &files, const char *name);
// Bad main.lua of the CLU Lua_Task (src/grenton/clu/emergency/bad_main.cpp, D-39) and the read error path (Z-881);
// grenton task only.
// Before every project load (both engines): starts the read error retry episode and notes the read failure count.
void begin_project_load();
// After a failed project load that took `elapsed_ms` with the load error text `error`: a read error (a stored file
// existed but could not be read) sets cause ReadError and arms the one retry, nothing else; otherwise the CLU path:
// the error history, and the rename of a:\MAIN.LUA to a:\BAD_M.LUA with a restart when the CLU would (does not return
// then).  Emergency mode follows in the caller.
void after_load_failure(std::uint32_t elapsed_ms, const char *error);
// Loop step: runs the armed read error retry (engine::reload()) when it is due at `now`.
void step_read_retry(std::uint32_t now);
// SYSTEM.Init check hooks of the Vm (lSystem_ReadConfigTxt): a:\CONFIG.TXT opens; without it the rename and restart
// when a:\MAIN.LUA exists.
bool config_txt_opens(void *);
void bad_main_at_init(void *);
// a:\WATCHDOG.LOG (src/grenton/clu/files/watchdog_log.cpp, D-40): appends the line of a task watchdog expiry
// of the previous run once.  `clock_set` = openClu's clock is set in this run.  Grenton task, every loop.
void step_watchdog_log(bool clock_set);
// Operator actions recorded by grenton::request() (bits of Request), cleared by the call.  Grenton task.
std::uint8_t take_requests();
// Forgets the project (docs/grenton.md 5.4): key in RAM and NVS, OM files, Storage boxes, the address
// set by OM; then reloads the scripts (none left).  Grenton task only.
void forget_project();
// Board limit use (grenton::usage(), usage.cpp): the engine's object slots and coroutine jobs with their peaks at each
// status publication, and the module list at each publication of the list.  Grenton task.
void note_script_usage(std::size_t objects, std::size_t objects_peak, std::size_t jobs, std::size_t jobs_peak);
void note_device_usage(const devices::List &list, std::size_t json_bytes);

} // namespace grenton::internal
