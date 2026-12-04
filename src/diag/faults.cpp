// Fault evaluation pass and snapshot (diag/faults.h): reads the inputs of lib/diag/diag_faults from the public getters
// of the modules (no logic here beyond reading and copying), runs evaluate() into the tracker, and publishes the
// instances, rest counts and /health/ready verdict under one mutex. Writer: app loop; readers: any task.

#include "diag/faults.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <nvs.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <new>

#include "app/app_config.h"
#include "assets/assets.h"
#include "bsp/board.h"
#include "bsp/bsp.h"
#include "core/board_status.h"
#include "core/boot_marker/boot_marker.h"
#include "core/build_switch.h"
#include "core/config_store.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "core/sockets.h"
#include "core/supervisor.h"
#include "core/uptime.h"
#include "diag/fault_read.h"
#include "diag/hwtest.h"
#include "diag/oled_service/oled_service.h"
#include "grenton/grenton.h"
#include "net/net.h"
#include "plugins/plugins.h"
#include "psram_health.h"
#include "settings_admin.h"
#include "status_hold.h"
#include "ui/ui.h"
#include "web/auth.h"
#include "web/http_util.h"

namespace faults
{

namespace
{

constexpr const char *kTag = "faults";

// Everything allocated once by start(): the tracker with its table, the published copy, the held Grenton snapshot and
// the inputs of a pass with the reader state (kept off the loop task stack; internal RAM on boards without PSRAM).
struct Block
{
  Tracker tracker;
  Entry *published;   // board::kLimits.fault_entries entries
  uint8_t published_count = 0;
  uint16_t rest[kFullCount] = {};
  HealthVerdict verdict;
  bool ready = false; // a pass was published
  status_hold::Held<grenton::Snapshot> grenton;
  Inputs in;     // app loop only
  ReadHold hold; // app loop only
};

// The block (app loop writes the tracker; published fields under s_mutex).  nullptr until start() succeeded.
Block *s_block = nullptr;
StaticSemaphore_t s_mutex_buf;
SemaphoreHandle_t s_mutex = nullptr;
// Uptime of the last pass (app loop only).
uint32_t s_last_ms = 0;
bool s_ran = false;
// The web server did not start (start code writes, app loop reads).  SRAM.
std::atomic<bool> s_web_down{false};

// sys inputs: supervisor, settings store, web counters, log; `diag` holds the supervisor's JSON (crash restart, raw
// IDF messages, task rows) for the names it lends.
void read_sys(SysInputs &s, const JsonDocument &diag)
{
  s.safe_mode = supervisor::safe_mode();
  s.rescue = supervisor::level() == crash_escalation::Level::Rescue;
  s.settings_unreadable = config_store::stored_unreadable();
  s.nvs_erased = boot_marker::state() == boot_mark::State::NvsErased;
  nvs_stats_t st;
  s.nvs_low = nvs_get_stats(nullptr, &st) == ESP_OK && boot_mark::nvs_low(st.free_entries, cfg::kNvsFreeEntriesWarn);
  settings::ReplacedFields rep;
  config_store::replaced_fields(rep);
  s.fields_reset = rep.count > 0;
  s.crash_restart = diag["diag"]["prev"].is<JsonObjectConst>();
  size_t cd_addr = 0;
  size_t cd_size = 0;
  s.coredump = supervisor::coredump_info(cd_addr, cd_size);
  s.coredump_foreign = supervisor::coredump_foreign();
  // The hardware test holds internal RAM down to the low-memory level on purpose: its shortage is not a fault (Z-1026).
  s.heap_low = supervisor::heap_low() && !hwtest::in_window(millis());
  s.stack_low = supervisor::stack_low();
  const psram::Stats ps = psram::stats();
  s.psram_low = psram_health::is_low(ps.total, ps.free, cfg::kPsramLowFreeBytes);
  s.admin_password_set = settings::admin_password_set(config_store::get());
  s.ota_pending = supervisor::ota_pending_verify();
  s.settings_no_memory = config_store::no_memory();
  s.web_server_down = s_web_down.load(std::memory_order_relaxed);
  s.web_reply_nomem = web::json_overflow_count();
  s.web_request_nomem = web::json_nomem_count();
  s.login_locked = web::auth_counters().locked;
  s.log_raw_idf = applog::idf_raw_count();
  for (JsonObjectConst t : diag["tasks"].as<JsonArrayConst>())
  {
    if (t["stack_low"].as<bool>())
    {
      s.low_stack.add(t["name"].as<const char *>());
    }
  }
  s.listener_missing.count = config_store::listener_missing(s.listener_missing.name, kMaxNames);
}

// Time inputs (D16).
void read_time(TimeInputs &t, const bsp::Status &b, const net::Status &n)
{
  t.rtc_present = b.has_rtc;
  t.rtc_working = b.rtc;
  t.rtc_time_valid = b.rtc_time_valid;
  t.sntp_valid = n.time_synced;
  t.uptime_s = uptime::seconds();
  t.grace_s = cfg::kTimeInvalidGraceS;
}

// Storage inputs.
void read_storage(StorageInputs &s)
{
  s.mounted = core_fs::is_mounted();
  s.fault_name = fs_recovery::fault_name(core_fs::fault());
  s.formatted = core_fs::formatted_at_boot();
  s.fd_exhausted = core_fs::open_failures().fd_exhausted;
}

// Network inputs: services without a socket, the Ethernet link, the address error.
void read_net(NetInputs &in, const net::Status &n)
{
  const sockets::Snapshot snap = sockets::snapshot();
  for (std::uint8_t i = 0; i < static_cast<std::uint8_t>(sockets::Service::Count); ++i)
  {
    if (snap.service[i].failures > 0)
    {
      in.socket_failed.add(sockets::name(static_cast<sockets::Service>(i)));
    }
  }
  in.eth_uplink = n.uplink == net::Link::Eth;
  for (const net::LinkStatus &l : n.links)
  {
    if (l.link == net::Link::Eth)
    {
      in.eth_present = true;
      in.eth_state = l.state;
      in.eth_has_ip = l.has_ip;
      in.eth_no_phy = l.fault == net_uplink::LinkFault::PhyNotFound;
      in.eth_unstable = l.phy_unstable;
    }
  }
  in.ip_config_error = static_cast<uint8_t>(n.ip_config_error);
}

// Portal inputs (only images with the registration).
void read_portal(PortalInputs &p)
{
  if constexpr (build_switch::kStartupPortal)
  {
    const net::PortalStatus st = net::portal_status();
    p.present = true;
    p.read = st.read;
    p.state = st.state;
  }
}

// Broker inputs of an image whose broker session serves only the notifier (tfbus, operator 2026-11-25): the session
// fields of the area mqtt (its catalogue has the broker codes only, no channel, mirror or plugin codes).
void read_broker(MqttInputs &m)
{
  if constexpr (board::kFeatures.mqtt && !board::kFeatures.clu)
  {
    const plugins::MqttStatus st = plugins::mqtt_status();
    m.present = true;
    m.enabled = st.enabled;
    m.settings_valid = st.settings_valid;
    m.connected = st.connected;
    m.flapping = st.flapping;
  }
}

// Display inputs: screen state, board status, ui, assets, skin, SmartPanel screen memory.
void read_display(DisplayInputs &d, const bsp::Status &b)
{
  // Without a screen in the image the state is None (ui is not linked).
  if constexpr (board::kFeatures.display)
  {
    d.state = ui::display_state();
  }
  d.ui_disabled = supervisor::disabled(supervisor::Subsystem::Ui);
  d.hw_display = b.display;
  d.hw_touch = b.touch;
  d.has_touch = board::kFeatures.touch;
  if constexpr (board::kFeatures.display)
  {
    d.hw_ui = ui::running();
    const ui::LvglPool pool = ui::lvgl_pool();
    d.ui_memory_low = pool.chunk_failed || pool.at_limit;
    d.switch_late = ui::switch_late();
  }
  if constexpr (board::kFeatures.assets)
  {
    const assets::FaultView a = assets::fault_view();
    d.assets_present = true;
    d.assets_ok = a.ok;
    d.assets_unchecked = a.unchecked;
    d.assets_updating = a.updating;
  }
  if constexpr (board::kFeatures.display && board::kFeatures.smartpanel)
  {
    static ui::BackgroundStatus bg; // app loop only; the skin name is lent to the pass
    bg = ui::background_status();
    d.skin = bg.skin;
    d.skin_ready = bg.ready;
    d.skin_error = std::strcmp(bg.error, "none") != 0;
    d.skin_failed = bg.failed;
    d.sp_no_memory = ui::smartpanel_no_memory();
  }
}

// Board limit use of the CLU emulation (the page's limit rows), from the held Grenton snapshot and the plugins.
void read_limits(BoardInputs &in, const grenton::Snapshot &g)
{
  const board_model::Limits &l = board::kLimits;
  const grenton::Usage use = grenton::usage();
  const bool fixed = board::kModuleSet.count > 0 && !board::kModuleSet.open;
  uint32_t mqtt = 0;
  uint32_t modbus = 0;
  if constexpr (plugins::kMqttChannels)
  {
    mqtt = plugins::mqtt_status().channels;
  }
  if constexpr (board::kFeatures.rs485 && board::kFeatures.modbus)
  {
    modbus = plugins::modbus_status().channels;
  }
  const LimitUse rows[] = {
    { "modules", use.modules, l.tfbus_modules, fixed },
    { "object_slots", use.object_slots, l.object_slots, false },
    { "lua_heap", g.lua_heap_used, l.lua_heap_bytes, false },
    { "sensors", use.sensors, l.sensors, false },
    { "coroutines", use.coroutines, l.coroutines, false },
    { "mqtt_channels", mqtt, l.mqtt_channels, false },
    { "modbus_channels", modbus, l.modbus_channels, false },
    { "devices_json", use.devices_json, l.devices_json_bytes, false },
  };
  static_assert(std::size(rows) <= kMaxLimits);
  for (const LimitUse &r : rows)
  {
    in.limits[in.limit_count++] = r;
  }
}

// Board inputs: boot check, buses and chips, OLED service screen, limits.
void read_board(BoardInputs &in, const bsp::Status &b)
{
  in.checks = board_status::report();
  in.has_i2c = b.has_i2c;
  in.i2c = b.i2c;
  in.has_expander = b.has_expander;
  in.expander = b.expander;
  in.has_rtc = b.has_rtc;
  in.rtc = b.rtc;
  in.has_oled = b.has_oled;
  in.oled = b.oled;
  if constexpr (board::kFeatures.oled_service)
  {
    in.oled_failed = oled_service::failed();
  }
  in.warn_permille = cfg::kBoardLimitWarnPermille;
}

// Publishes the tracker's instances, the rest counts and `v` under the mutex; a busy lock skips this pass's copy.
void publish(const HealthVerdict &v)
{
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kFaultsLockWaitMs));
  if (!lock.locked())
  {
    return;
  }
  const std::span<const Entry> e = s_block->tracker.entries();
  std::copy(e.begin(), e.end(), s_block->published);
  s_block->published_count = static_cast<uint8_t>(e.size());
  for (uint8_t c = 0; c < kFullCount; ++c)
  {
    s_block->rest[c] = s_block->tracker.rest(c);
  }
  s_block->verdict = v;
  s_block->ready = true;
}

