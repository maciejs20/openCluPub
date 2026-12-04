// Application entry points: setup() starts the subsystems in order, loop() starts the plugins and then Grenton after
// the service decision and runs the power and supervisor housekeeping (everything that can take long runs in its own
// task).  The CLU emulation (Grenton, the plugins) exists only in an image with board::kFeatures.clu: its calls sit
// under `if constexpr` (G3, the thin headers grenton.h and plugins.h); the tfbus image starts the TF-Bus module
// (src/tfbus/) first in setup() instead.

#include "app/app.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
#include <esp_system.h>

#include "app/app_config.h"
#include "boot_wait.h"
#include "assets/assets.h"
#include "bsp/board.h"
#include "bsp/bsp.h"
#include "bsp/display/display.h"
#include "plugins/plugins.h"
#include "core/board_status.h"
#include "core/build_info.h"
#include "core/boot_marker/boot_marker.h"
#include "core/config_store.h"
#include "core/cpu_load.h"
#include "core/flash_io.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "core/mem_report.h"
#include "core/mem_registry.h"
#include "core/mem_steps.h"
#include "core/product_switch/product_switch.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "diag/faults.h"
#include "diag/hwtest.h"
#include "diag/oled_service/oled_service.h"
#include "grenton/grenton.h"
#include "net/net.h"
#include "net/radio_options.h"
#include "net_uplink.h"
#include "notify/notify_glue.h"
#include "plugins/mqtt/notify_link.h"
#include "openclu_start.h"
#include "power/power_manager.h"
#include "psram_health.h"
#include "settings_model.h"
#include "tfbus/tfbus.h"
#include "ui/ui.h"
#include "web/auth_store.h"
#include "web/http_server.h"
#include "web/wifi_setup.h"
#include "web/ws_push.h"

// The setup network name and a stored station SSID share the 802.11 limit of 32 bytes.
static_assert(cfg::kApSsidMax == settings::kSsidMax, "setup network SSID limit differs from the settings SSID limit");

