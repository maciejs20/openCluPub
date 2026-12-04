# Unit tests of the split of the build scripts into shared logic and product data (stdlib unittest): project_paths.py,
# features_base.py, the product names of board_features.py, the symbol rules of check_symbols.py, the source trees of
# check_targets.py and the coverage paths of diff_coverage.py, each read from project_config.py.
# Run: python3 -m unittest test/scripts/project_config/test_project_config.py
"""Tests of the product data the shared build scripts read from project_config."""

import os
import re
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

HERE = os.path.normpath(
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "scripts", "build"))
sys.path.insert(0, HERE)
import project_config  # noqa: E402 (names the shared scripts)
sys.path.insert(0, os.path.join(os.path.dirname(project_config.SHARED_SCRIPTS_DIR), "test"))
import board_features  # noqa: E402
import check_symbols  # noqa: E402
import check_targets  # noqa: E402
import diff_coverage  # noqa: E402
import features  # noqa: E402
import features_base  # noqa: E402
import project_paths  # noqa: E402

ROOT = project_paths.PROJECT_DIR
# Names of the shared feature entries (espPlatform plan 4.5; eth_spi is the W5500 driver entry; startup_portal is the
# registration switch of espPlatform 0.16.0, CHANGELOG "### Changed").
BASE_NAMES = {"wifi", "ethernet", "eth_rmii", "eth_spi", "usb_console", "startup_portal"}
# The one build switch of the shared table (espPlatform 0.16.0; CLAUDE.md §2: the only code-switching build flag).
STARTUP_PORTAL_SWITCH = "build.PLATFORM_STARTUP_PORTAL"
# Source trees of a project with a shared tree in platform/.
BOTH_TREES = dict(SOURCE_ROOTS=("src", "lib", "platform/src", "platform/lib"), LIB_ROOTS=("lib", "platform/lib"),
                  INCLUDE_ROOTS=("src", "platform/src"), VENDOR_PREFIXES=("lib/vendor/", "platform/lib/vendor/"))
# Empty allow-lists: a temporary tree has none of the product's allowed files.
NO_ALLOWED = dict(TARGET_TEST_ALLOWED={}, PSRAM_CAPS_ALLOWED={}, FLASH_MAP_ALLOWED={}, TCP_CONNECT_ALLOWED={},
                  BOARD_NAME_ALLOWED={})


def write_tree(root, files):
    """Writes `files` (dict path relative to `root` -> text) below `root`."""
    for rel, text in files.items():
        path = os.path.join(root, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)


class TempTree(unittest.TestCase):
    """A temporary project directory for each test."""

    def setUp(self):
        """Creates the directory."""
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name

    def tearDown(self):
        """Removes the directory."""
        self.tmp.cleanup()


class ProjectDirTests(TempTree):
    """find_project_dir: from the script file upward, the variable first."""

    def test_script_in_project_tree(self):
        """A script in <project>/scripts/build finds <project>."""
        write_tree(self.root, {"scripts/build/project_config.py": ""})
        start = os.path.join(self.root, "scripts", "build")
        self.assertEqual(project_paths.find_project_dir(start, {}), self.root)

    def test_script_in_shared_tree(self):
        """A script in <project>/platform/scripts/build finds <project>, not platform/."""
        write_tree(self.root, {"scripts/build/project_config.py": "", "platform/scripts/build/x.py": ""})
        start = os.path.join(self.root, "platform", "scripts", "build")
        self.assertEqual(project_paths.find_project_dir(start, {}), self.root)

    def test_variable_wins(self):
        """PROJECT_DIR names the project even when another one is found upward."""
        write_tree(self.root, {"scripts/build/project_config.py": ""})
        start = os.path.join(self.root, "scripts", "build")
        self.assertEqual(project_paths.find_project_dir(start, {"PROJECT_DIR": "/other"}), "/other")

    def test_no_project(self):
        """No marker upward and no variable: None."""
        self.assertIsNone(project_paths.find_project_dir(self.root, {}))

    def test_command_line_prints_project(self):
        """The command line used by build_all.sh prints exactly the project directory."""
        env = {k: v for k, v in os.environ.items() if k != "PROJECT_DIR"}
        out = subprocess.run([sys.executable, os.path.join(project_config.SHARED_SCRIPTS_DIR, "project_paths.py")],
                             capture_output=True, text=True,
                             timeout=30, check=True, env=env, stdin=subprocess.DEVNULL, cwd=self.root).stdout
        self.assertEqual(out, ROOT + "\n")


