#pragma once

// Stałe konfiguracyjne firmware – JEDYNE miejsce na liczby "magiczne"
// (czasy, progi, rozmiary, przydział zadań do rdzeni). Ustawienia zmieniane
// przez użytkownika są w lib/core/settings_model (NVS), nie tutaj.

#include <cstddef>
#include <cstdint>
#include <string>
#include <sdkconfig.h>
#include <sys/select.h>

#include "board_memory.h"
#include "cpu_clock_plan.h"
#include "mem_health.h"
#include "bsp/board.h"
#include "bus_runtime.h"
#include "core/build_switch.h"
#include "socket_budget.h"


namespace cfg
{

// ---------------------------------------------------------------------------
// Zadania FreeRTOS – przydział do rdzeni (docs/architektura.md, "Podział na rdzenie")
//
// Rdzeń 0 (PRO): stos Wi-Fi/lwIP (systemowe, prio 18-23), serwer HTTP, zadanie sieci.
// Rdzeń 1 (APP): interfejs (LVGL + dotyk) i pętla aplikacji (nadzór, zasilanie).
// LVGL na tym samym rdzeniu co inicjalizacja ekranu RGB (przerwanie sterownika) – zalecenie
// Waveshare (ESP32_Display_Panel, FAQ „screen drift”); sprawdzone na płytce: ui na rdzeniu 0
// dawało skoki całego obrazu.
// Interfejs ma najwyższy priorytet aplikacyjny na rdzeniu 1 – ruch sieciowy
// nie spowalnia reakcji na dotyk.

// ---------------------------------------------------------------------------
// `psram_stack`: the stack is allocated in PSRAM (core/task_start, operator decision 2026-10-14: radical SRAM
// reduction).  Allowed by the SDK (CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM) and safe for flash writes because
// this SDK keeps the cache on during them (XIP from PSRAM, Z-188).  Only for tasks with no ISR touching their
// stack and no DMA buffer or StaticSemaphore_t on it (docs/architektura.md, "Rozmieszczenie pamięci").  ui, net
// and loopTask keep internal stacks (the RGB screen task and the Wi-Fi API task stay as fast as before).
struct TaskSpec
{
  const char *name;
  uint32_t stack_bytes;
  uint8_t priority;
  int8_t core;
  bool psram_stack = false;
};
// Task stack table of the board (src/bsp/boards/<board>/board_spec.h kStacks, checked by validate_stacks()): the
// sizes of grenton, httpd, loopTask, logcon, cluplug, cluio and portal, whether their `psram_stack` is used and the
// Lua C-stack reserve.  `psram_stack` of the tasks below follows the board's stack table (board::kPlacement).
inline constexpr const board_model::StackPlan &kStacks = board::kStacks;
// True when any task stack of the board is in PSRAM (the PSRAM path of core/task_start and the flash I/O need,
// platform/docs/contract.md §32); kPsramTaskStacks: the stacks of logcon, cluplug, cluio and mqttio
// (StackPlan::psram).
// The clu stack follows kPsramStacks (StackPlan::psram or ::grenton_psram, Z-1014).
constexpr bool kPsramStacks = board::kPlacement.psram_stacks;
constexpr bool kPsramTaskStacks = board::kPlacement.task_stacks;

// Stos ui: pomiar 0.1.74 (autotest z ekranu, „Koszt ekranu”, OTA z nakładką) – najwięcej
// 6 400 B; 9 KB zostawia ponad 2 KB zapasu (Z-06).
constexpr TaskSpec kTaskUi{"ui", 9 * 1024, 4, 1};
// The ui task exists only with a display (its start in app.cpp, Z-766); shared code reads this, not the board feature.
constexpr bool kTaskUiBuilt = board::kFeatures.display;
// The lowest priority of a supervised task (loopTask, logcon, cluio, portal): such a task starves behind anything else
// on its core, so its missed feed says nothing about its own subsystem (crash blame, Z-897).
constexpr uint8_t kTaskLowPriority = 1;
constexpr TaskSpec kTaskNet{"net", 6 * 1024, 3, 0};
// Grenton on core 0 next to the network on a board with a display (core 1 carries the ui task and the RGB screen);
// on a board without a display on core 1, which is otherwise idle there while core 0 carries Wi-Fi and lwIP.
// Large buffers are on the heap (device list, UDP receive, TFTP packet).  The Lua parser recurses on this stack:
// 8 KB overflowed on require "om" (canary, stage grenton_load, 0.1.51).
// Dropped CLU frames (not opened or rejected by the key phase) in one running burst before the fault
// clu.framesRejected (Z-1002, op. 2026-12-02): a re-key during an OM discovery dropped 7 (2026-12-02), a single one
// appears too; 20 is well above that and still flags an OM that keeps using another project's key.
constexpr std::uint16_t kCluDroppedFramesFault = 20;
// Quiet time after the last dropped CLU frame that ends its burst (Z-1027, op. 2026-12-04): the re-key burst of an OM
// discovery lasts seconds (7 drops, 2026-12-02), so 60 s keeps a real burst together while single drops minutes or
// hours apart never add up to kCluDroppedFramesFault.
constexpr std::uint32_t kCluDropBurstWindowMs = 60000;
constexpr TaskSpec kTaskGrenton{"clu", kStacks.grenton, 2, board::kFeatures.display ? 0 : 1, kPsramStacks};
// Flash I/O task of espPlatform (platform/docs/contract.md §32, Z-1014): runs the LittleFS and NVS flash calls of the
// clu task when its stack is in PSRAM on a plain ESP32 (the KC868-A8); started only there (flash_io::kNeeded).
// Internal stack (a flash call needs one), 3 KB as the platform fixture (the task holds only the call frame of one
// esp_partition function, the flash driver runs below it).  Priority 4: above clu (2), the task it serves, so a
// waiting clu call is taken at once; on the clu core, so the hand-over does not wake the other core.
constexpr TaskSpec kTaskFlashIo{"flash_io", 3 * 1024, 4, kTaskGrenton.core, false};
static_assert(kTaskFlashIo.priority > kTaskGrenton.priority, "flash_io must preempt the clu task it serves");
// Longest wait of a routed flash call for the flash I/O task before the restart (RestartReason::FlashIo): one 4 KB
// sector erase takes up to about 400 ms by the flash datasheet (not measured on the board); 2000 ms (the platform
// fixture) covers several queued calls and stays below the task watchdog kWdtTimeoutMs (static_assert next to it).
constexpr uint32_t kFlashIoTimeoutMs = 2000;
// C-stack guard of the Lua VM (Z-545, docs/stack-audit.md R5): a Lua API entry on the grenton stack with less than
// this many bytes left raises the Lua error "C stack overflow" instead of overflowing the task.  It must exceed the
// longest path between two checks (the require path, about 8.4 KB, Z-557).  The size is a board fact
// (kStacks.lua_c_stack_reserve in the board spec, operator 2026-10-16: 10 KB on the S3 boards).
constexpr std::size_t kLuaCStackReserve = kStacks.lua_c_stack_reserve;
// Log output to UART0, lowest priority: the console does not delay work.  Core 0 since 0.2.6 (Z-200): the task
// starts UART0, so the UART interrupt and the TX ring critical sections run on core 0, not next to the RGB screen
// interrupt on core 1 (the task took 51 per mille of core 1 in 0.2.5).  At 3 KB about 1 100 B stayed free
// (0.1.70-0.1.74), less than the 1.5 KB reserve (Z-05).
constexpr TaskSpec kTaskLog{"logcon", kStacks.logcon, 1, 0, kPsramTaskStacks};
// Port-bridge plugins (GPIO, ADC, expanders), Lane::Fast, core 0.  Priority 6 (operator 2026-10-20, Z-770: raising
// it is approved): above httpd (kHttpdPriority 5), net (3) and grenton (2), below lwIP (tiT 18) and Wi-Fi, so a web
// reply no longer holds the 10 ms pin samples off core 0.  Only the short pass runs at 6 (pin reads, filters, output
// snapshot, view publish); file reads and writes, a configuration from the web page, I2C bus start/stop and scans and
// the task start drop to kCluPlugLongWorkPriority (plugins/host/long_work.h).
// 6 KB: the task also reads /plugins/board.json at start and writes files for the web UI
// (LittleFS + ArduinoJson on its stack).  Not measured yet (Z-29): /api/status tasks[].stack_free.
constexpr TaskSpec kTaskCluPlug{"cluplug", kStacks.cluplug, 6, 0, kPsramTaskStacks};
// Priority of the long work of the cluplug task (the priority of the task before 0.5.10): below grenton, as before.
constexpr uint8_t kCluPlugLongWorkPriority = 1;
// Period of the cluplug pass (Lane::Fast), kept on the tick grid (vTaskDelayUntil): 10 ms, the pin sample period.
constexpr uint32_t kCluPlugFastPeriodMs = 10;
// Pin sample period (operator 2026-10-19, Z-752; 10 ms operator 2026-10-20, Z-770; board limit pin_sample_ms, 10 ms
// on every board): the cluplug pass samples every input pin once per period (ESP32 channels with or without a module
// filter, expander ports); the module filters run their Inertion windows on this grid (lib/modules/din_module_filter).
// No sampler task of its own since 0.5.6 (the dinsamp task held the 2 / 5 ms module grids).
constexpr uint8_t kPinSampleMs = board::kLimits.pin_sample_ms;
static_assert(kPinSampleMs % kCluPlugFastPeriodMs == 0, "the pin sample period is a whole number of cluplug passes");
// Late-pass tolerance of the pin samples in periods (operator 2026-10-20, Z-770): a late pass takes the sample at
// once; up to this many periods past the due sample (40 ms between two reads at 10 ms) is normal, a later sample is a
// failed gap (plugins.sampler.missed, attention item, log line; lib/plugins/plugins_model pin_clock).
constexpr uint8_t kPinSampleLateTolerance = 3;
// Time without a counted late pin gap after which the next one logs its warning again (Z-1031, esp32-cpp.md Logging):
// a stall gives a run of gaps (about 30 in 3 s on the KC868-A8, 2026-12-04), logged once; 60 s apart they are
// separate events.
constexpr uint32_t kPinLateQuietMs = 60000;
// PCF857x expander plugin (docs/clu-plugins.md 14): most instances (board devices + operator expanders; a board fact,
// limit pcf_instances of the board spec), the retry period of a chip that does not answer, the wait for an own I2C bus
// mutex on the cluplug task for writes, start/stop and scan, and for the port read of a pin sample (0 = try once: a
// busy bus reuses the last word, the pin sample grid holds), and the wait for the published expander view.
constexpr uint8_t kPcfMaxInstances = board::kLimits.pcf_instances;
constexpr uint32_t kPcfRetryMs = 1000;
constexpr uint32_t kOwnI2cLockWaitMs = 20;
constexpr uint32_t kPcfReadLockWaitMs = 0;
constexpr uint32_t kPcfViewLockWaitMs = 5;
// Period of the configuration check of a TCA9554 with outputs (op. 2026-11-29): a chip that restarted after a
// brown-out turns every line into an input and its outputs off; one check per second finds it within a second, the
// same grid as the retry of a silent chip, for one 3-byte transfer (about 0.1 ms at 400 kHz).
constexpr uint32_t kPcfConfigCheckMs = 1000;
// While an ANALOG_DIN output ramps the grenton task comes back at most this often, so the ramp steps reach the
// port snapshot every 10 ms (I-15; the module steps every P + 1 ms).
constexpr uint32_t kAoutRampPassMs = 10;
// How long plugins::shutdown() waits for the cluplug task to apply the sleep hold.
constexpr uint32_t kCluPlugShutdownWaitMs = 2000;
// Poll period of that wait.
constexpr uint32_t kCluPlugShutdownPollMs = 10;
// Fault model (operator 2026-11-25, D1): one evaluation pass per second in the app loop; faults are reported to people
// (dashboard, notifications), so a second is far below any reaction time and keeps the pass cost negligible.
constexpr uint32_t kFaultsPeriodMs = 1000;
// Wait for the fault snapshot mutex: the holder only copies the entry table (at most 64 entries of 32 B); 5 ms like
// the other view locks, a busy lock gives the reader the previous answer or "unknown".
constexpr uint32_t kFaultsLockWaitMs = 5;
// Fault notifier (platform/docs/contract.md §31, §8; feature notify): the policy tick, the 15 s of the source, short
// against the shortest gather window (60 s) and the minute of the allowed hours.
constexpr uint32_t kNotifyTickMs = 15000;
// Longest wait of POST test for the owner task: 1 s of the source, several owner passes, well below the request
// watchdog guard.
constexpr uint32_t kNotifyTestWaitMs = 1000;
// Wait for the notifier's settings and publish locks: the same as the settings store lock (kConfigStoreLockWaitMs, a
// holder only copies or swaps a block).
constexpr uint32_t kNotifyLockWaitMs = 1000;
// No notification before this uptime: the longest start of a subsystem whose fault would be a false alarm is the
// network link and the display, bounded by the start watchdog window kWdtSetupTimeoutMs (60 s, Wi-Fi and LCD init).
constexpr uint32_t kNotifySettleMs = 60000;
// Broker acknowledgements (PUBACK) the MQTT client remembers for the notifier port: the notifier has one message in
// flight at a time (the delivery queue) and asks for its id at least every owner pass (20 ms); 8 ids leave room for the
// retained status and other messages acknowledged in between.  The alarm gateway can publish its whole outbox
// (board::kGateAlarm.command_queue QoS 1 commands) in one pass before the notifier looks, so its acks come on top
// (R-7; 0 outside the gatealarm class).
constexpr std::size_t kMqttAckSlots = 8 + board::kGateAlarm.command_queue;
// Largest notifier answer the MQTT client keeps for the owner task (one message): the generic answer is a ref of 64
// characters, a detail of 200 (notify_transport cuts fields to 200), an error code and the JSON keys and quotes; 400 B
// holds that with margin. A longer or fragmented answer is dropped and counted.
constexpr std::size_t kNotifyAnswerMax = 400;
// D16 (operator 2026-11-25): neither RTC nor SNTP time counts as a fault only 300 s after boot, which covers the first
// SNTP sync after a cold start including DHCP retries (D6 transient faults).
constexpr uint32_t kTimeInvalidGraceS = 300;
// Share of a board limit from which it counts as nearly full [per mille]: the page's LIMIT_WARN_RATIO 0.85 moved into
// firmware (D14).
constexpr uint16_t kBoardLimitWarnPermille = 850;
// rs485.noReply (D14, supervisor 2026-11-25): the timeouts of a bus rose within the last 5 s; the 1.21.0 page compared
// two status polls STATUS_PERIOD_MS 5000 apart, so the item stays as long as it did on the page.
constexpr uint32_t kRs485NoReplyWindowMs = 5000;
// rs485.txErrors (D14, supervisor 2026-11-25): a transmission error younger than 600 s is a fault, an older one only
// information on the page (the 1.21.0 page constant RS485_RECENT_S, the same age as cfg::kMqttRecentS).
constexpr uint32_t kRs485RecentS = 600;
// Wait for the mutex that guards the channel state copy shown in the web UI (publish from the
// cluplug task, read from the HTTP handler).  The holder only copies a few integers.
constexpr uint32_t kCluPlugViewLockWaitMs = 5;
// Largest file the plugin host writes for the web UI (/plugins/board.json, esp32.json, mqtt.json and
// the MQTT CA certificate mqtt-ca.pem).  4 KB: a PEM CA with a 4096-bit key fits.  The MQTT channel file
// has its own limit (kMqttFileMaxBytes).  Board limit (board::kLimits.buffers): 4 KB on every board.
constexpr size_t kCluPlugFileMaxBytes = board::kLimits.buffers.cluplug_file_bytes;
// Longest path of such a file, with the NUL ("/plugins/<id>.json").
constexpr size_t kCluPlugFilePathMax = 48;
// How long an HTTP handler waits for the plugin host to write a file.  The host takes the request
// in its next loop (10 ms); a LittleFS write with erase takes well under a second.
constexpr uint32_t kCluPlugFileWaitMs = 3000;
// Text buffer of /plugins/board.json in the PUT /api/board/pins handler (stack of httpd); the file
// of this board is about 60 B.
constexpr size_t kBoardConfigTextMax = 256;
// cluio task: Lane::Slow plugins (MQTT and 1-Wire, docs/clu-plugins.md 4.2, 12, 13).  Core 0, priority 1
// like cluplug (below grenton=2).  6 KB: reads /plugins/mqtt.json and the CA file at start (LittleFS +
// ArduinoJson) and decodes JSON payloads (document in PSRAM); the 1-Wire step adds a few hundred bytes
// (RMT calls, a 9-byte scratchpad).  Not measured yet: /api/status tasks[].stack_free.
constexpr TaskSpec kTaskCluIo{"cluio", kStacks.cluio, 1, 0, kPsramTaskStacks};
// Period of the cluio loop.  20 ms: an MQTT message reaches the module port within about one period.
constexpr uint32_t kCluIoPeriodMs = 20;
// mqttio task: the broker session of an image without the CLU emulation (the tfbus image), used only by the fault
// notifier (operator 2026-11-25, Q3; plugins/mqtt/notify_link.cpp), period kCluIoPeriodMs.  The same body as the
// cluio MQTT step without channels (settings copy, session, notifier pass), so the cluio size of the board's stack
// table (6 KB); core 0, priority 1 like cluio.  Stack in PSRAM where the board places stacks there: the task never
// calls connect() (esp-mqtt connects in mqtt_task, internal RAM, Z-878); the notifier's LittleFS writes are allowed on
// a PSRAM stack (docs/architektura.md "Bez mapowania pamięci flash").  Built only without the CLU emulation; shared
// code reads kTaskMqttIoBuilt.
constexpr TaskSpec kTaskMqttIo{"mqttio", kStacks.cluio, 1, 0, kPsramTaskStacks};
constexpr bool kTaskMqttIoBuilt = board::kFeatures.mqtt && !board::kFeatures.clu;
static_assert(!kTaskMqttIoBuilt || board::kFeatures.notify, "the mqttio session serves only the notifier");
// Wait of the mqttio task and the status readers for the link's status lock: a reader copies one MqttStatus, well under
// a millisecond; a missed lock skips one publication (the next loop publishes again) or returns the idle status.
constexpr uint32_t kMqttLinkLockWaitMs = 20;
// Task of the esp-mqtt client (created by esp_mqtt_client_start(), not by the firmware): stack and
// priority are passed in the client configuration.  The core is not configurable in this SDK
// (CONFIG_MQTT_TASK_CORE_SELECTION_ENABLED is off), so `core` is -1 (no affinity).  Size from the board's stack table
// (Z-742): 6 KB with MQTT TLS (the handshake runs on this stack, the ESP-IDF default is 6 KB as well), 4 KB on the
// KC868-A8 without TLS.  The stack stays in internal RAM: the esp-mqtt configuration of this SDK has only priority and
// size for the task, no memory caps (0.2.7).
constexpr TaskSpec kTaskMqttClient{"mqtt_task", kStacks.mqtt_client, 1, -1};
// MQTT plugin limits (docs/clu-plugins.md 12).  Channels of /plugins/mqtt.json, longest topic (own or
// built), longest JSON field path, longest payload taken (a longer one is a counted error).  The "no data"
// time of the inputs is one value of the settings (settings::kMqttTimeoutDefaultS 240 s, D-41).
constexpr size_t kMqttMaxChannels = board::kLimits.mqtt_channels;
constexpr size_t kMqttTopicMax = 96;
constexpr size_t kMqttFieldMax = 32;
constexpr size_t kMqttPayloadMax = 256;
// Press gestures of an MQTT binary input (docs/api.md, MQTT values; operator 2026-11-27): openClu presses and releases
// the input with its own clock.  Each time sits well inside its band of lib/modules/button_timing (checked in
// mqtt_plugin.cpp against those constants), so a loop period or a 100 ms timer step never moves it to another event:
// click 200 ms (OnClick up to 500 ms on a SmartPanel button, 750 ms on a DIN), short 1200 ms (OnShortPress band 751 ms
// to 2000 ms), long 2600 ms (OnLongPress above 2000 ms).  hold:<s> holds 1..600 s (10 min bounds a forgotten hold).
constexpr uint32_t kMqttGestureClickMs = 200;
constexpr uint32_t kMqttGestureShortMs = 1200;
constexpr uint32_t kMqttGestureLongMs = 2600;
constexpr uint16_t kMqttGestureHoldMaxS = 600;
// Gestures waiting behind the running one on a channel: two cover a double click sent at once; more are refused.
constexpr uint8_t kMqttGestureQueue = 2;
// Longest display name of an MQTT channel, in bytes (a Polish letter takes two).
constexpr size_t kMqttNameMax = 32;
// Largest /plugins/mqtt.json and body of PUT /api/plugins/config?id=mqtt.  16 channels at every maximum
// length with name, type, pause and field path take at most about 7.2 KB (mqtt_model::config_text_max,
// checked at compile time in mqtt_files.cpp); 8 KB leaves room.  Board limit (board::kLimits.buffers; 2 KB for the 4
// channels of the KC868-A8).  Buffers of this size are taken per write (PSRAM first).
constexpr size_t kMqttFileMaxBytes = board::kLimits.buffers.mqtt_file_bytes;
// Modbus channel plugin (docs/clu-plugins.md 16).  Channels of /plugins/modbus.json (board limit).  Largest file and
// body of PUT /api/plugins/config?id=modbus: 32 channels at every maximum length take at most about 10.1 KB
// (modbus_model::config_text_max, checked at compile time in modbus_files.cpp); 12 KB leaves room.  Board limit
// (board::kLimits.buffers; 0 on a board without Modbus).  Buffers taken per write (PSRAM first).
constexpr size_t kModbusMaxChannels = board::kLimits.modbus_channels;
constexpr size_t kModbusFileMaxBytes = board::kLimits.buffers.modbus_file_bytes;
// Response timeout of every channel request (the OM ModbusRTU ResponseTimeout default is the transport's 300 ms).
constexpr uint16_t kModbusResponseTimeoutMs = 300;
// A failed write of an output channel is tried again after this long (a dead device does not hold the bus).
constexpr uint32_t kModbusRetryMs = 1000;
// Wait for the mutex of the Modbus view and of the saved file copy; the holder copies.
constexpr uint32_t kModbusViewLockWaitMs = 5;
// Largest file the plugin file writer may write (its copy is taken per write and freed after it, Z-515).
constexpr size_t kCluPlugWriteMaxBytes =
    kModbusFileMaxBytes > kMqttFileMaxBytes
        ? (kModbusFileMaxBytes > kCluPlugFileMaxBytes ? kModbusFileMaxBytes : kCluPlugFileMaxBytes)
        : (kMqttFileMaxBytes > kCluPlugFileMaxBytes ? kMqttFileMaxBytes : kCluPlugFileMaxBytes);
// Received events waiting for the cluio task (each about 360 B, queue in PSRAM).  A full queue drops the event and
// counts it.  At most 16.
constexpr size_t kMqttEventQueueMax = 16;
// The alarm gateway of the gatealarm image (no channels) queues only Connected, Disconnected and Error (its data goes
// to the slot store, docs/gate-alarm/alarm.md 6.2): 4 events cover a reconnect burst (error, disconnect, connect).
constexpr size_t kMqttGateEventQueueLen = 4;
constexpr size_t kMqttEventQueueLen =
    board::kFeatures.gate_alarm ? kMqttGateEventQueueLen
    : 2 * board::kLimits.mqtt_channels < kMqttEventQueueMax ? 2 * board::kLimits.mqtt_channels
                                                            : kMqttEventQueueMax;
// MQTT alarm gateway (docs/gate-alarm/alarm.md 6.2): one latest-state slot per topic.  Longest payload: about twice
// the largest beWave device message seen (545 B); longest topic: prefix (64) + "/alarms/" (8) + name limit of the
// board + "/tx" (3) + 1 = 172 B with 96-byte names; slots: every device, profile and scene topic, the stale duplicate
// topics and the system topic (233 with the board plan of 128 + 32 + 56 + 16 + 1).
constexpr size_t kGateAlarmPayloadMax = 1024;
constexpr size_t kGateAlarmTopicMax = 64 + 8 + board::kGateAlarm.name_bytes + 3 + 1;
constexpr size_t kGateAlarmSlots = static_cast<size_t>(board::kGateAlarm.devices) + board::kGateAlarm.zones +
                                   board::kGateAlarm.scenes + board::kGateAlarm.stale_topics + 1;
// Longest command payload the Grenton task posts to the hub: the payloads verified live on the hub 2026-11-22
// (docs/gate-alarm/alarm.md 4.1: {"on_off":1}, {"on_off":0}, {"action":"START"}, {"action":"ARM"},
// {"action":"DISARM"}), the longest 19 B; 24 leaves room without padding the outbox (board::kGateAlarm.command_queue
// entries).  A longer one is refused.
constexpr size_t kGateAlarmCommandMax = 24;
// Wait for the slot store lock: the client task copies one message (about 1 KB) and the Grenton task takes one; a
// missed lock drops the message and counts it (the next retained snapshot restores it).
constexpr uint32_t kGateAlarmLockWaitMs = 5;
// GATE ALARM runtime of the grenton task (docs/gate-alarm/alarm.md 3.3, 3.4, 4.1, 5.1, D13):
// State 1 falls to 0 without a live system message for 3 x the 31 s interval seen on the hub [BW].
constexpr uint32_t kGateAlarmLiveTimeoutMs = 93000;
// A snapshot is complete after this quiet time: the retained burst takes about 3 ms [BW]; 2 s leaves room for broker
// latency (hypothesis of spec 3.4, to be verified on the hub, Z-594).
constexpr uint32_t kGateAlarmSnapshotQuietMs = 2000;
// A command is counted unconfirmed when its value did not follow within this time: the hub confirms within
// milliseconds [BW].
constexpr uint32_t kGateAlarmUnconfirmedMs = 5000;
// Commands per target per second (spec D13).
constexpr uint8_t kGateAlarmPerTargetPerS = 2;
// Slots taken from the gateway store per grenton loop pass: each message is parsed (about 1 KB of JSON), so a
// snapshot burst of up to kGateAlarmSlots messages is spread over passes and the watchdog is fed between them
// (233 slots in about 15 passes of cfg::kGrentonLoopMaxMs).
constexpr size_t kGateAlarmSlotsPerPass = 16;
// Wait of the web page for the grenton task to answer a GATE ALARM request (forget, hub confirmation, map restore):
// the task takes it in its next loop pass (at most kGrentonLoopMaxMs plus one Lua slice and one map file write).
constexpr uint32_t kGateAlarmRequestWaitMs = 2000;
// Poll period of that wait.
constexpr uint32_t kGateAlarmRequestPollMs = 10;
// Lock wait for the GATE ALARM view, status, map copy and request slot (the grenton task holds the lock while it
// serialises the view, a few ms).
constexpr uint32_t kGateAlarmViewLockWaitMs = 50;
// Largest map file /gate-alarm/map.json (and the "gate_alarm_map" of a backup): a device entry is about 70 B plus its
// name and type, a zone or scene entry about 50 B plus its name; with the board plan (128 devices, 88 zones and scenes,
// names up to name_bytes shown, full names usually shorter) the observed hub (77 devices) needs about 10 KB.  A
// larger table is not saved (logged once, shown on the dashboard).
constexpr size_t kGateAlarmMapFileMax = 48u << 10;
// Wait before a failed map save is tried again (R-2): a busy LittleFS or a short lack of file descriptors passes within
// seconds; 10 s keeps a lasting failure to six flash write attempts per minute.
constexpr uint32_t kGateAlarmMapRetryMs = 10000;
// Jablotron objects listed as "not supported" on the page (GET /api/gate-alarm "unsupported"): the stubs exist only
// for old projects (docs/gate-alarm/alarm.md 2.6), a handful at most; 16 names keep the list on the stack (64 B).
constexpr size_t kGateAlarmUnsupportedMax = 16;
// Largest web view of the table (bewave_map::view_json, GET /api/gate-alarm): per device up to about 420 B plus five
// copies of a display name (an input and an output entry with name and type, one problem entry); per zone or scene
// about 430 B plus a name, the arming text, three problem entries and its stale topics (each up to name_bytes); the
// unsupported list (kGateAlarmUnsupportedMax om.lua names of up to 64 B); 768 B of header, counters and controls.
// The worst case is far above a real hub (77 devices, a few profiles), but the buffer lives in PSRAM.
constexpr size_t kGateAlarmViewMax =
    static_cast<size_t>(board::kGateAlarm.devices) * (420u + 5u * board::kGateAlarm.name_bytes) +
    (static_cast<size_t>(board::kGateAlarm.zones) + board::kGateAlarm.scenes) *
        (430u + (5u + board::kGateAlarm.stale_topics) * board::kGateAlarm.name_bytes) +
    kGateAlarmUnsupportedMax * 70u + 768u;
// Events handled in one cluio loop, so a flood cannot starve the watchdog feed.
constexpr size_t kMqttEventsPerLoop = 8;
// Receive and send buffer of the client (internal RAM, the client allocates them while MQTT is on).  Board limits
// (board::kLimits.buffers, Z-742): 1 024 B each on the S3 boards, 512 B on the KC868-A8, receive 1 536 B in the
// gatealarm class; each holds the longest frame of the topic and payload above (checked in
// plugins/mqtt/mqtt_client.cpp, and of the alarm gateway in plugins/mqtt/mqtt_gate.cpp).
constexpr int kMqttInBufferBytes = board::kLimits.buffers.mqtt_in_buffer_bytes;
constexpr int kMqttOutBufferBytes = board::kLimits.buffers.mqtt_out_buffer_bytes;
// Internal free RAM below which a switched-on MQTT plugin does not start its session (board limit, Z-742): the
// dashboard shows last_error low_memory, and the check repeats every kMqttReconnectMs.
constexpr uint32_t kMqttStartFreeBytes = board::kLimits.buffers.mqtt_start_free_bytes;
// Limit of one network operation of the client (connect, TLS handshake step, write).  Stopping the client
// waits for the client lock, which the client task holds while it connects; the worst case with a broker
// host name that does not resolve (DNS) is not measured (Z-574).
constexpr int kMqttNetworkTimeoutMs = 4000;
// A client stop (esp_mqtt_client_stop + destroy) longer than this is logged: diagnostic threshold of Z-574.
constexpr uint32_t kMqttStopWarnMs = 2000;
// Wait before the client reconnects after a lost connection.
constexpr int kMqttReconnectMs = 5000;
// Bytes of messages waiting in the client outbox: only the QoS 1 "online" / "offline" status waits there for its
// acknowledgement; every QoS 0 message is written to the socket by the cluio task itself (kMqttSendPerLoop).  Board
// limit (board::kLimits.buffers): 8 KB with PSRAM, 2 KB on the KC868-A8.
constexpr uint64_t kMqttOutboxLimitBytes = board::kLimits.buffers.mqtt_outbox_bytes;
// Messages the cluio task publishes in one loop (output channels first, then the port mirror and the kc868
// temperatures, docs/clu-plugins.md 12.5, 12.7), and the time it may spend on them.  esp-mqtt sends a queued
// (enqueued) message only once per pass of its own task, which then waits up to 1 s for incoming data
// (MQTT_POLL_READ_TIMEOUT_MS of this SDK): messages left at 1 per second (live test 0.3.24, M01).  Published from
// cluio instead: a change leaves within one loop (20 ms), a burst of 21 mirror ports within 3 loops; a list of 48
// modules (several hundred ports) within about 1.5 s.  The time limit ends a loop whose socket writes are slow (one
// write waits at most kMqttNetworkTimeoutMs; a client stop is not bounded by it, Z-574).
constexpr uint16_t kMqttSendPerLoop = 8;
// Subscribe and unsubscribe calls the cluio task makes in one loop pass: each waits up to kMqttNetworkTimeoutMs on a
// full send buffer, so a long topic list is spread over passes and the other cluio plugins (1-Wire, RS485, Modbus,
// GATE) keep running (review 2026-11-10); 48 channels resubscribe within 12 passes (about 0.25 s).
constexpr uint8_t kMqttSubscribesPerStep = 4;
constexpr uint32_t kMqttSendLoopMs = 40;
// A rejected payload or a refused publish keeps the plugin at "warn" and on the dashboard this long after the last
// one (live test M03: a counter since the start never cleared).
constexpr uint32_t kMqttRecentS = 600;
// Repeated connections that mean the broker keeps dropping openClu (live test M04: a second client with the same
// client id): at least this many connections within the window.
constexpr uint8_t kMqttFlapConnects = 4;
constexpr uint32_t kMqttFlapWindowMs = 300000;
// Field picker (docs/clu-plugins.md 12.9): bytes kept of the last message of each input channel and of each topic of
// a listen session, and the topics one session keeps (board facts); the allowed session lengths.
constexpr size_t kMqttLastPayloadBytes = board::kLimits.mqtt_last_payload_bytes;
constexpr size_t kMqttListenTopics = board::kLimits.mqtt_listen_topics;
constexpr uint32_t kMqttListenMinS = 60;
constexpr uint32_t kMqttListenMaxS = 300;
// A refused subscription of the listen filter (client not ready) is tried again after this long, not every loop.
constexpr uint32_t kMqttListenRetryMs = 1000;
// Wait for the mutex of the MQTT view (published by cluio, read by HTTP handlers); the holder copies.
constexpr uint32_t kMqttViewLockWaitMs = 5;

// 1-Wire plugin (docs/clu-plugins.md 13).  Longest wait for one RMT transaction (a reset with its 1 ms
// reception, or 10 bytes of slots, 0.7 ms each byte); a dead RMT returns within this limit.
constexpr uint32_t kOneWireOpTimeoutMs = 20;
// Period of a read cycle (convert all sensors, wait up to 750 ms, read each one).  60 s (D-42, operator
// decision 2026-10-13): room temperature changes slowly and every cycle costs 0.75 s of bus time plus about
// 15 ms per sensor.
constexpr uint32_t kOneWirePeriodMs = 60000;
// Failed read cycles in a row after which a connected sensor is lost (OnDisconnect, port "no data").
// 3 cycles = 180 s (D-42): one disturbed cycle (CRC error) does not disconnect a sensor.
constexpr uint8_t kOneWireLostAfterReads = 3;
// Retries of one scratchpad read inside a cycle (a CRC error is noise on the line); 1 (D-42).
constexpr uint8_t kOneWireReadRetries = 1;
// Valid readings averaged into the value a sensor reports (lib/plugins/onewire_model reading_average.h, D-42).
constexpr uint8_t kOneWireAverageReads = 3;
// Search steps of one scan before it gives up: one step per device of a full bus table (onewire_model::kSensorCap,
// 25, A-30) plus 10 for broken or repeated steps; the pass stays bounded (35 x 25 ms at most).
constexpr uint8_t kOneWireScanMaxSteps = 35;
static_assert(kOneWireScanMaxSteps == onewire_model::kSensorCap + 10, "scan steps follow the bus table size");
// Automatic scan of every running bus (A-131, op. 2026-12-02): one pass per read cycle.  A pass costs (n + 1) search
// steps of at most 25 ms (docs/clu-plugins.md 12.1), 0.65 s for 25 sensors, about 1 % of bus time; a new sensor is
// bound within 60 s.  The cluplug task (prio 6, 10 ms pin sampling) preempts cluio (prio 1) and RMT times the slots in
// hardware, so the pin sampling is not touched and no step is longer than a manual scan step.
constexpr uint32_t kOneWireAutoScanMs = 60000;
// Thermometers one automatic bind request carries, and entries of each list of the binding view (new sensors,
// unbound ones): one hub module's worth (devices::kMaxSensorsPerHub, A-30); a pass that finds more posts the first
// 25 and the rest after those are bound.  Request and view live in PSRAM (grenton OneWireBindBox).
constexpr size_t kOneWireBindMax = 25;
// Hub modules the automatic binding created that the page names as new (op. 2026-12-02): one is created only while
// the list has no hub, so a second appears only after the first was removed; 4 covers that with room.
constexpr size_t kOneWireNewHubsMax = 4;
// Recheck of the thermometers bound in openClu that the loaded project has no ONEW_SENSOR object for (the warning
// "Nowy termometr ..."): every 5 s, so a project sent by OM, a forget or a list change shows within 5 s without
// hooks into each of them; one recheck is at most 160 lookups over the object slots (well below 1 ms).
constexpr uint32_t kOneWireNewCheckMs = 5000;
// Wait for the mutex of the bind request and view (cluio posts with no wait, httpd copies, grenton takes and
// publishes; each holder only copies).
constexpr uint32_t kOneWireBindLockWaitMs = 5;
// After a driver start failure the plugin tries again after this long.
constexpr uint32_t kOneWireRestartMs = 30000;
// Wait for the mutex of the 1-Wire view (published by cluio, read by HTTP handlers); the holder copies.
constexpr uint32_t kOneWireViewLockWaitMs = 5;
// Body of PUT /api/plugins/onewire/calibration: 100 B for each entry of the board's sensor limit (the firmware
// writes an entry in at most 70 B; a client may send longer number texts and spaces) and 128 B around them.  Read
// into PSRAM for the request only (KC868-A8: 2128 B, S3 boards: 16 128 B).
constexpr size_t kOneWireCalBodyMaxBytes = 128 + 100 * static_cast<size_t>(board::kLimits.sensors);

// RS485 / Modbus RTU transport (docs/clu-plugins.md 15).  UART driver rings in internal RAM (the ISR fills them);
// 1 KB each holds four of the largest frames (256 B), one transaction is in flight per bus.
constexpr int kRs485RxRingBytes = 1024;
constexpr int kRs485TxRingBytes = 1024;
// Requests queued per bus (consumers: plugin channels and GATE objects); a full queue refuses the submit.
constexpr uint8_t kRs485QueueSlots = 8;
// A result its consumer did not take within this time is dropped (the consumer is gone or reconfigured).
constexpr uint32_t kRs485ResultKeepMs = 10000;
// Slack added to the wire time of a request frame before a still-busy transmitter counts as a driver failure
// (Z-863 A4-01, modbus_model::tx_budget_ms): covers the cluio poll cadence and the RS485 direction switch, both a few
// ms; 50 ms keeps a margin of an order of magnitude without hiding a transmitter that really hangs.
constexpr uint32_t kRs485TxSlackMs = 50;
// Wait for the mutex of the bus queues and statistics (cluio, consumers, HTTP handlers); the holder copies.
constexpr uint32_t kRs485LockWaitMs = 5;
// After a driver start failure the bus tries again after this long.
constexpr uint32_t kRs485RestartMs = 30000;
// GATE slave role: longest time a reply may take to leave the transmitter (the largest frame of 256 bytes at 1200
// baud with 11 bits per character takes 2.35 s); longer is a driver failure.
constexpr uint32_t kRs485SlaveTxMaxMs = 3000;

// ---------------------------------------------------------------------------
// TF-Bus module of the tfbus image (src/tfbus/, docs/tfbus-spec.md).
// tfbus task: the TF-Bus module link of the tfbus image (docs/tfbus-spec.md §5.2).  Core 1 (core 0 carries Wi-Fi,
// lwIP and httpd), priority 12, above every other task of the image (ui 4, httpd 5), so a received request is handled
// at once.  4 KB from the board's stack table (board::kStacks.tfbus); always internal RAM: it is the reply latency
// path and a PSRAM stack must not map flash (check_flash_map).
constexpr TaskSpec kTaskTfbus{"tfbus", kStacks.tfbus, 12, 1, false};
// The tfbus task exists only in the tfbus image; shared code reads this, not the board feature.
constexpr bool kTaskTfbusBuilt = board::kFeatures.tfbus_slave;
// UART driver receive ring of the tfbus task: 1 KB hold about 90 ms of a fully loaded bus at 115200 baud.
constexpr int kTfbusUartRxBytes = 1024;
// UART event queue length (one event per FIFO threshold, time-out or line error).
constexpr int kTfbusUartEvents = 16;
// Bytes the tfbus task takes from the UART driver per read: a stack buffer of the 4 KB task stack (kStacks.tfbus);
// 64 B hold two longest master frames (30 B, spec §5.4), so one read usually takes a whole frame.
constexpr std::size_t kTfbusReadChunk = 64;
// Tries to join the UART event queue to the wake set (Z-839): the queue must be empty to join, and the CLU may
// already poll, so an event can slip in between the reset and the add (microseconds); 3 tries make a miss
// practically impossible while a failure stays bounded (A6-08).
constexpr int kTfbusWakeSetTries = 3;
// Copy attempts of a tfbus status reader while the writer moves on: one publish every kTfbusPublishMs and a copy
// takes microseconds, so a second attempt is already rare.
constexpr int kTfbusStatusReadTries = 4;
// RX FIFO full threshold: 32 bytes, above the 30-byte longest master frame (spec §5.4), so a frame is normally read
// on the time-out event.
constexpr uint8_t kTfbusRxFullThreshold = 32;
// RX time-out in symbols: 2 (about 174 µs at 115200 baud) – only a wake-up of the task, never a frame end (Z-808).
constexpr uint8_t kTfbusRxTimeoutSymbols = 2;
// Longest wait for one UART event; the task feeds the watchdog after every wake-up and waits less when a link
// deadline (SEEK reply, IO8 address loss, SmartPanel receive reset) is nearer.
constexpr uint32_t kTfbusEventWaitMs = 100;
// Transmit guard (deviation A-119): a Reply is allowed only within 15 ms of a complete frame for us (the CLU time-out
// is 20 ms, spec L13), and a transmission longer than (len + 1) characters plus 1 ms trips the guard.
constexpr uint32_t kTfbusReplyWindowUs = 15000;
constexpr uint32_t kTfbusGuardMarginUs = 1000;
// Period of the status snapshot the tfbus task publishes for the web (double buffer, docs/api.md GET /api/tfbus).
constexpr uint32_t kTfbusPublishMs = 250;
// Dashboard: no CLU poll for longer than this while addressed is an anomaly (spec §5.6).
constexpr uint32_t kTfbusCluSilenceMs = 5000;
// Dashboard: XOR errors count as "rising" while the last new one is younger than this.
constexpr uint32_t kTfbusXorRisingMs = 60000;
// Dashboard: a reply latency at or above this is an anomaly (spec R-L4: never 15 ms or more).
constexpr uint32_t kTfbusLatencyLimitUs = 15000;
// Dashboard: late replies, stale requests, line errors and FIFO overflows are an anomaly while their counter rose
// within this window: one dashboard poll cycle plus margin, so a rise is never missed between two polls.
constexpr uint32_t kTfbusAnomalyWindowMs = 60000;
// The tfbus task waits one tick after this many event waits of 0 ms in a row, so a model that reports work it cannot
// do yet never keeps the task (priority 12) from yielding to lower tasks.
constexpr uint8_t kTfbusZeroWaitLimit = 4;
// SmartPanel screen of the tfbus image (src/tfbus/smartpanel/sp_screen.cpp, stage 1d-3): the tfbus task fills a new
// snapshot for the ui at most every kTfbusSnapMinMs (the 50 ms of the CLU image's snapshot producer); the ui task
// copies it in at most kTfbusSnapCopyTries attempts, then keeps its last copy; no snapshot within kTfbusSnapFirstMs
// of the start (the module's boot block is 607 ms) shows the service UI instead; the touch input queue to the model
// holds kTfbusInputQueueLen events (the CLU image's kSmartPanelInputQueueLen).
constexpr uint32_t kTfbusSnapMinMs = 50;
constexpr uint8_t kTfbusSnapCopyTries = 3;
constexpr uint32_t kTfbusSnapFirstMs = 5000;
constexpr size_t kTfbusInputQueueLen = 16;
// IO_MODULE_DIN_8 model of the tfbus image (src/tfbus/io8/, Z-992): a failed write of the outputs to the board's
// output expander is tried again after this long (the board I2C bus is shared with the RTC; one try per second keeps
// a dead expander from taking the bus, and a changed output mask is written at once anyway).
constexpr uint32_t kTfbusIo8OutputRetryMs = 1000;

// Port bindings with an irregularity kept for the web page (all are counted).
constexpr uint8_t kCluPlugIssueMax = 8;
// Plugin files that are not a working plugin, kept for the web page (all are logged).
constexpr uint8_t kCluPlugFileIssueMax = 4;
// Arduino loop task (loopTask): core 1, priority 1 (set by Arduino); its stack size and the httpd stack size from the
// board's stack table (main.cpp SET_LOOP_TASK_STACK_SIZE, the memory page in core/task_start).
constexpr uint32_t kLoopTaskStackBytes = kStacks.loop_task;
constexpr uint32_t kHttpdStackBytes = kStacks.httpd;
// Whether the httpd task stack is in PSRAM (httpd_config_t::task_caps): the board's stack table, false on every board
// since 0.3.25 (operator 2026-10-16) because its handlers map flash (self-test, OTA, partition list), which a task
// with a PSRAM stack must not do.  web/http_server.cpp falls back to internal RAM when a PSRAM start fails.
constexpr bool kHttpdStackInPsram = board::kPlacement.httpd_psram;
// httpd stays on core 0 next to lwIP (tiT) and the Ethernet/Wi-Fi tasks on every board (Z-726, 2026-10-19): on core 1
// of a board without a display its priority 5 would preempt the grenton task (priority 2, the CLU answers) and the app
// loop for the whole JSON build of a page, and the idle task of core 1 is watched as well (supervisor apply_wdt), so a
// back-to-back client would starve core 1 instead.  The load bound is the idle floor pacing below, on either core.
constexpr uint8_t kHttpdPriority = 5;
constexpr int8_t kHttpdCore = 0;
static_assert(kTaskCluPlug.priority > kHttpdPriority && kCluPlugLongWorkPriority < kTaskGrenton.priority,
              "the cluplug pass preempts httpd, its long work yields to clu (Z-770)");

// ---------------------------------------------------------------------------
// Pętla aplikacji i watchdog
// ---------------------------------------------------------------------------
constexpr uint32_t kAppLoopPeriodMs = 50;
constexpr uint32_t kBootSerialWaitMs = 6000; // time to open a terminal, only after power-on and a USB reset
constexpr uint32_t kWdtSetupTimeoutMs = 60000; // start: łączenie z Wi-Fi, inicjalizacja LCD
constexpr uint32_t kWdtTimeoutMs = 10000;      // praca normalna
static_assert(kFlashIoTimeoutMs < kWdtTimeoutMs, "a routed flash call fails before the waiting task's watchdog");
// A task counts as alive when it fed the watchdog within this time (OTA confirmation check).
constexpr int32_t kTaskAliveMs = 5000;
// After flush() the USB host must still receive the last log lines before a restart drops the port.
constexpr uint32_t kRestartLogDrainMs = 100;
// Restart and deep sleep (Z-581): how long the shutdown path waits for the ui task to stop the RGB panel.  The ui
// task checks the request at the top of every pass and passes come every cfg::kUiPeriodMaxMs at most (screen off:
// cfg::kUiScreenOffPollMs), so one pass fits; on a timeout the restart goes on with openClu running.
constexpr uint32_t kRestartDisplayStopMs = 100;
// Pixel clock change vs panel stop: wait for the other side's driver call (a few microseconds of register writes).
constexpr uint32_t kDisplayPanelLockWaitMs = 20;
// Deep sleep: the HTTP answer to the sleep request must leave before Wi-Fi goes down; how long to wait for the
// finger to lift (otherwise the panel wakes at once) and the sample time of the touch INT line meanwhile; after
// flush() the USB host must still receive the last log lines before sleep drops the port.
constexpr uint32_t kDeepSleepGraceMs = 800;
constexpr uint32_t kTouchReleaseWaitMs = 3000;
constexpr uint32_t kTouchIntSampleMs = 60;
// Consecutive failed GT911 reads after which a held finger counts as lifted (lib/ui/touch_replay TouchFilter): one
// I2C glitch must not end a press (it would click), but a dead bus must not hold a press forever; 5 reads are
// about 150 ms at the LVGL pointer period.
constexpr uint8_t kTouchFailReleaseReads = 5;
// Consecutive failed reads after which the GT911 is polled only once per kTouchBackoffMs: a hung bus costs up to
// kI2cTimeoutMs + kI2cLockWaitMs (150 ms) per read, which would stall every ui frame.
constexpr uint8_t kTouchBackoffAfter = 3;
constexpr uint32_t kTouchBackoffMs = 1000;
static_assert(kTouchBackoffAfter <= kTouchFailReleaseReads, "the back-off starts before or with the forced release");
// Pause after the log flush before deep sleep: the flush only queues the last lines, this gives the console UART time
// to send them (no recorded measurement, Z-598).
constexpr uint32_t kSleepLogDrainMs = 50;
// Mutex waits of the settings store, the CH422G expander and the power manager.  Each bounds how long a caller waits
// for the current holder before it gives up and reports the failure; the values date from the first import
// (CH422G: 0.2.30) and have no recorded measurement of the longest holder (Z-598).
constexpr uint32_t kConfigStoreLockWaitMs = 1000;
// The notifier's lock wait and settle time follow the values they are taken from (see kNotifyLockWaitMs).
static_assert(kNotifyLockWaitMs == kConfigStoreLockWaitMs, "notifier lock wait differs from the settings lock");
static_assert(kNotifySettleMs == kWdtSetupTimeoutMs, "notifier settle time differs from the start window");
constexpr uint32_t kCh422gLockWaitMs = 200;
constexpr uint32_t kPowerLockWaitMs = 200;
// An HTTP request has its own task watchdog user with the same limit kWdtTimeoutMs.  Every received piece of a body
// feeds it, a receive timeout does not: a stalled body is refused before another wait would reach the limit (Z-236),
// after one kHttpRecvTimeoutS with these values, so kHttpBodyRecvRetries never counts here.

// Crash-loop escalation (Z-542, docs/stack-audit.md section 3; lib/core/crash_escalation).  The four numbers below
// are the defaults the operator approved on 2026-10-16 and may adjust.
// Crashes in a row of any kind -> safe mode: no screen UI; network, web and OTA stay, so a fixed firmware can be
// loaded.
constexpr uint32_t kSafeModeCrashThreshold = 4;
// Crashes (or fault restarts) attributed to one subsystem -> that subsystem is not started (Grenton, plugins, screen
// UI), the web server serves only the rescue routes, the network ignores its stored settings (factory AP), the
// settings start from the defaults (a crash during setup()).
constexpr uint8_t kCrashPartThreshold = 2;
// Crashes of the web server -> no web server and the access point only.
constexpr uint8_t kCrashWebOffThreshold = 4;
// Crashes in a row of any kind -> Rescue: every optional part off, rescue web routes, factory AP, and the firmware's
// own restarts refused (only OTA and the user's reboot restart openClu).
constexpr uint32_t kCrashRescueThreshold = 8;
// Fault restarts in a row (internal memory shortage, Lua panic) -> Rescue.
constexpr uint8_t kSwRestartRescueThreshold = 6;
// Stable run after setup() that clears the crash counters (the decision of the running boot stays).
constexpr uint32_t kCrashStreakResetAfterMs = 10u * 60u * 1000u;

// Nowy firmware po OTA: potwierdzenie po tylu ms poprawnej pracy
// (wszystkie zadania żyją, serwer WWW działa). Brak potwierdzenia do
// kOtaValidateDeadlineMs -> powrót do poprzedniej wersji.
constexpr uint32_t kOtaValidateAfterMs = 60u * 1000u;
// While an image waits for confirmation the app loop queues a local probe to the web server task this often, and the
// server counts as live for three periods: a slow client can hold it (up to kHttpSessionIdleLimitMs, Z-894), and the
// confirmation only needs one good moment before kOtaValidateDeadlineMs (Z-896).
constexpr uint32_t kOtaWebProbeMs = 5000;
constexpr uint32_t kOtaWebAliveMs = 3 * kOtaWebProbeMs;
constexpr uint32_t kOtaValidateDeadlineMs = 5u * 60u * 1000u;

// Pamięć wewnętrzna: długotrwale poniżej progów -> kontrolowany restart.
constexpr size_t kHeapMinFreeInternal = board::kLimits.heap_min_free_internal;
constexpr size_t kHeapMinBlockInternal = board::kLimits.heap_min_block_internal;
// Free stack bytes (high-water mark) below which a task stack counts as low (board limit).
constexpr uint32_t kStackMinFreeBytes = board::kLimits.stack_min_free;
// The three memory thresholds of the board for lib/core/mem_health (heap watchdog, stack check, web API).
inline constexpr mem_health::Thresholds kMemThresholds{board::kLimits.heap_min_free_internal,
                                                       board::kLimits.heap_min_block_internal, kStackMinFreeBytes};
// Internal RAM the Lua heap and the per-object state of the script leave free (Z-515; board limit, at least
// kHeapMinFreeInternal by validate() rule 11).
constexpr uint32_t kLuaReserveInternal = board::kLimits.script_reserve_internal;
constexpr uint32_t kHeapLowRestartMs = 5u * 60u * 1000u;
constexpr uint32_t kHeapCheckPeriodMs = 5000;
// The largest free internal block is a walk of the heap under its lock (interrupts of the calling core
// masked): measured in an esp_timer (task on core 0) with this period, never on core 1 (Z-200).  The app loop
// check (every kHeapCheckPeriodMs) reads the last result.
constexpr uint32_t kHeapBlockCheckPeriodMs = 5000;
// Boot memory report (mem_report::log_stage): the heap walk runs in the esp_timer task (core 0, CR-4); the caller
// waits up to this long so each figure belongs to its stage (a walk takes a few ms).
constexpr uint32_t kMemReportWaitMs = 200;
// LittleFS usage figure of the memory page (Z-752): a walk reads every metadata block from flash (about 60 ms on the
// KC868-A8), so the app loop walks again only when a reader asked for the figure and it is at least this old; the
// page („Pamięć”, polled every 5 s) then shows a figure at most this old plus one poll.
constexpr uint32_t kFsUsageMaxAgeMs = 30000;
// Wait for the lock of that cached figure (a few field copies under it).
constexpr uint32_t kFsUsageLockWaitMs = 10;
// File descriptor budget (Z-881).  newlib/VFS have FD_SETSIZE (64) global descriptors; lwIP takes the top
// CONFIG_LWIP_MAX_SOCKETS of them (LWIP_SOCKET_OFFSET = FD_SETSIZE - CONFIG_LWIP_MAX_SOCKETS, lwipopts.h:984-993;
// "tftp socket open fd 25" on the board confirms the offset 16 since 0.5.46), so every other VFS file shares the
// rest: 64 - 48 = 16.  Planned users at once:
//   stdin, stdout, stderr on the console VFS (opened by the startup code)                            3
//   LittleFS files open at once (kFsMaxOpenFiles: grenton task with the TFTP reader and writer, the
//   port 24 copy/read, its own reads; plugin host; web routes)                                      10
//   log ring, telnet 23/24, web assets: no VFS file (memory ring, lwIP sockets, embedded in flash)     0
// Arduino LittleFS.begin() does not pass its max-open-files argument to esp_littlefs (LittleFS.cpp:46-75): nothing
// enforces the 10, so a leak or burst above it takes the stdio margin and then fails with EMFILE (logged once with
// the VFS table, /api/status device.fs_fd_exhausted).
constexpr unsigned kVfsStdioFds = 3;
constexpr uint8_t kFsMaxOpenFiles = 10;
static_assert(FD_SETSIZE - CONFIG_LWIP_MAX_SOCKETS >= kVfsStdioFds + kFsMaxOpenFiles,
              "VFS file descriptors left by lwIP do not cover stdio and the planned open files");
// Directories core_fs creates at every mount (mkdir of an existing one is harmless): the Grenton volumes a: and m:
// (D-05) and the plugin configuration (docs/clu-plugins.md 4.7).  Product data (Z-927).
constexpr const char *kFsDirs[] = {"/a", "/m", "/plugins"};
// Boot markers (Z-870): own NVS namespace, apart from the settings, and marker file on LittleFS (core_fs path, not the
// VFS path).  Product data (Z-927).  "panel_boot" is a stable internal id from before the openClu rename (Z-934,
// op. 2026-11-06, D4); never shown to users; never renamed.
constexpr const char *kBootMarkNvsNamespace = "panel_boot";
constexpr const char *kBootMarkFsPath = "/boot.mark";
// Magic of the supervisor's RTC header ("GRTP").  Differs per product (Z-927): after an OTA from another product whose
// header happens to pass the size check, the restart reason is read before the image hash is checked, and it would be
// interpreted with the wrong product's list.
constexpr uint32_t kRtcDiagMagic = 0x47525450;
// Buffer of the one-time VFS descriptor table dump (esp_vfs_dump_fds, Z-881): a 3-line header of about 170 B and one
// line of about 35 B per used descriptor of the 64 = about 2.4 KB; taken per dump (PSRAM first), freed after it.
constexpr std::size_t kFsFdDumpBytes = 3072;
// One project load retry after a file read error (Z-881, docs/odstepstwa.md A-128): 2 s lets a burst of open files
// (an OM upload with the TFTP reader and writer, a web request) close; long enough for the descriptors to be freed,
// short enough that the project still starts within seconds of the boot.
constexpr uint32_t kGrentonReadRetryMs = 2000;
// NVS free entries below which the self-test warns and /api/status config.nvs_low is set (Z-870): a rewrite of the
// largest record, the settings JSON of about 2.5 KB = about 80 entries of 32 B, needs that many free before the old
// copy is erased; 96 keeps a margin above it (was a literal 20 in the self-test before 0.5.43).
constexpr uint32_t kNvsFreeEntriesWarn = 96;

// ---------------------------------------------------------------------------
// Dziennik
// ---------------------------------------------------------------------------
// Entries of the log ring in PSRAM (about 216 B each with the text, 216 000 B).  1000 since 0.1.265 (operator
// 2026-10-13, D-48; 2000 before): the web log (web/js/util.js LOG_MAX_ENTRIES) keeps the same count.
constexpr size_t kLogSlots = board::kLimits.log_slots;
// PSRAM health (Z-187, operator incident 0.1.261): below this many free PSRAM bytes the dashboard and the
// screen show a warning.  256 KB covers one Object Settings save buffer (256 KB, taken only around a save)
// or several Lua heap growth steps plus a plugin reconfigure (~16 KB) and the 196 KB screen preview; the
// board had 8 400 B free when Lua and the MQTT queue failed, 856 KB on 0.1.244 when nothing failed.
constexpr size_t kPsramLowFreeBytes = 256u * 1024u;
// One boot log line with total/free/largest PSRAM: after the grenton task loaded its scripts and the plugin
// tasks ran (and the SmartPanel skin is decoded), at the latest after kPsramReportMaxMs.
constexpr uint32_t kPsramReportAfterMs = 15000;
constexpr uint32_t kPsramReportMaxMs = 60000;
// Plain malloc/new above this many bytes goes to PSRAM first (heap_caps_malloc_extmem_enable, set first thing in
// setup; operator decision 2026-10-14: radical SRAM reduction; the SDK default is 4096,
// CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL).  A board fact (StackPlan::malloc_extmem_threshold, validate_stacks() rule 6):
// 1024 on the S3 boards, 512 on the KC868-A8 (op. 2026-12-04, Z-1014).  Only plain malloc/calloc/realloc/new follow
// it; heap_caps_* with MALLOC_CAP_DEFAULT or explicit caps stay internal first.  At 1024 every driver context that an
// interrupt or an atomic compare-and-swap touches stays internal: in the SDK libraries the RGB panel object is 316 B,
// the I2C master bus 744 B, an RMT channel 132 B and the UART driver object 124 B (allocation sizes read from
// libesp_lcd.a, libesp_driver_i2c.a, libesp_driver_rmt.a, libesp_driver_uart.a; none uses DMA memory without explicit
// caps); the 512 B audit of the KC868-A8 (Z-1014) found the drivers allocate with explicit or MALLOC_CAP_DEFAULT caps
// and the flash write path copies a PSRAM source through a 32 B internal buffer (esp_flash_write).
// Wi-Fi and lwIP choose their memory themselves (explicit caps / CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP).
// Applied in setup() on every board (each has PSRAM, Z-995).
constexpr size_t kMallocExtmemThreshold = kStacks.malloc_extmem_threshold;
// Boot memory stages logged by the app loop (Wi-Fi up, Grenton loaded, plugins, MQTT connected): checked once
// per kMemStagePollMs until every stage was logged or kMemStageWatchMs after start (MQTT may be unused).
constexpr uint32_t kMemStagePollMs = 1000;
constexpr uint32_t kMemStageWatchMs = 300000;
// Memory registry of the "Pamięć" web page (core/mem_registry, operator 2026-10-13): rows (named blocks,
// tables, fixed buffers; about 45 names in 0.1.264) and tracked blocks (named PSRAM-first allocations live at
// one time; about 40 at boot, several per plugin), PSRAM first: rows x 72 B + blocks x 12 B.  32 each since 0.3.37
// (operator 2026-10-17; 16 in 0.3.36, 64 and 128 before): a full table keeps the largest rows and blocks, the smaller
// ones are left out and counted as dropped.  Board limits (board::kLimits.buffers): 32 + 32 with PSRAM, 16 + 16 on the
// KC868-A8.
constexpr size_t kMemRegistryEntries = board::kLimits.buffers.registry_rows;
constexpr size_t kMemRegistryBlocks = board::kLimits.buffers.registry_blocks;
// Wait for the registry mutex: an allocation or free that waits longer is not counted (the page shows the
// number of such misses); the critical sections are a short table scan.
constexpr uint32_t kMemRegistryLockWaitMs = 10;
constexpr size_t kLogTextMax = 200;    // znaków na wpis (dłuższe przycinane)
constexpr uint32_t kLogLockWaitMs = 20; // dłużej = wpis tylko na konsolę
// Free stack an ESP-IDF log line needs to be formatted: the static worst formatting subtree is 2304 B (UART fallback
// and a first newlib lock included, Z-548) plus a 256 B reserve; with less the raw format text is stored unformatted
// and counted (Z-546).  On the 2 KB sys_evt stack every IDF line is therefore stored raw.
constexpr uint32_t kIdfLogMinFreeStack = 2560;
constexpr size_t kLogApiMaxEntries = 100; // wpisów w jednej odpowiedzi /api/logs
// Log console on the native USB-Serial-JTAG port (board::kConsole UsbJtag: KC868-A2v3, operator 2026-10-27, Z-792).
// TX ring of the driver in internal RAM: 1024 B like the UART0 console ring (SRAM reduction of 2026-10-14); a full ring
// never makes a producer wait, the console task sends the line again after kLogUsbRoomWaitMs.
constexpr size_t kLogUsbTxBuffer = 1024;
// RX ring of the driver: openClu reads nothing from the port, but the IDF 5.5.4 driver refuses an RX ring of 64 B or
// less ("RX buffer prepared is so small, should larger than 64"); 128 B is the smallest round size above that.
constexpr size_t kLogUsbRxBuffer = 128;
// Wait of the console task before it sends a line again that the full USB TX ring did not take: about one 64 B USB
// packet per millisecond while the host reads, so 10 ms frees room for a few lines (the same wait as for UART0).
constexpr uint32_t kLogUsbRoomWaitMs = 10;
// Longest wait of applog::flush() (before a restart or deep sleep) for the USB TX ring to drain; bounded because a
// connected host with no open terminal never reads it.
constexpr uint32_t kLogUsbFlushWaitMs = 100;

// ---------------------------------------------------------------------------
// Sprzęt
// ---------------------------------------------------------------------------
constexpr uint32_t kI2cFrequencyHz = 400000;
constexpr uint32_t kI2cTimeoutMs = 50;
constexpr uint32_t kI2cLockWaitMs = 100;
// Retry of a CH422G expander that failed at start (bsp::tick_expander_retry(), app loop): once per second keeps the
// bus free for the other parts while it recovers in about a second after the cause goes away.
constexpr uint32_t kCh422gRetryMs = 1000;
// Wait for the mutex that guards the I2C scan result, both when the scan publishes it and when
// the web server reads it.  The holder only copies a small struct, so a longer wait means a bug.
constexpr uint32_t kI2cScanLockWaitMs = 50;
// Characters of I2C addresses (" 0xNN" each, 30 per line) in one log line of the scan result; with
// the line prefix it stays below kLogTextMax, so a longer list continues on the next line (Z-19).
constexpr size_t kI2cScanLogAddrChars = 150;
static_assert(kI2cScanLogAddrChars + 40 <= kLogTextMax, "I2C scan log line must fit one log entry");

// SSD1306 service OLED (oled_service feature, Z-793): lit only for the first 5 minutes after start, then off for good
// against burn-in (operator 2026-10-23).
constexpr uint32_t kOledLitMs = 5u * 60u * 1000u;
// Refresh period of the service screen: the address, Grenton state and faults change on a scale of seconds, and the
// remaining time is shown in whole minutes, so 1 s keeps the screen current while the app loop (50 ms) reads the
// snapshots only once a second; a frame is written only when a line changed.
constexpr uint32_t kOledRefreshMs = 1000;
// Off attempts at the end of the lit window: a busy bus (another task holding it past kI2cLockWaitMs) gets two more
// tries one refresh apart (kOledRefreshMs, spaced by the Controller); after that the panel is left alone for good, so
// a dead panel never gets endless traffic.
constexpr uint8_t kOledOffAttempts = 3;
static_assert(kOledRefreshMs < kOledLitMs, "the service screen must refresh within its lit window");

// RGB LCD bounce buffer in internal SRAM: the PSRAM frame is copied for DMA in chunks of this many lines.  More lines
// tolerate single interrupt delays better but do not add PSRAM bandwidth.  The value is a board fact
// (board::kDisplay.lcd_bounce_lines, with its history in the board spec, Z-578); a test image needs its own board
// spec value, never a build flag (Z-933).  display.cpp checks that the value divides the screen height.
constexpr uint32_t kLcdBounceLines = board::kDisplay.lcd_bounce_lines;
static_assert(!board::kFeatures.display || kLcdBounceLines > 0, "cfg: bounce buffer needs at least one line");
// The LVGL screen draws PARTIAL (Z-200, the only render path since 0.2.17): one PSRAM panel frame, two small PSRAM
// draw buffers of kUiPartialBufLines lines, every area copied into the shown frame at once without a vsync wait
// (tearing inside changed areas possible by design; the variant of alexseuf/Waveshare_CAN_Netzteil_HMI on the same
// board).  The DIRECT variant (two panel frames) was compared on the board and removed (operator decision K7).
// Lines of one draw buffer (2 x 800 x 24 x 2 B = 2 x 38.4 KB PSRAM).
constexpr uint32_t kUiPartialBufLines = 24;
// Wait for the lock of the published frame statistics (ui task writes once per frame, httpd reads them for
// /api/status, Z-200); a missed publish is repeated with the next frame.
constexpr uint32_t kUiFrameStatsLockWaitMs = 5;
// CPU load measurement (shared core/cpu_load, platform contract section 18 since 0.9.9): window and capacity of the
// task table (today about 20 system, Arduino and project tasks).  Sampled in the esp_timer task on core 0 since 0.2.5
// (Z-200).
constexpr uint32_t kCpuLoadPeriodMs = 2000;
constexpr uint32_t kCpuLoadMaxTasks = 32;
// Wait for the result lock when the sample publishes it: the sample runs in the shared esp_timer task, which
// must not block; a busy lock skips this publish and the next window publishes again.
constexpr uint32_t kCpuLoadPublishWaitMs = 2;
// Wait for the result lock in snapshot() (httpd readers of /api/status): the publish holds it only for a copy of
// microseconds and waits at most kCpuLoadPublishWaitMs, so 50 ms never fails in practice and stays far below the
// 1 s handler budget.
constexpr uint32_t kCpuLoadSnapshotWaitMs = 50;
// The task-list walk of a sample holds the kernel lock about 2 ms (0.2.5 board log, Z-200), which also stalls
// the screen interrupt on core 1 when it gives a semaphore: the sample runs only while the load was requested
// (/api/status) within this window.  10 s covers the dashboard refresh with margin.
constexpr uint32_t kCpuLoadViewWindowMs = 10000;
// Self-test: warning when the screen copy takes more of the PSRAM bandwidth than this (per mille); the rest is left
// for LVGL, Lua and the PSRAM buffers.  Not measured (Z-933).
constexpr uint32_t kLcdCopyWarnPermille = 600;
// Self-test PSRAM block written and read back with an address pattern: at least twice the data cache (32 KB in the
// SDK sdkconfig, checked in selftest.cpp), so the read-back comes from the chip, not from the cache.
constexpr std::size_t kSelftestPsramBytes = 64 * 1024;

// Full hardware test (Z-1016, op. 2026-12-04).  Work done in one app loop pass: well under the watchdog limit and short
// enough that the power manager and the supervisor of the app loop keep their period.  Not measured (Z-933).
constexpr uint32_t kHwtestSliceMs = 200;
// Longest wait for the grenton task to stand in the pause (one loop pass is at most kGrentonLoopMaxMs plus a Lua
// slice); after it the test goes on and reports the pause as failed.
constexpr uint32_t kHwtestPauseWaitMs = 3000;
// Internal RAM left free while the test holds the rest: the board's low-memory warning level, so the other tasks
// keep working as on a board under load.
constexpr std::size_t kHwtestInternalReserveBytes = kHeapMinFreeInternal;
// PSRAM left free while the test holds the rest: room for LVGL, Lua and the web replies during the test.
constexpr std::size_t kHwtestPsramReserveBytes = 512 * 1024;
// Largest block taken at once: internal 8 KB (fragments of the internal heap are small), PSRAM 256 KB (larger than
// the 32 KB data cache, so the read-back reaches the chip, as kSelftestPsramBytes).
constexpr std::size_t kHwtestInternalChunkBytes = 8 * 1024;
constexpr std::size_t kHwtestPsramChunkBytes = 256 * 1024;
// Smallest block worth testing; smaller fragments stay untested.
constexpr std::size_t kHwtestMinChunkBytes = 1024;
// Blocks one memory step may hold at once: 8 MB PSRAM / 256 KB = 32, internal about 300 KB / 8 KB = 38, with margin.
constexpr std::size_t kHwtestMaxBlocks = 64;
// Flash read unit: one sector.
constexpr std::size_t kHwtestFlashChunkBytes = 4096;
// Time after the end of a hardware test whose heap fault and late pin gaps still belong to the test (Z-1026, Z-1031):
// the supervisor's heap check runs every kHeapCheckPeriodMs, so a shortage the test caused clears at the latest one
// check after the test freed its blocks; two periods leave a margin.
constexpr uint32_t kHwtestAfterEffectMs = 2 * kHeapCheckPeriodMs;

// Bounds of the ui task sleep between LVGL timer passes: at least 5 ms so the lower-priority tasks on core 1 get the
// CPU, at most 30 ms so a touch is answered within one frame at about 33 Hz.  Not measured (Z-933).
constexpr uint32_t kUiPeriodMinMs = 5;
constexpr uint32_t kUiPeriodMaxMs = 30;
// Touch poll period while the screen is off: 50 ms wakes the screen on a tap without a visible delay while the CPU
// runs at its lowest clock.  Not measured (Z-933).
constexpr uint32_t kUiScreenOffPollMs = 50;
// Refresh of the status labels: once a second matches the one-second resolution of the shown values (uptime,
// counters) and keeps label redraws rare.
constexpr uint32_t kUiStatusRefreshMs = 1000;
// LVGL own PSRAM pool (0.2.14, operator decision 2026-10-14; src/ui/lv_port_mem.cpp).  LVGL allocates from its
// own TLSF pool instead of the shared PSRAM heap, so a heap walk on core 0 (web pages) never makes the ui task wait
// for the heap lock.  Initial reservation at lv_init(); must equal LV_MEM_SIZE in include/lv_conf.h.
constexpr uint32_t kLvglPoolInitialBytes = 256u * 1024u;
// The ui task adds a chunk when the pool has less free than this (checked every kUiStatusRefreshMs).  64 KB is
// several screens' worth of widgets, enough to bridge the second until the next check.
constexpr uint32_t kLvglPoolLowWaterBytes = 64u * 1024u;
// Size of one added chunk (one heap_caps_malloc in PSRAM).
constexpr uint32_t kLvglPoolChunkBytes = 128u * 1024u;
// At most 6 chunks: the pool stops at 1 MB (256 KB + 6 x 128 KB) of the 8 MB PSRAM, which bounds an LVGL leak
// while leaving PSRAM for Lua, the web buffers and the frame buffers.
constexpr uint8_t kLvglPoolMaxChunks = 6;
// A chunk that could not be allocated is tried again after 10 s (lib/ui/ui_lvgl_pool): PSRAM freed meanwhile (a
// closed web page, a finished upload) is used, while a full PSRAM is not walked every second.
constexpr uint32_t kLvglChunkRetryMs = 10000;
// How long the screen shows a failed firmware update before the overlay hides itself.
constexpr uint32_t kUiOtaErrorVisibleMs = 6000;
// Screen image for the web page (GET /api/screen, only when the user asks for it).  The httpd task
// packs the pinned frame with the lossless run-length code of lib/ui/screen_capture into a PSRAM
// snapshot in paced slices (0.2.8, Z-200): kScreenEncodeLines rows read at a time, then a
// kScreenEncodePauseMs block.  The LCD DMA reads the shown frame from the same PSRAM (one bus for both
// cores) through 20-line bounce buffers: 20 x 1600 B = 32 KB to refill about every 1 ms (16 MHz pixel clock,
// about 51 us per line), i.e. about 32 MB/s.  The 0.2.7 board showed an artefact exactly while 8-row (12.8 KB)
// slices were read at full speed.  2 rows (the least that keeps whole 2 x 2 blocks) = 3.2 KB per slice, a tenth
// of one bounce refill and over in tens of microseconds, so a slice overlaps at most one refill.  480 rows = 240
// slices; the block after each is kScreenEncodePauseMs.  The ui renders between slices and holds a render only
// while one slice is read, so the capture length is bounded by no hold limit; the request watchdog is fed per slice.
// Then the frame is released and the snapshot is sent in kScreenSendChunkBytes pieces at the speed of the link.
constexpr uint32_t kScreenEncodeLines = 2;
// Upper limit of the screen snapshot (Z-160, operator decision 2026-10-12: half-size preview in a buffer
// of about 200 KB allocated once); api_screen.cpp checks its computed size against it at compile time.
constexpr size_t kScreenSnapshotMaxBytes = 200 * 1024;
// The preview snapshot is freed after this long without a GET /api/screen (Z-187 c; the page asks every 30 s while
// the SmartPanel tab is visible, so a visible tab keeps it).
constexpr uint32_t kScreenSnapshotIdleFreeMs = 60000;
// Block after each capture slice.  0.2.8 used 1 ms (about 266 ms per capture, log "screen: image capture new max
// 266 ms (240 slices of 2 rows)").  The 0.2.14 board test (operator 2026-10-14) removed the jumps on the memory
// tab and /api/status (heap walks now at most 2.1 ms, were 37 ms); only the capture still made the RGB image jump.
// 6 ms (operator decision 2026-10-14, 0.2.18) spreads the same 240 slices over about 1.45 s (about 0.5 MB/s on
// average), leaving the PSRAM bus to the LCD bounce refills.  The page waits up to 20 s for the image
// (SCREEN_TIMEOUT_MS in web/js/screen.js) and the request watchdog is fed per slice, so the longer capture fits.
constexpr uint32_t kScreenEncodePauseMs = 6;
constexpr size_t kScreenSendChunkBytes = 4096;
// Longest wait of the handler for the ui task to pin the shown frame: the ui loop runs every
// 5-30 ms with the screen on and every 50 ms with it off, a render of a full frame takes < 100 ms.
// Also the longest wait to open one slice while the ui renders (PARTIAL, 0.2.8).
constexpr uint32_t kScreenPinWaitMs = 500;
// Longest time in a row the ui task holds back renders while one capture slice is read (0.2.8).  The limit only
// guards a stalled httpd task: after it the ui takes the frame back and the
// request ends with 503.  The slow transfer itself never holds the frame.
constexpr uint32_t kUiFrameHoldMaxMs = 3000;
// Limit of sending one packed image.  A flat LVGL screen packs to tens of KB (about a second at
// 50 KB/s); only a photo-like screen near the raw 750 KB would need more than about 50 KB/s.
// The handler feeds its request watchdog between waits, so this limit may exceed kWdtTimeoutMs.
constexpr uint32_t kScreenSendMaxMs = 15000;
// Longest single wait of the image send for room in the TCP send buffer (select on a full buffer, 0.2.7).
// The 0.2.6 board coredump showed a blocking send stuck for over the 10 s task watchdog; with 1 s the request
// watchdog is fed at least once a second while the link is stalled.
constexpr uint32_t kScreenSendStepMs = 1000;
// Backlight switch-on delay after the screen wakes: the panel first draws a frame, so no stale or white frame is
// lit; 60 ms covers two frames at the ui pacing above.  Not measured (Z-933).
constexpr uint32_t kBacklightOnDelayMs = 60;
// Retry period of a failed backlight write (Z-866, A1-01): a CH422G write fails on a busy board bus (200 ms lock wait)
// or a NACK; one retry per second recovers the screen within a second without loading the bus while it stays busy.
constexpr uint32_t kBacklightRetryMs = 1000;
// Screen-off clocks (operator decision 2026-10-12): while the screen is off the CPU and the LCD pixel
// clock run as low as possible and the ST7262 is held in reset.  80 MHz is the lowest CPU clock that
// keeps Wi-Fi working; it is the minimum of auto (op. 2026-11-01: the screen-off CPU clock is auto).
// The pixel clock returns to the active value only at the next VSYNC, so one slow
// frame may delay the wake by at most 100 ms: pclk >= 820 x 500 clocks / 0.1 s = 4.1 MHz; 4.3 MHz gives
// a frame of about 95.3 ms (checked by a static_assert in src/bsp/display/display.cpp).
// The active CPU clock is the cpu_clock setting (1.11.0, default 240 MHz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ of the SDK);
// the screen-off clock is the lower-power of the setting and this one (a setting of 80 MHz stays 80 MHz).
constexpr cpu_clock::Mode kScreenOffCpu = cpu_clock::Mode::Auto;
// Longest delay of the wake caused by one slow frame (operator decision 2026-10-12).
constexpr uint32_t kScreenWakeMaxFrameMs = 100;
// Pixel clock while the screen is off (derivation above).
constexpr uint32_t kScreenOffPclkHz = 4300000;
// ST7262 start-up after its reset is released (Waveshare: 100 ms); also at least one slow frame.
constexpr uint32_t kScreenWakeSettleMs = 100;
// Longest wait of a screen preview (GET /api/screen, POST /api/screen/wake) for a sleeping screen to wake
// and show a new frame (0.1.267).  Estimate of the wake path: the app loop takes the request within
// kAppLoopPeriodMs (50), the ui loop sees it within kUiScreenOffPollMs (50), one slow frame until the pixel
// clock switches (kScreenWakeMaxFrameMs, 100) and a full render (< 100): about 300 ms (400 ms with the frame
// switch of the DIRECT variant removed in 0.2.17); 1500 ms leaves room for a busy app loop (measured in
// docs/testy.md).
constexpr uint32_t kScreenWakeWaitMs = 1500;
// Pause between two checks of that wait.
constexpr uint32_t kScreenWakePollMs = 20;
// Touch gesture of the web preview (POST /api/screen/touch, 0.1.277): most points of one trace and the
// longest time from press to release; a longer trace is refused with 400.  The page keeps the same
// limits (web/js/screen.js) and ends a gesture at them.  128 points cover a 10 s swipe recorded at most
// every 20 ms with only the moves of 4 px or more kept.
constexpr uint16_t kScreenTouchMaxPoints = 128;
constexpr uint16_t kScreenTouchMaxMs = 10000;
// Body limit of that request: 128 points of at most 31 B ({"x":799,"y":479,"t":10000} plus a comma and
// spaces) = 3968 B plus the {"points":[]} frame, rounded up with room for pretty-printed JSON.
constexpr size_t kScreenTouchMaxBody = 6144;

// ---------------------------------------------------------------------------
// Sieć
// ---------------------------------------------------------------------------
constexpr uint32_t kNetTaskPeriodMs = 250;
// Wait for the net lock when another task hands an `ipconfig` binding to the net task (net::request_volatile_bind);
// busy longer = the CLU 0x1d01 (the same wait as the other readers of the net snapshot).
constexpr uint32_t kNetVolatileLockWaitMs = 50;
// Bez połączenia z siecią klienta przez tyle ms (od startu, zmiany ustawień albo
// utraty połączenia) -> AP konfiguracyjny. 5 min: router po zaniku zasilania
// startuje kilka minut – krótszy czas otwierałby AP przy każdej awarii prądu.
constexpr uint32_t kWifiApFallbackMs = 5u * 60u * 1000u;
// Without the uplink for this long the SmartPanel view gives way to the service view with the network state, well
// before the configuration AP (kWifiApFallbackMs) starts (operator 2026-10-15: the problem on the screen within 90 s).
constexpr uint32_t kNoNetworkServiceViewMs = 60u * 1000u;
constexpr uint32_t kWifiRetryPeriodMs = 60000;     // wymuszenie ponownego łączenia STA
// The configuration AP goes off this long after both the admin password is set and the uplink is up, while no client
// uses it (op. 2026-11-02: 120 s, so the user who just finished the setup over the AP still sees the result).
constexpr uint32_t kApShutdownGraceMs = 120000;
// net_uplink "auto": Ethernet when its PHY reports a link within this time after the net task started, else Wi-Fi
// (decided once at boot).
constexpr uint32_t kNetAutoEthWaitMs = 5000;
// ap_mode "service" (Ethernet boards): service mode when the settings are factory ones and Ethernet has no IPv4
// address this long after the net task started (decided once at boot).
constexpr uint32_t kServiceModeEthWaitMs = 60000;
// Normal start: Grenton waits for the plugins (with MQTT) to finish their start, so their fixed state is taken before
// the Lua heap takes what internal RAM is left (Z-515); a plugin start longer than this does not keep Grenton off.
// op. 2026-10-29: 10 000 -> 3 000 ms (Z-882: the plugins were ready ~0.19 s after boot on the KC868-A2v3, so the cap
// only bounds a hung plugin start, and the CLU emulation must come up as fast as possible).
constexpr uint32_t kGrentonAfterPluginsMaxMs = 3000;
// The CLU emulation starts only when the uplink (Wi-Fi or LAN) has an address (operator 2026-11-17: before that the
// CLU serves nobody), at most this long after the plugins started; a board with no reachable network then runs its
// project without it.  The pin sample gaps before the start are not irregularities (plugins StartLate).
constexpr uint32_t kGrentonNetWaitMaxMs = 30000;
// Ethernet start: attempts of ETH.begin() before PhyNotFound is final (a PHY that answers late at power-on), and the
// time between them.
constexpr uint8_t kEthStartAttempts = 3;
constexpr uint32_t kEthStartRetryMs = 5000;
// Ethernet without an address: the "waiting for DHCP" log line again at most this often (state changes log at once).
constexpr uint32_t kEthDhcpWaitLogMs = 60000;
// Unstable Ethernet PHY link (Z-747, lib/net/net_phy phy_flap.h): a link loss with energy on the line and a rising
// symbol error counter counts; this many within the window raise the dashboard fault asking for a power cycle.  The
// flap after an EN reset of the KC868-A8 loses the link every 8-10 s, so three losses fall within 30 s.
constexpr uint8_t kEthPhyLossCount = 3;
constexpr uint32_t kEthPhyLossWindowMs = 60000;
// Skanowanie sieci dla formularza Wi-Fi. Skan przełącza kanały, więc klient AP
// na chwilę traci łączność – krótki czas na kanał i ograniczona częstotliwość.
// Entries of the scan list (strongest SSIDs); none on a board without Wi-Fi, whose scan answers "failed" at once.
constexpr size_t kWifiScanMaxNetworks = board::kFeatures.wifi ? 20 : 0;
constexpr uint32_t kWifiScanMsPerChannel = 120;   // aktywny skan: 13 kanałów ≈ 1,6 s
constexpr uint32_t kWifiScanMaxAgeMs = 30000;     // starszy wynik -> nowy skan przy odczycie
constexpr uint32_t kWifiScanMinIntervalMs = 10000; // odstęp między skanami (także wymuszonymi)
// Wi-Fi scan times (espPlatform 0.9.8, contract section 17): the shortest active dwell per channel and the time back
// on the home channel between two channels while connected (ESP-IDF allows 30-150 ms).  op. 2026-11-02: unchanged
// 100 / 30 ms, the values of 0.9.7 and before (Arduino's scan default, ESP-IDF's default); a shorter dwell is untested
// on the panels.
constexpr uint32_t kWifiScanActiveMinMs = 100;
constexpr uint8_t kWifiScanHomeDwellMs = 30;
// Reconnect by scan (espPlatform 0.9.8), op. 2026-11-02: on.  After a lost link the net task scans every channel at
// once and joins the strongest access point of the network, instead of Arduino's reconnect, which skips some drop
// reasons (34 MISSING_ACKS) and left openClu offline until the next kWifiRetryPeriodMs retry (up to a minute).
// Backoff after a failed attempt 5 s, doubled up to kWifiRetryPeriodMs; an attempt without a connection after 20 s
// has failed (a WPA2 join with DHCP takes a few seconds; the platform's fixture values).
constexpr bool kWifiReconnectByScan = true;
constexpr uint32_t kWifiReconnectBackoffMs = 5000;
constexpr uint32_t kWifiConnectTimeoutMs = 20000;
// Roaming among access points of the network (espPlatform 0.9.8), op. 2026-11-02: off (a move drops the link for
// seconds and is untested on the panels).  The values below are inactive while it is off and are the platform's
// fixture values: RSSI below -70 dBm for 30 s starts a roam scan, at most one per 5 min, a move needs +8 dB.
constexpr bool kWifiRoamEnabled = false;
constexpr int8_t kWifiRoamThresholdDbm = -70;
constexpr uint32_t kWifiRoamHoldMs = 30000;
constexpr uint8_t kWifiRoamMarginDb = 8;
constexpr uint32_t kWifiRoamMinIntervalMs = 5u * 60u * 1000u;
// Periodic roam scan (espPlatform 0.18.0): 0 = off, the old behaviour; roaming itself is off above.
constexpr uint32_t kWifiRoamPeriodicMs = 0;
// Restart after a long station link loss (espPlatform 0.18.0): 0 = off, the old behaviour (a lost link is retried
// without a restart; boards on Ethernet never bring the station up).
constexpr uint32_t kWifiLinkLossRestartMs = 0;
// Setup network name prefix: no vendor name in our device name (operator 2026-10-15), product name openClu
// (op. 2026-11-06, Z-934).  The platform appends 4 hex digits of the MAC (wifi_ap.cpp "%s%02X%02X"); an SSID holds
// at most 32 bytes.
constexpr const char *kApSsidPrefix = "openClu-";
constexpr size_t kApSsidSuffixLen = 4;
constexpr size_t kApSsidMax = 32;
static_assert(std::char_traits<char>::length(kApSsidPrefix) + kApSsidSuffixLen <= kApSsidMax,
              "setup network name longer than an SSID");
// Configuration AP channel: the default and the tie channel of the espPlatform channel survey (its wifi_ap reads
// cfg::kApChannel, contract value); 6 is one of the non-overlapping 2.4 GHz channels 1, 6, 11 the survey picks from.
constexpr uint8_t kApChannel = 6;
// Channel survey before the configuration AP starts (espPlatform 0.29.0, contract section 25; op. 2026-11-21, as
// espCluBridge): the AP starts on the least used of channels 1, 6, 11; one active scan of about 1.6 s (13 channels x
// kWifiScanMsPerChannel) before the AP comes up.
constexpr bool kApChannelSurvey = true;
// AP map entries (espPlatform 0.32.0, contract section 27; op. 2026-11-21, as espCluBridge): 32 BSSIDs cover a dense
// block of flats, about 1.4 KB; the map lives in PSRAM (every board has it, Z-995).
constexpr uint8_t kApMapSize = 32;
// One AP statistics line per minute while a client is on the configuration AP (op. 2026-11-21, as espCluBridge: finds
// the cause of setup network stalls on hardware).
constexpr uint32_t kApStatsPeriodMs = 60000;
// The driver's buffer and power save statistics after each AP statistics line (op. 2026-11-21, as espCluBridge).
constexpr bool kApStatsDump = true;
constexpr uint32_t kNetShutdownWaitMs = 1500;
// startupPortal self-registration (src/net/startup_portal/, rule "startup-portal.md" ESP32 devices): every HTTP call
// has one deadline for connect, send and read - the registration at most 3 s, the discovery ping 1.5 s (the
// rule's limits); a registry host name is resolved first, at most kPortalDnsTimeoutMs, polled every
// kPortalDnsPollMs.  They block only the portal task (kTaskPortal, Z-853), never the net task.
constexpr uint32_t kPortalRegisterTimeoutMs = 3000;
constexpr uint32_t kPortalPingTimeoutMs = 1500;
constexpr uint32_t kPortalDnsTimeoutMs = 2000;
constexpr uint32_t kPortalDnsPollMs = 50;
// Wait for the mDNS answers of the discovery's one-shot query (rule "startup-portal.md" ESP32 devices: discovery
// timeout 1.5 s; the portal answers a legacy query at once, in its own network).  The answers land in the
// kPortalAnswerBytes buffer (one Ethernet-sized datagram; the portal's answer is about 330 B).
constexpr uint32_t kPortalMdnsTimeoutMs = 1500;
// Work buffers of one exchange (allocated for it, PSRAM first): the request body (the fixed fields take about 330 B,
// plus host name, address and version), the registration answer (the portal's record, about 700 B; with the 409
// conflict text about 850 B) and the ping answer (about 60 B).  A longer answer is cut: the vhost name is then not
// shown, the status still counts.
constexpr size_t kPortalBodyBytes = 512;
constexpr size_t kPortalAnswerBytes = 1536;
constexpr size_t kPortalPingAnswerBytes = 256;
// portal task (Z-853, 0.5.26): runs the startupPortal exchange the net task hands over (name resolution, ping or
// registration), so the net task never waits for the portal host.  Core 0 with the network; priority 1, below
// grenton (2) and net (3): the exchange waits on the network almost all the time and must never delay the CLU
// emulation or the uplink.  Stack from the board's stack table (kStacks.portal, 4 KB) and always in internal RAM
// (Z-878, 0.5.47): with CONFIG_LWIP_TCPIP_CORE_LOCKING the TCP connect of esp_http_client runs in this task, and the
// ESP-IDF sequence number hook (lwip port hooks/tcp_isn_default.c) asserts that the caller's stack is not in external
// RAM - a PSRAM stack aborted the firmware at the first connect.  Created by the net task at the first due exchange
// and kept (a deleted task would leave its handle in the supervisor's task table, which the app loop and httpd read
// without a lock).
constexpr TaskSpec kTaskPortal{"portal", kStacks.portal, 1, 0, false};
// Rule "no active TCP open on a PSRAM stack" (Z-878): the portal task opens a TCP connection for every exchange.
static_assert(!kTaskPortal.psram_stack, "the portal task connects over TCP: its stack must be internal RAM (Z-878)");
// Longest wait of the idle portal task for the next exchange before it feeds the watchdog again (well below
// kTaskAliveMs).
constexpr uint32_t kPortalWorkerWaitMs = 1000;

// Settings listener slots of config_store (2026-12-04 review of 2.0.0): every module of the tree that registers one,
// so no image can run out.  The modules: identity, net, power, radio_options, ui, mqtt_session, onewire_cal, notify
// (the full image registers these 8), tfbus (tfbus image) and gate_alarm_runtime (gatealarm image).  A new listener
// raises both numbers.
constexpr int kConfigListenerModules = 10;
constexpr int kConfigListenerSlots = 10;
static_assert(kConfigListenerSlots >= kConfigListenerModules, "a settings listener of some image gets no slot");

// ---------------------------------------------------------------------------
// Grenton. Lua wykonuje req:, skryptów user/om jeszcze nie wczytuje.
// ---------------------------------------------------------------------------
constexpr uint16_t kGrentonUdpPort = 1234;
constexpr uint16_t kGrentonTftpPort = 69;
constexpr uint32_t kGrentonLoopMaxMs = 100;
// Sleep of one pass of the CLU emulation pause (hardware test, Z-1016): the resume is seen within it.
constexpr uint32_t kGrentonPausePollMs = 50;
// UDP datagrams dropped in one pause pass at most; more wait for the next pass.
constexpr uint16_t kGrentonPauseDropMax = 32;
// Ports tracked per queue (DIN inputs, value inputs) for the pause coalescing (Z-1016): the latest value per port
// during the pause and the value Lua last saw.  Sizing choice (2026-12-04 review of 2.0.0): the tables grow only as
// ports report, so the limit costs nothing until reached; a port beyond it is not tracked and keeps the old
// behaviour of a dropped pause value.
constexpr size_t kGrentonPausePortsMax = 128;
// Work budget of draining one socket in a loop pass (Z-156): after this much time spent on datagrams
// (each req: may run Lua) the rest waits for the next pass, so the task blocks in its loop delay and
// the idle task of core 0 runs.  One loop period.
constexpr uint32_t kGrentonDrainBudgetMs = kGrentonLoopMaxMs;
// The loop pass publishes the dashboard status at most this often (Z-104); a state change publishes
// at once.  About once per second is enough for the dashboard, which polls every few seconds.
constexpr uint32_t kGrentonStatusPublishMs = 1000;
// GATE ModbusRTU objects (stage 29): loop pass while their transaction is in flight, so its result and a waiting
// ReadValue / WriteValue are handled soon after the bus answers (the bus itself runs in cluio).
constexpr uint32_t kGateModbusPassMs = 5;
// GATE slave objects (stage 30): loop pass while the RS-485 port is a slave, so a value a master wrote reaches Value
// and OnValueChange within about one cluio period (kCluIoPeriodMs serves the request).
constexpr uint32_t kGateSlavePassMs = 20;
// GATE ModbusServer objects (stage 31): a server connection without a request for this long is closed, so a client
// that vanished without closing does not keep one of the kModbusTcpSocketsMax sockets (Z-538: the GATE value is not
// known).
constexpr uint32_t kGateTcpIdleMs = 60000;
// GATE ModbusServer listener that could not open (no free socket, port taken): tried again after this long.
constexpr uint32_t kGateTcpListenRetryMs = 5000;
// Datagrams read from one socket per loop step: a flood (each req: may run Lua) must not keep the
// task from feeding the watchdog; the rest waits in the lwIP queue for the next step.
constexpr unsigned kGrentonRxPerStep = 32;
// Window of the grenton loop diagnostics (Z-104): passes, chosen sleep and its cause, step times per 10 s.
constexpr uint32_t kGrentonLoopStatsWindowMs = 10000;
// req_reset (Z-585): most datagrams dropped from the UDP queue after the reload, like the CLU reboot loses them; one
// loop step's worth, so a flood cannot hold the task.
constexpr unsigned kGrentonResetDropMax = kGrentonRxPerStep;
// TCP frame channel 2001: connections besides the listener, accepted clients and the outgoing QoS link together
// (the CLU takes 30 clients, MAX_CLIENTS of its TCP task, board_model::kCluTcpClients).  Board limit
// (board::kLimits.buffers.tcp_conns): 30 on every board since 0.5.49 (48-socket SDK, Z-877; the KC868-A8 since
// 1.36.0, I-21).
constexpr uint8_t kGrentonTcpConnMax = board::kLimits.buffers.tcp_conns;
// TCP frame channel 2001: the largest frame read at once (the CLU reads up to 64 KiB, proto::tcp::kRecvMax); a larger
// one is read and dropped (counted).  Board limit (board::kLimits.buffers.tcp_frame_bytes).
constexpr std::size_t kGrentonTcpFrameMaxBytes = board::kLimits.buffers.tcp_frame_bytes;
// Largest file openClu builds (CONFIG.JSON, CONFIG.TXT, DIAGNOSTIC_PACK.JSON, CLOUD-PUBLIC.CRT); the build buffer is
// taken per operation.  Board limit (board::kLimits.buffers.generated_file_bytes).
constexpr std::size_t kGrentonGeneratedFileMaxBytes = board::kLimits.buffers.generated_file_bytes;
// Telnet log port 23: bytes of the log queue in the workspace (the CLU's 10 000 B, telnetlog::kQueueBytes, on the PSRAM
// boards; less on a board without PSRAM).  Board limit (board::kLimits.buffers.telnet_queue_bytes).
constexpr std::size_t kGrentonTelnetQueueBytes = board::kLimits.buffers.telnet_queue_bytes;
// Telnet ports 23 and 24: a failed listener open is retried after this time (logged once until it opens).
constexpr uint32_t kGrentonTelnetListenRetryMs = 5000;
// Telnet ports 23 and 24: keepalive probe interval and count after the 60 s idle (lwIP defaults, as the QoS link keeps
// them; RTCS values unproven, Z-573): a dead client is dropped after about 60 + 9 x 75 s = 12.25 min.
// Keepalive idle time of a telnet session (CLU fact, F-101: TELNETSRV_task sets keepalive 1 on its socket,
// dump:382290-382470; read as 60 s idle like the QoS link, kQosKeepIdleS, hypothesis, operator 2026-10-14 N6, Z-573).
constexpr int kGrentonTelnetKeepIdleS = 60;
constexpr int kGrentonTelnetKeepIntvlS = 75;
constexpr int kGrentonTelnetKeepCount = 9;
// Telnet ports 23 and 24: received bytes read from the client in one loop step (the rest waits in lwIP).
constexpr size_t kGrentonTelnetRxPerStep = 256;
// Telnet log port 23: output buffer of the session (in the PSRAM workspace).
constexpr size_t kGrentonTelnetOutBytes = 512;
// Telnet service shell port 24: output buffer of the session (in the session block of the console, PSRAM first).
// Holds the encoded output of the longest one-call command (telnetshell::kSyncOutputMax, at most doubled by the
// encoding) with room for the streamed steps of read/hexdump/dir/lsmod/diagnostic_pack.
constexpr size_t kGrentonTelnetShellOutBytes = 4096;
// Telnet service shell port 24: most job steps (one read chunk, hexdump line, dir or lsmod line) per grenton loop
// pass; bounds the file reads of one pass, the rest waits for the next pass.
constexpr size_t kGrentonTelnetShellStepsPerPass = 16;
// Longest datagram of port 24 `sendto` (operator 2026-10-16: bounded; the UDP payload of one 1500-byte Ethernet
// frame, so no IP fragments); a longer one is refused like a failed allocation.  The count bound is
// telnetshell::kSendtoCountMax.
constexpr uint32_t kShellSendtoMaxLength = 1472;
// Bytes one port 24 `copy` step moves (one pass of the grenton task runs at most kGrentonTelnetShellStepsPerPass
// steps); a stack buffer of the grenton task.
constexpr size_t kGrentonShellCopyChunk = 256;
// Grenton file store (TFTP uploads, LOG.TXT, WATCHDOG.LOG): bytes per file and in all, per module variant (512 KB /
// 2 MB on the S3 boards; I-19).  Over a limit the write fails like the CLU's (TFTP Server Failure).
constexpr size_t kGrentonFileMaxBytes = board::kVariant.tftp_file_bytes;
constexpr size_t kGrentonStoreMaxBytes = board::kVariant.tftp_store_bytes;
// Wait for a Grenton state lock (31 locks in src/grenton): holders only copy snapshot fields, so a wait longer than
// a few ms means contention; 50 ms keeps the 10 ms GPIO sampling of the readers within a few periods.  Not measured;
// a timeout is logged by the caller (Z-933).
constexpr uint32_t kGrentonLockWaitMs = 50;
// Port-output updates kept after a lock timeout until the next grenton pass (Z-933, G-02): updates of one port
// replace each other, so 16 covers two full IO_MODULE_DIN_8 output sets changed in one pass; 24 B each.
constexpr std::size_t kGrentonPendingUpdatesMax = 16;
// A module list saved on the web page waits this long for the grenton task to apply it: the task runs a pass at
// least every kGrentonLoopMaxMs and the apply writes one small file; 3 s leaves the HTTP request well under the
// request watchdog.  Not measured (Z-933).
constexpr uint32_t kGrentonDevicesWaitMs = 3000;
// Poll step of the HTTP handler waiting for that reply: short against kGrentonDevicesWaitMs (150 polls) so the reply
// is sent soon after the grenton task posts it, long enough to leave the CPU to that task (no recorded measurement,
// Z-598).
constexpr uint32_t kGrentonDevicesPollMs = 20;
static_assert(kGrentonDevicesPollMs < kGrentonDevicesWaitMs, "the wait polls at least once");
// Time limit of a req_set_clu_ip bind (R18: frames held and the answer waiting for the net task, ARP probe 500-750 ms)
// and of the confirmation of the OM address by net (D-06).  P-03: OM sends set_key about 1 s after the answer, to the
// NEW address, so the address must be ready before; 4 s is more than the probe and the bind need.
constexpr uint32_t kGrentonPendingIpTimeoutMs = 4000;
// Load budget of user.lua, om.lua and the synchronous part of OnInit (D-10, D-31): 5000 ms, operator decision
// 2026-10-12 (was 1409 ms = 2 x 704 ms of P-22, 2026-10-08).  The CLU has no limit (F-43).
constexpr uint32_t kGrentonLuaLoadMaxMs = 5000;
// D-10: a coroutine (req:, event, OnInit, resume after SYSTEM.Wait) running without yielding is aborted
// after this time. An openClu limit: the CLU has none (dump:250454).  Operator decision 2026-10-12 (D-31):
// 10000 ms (was 5000 ms); the hook keeps the task watchdog fed every kGrentonLuaPaceMs.
constexpr uint32_t kGrentonLuaSliceMs = 10000;
// D-31: while Lua runs without yielding the hook feeds the grenton watchdog entry and blocks one tick at least
// this often, so neither the 10 s task watchdog nor the idle task of core 0 is starved.
constexpr uint32_t kGrentonLuaPaceMs = 100;
static_assert(kGrentonLuaPaceMs < kWdtTimeoutMs / 2, "the Lua hook feeds the watchdog well within its limit");
// One run of the Lua event queue stops after this many events or this much time, the rest runs in the next loop
// pass (an om.lua whose handlers raise each other, e.g. an OnValueChange ping-pong, would otherwise hold the clu task
// for ever).  openClu's limits, not CLU behaviour; the time well below kWdtTimeoutMs, the loop feeds between passes.
constexpr uint16_t kGrentonLuaEventsPerPass = 128;
constexpr uint32_t kGrentonLuaEventPassMs = 2000;
static_assert(kGrentonLuaEventPassMs < kWdtTimeoutMs / 2, "an event run ends well before the watchdog limit");
// Z-880 (op. 2026-10-29 "Lua errors should appear in the log"): log limit of runtime script errors per source (an
// object's event handlers).  A source whose text changed gets at most one line per
// kGrentonLuaErrorLogGapMs (a handler failing every 100 ms with a changing text gives one line a second, not ten);
// the same text is logged again with the count of the unlogged ones after kGrentonLuaErrorLogRepeatMs (one line a
// minute keeps a lasting fault visible in the log ring without filling it).  kGrentonLuaErrorLogSources sources
// are remembered at once (a project rarely has more failing objects; a forgotten one reports its count); 24 B each.
constexpr uint32_t kGrentonLuaErrorLogGapMs = 1000;
constexpr uint32_t kGrentonLuaErrorLogRepeatMs = 60000;
constexpr size_t kGrentonLuaErrorLogSources = 8;
static_assert(kGrentonLuaErrorLogGapMs < kGrentonLuaErrorLogRepeatMs, "a changed text is logged before a repeat");
// D-30: SYSTEM.Wait outside a coroutine blocks at most this long (operator decision 2026-10-12, was 2000 ms);
// the sleep runs in kGrentonLoopMaxMs steps, each after a watchdog feed.
constexpr uint32_t kGrentonWaitNoYieldMaxMs = 30000;
// A Lua timer catch-up of more timer steps (100 ms each) than this is logged (backlog visible to the operator).
constexpr uint32_t kGrentonCatchupWarnSteps = 50;
// P-15: CFG_L_SYSTEM_MAX_COROUTINES.
constexpr int kGrentonMaxCoroutines = board::kLimits.coroutines;
// Finished req: answers that wait at once for their send (board limit req_answer_slots, Z-515).
constexpr int kGrentonReqAnswerSlots = board::kLimits.req_answer_slots;
// req: frames whose Lua answer waits (SYSTEM.Wait, execute to another CLU): openClu remembers the
// sender of each until the answer is ready.  openClu limit, not a CLU measurement (Workspace in PSRAM);
// above it the answer is not sent and the log names the req:.
constexpr std::size_t kGrentonDeferredReqMax = 32;
// Operator, 2026-10-08: limit sterty Lua. CLU limitu nie ma (l_alloc = sys_realloc),
// ale na panelu tę samą PSRAM dzieli LVGL. P-22: szczyt 1 901 216 B na fiksturach.
constexpr std::size_t kGrentonLuaHeapMaxBytes = board::kLimits.lua_heap_bytes;
// openClu's bound of one clientReport text, NUL included (Z-13).  The CLU grows its report without a
// limit; on openClu the report and each client's last copy live in the Lua heap
// (kGrentonLuaHeapMaxBytes), so one runaway report (e.g. a huge text feature) must not take it all.
// 16 KB is many times the report of the 31 CLU features OM registers (under 1 KB).  Above it clientRegister raises a
// Lua error and a changed report is not sent (counted on the dashboard).
constexpr std::size_t kGrentonClientReportMaxBytes = board::kLimits.client_report_bytes;
// Kolejka wejść portów (most cluplug → grenton, docs/clu-plugins.md 4.5). SRAM.
constexpr size_t kGrentonPortQueueLen = 32;
// Value-input queue of the numeric ports (MQTT -> grenton), PSRAM (12 B per entry).  A full queue is
// not a loss: the MQTT plugin keeps the newest value of each channel and offers it again.
constexpr size_t kGrentonPortValueQueueLen = 16;
// Tree names of om.lua (`-- NAME_IO`, F-45) kept per script load; test.omp has 17, a full CLU with
// many modules a few hundred bytes of comments per module.  Two PSRAM tables of this many entries (128 B per entry
// with both tables).  Every named element is an object of the script, so a board with fewer object slots keeps at
// most that many names; the tables are allocated per script load with one row per named element (0.3.35).
constexpr std::size_t kGrentonTreeNamesMaxAll = 128;
constexpr std::size_t kGrentonTreeNamesMax =
    board::kLimits.object_slots < kGrentonTreeNamesMaxAll ? board::kLimits.object_slots : kGrentonTreeNamesMaxAll;
// Bytes of om.lua read per step when the tree names are collected (a chunk on the grenton task stack; the file is
// streamed, never copied whole).
constexpr std::size_t kGrentonTreeNamesChunkBytes = 256;
// Numeric input ports without data listed by /api/status (grenton.value_ports); the full count is
// reported separately.  One ANALOG_DIN has 7 inputs, so 16 shows two such modules and a few sensors.
constexpr std::size_t kGrentonValueIssuesMax = 16;
// Wait after a failed save of the user Storage file before the next attempt (Z-154): a failing flash
// write is not repeated every loop pass (kGrentonLoopMaxMs); 5 s keeps the retry rare while a value
// changed in the meantime still reaches flash soon after the file system recovers.
constexpr uint32_t kGrentonStorageRetryMs = 5000;
// Reads of the user Storage file at start before a read failure takes the failed path (/user-storage.bad), and the wait
// between them: operator decision op. 2026-10-31 (Z-891, docs/odstepstwa.md A-128), 3 attempts 1 s apart.
constexpr uint8_t kGrentonStorageReadAttempts = 3;
constexpr uint32_t kGrentonStorageReadRetryMs = 1000;
// Byte budget of the Storage boxes (snapshot records: 5 + key + value per box); a Set that does not fit raises
// OnNotStored like a failed GFS write.  The CLU limit is its unknown GFS size; operator NEW-4 2026-10-14: 64 KB in
// PSRAM, allocated per box (A-54).
constexpr std::size_t kGrentonStorageMaxBytes = 64u * 1024u;

// Duration of the page-change / gesture hint overlay shown on the OLED: 500 ms as SmartPanel module firmware 7.0.6
// (docs/smartpanel-firmware/conclusions.md, Z-192; the module's 300 ms on the thermostat page is part of Z-192).
constexpr uint32_t kPanelHintDurationMs = 500u;

// Time in milliseconds for touch decision. If a finger is held down for longer than
// this duration without exceeding the swipe threshold, it is committed as a button press (and release on up),
// which distinguishes taps from swipes and allows long presses/holds to work correctly.
constexpr uint32_t kSmartPanelTapDecisionMs = 250u;
// Start-up service hold (operator 2026-10-16): a touch starting within this time of the SmartPanel view's first start
// sends no key; held kServiceBootHoldMs it opens the service view (IP-mode rescue on an unreachable network).
constexpr uint32_t kServiceBootWindowMs = 20000u;
constexpr uint32_t kServiceBootHoldMs = 10000u; // operator 2026-10-16: 10 s

// Finger travel in pixels on the LCD (800x480) along either axis that ends a tap candidate (A-39): a touch that
// moved further is never a button press, only a gesture once it covers the swipe threshold.  16 px is about 1.9 mm
// on the 4.3-inch screen (~0.12 mm per px), above the jitter of a resting fingertip and well under the smallest
// swipe threshold (50 px), so a held tap still decides at kSmartPanelTapDecisionMs.
constexpr int kSmartPanelTapSlopPx = 16;

// Minimum swipe travel in pixels on the LCD (800x480) to register a gesture, per PANEL feature
// GestureSens (16): 1=Low (harder to trigger), 2=Mid (default, the former single 80 px threshold),
// 3=High (easier to trigger).  Values are hypothesis Z-144.
constexpr int kSmartPanelSwipeThresholdLowPx  = 120; // GestureSens 1: low sensitivity
constexpr int kSmartPanelSwipeThresholdMidPx  = 80;  // GestureSens 2: mid (default)
constexpr int kSmartPanelSwipeThresholdHighPx = 50;  // GestureSens 3: high sensitivity
static_assert(kSmartPanelTapSlopPx < kSmartPanelSwipeThresholdHighPx, "tap slop must stay below every swipe threshold");

// Maximum number of queued SmartPanel touch/gesture events between the UI and Grenton tasks.
constexpr size_t kSmartPanelInputQueueLen = 16;

// Timeout when acquiring the SmartPanel background state mutex (in milliseconds).
constexpr uint32_t kSmartPanelBgLockWaitMs = 10;

// Interval between periodic SmartPanel snapshot updates in the grenton task loop (Z-131).
// Must be well below the 500 ms LED blink half-period to ensure reactive updates.
constexpr uint32_t kSmartPanelSnapPeriodMs = 50u;

// SmartPanel thermostat page timing of the module firmware 7.0.6 (A-38, build/spec-smartpanel-thermostat-page.md
// 2.1 and 3.2): next poll cycle 3000 ms after the requests of a cycle, 300 ms wait for the group reply before
// the single gets, click = release before 400 ms, hold at 900 ms, idle tick 500 ms after the release.
constexpr uint32_t kSmartPanelThermCycleMs     = 3000u;
constexpr uint32_t kSmartPanelThermGroupWaitMs = 300u;
constexpr uint32_t kSmartPanelThermClickMs     = 400u;
constexpr uint32_t kSmartPanelThermHoldMs      = 900u;
constexpr uint32_t kSmartPanelThermIdleMs      = 500u;

// Grenton UDP send retry on ENOMEM (0.2.11, Z-203): sendto() returns ENOMEM when the Wi-Fi TX queue is full, e.g.
// during the thermostat page burst of back-to-back remote calls (4-7 datagrams within a few ms).  The Wi-Fi task
// drains a queued frame in about 1-2 ms, so 5 ms frees room; 3 retries bound the extra wait of the grenton task to
// 15 ms per datagram (well inside its watchdog period) and a still-full queue after that is a real failure.
constexpr uint8_t kUdpSendRetries = 3;
constexpr uint32_t kUdpSendRetryDelayMs = 5u;

// How long the LED press flash stays on after the finger is lifted (hypothesis Z-139).  The LED is
// bright from the touch-down on a configured button while the finger stays; 150 ms after the press was
// not noticed on the device (operator 2026-10-12), hence 250 ms after the release.
constexpr uint32_t kSmartPanelPressFlashMs = 250u;

// How long the red error frame of the SmartPanel view stays after a failed key action (own addition, operator
// 2026-10-15, docs/odstepstwa.md); a new failure restarts it.
constexpr uint32_t kSmartPanelErrorFrameMs = 2000u;

// Number of retries for publishing the background buffer pointer under the mutex.
// Small count: only one other task (ui) reads the pointer, so lock contention is transient.
constexpr int kSmartPanelBgPublishRetries = 3;

// Delay between background buffer publish retries (milliseconds).
constexpr uint32_t kSmartPanelBgPublishRetryMs = 5u;

// Image skin load attempts (copy from the assets partition, CRC check, decode) before the loader gives up and
// reports the error on the dashboard (Z-201); the delay between attempts lets a flash write at boot finish.
constexpr uint8_t kSmartPanelBgLoadAttempts = 3;
constexpr uint32_t kSmartPanelBgRetryDelayMs = 2000u;

// ---------------------------------------------------------------------------
// WWW
// ---------------------------------------------------------------------------
constexpr uint16_t kHttpPort = 80;
// URI handler slots of the web server: the registered routes are counted per board at compile time (web::kRouteCount;
// history: 0.3.26 /api/ota/assets, 0.5.7 GET and PUT /api/plugins/onewire/calibration, 0.5.13 GET /api/clu/ports,
// 0.5.43 POST /api/clu/storage/release, 0.9.7 GET /api/ws with the ws_push feature, 0.11.0 the five shared login
// routes instead of GET /api/auth: 4 new routes, about 17 B each, Z-915); the platform static_assert
// keeps kHttpUriSpare slots free (Z-933: no hand-counted number here).
// Each slot costs about 4 B of internal RAM in httpd and 13 B of the route tables (platform http_util.cpp); the slot of
// /api/ws exists only with its feature, so a board without it keeps 57 (1.21.0).  1.17.0: +2 slots for GET and POST
// /api/wifi/setup of the Wi-Fi setup wizard (espPlatform contract section 26) on a board with Wi-Fi.  1.21.0: +1 slot
// for GET /api/faults/catalog (fault catalogue), so kHttpUriSpare stays free.  1.23.0: +web::kNotifyRoutes (4) for
// the fault notifier's GET status and catalogue and POST settings and test, only with its feature;
// since 1.32.3 web::kRouteCount counts them and src/web/routes_product.h asserts the 4 (R-3).  2.0.0: +2 slots for
// POST and GET /api/hwtest (full hardware test, Z-1016), so kHttpUriSpare stays free.
constexpr uint16_t kHttpMaxUriHandlers = (board::kFeatures.ws_push ? 60 : 59) + (board::kFeatures.wifi ? 2 : 0) +
                                         (board::kFeatures.notify ? 4 : 0);
// Slots kept free for new routes: http_server.cpp asserts kRouteCount + kHttpUriSpare <= kHttpMaxUriHandlers.
constexpr uint16_t kHttpUriSpare = 6;
// Open client sockets of the web server: board limit (board::kLimits.buffers.http_clients): 6 on the PSRAM boards
// (the esp_http_server default, again since 0.5.49 on the 48-socket SDK, Z-877), 3 on the KC868-A8 (the 16-socket plan
// of 0.2.25, operator 2026-10-14 N3, 2026-10-15; I-21).  Table below.
constexpr uint16_t kHttpMaxOpenSockets = board::kLimits.buffers.http_clients;
// Sockets the TFTP window holds while it is open (port 69, one transfer at a time).
constexpr uint8_t kTftpSockets = 1;
// Web client sockets while the TFTP window is open: the TFTP socket is borrowed from the web server (operator
// 2026-10-15), 5 on every board; the extra ones are closed until the window ends.  A new
// session above it takes the slot of the least recently used idle session (operator 2026-10-18, Z-584): its socket is
// already accepted when the hook runs, so for the moment until that close runs the web server holds one socket above
// this limit (taken from the free lwIP sockets by accept, never beyond them); only when every other session is busy is
// the new one refused.
constexpr uint8_t kHttpClientsDuringTftp =
    socket_budget::http_clients_during_tftp(static_cast<uint8_t>(kHttpMaxOpenSockets), kTftpSockets);
// Sessions above the client limit get a close request again only after this time (the close runs in httpd later).
constexpr uint32_t kHttpTrimRetryMs = 1000;
// Sockets of the web server besides its clients: listener and the control socket of esp_http_server.
constexpr uint8_t kHttpFixedSockets = 2;
// Idle floor pacing of the web server (Z-726, lib/web/web_load): back-to-back clients kept core 0 of the KC868-A8 busy
// without a gap (115 GETs/s of /health/live: core 0 1000 per mille; four clients of /api/status: task watchdog reset,
// cluplug and IDLE0 starved).  After every request httpd pauses while the idle task of its core got less than the
// board's floor (spec limit http_idle_min_permille) over the last window, at most kHttpPaceMaxPauseMs per request; a
// request after a quiet time of more than 4 windows is never paused.  The cluplug pass runs above httpd since 0.5.10
// (Z-770), so this pacing no longer decides its pin samples; it still keeps the lower tasks and IDLE0 running.
constexpr uint16_t kHttpIdleMinPermille = board::kLimits.http_idle_min_permille;
constexpr uint32_t kHttpPaceWindowMs = 50;
constexpr uint32_t kHttpPaceMaxPauseMs = 100;
// GET /api/status reply cache (Z-726): requests within this time of a build, with no state-changing request (any
// method but GET) between, get the same reply; the build of the about 8 KB document took about 25 ms of core 0 on the
// KC868-A8.  The page polls every 5 s, so one viewer never hits the cache; the kept reply is freed one period after
// its build.
constexpr uint32_t kStatusCacheMs = 250;
// Browser lifetime in seconds of a page file asked for with the current ?v= (asset_cache); 0 = every file revalidates
// by its ETag.  0 keeps the caching openClu always had; no reload on a board was measured to justify a longer one.
constexpr uint32_t kAssetMaxAgeS = 0;
// Streamed JSON replies (Z-743, board limits): the chunk buffer of one reply and the most bytes the /api/status reply
// cache keeps (0 = no cache: every request streams a new reply).
constexpr std::size_t kHttpChunkBytes = board::kLimits.buffers.http_chunk_bytes;
constexpr std::size_t kStatusCacheBytes = board::kLimits.buffers.status_cache_bytes;
// WebSocket status push (operator 2026-11-02; web::kWsPush in web/ws_product.h, platform contract section 16), only on
// a board with the ws_push feature (classes full and tfbus).
// Interval: one GET /api/status document built per period for every connected page together; 2 s shows changes 2.5
// times sooner than the page's 5 s polling (STATUS_PERIOD_MS), at the cost of one build per period (about 25 ms of
// core 0 measured on the KC868-A8 of 0.5.x without the push, Z-726; not measured on the boards with it).
constexpr uint32_t kWsPushIntervalMs = 2000;
// Cap: 2 of the kHttpMaxOpenSockets = 6 web client sockets (5 in the TFTP window; ws_push::cap_fits allows up to 4)
// leaves 4 plain sessions (3 in the window) for page loads (the page loads its scripts one connection at a time), the
// requests of other tabs and an OTA upload (one busy session) beside its page; two pages watching at once (a phone
// and a PC) is the expected use, a third polls.
constexpr uint8_t kWsMaxClients = 2;
// A page silent for kWsPingMs gets a ping (a browser answers at once); one silent for kWsClientTimeoutMs is dropped,
// the idle limit of a plain session (kHttpSessionIdleLimitMs, Z-894): three pings unanswered.
constexpr uint32_t kWsPingMs = 20000;
constexpr uint32_t kWsClientTimeoutMs = 60000;
// Used internal heap blocks one GET /api/memory/heap page lists (Z-742 heap walk): 8 B each in one block of the
// request, the next page starts after the last address.
constexpr std::size_t kHeapPageBlocks = 128;

// ---------------------------------------------------------------------------
// lwIP socket budget.  CONFIG_LWIP_MAX_SOCKETS = 48 is compiled into the own SDK package
// (esp32-3.3.8-h-panel.3, Z-921) since 0.5.46 (Z-877, op. 2026-10-29; the base package had 16,
// operator 2026-10-15, docs/odstepstwa.md I-21).
// Worst case with logging on (PSRAM boards since 0.5.49 / KC868-A8, which keeps the 16-socket plan, I-21):
//   httpd listener + control + kHttpMaxOpenSockets (6 / 3; 5 / 2 while the TFTP window is open)  =  8 /  5
//   Grenton UDP 1234                                                                             =  1 /  1
//   TFTP 69 (only during the window, borrowed from httpd)                                         =  0 /  0
//   Telnet 23 log (only while logging is on): listener or client                                  =  1 /  1
//   Telnet 24 shell: listener or client (boards with the service console)                          =  1 /  1
//   MQTT plugin client                                                                            =  1 /  1
//   Grenton TCP 2001: listener + kGrentonTcpConnMax (30 / 2)                                      = 31 /  3
//   GATE Modbus TCP objects kModbusTcpSocketsMax                                                  =  4 /  4
//     (port 24 `sendto` borrows one of these while it is free, socket_budget::shell_udp_allowed; the startupPortal
//     client of the net task borrows one too, socket_budget::portal_socket_allowed)
//   Total                                                                                         = 47 / 16
// PSRAM boards: 1 socket of the 48 stays free (Modbus TCP stays at 4, A-69).  KC868-A8: 32 free, kept unused: every
// lwIP object of a connection is in internal RAM there (no PSRAM) and no measurement shows room (Z-877).
// ---------------------------------------------------------------------------
// The SDK socket limit, read from the SDK configuration (one source: sdk/panel-sdkconfig.<chip>).
constexpr unsigned kLwipMaxSockets = CONFIG_LWIP_MAX_SOCKETS;
// Sockets of the GATE Modbus TCP objects (ModbusServer listeners and connections, ModbusClient connections; 0.3.15).
constexpr uint8_t kModbusTcpSocketsMax = 4;
// Connect requests the net task runs for the grenton task (net::request_connect, Z-878 op. 2026-10-29: connect() of
// a PSRAM-stack task asserts in the lwIP ISN hook): at most one per socket that connects out - the QoS link (1) and
// one per Modbus TCP client connection (kModbusTcpSocketsMax) - plus one slot a released request may hold while the
// net task still runs its connect().  A full queue fails the open like a failed connect (retried by the caller).
constexpr uint8_t kNetConnectQueueMax = 1 + kModbusTcpSocketsMax + 1;
// Sockets of the MQTT plugin client (esp-mqtt, one connection).
constexpr uint8_t kMqttSockets = 1;
// One socket per telnet port: the listener, or the client while one is connected (operator 2026-10-15).
constexpr uint8_t kTelnetPortSockets = 1;
// Port 24: the CLU service console of every board.
constexpr uint8_t kTelnetShellSockets = kTelnetPortSockets;
// The startupPortal client: one HTTP connection at a time, borrowed from the Modbus TCP reserve (not in the plan);
// none in a build without the registration (build_switch::kStartupPortal, platform contract section 21, Z-932).
constexpr uint8_t kPortalSockets = build_switch::kStartupPortal ? 1 : 0;
constexpr socket_budget::Plan kSocketPlan{kHttpFixedSockets,
                                          static_cast<uint8_t>(kHttpMaxOpenSockets),
                                          kHttpClientsDuringTftp,
                                          1,
                                          kTftpSockets,
                                          kTelnetPortSockets,
                                          kTelnetShellSockets,
                                          kMqttSockets,
                                          static_cast<uint8_t>(1 + kGrentonTcpConnMax),
                                          kModbusTcpSocketsMax};
static_assert(socket_budget::fits(kSocketPlan, kLwipMaxSockets), "lwIP socket budget exceeded");
// A TFTP socket that could not open is retried after this time while the window lasts (logged once).
constexpr uint32_t kGrentonTftpOpenRetryMs = 1000;
// The Grenton UDP socket (port 1234) that could not open is retried after this time (own constant since 0.5.43, Z-874;
// before it reused the TFTP one): a failure means no free lwIP socket or the port still held, which a busy retry
// would not free; 1 s keeps the value it had.
constexpr uint32_t kGrentonUdpOpenRetryMs = 1000;
constexpr uint16_t kHttpRecvTimeoutS = 5;
// A client sending one byte under kHttpRecvTimeoutS never times out while the server task reads its headers or purges
// an unread body, and every other client waits meanwhile (Z-894).  Outside a handler a session gets this long since
// its last request: a page polls every few seconds, and a dropped idle keep-alive only costs the client a reconnect.
constexpr uint32_t kHttpSessionIdleLimitMs = 60000;
static_assert(kWsClientTimeoutMs == kHttpSessionIdleLimitMs, "a dead push client lasts as long as an idle session");
// A handler gets this long: an image upload of a slow Wi-Fi client (16 MB at about 30 kB/s) ends well inside it.
constexpr uint32_t kHttpSessionBusyLimitMs = 600000;
constexpr uint16_t kHttpSendTimeoutS = 5;
constexpr size_t kHttpMaxJsonBody = 4096;
// Body of POST /api/config, which also restores a backup with every plugin file: the settings (within
// kHttpMaxJsonBody), the MQTT channel file (kMqttFileMaxBytes), the Modbus channel file (kModbusFileMaxBytes, since
// 0.2.56) and the board, ESP32 and 1-Wire files (kCluPlugFileMaxBytes each).  Read into PSRAM.
// The size is the board limit (board::kLimits); it equals kHttpBackupBodyBytes (every file at its maximum), and a
// board limit below it would refuse a backup above that limit.
// The gatealarm image adds its map file (kGateAlarmMapFileMax, "gate_alarm_map", D12).
constexpr size_t kHttpBackupBodyBytes = kHttpMaxJsonBody + kMqttFileMaxBytes + kModbusFileMaxBytes +
                                        3 * kCluPlugFileMaxBytes +
                                        (board::kFeatures.gate_alarm ? kGateAlarmMapFileMax : 0u);
// The largest backup this image itself writes (M2): the settings, the board and ESP32 plugin files, the MQTT channel
// file only with MQTT channels (not in the gatealarm image), the 1-Wire file with 1-Wire, the Modbus file with RS485
// and Modbus, the map in the gatealarm image, and 512 B for the member names and separators of the backup document
// ("plugins", "board", "esp32", ... about 100 B, rounded up).
constexpr size_t kHttpBackupFramingBytes = 512;
constexpr size_t kHttpOwnBackupBytes =
    kHttpMaxJsonBody + 2 * kCluPlugFileMaxBytes +
    (board::kFeatures.mqtt && board::kFeatures.clu && !board::kFeatures.gate_alarm ? kMqttFileMaxBytes : 0u) +
    (board::kFeatures.onewire ? kCluPlugFileMaxBytes : 0u) +
    (board::kFeatures.rs485 && board::kFeatures.modbus ? kModbusFileMaxBytes : 0u) +
    (board::kFeatures.gate_alarm ? kGateAlarmMapFileMax : 0u) + kHttpBackupFramingBytes;
constexpr size_t kHttpMaxConfigBody = board::kLimits.http_config_body_bytes;
static_assert(kHttpMaxConfigBody <= kHttpBackupBodyBytes + kHttpBackupFramingBytes,
              "board http_config_body_bytes above the backup size");
static_assert(!board::kFeatures.gate_alarm || kHttpMaxConfigBody >= kHttpOwnBackupBytes,
              "gatealarm: the config body must take the image's own largest backup (settings, plugin files, map)");
// Receive timeouts in a row before a body is refused; with 5 s / 10 s the stall check (Z-236) ends it earlier.
constexpr uint32_t kHttpBodyRecvRetries = 3;
// Whole-body receive deadline (A2-05, Z-861): the bounded receive timeouts alone let a client that sends a byte every
// few seconds hold the one httpd task for hours.  A body must arrive within the base time plus its size at the
// minimum rate: 10 s covers a slow LAN/AP start, 1 KB/s is far below any real client (a 6 KB settings body: 16 s).
constexpr uint32_t kHttpBodyDeadlineBaseMs = 10000;
constexpr uint32_t kHttpBodyMinBytesPerS = 1024;
// Receive buffer of a body streamed into the parser (web::read_json_stream, Z-772), on the httpd stack: a few
// hundred bytes keep the stack use of the handler small and still take a TCP segment in a few receives.
constexpr size_t kHttpStreamChunkBytes = 256;
constexpr size_t kOtaChunkBytes = 4096;
// Upload of the assets partition (POST /api/ota/assets, Z-188): longest wait for the readers of the mapped partition
// (an OLED render, a skin copy) to leave before the first erase, the poll step of that wait, and the wait for the
// lock of the assets result copy.
constexpr uint32_t kAssetsReaderWaitMs = 2000;
constexpr uint32_t kAssetsReaderPollMs = 10;
constexpr uint32_t kAssetsLockWaitMs = 100;
constexpr uint32_t kRestartDelayAfterResponseMs = 1000;

} // namespace cfg
