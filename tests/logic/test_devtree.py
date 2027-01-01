# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
"""The device tree helpers (include/devtree.h) over the trees in tests/trees/, as LogicDevtree runs them
under vamos: for every device our drivers use, its 68k register addresses, its interrupts and the memory it
reaches by DMA.

What a test expects is what the device tree contract says
(emu68-driver-stack/docs/devicetree-contract.md), not what the helpers answer today. A tree comes in
two forms: today's, as an Emu68 in use hands it over (section 8.1 says what a helper makes of it), and the new
form (sections 5.5 to 5.7, <board>-guest)."""
from __future__ import annotations

import re
import sys
from pathlib import Path

import pytest

from emu68test.devices import (BRIDGE_WINDOWS, CM4_GIC, CM4_GUEST_RAM, DEVICES, LOOKUPS, PI3_REGIONS_SOC,
                               PI3_REGISTERS, PI3_VCHIQ, RP1, SLOT_PINS, UNREACHED, VC7, Device, Line, Window)
from emu68test.results import RC_ENVIRONMENT

pytestmark = pytest.mark.logic

PROGRAM = "tests/logic/LogicDevtree"
SOURCES = Path(__file__).resolve().parents[1] / "trees"
TREES = ("cm4", "cm4-guest", "pi5", "pi5-v26", "pi5-guest", "pi3", "pi3-guest")
MADE_UP = ("pi3-regions", "shapes", "timer-lost", "timer-slow",     # for one question each; no device list
           "hpet", "hpet-both", "hpet-off", "hpet-today", "references")

FACTS = ("compatible", "reg", "irq", "lines", "dma")
MOST_WINDOWS = 10        # more than any device of the trees has


def cases() -> list:
    """Every fact of every device in every tree."""
    return [pytest.param(tree, device, fact, id=f"{tree}-{device.name}-{fact}")
            for tree, devices in DEVICES.items() for device in devices for fact in FACTS if getattr(device, fact)]


@pytest.fixture(scope="session")
def blobs(tree_blobs) -> Path:
    """The trees as blobs, in one directory."""
    return tree_blobs(*TREES, *MADE_UP, own=SOURCES)


@pytest.fixture(scope="session")
def ask(logic_program, blobs):
    """The facts of each step given, on a tree; the step that loads the tree left out."""
    def steps(tree: str, *asked: str) -> list[dict[str, str]]:
        done = logic_program(PROGRAM).run(f"tree=TREES:{tree}.dtb", *asked, volumes={"TREES": blobs})
        return done.steps()[1:]
    return steps


@pytest.fixture(scope="session")
def answers(ask):
    """What the helpers answer for a device, asked once per tree and device: fact -> answer."""
    known: dict[tuple[str, str], dict[str, object]] = {}

    def of(tree: str, device: Device) -> dict[str, object]:
        if (tree, device.name) not in known:
            known[tree, device.name] = _asked(ask, tree, device)
        return known[tree, device.name]
    return of


def number(text: str) -> int | None:
    """A printed answer: its number, or None for none."""
    return None if text == "none" else int(text, 16)


def window(step: dict[str, str]) -> Window | None:
    """What a dma= step printed."""
    if step["bus"] == "none":
        return None
    return Window(number(step["start"]), number(step["end"]), number(step["bus"]))


def windows(ask, tree: str, node: str) -> tuple[Window, ...]:
    """All windows of the device a step chooses. The numbers after the last one have none either."""
    _, *steps = ask(tree, node, *(f"dma={index}" for index in range(MOST_WINDOWS)), "dma=0xffffffff")
    found = [window(step) for step in steps]
    count = found.index(None)
    assert found[count:] == [None] * (len(found) - count)
    return tuple(found[:count])


def line(step: dict[str, str]) -> Line | None:
    """What an interrupt= or pin= step printed."""
    if step["controller"] == "none":
        return None
    return Line(step["controller"], tuple(int(cell, 16) for cell in step["specifier"].split()))


def _asked(ask, tree: str, device: Device) -> dict[str, object]:
    """One run of LogicDevtree for a device: all its facts."""
    regs, irqs, wires = len(device.reg), len(device.irq), len(device.lines)
    found, compatible, *rest = ask(tree, device.find, f"compatible={device.compatible}",
                                   *(f"reg={index}" for index in range(regs)),
                                   *(f"irq={index}" for index in range(irqs)),
                                   *(f"interrupt={index}" for index in range(wires)))
    numbers, wired = rest[regs:], rest[regs + irqs:]
    return {"node": found["node"], "compatible": compatible["compatible"],
            "reg": tuple(number(step["reg"]) for step in rest[:regs]),
            "irq": tuple(number(step["irq"]) for step in numbers[:irqs]),
            "lines": tuple(line(step) for step in wired[:wires]),
            "dma": (windows(ask, tree, device.find) or UNREACHED) if device.dma else ()}


# "device" is the harness's name for a real Amiga, so the one asked about is the subject.
@pytest.mark.parametrize("tree, subject, fact", cases())
def test_a_device_reads_as_the_contract_says(answers, tree, subject, fact):
    answer = answers(tree, subject)
    assert answer["node"] != "(null)", f"{tree}: {subject.find} finds no node"
    expected = "yes" if fact == "compatible" else getattr(subject, fact)
    assert answer[fact] == expected


@pytest.mark.parametrize("tree, bridge, first, controller", SLOT_PINS)
def test_the_pins_of_a_pcie_slot(ask, tree, bridge, first, controller):
    """INTA to INTD, whatever the device; there is no pin 0 or 5, whose bits under the map's mask would fit."""
    _, *pins, other, none, fifth, ninth = ask(tree, f"open={bridge}", *(f"pin=0,{pin}" for pin in range(1, 5)),
                                              "pin=0xff,1", "pin=0,0", "pin=0,5", "pin=0,9")
    assert [number(step["gic"]) for step in (*pins, other)] == [first, first + 1, first + 2, first + 3, first]
    assert line(pins[0]) == Line(controller, (0, first - 32, 4))
    assert [line(step) for step in (none, fifth, ninth)] == [None, None, None]