class FeatureTableTests(unittest.TestCase):
    """The table is the shared entries plus the product's."""

    def test_base_entries(self):
        """features_base holds exactly the shared entries."""
        self.assertEqual(set(features_base.BASE_FEATURES), BASE_NAMES)

    def test_product_table_contains_base_unchanged(self):
        """Every shared entry reaches the product table as the same object."""
        for name in BASE_NAMES:
            self.assertIs(project_config.FEATURES[name], features_base.BASE_FEATURES[name])

    def test_base_entries_name_only_base_features(self):
        """A shared entry depends only on Features fields and the startupPortal build switch, no product name."""
        for name, entry in features_base.BASE_FEATURES.items():
            dotted = [n for n in features_base.names(entry) if "." in n]
            expected = [STARTUP_PORTAL_SWITCH] if name == "startup_portal" else []
            self.assertEqual(dotted, expected, name)

    def test_excluded_reads_the_given_table(self):
        """excluded takes the table: a one-entry table gives only that entry's items."""
        table = {"f": {"requires": ["f"], "dirs": ["src/f/"], "libs": ["libf"], "planned": set()}}
        self.assertEqual(features_base.excluded({"f": False}, table), (["src/f/"], ["libf"]))
        self.assertEqual(features_base.excluded({"f": True}, table), ([], []))

    def test_build_flag_macros_reads_the_given_table(self):
        """The macros come from the given table; openClu's table has the shared startupPortal switch (espPlatform
        0.16.0) and the experimental build switch of RS485/Modbus (op. 2026-11-27, Z-991)."""
        table = {"a": {"requires": ["build.B_MACRO", "x"], "requires_off": ["build.A_MACRO"]}}
        self.assertEqual(features_base.build_flag_macros(table), ["A_MACRO", "B_MACRO"])
        self.assertEqual(features_base.build_flag_macros(features.FEATURES),
                         ["OPENCLU_EXPERIMENTAL_BUILD", "PLATFORM_STARTUP_PORTAL"])

    def test_rs485_modbus_sources_only_in_experimental_build(self):
        """A board with rs485 and modbus builds the RS485/Modbus sources only with the experimental switch; its
        libraries follow the board alone (lib_ignore is fixed per env), op. 2026-11-27 (Z-991)."""
        board = {"rs485": True, "modbus": True}
        entry = features.FEATURES["rs485_modbus"]
        libs = features.FEATURES["rs485_modbus_libs"]
        self.assertFalse(features_base.active(entry, dict(board, **{"build.OPENCLU_EXPERIMENTAL_BUILD": False})))
        self.assertTrue(features_base.active(entry, dict(board, **{"build.OPENCLU_EXPERIMENTAL_BUILD": True})))
        self.assertTrue(features_base.active(libs, dict(board, **{"build.OPENCLU_EXPERIMENTAL_BUILD": False})))
        self.assertFalse(features_base.active(libs, {"rs485": False, "modbus": True}))


class SourceFilterTests(unittest.TestCase):
    """src_filter_entry: filter paths are relative to src/."""

    def test_project_directory(self):
        """A directory of src/."""
        self.assertEqual(board_features.src_filter_entry("src/ui/"), "-<ui/>")

    def test_project_file(self):
        """A file of src/."""
        self.assertEqual(board_features.src_filter_entry("src/web/api_screen.cpp"), "-<web/api_screen.cpp>")

    def test_platform_directory(self):
        """A directory of the shared tree stays reachable from src/."""
        self.assertEqual(board_features.src_filter_entry("platform/src/net/link/"), "-<../platform/src/net/link/>")

    def test_platform_file(self):
        """A file of the shared tree."""
        self.assertEqual(board_features.src_filter_entry("platform/src/net/link/wifi_sta.cpp"),
                         "-<../platform/src/net/link/wifi_sta.cpp>")


