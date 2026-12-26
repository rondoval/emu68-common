# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
"""check-installed.sh: an install tree that is behind the sources is named, file by file."""
import shutil
import subprocess
from pathlib import Path

import pytest

COMMON = Path(__file__).resolve().parents[2]
CHECK = COMMON / "testing" / "check-installed.sh"


@pytest.fixture
def installed(tmp_path) -> Path:
    """What testing/CMakeLists.txt installs, copied from the sources."""
    where = tmp_path / "emu68-testing"
    shutil.copytree(COMMON / "testing" / "emu68test", where / "emu68test", ignore=shutil.ignore_patterns("__pycache__"))
    shutil.copytree(COMMON / "tests" / "trees", where / "trees", ignore=shutil.ignore_patterns("*.py", "__pycache__"))
    shutil.copy(COMMON / "testing" / "requirements.txt", where)
    return where


def check(*args) -> tuple[int, str]:
    done = subprocess.run(["sh", str(CHECK), *map(str, args)], capture_output=True, text=True)
    return done.returncode, done.stderr


def test_a_current_install_tree_passes_without_a_word(installed):
    assert check(installed) == (0, "")


@pytest.mark.parametrize("name", ["trees/cm4-guest.dts", "emu68test/devices.py", "requirements.txt"])
def test_a_changed_file_is_named(installed, name):
    with (installed / name).open("a") as file:
        file.write("\n")
    status, said = check(installed)
    assert status == 10
    assert [line.strip() for line in said.splitlines() if line.startswith("    ")] == [name]
    assert "scripts/docker-build.sh" in said


@pytest.mark.parametrize("name", ["trees/pi5-guest.dts", "emu68test/devices.py", "requirements.txt"])
def test_a_missing_file_is_named(installed, name):
    (installed / name).unlink()
    status, said = check(installed)
    assert (status, name in said) == (10, True)


def test_a_file_whose_source_is_gone_does_not_count(installed):
    (installed / "trees" / "gone.dts").write_text("/dts-v1/;\n")
    assert check(installed) == (0, "")


def test_the_message_names_the_build_command_given(installed):
    (installed / "requirements.txt").unlink()
    assert "Build first (./build.sh)." in check(installed, "./build.sh")[1]


def test_without_the_folder_it_is_a_usage_error():
    assert check()[0] == 20