def test_a_pci_device_on_the_cm4_reaches_exactly_the_ram(ask):
    """The new form: the bridge's inbound window, PCI address = 68k address (R6), cut by /scb above it (R5)."""
    assert windows(ask, "cm4-guest", "open=/scb/pcie@7d500000/pci@0,0") == CM4_GUEST_RAM


def test_a_pci_device_on_todays_cm4_tree_reaches_memory_where_the_firmware_put_it(ask):
    """The standard walk's answer; the override to PCI address = 68k address is the PCIe module's (8.1)."""
    assert windows(ask, "cm4", "open=/scb/pcie@7d500000/pci@0,0") == (Window(0x01000000, 0x79800000, 0x4_01000000),)


@pytest.mark.parametrize("tree, bridge, inside, address", BRIDGE_WINDOWS)
def test_the_68k_address_of_a_bridges_window(ask, tree, bridge, inside, address):
    """From the PCI address through the bridge, and from the address the bridge is programmed with."""
    _, step = ask(tree, f"open={bridge}", f"bus={inside}")
    assert number(step["address"]) == address


def test_a_window_larger_than_its_record_has_no_address(ask):
    _, whole, over, none, nowhere, no_bus = ask("cm4-guest", "open=/scb", "bus=6,0x3fff000,0x1000", "bus=6,0x3fff000,0x1001",
                                                "bus=6,0,0", "open=/nothing", "bus=0,0,1")
    assert [number(step["address"]) for step in (whole, over, none, no_bus)] == [0xFBFFF000, None, None, None]


@pytest.mark.parametrize("tree, registers", [("pi3-regions", ()), ("pi3-guest", PI3_REGISTERS)])
def test_emu68s_regions_above_memory_are_within_reach(ask, tree, registers):
    """A board with 1 GiB: vchiq's pool in the cma zone and the RTG memory lie above the end of /memory, and the
    VideoCore reaches them. Chip RAM and other memory above the regions stay out."""
    assert windows(ask, tree, PI3_VCHIQ) == PI3_REGIONS_SOC + registers


def test_a_block_is_mapped_whole_or_not_at_all_on_an_older_pi5(ask):
    """The RP1's block of /emu68/bcm2712-mmio has 4 MiB at 0x1f_00000000, and there is none just before or after."""
    _, whole, last, over, before, after = ask("pi5-v26", "open=/axi", "bus=0x1f,0,0x400000", "bus=0x1f,0x3fffff,1",
                                              "bus=0x1f,0,0x400001", "bus=0x1e,0xffffffff,1", "bus=0x1f,0x400000,1")
    assert [number(step["address"]) for step in (whole, last, over, before, after)] == [
        0xF3000000, 0xF33FFFFF, None, None, None]


def _found(ask, tree: str, name: str, any_status: bool = False, most: int = 4) -> set[str]:
    """The nodes the lookup steps through, which has to end before @most."""
    suffix = "-any" if any_status else ""
    nodes = [step["node"] for step in ask(tree, f"find{suffix}={name}", *[f"next{suffix}={name}"] * most)]
    count = nodes.index("(null)")
    assert len(set(nodes[:count])) == count, "a node came twice"
    return set(nodes[:count])


@pytest.mark.parametrize("tree, name, okay, others", LOOKUPS)
def test_a_lookup_by_name_finds_every_node_and_honours_status(ask, tree, name, okay, others):
    assert _found(ask, tree, name) == okay
    assert _found(ask, tree, name, any_status=True) == okay | others


def test_a_node_found_by_alias_can_be_asked_for_its_status(ask):
    _, okay, _, disabled, _, unset, _, nothing = ask(
        "cm4", "alias=ethernet0", "available", "open=/soc/timer@7e003000", "available",
        "alias=mailbox", "available", "open=/nothing", "available")
    assert [step["available"] for step in (okay, disabled, unset, nothing)] == ["yes", "no", "yes", "no"]


# shapes.dts: what the boards' trees do not show.

def test_every_level_narrows_the_window(ask):
    """/inner's record reaches from 0 to 256 MiB, /outer's from 16 MiB to 528 MiB."""
    assert windows(ask, "shapes", "find=test,shape") == (Window(0x01000000, 0x10000000, 0x81000000),)


@pytest.mark.parametrize("node, ranges", [
    ("device", (Window(0x01000000, 0x02000000, 0x40000000), Window(0x10000000, 0x12000000, 0x80000000))),
    ("same/device", (Window(0x01000000, 0x02000000, 0x40000000), Window(0x10000000, 0x12000000, 0x80000000))),
    ("again/device", (Window(0x01800000, 0x02000000, 0x00000000), Window(0x10000000, 0x10800000, 0x3F800000),
                      Window(0x11000000, 0x11800000, 0xC0000000))),
    ("none/device", ()),
])
def test_several_records_make_several_windows(ask, node, ranges):
    """In the order of the records; a record that shows the device none of the 68k's memory has no number."""
    assert windows(ask, "shapes", f"open=/split/{node}") == ranges


def test_one_unmapped_level_leaves_no_register_address(ask):
    _, inside, outside = ask("shapes", "find=test,shape", "reg=0", "reg=1")
    assert (number(inside["reg"]), number(outside["reg"])) == (0xE0080000, None)


def test_an_empty_property_keeps_the_address(ask):
    _, reg = ask("shapes", "open=/outer/same/device@100001000", "reg=0")
    assert number(reg["reg"]) == 0xE0001000
    assert windows(ask, "shapes", "open=/outer/same/device@100001000") == (Window(0x01000000, 0x21000000, 0x01000000),)