_SPEC_ONE_CLASS = """
inline constexpr Features kFeatures_full{true};
inline constexpr Variant kVariant_n4{"n4", 4u << 20, 0, PsramType::None, true, 7};
"""
_SPEC_WITH_ENUM = """
inline constexpr Variant kVariant_n4{"n4", 4u << 20, 0, PsramType::None, false, 7, Build::Small};
"""
_TYPES_H = """
struct Spec { uint8_t a; struct { bool one, two; } flags; };
enum class Clock { None, Abc };
"""


class ProductNameTests(TempTree):
    """The parsers read the openClu-specific names from project_config."""

    def _spec(self, text):
        """Writes `text` as the spec of board "b" and types.h."""
        write_tree(self.root, {"src/bsp/boards/b/board_spec.h": text, "types.h": _TYPES_H})

    def test_variant_class_from_other_enum(self):
        """The class enum is a config name."""
        self._spec(_SPEC_WITH_ENUM)
        with mock.patch.object(project_config, "VARIANT_CLASS_ENUM", "Build"):
            self.assertEqual(board_features.parse_variants(self.root, "b"),
                             {"n4": {"flash_bytes": 4 << 20, "psram_bytes": 0, "ota": False, "firmware": "small"}})

    def test_variant_without_class_has_the_only_class(self):
        """Without a class enum a variant has the only class of its board."""
        self._spec(_SPEC_ONE_CLASS)
        with mock.patch.object(project_config, "VARIANT_CLASS_ENUM", None):
            self.assertEqual(board_features.parse_variants(self.root, "b"),
                             {"n4": {"flash_bytes": 4 << 20, "psram_bytes": 0, "ota": True, "firmware": "full"}})

    def test_panel_variant_unchanged(self):
        """openClu's real specs still give the class of their variants."""
        self.assertEqual(board_features.parse_variants(ROOT, "kc868_a8")["n16r2"]["firmware"], "full")

    def test_tfbus_names_from_config(self):
        """Struct and member of the nested boolean block are config names."""
        self._spec("")
        with mock.patch.multiple(project_config, TFBUS_TYPES_STRUCT="Spec", TFBUS_TYPES_MEMBER="flags"), \
                mock.patch.object(board_features, "TYPES_H", "types.h"):
            self.assertEqual(board_features.tfbus_type_fields(self.root), ["one", "two"])

    def test_no_tfbus_block(self):
        """A product without the block has no fields and no values, and reads no header."""
        self._spec("")
        with mock.patch.object(project_config, "TFBUS_BLOCK", None):
            self.assertEqual(board_features.tfbus_type_fields(self.root), [])
            self.assertEqual(board_features.parse_tfbus_types(self.root, "b"), {})

    def test_rtc_enum_from_config(self):
        """The chip enum is a config name."""
        self._spec("x = Clock::Abc; // Clock::None\n")
        with mock.patch.object(project_config, "RTC_CHIP_ENUM", "Clock"):
            self.assertEqual(board_features.parse_rtc_chip(self.root, "b"), "Abc")

    def test_boards_dir_from_config(self):
        """The board directory is a config name."""
        with mock.patch.object(project_config, "BOARDS_DIR", "boards"):
            self.assertEqual(board_features.spec_path("/p", "b"), os.path.join("/p", "boards", "b", "board_spec.h"))


