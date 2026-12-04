# Product data of the build scripts: every path, name and allow-list the shared scripts need to know about this product
# (openClu). The scripts hold only the logic; another product supplies its own copy of this file in its own
# scripts/build/. Imported by every build script; run alone it prints SDK_VARIANT_SOURCES. Paths are relative to the
# project directory, with "/".

import os
import re
import sys

PROJECT_DIR = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
# Directory of the shared build scripts. PlatformIO extra scripts have no __file__: they find this file through
# $PROJECT_DIR and get the shared scripts from here.
SHARED_SCRIPTS_DIR = os.path.join(PROJECT_DIR, "platform", "scripts", "build")
for _dir in (SHARED_SCRIPTS_DIR, os.path.dirname(os.path.abspath(__file__))):
    if _dir not in sys.path:
        sys.path.insert(0, _dir)

import features  # noqa: E402

# Name of the isolated PlatformIO environment ~/pio-build/<name> of the build and test scripts (espPlatform contract
# §1 "Build environment", §11, since v0.17.1).
PIO_PRODUCT = "openclu"

# Feature table of the product (shared entries plus its own).
FEATURES = features.FEATURES

# --- Board specs (board_features.py) ---
# Directory of the board directories (board_spec.h, board.ini).
BOARDS_DIR = "src/bsp/boards"
# Macros of the build flags: board directory, module variant, env name for the firmware (defined by board_features.py).
BOARD_MACRO = "OPENCLU_BOARD"
VARIANT_MACRO = "OPENCLU_VARIANT"
ENV_MACRO = "OPENCLU_ENV"
# Macros only the project sources read (src/bsp/boards/board_select.h stops a library build that includes it with
# #error): allowed only in build_src_flags (check_targets.py).
SRC_ONLY_MACROS = (BOARD_MACRO, VARIANT_MACRO)
# Header of the product board types and of the stack plan.
TYPES_H = os.path.join("lib", "core", "board_spec", "src", "board_types.h")
MEMORY_H = os.path.join("lib", "core", "board_spec", "src", "board_memory.h")
# Enum whose enumerator closes a kVariant_<id> initializer and names its firmware class. None: the initializer names no
# class and every variant has the only class of its board.
VARIANT_CLASS_ENUM = "Firmware"
# Firmware classes, in the order of the bin/<class>/ directories (bin_layout.py).
FIRMWARE_CLASSES = ("full", "tfbus", "gatealarm")
# Boolean blocks of a class of a spec: struct name -> initializer name prefix
# (`inline constexpr <struct> <prefix>_<class>{<bools>};`, one per firmware class of the board).
BOOL_BLOCKS = {"Features": "kFeatures", "ModuleTypes": "kModuleTypes"}
# Boolean blocks beyond Features that give names of the feature table: struct name -> name prefix.
CLASS_FLAG_PREFIXES = {"ModuleTypes": features.MODULE_TYPES_PREFIX}
# TF-Bus facts of a board with a tfbus class: `inline constexpr TfbusSpec kTfbus{uart, tx, rx, de, {<bools>}};`, the
# struct and member that declare those booleans, and the prefix of their module types in the feature table. None: the
# product has no such block.
TFBUS_BLOCK = "kTfbus"
TFBUS_TYPES_STRUCT = "TfbusSpec"
TFBUS_TYPES_MEMBER = "module_types"
TFBUS_TYPES_PREFIX = features.TFBUS_TYPES_PREFIX
# Enum of the board RTC chips and the prefix of their names in the feature table. Prefix None: the specs name no chip.
RTC_CHIP_ENUM = "RtcChip"
RTC_CHIP_PREFIX = features.RTC_CHIP_PREFIX

# Spec blocks every board spec initializes in full (check_targets.py): struct -> (initializer, header, designated).
# Positional blocks are counted (an aggregate with fewer values compiles with the rest zero); designated blocks must
# name every field.  A name ending with "_" is per firmware class (one `<name><class>` block for every class of the
# board).
SPEC_BLOCKS = {
    "Limits": ("kLimits_", TYPES_H, False),
    "StackPlan": ("kStacks", MEMORY_H, True),
    "DisplayPlan": ("kDisplay", TYPES_H, True),
    "GateAlarmPlan": ("kGateAlarm", TYPES_H, True),
}
# Firmware classes that need PSRAM on their variant (check_targets.py; operator 2026-10-23; gatealarm runs the Lua
# engine, docs/gate-alarm/alarm.md 1.3).
PSRAM_CLASSES = ("full", "gatealarm")
# Firmware class with a name ending of its own and a kTfbus block (docs/tfbus-spec.md 1.3); None: the product has none.
TFBUS_CLASS = "tfbus"

