#pragma once

// The product's whole lists of supervised tasks, stages, restart reasons and socket services (Z-927): generic code
// expands them into enums, name tables and switches (core/supervisor_lists.h, core/supervisor/state.cpp,
// core/supervisor/boot.cpp, core/supervisor/loop.cpp, core/sockets.h, core/sockets.cpp).  Macros only.  core includes
// this header, the same exception to downward dependencies as app/app_config.h; a column naming cfg:: or a socket
// function is read only where its switch expands it.
//
// A whole list per product, never a base list plus a product list: task, stage and restart numbers are kept in RTC
// memory and logged, and base and product values alternate here, so a split would renumber them.  Order is therefore
// fixed: a new entry goes at the end, test_platform_lists holds the table.  Slot 8 stays Portal: the TF-Bus
// sniffer's former test-env entry (removed in 0.16.0) never took a slot of the other firmware.

// X(enumerator, name, priority for the watchdog analysis): supervisor::Task.
//  App: Arduino loopTask (supervision, power).  CluPlug: Lane::Fast plugins (GPIO, ADC), core 0.  CluIo: Lane::Slow
//  plugins (MQTT, 1-Wire, RS485), core 0.  Tfbus: TF-Bus module link (UART, link, transmit guard), core 1; the entry
//  exists in every image (one RtcDiag layout, Q2), only the tfbus image registers it.  Portal: startupPortal HTTP
//  exchange off the net task (Z-853, 0.5.26), core 0; slot 8.  MqttIo: the notifier's broker session of an image
//  without the CLU emulation (tfbus, operator 2026-11-25), core 0; only that image registers it.  FlashIo: the flash
//  I/O task of espPlatform (platform/docs/contract.md §32, Z-1014); only a board that routes flash calls of PSRAM
//  stacks (flash_io::kNeeded, the KC868-A8) starts and registers it.
#define PLATFORM_TASKS(X)                                                                                              \
  X(App, "app", cfg::kTaskLowPriority)                                                                                 \
  X(Ui, "ui", cfg::kTaskUi.priority)                                                                                   \
  X(Net, "net", cfg::kTaskNet.priority)                                                                                \
  X(Grenton, "clu", cfg::kTaskGrenton.priority)                                                                    \
  X(Log, "log", cfg::kTaskLog.priority)                                                                                \
  X(CluPlug, "cluplug", cfg::kTaskCluPlug.priority)                                                                    \
  X(CluIo, "cluio", cfg::kTaskCluIo.priority)                                                                          \
  X(Tfbus, "tfbus", cfg::kTaskTfbus.priority)                                                                          \
  X(Portal, "portal", cfg::kTaskPortal.priority)                                                                      \
  X(MqttIo, "mqttio", cfg::kTaskMqttIo.priority)                                                                      \
  X(FlashIo, "flash_io", cfg::kTaskFlashIo.priority)

