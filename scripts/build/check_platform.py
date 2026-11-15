# PlatformIO pre script, first of every env: stops a build whose shared tree platform/ cannot be trusted (Z-927). Rules
# and messages: platform_state.py. An empty platform/ stops with exit 2 in every env. A firmware env also stops with
# exit 1 on changes inside platform/ and when the version set already holds images of another openClu or platform commit
# (bin_layout.overwrite_problem, before the compile; copy_bins.py checks again). A native test env builds no version
# set.

import os
import sys

Import("env")  # noqa: F821 – provided by PlatformIO (SCons)

PROJECT_DIR = env.subst("$PROJECT_DIR")  # noqa: F821
sys.path.insert(0, os.path.join(PROJECT_DIR, "scripts", "build"))
import platform_state  # noqa: E402


def _stop(code, message):
    """Prints `message` and ends the build with exit code `code`."""
    sys.stderr.write("check_platform: %s\n" % message)
    env.Exit(code)  # noqa: F821


def _firmware_problem():
    """First reason a firmware build must not run; None when it may. Imports bin_layout here: it needs the tree."""
    import project_config  # noqa: F401 (puts the shared scripts on the path)
    import bin_layout
    problem = platform_state.dirty_problem(PROJECT_DIR)
    if problem is not None:
        return problem
    version = bin_layout.firmware_version(PROJECT_DIR)
    out_dir = os.path.join(bin_layout.env_root(PROJECT_DIR, env.subst("$PIOENV")), version)  # noqa: F821
    try:
        return bin_layout.overwrite_problem(out_dir, bin_layout.source_commit(PROJECT_DIR),
                                            bin_layout.platform_commit())
    except bin_layout.LayoutError as exc:
        raise platform_state.PlatformError(str(exc)) from None


def _check():
    """Runs the checks of this env and stops the build on the first failure."""
    empty = platform_state.empty_problem(PROJECT_DIR)
    if empty is not None:
        _stop(2, empty)
        return
    if env.get("PIOPLATFORM") == "native":  # noqa: F821
        return
    try:
        problem = _firmware_problem()
    except platform_state.PlatformError as exc:
        _stop(2, str(exc))
        return
    if problem is not None:
        _stop(1, problem)


_check()
