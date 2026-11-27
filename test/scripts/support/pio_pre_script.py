#!/usr/bin/env python3
# Runner of a PlatformIO (SCons) pre script outside PlatformIO, for the script self-tests in test/scripts/: it
# provides `Import` in the script's globals and a fake `env` with subst("$NAME"), get(name) and Exit(code), runs the
# script and exits with the code the script passed to env.Exit (0 when it returned normally).
# Usage: python3 test/scripts/support/pio_pre_script.py <script.py> [NAME=VALUE ...]
#   NAME=VALUE pairs are the construction variables the script reads (PROJECT_DIR, PIOENV, PIOPLATFORM, ...).
# Exit codes: the script's env.Exit code, 0 without one, 2 usage error.

import runpy
import sys


class FakeEnv:
    """The parts of the SCons environment the pre scripts use; values come from the command line."""

    def __init__(self, values):
        self.values = values

    def subst(self, text):
        """Value of "$NAME" (empty when not given); other text is returned unchanged."""
        if text.startswith("$"):
            return self.values.get(text[1:], "")
        return text

    def get(self, name, default=None):
        """Value of construction variable `name`, or `default`."""
        return self.values.get(name, default)

    def Exit(self, code):  # noqa: N802 – the SCons method name
        """Stops the script with exit code `code`, like SCons ends the build."""
        raise SystemExit(code)


def main(argv):
    """Runs the script named in `argv` with the fake environment; returns the exit code."""
    if not argv or not argv[0].endswith(".py") or any("=" not in a for a in argv[1:]):
        print("usage: pio_pre_script.py <script.py> [NAME=VALUE ...]", file=sys.stderr)
        return 2
    env = FakeEnv(dict(a.split("=", 1) for a in argv[1:]))
    # Import is given to the script's globals only, not as a builtin: shared modules it imports test for a builtin
    # Import to decide whether they run as a SCons script themselves.
    try:
        runpy.run_path(argv[0], init_globals={"env": env, "Import": lambda *_names: None},
                       run_name="__pio_pre_script__")
    except SystemExit as exc:
        return exc.code if isinstance(exc.code, int) else 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
