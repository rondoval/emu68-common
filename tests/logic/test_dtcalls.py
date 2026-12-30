# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
"""The calls of devicetree.resource 2.0 as the harness's fake resource answers them (testing/src/fakedtcalls.c),
through LogicDtCalls. The devices are those of test_devtree.py and of the resource's own suite, so a driver tested
over the fake one gets the answers the real one gives. Its version 1 has none of the calls."""
from __future__ import annotations

from pathlib import Path

import pytest

from emu68test.devices import BRIDGE_WINDOWS, DEVICES, LOOKUPS, SLOT_PINS, UNREACHED, Device, Line, Window
from emu68test.results import RC_ENVIRONMENT

pytestmark = pytest.mark.logic

PROGRAM = "tests/logic/LogicDtCalls"
SOURCES = Path(__file__).resolve().parents[1] / "trees"
GUEST = ("cm4-guest", "pi5-guest", "pi3-guest")
OK, NO_GUEST_RANGES, NOT_FOUND, NOT_MAPPED = range(4)      # DTERR_
MOST_RANGES = 10     # more than any device of the trees has


@pytest.fixture(scope="session")
def blobs(tree_blobs) -> Path:
    """The trees as blobs, in one directory."""
    return tree_blobs(*GUEST, "pi5", "shapes", own=SOURCES)


@pytest.fixture(scope="session")
def ask(logic_program, blobs):
    """The facts of each step given, on a tree; the step that loads the tree left out."""
    def steps(tree: str, *asked: str) -> list[dict[str, str]]:
        done = logic_program(PROGRAM).run(f"tree=TREES:{tree}.dtb", *asked, volumes={"TREES": blobs})
        return done.steps()[1:]
    return steps


def error(step: dict[str, str]) -> int:
    return int(step["error"])


def interrupt(step: dict[str, str]) -> Line | None:
    if error(step) != OK:
        return None
    return Line(step["controller"], tuple(int(cell, 16) for cell in step["specifier"].split()))


DEVICE_CASES = [pytest.param(tree, device, id=f"{tree}-{device.name}") for tree in GUEST for device in DEVICES[tree]]


@pytest.mark.parametrize("tree, subject", DEVICE_CASES)
def test_a_device_s_registers_and_interrupts(ask, tree, subject: Device):
    node, compatible, *steps = ask(tree, subject.find, f"compatible={subject.compatible}",
                                   *(f"reg={index}" for index in range(len(subject.reg))),
                                   *(f"interrupt={index}" for index in range(len(subject.lines))))
    assert node["node"] != "(null)" and compatible["compatible"] == "yes"
    regs, lines = steps[:len(subject.reg)], steps[len(subject.reg):]
    assert tuple(int(step["reg"]) if error(step) == OK else None for step in regs) == subject.reg
    assert tuple(interrupt(step) for step in lines) == subject.lines


@pytest.mark.parametrize("tree, subject", [case for case in DEVICE_CASES if case.values[1].dma])
def test_a_device_s_dma_ranges(ask, tree, subject: Device):
    _, *steps = ask(tree, subject.find, *(f"dma={index}" for index in range(MOST_RANGES)))
    found = tuple(Window(int(step["start"]), int(step["end"]), int(step["bus"], 16)) for step in steps if error(step) == OK)
    assert (found or UNREACHED) == subject.dma
    assert {error(step) for step in steps[len(found):]} == {NOT_FOUND}


@pytest.mark.parametrize("tree, bridge, first, controller", [pins for pins in SLOT_PINS if pins[0] in GUEST])
def test_the_pins_of_a_pcie_slot(ask, tree, bridge, first, controller):
    _, inta, intd, none = ask(tree, f"open={bridge}", "pin=0,1", "pin=0,4", "pin=0,5")
    assert interrupt(inta) == Line(controller, (0, first - 32, 4))
    assert interrupt(intd) == Line(controller, (0, first - 32 + 3, 4))
    assert error(none) == NOT_FOUND


@pytest.mark.parametrize("tree, bridge, inside, address", [case for case in BRIDGE_WINDOWS if case[0] in GUEST])
def test_the_68k_address_of_a_bridges_window(ask, tree, bridge, inside, address):
    _, step = ask(tree, f"open={bridge}", f"bus={inside}")
    assert (error(step), int(step["address"])) == ((OK, address) if address is not None else (NOT_MAPPED, 0))


@pytest.mark.parametrize("tree, name, okay, others", [case for case in LOOKUPS if case[0] in GUEST])
def test_a_lookup_by_name_finds_the_nodes_a_driver_may_use(ask, tree, name, okay, others):
    nodes = [step["node"] for step in ask(tree, f"find={name}", *[f"next={name}"] * len(okay))]
    assert set(nodes) == okay | {"(null)"} and nodes[-1] == "(null)"


def test_the_other_lookups(ask):
    alias, okay, missing, phandle, bus, taken = ask("pi5-guest", "alias=usb0", "available", "alias=nothing", "phandle=1",
                                                    "open=/axi/pcie@1000120000", "available")
    assert (alias["node"], okay["available"], missing["node"]) == ("usb@200000", "yes", "(null)")
    assert phandle["node"] == "interrupt-controller@7fff9000"
    assert (bus["node"], taken["available"]) == ("pcie@1000120000", "no")


def test_a_size_is_what_the_buses_map(ask):
    _, whole, _, partly = ask("pi5-guest", "open=/axi/pcie@1000110000", "reg=0", "open=/axi/pcie@1000120000/rp1/usb@200000", "reg=0")
    assert (int(whole["size"]), int(partly["size"])) == (0x9310, 0x100000)


def test_a_tree_of_an_older_emu68_gives_no_address(ask):
    _, *steps = ask("pi5", "open=/axi/pcie@1000110000", "reg=0", "dma=0", "bus=0,0,1",
                   "find-dma=0x20000000,16,32")
    assert [error(step) for step in steps] == [NO_GUEST_RANGES] * 4


def test_the_dma_range_of_a_block(ask):
    _, block, none = ask("cm4-guest", "alias=gpio", "find-dma=0x20000000,0x1000,32", "find-dma=0x20000000,0x1000,31")
    assert (error(block), int(block["start"]), int(block["end"]), int(block["bus"], 16)) == (
        OK, 0x01000000, 0x40000000, 0xc1000000)
    assert (error(none), int(none["end"])) == (NOT_FOUND, 0)


def test_a_reference_a_number_and_a_pin(ask):
    _, led, none, number, missing, _, taken, free = ask(
        "cm4-guest", "open=/leds/led-act", "gpio=0", "gpio=1", "cell=gpios", "cell=nothing",
        "alias=gpio", "pin-free=29", "pin-free=30")
    assert (error(led), led["key"], led["args"]) == (OK, "gpio@7e200000", "0x2a 0x0")
    assert error(none) == NOT_FOUND
    assert int(number["cell"]) != -1 and int(missing["cell"]) & 0xffffffff == 0xffffffff
    assert (taken["free"], free["free"]) == ("no", "yes")


def test_version_1_has_none_of_the_calls(logic_program, blobs):
    run = logic_program(PROGRAM).run("version=1", "tree=TREES:pi5-guest.dtb", "open=/axi", "find=snps,dwc3",
                                     volumes={"TREES": blobs})
    assert run.result.rc == RC_ENVIRONMENT
    assert "LVO -72 called" in run.result.kv["fail"]
