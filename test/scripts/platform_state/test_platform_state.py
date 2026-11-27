# Unit tests of scripts/build/platform_state.py (stdlib unittest) on scratch git repositories; no network.
# Run: python3 test/scripts/platform_state/test_platform_state.py
"""Tests of the checks of the shared tree platform/."""

import os
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.normpath(
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "scripts", "build"))
sys.path.insert(0, HERE)
import platform_state  # noqa: E402


def _git(path, *args):
    """Runs git in `path` with a fixed identity; returns its stdout."""
    return subprocess.run(["git", "-C", path, "-c", "user.name=t", "-c", "user.email=t@t", *args], check=True,
                          stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=30).stdout


class PlatformTree(unittest.TestCase):
    """A project directory whose platform/ is a one-commit repository."""

    def setUp(self):
        """Creates the tree; removed by a cleanup."""
        self.root = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.root)
        self.platform = os.path.join(self.root, "platform")
        os.makedirs(self.platform)
        _git(self.platform, "init", "-q")
        self.write(platform_state.MARKER_FILE, "[platform_common]\n")
        self.write(".gitignore", "/bin/\n")
        _git(self.platform, "add", "-A")
        _git(self.platform, "commit", "-q", "-m", "init")

    def write(self, name, text):
        """Writes `text` to file `name` of platform/, creating its directory."""
        path = os.path.join(self.platform, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)


class EmptyTests(PlatformTree):
    """empty_problem: git reports an empty directory as clean, so this check has to."""

    EMPTY = "platform/ is empty or not initialized; run: git submodule update --init"

    def test_checkout_passes(self):
        """A checkout has no problem."""
        self.assertIsNone(platform_state.empty_problem(self.root))

    def test_missing_directory(self):
        """No directory at all."""
        shutil.rmtree(self.platform)
        self.assertEqual(platform_state.empty_problem(self.root), self.EMPTY)

    def test_empty_directory(self):
        """The directory a fresh clone or worktree leaves."""
        shutil.rmtree(self.platform)
        os.makedirs(self.platform)
        self.assertEqual(platform_state.empty_problem(self.root), self.EMPTY)

    def test_files_without_git(self):
        """A copy of the files without the submodule's .git is not a checkout."""
        shutil.rmtree(os.path.join(self.platform, ".git"))
        self.assertEqual(platform_state.empty_problem(self.root), self.EMPTY)

    def test_git_without_files(self):
        """A .git without the marker file is not a checkout."""
        os.remove(os.path.join(self.platform, platform_state.MARKER_FILE))
        self.assertEqual(platform_state.empty_problem(self.root), self.EMPTY)


class DirtyTests(PlatformTree):
    """dirty_problem."""

    def test_clean(self):
        """A fresh checkout is clean."""
        self.assertIsNone(platform_state.dirty_problem(self.root))

    def test_modified_tracked(self):
        """A modified file is named."""
        self.write(platform_state.MARKER_FILE, "changed\n")
        self.assertEqual(platform_state.dirty_problem(self.root),
                         "platform/ has changes, it is read-only here (change the working copy of espPlatform):\n"
                         "M platformio_common.ini")

    def test_untracked(self):
        """An untracked file counts: a new source would be compiled into the image."""
        self.write("src/new.cpp", "\n")
        self.assertIn("?? src/", platform_state.dirty_problem(self.root))

    def test_ignored_output(self):
        """Ignored build output does not count."""
        self.write("bin/x", "\n")
        self.assertIsNone(platform_state.dirty_problem(self.root))

    def test_git_failure(self):
        """A broken repository is an error, never a clean state."""
        shutil.rmtree(os.path.join(self.platform, ".git"))
        with open(os.path.join(self.platform, ".git"), "w", encoding="utf-8") as f:
            f.write("gitdir: /nonexistent\n")
        with self.assertRaises(platform_state.PlatformError):
            platform_state.dirty_problem(self.root)


if __name__ == "__main__":
    unittest.main()