def test_a_bus_without_the_properties_maps_no_registers_but_lets_dma_through(ask):
    node = "open=/outer/silent/device@100002000"
    assert ask("shapes", node, "reg=0")[1]["reg"] == "none"
    assert windows(ask, "shapes", node) == (Window(0x01000000, 0x21000000, 0x01000000),)


def test_dma_that_stops_on_the_way_up_reaches_nothing(ask):
    assert windows(ask, "shapes", "open=/dead-end/bus/device") == ()


def test_the_spaces_of_a_pci_bus_are_kept_apart(ask):
    """The same number in configuration space, I/O and memory; the two kinds of memory are one space."""
    _, *steps, _, bus = ask("shapes", "open=/outer/pci/device@0", *(f"reg={index}" for index in range(4)),
                            "open=/outer/pci", "bus=0,0x100,0x100")
    assert [number(step["reg"]) for step in steps] == [None, 0xE0010100, 0xE0020100, 0xE0020100]
    assert number(bus["address"]) == 0xE0020100


def test_a_record_for_pci_io_space_gives_no_window(ask):
    assert windows(ask, "shapes", "open=/outer/pci/bus/device") == (Window(0x01000000, 0x01100000, 0x50000000),)


def test_a_pci_device_can_have_a_64_bit_bus_address(ask):
    assert windows(ask, "shapes", "open=/outer/pci/device@0") == (Window(0x01000000, 0x21000000, 0x8_01000000),)


def test_the_end_of_the_32_bit_space(ask):
    """Registers up to its last byte, none past it; a window that reaches 4 GiB ends at 0xffffffff."""
    _, last, past = ask("shapes", "open=/top/device@fffc", "reg=0", "reg=1")
    assert (number(last["reg"]), number(past["reg"])) == (0xFFFFFFFC, None)
    assert windows(ask, "shapes", "open=/top/device@fffc") == (Window(0x80000000, 0xFFFFFFFF, 0),)


def test_without_a_record_the_window_is_the_68k_s_address_space(ask):
    assert windows(ask, "shapes", "open=/open/device") == (Window(0, 0xFFFFFFFF, 0),)


def test_a_size_has_one_cell_where_the_bus_does_not_say(ask):
    _, *steps = ask("shapes", "open=/sizeless/device@0", "reg=0", "reg=1")
    assert [number(step["reg"]) for step in steps] == [0xD0000000, 0xD0100000]


# The same file's /lines: interrupts.

def _wired(ask, node: str, *asked: str) -> list[tuple[Line | None, int | None]]:
    """What the steps answer for a node below /lines: the interrupt, and its GIC number."""
    return [(line(step), number(step["gic"])) for step in ask("shapes", f"open=/lines/{node}", *asked)[1:]]


GIC = "controller@1000"
SMALL = "controller@2000"
NOTHING = (None, None)


def test_each_entry_of_interrupts_extended_has_its_own_parent(ask):
    """The entries differ in length, "interrupts" beside them does not count, and only two types have a GIC number."""
    assert _wired(ask, "device@0", *(f"interrupt={index}" for index in range(6))) == [
        (Line(GIC, (0, 1, 4)), 33), (Line(SMALL, (7,)), None), (Line(GIC, (1, 2, 4)), 18), (Line(GIC, (2, 3, 4)), None),
        NOTHING,        # its parent is no controller
        NOTHING]        # there is no sixth


def test_a_broken_interrupts_extended_has_no_answer_from_there_on(ask):
    assert _wired(ask, "device@10", "interrupt=0", "interrupt=1") == [(Line(GIC, (0, 1, 4)), 33), NOTHING]
    assert _wired(ask, "device@20", "interrupt=0", "interrupt=1") == [NOTHING, NOTHING]


@pytest.mark.parametrize("node, index, answer", [
    ("device@100", 0, (Line(GIC, (0, 10, 4)), 42)),     # the bits outside the mask differ
    ("device", 0, (Line(GIC, (0, 10, 4)), 42)),         # no address
    ("device@110", 0, (Line(SMALL, (20,)), None)),      # behind the parent's unit address
    ("device@110", 1, NOTHING),                         # no entry
    ("device@120", 0, (Line(GIC, (0, 30, 4)), 62)),     # through a second map, which takes the first one's address
    ("device@120", 1, NOTHING),                         # the second map has no mask, and no such address
    ("device@130", 0, NOTHING),                         # a map that leads to itself
])
def test_a_map_takes_an_interrupt_on_to_its_controller(ask, node, index, answer):
    """The nexus is the devices' parent as the nearest node above them that takes interrupts."""
    assert _wired(ask, f"bus@4000/{node}", f"interrupt={index}") == [answer]


def test_a_map_is_not_read_past_an_unknown_parent(ask):
    assert _wired(ask, "bus@7000/device@0", "interrupt=0") == [NOTHING]


def test_a_pin_depends_on_the_slot_where_the_mask_keeps_it(ask):
    """The specification's example. A device with a node gets the same answer as its slot and pin."""
    assert [number for _, number in _wired(ask, "pci@8000", "pin=0x88,1", "pin=0x89,4", "pin=0x90,1", "pin=0x90,3",
                                           "pin=0x98,1")] == [34, 33, 35, 33, None]
    assert _wired(ask, "pci@8000/device@12,0", "interrupt=0") == [(Line(GIC, (0, 1, 1)), 33)]


def test_a_pin_depends_on_the_number_of_the_root_bus_where_the_mask_keeps_it(ask):
    assert _wired(ask, "pci@9000", "pin=0x08,1", "pin=0x10,1") == [(Line(GIC, (0, 21, 1)), 53), NOTHING]


def test_a_device_number_that_would_change_the_bus_is_refused(ask):
    """0x188 is 0x88 on the next bus; the map's mask does not look at the bus."""
    assert _wired(ask, "pci@8000", "pin=0x188,1") == [NOTHING]


@pytest.mark.parametrize("node", ["bus@4000", "controller@1000", "device@0", "nothing"])
def test_only_a_pci_host_bridge_has_pins(ask, node):
    assert _wired(ask, node, "pin=0,1") == [NOTHING]


