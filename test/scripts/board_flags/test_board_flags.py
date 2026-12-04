# Unit tests of the board flag split (stdlib unittest): board_features.Ini.flags and project_flags join build_flags
# and build_src_flags of an env, and check_targets.src_only_errors refuses the source-only macros (OPENCLU_BOARD,
# OPENCLU_VARIANT) in build_flags. Ini cases read the real board.ini files of the project tree.
# Run: python3 -m unittest test/scripts/board_flags/test_board_flags.py
"""Tests of the build_flags / build_src_flags split."""

import os
import sys
import unittest
from unittest import mock

BUILD_SCRIPTS = os.path.normpath(
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "scripts", "build"))
sys.path.insert(0, BUILD_SCRIPTS)
import project_config  # noqa: E402 (names the shared scripts)
import board_features  # noqa: E402
import check_targets  # noqa: E402
import project_paths  # noqa: E402

ROOT = project_paths.PROJECT_DIR


class _FakeEnv:
    """SCons env stand-in: GetProjectOption from a dict of option lists."""

    def __init__(self, options):
        """Keeps the option dict."""
        self.options = options

    def GetProjectOption(self, name, default=None):  # noqa: N802 – SCons API name
        """Value of option `name`, `default` when absent."""
        return self.options.get(name, default)


class IniFlagsTests(unittest.TestCase):
    """Flags of a real env from the project ini files."""

    def setUp(self):
        """Reads the project ini files."""
        self.ini = board_features.Ini(ROOT)

    def tearDown(self):
        """Nothing to clean up."""

    def test_src_flags_joined(self):
        """kc868a8-n16r2: board and variant from build_src_flags, the channel bound from build_flags."""
        flags = self.ini.flags("kc868a8-n16r2")
        self.assertEqual(board_features.flag_value(flags, "OPENCLU_BOARD"), "kc868_a8")
        self.assertEqual(board_features.flag_value(flags, "OPENCLU_VARIANT"), "n16r2")
        self.assertEqual(board_features.flag_value(flags, "MQTT_MODEL_CHANNEL_CAP"), "16")

    def test_no_src_only_macro_global(self):
        """No env of the tree defines a source-only macro in build_flags."""
        for env_name in self.ini.env_board_dir:
            self.assertEqual(check_targets.src_only_errors(env_name, self.ini.get("env:" + env_name, "build_flags")),
                             [], env_name)


class ProjectFlagsTests(unittest.TestCase):
    """Flags of a build from the SCons env."""

    def test_order_and_join(self):
        """build_flags first, then build_src_flags."""
        env = _FakeEnv({"build_flags": ["-DA=1"], "build_src_flags": ["-DOPENCLU_BOARD=b", "-DOPENCLU_VARIANT=v"]})
        self.assertEqual(board_features.project_flags(env), ["-DA=1", "-DOPENCLU_BOARD=b", "-DOPENCLU_VARIANT=v"])

    def test_missing_options(self):
        """Missing options give an empty list."""
        self.assertEqual(board_features.project_flags(_FakeEnv({})), [])


class SrcOnlyErrorsTests(unittest.TestCase):
    """Refusal of source-only macros in build_flags."""

    def test_each_macro(self):
        """Every source-only macro in build_flags gives one exact error, in the table order."""
        got = check_targets.src_only_errors("e", "-DOPENCLU_VARIANT=v\n-DOPENCLU_BOARD=b")
        self.assertEqual(got, ["e: -DOPENCLU_BOARD in build_flags, it belongs in build_src_flags",
                               "e: -DOPENCLU_VARIANT in build_flags, it belongs in build_src_flags"])

    def test_library_flags_allowed(self):
        """Library bounds and longer macro names starting like a source-only one are not refused."""
        self.assertEqual(check_targets.src_only_errors("e", "-DMQTT_MODEL_CHANNEL_CAP=4 -DOPENCLU_BOARDX=1"), [])

    def test_empty(self):
        """Empty build_flags: no error."""
        self.assertEqual(check_targets.src_only_errors("e", ""), [])


class ProjectConfigTests(unittest.TestCase):
    """parse_flags takes the product's names from project_config."""

    def _prefixes(self):
        """Prefixes (text before a dot) of the names parse_flags gives for a real board spec."""
        flags = board_features.parse_flags(ROOT, "esp32s3_devkit", "-DOPENCLU_VARIANT=n16r8")
        return {name.split(".")[0] for name in flags if "." in name}

    def test_panel_config_gives_every_product_prefix(self):
        """openClu's config gives the module type, TF-Bus type and RTC chip names plus the shared startupPortal build
        switch (espPlatform 0.16.0; the TF-Bus sniffer's switch was removed in openClu 0.16.0)."""
        self.assertEqual(self._prefixes(), {"module_types", "tfbus_types", "rtc_chip", "build"})

    def test_product_without_blocks_gets_no_such_names(self):
        """A product without those blocks gets only the features and the shared build switch (espPlatform 0.16.0)."""
        with mock.patch.multiple(project_config, CLASS_FLAG_PREFIXES={}, TFBUS_TYPES_PREFIX=None,
                                  RTC_CHIP_PREFIX=None):
            self.assertEqual(self._prefixes(), {"build"})


if __name__ == "__main__":
    unittest.main()