# --- Source trees (check_targets.py, check_complexity.py) ---
# Trees of the project's C and C++ sources; among them the trees of libraries (<tree>/<area>/<library>/) and the trees
# of firmware sources, the include roots of the project (-I). Third-party code is left out of every source check.
SOURCE_ROOTS = ("src", "lib", "platform/src", "platform/lib")
LIB_ROOTS = ("lib", "platform/lib")
INCLUDE_ROOTS = ("src", "platform/src")
VENDOR_PREFIXES = ("lib/vendor/", "platform/lib/vendor/")
# Source filter items of the firmware sources outside src/ (board_features.py), after the default filter of PlatformIO.
EXTRA_SRC_FILTER = ("+<../platform/src/>",)
# Header of the display timing constants that come from the board spec (Z-874, audit A1-12).
BOARD_HEADER = "src/bsp/board.h"
# Directories of the board description, where a PSRAM or chip test belongs.
TARGET_DIRS = ("src/bsp/boards/", "lib/core/board_spec/", "platform/lib/core/board_base/")
# Files outside them allowed to test the PSRAM type or the chip, each with its reason: they read the fact itself and
# choose a code path from it, no size or limit.
TARGET_TEST_ALLOWED = {
    "src/core/board_status.cpp": "maps the run-time chip model to the spec's chip enum",
    "src/diag/selftest.cpp": "compares the PSRAM found with the variant's size",
    "src/diag/hwtest.cpp": "full hardware test: compares the PSRAM found with the variant's size (Z-1016)",
}
# Files allowed to name the PSRAM capability, each with its reason.
PSRAM_CAPS_ALLOWED = {
    "platform/src/core/psram.h": "the block and heap capabilities of the board (psram::kCaps, psram::kHeapCaps)",
    "platform/src/core/psram.cpp": "the PSRAM-first allocation and the PSRAM heap figures",
}
# Directories and files whose code runs only on internal stacks, each with the context it runs in.  The grenton,
# logcon, cluplug and cluio tasks have PSRAM stacks on a board with PSRAM, so their code is not here.
FLASH_MAP_ALLOWED = {
    "platform/src/web/": "httpd task (internal stack, .httpd_psram false on every board) and the server start",
    "platform/src/core/supervisor/ota.cpp": "image check at boot (setup) and confirmation in the app loop",
    "platform/src/core/supervisor/coredump.cpp": "core dump read at boot (setup) and erased from the httpd task",
    "src/diag/selftest.cpp": "self-test run from the ui task and the httpd task",
    "src/diag/hwtest.cpp": "full hardware test run in the app loop (loopTask, internal stack, Z-1016)",
    "src/assets/assets.cpp": "asset partition mapped in setup() and re-mapped after an upload by the httpd task",
}
# Files allowed to call the flash driver directly (esp_flash_*, spi_flash_*), each with the context it runs in: on a
# plain ESP32 such a call asserts on a PSRAM stack, only the esp_partition functions go through the flash I/O task
# (platform/docs/contract.md §32, Z-1014).
FLASH_DIRECT_ALLOWED = {
    "src/core/board_status.cpp": "flash sizes read once in setup() (loopTask, internal stack)",
    "src/diag/selftest.cpp": "self-test run from the ui task and the httpd task (internal stacks)",
    "src/diag/hwtest.cpp": "full hardware test run in the app loop (loopTask, internal stack, Z-1016)",
}
# Files allowed to call socket connect(), each with the context it runs in.
TCP_CONNECT_ALLOWED = {
    "src/net/connect_requests.cpp": "the net task (internal stack) runs the connects posted by other tasks",
}
# Files outside the board description allowed to name a board, each with its reason (data, no branch).
BOARD_NAME_ALLOWED = {
    "platform/lib/web/stream_scan/src/firmware_marker.h": "board id of the legacy image tail of images up to 0.2.34",
}