def test_a_reg_record_or_interrupt_that_is_not_there_has_no_answer(ask):
    _, reg, irq = ask("cm4", "alias=ethernet0", "reg=1", "irq=2")
    assert (reg["reg"], irq["irq"]) == ("none", "none")


def test_lookups_that_find_nothing_answer_nothing(ask):
    missed = ask("cm4", "alias=nothing", "find=nothing", "phandle=0xfffffff0", "open=/soc/nothing", "open=soc")
    assert [step["node"] for step in missed] == ["(null)"] * len(missed)


def test_a_driver_opens_the_served_tree_as_the_resource(ask):
    """The harness's own part: the fake exec's OpenResource()."""
    assert ask("cm4", "resource")[0]["resource"] == "yes"


def test_questions_about_no_node_answer_nothing(ask):
    _, compatible, cell, reg, irq, interrupt, dma = ask(
        "cm4", "open=/nothing", "compatible=simple-bus", "cell=phandle", "reg=0", "irq=0", "interrupt=0",
        "dma=0")
    assert (compatible["compatible"], cell["cell"]) == ("no", "0xffffffff")
    assert (reg["reg"], irq["irq"], line(interrupt)) == ("none", "none", None)
    assert window(dma) is None


def test_any_whole_entry_of_compatible_matches_and_no_part_of_one(ask):
    _, *steps = ask("cm4", "alias=pcie0", "compatible=brcm,bcm2711-pcie", "compatible=brcm,bcm7445-pcie",
                    "compatible=brcm,bcm7445", "compatible=pcie")
    assert [step["compatible"] for step in steps] == ["yes", "yes", "no", "no"]


@pytest.mark.parametrize("tree, node, names", [
    ("cm4", "alias=pcie0", ["brcm,bcm2711-pcie", "brcm,bcm7445-pcie"]),
    ("shapes", "open=/names/cut", ["test,first", "test,second"]),
    ("shapes", "open=/names/none", []),
    ("shapes", "open=/names", []),
    ("shapes", "open=/nothing", []),
])
def test_the_names_of_compatible_come_one_by_one(ask, tree, node, names):
    """In the order of the list; an entry that the property cuts off before its NUL does not count."""
    _, *steps = ask(tree, node, *(f"entry={index}" for index in range(len(names) + 2)))
    assert [step["entry"] for step in steps] == [*names, "(null)", "(null)"]


def test_a_name_that_the_property_cuts_off_does_not_match(ask):
    _, *steps = ask("shapes", "open=/names/cut", "compatible=test,second", "compatible=test,cut")
    assert [step["compatible"] for step in steps] == ["yes", "no"]


@pytest.mark.parametrize("tree, base, size", [("cm4", "0x32000000", "0x02000000"), ("pi5", "0x3b000000", "0x02000000"),
                                              ("pi3", "none", "none")])
def test_the_rtg_memory_is_found_where_emu68_sets_it(ask, tree, base, size):
    (step,) = ask(tree, "region=vc4-mem")
    assert (step["base"], step["size"]) == (base, size)


# The RAM Emu68 keeps back (5.6): base, size and how it is mapped. Today's form does not say the last; for the
# camera buffer Emu68 builds differ, and the answer is the mapping that asks more of a driver.
CMA, RTG, UNICAM = "emu68,cma", "emu68,rtg-memory", "emu68,unicam-memory"
CM4_REGIONS = {CMA: (0x31C00000, 0x00200000, "uncached"), RTG: (0x32000000, 0x02000000, "write-through"), UNICAM: None}
PI5_REGIONS = {CMA: (0x3AA00000, 0x00400000, "uncached"), RTG: (0x3B000000, 0x02000000, "write-through"), UNICAM: None}
PI3_REGIONS = {CMA: (0x39200000, 0x00200000, "uncached"), RTG: (0x39600000, 0x01000000, "write-through")}


def region(step: dict[str, str]) -> tuple[int, int, str] | None:
    """What a memory-region= step printed."""
    if step["base"] == "none":
        return None
    return number(step["base"]), number(step["size"]), step["cache"]


@pytest.mark.parametrize("tree, regions", [
    ("cm4", CM4_REGIONS), ("cm4-guest", CM4_REGIONS),
    ("pi5", PI5_REGIONS), ("pi5-guest", PI5_REGIONS),
    ("pi3", {CMA: None, RTG: None, UNICAM: None}),
    ("pi3-regions", {**PI3_REGIONS, UNICAM: (0x38E00000, 0x00200000, "write-through")}),
    ("pi3-guest", {**PI3_REGIONS, UNICAM: (0x38E00000, 0x00200000, "uncached")}),
])
def test_emu68s_memory_regions_are_found_in_either_form(ask, tree, regions):
    steps = ask(tree, *(f"memory-region={name}" for name in regions))
    assert dict(zip(regions, map(region, steps))) == regions


def test_a_region_in_reserved_memory_counts_before_the_one_in_emu68(ask):
    """They differ here. The node that is found first is disabled, and passed over."""
    (step,) = ask("shapes", f"memory-region={RTG}")
    assert region(step) == (0x20000000, 0x00800000, "write-through")


@pytest.mark.parametrize("name", [UNICAM, CMA])
def test_a_region_that_emu68_did_not_place_or_size_is_none(ask, name):
    assert region(ask("shapes", f"memory-region={name}")[0]) is None


@pytest.mark.parametrize("name, answer", [
    ("test,silent", (0x22000000, 0x1000, "unknown")),
    ("test,other", (0x22001000, 0x1000, "unknown")),        # a cache mode nobody defined
    ("test,last", (0xFFFFF000, 0x1000, "unknown")),
    ("test,over", None),            # ends one byte past the 32-bit space
    ("test,high", None),            # above 4 GiB
    ("test,empty", None),
    ("test,dynamic", None),         # no reg
    ("test,elsewhere", None),       # a node with an address, but not in /reserved-memory
    ("test,sil", None),
])
def test_a_region_is_a_block_the_68k_can_address(ask, name, answer):
    assert region(ask("shapes", f"memory-region={name}")[0]) == answer


