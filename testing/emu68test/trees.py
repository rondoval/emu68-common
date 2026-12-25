# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
"""
trees.py - device trees for logic programs: sources compiled with dtc to the
blobs that logic_devicetree() serves. A suite names the trees it wants. They
are the boards' trees of emu68-common (tests/trees/), which are installed
beside this package, and the suite's own, which can /include/ those by name.
"""
from __future__ import annotations

import shutil
import subprocess
from pathlib import Path

from .results import HarnessError

DTC = "dtc"
INSTALLED = Path(__file__).resolve().parents[1] / "trees"


def _source(name: str, folders: list[Path]) -> Path:
    """The source of the tree @name, from the first of @folders that has it."""
    for folder in folders:
        if (folder / f"{name}.dts").exists():
            return folder / f"{name}.dts"
    raise HarnessError(f"no {name}.dts in {', '.join(map(str, folders))}: build the stack, which installs the trees")


def compile_trees(where: Path, *names: str, own: Path | None = None) -> Path:
    """Compile the trees @names to @where/<name>.dtb; returns @where. @own: the suite's own sources, which count
    before the installed ones of the same name. HarnessError without dtc, a source, or a source dtc accepts."""
    if shutil.which(DTC) is None:
        raise HarnessError("dtc is not installed (Debian and Ubuntu: device-tree-compiler)")
    folders = [Path(own), INSTALLED] if own is not None else [INSTALLED]
    includes = [word for folder in folders for word in ("-i", str(folder))]
    for name in names:
        done = subprocess.run([DTC, "-q", *includes, "-I", "dts", "-O", "dtb", "-o", str(where / f"{name}.dtb"),
                               str(_source(name, folders))], capture_output=True, text=True)
        if done.returncode != 0:
            raise HarnessError(f"{name}.dts: {done.stderr.strip()}")
    return where
