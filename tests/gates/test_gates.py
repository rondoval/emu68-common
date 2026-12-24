# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
"""The code gates (emu68test/gates.py) on the harness's own C, the kv and logic libraries and LogicSelf, and on the
suite's logic programs; and the check for addresses in the source on all of the component."""
import subprocess
import sys
from pathlib import Path

import pytest

from emu68test.gates import Gates

pytestmark = pytest.mark.gates

COMPONENT = Path(__file__).resolve().parents[2]
TESTING = COMPONENT / "testing"
GATES = Gates(root=COMPONENT,
              sources=sorted([*TESTING.glob("src/*.c"), *TESTING.glob("selftest/*.c"),
                              *(COMPONENT / "tests" / "logic").glob("*.c"),
                              *TESTING.glob("include/emu68test/*.h")]),
              allow_list=COMPONENT / "tests" / "complexity-allow.txt")


def test_every_function_of_the_harness_has_its_kernel_doc():
    assert GATES.kerneldoc_findings() == []


def test_every_function_of_the_harness_stays_within_the_complexity_limit():
    assert GATES.complexity_findings() == []


def test_no_peripheral_address_is_written_into_the_source():
    script = COMPONENT / "scripts" / "address-literal-check.py"
    done = subprocess.run([sys.executable, "-I", str(script), str(COMPONENT)], capture_output=True, text=True)
    assert done.returncode == 0, done.stderr