class ListEnvsTests(unittest.TestCase):
    """--list-envs, the source of build_all.sh."""

    def test_every_section_of_every_board_ini(self):
        """The output has exactly the [env:...] headers of the board.ini files of the project."""
        got = subprocess.run([sys.executable, os.path.join(project_config.SHARED_SCRIPTS_DIR, "board_features.py"),
                              "--list-envs"], text=True,
                             capture_output=True, timeout=30, check=True, stdin=subprocess.DEVNULL).stdout.split()
        want = []
        for path in board_features.Ini(ROOT).board_ini:
            with open(path, encoding="utf-8") as f:
                want += re.findall(r"^\[env:([^\]]+)\]$", f.read(), re.M)
        self.assertEqual(got, want)


class SymbolRuleTests(unittest.TestCase):
    """check_symbols takes its rules from the product."""

    def test_rules_from_config(self):
        """A product's own rule is applied, and only it."""
        rules = (("x", "X part", re.compile(r"^x_")),)
        with mock.patch.object(project_config, "SYMBOL_RULES", rules):
            self.assertEqual(check_symbols.violations({"x": False, "lua": False}, {"x_a", "lua_settop"}),
                             ["1 X part symbol(s) linked without the x feature: x_a"])

    def test_no_rules(self):
        """A product without rules has no violations."""
        with mock.patch.object(project_config, "SYMBOL_RULES", ()):
            self.assertEqual(check_symbols.violations({}, {"lua_settop"}), [])

    def test_self_test_runs_the_product_cases(self):
        """A product case that fails is reported by the self-test; without cases only the parsers run."""
        with mock.patch.object(project_config, "SYMBOL_RULE_CASES", (({}, ["wrong"]),)):
            self.assertEqual(len(check_symbols.self_test(project_paths.PROJECT_DIR)), 1)
        with mock.patch.object(project_config, "SYMBOL_RULE_CASES", ()):
            self.assertEqual(check_symbols.self_test(project_paths.PROJECT_DIR), [])