// Copies at most `cap` instances of the last pass into `out` (`n` of them) and, when `rest` is not null, the rest
// counts; false with n = 0 when no snapshot is available (no memory, not ready, lock busy). Any task.
bool copy_snapshot(Entry *out, uint8_t cap, uint16_t *rest, uint8_t &n)
{
  n = 0;
  if (s_block == nullptr)
  {
    return false;
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kFaultsLockWaitMs));
  if (!lock.locked() || !s_block->ready)
  {
    return false;
  }
  n = s_block->published_count < cap ? s_block->published_count : cap;
  std::copy(s_block->published, s_block->published + n, out);
  if (rest != nullptr)
  {
    std::copy(s_block->rest, s_block->rest + kFullCount, rest);
  }
  return true;
}

} // namespace

// See diag/faults.h.
void start()
{
  if (s_block != nullptr)
  {
    return;
  }
  s_mutex = xSemaphoreCreateMutexStatic(&s_mutex_buf);
  const uint8_t n = board::kLimits.fault_entries;
  const size_t bytes = sizeof(Block) + 2u * n * sizeof(Entry);
  void *mem = psram::allocate(bytes);
  if (mem == nullptr)
  {
    LOGE(kTag, "no memory for the fault snapshot (%u B): faults and /health/ready unknown",
         static_cast<unsigned>(bytes));
    return;
  }
  Entry *table = new (static_cast<char *>(mem) + sizeof(Block)) Entry[n];
  Entry *published = new (table + n) Entry[n];
  s_block = new (mem) Block{ Tracker({ table, n }, board::kLimits.fault_instances), published };
}