// X(enumerator, name): supervisor::Stage.
#define PLATFORM_STAGES(X)                                                                                             \
  X(Idle, "idle")                                                                                                      \
  X(Setup, "setup")                                                                                                    \
  X(Power, "power")                                                                                                    \
  X(Supervisor, "supervisor")                                                                                          \
  X(UiRender, "ui_render")                                                                                             \
  X(UiTouch, "ui_touch")                                                                                               \
  X(UiSelftest, "ui_selftest")                                                                                         \
  X(Wifi, "wifi")                                                                                                      \
  X(UiFlush, "ui_flush")                       /* waiting for the screen frame swap */                                 \
  X(GrentonNet, "clu_net")                                                                                         \
  X(GrentonLua, "clu_lua")                                                                                         \
  X(GrentonLuaLoad, "clu_load")                                                                                    \
  X(GrentonTftp, "clu_tftp")                                                                                       \
  X(GrentonStore, "clu_store")                                                                                     \
  X(CluPluginPoll, "cluplug_poll")             /* cluplug: one poll() pass of all Fast plugins */                      \
  X(I2cScan, "i2c_scan")                       /* app loop: I2C scan requested from the web UI */                      \
  X(CluPluginFile, "cluplug_file")             /* cluplug: writing a file for the web UI, e.g. /plugins/board.json */  \
  X(UiFrameHold, "ui_frame_hold")              /* ui: a render held back while the web page copies the frame */        \
  X(UiBackground, "ui_background")             /* app: decoding or solid-filling the SmartPanel background */          \
  X(GrentonSmartPanelSnap, "clu_sp_snap")      /* clu: updating SmartPanel snapshot (Z-131, Z-136) */              \
  X(CluIoMqtt, "cluio_mqtt")                   /* cluio: one MQTT plugin step (events, inputs, outputs) */             \
  X(CluIoMqttClient, "cluio_client")           /* cluio: starting or stopping the MQTT client */                       \
  X(CluIoOneWire, "cluio_onewire")             /* cluio: one 1-Wire step (search step, convert or sensor read) */      \
  X(CluPlugI2c, "cluplug_i2c")                 /* cluplug: own I2C bus start/stop, expander write or scan */           \
  X(CluIoRs485, "cluio_rs485")                 /* cluio: one RS485 step (driver start/stop, UART write or read) */     \
  X(CluIoModbus, "cluio_modbus")               /* cluio: one Modbus channel plugin step */                             \
  X(FsUsage, "fs_usage")                       /* app loop: walking LittleFS for its used bytes (Z-752) */             \
  X(TfbusRx, "tfb_rx")                         /* tfbus: one UART event (bytes into the link, errors, overflow) */     \
  X(TfbusTx, "tfb_tx")                         /* tfbus: one reply or queued frame on the wire */                      \
  X(TfbusIdle, "tfb_idle")                     /* tfbus: waiting on the UART queue until the next deadline */          \
  X(TfbusStore, "tfb_store")                   /* app loop: SmartPanel flash copy written to NVS (A-118) */            \
  X(NetPortal, "net_portal")                   /* portal: one startupPortal exchange (DNS, ping, registration) */      \
  X(OledScreen, "oled")                        /* app loop: SSD1306 service screen refresh or off (Z-793) */           \
  X(Services, "services")                      /* app loop: starting the plugins and Grenton (espPlatform 0.9.29) */   \
  X(AdminMigrate, "admin_migrate")             /* setup: hashing a clear admin password of firmware <= 0.10.x */       \
  X(Faults, "faults")                          /* app loop: one fault evaluation pass (D1, operator 2026-11-25) */     \
  X(NotifyPass, "notify_pass")                 /* cluio: one fault notifier pass (answer, subscribe, send) */          \
  X(MqttIo, "mqttio")                          /* mqttio: one broker session step or client start/stop (tfbus) */      \
  X(HwTest, "hwtest")                          /* app loop: one slice of the full hardware test (Z-1016) */            \

// X(enumerator, name, crash_escalation::Restart class): supervisor::RestartReason.
#define PLATFORM_RESTART_REASONS(X)                                                                                    \
  X(None, "none", Other)                                                                                               \
  X(User, "user", User)                  /* button in the UI or web page */                                            \
  X(Ota, "ota", Ota)                     /* new firmware */                                                            \
  X(Settings, "settings", Other)         /* a change that needs a restart */                                           \
  X(HeapLow, "heap_low", HeapLow)        /* too little memory for a long time */                                       \
  X(OtaRollback, "ota_rollback", Ota)                                                                                  \
  X(BoardFunction, "board_function", Other) /* board function mode changed (e.g. microSD to gpio) */                   \
  X(LuaScript, "lua_script", Other)      /* load failed quickly: main.lua renamed to bad_m.lua, emergency (D-39) */    \
  X(Telnet, "telnet", Other)             /* port 24 shell: `reset` or `killme` (the CLU resets its CPU) */             \
  X(NetUplink, "net_uplink", Other)      /* net_uplink or ap_mode changed: decided only at boot */                     \
  X(Identity, "identity", Other)         /* clu_identity changed:   OM identity (CLU / GATE) decided only at boot */ \
  X(LuaPanic, "lua_panic", LuaPanic)     /* Lua error outside any protected call (Z-543): counted (Z-542) */         \
  X(FlashIo, "flash_io", Other)          /* a flash call routed to the flash I/O task timed out (Z-1014) */

