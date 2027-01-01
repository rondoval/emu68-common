# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
"""The version probe of include/emu68_features.h, as LogicFeatures runs it under vamos: which Emu68 the stack's
installer takes for new enough. Only the number decides: the string is there to show that it does not."""
from __future__ import annotations

import pytest

pytestmark = pytest.mark.logic

PROGRAM = "tests/logic/LogicFeatures"

CELLS_26_0 = "version = <26 0 0>;"


def idstring(version: str) -> str:
    """The property as Emu68 writes it from 1.1 on, with its NUL."""
    return f'idstring = "$VER: Emu68 {version} (01.09.2026) git:0ba3a89,dirty";'


@pytest.fixture
def probe(logic_program, tree_blobs, tmp_path):
    """What the probe answers under an Emu68 whose tree has @nodes at its root."""
    def answer(nodes: str) -> str:
        (tmp_path / "emu68.dts").write_text(f"/dts-v1/;\n/ {{ {nodes} }};\n")
        blobs = tree_blobs("emu68", own=tmp_path)
        return logic_program(PROGRAM).run("tree=TREES:emu68.dtb", "version", volumes={"TREES": blobs}).steps()[-1]["emu68"]
    return answer


@pytest.mark.parametrize("cells, version, answer", [
    ("26 0 0", "26.0", "supported"),
    ("26 0 1", "26.0.1", "supported"),
    ("26 1 0", "26.1", "supported"),
    ("27 0 0", "27.0", "supported"),
    ("25 9 9", "25.9.9", "old"),
    ("1 1 0", "1.1.0-alpha.2", "old"),
    ("1 1 0", "1.1.0-beta.1", "old"),
    ("1 26 0", "1.26.0", "old"),
])
def test_an_emu68_is_supported_from_26_0_on(probe, cells, version, answer):
    assert probe(f"emu68 {{ version = <{cells}>; {idstring(version)} }};") == answer


def test_emu68_1_0_7_has_no_number_and_no_nul_and_is_old(probe):
    text = " ".join(f"{ord(letter):02x}" for letter in "$VER: Emu68 1.0.7 (08.12.2025) git:305f686")
    assert probe(f"emu68 {{ idstring = [{text}]; }};") == "old"


@pytest.mark.parametrize("nodes", [
    "",
    "emu68 { };",
    f"emu68 {{ version = <26 0>; {idstring('26.0')} }};",
], ids=["no node", "an empty node", "a short number"])
def test_an_emu68_that_does_not_say_is_old(probe, nodes):
    assert probe(nodes) == "old"


def test_the_number_is_enough(probe):
    assert probe(f"emu68 {{ {CELLS_26_0} }};") == "supported"


def test_without_the_resource_it_is_not_emu68(logic_program):
    assert logic_program(PROGRAM).run("version").steps()[0]["emu68"] == "no devicetree"