// See diag/faults.h.
void tick(uint32_t now_ms)
{
  if (s_block == nullptr || (s_ran && now_ms - s_last_ms < cfg::kFaultsPeriodMs))
  {
    return;
  }
  s_ran = true;
  s_last_ms = now_ms;
  // The supervisor's task rows and crash record exist only as JSON; the document lends their names to this pass.
  JsonDocument diag(psram::json());
  supervisor::fill_diag(diag["diag"].to<JsonObject>());
  supervisor::fill_tasks(diag["tasks"].to<JsonArray>());
  Inputs &in = s_block->in;
  in = Inputs{};
  const bsp::Status b = bsp::status();
  const net::Status n = net::status();
  read_sys(in.sys, diag);
  read_time(in.time, b, n);
  read_storage(in.storage);
  read_net(in.net, n);
  read_portal(in.portal);
  read_display(in.display, b);
  read_board(in.board, b);
  if constexpr (board::kFeatures.clu)
  {
    const grenton::Snapshot fresh = grenton::status();
    const grenton::Snapshot &held = s_block->grenton.update(fresh.read_ok, fresh);
    read_clu(in, held, s_block->hold);
    read_bus(in.plugins, s_block->hold, now_ms);
    read_limits(in.board, held);
    read_gate(in.gate, held, s_block->hold);
  }
  read_broker(in.plugins.mqtt);
  read_tfbus(in.tfbus);
  s_block->tracker.begin(now_ms);
  evaluate(in, s_block->tracker);
  s_block->tracker.end();
  publish(evaluate_health(in));
}

// See diag/faults.h.
void note_web_server_down()
{
  s_web_down.store(true, std::memory_order_relaxed);
}

// See diag/faults.h.
bool health(HealthVerdict &out)
{
  if (s_block == nullptr)
  {
    return false;
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kFaultsLockWaitMs));
  if (!lock.locked() || !s_block->ready)
  {
    return false;
  }
  out = s_block->verdict;
  return true;
}

// See diag/faults.h.
uint8_t copy_entries(Entry *out, uint8_t cap, uint16_t *rest)
{
  uint8_t n = 0;
  copy_snapshot(out, cap, rest, n);
  return n;
}

// See diag/faults.h.
bool copy_ready(Entry *out, uint8_t cap, uint8_t &n)
{
  return copy_snapshot(out, cap, nullptr, n);
}

// See diag/faults.h.
uint16_t count_areas(std::span<const std::string_view> areas)
{
  if (s_block == nullptr)
  {
    return 0;
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kFaultsLockWaitMs));
  if (!lock.locked() || !s_block->ready)
  {
    return 0;
  }
  return faults::count_areas({ s_block->published, s_block->published_count }, s_block->rest, areas);
}

} // namespace faults