def test_the_pool_of_the_linux_kernel_is_no_region(ask):
    """Today's form still has it, with a size alone; on the new form the name leads to Emu68's zone."""
    assert region(ask("cm4", "memory-region=shared-dma-pool")[0]) is None
    assert region(ask("cm4-guest", "memory-region=shared-dma-pool")[0]) == CM4_REGIONS[CMA]


# The firmware's children of /reserved-memory (5.6): the label each has, and its address where the 68k sees it.
FIRMWARE_REGIONS = [
    ("cm4-guest", "nvram@0", "blconfig", 0x3EF668A0), ("cm4-guest", "nvram@1", "blpubkey", 0x3EF66460),
    ("cm4-guest", "linux,cma", "cma", None),
    ("pi3-guest", "linux,cma", "cma", None),
    ("pi5-guest", "nvram@0", "blconfig", None), ("pi5-guest", "nvram@1", "blpubkey", None),
    ("pi5-guest", "atf@0", "atf", None), ("pi5-guest", "linux,cma", "cma", None),
]


@pytest.mark.parametrize("tree, name, label, address", FIRMWARE_REGIONS)
def test_a_region_of_the_firmware_stays_only_where_the_68k_sees_it(ask, tree, name, label, address):
    """One that goes takes its label along: a path to a node that is not there would be left."""
    node, reg, _, symbol, _, alias = ask(tree, f"open=/reserved-memory/{name}", "reg=0", "open=/__symbols__",
                                         f"value={label}", "open=/aliases", f"value={label}")
    assert (node["node"], number(reg["reg"])) == (("(null)", None) if address is None else (name, address))
    assert {symbol["present"], alias["present"]} == {"no" if address is None else "yes"}


@pytest.mark.parametrize("name", ["atf@0", "nvram@0", "nvram@1", "linux,cma"])
def test_todays_form_has_the_regions_of_the_firmware(ask, name):
    """So the test above asks for nodes that were there."""
    assert ask("pi5", f"open=/reserved-memory/{name}")[0]["node"] == name


# The window of a block of memory, and references to other nodes.

SOC = "open=/soc/gpio@7e200000"
RAM_CM4 = Window(0x01000000, 0x40000000, 0xc1000000)


@pytest.mark.parametrize("tree, node, block, expected", [
    ("cm4-guest", SOC, "0x20000000,0x1000,32", RAM_CM4),
    ("cm4-guest", SOC, "0x01000000,0x3f000000,32", RAM_CM4),        # all of it
    ("cm4-guest", SOC, "0x01000000,0x3f000001,32", None),           # one byte more
    ("cm4-guest", SOC, "0x00ffffff,1,32", None), ("cm4-guest", SOC, "0x3fffffff,1,32", RAM_CM4),
    ("cm4-guest", SOC, "0x40000000,0,32", None), ("cm4-guest", SOC, "0x3fffffff,0,32", RAM_CM4),
    ("cm4-guest", SOC, "0x20000000,0xffffffff,32", None),           # address + length does not fit in 32 bits
    ("cm4-guest", SOC, "0x20000000,0x1000,31", None),               # the DMA addresses have 32 bits
    ("cm4-guest", "open=/nothing", "0x20000000,0x1000,32", None),
    *(("shapes", "open=/outer/pci/device@0", f"0x01000000,16,{bits}",
       Window(0x01000000, 0x21000000, 0x8_01000000) if bits >= 36 else None) for bits in (0, 31, 32, 35, 36, 40, 63, 64, 99)),
    # All of a window has to fit, not only the block: this one ends at 0xffffffff
    ("shapes", "open=/open/device", "0,16,32", Window(0, 0xffffffff, 0)), ("shapes", "open=/open/device", "0,16,31", None),
    # The second of two windows
    ("shapes", "open=/split/device", "0x11000000,16,32", Window(0x10000000, 0x12000000, 0x80000000)),
    ("shapes", "open=/split/device", "0x02000000,16,32", None),
])
def test_the_window_with_a_block(ask, tree, node, block, expected):
    step = ask(tree, node, f"find-dma={block}")[1]
    found = Window(int(step["start"], 16), int(step["end"], 16), int(step["bus"], 16)) if step["start"] != "none" else None
    assert found == expected


def test_todays_tree_has_a_window_for_a_block_too(ask):
    """The legacy mode is CDT_GetDMARange()'s."""
    _, block, first = ask("cm4", SOC, "find-dma=0x20000000,0x1000,32", "dma=0")
    assert first["start"] != "none" and [block[part] for part in ("start", "end", "bus")] == [
        first[part] for part in ("start", "end", "bus")]


def reference(step: dict[str, str]) -> tuple[str, tuple[int, ...]] | None:
    """What a reference= step printed: the node and its arguments."""
    if step["key"] == "none":
        assert step["args"] == "none"
        return None
    return step["key"], () if step["args"] == "none" else tuple(int(cell, 16) for cell in step["args"].split())


CLOCKS = "/#clock-cells"
PINS = "/#gpio-cells"


@pytest.mark.parametrize("tree", ["cm4", "cm4-guest"])
def test_the_references_that_drivers_follow(ask, tree):
    _, phy, _, led, _, messages = ask(tree, "alias=ethernet0", "reference=0/phy-handle", "open=/leds/led-act",
                                      "reference=0/gpios" + PINS, "alias=pcie0", "reference=0/msi-parent")
    assert reference(phy) == ("ethernet-phy@0", ())
    assert reference(led) == ("gpio@7e200000", (42, 0))
    assert reference(messages) == ("pcie@7d500000", ())


