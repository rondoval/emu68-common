# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
"""Device trees for logic programs (emu68test/trees.py): where a tree's source is found, a suite's own tree
that includes an installed one, and what stops a test."""
import subprocess

import pytest

from emu68test import trees
from emu68test.results import HarnessError

pytestmark = pytest.mark.unit


def tree(model: str) -> str:
    return f'/dts-v1/;\n/ {{ model = "{model}"; }};\n'


@pytest.fixture
def folders(tmp_path, monkeypatch):
    """The installed trees and a suite's own, one name in both."""
    installed, own = tmp_path / "installed", tmp_path / "own"
    installed.mkdir()
    own.mkdir()
    monkeypatch.setattr(trees, "INSTALLED", installed)
    (installed / "board.dts").write_text(tree("board"))
    (installed / "both.dts").write_text(tree("installed"))
    (own / "both.dts").write_text(tree("own"))
    (own / "changed.dts").write_text('/include/ "board.dts"\n/ { compatible = "changed"; };\n')
    (own / "broken.dts").write_text("/ {")
    return own


def value(where, name: str, prop: str) -> str:
    """A property of the compiled tree's root."""
    done = subprocess.run(["dtc", "-q", "-I", "dtb", "-O", "dts", str(where / f"{name}.dtb")], capture_output=True, text=True)
    return done.stdout.split(f'{prop} = "', 1)[1].split('"', 1)[0]


def test_an_installed_tree_and_the_suite_s_own_which_counts_first(folders, tmp_path):
    where = trees.compile_trees(tmp_path, "board", "both", own=folders)
    assert (value(where, "board", "model"), value(where, "both", "model")) == ("board", "own")
    assert sorted(path.name for path in where.glob("*.dtb")) == ["board.dtb", "both.dtb"]


def test_a_tree_of_the_suite_starts_from_an_installed_one(folders, tmp_path):
    where = trees.compile_trees(tmp_path, "changed", own=folders)
    assert (value(where, "changed", "model"), value(where, "changed", "compatible")) == ("board", "changed")


@pytest.mark.parametrize("name", ["nothing", "broken"])
def test_a_tree_without_a_source_or_that_dtc_refuses_stops_the_test(folders, tmp_path, name):
    with pytest.raises(HarnessError, match=name):
        trees.compile_trees(tmp_path, name, own=folders)


def test_dtc_missing_stops_the_test(folders, tmp_path, monkeypatch):
    monkeypatch.setattr(trees, "DTC", "no-such-dtc")
    with pytest.raises(HarnessError, match="dtc is not installed"):
        trees.compile_trees(tmp_path, "board", own=folders)
