# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
"""Logic programs (emu68test/vamos.py): vamos's command line, staleness from the compiler's depfiles, and
the step facts."""
import os
import subprocess
import sys
from pathlib import Path

import pytest

from emu68test import results, vamos

pytestmark = pytest.mark.unit

STEPS = """format=1
command=mcast
step.0.range.0.lower=01:00:5e:00:00:01
step.0.range.0.uses=2
step.0.range.1.lower=01:00:5e:00:00:05
step.0.slot.1=01:00:5e:00:00:02
step.0.slot.0=01:00:5e:00:00:01
step.0.slots=2
step.1.slots=0
steps=2
checks=0
checks_failed=0
PASS
"""


def test_the_command_line_names_volumes_assigns_and_the_program(tmp_path):
    program = vamos.Program(tmp_path / "LogicPrefs", tmp_path)
    command = program.command(["a=1"], {"genetenv": tmp_path}, {"ENV": "genetenv:"})
    assert command == ["vamos", "-q", "-C", "68040", "-m", str(vamos.RAM_KIB), "-V", f"genetenv:{tmp_path.resolve()}", "-a", "ENV:genetenv:",
                       "LogicPrefs", "a=1"]


def test_the_steps_come_apart_into_lists_and_groups():
    steps = vamos.Run(results.parse(STEPS, 0)).steps()
    assert len(steps) == 2
    assert vamos.listed(steps[0], "slot") == ["01:00:5e:00:00:01", "01:00:5e:00:00:02"]
    assert vamos.grouped(steps[0], "range") == [{"lower": "01:00:5e:00:00:01", "uses": "2"},
                                                {"lower": "01:00:5e:00:00:05"}]
    assert vamos.listed(steps[1], "slot") == [] and steps[1]["slots"] == "0"


def test_a_step_the_program_refused_is_a_harness_error():
    text = "format=1\ncommand=mcast\nfail=step 0: frob is not a step\nchecks=0\nchecks_failed=0\nFAIL\n"
    with pytest.raises(results.HarnessError, match="frob is not a step"):
        vamos.Run(results.parse(text, 10)).steps()


def test_the_depfiles_name_the_stack_files_and_leave_the_toolchain_out(tmp_path):
    depfile = tmp_path / "prefs.c.obj.d"
    depfile.write_text("obj: \\\n /work/components/x/prefs.c \\\n /opt/amiga/include/exec/types.h \\\n"
                       " /work/install/include/prefs.h\n")
    assert vamos.dependencies([depfile], tmp_path / "stack") == [tmp_path / "stack/components/x/prefs.c",
                                             tmp_path / "stack/install/include/prefs.h"]


def program_with_source(tmp_path) -> tuple[vamos.Program, object]:
    """A built program in tmp_path whose depfile names one source, older than the program."""
    source = tmp_path / "stack" / "components" / "prefs.c"
    source.parent.mkdir(parents=True)
    source.write_text("int x;\n")
    depdir = tmp_path / "logic" / "CMakeFiles" / "LogicPrefs.dir"
    depdir.mkdir(parents=True)
    (depdir / "prefs.c.obj.d").write_text("obj: /work/components/prefs.c\n")
    program = tmp_path / "logic" / "LogicPrefs"
    program.write_bytes(b"\0")
    os.utime(source, (1000, 1000))
    os.utime(program, (2000, 2000))
    return vamos.Program(program, tmp_path / "stack"), source


def test_a_program_newer_than_its_sources_is_current(tmp_path):
    program, _ = program_with_source(tmp_path)
    assert program.stale() is None


def test_a_source_changed_after_the_build_makes_the_program_stale(tmp_path):
    program, source = program_with_source(tmp_path)
    os.utime(source, (3000, 3000))
    assert program.stale() == source


def test_a_source_gone_since_the_build_makes_the_program_stale(tmp_path):
    program, source = program_with_source(tmp_path)
    source.unlink()
    assert program.stale() == source


def test_a_program_is_found_only_when_built_and_current(tmp_path):
    program, source = program_with_source(tmp_path)
    where = program.path.parent
    assert vamos.find(where, "LogicPrefs", tmp_path / "stack")[0].path == program.path
    assert vamos.find(where, "LogicOther", tmp_path / "stack")[1].startswith("missing: LogicOther is not built")
    os.utime(source, (3000, 3000))
    assert vamos.find(where, "LogicPrefs", tmp_path / "stack")[1].startswith(f"stale: LogicPrefs is older than {source}")


def test_a_depfile_of_an_object_no_longer_linked_is_passed_over_and_a_newer_library_counts(tmp_path):
    program, source = program_with_source(tmp_path)
    directory = program.path.parent / "CMakeFiles" / "LogicPrefs.dir"
    gone = tmp_path / "stack" / "components" / "old.c"
    (directory / "old.c.obj.d").write_text("obj: /work/components/old.c\n")      # old.c left the program, and the tree
    library = tmp_path / "stack" / "install" / "lib" / "liblogic.a"
    library.parent.mkdir(parents=True)
    library.write_bytes(b"\0")
    os.utime(library, (1500, 1500))
    assert program.stale() == gone
    (directory / "link.txt").write_text("m68k-gcc CMakeFiles/LogicPrefs.dir/prefs.c.obj -o LogicPrefs /work/install/lib/liblogic.a\n")
    assert program.sources() == [source, library] and program.stale() is None
    os.utime(library, (2500, 2500))
    assert program.stale() == library


def logic_tier(build_dir: Path, path: str) -> subprocess.CompletedProcess:
    """One logic test of this suite in a pytest of its own, with @build_dir and PATH=@path."""
    test = "logic/test_self.py::test_a_passed_check_passes_the_run"
    return subprocess.run([sys.executable, "-m", "pytest", test, f"--build-dir={build_dir}", "-p", "no:cacheprovider"],
                          cwd=Path(__file__).resolve().parents[1], env={**os.environ, "PATH": path},
                          capture_output=True, text=True, timeout=60)


def test_a_logic_test_fails_without_vamos(tmp_path):
    done = logic_tier(tmp_path, str(tmp_path))
    assert done.returncode == 1 and "vamos is not installed" in done.stdout


def test_a_logic_test_fails_without_the_build(tmp_path):
    (tmp_path / "vamos").write_text("#!/bin/sh\n")     # found on the PATH, never run
    (tmp_path / "vamos").chmod(0o755)
    done = logic_tier(tmp_path / "build", str(tmp_path))
    assert done.returncode == 1 and "LogicSelf is not built" in done.stdout