namespace app
{

namespace
{
constexpr const char *kTag = "app";
// Start of Grenton and the plugins (with MQTT) after the service decision of the net task (loopTask only: setup()
// and loop()): the TCP/IP stack is up, and they were started or skipped for good (service mode).
bool s_net_ok = false;
bool s_services_done = false;

// Normal start of the services: the plugins first, Grenton after them (net_uplink::grenton_may_start, Z-515).
// loopTask only.
struct ServicesStart
{
  bool begun = false;      // the start decision was "normal" and the plugins were started (or left out)
  bool plugins_on = false; // the plugins run in this boot (crash escalation)
  std::uint32_t since_ms = 0;
};
ServicesStart s_start;

// Starts the plugins (with MQTT) unless the crash-loop escalation left them out of this boot (supervisor::disabled),
// and remembers the time, so Grenton follows when they finished their start.  loopTask only, once.
void start_plugins()
{
  s_start.begun = true;
  s_start.plugins_on = !supervisor::disabled(supervisor::Subsystem::Plugins);
  s_start.since_ms = static_cast<std::uint32_t>(millis());
  if (s_start.plugins_on)
  {
    plugins::start();
  }
}

// Starts Grenton once the plugins finished their start (or the wait limit passed) and the uplink has an address (or
// cfg::kGrentonNetWaitMaxMs passed), unless the crash-loop escalation left it out; logs the outcome once and ends the
// start grace of the pin samples (plugins::note_clu_started()).  Returns true when this step is done.  loopTask only.
bool start_grenton_after_plugins()
{
  const std::uint32_t now = static_cast<std::uint32_t>(millis());
  if (!net_uplink::grenton_may_start(s_start.plugins_on, s_start.plugins_on && plugins::started(), s_start.since_ms,
                                     now, cfg::kGrentonAfterPluginsMaxMs))
  {
    return false;
  }
  // A snapshot that could not be read (read false) has uplink_up false: the next loop pass reads it again.
  const bool uplink_up = net::status().uplink_up;
  if (!net_uplink::grenton_net_ready(uplink_up, s_start.since_ms, now, cfg::kGrentonNetWaitMaxMs))
  {
    return false;
  }
  if (s_start.plugins_on && !plugins::started())
  {
    LOGW(kTag, "plugins still starting after %u ms: CLU emulation starts now",
         static_cast<unsigned>(cfg::kGrentonAfterPluginsMaxMs));
  }
  if (!uplink_up)
  {
    LOGW(kTag, "no network after %u ms: CLU emulation starts without it",
         static_cast<unsigned>(cfg::kGrentonNetWaitMaxMs));
  }
  const bool grenton_on = !supervisor::disabled(supervisor::Subsystem::Grenton);
  // What the plugins left for Grenton (Z-515): the grenton task runs its whole start before this task goes on.
  mem_report::log_stage("before clu");
  if (grenton_on)
  {
    // The grenton module measures its own start steps (mem_steps).
    supervisor::expect_task(supervisor::Task::Grenton);
    grenton::start();
  }
  // The pin sample gaps count from here on (also when Grenton is left out: the start is over).
  plugins::note_clu_started();
  if (grenton_on && s_start.plugins_on)
  {
    LOGI(kTag, "plugins and CLU emulation started");
    return true;
  }
  LOGW(kTag, "crash escalation: CLU emulation %s, plugins and MQTT %s", grenton_on ? "started" : "NOT started",
       s_start.plugins_on ? "started" : "NOT started");
  return true;
}

// Starts the plugins and then Grenton once the net task decided service mode: at once when the decision is "normal",
// never in service mode (it ends only with a restart; logged once).  Waits while the decision is pending (at most
// cfg::kServiceModeEthWaitMs) or the net snapshot could not be read, then while the plugins start.  loopTask only.
void step_clu_start()
{
  if (!s_net_ok || s_services_done)
  {
    return;
  }
  if (s_start.begun)
  {
    s_services_done = start_grenton_after_plugins();
    return;
  }
  const net::Status st = net::status();
  switch (net_uplink::start_step(st.read, st.service_decided, st.service_mode, s_services_done))
  {
  case net_uplink::StartStep::Wait: return;
  case net_uplink::StartStep::Start:
    start_plugins();
    s_services_done = start_grenton_after_plugins();
    return;
  case net_uplink::StartStep::Skip:
    LOGW(kTag, "service mode: CLU emulation, plugins and MQTT not started");
    break;
  }
  s_services_done = true;
}

// Starts the services of the image once the net task decided service mode (step_clu_start() with the CLU
// emulation).  loopTask only.
void step_services_start()
{
  // Without the CLU emulation there is nothing to start after the network (tfbus class).
  if constexpr (!board::kFeatures.clu)
  {
    s_services_done = true;
  }
  else
  {
    step_clu_start();
  }
}

// Lists the LCD memory on the memory page: the frame buffers in PSRAM and the two DMA bounce buffers of the
// RGB driver in SRAM (display.h).  Setup only, after bsp::init() and before the ui task starts (the frame
// buffer pointers are only counted, not used).
void register_display_memory()
{
  if (!display::ready())
  {
    return;
  }
  mem_registry::Usage fb;
  fb.item_bytes = static_cast<std::uint32_t>(display::frame_buffer_bytes());
  for (std::uint8_t i = 0; display::frame_buffer(i) != nullptr; ++i)
  {
    fb.count += 1;
  }
  fb.bytes = fb.count * fb.item_bytes;
  const mem_registry::Mem fb_mem = (fb.count > 0 && esp_ptr_external_ram(display::frame_buffer(0)))
                                       ? mem_registry::Mem::Psram
                                       : mem_registry::Mem::Sram;
  mem_registry::set("lcd frame buffers", "bsp", fb_mem, fb);
  // Two bounce buffers of cfg::kLcdBounceLines lines of RGB565 (bounce_buffer_size_px in display.cpp).
  constexpr std::uint32_t kBounceBuffers = 2;
  mem_registry::Usage bounce;
  bounce.count = kBounceBuffers;
  bounce.item_bytes = display::width() * cfg::kLcdBounceLines * sizeof(std::uint16_t);
  bounce.bytes = bounce.count * bounce.item_bytes;
  mem_registry::set("lcd bounce buffers", "bsp", mem_registry::Mem::Sram, bounce);
}

// Boot memory stages logged by the app loop (mem_report), in the order they usually come.
enum MemStage : std::uint8_t
{
  kStageNetwork,
  kStageGrenton,
  kStagePlugins,
  kStageMqtt,
  kStageCount,
};

// Stages already logged and the time of the last check (app loop only).
psram_health::StageOnce s_mem_stages;
std::uint32_t s_mem_stage_check_ms = 0;

// Logs each runtime boot stage once when it is first reached (network uplink up, Grenton scripts loaded,
// the PSRAM line written after the plugins ran, MQTT broker connected), checked once per cfg::kMemStagePollMs
// and only during cfg::kMemStageWatchMs after start.  App loop only.
void report_mem_stages(bool plugins_reported)
{
  const std::uint32_t now = static_cast<std::uint32_t>(millis());
  if (now > cfg::kMemStageWatchMs || now - s_mem_stage_check_ms < cfg::kMemStagePollMs)
  {
    return;
  }
  s_mem_stage_check_ms = now;
  if (s_mem_stages.due(kStageNetwork, net::status().uplink_up))
  {
    mem_report::log_stage("network up");
  }
  // The Grenton, plugin and MQTT stages exist only with the CLU emulation.
  if constexpr (board::kFeatures.clu)
  {
    if (!s_mem_stages.done(kStageGrenton))
    {
      const grenton::Snapshot g = grenton::status();
      if (s_mem_stages.due(kStageGrenton, g.read_ok && g.lua_loaded))
      {
        mem_report::log_stage("clu loaded");
      }
    }
    if (s_mem_stages.due(kStagePlugins, plugins_reported))
    {
      mem_report::log_stage("plugins");
    }
    // The MQTT stage only with the MQTT plugin (none in a gatealarm image until its alarm bridge).
    if constexpr (board::kFeatures.mqtt)
    {
      if (!s_mem_stages.done(kStageMqtt) && s_mem_stages.due(kStageMqtt, plugins::mqtt_status().connected))
      {
        mem_report::log_stage("mqtt connected");
      }
    }
  }
}

// Writes the one boot line with the PSRAM figures (Z-187) once the grenton task loaded its scripts and the
// plugins ran (psram_health::should_report), and a warning when free PSRAM is already low.  App loop only.
// Returns true once the line was written.
bool report_psram_once()
{
  static bool s_reported = false;
  if (s_reported)
  {
    return true;
  }
  const std::uint32_t now = static_cast<std::uint32_t>(millis());
  // The grenton status is read only until the line is written (a few hundred loops at most); without the CLU
  // emulation the start is complete at once and the line follows cfg::kPsramReportAfterMs.
  bool started = true;
  if constexpr (board::kFeatures.clu)
  {
    const grenton::Snapshot g = grenton::status();
    started = g.read_ok && g.running && g.lua_loaded;
  }
  if (!psram_health::should_report(s_reported, started, now, cfg::kPsramReportAfterMs, cfg::kPsramReportMaxMs))
  {
    return false;
  }
  const psram::Stats st = psram::stats();
  LOGI(kTag, "PSRAM total %u B, free %u B, largest block %u B (%s)", static_cast<unsigned>(st.total),
       static_cast<unsigned>(st.free), static_cast<unsigned>(st.largest), started ? "after start" : "start timeout");
  if (psram_health::is_low(st.total, st.free, cfg::kPsramLowFreeBytes))
  {
    LOGW(kTag, "PSRAM low: %u B free, threshold %u B", static_cast<unsigned>(st.free),
         static_cast<unsigned>(cfg::kPsramLowFreeBytes));
  }
  return true;
}

// The TF-Bus transceiver becomes a receiver before anything else in a tfbus image (spec R-L6).  First in setup(),
// before the log.
void hold_bus_lines_early()
{
  if constexpr (board::kFeatures.tfbus_slave)
  {
    tfbus::hold_line_early();
  }
}

// The time to open a terminal only after power-on or a USB reset (B7, 0.5.0; a software restart, watchdog, panic,
// brown-out or deep-sleep wake-up starts at once, operator 2026-10-08), skipped when a Grenton project is stored
// (Z-882, op. 2026-10-29).  After core_fs::init() so the project can be seen.  setup() only.
void serial_wait()
{
  const esp_reset_reason_t r = esp_reset_reason();
  const boot_wait::Reset reset = r == ESP_RST_POWERON ? boot_wait::Reset::PowerOn
                                 : r == ESP_RST_USB   ? boot_wait::Reset::Usb
                                                      : boot_wait::Reset::Other;
  bool project = false;
  if constexpr (board::kFeatures.clu)
  {
    project = grenton::project_stored();
  }
  switch (boot_wait::decide(reset, board::kFeatures.clu, project))
  {
  case boot_wait::Decision::Wait:
    LOGI(kTag, "waiting %u s for serial", static_cast<unsigned>(cfg::kBootSerialWaitMs / 1000));
    supervisor::feed(supervisor::Task::App);
    vTaskDelay(pdMS_TO_TICKS(cfg::kBootSerialWaitMs));
    break;
  case boot_wait::Decision::SkipProject:
    LOGI(kTag, "serial wait skipped: CLU project stored");
    break;
  case boot_wait::Decision::NoWait:
    break;
  }
}

// After the log and the supervisor: the firmware line, the memory placement with the internal free at start and the
// "start" memory stage.  setup() only.
void log_boot_start(std::size_t internal_at_start)
{
  LOGI(kTag, "firmware %s (build %s, git %s)", build_info::version(), build_info::build_time(), build_info::git_rev());
  LOGI(kTag, "malloc above %u B from PSRAM first; internal free %u B before the switch",
       static_cast<unsigned>(cfg::kMallocExtmemThreshold), static_cast<unsigned>(internal_at_start));
  mem_report::log_stage("start");
}

// After LittleFS: the tfbus module (its line state, logged once).  setup() only.
void start_bus_listeners()
{
  if constexpr (board::kFeatures.tfbus_slave)
  {
    tfbus::start();
  }
}

// The network and then the web server, only on a ready TCP/IP stack (a socket before tcpip_init() = assertion) and
// unless the crash escalation left the server out (web mode Off).  Grenton and the plugins start from loop() after the
// service decision of the net task (step_services_start).  setup() only.
void start_network_and_web()
{
  std::uint32_t mark = mem_steps::begin();
  const bool net_started = net::start();
  if (net_started)
  {
    supervisor::expect_task(supervisor::Task::Net);
  }
  mem_steps::end("network start", kTag, mark);
  if (!net_started)
  {
    LOGE(kTag, "web server not started: no TCP/IP stack");
    supervisor::note_http_server_started(false);
    faults::note_web_server_down();
    return;
  }
  if (supervisor::web_mode() != supervisor::WebMode::Off)
  {
    mark = mem_steps::begin();
    web::start();
    mem_steps::end("web server", kTag, mark);
  }
  else
  {
    LOGW(kTag, "crash escalation: web server not started");
    supervisor::note_http_server_started(false);
  }
  s_net_ok = true;
}

} // namespace

// Start order (docs/architektura.md):
//  1. log, supervisor (analysis of the previous reset, TWDT with a long timeout),
//  2. settings from NVS (the defaults after repeated crashes during setup()),
//  3. power (wake-up cause - before the hardware, because it releases GPIO4 from the RTC),
//  4. hardware; without the LCD and touch when the crash escalation left the screen UI out; the assets partition,
//  5. UI (core 1), network and web (core 0); the plugins and then Grenton later from loop(), each unless left out,
//  6. final TWDT timeout.
// Every step is one row of the boot memory breakdown (mem_steps, Z-515).
void setup()
{
  // Before anything that could hang: from here a hang resets the board (Z-903).
  supervisor::watch_early_setup();
  // Before any allocation of the start: plain malloc/new above cfg::kMallocExtmemThreshold goes to PSRAM first
  // (0.2.7, operator decision 2026-10-14; every openClu board has PSRAM, Z-995).  The internal free before the switch
  // is logged below.
  const std::size_t internal_at_start = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  hold_bus_lines_early();
  heap_caps_malloc_extmem_enable(cfg::kMallocExtmemThreshold);
  // First, so the log ring and every later named block are listed on the memory page.
  const bool registry_ok = mem_registry::init();
  // The boot memory breakdown (Z-515): rows for the memory page, not logged.
  mem_steps::init();
  std::uint32_t mark = mem_steps::begin();
  applog::init();
  mem_steps::end("log ring", kTag, mark);
  mark = mem_steps::begin();
  // Board check before the supervisor reads the core dump and before LittleFS: both skip a partition beyond the flash.
  board_status::init();
  supervisor::early_init();
  // Flash I/O task before the first task with a PSRAM stack (the log console may get one): the flash calls of such a
  // stack on a plain ESP32 run there (platform/docs/contract.md §32, Z-1014); expected only where it runs.
  if (flash_io::start(supervisor::Task::FlashIo, supervisor::RestartReason::FlashIo) && flash_io::kNeeded)
  {
    supervisor::expect_task(supervisor::Task::FlashIo);
  }
  mem_steps::end("supervisor", kTag, mark);
  mark = mem_steps::begin();
  applog::start_console();
  mem_steps::end("log console", kTag, mark);
  if (!registry_ok)
  {
    LOGW(kTag, "memory registry: no memory, the memory page lists no blocks");
  }
  log_boot_start(internal_at_start);

  // After repeated crashes during setup() the stored settings are not read (NVS stays as it is).
  mark = mem_steps::begin();
  config_store::init(supervisor::settings_defaults());
  cpu_load::init();
  mem_steps::end("settings", kTag, mark);
  supervisor::setup_checkpoint();
  // A clear admin password of firmware up to 0.10.x becomes a hash before the web server reads the store (Z-915).
  supervisor::mark(supervisor::Task::App, supervisor::Stage::AdminMigrate);
  web::migrate_admin_password();
  supervisor::mark(supervisor::Task::App, supervisor::Stage::Setup);

  mark = mem_steps::begin();
  power_manager::init();
  radio_options::init();

  // The screen UI is left out after repeated crashes (the safe mode, one case of the crash escalation).
  const bool panel = !supervisor::disabled(supervisor::Subsystem::Ui);
  if (!panel)
  {
    LOGW(kTag, "SAFE MODE: display/UI disabled after repeated crashes");
  }
  bsp::init(panel);
  mem_steps::end("power and board", kTag, mark);
  // Display code exists only on a board with a display (rule G3 of docs/architektura.md).
  if constexpr (board::kFeatures.display)
  {
    register_display_memory();
    mem_report::log_stage("display");
  }
  power_manager::refresh_config();
  supervisor::setup_checkpoint();

  // Fonts and skins from the assets partition (D-47): mapped and checked before the ui task draws the OLED.
  if constexpr (board::kFeatures.assets)
  {
    assets::init();
  }
  supervisor::setup_checkpoint();

  // Without a display there is no ui task: supervisor::Task::Ui is never registered.
  if constexpr (board::kFeatures.display)
  {
    if (panel)
    {
      supervisor::expect_task(supervisor::Task::Ui);
      ui::start();
      mem_report::log_stage("ui");
    }
  }
  supervisor::setup_checkpoint();

  // LittleFS on the storage partition - mounted once, before the grenton task (D-25).
  mark = mem_steps::begin();
  // A storage that does not mount is shown in /api/status device.storage_mounted and /health/ready "storage"
  // (Z-864, audit A1-02); openClu runs on without files.
  if (!core_fs::init())
  {
    LOGE(kTag, "storage not mounted: CLU files, plugin files and Storage unavailable");
  }
  mem_steps::end("littlefs", kTag, mark);
  serial_wait();
  // After an OTA from the other product its NVS namespaces and files are erased before the boot markers are read
  // (platform/docs/contract.md section 19, op. 2026-11-02); the settings read above live in a namespace it never has.
  product_switch::check();
  // NVS erased under existing files (Z-870): both markers are read after the settings and the storage.
  boot_marker::check();
  // The fault snapshot (D1): allocated before the network, so a web server that does not start is recorded in it.
  faults::start();
  // A first pass now, so /health/ready has a verdict as soon as the web server answers.
  faults::tick(millis());
  // The notifier settings (platform contract section 31) after the file system, before the plugins (cluio, its MQTT
  // owner) and the tfbus task; only with the feature notify.
  if constexpr (board::kFeatures.notify)
  {
    notify_glue::start();
  }
  // The notifier's broker session of an image without the CLU emulation (tfbus): its own mqttio task, after the
  // notifier settings (operator 2026-11-25, Q3).
  if constexpr (cfg::kTaskMqttIoBuilt)
  {
    plugins::notify_link::start();
  }
  start_bus_listeners();
  start_network_and_web();
  supervisor::setup_done();
  boot_marker::mark_started();
  mem_report::log_stage("setup done");
  LOGI(kTag, "setup done");
}

// Application loop (Arduino loopTask, core 1, priority 1): power and supervisor.
// Everything that can take long runs in its own task.
void loop()
{
  supervisor::feed(supervisor::Task::App);
  supervisor::mark(supervisor::Task::App, supervisor::Stage::Power);
  power_manager::tick();
  radio_options::tick();
  supervisor::mark(supervisor::Task::App, supervisor::Stage::Supervisor);
  supervisor::tick();
  // One fault evaluation pass per cfg::kFaultsPeriodMs (D1): the snapshot of /health/ready and the fault list.
  supervisor::mark(supervisor::Task::App, supervisor::Stage::Faults);
  faults::tick(millis());
  // Re-scan of the I2C bus on request from the web UI: runs in the application loop (core 1,
  // priority 1), never in the HTTP handler (spec 3.4).  Own stage, so a watchdog reset during
  // a scan names the scan.
  supervisor::mark(supervisor::Task::App, supervisor::Stage::I2cScan);
  bsp::tick_i2c_scan();
  // A CH422G that failed at start is retried here (once per second at most), never in an HTTP handler.
  bsp::tick_expander_retry();
  // The full hardware test (Z-1016) runs here in slices of cfg::kHwtestSliceMs, never in an HTTP handler.
  hwtest::step();

  // SmartPanel background decoding runs in the app task, not in ui, so a long JPEG decode does not stall frames.
  if constexpr (board::kFeatures.display)
  {
    ui::background_step();
  }
  // Stage Services while the plugins and Grenton start (espPlatform 0.9.29 contract), so a hang there is reported
  // as `services`, not as the previous stage.
  if (!s_services_done)
  {
    supervisor::mark(supervisor::Task::App, supervisor::Stage::Services);
    step_services_start();
  }
  // Web sessions above the socket budget limit (TFTP window, core/sockets.h) are closed from here.
  web::apply_client_limit();
  web::liveness_step();
  // The screen preview block goes back to PSRAM when the web page stopped asking for it (Z-187 c).
  if constexpr (board::kFeatures.display)
  {
    web::screen_idle_step(millis());
  }
  // Wi-Fi setup wizard: queues the store of a successful trial to the httpd task (espPlatform 0.31.0, section 26).
  if constexpr (board::kFeatures.wifi)
  {
    web::wifi_setup_step();
  }
  // The kept /api/status reply is freed when no request reused it within its period (Z-726).
  web::status_cache_step(millis());
  // The WebSocket status push (operator 2026-11-02): a push queued to the httpd task when one is due.
  if constexpr (board::kFeatures.ws_push)
  {
    web::ws_push_step(millis());
  }
  // TF-Bus module: a SmartPanel flash copy goes to NVS here (core 1, priority 1), never on the tfbus task.
  if constexpr (board::kFeatures.tfbus_slave)
  {
    tfbus::store_step();
  }
  // SSD1306 service screen (Z-793): its only writer, once a second for 5 minutes after start or an S2 key press.
  if constexpr (board::kFeatures.oled_service)
  {
    supervisor::mark(supervisor::Task::App, supervisor::Stage::OledScreen);
    oled_service::step(millis());
  }
  // The LittleFS usage figure of the memory page is walked here (core 1), not in the web reply (Z-752).
  supervisor::mark(supervisor::Task::App, supervisor::Stage::FsUsage);
  core_fs::usage_step(millis());
  report_mem_stages(report_psram_once());

  supervisor::mark(supervisor::Task::App, supervisor::Stage::Idle);
  vTaskDelay(pdMS_TO_TICKS(cfg::kAppLoopPeriodMs));
}

} // namespace app
