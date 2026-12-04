# Feature table of this product: which source directories and libraries belong to a board feature. The entries every
# product shares and the functions that read a table are in platform/scripts/build/features_base.py.
#
# Data only, reached through scripts/build/project_config.py (FEATURES) by platform/scripts/build/board_features.py
# (build:
# source filter, lib_ignore check) and platform/scripts/build/check_targets.py (consistency of every target). The
# feature names
# are the fields of
# board_model::Features (lib/core/board_spec/src/board_types.h) and, for the module families, "module_types.<field>"
# with a field of board_model::ModuleTypes (the kModuleTypes_<class> block of the spec), for the TF-Bus module types of
# the tfbus image "tfbus_types.<field>" with a field of board_model::TfbusSpec::module_types, for the board RTC chip
# "rtc_chip.<enumerator>" of board_model::RtcChip (on only for the spec's rtc_chip), and for a test env's own switch
# "build.<MACRO>" (on only when the env's build_flags define -D<MACRO>=1; not a board feature). An entry is used only when every
# name of its `requires` list is on and every name of its optional `requires_off` list is off in the board spec;
# otherwise its directories are left out of the build and its libraries must be in the env's lib_ignore. So a
# `requires_off` entry holds code that replaces the code of the opposite entry. Everything is decided at compile time:
# the source filter and lib_ignore, never a run-time check.
# Paths are relative to the project root; a directory ends with "/".
# A path or library listed in `planned` does not exist yet (filled by a later stage): the checks skip it.
# `headers` lists the thin headers of an entry's directories: declarations only, included by code that is built on
# every board (the calls sit under `if constexpr`, G3), so they must exist and compile in every build.
# check_targets.py proves that no file includes a header a board leaves out while it builds that file (a gated
# library, or a file of a gated path other than a thin header).

# `libs_any` (optional) lists shared libraries that more than one feature needs, where no single `requires` list
# describes every user (the SmartPanel model libraries: the Lua class catalogue of the clu image and the
# tfbus_smartpanel model of a tfbus image): such a library is built when at least one entry that lists it under
# `libs_any` is on, and is in lib_ignore otherwise.  A library is either in `libs` lists (built only when every entry
# listing it is on) or in `libs_any` lists, never both (check_targets.py).
import features_base