// X(enumerator, API id, planned maximum): sockets::Service, order = order in /api/status.  The web server's maximum
// follows the TFTP hand-over.
//  Http: listener, control, clients.  GrentonUdp: UDP 1234.  Tftp: 69 during the window.  TelnetLog: 23.
//  TelnetShell: 24.  Mqtt: MQTT plugin client.  GrentonTcp: TCP 2001: listener, clients, QoS link.  ModbusTcp: GATE
//  Modbus TCP objects.  Portal: startupPortal client of the portal task (one connection, borrowed reserve socket).
#define PLATFORM_SOCKET_SERVICES(X)                                                                                    \
  X(Http, "http", static_cast<std::uint8_t>(cfg::kSocketPlan.http_fixed + http_client_limit()))                        \
  X(GrentonUdp, "clu_udp", cfg::kSocketPlan.product_udp)                                                           \
  X(Tftp, "tftp", cfg::kSocketPlan.tftp)                                                                               \
  X(TelnetLog, "telnet_log", cfg::kSocketPlan.telnet_log)                                                              \
  X(TelnetShell, "telnet_shell", cfg::kSocketPlan.telnet_shell)                                                        \
  X(Mqtt, "mqtt", cfg::kSocketPlan.mqtt)                                                                               \
  X(GrentonTcp, "clu_tcp", cfg::kSocketPlan.product_tcp)                                                           \
  X(ModbusTcp, "modbus_tcp", cfg::kSocketPlan.reserve)                                                                 \
  X(Portal, "portal", cfg::kPortalSockets)

// X(name, stack bytes, built): tasks of the stack list of the memory page, in its order.  Built: whether the firmware
// of this board has the task at all (Z-766): the ui task only with a display, the same switch as its start in app.cpp;
// logcon only with a log console, board::kConsole, applog::start_console();
// tfbus only in the tfbus image, cfg::kTaskTfbusBuilt; mqttio only with MQTT without the CLU emulation,
// cfg::kTaskMqttIoBuilt.  httpd, loopTask and mqtt_task are created by
// ESP-IDF / Arduino with these sizes (web/http_server.cpp, the SDK loop task, the esp-mqtt configuration).  portal:
// every board; `running` only from the first startupPortal exchange on (net/startup_portal, Z-853).
#define PLATFORM_KNOWN_STACKS(X)                                                                                       \
  X(cfg::kTaskUi.name, cfg::kTaskUi.stack_bytes, cfg::kTaskUiBuilt)                                                    \
  X(cfg::kTaskNet.name, cfg::kTaskNet.stack_bytes, true)                                                               \
  X(cfg::kTaskGrenton.name, cfg::kTaskGrenton.stack_bytes, true)                                                       \
  X(cfg::kTaskLog.name, cfg::kTaskLog.stack_bytes, board::kConsole != board_model::Console::None)                      \
  X(cfg::kTaskCluPlug.name, cfg::kTaskCluPlug.stack_bytes, true)                                                       \
  X(cfg::kTaskCluIo.name, cfg::kTaskCluIo.stack_bytes, true)                                                           \
  X("httpd", cfg::kHttpdStackBytes, true)                                                                              \
  X("loopTask", cfg::kLoopTaskStackBytes, true)                                                                        \
  X(cfg::kTaskMqttClient.name, cfg::kTaskMqttClient.stack_bytes, true)                                                 \
  X(cfg::kTaskTfbus.name, cfg::kTaskTfbus.stack_bytes, cfg::kTaskTfbusBuilt)                                           \
  X(cfg::kTaskPortal.name, cfg::kTaskPortal.stack_bytes, true)                                                       \
  X(cfg::kTaskMqttIo.name, cfg::kTaskMqttIo.stack_bytes, cfg::kTaskMqttIoBuilt)                                       \
  X(cfg::kTaskFlashIo.name, cfg::kTaskFlashIo.stack_bytes,                                                            \
    board_model::flash_proxy(board::kSpec.chip, cfg::kPsramStacks))