# --- Web page (embed_web.py, web_files.py, check_targets.py) ---
# Directories of the page files; a file's address is its path below its directory, and no path may be in two of them.
WEB_DIRS = ("platform/web", "web")
# Pages the tests of web_strip.py check, with the number of script elements of each.
WEB_STRIP_PAGES = {"index.html": 2}
# Samples the tests of bin_layout.py read: env -> firmware class; (board dir, module variant, class); a variant the
# board does not have.
LAYOUT_SAMPLES = {
    "envs": {"waveshare-s3-lcd43-n16r8": "full", "esp32s3-devkit-n16r8": "full", "kc868a8-n16r2": "full",
             "waveshare-s3-rs485can-n16r8-tfbus": "tfbus"},
    "boards": (("waveshare_s3_rs485can", "n16r8", "full"), ("waveshare_s3_rs485can", "n16r8_tfbus", "tfbus"),
               ("kc868_a8", "n16r2", "full")),
    "unknown_variant": ("kc868_a8", "n4"),
}
# Test env switch that adds a page directory (relative to web/) to the image, and the feature entry that follows it:
# none since the TF-Bus sniffer was removed (op. 2026-11-15, 0.16.0); the directory name is the shared default.
SNIFF_MACRO = None
SNIFF_ENTRY = None
SNIFF_WEB_DIR = "sniff"
# Page scripts embedded only with a board feature: path relative to web/ -> feature name (board_features flags).
# The screen preview script only with a display (Z-796); the WebSocket status push (platform js/push.js and its panel
# glue js/status_push.js) only with ws_push (operator 2026-11-02); the "Alarm" page only with gate_alarm; the
# "Powiadomienia" page (platform scripts and the openClu glue js/notify_help.js) only with notify.
WEB_FEATURE_FILES = {"js/mqtt.js": "mqtt", "js/modbus.js": "modbus", "js/screen.js": "display", "js/push.js": "ws_push",
                     "js/status_push.js": "ws_push", "js/gate_alarm.js": "gate_alarm",
                     "js/notify_texts.js": "notify", "js/notify_view.js": "notify", "js/notify_page.js": "notify",
                     "js/notify_help.js": "notify"}
# Scenario directories of the preview server (platform/scripts/web/web_preview.py).
PREVIEW_FIXTURES_DIR = "test/web/fixtures"
# Admin password the mock of the preview server accepts in a scenario with auth.enabled; no device has it.
PREVIEW_PASSWORD = "haslo1234"

# --- Build flags per source (json_os.py, stack_frame_check.py), project-relative paths ---
# JSON-only web sources built with -Os (Z-526); see json_os.py.
JSON_OS_SOURCES = frozenset(
    [
        "src/web/api_config.cpp",
        "src/web/api_expanders.cpp",
        "src/web/api_grenton.cpp",
        "platform/src/web/api_memory.cpp",
        "src/web/api_modbus.cpp",
        "src/web/api_mqtt.cpp",
        "src/web/api_onewire.cpp",
        "src/web/api_onewire_status.cpp",
        "src/web/api_plugins.cpp",
        "src/web/api_board.cpp",
        "src/web/plugin_json.cpp",
        "src/web/api_rs485.cpp",
        "src/web/api_status.cpp",
        "platform/src/web/api_system.cpp",
        "src/web/api_openclu_system.cpp",
        "src/web/product_hooks.cpp",
        "src/web/api_assets_json.cpp",
        "src/web/plugin_backup.cpp",
    ]
)
# Sources under these paths get the stack frame limit of stack_frame_check.py.
STACK_FRAME_CHECKED = re.compile(r"^(src/plugins/|lib/[a-z]+/[A-Za-z0-9_]+_model/)")

# --- Steps only this product has ---
# Memory variants of the SDK package and where the envs set them (build_sdk.sh, printed by this file):
# "<ini file>|<section>|<key>|<value>", checked before building.
SDK_VARIANT_SOURCES = (
    "platformio.ini|esp32_classic_base|board_build.arduino.memory_type|qio_qspi",
    "platformio.ini|esp32s3_base|board_build.arduino.memory_type|qio_opi",
)


def asset_builder():
    """The module that builds the asset image of a set (copy_bins.py, boards with an assets partition)."""
    import build_assets
    return build_assets


def preview_product():
    """The module with the product's routes and fixture tables of the preview server."""
    web_dir = os.path.join(PROJECT_DIR, "scripts", "dev")
    if web_dir not in sys.path:
        sys.path.insert(0, web_dir)
    import preview_routes
    return preview_routes


def extra_target_errors(root):
    """Errors of the target checks only this product has (check_targets.py): the generated pin tables of
    docs/targets.md match the board specs."""
    gen_dir = os.path.join(PROJECT_DIR, "scripts", "gen")
    if gen_dir not in sys.path:
        sys.path.insert(0, gen_dir)
    import board_docs
    return board_docs.stale_boards(root)


# --- Operator scripts (platform/scripts/flash/device_http.py) ---
# Login of flash.py --ota, ota_upload.py and coredump.py --ota: the shared session login (POST /api/login, cookie and
# X-Requested-With, platform web/auth.h, Z-915), the password from --password or OPENCLU_ADMIN_PASSWORD.
SCRIPT_AUTH = {"style": "session", "password_env": "OPENCLU_ADMIN_PASSWORD"}

