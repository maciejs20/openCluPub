#!/usr/bin/env python3
# Self-test of scripts/build/check_platform.py (PlatformIO pre script, run through
# test/scripts/support/pio_pre_script.py) on scratch projects: an empty platform/ stops every env with exit 2 and its
# exact message, a checked-out platform/ passes a native env, and a firmware env stops with exit 1 on an untracked file
# inside platform/.  The script has no command line, so there is no usage case.
# Run: python3 test/scripts/check_platform/test_check_platform.py (from the project root)

import os
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
SCRIPT = os.path.join(ROOT, "scripts", "build", "check_platform.py")
RUNNER = os.path.join(ROOT, "test", "scripts", "support", "pio_pre_script.py")
GIT_ENV = dict(os.environ, GIT_AUTHOR_NAME="t", GIT_AUTHOR_EMAIL="t@t", GIT_COMMITTER_NAME="t",
               GIT_COMMITTER_EMAIL="t@t")


def git(cwd, *args):
    """Runs git in `cwd` quietly; fails the test on an error."""
    subprocess.run(["git", "-C", cwd, *args], check=True, capture_output=True, env=GIT_ENV)


class CheckPlatformTest(unittest.TestCase):
    maxDiff = None
    """One scratch project per test: scripts/build of the real project linked in, its own platform/."""

    def setUp(self):
        """Fresh project with an empty platform/ directory."""
        self.tmp = tempfile.TemporaryDirectory()
        self.project = self.tmp.name
        os.makedirs(os.path.join(self.project, "scripts"))
        os.symlink(os.path.join(ROOT, "scripts", "build"), os.path.join(self.project, "scripts", "build"))
        self.platform = os.path.join(self.project, "platform")
        os.makedirs(self.platform)

    def tearDown(self):
        """Removes the scratch project."""
        self.tmp.cleanup()

    def init_platform(self):
        """Makes platform/ a clean checkout: a git repository with the marker file and a link to the real shared
        scripts (project_config imports them from platform/scripts/build) committed."""
        with open(os.path.join(self.platform, "platformio_common.ini"), "w", encoding="utf-8") as f:
            f.write("[common]\n")
        os.symlink(os.path.join(ROOT, "platform", "scripts"), os.path.join(self.platform, "scripts"))
        git(self.platform, "init", "-q")
        git(self.platform, "add", "platformio_common.ini", "scripts")
        git(self.platform, "commit", "-qm", "init")

    def run_env(self, platform_name, env_name="fw"):
        """(exit code, output) of the pre script for an env of platform `platform_name`."""
        res = subprocess.run([sys.executable, RUNNER, SCRIPT, "PROJECT_DIR=" + self.project,
                              "PIOENV=" + env_name, "PIOPLATFORM=" + platform_name],
                             capture_output=True, text=True)
        return res.returncode, res.stdout + res.stderr

    def test_empty_platform_stops_every_env(self):
        """Empty platform/: exit 2 with the init hint, also for a native env."""
        expected = (2, "check_platform: platform/ is empty or not initialized; run: git submodule update --init\n")
        self.assertEqual(self.run_env("native"), expected)
        self.assertEqual(self.run_env("espressif32"), expected)

    def test_checked_out_platform_passes_native(self):
        """A checkout of platform/: a native env passes without output."""
        self.init_platform()
        self.assertEqual(self.run_env("native"), (0, ""))

    def test_untracked_file_stops_firmware_env(self):
        """An untracked file inside platform/: a firmware env stops with exit 1 and lists it."""
        self.init_platform()
        with open(os.path.join(self.platform, "extra.txt"), "w", encoding="utf-8") as f:
            f.write("x\n")
        self.assertEqual(self.run_env("espressif32"), (1, "check_platform: platform/ has changes, it is read-only "
                                                          "here (change the working copy of espPlatform):\n"
                                                          "?? extra.txt\n"))


if __name__ == "__main__":
    unittest.main()
