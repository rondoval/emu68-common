# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
"""What a device reaches of the RAM (include/dma_mem.h), as LogicDmaMem runs it under vamos: the window a node
of the device tree has, and the blocks of RAM a driver keeps. The blocks are a CM4's, as Exec lists them; the
trees say which of them the Ethernet controller's bus shows it, and where."""
from __future__ import annotations

from pathlib import Path

import pytest

pytestmark = pytest.mark.logic

PROGRAM = "tests/logic/LogicDmaMem"
SOURCES = Path(__file__).resolve().parents[1] / "trees"
NODE = "/scb/ethernet@7d580000"
LOW = (0x01000000, 0x31A00000)      # the two blocks of /memory on a CM4
HIGH = (0x40000000, 0x78800000)
ALL = (0x01000000, 0x78800000)
RAM = tuple(f"ram={start:#x},{end:#x}" for start, end in (LOW, HIGH))


def tree(ranges: str) -> str:
    """A CM4 whose /scb has these "dma-ranges": bus address, 68k address, size, two cells each."""
    return f'/include/ "{SOURCES}/cm4-guest.dts"\n/ {{ scb {{ dma-ranges = <{ranges}>; }}; }};\n'


def blocks(step: dict[str, str]) -> list[tuple[int, int]]:
    return [(int(step[f"ram.{i}.start"], 0), int(step[f"ram.{i}.end"], 0)) for i in range(int(step["blocks"]))]


def window(step: dict[str, str]) -> tuple[int, int, int] | None:
    """The window found and its offset; None without one."""
    if step["found"] == "no":
        return None
    return (int(step["window.start"], 0), int(step["window.end"], 0),
            int(step["offset.high"], 0) << 32 | int(step["offset.low"], 0))


@pytest.fixture
def look(logic_program, tree_blobs, tmp_path):
    """Look the node up in a tree with 32 and 64 address bits, and cut the RAM to what is found: the last steps."""
    def run(source: str, bits: int, *ram: str) -> list[dict[str, str]]:
        (tmp_path / "board.dts").write_text(source)
        blobs = tree_blobs("board", own=tmp_path)
        return logic_program(PROGRAM).run("tree=TREES:board.dtb", *(ram or RAM), "init", f"find={NODE},{bits}",
                                          f"limit={bits}", volumes={"TREES": blobs}).steps()[-2:]
    return run


@pytest.fixture
def cut(logic_program, tree_blobs):
    """Cut a CM4's RAM to a window that comes from elsewhere, and ask for more after it: the steps from there."""
    def run(start: int, end: int, offset: int, bits: int, *more: str) -> list[dict[str, str]]:
        place = f"window={start:#x},{end:#x},{offset >> 32:#x},{offset & 0xFFFFFFFF:#x}"
        steps = logic_program(PROGRAM).run("tree=TREES:cm4-guest.dtb", *RAM, "init", place, f"limit={bits}", *more,
                                           volumes={"TREES": tree_blobs("cm4-guest", own=SOURCES)}).steps()
        return steps[len(steps) - 1 - len(more):]
    return run


@pytest.mark.parametrize("name", ["cm4", "cm4-guest"])
@pytest.mark.parametrize("bits", [32, 64])
def test_a_cm4_s_device_reaches_all_of_its_ram(look, name, bits):
    found, left = look(f'/include/ "{SOURCES}/{name}.dts"\n', bits)
    assert window(found)[2] == 0
    assert blocks(left) == [LOW, HIGH]


@pytest.mark.parametrize("ranges, bits, expected, kept", [
    ("0 0x41000000  0 0x01000000  0 0x77800000", 32, (*ALL, 0x40000000), [LOW, HIGH]),
    ("4 0x01000000  0 0x01000000  0 0x77800000", 64, (*ALL, 0x4_00000000), [LOW, HIGH]),
    ("4 0x01000000  0 0x01000000  0 0x77800000", 32, None, []),
    ("0 0x91000000  0 0x01000000  0 0x77800000", 64, (*ALL, 0x90000000), [LOW, HIGH]),
    ("0 0x91000000  0 0x01000000  0 0x77800000", 32, (*ALL, 0x90000000), [LOW]),
    ("0 0x40000000  0 0x40000000  0 0x38800000", 32, (*HIGH, 0), [HIGH]),
    ("0 0x00000000  0 0x40000000  0 0x38800000", 32, (*HIGH, 0xFFFFFFFF_C0000000), [HIGH]),
    ("0 0x01000000  0 0x01000000  0 0x3f000000", 32, (0x01000000, 0x40000000, 0), [LOW]),
    ("0 0x01000000  0 0x01000000  0 0x01000000", 32, None, []),
], ids=["moved", "above-32-bits", "above-32-bits-for-a-32-bit-device", "past-32-bits", "past-32-bits-for-a-32-bit-device",
        "the-second-block", "below-its-68k-address", "the-first-block", "a-part-of-a-block"])
def test_the_window_and_what_is_left_of_the_ram(look, ranges, bits, expected, kept):
    found, left = look(tree(ranges), bits)
    assert window(found) == expected
    if expected is not None:
        assert (left["left"], blocks(left)) == ("yes", kept)


def test_the_first_window_whose_ram_the_device_can_address_counts(look):
    """The low block is past 32 bits, the high one is not: a 32-bit device goes on with the high one."""
    two = "4 0x01000000  0 0x01000000  0 0x3f000000>, <0 0x40000000  0 0x40000000  0 0x38800000"
    narrow, narrow_left = look(tree(two), 32)
    wide, wide_left = look(tree(two), 64)
    assert (window(narrow), blocks(narrow_left)) == ((*HIGH, 0), [HIGH])
    assert (window(wide), blocks(wide_left)) == ((0x01000000, 0x40000000, 0x4_00000000), [LOW])


def test_without_ram_there_is_no_window(look):
    found, _ = look(tree("0 0x01000000  0 0x01000000  0 0x77800000"), 32, "ram=0x90000000,0x91000000")
    assert window(found) is None


def test_a_window_of_everything_keeps_all(cut):
    (step,) = cut(0, 0xFFFFFFFF, 0, 32)
    assert (step["left"], blocks(step)) == ("yes", [LOW, HIGH])


def test_ram_out_of_reach_is_no_longer_reachable(cut):
    step, high, low = cut(0, 0x40000000, 0, 64, f"reachable={HIGH[0]:#x},0x1000", f"reachable={LOW[0]:#x},0x1000")
    assert blocks(step) == [LOW]
    assert (high["reachable"], low["reachable"]) == ("no", "yes")


def test_a_window_without_a_whole_block_leaves_nothing(cut):
    step, any_ram = cut(0x02000000, 0x40000000, 0, 64, f"reachable={0x02000000:#x},0x1000")
    assert (step["left"], blocks(step), any_ram["reachable"]) == ("no", [], "no")


def test_a_block_whose_bus_addresses_wrap_is_left_out(cut):
    (step,) = cut(0, 0xFFFFFFFF, (1 << 64) - 0x50000000, 64)
    assert blocks(step) == [LOW], "0x50000000 lies in the high block: the bus address there starts over at 0"