@pytest.mark.parametrize("asked, expected", [
    ("0/mixed" + CLOCKS, ("clock-many", (7,))), ("1/mixed" + CLOCKS, ("clock-one", ())),
    ("2/mixed" + CLOCKS, ("clock-many", (9,))), ("3/mixed" + CLOCKS, None), ("0xffffffff/mixed" + CLOCKS, None),
    # An empty entry is one cell long and does not hide the next one
    ("0/hole" + PINS, ("pins", (5, 0))), ("1/hole" + PINS, None), ("2/hole" + PINS, ("pins", (6, 1))),
    ("0/short" + PINS, ("pins", (5, 0))), ("1/short" + PINS, None),
    # Without the target the length of an entry is not known, and nothing after it can be read
    ("0/lost" + PINS, ("pins", (5, 0))), ("1/lost" + PINS, None), ("2/lost" + PINS, None),
    ("1/silent" + CLOCKS, None), ("2/silent" + CLOCKS, None), ("0/greedy" + CLOCKS, None),
    # Phandles alone: each is one cell, whatever it refers to
    ("0/plain", ("clock-one", ())), ("1/plain", None), ("2/plain", ("clock-many", ())), ("3/plain", None),
    ("0/nothing", None), ("0/missing", None), ("0/byte", None),
])
def test_each_entry_is_as_long_as_its_target_says(ask, asked, expected):
    """As of_parse_phandle_with_args() of Linux reads a list."""
    assert reference(ask("references", "open=/user", f"reference={asked}")[1]) == expected


def test_the_interrupts_behind_an_empty_entry_are_found(ask):
    _, first, empty, last = ask("references", "open=/user", *(f"interrupt={index}" for index in range(3)))
    assert [line(step) for step in (first, empty, last)] == [Line("controller", (1, 4)), None, Line("controller", (2, 8))]


@pytest.mark.parametrize("asked, expected", [
    ("number", 7), ("missing", 0xffffffff), ("nothing", 0xffffffff), ("byte", 0xffffffff)])
def test_a_number_or_its_default(ask, asked, expected):
    assert number(ask("references", "open=/user", f"cell={asked}")[1]["cell"]) == expected


# What Emu68 and the firmware keep of a controller (5.7).

def _free(ask, tree: str, find: str, question: str, *numbers: int) -> list[int]:
    """Those of the pins or channels a driver may take."""
    steps = ask(tree, find, *(f"{question}={number}" for number in numbers))[1:]
    return [number for number, step in zip(numbers, steps) if step["free"] == "yes"]


@pytest.mark.parametrize("tree, find, pins, free", [
    ("cm4-guest", "alias=gpio", (0, 5, 27, 28, 29, 30, 46, 57), [30, 46, 57]),      # genet's start at 46
    ("pi3-guest", "alias=gpio", (0, 5, 27, 28, 29, 30, 53), [30, 53]),
    ("pi5-guest", f"open={RP1}/gpio@d0000", (0, 14, 27, 28, 29, 32, 44, 45, 46, 53),
     [28, 32, 44, 46, 53]),                                                          # 28: the slot's power
    # An Emu68 that does not say what it holds
    ("cm4", "alias=gpio", (0, 29, 30), [0, 29, 30]),
    ("pi3", "alias=gpio", (0, 29, 30), [0, 29, 30]),
    ("pi5", f"open={RP1}/gpio@d0000", (0, 27, 28), [0, 27, 28]),
    ("shapes", "open=/markings/pins-two", (0, 3, 4, 11, 12, 13, 14), [4, 11, 14]),
    ("shapes", "open=/markings/pins-end", (0, 15, 0xFFFFFFEF, 0xFFFFFFF0, 0xFFFFFFFF), [0, 15, 0xFFFFFFEF]),
    ("shapes", "open=/markings/pins-odd", (4, 5, 6, 9), [4, 6, 9]),
    ("shapes", "open=/markings/pins-none", (0,), [0]),
])
def test_a_pin_is_free_unless_the_controller_lists_it(ask, tree, find, pins, free):
    assert _free(ask, tree, find, "pin-free", *pins) == free


CM4_FIRMWARE = [0, 2, 4, 5, 6, 7, 8, 9, 10]     # brcm,dma-channel-mask = <0x7f5>: 1 and 3 are the firmware's


@pytest.mark.parametrize("tree, find, channels, free", [
    ("pi5-guest", f"open={RP1}/dma@188000", range(8), [0, 2, 3, 4, 5, 6, 7]),   # the RP1's channel 2
    ("pi5", f"open={RP1}/dma@188000", range(8), list(range(8))),                # no marking
    ("cm4", "phandle=0x0c", range(12), CM4_FIRMWARE),
    ("cm4-guest", "phandle=0x0c", range(12), CM4_FIRMWARE),
    ("cm4-guest", "open=/scb/dma@7e007b00", range(11, 15), [12, 13]),             # it counts as the SoC does
    ("shapes", "open=/markings/channels-two", (0, 1, 31, 32, 62, 63, 64), [0, 63]),
    ("shapes", "open=/markings/channels-both", (0, 1), [0]),
    ("shapes", "open=/markings/channels-none", (0, 32), []),
])
def test_a_channel_is_free_if_the_mask_has_it_or_there_is_none(ask, tree, find, channels, free):
    assert _free(ask, tree, find, "channel-free", *channels) == free


def test_a_controller_that_is_not_there_has_nothing_free(ask):
    _, pin, channel = ask("cm4", "open=/nothing", "pin-free=30", "channel-free=0")
    assert (pin["free"], channel["free"]) == ("no", "no")


@pytest.mark.parametrize("find", [f"open={RP1}/pio@178000", "open=/axi/msi-controller@1000130000", "open=/axi/pcie@1000120000", f"open={VC7}/serial@7d001000"])
def test_what_emu68_keeps_whole_on_a_pi5_is_not_available(ask, find):
    """The block that runs the PiStorm bus, the RP1's interrupt controller and root port, and the log's UART."""
    today, new = (ask(tree, find, "available") for tree in ("pi5", "pi5-guest"))
    assert today[0]["node"] == new[0]["node"] != "(null)"
    assert (today[1]["available"], new[1]["available"]) == ("yes", "no")


