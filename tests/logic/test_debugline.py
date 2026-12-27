# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
"""Text for Emu68's log (debugline.h), as debug.c and kv.c print it under vamos: whole strings where Emu68 has a
port for them and can read the text, single bytes everywhere else, and the same text either way."""
from __future__ import annotations

import string
from dataclasses import dataclass
from pathlib import Path

import pytest

from emu68test.vamos import listed

pytestmark = pytest.mark.logic

PROGRAM = "tests/logic/LogicDebugLine"
SOURCES = Path(__file__).resolve().parents[1] / "trees"
STRING_PORT, BYTE_PORT, MOVED_PORT = 0xBFFF04, 0xDEADBEEF, 0xF4100000
MOST = 127              # characters in one string: the buffer without its NUL
LENGTHS = [0, 1, MOST - 1, MOST, MOST + 1, 2 * MOST, 2 * MOST + 1, 300]


@dataclass(frozen=True)
class Written:
    """What arrived at the ports."""
    strings: list[int]      # the length of each string
    bytes: int
    port: int
    text: str


def letters(length: int) -> str:
    """The text the program prints."""
    return (string.ascii_lowercase * (length // 26 + 1))[:length]


def pieces(length: int) -> list[int]:
    """The strings a text of @length goes out in: full ones, then the rest."""
    return [MOST] * (length // MOST) + ([length % MOST] if length % MOST else [])


@pytest.fixture(scope="session")
def written(logic_program, tree_blobs):
    """What a step writes, on a tree (None: without devicetree.resource) and with the stack in either's RAM."""
    blobs = tree_blobs("cm4-guest", "cm4", "timer-lost", own=SOURCES)

    def run(step: str, tree: str | None = "cm4-guest", ram: str = "pi") -> Written:
        served = [f"tree=TREES:{tree}.dtb"] if tree else []
        facts = logic_program(PROGRAM).run(*served, f"ram={ram}", step, volumes={"TREES": blobs}).steps()[-1]
        return Written([int(length) for length in listed(facts, "string")], int(facts["bytes"]), int(facts["port"]),
                       "".join(listed(facts, "text")))
    return run


@pytest.mark.parametrize("length", LENGTHS)
def test_a_text_goes_out_as_strings_no_longer_than_the_buffer(written, length):
    seen = written(f"print={length}")
    assert seen == Written(pieces(length), 0, STRING_PORT if length else 0, letters(length))


@pytest.mark.parametrize("length", LENGTHS)
@pytest.mark.parametrize("tree, port", [("cm4", BYTE_PORT), ("timer-lost", MOVED_PORT), (None, BYTE_PORT)])
def test_without_the_string_port_every_character_goes_to_the_debug_port(written, tree, port, length):
    assert written(f"print={length}", tree) == Written([], length, port if length else 0, letters(length))


@pytest.mark.parametrize("length", [1, MOST, 300])
def test_emu68_gets_no_string_from_the_amigas_ram(written, length):
    """It reads the string inside its exception handler, where an access to the Amiga's bus is a second exception."""
    assert written(f"print={length}", ram="amiga") == Written([], length, BYTE_PORT, letters(length))


def test_a_nul_does_not_cut_the_string(written):
    assert written("nul") == Written([4], 0, STRING_PORT, "abcd")


def test_the_debug_port_gets_a_nul_as_before(written):
    assert written("nul", "cm4") == Written([], 5, BYTE_PORT, r"ab\0cd")


def test_each_print_is_a_string_of_its_own(written):
    assert written("twice") == Written([5, 6], 0, STRING_PORT, "firstsecond")


@pytest.mark.parametrize("length", [1, 116, 117, 118, 300])     # "[Tool]   " and the newline are 10 more
def test_a_test_programs_line_goes_out_with_its_tag(written, length):
    begin, line = "[Tool] begin word\\n", f"[Tool]   {letters(length)}\\n"
    lengths = [len(begin) - 1, *pieces(len(line) - 1)]          # the newline shows as two characters
    assert written(f"log={length}") == Written(lengths, 0, STRING_PORT, begin + line)
    assert written(f"log={length}", "cm4") == Written([], sum(lengths), BYTE_PORT, begin + line)
