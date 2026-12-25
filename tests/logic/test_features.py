# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
"""The version probe of include/emu68_features.h, as LogicFeatures runs it under vamos: which Emu68 the stack's
installer takes for new enough. The strings are those of the kernels published as each version, the Pi 5's
beta included."""
from __future__ import annotations

import pytest

pytestmark = pytest.mark.logic

PROGRAM = "tests/logic/LogicFeatures"

CELLS_1_1_0 = "version = <1 1 0>;"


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


@pytest.mark.parametrize("version", ["1.1.0-beta.1", "1.1.0-beta.2", "1.1.0-rc.1", "1.1.0"])
def test_a_1_1_0_is_supported_from_its_first_beta_on(probe, version):
    assert probe(f"emu68 {{ {CELLS_1_1_0} {idstring(version)} }};") == "supported"


@pytest.mark.parametrize("version", ["1.1.0-alpha.1", "1.1.0-alpha.2"])
def test_an_alpha_of_1_1_0_is_old_although_its_number_is_the_same(probe, version):
    assert probe(f"emu68 {{ {CELLS_1_1_0} {idstring(version)} }};") == "old"


@pytest.mark.parametrize("cells, version, answer", [
    ("1 0 999", "1.0.999", "old"),
    ("0 16 0", "0.16.0", "old"),
    ("1 1 1", "1.1.1-alpha.1", "supported"),
    ("1 2 0", "1.2.0-alpha.1", "supported"),
    ("2 0 0", "2.0.0", "supported"),
])
def test_another_number_decides_alone(probe, cells, version, answer):
    assert probe(f"emu68 {{ version = <{cells}>; {idstring(version)} }};") == answer


def test_emu68_1_0_7_has_no_number_and_no_nul_and_is_old(probe):
    text = " ".join(f"{ord(letter):02x}" for letter in "$VER: Emu68 1.0.7 (08.12.2025) git:305f686")
    assert probe(f"emu68 {{ idstring = [{text}]; }};") == "old"


@pytest.mark.parametrize("nodes", [
    "",
    "emu68 { };",
    f"emu68 {{ {CELLS_1_1_0} }};",
    f"emu68 {{ version = <1 1>; {idstring('1.1.0')} }};",
], ids=["no node", "an empty node", "no string", "a short number"])
def test_an_emu68_that_does_not_say_is_old(probe, nodes):
    assert probe(nodes) == "old"


def test_a_string_that_ends_in_the_tag_is_read_to_its_last_byte(probe):
    text = " ".join(f"{ord(letter):02x}" for letter in "1.1.0-alpha")
    assert probe(f"emu68 {{ {CELLS_1_1_0} idstring = [{text}]; }};") == "old"


def test_without_the_resource_it_is_not_emu68(logic_program):
    assert logic_program(PROGRAM).run("version").steps()[0]["emu68"] == "no devicetree"