class ScanTreeTests(TempTree):
    """check_targets scans every tree of the config."""

    def setUp(self):
        """Patches the config to both trees and empty allow-lists; removed in tearDown."""
        super().setUp()
        patcher = mock.patch.multiple(project_config, **BOTH_TREES, **NO_ALLOWED)
        patcher.start()
        self.addCleanup(patcher.stop)

    def test_source_files_of_both_trees(self):
        """Sources of every tree, third-party and other files left out."""
        write_tree(self.root, {"src/a.cpp": "", "lib/x/l/b.h": "", "platform/src/c.cpp": "", "platform/lib/x/m/d.h": "",
                               "lib/vendor/v/e.h": "", "platform/lib/vendor/v/f.h": "", "src/g.txt": ""})
        got = [rel for _, rel in check_targets.source_files(self.root)]
        self.assertEqual(got, ["src/a.cpp", "lib/x/l/b.h", "platform/src/c.cpp", "platform/lib/x/m/d.h"])

    def test_target_test_in_shared_tree(self):
        """A chip test in the shared tree is reported with its path."""
        write_tree(self.root, {"platform/src/a.cpp": "x = Chip::Esp32S3;\n"})
        self.assertEqual(check_targets.check_target_tests(self.root),
                         ["platform/src/a.cpp:1: PSRAM or chip test outside the board description (G8): "
                          "x = Chip::Esp32S3;"])

    def test_psram_caps_in_shared_library(self):
        """The PSRAM capability in a library of the shared tree is reported."""
        write_tree(self.root, {"platform/lib/core/l/a.h": "int c = MALLOC_CAP_SPIRAM;\n"})
        self.assertEqual(len(check_targets.check_psram_caps(self.root)), 1)

    def test_flash_map_in_shared_tree(self):
        """A flash mapping call in the shared tree is reported."""
        write_tree(self.root, {"platform/src/a.cpp": "nvs_flash_init();\n"})
        self.assertEqual(len(check_targets.check_flash_map(self.root)), 1)

    def test_connect_only_in_firmware_trees(self):
        """connect() counts in both firmware trees, not in a library tree."""
        write_tree(self.root, {"platform/src/a.cpp": "connect(fd);\n", "src/b.cpp": "connect(fd);\n",
                               "platform/lib/x/l/c.cpp": "connect(fd);\n"})
        got = [e.split(":")[0] for e in check_targets.check_tcp_connect(self.root)]
        self.assertEqual(got, ["src/b.cpp", "platform/src/a.cpp"])

    def test_allowed_file_in_shared_tree(self):
        """An allow-list entry with a shared tree path allows it there; a stale entry is an error."""
        write_tree(self.root, {"platform/src/a.cpp": "connect(fd);\n"})
        with mock.patch.object(project_config, "TCP_CONNECT_ALLOWED", {"platform/src/a.cpp": "why"}):
            self.assertEqual(check_targets.check_tcp_connect(self.root), [])
        with mock.patch.object(project_config, "TCP_CONNECT_ALLOWED", {"platform/src/gone.cpp": "why"}):
            self.assertEqual(check_targets.check_tcp_connect(self.root),
                             ["TCP_CONNECT_ALLOWED: allowed entry platform/src/gone.cpp does not exist (remove it)",
                              "platform/src/a.cpp:1: connect() outside the net task (a PSRAM stack asserts in the lwIP "
                              "ISN hook, post it with net::request_connect, Z-878): connect(fd);"])

    def test_library_dirs_of_both_trees(self):
        """Libraries of both library trees."""
        write_tree(self.root, {"lib/a/one/x.h": "", "platform/lib/b/two/y.h": ""})
        self.assertEqual(check_targets.library_dirs(self.root),
                         {"one": os.path.join(self.root, "lib", "a", "one"),
                          "two": os.path.join(self.root, "platform", "lib", "b", "two")})

    def test_includes_across_trees(self):
        """An always-built file of one tree that includes a gated header of the other is reported, both ways."""
        write_tree(self.root, {"src/a.cpp": '#include "shared/x.h"\n', "platform/src/shared/x.h": "",
                               "platform/src/b.cpp": '#include "own/y.h"\n', "src/own/y.h": ""})
        table = {"f": {"requires": ["f"], "dirs": ["platform/src/shared/", "src/own/"], "libs": [], "planned": set()}}
        got = check_targets.check_includes(self.root, {}, [{"f": False}], table)
        self.assertEqual(got, ["src/a.cpp: includes shared/x.h, built only with +f (feature gated)",
                               "platform/src/b.cpp: includes own/y.h, built only with +f (feature gated)"])

    def test_product_without_chip_enum(self):
        """No chip prefix: the per-chip driver check has nothing to do and reads no header."""
        with mock.patch.object(project_config, "RTC_CHIP_PREFIX", None):
            self.assertEqual(check_targets.check_chip_drivers(self.root), [])


class AllowListTests(unittest.TestCase):
    """The product allow-lists keep openClu's entries."""

    def test_connect_list(self):
        """Z-878: only the net task executor."""
        self.assertEqual(list(project_config.TCP_CONNECT_ALLOWED), ["src/net/connect_requests.cpp"])

    def test_real_tree_is_clean(self):
        """The real tree passes the checks that read the lists."""
        self.assertEqual(check_targets.check_target_tests(ROOT) + check_targets.check_psram_caps(ROOT) +
                         check_targets.check_flash_map(ROOT) + check_targets.check_tcp_connect(ROOT) +
                         check_targets.check_board_names(ROOT), [])