# --- Version and coverage (version_info.py, diff_coverage.py) ---
# Everything that affects the content of the image: its latest change is the source time of the firmware.
SOURCE_DIRS = ("src", "lib", "include", "web", "scripts", "platform")
SOURCE_FILES = ("CHANGELOG.md", "platformio.ini", "platform/partitions/16mb_ota_assets.csv")
# Paths the changed-line coverage gate counts; a shared tree in platform/ has its own gate in its own project.
COVERAGE_PREFIXES = ("lib/",)

# --- Symbol check (check_symbols.py) ---
# Forbidden symbols of a linked image (check_symbols.py): (spec flag that must be off, what is left out, regex on the
# symbol or section name). Without `lua` no Lua symbol (also no C++ function with a lua_State parameter), without
# `display` no LVGL symbol, without `clu` (the tfbus class) no CLU emulation symbol.
SYMBOL_RULES = (
    ("lua", "Lua", re.compile(r"^(lua_|luaL_|luaopen_)|lua_State")),
    ("display", "LVGL", re.compile(r"^_?lv_")),
    # The CLU emulation (Features::clu, off in the tfbus class): no function, data, function-local static, vtable or
    # typeinfo of the grenton::, plugins::, modbus_model:: and onewire_model:: namespaces (Itanium mangling _ZN, _ZZN,
    # _ZTVN, _ZTIN, optionally const, with the namespace as the first name), and none of the CLU statics of always-built
    # files (web api_status.cpp s_grenton_last, app.cpp s_start).  Not CLU code: the broker session, the esp-mqtt client
    # and the notifier link of plugins/mqtt/ (plugins::mqtt::, ::mqtt_session::, ::notify_link::, plugins::mqtt_status),
    # which the tfbus image links for the notifier (operator 2026-11-25).  mqtt_model:: is not listed: mqtt_text
    # (settings, every image until 2026-10-23) is covered by the MQTT rule below.
    ("clu", "CLU emulation",
     re.compile(r"^_Z(N|ZN|TVN|TIN)K?\d+(grenton|plugins(?!(4mqtt|12mqtt_session|11mqtt_status|11notify_link)[^a-z_])"
                r"|modbus_model|onewire_model)"
                r"|s_grenton_last|3app12_GLOBAL__N_17s_startE")),
    # The MQTT plugin and its settings fields (Features::mqtt; settings_mqtt.cpp with mqtt_text): no symbol of the
    # mqtt_model:: namespace (operator 2026-10-23: the settings code of an absent feature is cut too), and none of the
    # broker URL parser net_broker:: of net_text, which the plugin and its settings call (Z-927).
    ("mqtt", "MQTT", re.compile(r"^_Z(N|ZN|TVN|TIN)K?\d+(mqtt_model|net_broker)")),
)
# Self-test fixtures of the rules (expected.txt, firmware.map, firmware.nm), and its rule cases on the names of that
# firmware.map: (spec flags, expected errors).
SYMBOL_FIXTURE_DIR = "test/scripts/check_symbols"
SYMBOL_RULE_CASES = (
    ({"lua": True, "display": True, "clu": True, "mqtt": True}, []),
    ({"lua": False, "display": True, "clu": True, "mqtt": True},
     ["5 Lua symbol(s) linked without the lua feature: _ZN3clu4bindEP9lua_State, luaL_checkinteger, lua_pushnil, "
      "lua_settop, luaopen_base"]),
    ({"lua": True, "display": False, "clu": True, "mqtt": True},
     ["2 LVGL symbol(s) linked without the display feature: _lv_area_intersect, lv_obj_create"]),
    # The tfbus class: no Lua and no CLU emulation.
    ({"lua": False, "display": True, "clu": False, "mqtt": False},
     ["5 Lua symbol(s) linked without the lua feature: _ZN3clu4bindEP9lua_State, luaL_checkinteger, lua_pushnil, "
      "lua_settop, luaopen_base",
      "6 CLU emulation symbol(s) linked without the clu feature: _ZN3app12_GLOBAL__N_17s_startE, "
      "_ZN3web12_GLOBAL__N_114s_grenton_lastE, _ZN7grenton5startEv, _ZNK7plugins8Registry4findEv, "
      "_ZTVN13modbus_model6ClientE, _ZZN13onewire_model4scanEvE5count",
      "2 MQTT symbol(s) linked without the mqtt feature: _ZN10mqtt_model12prefix_validEPKcj, "
     "_ZN10net_broker16parse_broker_urlEPKcRNS_9BrokerUrlE"]),
)

# Per-library coverage baseline for coverage.sh --ratchet (espPlatform 0.9.29, contract X-01); raised only by
# --ratchet-update after a coverage batch, never lowered.
COVERAGE_BASELINE = "test/native/coverage_baseline.json"


if __name__ == "__main__":
    # The only command line use: the SDK variant sources for build_sdk.sh, one per line.
    print("\n".join(SDK_VARIANT_SOURCES))