def test_only_the_new_form_carries_the_flag(ask):
    flags = {tree: ask(tree, "guest")[0]["guest"] for tree in TREES}
    assert flags == {tree: "yes" if tree.endswith("-guest") else "no" for tree in TREES}


# What every print and every wait reads, whatever the driver: the clock and the debug port (5.4).

@pytest.mark.parametrize("tree, address", [
    ("cm4", 0xF2003000), ("cm4-guest", 0xF2003000), ("pi3", 0xF2003000), ("pi3-guest", 0xF2003000),
    ("pi5", 0xF4003000), ("pi5-v26", 0xF4003000), ("pi5-guest", 0xF4003000),
    ("hpet-both", 0xF2003000),      # before the HPET
])
def test_the_clock_of_a_pi_is_the_system_timer_whatever_its_status(ask, tree, address):
    """The low word of its counter, which counts in us: get_time() reads it as it is."""
    (clock,) = ask(tree, "clock")
    assert (number(clock["count"]), number(clock["scale"])) == (address + 4, 0)


@pytest.mark.parametrize("tree", [
    "timer-lost",       # its ranges lead nowhere either, but this tree follows the contract
    "timer-slow",       # not at 1 MHz: no older address makes up for that
    "shapes",           # no such node, and no HPET
])
def test_a_machine_without_a_usable_clock_has_none(ask, tree):
    (clock,) = ask(tree, "clock")
    assert (clock["count"], clock["untouched"]) == ("none", "yes")


# The HPET of a PC: its registers, by the specification.
HPET_CAPABILITIES = 0x8086A701      # Intel's, eight comparators; bit 13: the counter has 64 bits
HPET_RUNS = 1
HPET_PERIOD_MAX = 100_000_000       # 10 MHz
PERIOD_14_MHZ = 69_841_279          # fs per tick: the usual 14.318 MHz
PERIOD_100_MHZ = 10_000_000


def hpet(period: int, capabilities: int = HPET_CAPABILITIES, configuration: int = HPET_RUNS) -> tuple[str, str]:
    """The steps that make the block of memory the HPET of the tree."""
    return "open=/hpet@fed00000", f"hpet={capabilities:#x},{period},{configuration}"


def us_at(count: int, period: int) -> int:
    """The time in us at a count, in 32 bits: what get_time() counts from."""
    return count * period // 10**9 % 2**32


@pytest.mark.parametrize("period", [PERIOD_14_MHZ, PERIOD_100_MHZ, HPET_PERIOD_MAX, 1])
def test_the_clock_of_a_pc_is_the_hpet_with_a_scale_from_its_period(ask, period):
    *_, clock = ask("hpet", *hpet(period), "clock")
    assert clock["hpet"] == "yes"
    assert number(clock["scale"]) == period * 2**32 // 10**9


@pytest.mark.parametrize("registers", [
    pytest.param(hpet(0), id="no period"),
    pytest.param(hpet(HPET_PERIOD_MAX + 1), id="a period over the limit"),
    pytest.param(hpet(PERIOD_14_MHZ, capabilities=HPET_CAPABILITIES & ~(1 << 13)), id="32 bits"),
    pytest.param(hpet(PERIOD_14_MHZ, configuration=0), id="stopped"),
    pytest.param(hpet(0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF), id="nothing answers"),
])
def test_an_hpet_that_cannot_tell_the_time_is_no_clock(ask, registers):
    *_, clock = ask("hpet", *registers, "clock")
    assert (clock["count"], clock["untouched"]) == ("none", "yes")


@pytest.mark.parametrize("tree", [
    "hpet-off",         # its status counts, unlike the system timer's
    "hpet-today",       # no address under the root is a 68k address there (8.1)
])
def test_an_hpet_a_driver_may_not_take_is_no_clock(ask, tree):
    *_, clock = ask(tree, *hpet(PERIOD_14_MHZ), "clock")
    assert (clock["count"], clock["untouched"]) == ("none", "yes")


@pytest.mark.parametrize("period", [PERIOD_14_MHZ, PERIOD_100_MHZ, HPET_PERIOD_MAX])
@pytest.mark.parametrize("count", [0, 1, 0xFFFFFFFF, 0x1_00000000, 0x12_3456789A, 0xFFFF_FFFFFFFF])
def test_the_time_is_the_whole_count_in_us(ask, period, count):
    """The scale is rounded down by less than 2**-32 us per tick, so the time is behind by less than 1 us for each
    2**32 ticks, 5 minutes at 14.318 MHz. Three reads, as the count stands still."""
    *_, time = ask("hpet", *hpet(period), "clock", f"time={count >> 32:#x},{count & 0xFFFFFFFF:#x},0")
    behind = (us_at(count, period) - number(time["us"])) % 2**32
    assert 0 <= behind <= (count >> 32) + 1
    assert time["reads"] == "3"


