#!/usr/bin/env python3
# State of the shared tree platform/ (a git submodule of espPlatform, Z-927): the checks of check_platform.py, the first
# pre script of a build; tested by scripts/build/test_platform_state.py. Python stdlib only and no import of a platform
# script at load, because it must work when platform/ is empty.
#
# Rules: an empty or uninitialized platform/ stops every build (git itself reports it as clean); a firmware build
# refuses any change inside platform/, also untracked files, because such a file can enter the image without a trace.
# Runs in the build's own process, no threads.

import os
import subprocess

PLATFORM_DIR = "platform"
# A file every checkout of the tree holds; its absence means an empty directory.
MARKER_FILE = "platformio_common.ini"
INIT_HINT = "run: git submodule update --init"
# Bounds of one git call, as bin_layout.source_commit.
_GIT_TIMEOUT_S = 30

class PlatformError(Exception):
    """git failed on platform/, so its state is unknown (message names the cause)."""


def empty_problem(root):
    """Message when platform/ under project `root` has no checkout of the submodule; None when it has one."""
    path = os.path.join(root, PLATFORM_DIR)
    if os.path.exists(os.path.join(path, ".git")) and os.path.isfile(os.path.join(path, MARKER_FILE)):
        return None
    return "%s/ is empty or not initialized; %s" % (PLATFORM_DIR, INIT_HINT)


def _git(root, *args):
    """Stdout of git run inside platform/ under `root`; raises PlatformError when git is missing or fails."""
    try:
        return subprocess.run(["git", "-C", os.path.join(root, PLATFORM_DIR), *args], capture_output=True, text=True,
                              stdin=subprocess.DEVNULL, timeout=_GIT_TIMEOUT_S, check=True).stdout
    except subprocess.CalledProcessError as exc:
        raise PlatformError("git failed on %s/: %s (a foreign owner needs safe.directory for it)"
                            % (PLATFORM_DIR, exc.stderr.strip())) from None
    except (OSError, subprocess.SubprocessError) as exc:
        raise PlatformError("git unavailable on %s/: %s" % (PLATFORM_DIR, exc)) from None


def dirty_problem(root):
    """Message listing the changes inside platform/ under `root` (ignored build output left out); None when it is
    clean; raises PlatformError."""
    status = _git(root, "status", "--porcelain").strip()
    if not status:
        return None
    return "%s/ has changes, it is read-only here (change the working copy of espPlatform):\n%s" % (PLATFORM_DIR, status)