# Feature entry: name -> {"requires": [names], "requires_off": [names] (optional), "dirs": [paths],
# "libs": [libraries], "libs_any": [libraries] (optional), "headers": [paths] (optional), "planned": {paths, libs}}.
FEATURES = {
    **features_base.BASE_FEATURES,
    "display": {
        "requires": ["display"],
        # The CH422G expander drives the LCD and touch resets and the backlight of a display board (kDisplay.expander).
        "dirs": ["src/ui/", "src/bsp/display/", "src/bsp/ch422g/", "src/web/api_screen.cpp",
                 "src/diag/selftest_screen.cpp"],
        "libs": ["lvgl", "status_text", "screen_capture", "touch_replay", "frame_stats", "ui_lvgl_pool"],
        # grenton_screen (the Grenton status lines and the dashboard issue count) is shared with the OLED service
        # screen (oled_service entry).
        "libs_any": ["grenton_screen"],
        "headers": ["src/ui/ui.h", "src/bsp/display/display.h", "src/bsp/ch422g/ch422g.h"],
        "planned": set(),
    },
    "touch": {
        "requires": ["touch"],
        "dirs": ["src/bsp/gt911/"],
        "libs": [],
        "headers": ["src/bsp/gt911/gt911.h"],
        "planned": set(),
    },
    "smartpanel": {
        # The SmartPanel simulation of the CLU image is the SMART_PANEL_FM_4 module of the panel driven by the Lua
        # engine: the feature and its module family, and the Lua engine, whose PANEL objects it drives (its Lua glue is
        # in src/grenton/script/smartpanel/, the snapshot and input queue in src/grenton/smartpanel/).  The screen
        # itself is the smartpanel_screen entry.
        "requires": ["smartpanel", "module_types.smartpanel", "lua"],
        "dirs": ["src/grenton/smartpanel/", "src/grenton/script/smartpanel/"],
        # The class catalogue (smartpanel_objects with smartpanel_button, _page, _panel, _sensor) is built on every
        # board with Lua (lua entry): a project with PANEL objects must load like on a CLU whose SmartPanel module is
        # off the bus (A-10).
        # smartpanel_skins (skin table, data only) too: settings_model validates the smartpanel_skin setting with it
        # and the settings fields are the same on every board (rule G6).
        # smartpanel_snap (the snapshot structs) is shared with the tfbus_smartpanel model (libs_any).
        "libs": [],
        "libs_any": ["smartpanel_snap"],
        # Thin headers (declarations only): the always-built CLU code (the grenton module, /api/status) and the
        # screen's source adapter include them and call them only under `if constexpr` (G3).
        "headers": ["src/grenton/smartpanel/smartpanel_status.h", "src/grenton/script/smartpanel/panel_hooks.h",
                    "src/grenton/smartpanel/smartpanel_api.h"],
        "planned": set(),
    },
    "smartpanel_screen": {
        # The SmartPanel screen (skin, the x3 OLED view, the four touch fields and their LEDs) of a display board with
        # the smartpanel feature: fed by the Lua PANEL objects in the CLU image (smartpanel entry) or by the
        # SMART_PANEL_FM_4 module model in the tfbus image (tfbus_smartpanel entry, operator 2026-10-24); its source
        # adapter picks one under `if constexpr`.
        "requires": ["smartpanel", "display"],
        "dirs": ["src/ui/smartpanel/", "src/assets/smartpanel/"],
        "libs": ["smartpanel_background", "smartpanel_ui"],
        # smartpanel_oled (the 1-bit framebuffer, canvas and fonts) is shared with the OLED service screen
        # (oled_service entry); its renderer needs the snapshot types of smartpanel_snap.
        "libs_any": ["smartpanel_snap", "smartpanel_oled"],
        # The screen's two UI headers are thin (declarations only): the service UI of a display board without the
        # SmartPanel includes them and calls them only under `if constexpr`.
        "headers": ["src/ui/smartpanel/smartpanel_screen.h", "src/ui/smartpanel/background.h"],
        "planned": set(),
    },
    "assets": {
        "requires": ["assets"],
        "dirs": ["src/assets/", "src/web/api_assets_json.cpp", "src/web/ota_assets.cpp"],
        "libs": ["asset_image"],
        "headers": ["src/assets/assets.h"],
        "planned": set(),
    },
    "deep_sleep": {
        "requires": ["deep_sleep"],
        "dirs": ["src/power/deep_sleep/"],
        "libs": [],
        "headers": ["src/power/deep_sleep/deep_sleep.h"],
        "planned": set(),
    },
    "rs485_modbus": {
        # op. 2026-11-27 (Z-991): only an experimental build (-DOPENCLU_EXPERIMENTAL_BUILD=1, never a public image)
        # compiles RS485, Modbus and the GATE MODBUS identity; board_select::kClass reports both features off in every
        # other build (src/core/experimental_build.h).  The libraries are the entry rs485_modbus_libs below.
        "requires": ["rs485", "modbus", "build.OPENCLU_EXPERIMENTAL_BUILD"],
        # The GATE identity (src/grenton/script/gate/) is Lua glue too: the lua entry leaves it out without Lua.
        "dirs": ["src/plugins/rs485/", "src/plugins/modbus/", "src/web/api_modbus.cpp",
                 "src/grenton/script/gate/"],
        # modbus_rtu and modbus_model (types only, nothing referenced: no code or RAM) are built on every board: the
        # RS485 and Modbus API of plugins/plugins.h uses their types, and its callers keep the calls under
        # `if constexpr` (docs/architektura.md G3), like smartpanel_skins above.
        # gate_modbus_objects: the Modbus classes of the GATE MODBUS identity; gate_objects (GATE CLU object and GATE
        # Timer) is shared with the GATE ALARM identity, so it sits in libs_any.
        "libs": [],
        "headers": ["src/plugins/rs485/rs485_plugin.h", "src/plugins/modbus/modbus_plugin.h"],
        "planned": set(),
    },
    "rs485_modbus_libs": {
        # The libraries of rs485_modbus follow the board alone: lib_ignore is fixed per env in the tracked ini files,
        # while the experimental switch comes from a local build's flags.  A public image includes none of their
        # headers (the sources of rs485_modbus are left out), so the linker takes no code from them.
        "requires": ["rs485", "modbus"],
        "dirs": [],
        "libs": ["clu_gate_modbus_objects"],
        "libs_any": ["gate_objects"],
        "headers": [],
        "planned": set(),
    },
    "notify": {
        # The fault notifier (platform/docs/contract.md §31): the product header and glue (src/notify/), the shared
        # runtime and routes of espPlatform and the notifier libraries.  notify_policy stays on every board: the fault
        # catalogue (lib/diag/diag_faults) uses its CatalogEntry type.  notify_https (the HTTPS channels) builds on the
        # other three; openClu never includes it (no notify/notify_https_product.h), so it is listed only to keep it
        # out of an image without the notifier.  notify_handoff (the
        # request handoff of the notifier runtime, espPlatform 0.52.0) goes with the runtime.
        "requires": ["notify"],
        "dirs": ["src/notify/", "platform/src/notify/", "platform/src/web/api_notify.cpp"],
        "libs": ["notify_api", "notify_handoff", "notify_https", "notify_service", "notify_transport"],
        # Thin header (declarations only): health, status and the start order call it under `if constexpr`.
        "headers": ["src/notify/notify_glue.h", "src/notify/notify_port.h"],
        "planned": set(),
    },
    "gate_alarm": {
        # The GATE ALARM identity (docs/gate-alarm/alarm.md 9.1): its Lua glue (src/grenton/script/gate_alarm/) and the
        # Satel and Jablotron classes with the alarm port (gate_alarm_objects) run in the Lua engine of the gatealarm
        # class.  gate_objects (GATE CLU object and GATE Timer) is shared with the GATE MODBUS identity (rs485_modbus).
        "requires": ["lua", "gate_alarm"],
        "dirs": ["src/grenton/script/gate_alarm/", "src/web/api_gate_alarm.cpp"],
        "libs": ["clu_gate_alarm_objects", "clu_gate_alarm_bridge", "clu_bewave_map"],
        "libs_any": ["gate_objects"],
        "planned": set(),
    },
    "i2c_expander": {
        "requires": ["i2c_expander"],
        "dirs": ["src/plugins/pcf857x/", "src/web/api_expanders.cpp"],
        "libs": [],
        # Thin header (declarations only): the plugin host and the ESP32 plugin call it under `if constexpr`.
        "headers": ["src/plugins/pcf857x/pcf857x_plugin.h"],
        "planned": set(),
    },
    "adc_value": {
        "requires": ["adc_value"],
        # The ADC calibration of the analog inputs (threshold and voltage channels of the ESP32 plugin); the plugin
        # keeps its analog reads under `if constexpr (board::kFeatures.adc_value)`.
        "dirs": ["src/plugins/esp32/adc_cal.cpp"],
        "libs": [],
        "planned": set(),
    },
    "onewire": {
        "requires": ["onewire"],
        # onewire_model stays on every board (built where included): the plugin API of plugins/plugins.h and the
        # backup of web/plugin_backup.h use its types in every image, like modbus_model (clu entry).
        "dirs": ["src/plugins/onewire/", "src/bsp/onewire_bus/", "src/web/api_onewire.cpp",
                 "src/web/api_onewire_cal.cpp", "src/web/api_onewire_status.cpp"],
        "libs": [],
        # Thin headers (declarations only): the plugin host, the cluio task and the web API call them under
        # `if constexpr`.
        "headers": ["src/plugins/onewire/onewire_plugin.h", "src/web/api_onewire.h"],
        "planned": set(),
    },
    "rtc": {
        "requires": ["rtc"],
        # The shared part of the board RTC codecs (BCD, civil fields <-> epoch); docs/odstepstwa.md A-110.  bsp calls
        # the driver of the spec's RtcChip under `if constexpr`; each chip driver and codec is its own entry below, so a
        # board builds only the one of its chip (op. 2026-10-23).
        "dirs": [],
        "libs": ["core_rtc_time"],
        "planned": set(),
    },
    "rtc_pcf85063": {
        "requires": ["rtc", "rtc_chip.Pcf85063"],
        # The PCF85063 driver and codec (Z-776).
        "dirs": ["src/bsp/pcf85063/"],
        "libs": ["core_rtc_pcf85063"],
        "headers": ["src/bsp/pcf85063/pcf85063.h"],
        "planned": set(),
    },
    "rtc_ds3231": {
        "requires": ["rtc", "rtc_chip.Ds3231"],
        # The DS3231 driver and codec (Z-791).
        "dirs": ["src/bsp/ds3231/"],
        "libs": ["core_rtc_ds3231"],
        "headers": ["src/bsp/ds3231/ds3231.h"],
        "planned": set(),
    },
    "ws_push": {
        "requires": ["ws_push"],
        # The WebSocket status push of the web page (operator 2026-11-02, platform contract section 16): the shared
        # route and push code; every call of it sits under `if constexpr (board::kFeatures.ws_push)` (the thin header
        # platform/src/web/ws_push.h is built everywhere), so an image without it holds none of it.  Its page script
        # js/push.js and the panel's js/status_push.js are embedded only with it (project_config.WEB_FEATURE_FILES).
        "dirs": ["platform/src/web/ws_push.cpp"],
        "libs": [],
        "planned": set(),
    },
    "oled_service": {
        "requires": ["oled_service"],
        # The SSD1306 service screen (operator 2026-10-23 and 2026-10-27, Z-793): the bsp driver and the app-loop glue
        # that feeds the screen library from the snapshots.  bsp.cpp and app.cpp call them under
        # `if constexpr (board::kFeatures.oled_service)` through the thin headers.  The screen reuses the framebuffer,
        # canvas and fonts of smartpanel_oled (with the snapshot types its renderer compiles against) and the Grenton
        # issue count of grenton_screen (smartpanel_snap with the page and panel types it includes); the linker keeps
        # only the functions the screen calls.
        "dirs": ["src/bsp/ssd1306/", "src/diag/oled_service/"],
        "libs": ["diag_oled_service_view"],
        "libs_any": ["smartpanel_oled", "smartpanel_snap", "grenton_screen", "smartpanel_page", "smartpanel_panel"],
        "headers": ["src/bsp/ssd1306/ssd1306.h", "src/diag/oled_service/oled_service.h"],
        "planned": set(),
    },
    "lua": {
        "requires": ["lua"],
        # The Lua engine of the CLU: the Lua sources, the shared object classes bound to Lua and their registry, the
        # Lua runtime of the Grenton task and the port 24 console with its Lua commands.  The class sets of an
        # identity are their own entries (clu_classes, rs485_modbus).  The Lua glue of src/grenton/ is
        # src/grenton/script/, reached from the rest of the module only through src/grenton/engine.h.
        "dirs": ["src/grenton/script/"],
        "libs": ["lua", "clu_lua_compat", "clu_lua_stack_guard", "grenton_runtime", "clu_objects", "telnet_shell",
                 "clu_registry"],
        "planned": set(),
    },
    "clu_classes": {
        "requires": ["lua"],
        "requires_off": ["gate_alarm"],
        # The CLU_ZWAVE_2 class set: the built-in virtual and module classes and the SmartPanel classes; a GATE ALARM
        # image has none of them (docs/gate-alarm/alarm.md 1.3).
        # The module object glue (src/grenton/script/modules/) drives the modules_objects classes.
        "dirs": ["src/grenton/script/classes_clu.cpp", "src/grenton/script/modules/"],
        "libs": ["clu_builtin", "modules_objects", "smartpanel_objects"],
        "planned": set(),
    },
    "tfbus_rx_unused": {
        # espPlatform's TF-Bus receiver and bus analysis (contract section 20) are not used by openClu since the
        # TF-Bus sniffer was removed (op. 2026-11-15, 0.16.0; bus diagnostics live in cluBridge).  No image has both
        # the CLU emulation and the TF-Bus module (the tfbus class switches the CLU off, docs/tfbus-spec.md 5.8), so
        # the requirement is never met and the receiver directory and both libraries stay out of every env (unused
        # code never on a board); the receiver's line hold (tfbus_hold.h, header only) is used by the tfbus image's
        # module (src/tfbus/), so it is a thin header of every build.
        "requires": ["clu", "tfbus_slave"],
        "dirs": ["platform/src/diag/tfbus_rx/"],
        "libs": ["diag_tfbus_analysis", "diag_tfbus_monitor"],
        "headers": ["platform/src/diag/tfbus_rx/tfbus_hold.h"],
        "planned": set(),
    },
    "clu": {
        "requires": ["clu"],
        # The CLU emulation (off in the tfbus class, docs/tfbus-spec.md 5.8): the Grenton module (protocol, script
        # engines, module tables, telnet, TFTP), the plugin host with every plugin and their web API.  Built on every
        # board of the full and gatealarm classes.  Always-built code calls it only under `if constexpr
        # (board::kFeatures.clu)` (G3) through the thin headers grenton.h and plugins.h; the libraries their
        # declarations use (grenton_devices, grenton_task_loop, mqtt_model, modbus_model, plugins_model,
        # onewire_model) stay outside this entry, so those headers compile in every image; their code is linked only
        # where called (check_symbols.py refuses it in a tfbus image).  Outside it too: clu_watchdog_log (the
        # supervisor's crash log), time_zones and mqtt_text (settings_model validates the time zone and MQTT prefix,
        # settings identical on every image, G6), din_module_filter (the module models of the tfbus class, stage 2).
        # button_timing and the SmartPanel class libraries are included only by CLU code (and the smartpanel entry,
        # which needs lua and so clu): left out with it, except the ones the tfbus SmartPanel model shares (libs_any).
        # src/plugins/ by its parts: the broker session and the esp-mqtt client (mqtt_session, mqtt_client) belong to
        # the mqtt entry alone, so the tfbus image builds them for the notifier (operator 2026-11-25, Q3).
        "dirs": ["src/grenton/", "src/plugins/plugins.h", "src/plugins/registry.cpp", "src/plugins/registry.h",
                 "src/plugins/esp32/", "src/plugins/host/", "src/plugins/modbus/", "src/plugins/onewire/",
                 "src/plugins/pcf857x/", "src/plugins/rs485/", "src/plugins/mqtt/mqtt_plugin.cpp",
                 "src/plugins/mqtt/mqtt_mirror.cpp", "src/plugins/mqtt/mqtt_mirror.h",
                 "src/plugins/mqtt/mqtt_files.cpp", "src/plugins/mqtt/mqtt_gate.cpp",
                 "src/web/api_grenton.cpp", "src/web/api_script.cpp",
                 "src/web/api_plugins.cpp", "src/web/api_board.cpp", "src/web/plugin_json.cpp",
                 "src/web/api_rs485.cpp", "src/web/api_modbus.cpp",
                 "src/web/api_onewire.cpp", "src/web/api_onewire_cal.cpp", "src/web/api_onewire_status.cpp",
                 "src/web/api_expanders.cpp",
                 "src/web/api_mqtt.cpp", "src/web/plugin_backup.cpp", "src/app/board_limits.cpp",
                 "src/ui/service/grenton_status.cpp"],
        "headers": ["src/grenton/grenton.h", "src/plugins/plugins.h"],
        "libs": ["button_timing", "clu_emergency", "clu_engine_core", "clu_lua_compat",
                 "clu_lua_stack_guard",
                 "clu_objects", "clu_registry", "clu_volume_owner",
                 "clu_xml_tables", "grenton_runtime",
                 "object_table", "grenton_ip", "grenton_proto", "telnet_log", "telnet_shell", "tftp_server",
                 "proto_mfs_name", "module_logic", "modules_objects", "value_events",
                 "smartpanel_objects", "smartpanel_button", "smartpanel_sensor", "lua"],
        # The SmartPanel class libraries the module model of the tfbus image uses too (tfbus_smartpanel entry):
        # built with the CLU or with that model.
        # grenton_screen too: the Grenton status input of src/grenton/screen_input.h, a header of this entry used by
        # the display and OLED screens (linked only where a screen calls it).
        "libs_any": ["smartpanel_page", "smartpanel_panel", "grenton_screen"],
        "planned": set(),
    },
    "mqtt": {
        "requires": ["mqtt"],
        # The MQTT broker session and the esp-mqtt client every MQTT image uses (mqtt_session.cpp, mqtt_client.cpp),
        # also the tfbus image, whose session serves only the notifier (notify_link entry, operator 2026-11-25).  The
        # module channels are the mqtt_channels entry, the alarm gateway of the gatealarm image the gate_alarm_mqtt
        # entry.  Its model mqtt_model stays: the plugin API of plugins/plugins.h uses its types (see the clu entry).
        "dirs": ["src/plugins/mqtt/"],
        "libs": [],
        # Thin headers (declarations only): the cluio task and the web API call them under `if constexpr`.
        "headers": ["src/plugins/mqtt/mqtt_plugin.h", "src/web/api_mqtt.h"],
        "planned": set(),
    },
    "mqtt_channels": {
        # The module channels of the MQTT plugin (docs/clu-plugins.md 12): the channel step, the port mirror and
        # temperatures, the channel and CA files and their web API.  The gatealarm image has no modules, so none of it
        # (docs/gate-alarm/alarm.md 6.4), nor the tfbus image (no CLU emulation).
        "requires": ["mqtt", "clu"],
        "requires_off": ["gate_alarm"],
        "dirs": ["src/plugins/mqtt/mqtt_plugin.cpp", "src/plugins/mqtt/mqtt_mirror.cpp",
                 "src/plugins/mqtt/mqtt_files.cpp", "src/web/api_mqtt.cpp"],
        "libs": [],
        "planned": set(),
    },
    "gate_alarm_mqtt": {
        # The MQTT alarm gateway of the gatealarm image (docs/gate-alarm/alarm.md 6.2): its step on the broker session
        # and the latest-state slot store (mqtt_slots).
        "requires": ["gate_alarm", "mqtt", "clu"],
        "dirs": ["src/plugins/mqtt/mqtt_gate.cpp"],
        "libs": ["plugins_mqtt_slots"],
        "planned": set(),
    },
    "notify_mqtt": {
        # The notifier's MQTT port and owner pass (src/notify/notify_port.cpp) over the esp-mqtt client of the mqtt
        # entry; its users (mqtt_plugin.cpp, mqtt_gate.cpp) call it under `if constexpr (board::kFeatures.notify)`.
        "requires": ["notify", "mqtt"],
        "dirs": ["src/notify/notify_port.cpp"],
        "libs": [],
        "planned": set(),
    },
    "notify_link": {
        # The broker session user of an image without the CLU emulation (the tfbus image, operator 2026-11-25, Q3):
        # the session without channels or gateway, its mqttio task (cfg::kTaskMqttIo) and the notifier pass; its
        # caller (the start order) calls it under `if constexpr (cfg::kTaskMqttIoBuilt)`.
        "requires": ["notify", "mqtt"],
        "requires_off": ["clu"],
        "dirs": ["src/plugins/mqtt/notify_link.cpp"],
        "libs": [],
        "headers": ["src/plugins/mqtt/notify_link.h"],
        "planned": set(),
    },
    "tfbus_slave": {
        "requires": ["tfbus_slave"],
        # The panel as one TF-Bus module (docs/tfbus-spec.md 5.1): built only in the tfbus class.
        # Its card on the service screen of a display board (tfbus_status.cpp; the header is declarations only).
        "dirs": ["src/tfbus/", "src/web/api_tfbus.cpp", "src/ui/service/tfbus_status.cpp"],
        "libs": ["tfbus_link", "tfbus_stats", "tfbus_guard", "tfbus_status"],
        "headers": ["src/tfbus/tfbus.h"],
        "planned": set(),
    },
    "tfbus_smartpanel": {
        # The SMART_PANEL_FM_4 module model (docs/tfbus-spec.md 5.1), built only in a tfbus image whose board offers
        # the SmartPanel type (kTfbus.module_types.smartpanel).  It shares the snapshot, page and panel libraries with
        # the CLU image (libs_any); none of them links a grenton:: or lua_* symbol (C++ std only).  The header-only
        # clu_number is on every image since 0.5.43 (no flash or RAM of its own; din_module_filter uses it,
        # Z-874 A5-04).
        "requires": ["tfbus_slave", "tfbus_types.smartpanel"],
        # Its host in the tfbus task (the model object in PSRAM and the SmartPanel-only calls); task.cpp includes only
        # the thin header and calls it under `if constexpr`.
        # The hand-off of its snapshot and of the screen's touch input (tfbus_handoff, sp_screen.cpp) comes with it.
        "dirs": ["src/tfbus/smartpanel/"],
        "libs": ["tfbus_smartpanel", "tfbus_handoff"],
        "headers": ["src/tfbus/smartpanel/sp_host.h"],
        "libs_any": ["smartpanel_page", "smartpanel_panel", "smartpanel_snap"],
        "planned": set(),
    },
    "tfbus_io8": {
        # The IO_MODULE_DIN_8 module model (docs/tfbus-spec.md 4.2, 5.1), built only in a tfbus image whose board offers
        # the IO8 type (kTfbus.module_types.io_din8, Z-992): the model library and its host in the tfbus task (inputs on
        # the board pins, outputs on the board's output expander, the DL groups in NVS); task.cpp includes only the thin
        # header and calls it under `if constexpr`.
        "requires": ["tfbus_slave", "tfbus_types.io_din8"],
        "dirs": ["src/tfbus/io8/"],
        "libs": ["tfbus_io8"],
        "headers": ["src/tfbus/io8/io8_host.h"],
        "planned": set(),
    },
}

# Prefix of the module family names in `requires` / `requires_off` (fields of board_model::ModuleTypes).
MODULE_TYPES_PREFIX = "module_types."
# Prefix of the TF-Bus module type names in `requires` (fields of board_model::TfbusSpec::module_types, the kTfbus
# block of the spec): the module types the tfbus image of the board offers.
TFBUS_TYPES_PREFIX = "tfbus_types."
# Prefix of the board RTC chip names in `requires` (enumerators of board_model::RtcChip): "rtc_chip.<enumerator>" is
# on only for the chip the spec names (BoardSpec::rtc_chip), so each chip driver is built only on its boards.
RTC_CHIP_PREFIX = "rtc_chip."