@pytest.mark.parametrize("high", [0, 0x12, 0xFFFFFFFF])
@pytest.mark.parametrize("low, reads", [
    (0xFFFFFFFF, 5),        # the low word wraps between the first high word and the low one
    (0xFFFFFFFE, 5),        # between the low one and the second high word
    (0xFFFFFFFD, 3),        # behind both: the halves belong together
    (0, 3),
])
def test_a_wrap_of_the_low_word_between_the_reads_is_seen(ask, high, low, reads):
    """The answer is a time the counter had while it was read, not one 43 s off."""
    start = high << 32 | low
    *_, clock, time = ask("hpet", *hpet(PERIOD_100_MHZ), "clock", f"time={high:#x},{low:#x},1")
    scale = number(clock["scale"])
    during = {(start + tick) * scale // 2**32 % 2**32 for tick in range(reads)}
    assert number(time["us"]) in during
    assert time["reads"] == str(reads)


@pytest.mark.parametrize("period", [PERIOD_14_MHZ, PERIOD_100_MHZ])
def test_the_microseconds_run_on_across_a_wrap_of_the_low_word(ask, period):
    """1 ms before the wrap, at it and 1 ms behind it: 1 ms apart, as a deadline needs it."""
    millisecond = 10**12 // period
    wrap = 0x7_00000000
    counts = (wrap - millisecond, wrap - 1, wrap, wrap + millisecond)
    *_, first, before, at, last = ask("hpet", *hpet(period), "clock",
                                      *(f"time={count >> 32:#x},{count & 0xFFFFFFFF:#x},0" for count in counts))
    us = [number(step["us"]) for step in (first, before, at, last)]
    assert 0 <= us[2] - us[1] <= 1
    assert 999 <= us[2] - us[0] <= 1001 and 999 <= us[3] - us[2] <= 1001


@pytest.mark.parametrize("us", [0, 1, 100])
@pytest.mark.parametrize("end", [
    pytest.param(-1_000_000, id="far from the wrap"),
    pytest.param(-2, id="ends before it"),
    pytest.param(0, id="ends at it"),
    pytest.param(2, id="ends behind it"),
])
def test_a_delay_ends_when_the_time_wraps_meanwhile(ask, us, end):
    """The time wraps after 71 minutes. Each look at the clock takes 6 us here, so the first one after the delay's end
    can be on the other side of the wrap; a delay that compares the time with its end then runs for 71 minutes."""
    *_, clock = ask("hpet", *hpet(PERIOD_100_MHZ), "clock")
    wrap = 2**64 // number(clock["scale"]) + 1      # the first count at which the time is 0 again
    ticks_per_us, ticks_per_read = 100, 200
    start = wrap + (end - us) * ticks_per_us
    *_, delay = ask("hpet", *hpet(PERIOD_100_MHZ), "clock",
                    f"delay={start >> 32:#x},{start & 0xFFFFFFFF:#x},{ticks_per_read},{us}")
    looks = 3 * ticks_per_read      # three reads each: one look starts the delay, one can start just before its end
    assert us * ticks_per_us <= int(delay["ticks"]) <= (us + 1) * ticks_per_us + 2 * looks


@pytest.mark.parametrize("tree, port", [
    ("cm4", 0xDEADBEEF), ("cm4-guest", 0xDEADBEEF), ("pi5", 0xDEADBEEF), ("pi5-guest", 0xDEADBEEF),
    ("pi3", 0xDEADBEEF), ("shapes", 0xDEADBEEF),        # an Emu68 that does not say: the port it always had
    ("timer-lost", 0xF4100000),     # moved
])
def test_the_debug_port_is_where_emu68_says(ask, tree, port):
    assert number(ask(tree, "debug-port")[0]["port"]) == port


@pytest.mark.parametrize("tree, port", [
    ("cm4-guest", 0xBFFF04), ("pi5", 0xBFFF04),
    ("cm4", None), ("pi3", None), ("shapes", None), ("timer-lost", None),   # an Emu68 without a string port
])
def test_the_string_port_is_where_emu68_says_or_nowhere(ask, tree, port):
    assert number(ask(tree, "debug-port")[0]["strings"]) == port


def test_the_resource_opens_a_node_without_its_unit_address(ask):
    (step,) = ask("pi5", "open=/soc")
    assert step["node"] == "soc@107c000000"


def test_the_resource_lists_children_and_properties_last_one_first(ask):
    root, bus = ask("cm4", "child", "open=/emmc2bus")
    order = [line.split()[0] for line in (SOURCES / "cm4.dts").read_text().splitlines()
             if line.startswith("\t") and line.endswith(" {") and not line.startswith("\t\t")]
    assert root["node"] == order[-1] and bus["node"] == "emmc2bus"
    _, first = ask("cm4", "open=/emmc2bus", "first")
    assert first["first"] == "phandle"


def test_the_resource_goes_up_to_the_root_and_from_nothing_to_the_root(ask):
    _, bus, root, above, again = ask("cm4", "alias=ethernet0", "parent", "parent", "parent", "parent")
    assert [step["node"] for step in (bus, root, above, again)] == ["scb", "", "(null)", ""]


def test_the_resource_shows_an_empty_property_without_a_value(ask):
    _, empty, missing = ask("cm4", "open=/reserved-memory", "value=ranges", "value=nothing")
    assert (empty["present"], empty["length"], empty["valued"]) == ("yes", "0", "no")
    assert (missing["present"], missing["length"], missing["valued"]) == ("no", "0", "no")


def test_a_file_that_is_no_whole_tree_is_refused(logic_program, tmp_path, blobs):
    whole = (blobs / "pi3.dtb").read_bytes()
    (tmp_path / "text").write_bytes(b"no tree at all, but long enough to hold a header")
    (tmp_path / "half").write_bytes(whole[:len(whole) // 2])
    for name in ("text", "half", "missing"):
        result = logic_program(PROGRAM).run(f"tree=T:{name}", volumes={"T": tmp_path}).result
        assert "is not a step" in result.kv["fail"], name


def test_no_step_runs_without_a_tree(logic_program):
    result = logic_program(PROGRAM).run("open=/").result
    assert result.rc == RC_ENVIRONMENT and result.kv["fail"].startswith("the first step has to be tree=")


@pytest.mark.parametrize("source", sorted(SOURCES.glob("*.dts")), ids=lambda path: path.stem)
def test_no_tree_names_a_real_board(source):
    """scrub.py finds nothing left to take out."""
    sys.path.insert(0, str(SOURCES))
    try:
        import scrub
    finally:
        sys.path.remove(str(SOURCES))
    text = source.read_text()
    assert scrub.scrub(text) == text
    assert not re.search(r'serial(-number|64)? = "0*[1-9a-f]', text)
