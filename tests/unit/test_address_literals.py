# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
"""The check for peripheral addresses in the source (scripts/address-literal-check.py), on components made up here."""
import subprocess
import sys
from pathlib import Path

import pytest

pytestmark = pytest.mark.unit

SCRIPT = Path(__file__).resolve().parents[2] / "scripts" / "address-literal-check.py"
TIMER = "#define TIMER 0xF2003004\n"


def checked(root: Path, files: dict[str, str]) -> subprocess.CompletedProcess:
    """The check over a component "driver" with these files."""
    for name, text in files.items():
        path = root / "driver" / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
    return subprocess.run([sys.executable, "-I", str(SCRIPT), str(root / "driver")], capture_output=True, text=True)


def found(done: subprocess.CompletedProcess) -> list[str]:
    """The findings it printed."""
    return [line.strip() for line in done.stderr.splitlines() if line.startswith("  ")]


@pytest.mark.parametrize("text, finding", [
    (TIMER, "driver/src/x.c:1: 0xF2003004"),
    ("/* two\n * lines */\nint *port = (int *)0xdeadbeefUL;\n", "driver/src/x.c:3: 0xDEADBEEF"),
    ("char quote = '\"'; int a = 0X80000000u;\n", "driver/src/x.c:1: 0x80000000"),
    ('char *text = "a \\" quote"; long long b = 0x1000110000ULL;\n', "driver/src/x.c:1: 0x1000110000"),
], ids=["a macro", "behind a comment", "behind a quote as a character", "a 40-bit address"])
def test_an_address_in_the_source_is_found(tmp_path, text, finding):
    done = checked(tmp_path, {"src/x.c": text})
    assert done.returncode != 0 and found(done) == [finding]


@pytest.mark.parametrize("text", [
    "// at 0xF2003004\n/* and\n * 0xF2003004 */\n",
    'char *text = "0xF2003004";\n',
    "int a = 0x7FFFFFFF, b = 0xffffffffu; long long c = 0xFFFFFFFFFFFFFFFFULL;\n",
], ids=["comments", "a string", "too small, and all-ones"])
def test_what_is_no_address_passes(tmp_path, text):
    assert checked(tmp_path, {"src/x.c": text}).returncode == 0


@pytest.mark.parametrize("name", ["include/x.h", "src/x.S"])
def test_headers_and_assembler_sources_are_read_too(tmp_path, name):
    assert found(checked(tmp_path, {name: TIMER})) == [f"driver/{name}:1: 0xF2003004"]


@pytest.mark.parametrize("name", ["test/x.c", "tests/logic/x.c", "build-off/x.c", ".venv/x.h"])
def test_tests_builds_and_hidden_drawers_are_left_out(tmp_path, name):
    assert checked(tmp_path, {name: TIMER}).returncode == 0


def test_a_listed_number_passes_in_its_file_alone(tmp_path):
    done = checked(tmp_path, {"address-literals.txt": "# a comment\n\nsrc/x.c 0xf2003004 a mask\n",
                              "src/x.c": TIMER + TIMER, "src/y.c": TIMER})
    assert found(done) == ["driver/src/y.c:1: 0xF2003004"]


def test_a_listed_directory_is_not_looked_at(tmp_path):
    done = checked(tmp_path, {"address-literals.txt": "theirs/ * another project's\n", "theirs/deep/x.c": TIMER,
                              "theirsnot/x.c": TIMER})
    assert found(done) == ["driver/theirsnot/x.c:1: 0xF2003004"]


@pytest.mark.parametrize("entry, finding", [
    ("src/x.c 0xF2003004 a mask", "driver/address-literals.txt:1: src/x.c has no 0xF2003004 any more"),
    ("src/gone.c 0xF2003004 a mask", "driver/address-literals.txt:1: src/gone.c has no 0xF2003004 any more"),
    ("gone/ * another project's", "driver/address-literals.txt:1: there is no gone/"),
])
def test_an_entry_that_covers_nothing_fails(tmp_path, entry, finding):
    assert found(checked(tmp_path, {"address-literals.txt": entry + "\n", "src/x.c": "int a;\n"})) == [finding]


@pytest.mark.parametrize("entry", ["src/x.c 0xF2003004", "src/x.c F2003004 a mask", "src/x.c * a mask"])
def test_an_entry_without_a_reason_or_a_number_is_refused(tmp_path, entry):
    done = checked(tmp_path, {"address-literals.txt": entry + "\n", "src/x.c": TIMER})
    assert done.returncode != 0 and "address-literals.txt:1: not" in done.stderr


def test_a_component_that_is_not_there_is_refused(tmp_path):
    done = subprocess.run([sys.executable, "-I", str(SCRIPT), str(tmp_path / "gone")], capture_output=True, text=True)
    assert done.returncode != 0 and "there is no" in done.stderr
