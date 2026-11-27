#!/usr/bin/env python3
# Self-test of scripts/build/stack_budget.py without a firmware build: the call graph reader on a small .ci fixture
# (frames, edges, indirect calls, chip and memory type), the byte expressions of the sources, the stop on a build
# directory without stack data (exit 1, exact message) and the usage error (exit 2).  The full budget needs a build
# with -fstack-usage and the Xtensa toolchain and is not run here.
# Run: python3 test/scripts/stack_budget/test_stack_budget.py (from the project root)

import os
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
SCRIPT = os.path.join(ROOT, "scripts", "build", "stack_budget.py")
FIXTURE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "fixtures", "build")
sys.path.insert(0, os.path.dirname(SCRIPT))
import stack_budget  # noqa: E402


def run(*args):
    """(exit code, stdout + stderr) of the script run from the project root."""
    res = subprocess.run([sys.executable, SCRIPT, *args], capture_output=True, text=True, cwd=ROOT)
    return res.returncode, res.stdout + res.stderr


class StackBudgetTest(unittest.TestCase):
    """Reader and command line cases; no state between tests."""

    def test_load_ci_reads_frames_edges_and_chip(self):
        """The fixture graph: two functions, the larger frame of a duplicate title, one edge, one indirect call."""
        nodes, globals_, locals_, chip, memtype = stack_budget.load_ci(FIXTURE)
        self.assertEqual(sorted(nodes), ["leaf", "src/a.cpp:helper", "task_main"])
        self.assertEqual((nodes["task_main"].frame, nodes["task_main"].qual), (96, "static"))
        self.assertEqual(nodes["leaf"].frame, 48)
        self.assertEqual(nodes["task_main"].raw, ["leaf", "src/a.cpp:helper"])
        self.assertEqual(nodes["src/a.cpp:helper"].indirect, 1)
        self.assertEqual(sorted(globals_), ["leaf", "task_main"])
        self.assertEqual(locals_, {"helper": ["src/a.cpp:helper"]})
        self.assertEqual((chip, memtype), ("esp32s3", "qio_opi"))

    def test_eval_bytes(self):
        """Constant byte expressions of the sources; anything else is refused."""
        self.assertEqual(stack_budget.eval_bytes("24u * 1024u"), 24576)
        self.assertEqual(stack_budget.eval_bytes("(9 + 1) * 1024"), 10240)
        with self.assertRaises(ValueError):
            stack_budget.eval_bytes("kTaskStack * 2")

    def test_build_dir_without_stack_data_stops(self):
        """An empty build directory: exit 1 with the build hint."""
        with tempfile.TemporaryDirectory() as empty:
            self.assertEqual(run("--env", "waveshare-s3-lcd43-n16r8", "--build-dir", empty), (
                1, "no .ci data in %s: build with PLATFORMIO_BUILD_FLAGS=\"-fstack-usage -fcallgraph-info=su\"\n"
                % empty))

    def test_missing_env_is_a_usage_error(self):
        """Without --env: exit 2 (argparse)."""
        self.assertEqual(run()[0], 2)


if __name__ == "__main__":
    unittest.main()