class ProductStepTests(TempTree):
    """Checks that only some products have stay out of the way of a product without them (Z-927)."""

    def test_sniff_check_skipped_without_sniff_env(self):
        """openClu has no sniff macro (sniffer removed in 0.16.0): no sniff error and no read of the env list."""
        self.assertIsNone(project_config.SNIFF_MACRO)
        self.assertEqual(check_targets.check_sniff_envs(self.root, None), [])

    def test_sniff_check_reports_missing_entry(self):
        """A sniff macro without its feature entry is an error naming the entry."""
        with mock.patch.object(check_targets, "_SNIFF_MACRO", "TEST_SNIFF"), \
                mock.patch.object(project_config, "SNIFF_ENTRY", "absent"):
            self.assertEqual(check_targets.check_sniff_envs(self.root, None),
                             ["features.py: entry absent must require exactly build.TEST_SNIFF"])

    def _class_errors(self, cls, psram, env="x-n16r8"):
        """Errors of class_env_errors for one fake variant of class `cls` with `psram` bytes."""
        info = {"v": {"firmware": cls, "psram_bytes": psram}}
        with mock.patch.object(board_features, "parse_variants", return_value=info):
            return check_targets.class_env_errors(self.root, env, "b", "v")

    def test_class_without_tfbus_class(self):
        """No tfbus class: an env named -tfbus is no error of its class."""
        with mock.patch.object(project_config, "TFBUS_CLASS", None):
            self.assertEqual(self._class_errors("full", 8, "x-tfbus"), [])

    def test_class_tfbus_name_required(self):
        """With a tfbus class the name of a full env must not end with -tfbus."""
        self.assertEqual(self._class_errors("full", 8, "x-tfbus"),
                         ["x-tfbus: variant v is of class full, the env name ends with -tfbus[-ota|-test]"])

    def test_class_psram_listed(self):
        """A class of PSRAM_CLASSES on a variant without PSRAM is an error, another class is not."""
        self.assertEqual(self._class_errors("full", 0),
                         ["x-n16r8: a full image on a variant without PSRAM (operator 2026-10-23)"])
        with mock.patch.object(project_config, "TFBUS_CLASS", None):
            self.assertEqual(self._class_errors("tfbus", 0), [])

    def test_sdk_variant_sources_printed(self):
        """Run alone the file prints the SDK variant sources, one per line."""
        script = os.path.join(ROOT, "scripts", "build", "project_config.py")
        run = subprocess.run([sys.executable, "-I", script], stdin=subprocess.DEVNULL, capture_output=True, text=True,
                             timeout=30)
        self.assertEqual(run.stdout.splitlines(), list(project_config.SDK_VARIANT_SOURCES))

    def test_asset_builder(self):
        """The asset builder of this product has the entry point copy_bins.py calls."""
        self.assertTrue(callable(project_config.asset_builder().build))

    def test_net_broker_symbols_are_mqtt(self):
        """Without MQTT the broker URL parser of net_text is a forbidden symbol, a net_text function is not."""
        names = {"_ZN10net_broker16parse_broker_urlEPKcRNS_9BrokerUrlE", "_ZN8net_text9ipv4_textEjPcj"}
        flags = {"lua": True, "display": True, "clu": True, "mqtt": False}
        self.assertEqual(check_symbols.violations(flags, names),
                         ["1 MQTT symbol(s) linked without the mqtt feature: "
                          "_ZN10net_broker16parse_broker_urlEPKcRNS_9BrokerUrlE"])


class CoverageTests(unittest.TestCase):
    """diff_coverage counts the paths of the config."""

    def test_panel_counts_only_its_libraries(self):
        """lib/ counts; third-party code and a shared tree do not."""
        self.assertTrue(diff_coverage.is_counted("lib/core/x/src/a.cpp"))
        self.assertFalse(diff_coverage.is_counted("lib/vendor/x/a.cpp"))
        self.assertFalse(diff_coverage.is_counted("platform/lib/core/x/a.cpp"))

    def test_prefixes_from_config(self):
        """Another product's prefix counts."""
        with mock.patch.object(project_config, "COVERAGE_PREFIXES", ("platform/lib/",)):
            self.assertTrue(diff_coverage.is_counted("platform/lib/core/x/a.cpp"))
            self.assertFalse(diff_coverage.is_counted("lib/core/x/a.cpp"))

    def test_repository_is_the_project(self):
        """The gate judges the project of this run."""
        self.assertEqual(diff_coverage.kRepoRoot, project_paths.PROJECT_DIR)


if __name__ == "__main__":
    unittest.main()
