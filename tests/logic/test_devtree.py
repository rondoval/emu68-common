# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
"""The device tree helpers (include/devtree.h) over the trees in tests/trees/, as LogicDevtree runs them
under vamos: for every device our drivers use, its 68k register addresses, its interrupts and the memory it
reaches by DMA.

What a test expects is what the device tree contract says
(emu68-driver-stack/docs/devicetree-contract-proposal.md), not what the helpers answer today. A tree comes in
two forms: today's, as an Emu68 in use hands it over (section 8.1 says what a helper makes of it), and the new
form (sections 5.5 to 5.7, <board>-guest)."""
from __future__ import annotations

import re
import shutil
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

import pytest

from emu68test.results import RC_ENVIRONMENT

pytestmark = pytest.mark.logic

PROGRAM = "tests/logic/LogicDevtree"
SOURCES = Path(__file__).resolve().parents[1] / "trees"
TREES = ("cm4", "cm4-guest", "pi5", "pi5-guest", "pi3", "pi3-guest")
MADE_UP = ("pi3-regions", "shapes", "timer-lost", "timer-slow",     # for one question each; no device list
           "hpet", "hpet-both", "hpet-off", "hpet-today")

PROBE = "0x01000000,0x1000"     # 68k memory every device with DMA reaches: the first page of /memory
RP1 = "/axi/pcie@1000120000/rp1"
VC7 = "/soc@107c000000"


@dataclass(frozen=True)
class Window:
    """The 68k memory a device reaches, [start, end), and the address it uses for the page at PROBE."""

    start: int
    end: int
    bus: int


@dataclass(frozen=True)
class Line:
    """An interrupt where it arrives: the controller's node, and the cells that name the interrupt there."""

    controller: str
    specifier: tuple[int, ...]


@dataclass(frozen=True)
class Device:
    """A device: how a driver finds it, and what the contract says of it. None: no answer, or no such record."""

    name: str
    find: str                       # the step that chooses its node
    compatible: str
    reg: tuple[int | None, ...]     # one per "reg" record asked for
    irq: tuple[int | None, ...] = ()    # GIC numbers, one per "interrupts" entry asked for
    dma: tuple[Window | None, ...] = ()     # one, for a device whose DMA a driver of ours sets up
    lines: tuple[Line, ...] = ()        # as irq, for whatever controller: asked where that is no GIC, and of one that is


# The windows. R5: a root-level bus reaches from the start of /memory to its end, or to the bus's own limit. On a
# tree in today's form the legacy mode cuts to /memory (8.1), so both forms give the same.
CM4_SOC = (Window(0x01000000, 0x40000000, 0xC1000000),)     # 1 GiB, seen 0xc0000000 higher
CM4_RAM = (Window(0x01000000, 0x79800000, 0x01000000),)
PI5_RAM = (Window(0x01000000, 0x79000000, 0x01000000),)
PI5_RP1 = (Window(0x01000000, 0x79000000, 0x10_01000000),)
PI3_SOC = (Window(0x01000000, 0x3B400000, 0xC1000000),)
PI3_GUEST_SOC = (Window(0x01000000, 0x3A600000, 0xC1000000),)     # to the end of the last region, above /memory
UNREACHED = (None,)


def lines(controller: str, *specifiers: tuple[int, ...]) -> tuple[Line, ...]:
    """A device's interrupts, all at one controller."""
    return tuple(Line(controller, specifier) for specifier in specifiers)


CM4_GIC = "interrupt-controller@40041000"       # <type number flags>
PI3_ARMCTRL = "interrupt-controller@7e00b200"   # <bank line>

# The same on both forms of the CM4's tree: Emu68 rewrote /soc already.
CM4_BOTH = (
    Device("gic", "phandle=1", "arm,gic-400", (0xF5841000, 0xF5842000), (25,)),
    Device("vchiq", "symbol=vchiq", "brcm,bcm2711-vchiq", (0xF200B840,), (66,), CM4_SOC,
           lines(CM4_GIC, (0, 34, 4))),
    Device("mailbox", "alias=mailbox", "brcm,bcm2835-mbox", (0xF200B880,), (65,), CM4_SOC),
    Device("gpio", "alias=gpio", "brcm,bcm2711-gpio", (0xF2200000,), (145, 146)),
    Device("uart", "alias=uart0", "arm,pl011", (0xF2201000,), (153,)),
    Device("timer", "open=/soc/timer@7e003000", "brcm,bcm2835-system-timer", (0xF2003000,), (96, 97, 98, 99)),
)
PI5_COMPATIBLE_XHCI = "snps,dwc3"

DEVICES: dict[str, tuple[Device, ...]] = {
    "cm4": (
        *CM4_BOTH,
        Device("genet", "alias=ethernet0", "brcm,bcm2711-genet-v5", (0xF7580000,), (189, 190), CM4_RAM),
        Device("xhci", "symbol=xhci", "generic-xhci", (0xF89C0000,), (208,), CM4_RAM),
        Device("pcie", "alias=pcie0", "brcm,bcm2711-pcie", (0xF7500000,), (179, 180), CM4_RAM),
        Device("hevc", "symbol=hevc_dec", "raspberrypi,hevc-dec", (0xF8B00000, 0xF8B10000), (130,), CM4_RAM),
        # Its bus is not one an old Emu68 rewrote (8.1): the host address there is no answer
        Device("sd", "alias=mmc0", "brcm,bcm2711-emmc2", (None,), (158,), CM4_RAM),
    ),
    "cm4-guest": (
        *CM4_BOTH,
        Device("genet", "alias=ethernet0", "brcm,bcm2711-genet-v5", (0xF4D80000,), (189, 190), CM4_RAM),
        Device("xhci", "symbol=xhci", "generic-xhci", (0xF29C0000,), (208,), CM4_RAM),
        Device("pcie", "alias=pcie0", "brcm,bcm2711-pcie", (0xF4D00000,), (179, 180), CM4_RAM),
        Device("hevc", "symbol=hevc_dec", "raspberrypi,hevc-dec", (0xF2B00000, 0xF2B10000), (130,), CM4_RAM),
        Device("sd", "alias=mmc0", "brcm,bcm2711-emmc2", (0xF2340000,), (158,), CM4_RAM),
    ),
    # The PI5's beta kernel: no ranges lead to a 68k address, so there is no register address to answer.
    "pi5": (
        Device("gic", "phandle=1", "arm,gic-400", (None, None), (25,)),
        Device("mailbox", "alias=mailbox", "brcm,bcm2835-mbox", (None,), (65,), UNREACHED),
        Device("timer", f"open={VC7}/timer@7c003000", "brcm,bcm2835-system-timer", (None,), (96, 97, 98, 99)),
        Device("reset", "symbol=bcm_reset", "brcm,brcmstb-reset", (None,)),
        Device("rescal", "symbol=pcie_rescal", "brcm,bcm7216-pcie-sata-rescal", (None,)),
        Device("pcie1", "symbol=pcie1", "brcm,bcm2712-pcie", (None,), (255, 256), PI5_RAM),
        Device("hevc", "symbol=hevc_dec", "raspberrypi,hevc-dec", (None, None), (130,), PI5_RAM),
        Device("rp1-xhci0", "symbol=rp1_usb0", PI5_COMPATIBLE_XHCI, (None,), (None,), PI5_RP1,
               lines("rp1", (31, 1))),
        Device("rp1-xhci1", "symbol=rp1_usb1", PI5_COMPATIBLE_XHCI, (None,), (None,), PI5_RP1,
               lines("rp1", (36, 1))),
        Device("rp1-gpio", "symbol=rp1_gpio", "raspberrypi,rp1-gpio", (None, None, None), (None,),
               lines=lines("rp1", (0, 4), (1, 4), (2, 4))),
    ),
    # An RP1 interrupt is no GIC number: section 6 routes it (step 4e; xHCI 0, line 31, ends at GIC 191).
    "pi5-guest": (
        Device("gic", "phandle=1", "arm,gic-400", (0xF2480000, 0xF2481000), (25,)),
        Device("mailbox", "alias=mailbox", "brcm,bcm2835-mbox", (0xF4013880,), (65,), UNREACHED),
        Device("timer", f"open={VC7}/timer@7c003000", "brcm,bcm2835-system-timer", (0xF4003000,), (96, 97, 98, 99)),
        Device("reset", "symbol=bcm_reset", "brcm,brcmstb-reset", (0xF7504318,)),
        Device("rescal", "symbol=pcie_rescal", "brcm,bcm7216-pcie-sata-rescal", (0xF6119500,)),
        Device("pcie1", "symbol=pcie1", "brcm,bcm2712-pcie", (0xF6110000,), (255, 256), PI5_RAM),
        Device("hevc", "symbol=hevc_dec", "raspberrypi,hevc-dec", (0xF6800000, 0xF6840000), (130,), PI5_RAM),
        Device("rp1-xhci0", "symbol=rp1_usb0", PI5_COMPATIBLE_XHCI, (0xF3200000,), (None,), PI5_RP1,
               lines("rp1", (31, 1))),
        Device("rp1-xhci1", "symbol=rp1_usb1", PI5_COMPATIBLE_XHCI, (0xF3300000,), (None,), PI5_RP1,
               lines("rp1", (36, 1))),
        Device("rp1-gpio", "symbol=rp1_gpio", "raspberrypi,rp1-gpio", (0xF30D0000, 0xF30E0000, 0xF30F0000), (None,),
               lines=lines("rp1", (0, 4), (1, 4), (2, 4))),
        # No driver of ours uses it: it is the one device directly under the root
        Device("hvs", "open=/hvs@107c580000", "brcm,bcm2712-hvs", (0xF4580000,)),
    ),
}
# A Pi 3 has no GIC, so no GIC number to answer. Its /soc is the same in both forms but for dma-ranges.
PI3_BOTH = (
    Device("gpio", "alias=gpio", "brcm,bcm2835-gpio", (0xF2200000,), (None,),
           lines=lines(PI3_ARMCTRL, (2, 17), (2, 18))),
    Device("uart", "alias=uart0", "arm,pl011", (0xF2201000,), (None,), lines=lines(PI3_ARMCTRL, (2, 25))),
    Device("timer", "open=/soc/timer@7e003000", "brcm,bcm2835-system-timer", (0xF2003000,), (None,),
           lines=lines(PI3_ARMCTRL, (1, 0), (1, 1), (1, 2), (1, 3))),
)
for pi3, reach in (("pi3", PI3_SOC), ("pi3-guest", PI3_GUEST_SOC)):
    DEVICES[pi3] = (
        *PI3_BOTH,
        Device("vchiq", "symbol=vchiq", "brcm,bcm2835-vchiq", (0xF200B840,), (None,), reach,
               lines(PI3_ARMCTRL, (0, 2))),
        Device("mailbox", "alias=mailbox", "brcm,bcm2835-mbox", (0xF200B880,), (None,), reach,
               lines(PI3_ARMCTRL, (0, 1))),
    )

FACTS = ("compatible", "reg", "irq", "lines", "dma")


def cases() -> list:
    """Every fact of every device in every tree."""
    return [pytest.param(tree, device, fact, id=f"{tree}-{device.name}-{fact}")
            for tree, devices in DEVICES.items() for device in devices for fact in FACTS if getattr(device, fact)]


@pytest.fixture(scope="session")
def blobs(tmp_path_factory) -> Path:
    """The trees as blobs, in one directory. Without dtc the tests fail: a tool that is missing proves nothing."""
    if shutil.which("dtc") is None:
        pytest.fail("dtc is not installed (Debian and Ubuntu: device-tree-compiler)")
    where = tmp_path_factory.mktemp("trees")
    for tree in (*TREES, *MADE_UP):
        done = subprocess.run(["dtc", "-q", "-I", "dts", "-O", "dtb", "-o", str(where / f"{tree}.dtb"),
                               str(SOURCES / f"{tree}.dts")], capture_output=True, text=True)
        assert done.returncode == 0, f"{tree}.dts: {done.stderr}"
    return where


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
    """What a dma= or dma32= step printed."""
    if step["bus"] == "none":
        return None
    return Window(number(step["start"]), number(step["end"]), number(step["bus"]))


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
                                   *(f"interrupt={index}" for index in range(wires)),
                                   *(f"dma={PROBE}" for _ in device.dma))
    numbers, wired, reached = rest[regs:], rest[regs + irqs:], rest[regs + irqs + wires:]
    return {"node": found["node"], "compatible": compatible["compatible"],
            "reg": tuple(number(step["reg"]) for step in rest[:regs]),
            "irq": tuple(number(step["irq"]) for step in numbers[:irqs]),
            "lines": tuple(line(step) for step in wired[:wires]),
            "dma": tuple(window(step) for step in reached)}


# "device" is the harness's name for a real Amiga, so the one asked about is the subject.
@pytest.mark.parametrize("tree, subject, fact", cases())
def test_a_device_reads_as_the_contract_says(answers, tree, subject, fact):
    answer = answers(tree, subject)
    assert answer["node"] != "(null)", f"{tree}: {subject.find} finds no node"
    expected = "yes" if fact == "compatible" else getattr(subject, fact)
    assert answer[fact] == expected


@pytest.mark.parametrize("tree, bridge, first, controller", [
    ("cm4", "/scb/pcie@7d500000", 175, CM4_GIC),
    ("cm4-guest", "/scb/pcie@7d500000", 175, CM4_GIC),
    ("pi5", "/axi/pcie@1000110000", 251, "interrupt-controller@7fff9000"),
    ("pi5-guest", "/axi/pcie@1000110000", 251, "interrupt-controller@7fff9000"),
])
def test_the_pins_of_a_pcie_slot(ask, tree, bridge, first, controller):
    """INTA to INTD, whatever the device; there is no pin 0 or 5, whose bits under the map's mask would fit."""
    _, *pins, other, none, fifth, ninth = ask(tree, f"open={bridge}", *(f"pin=0,{pin}" for pin in range(1, 5)),
                                              "pin=0xff,1", "pin=0,0", "pin=0,5", "pin=0,9")
    assert [number(step["gic"]) for step in (*pins, other)] == [first, first + 1, first + 2, first + 3, first]
    assert line(pins[0]) == Line(controller, (0, first - 32, 4))
    assert [line(step) for step in (none, fifth, ninth)] == [None, None, None]


def test_a_pci_device_on_the_cm4_reaches_exactly_the_ram(ask):
    """The new form: the bridge's inbound window, PCI address = 68k address (R6), cut by /scb above it (R5)."""
    _, step = ask("cm4-guest", "open=/scb/pcie@7d500000/pci@0,0", f"dma={PROBE}")
    assert window(step) == CM4_RAM[0]


def test_a_pci_device_on_todays_cm4_tree_reaches_memory_where_the_firmware_put_it(ask):
    """The standard walk's answer; the override to PCI address = 68k address is the PCIe module's (8.1)."""
    _, step = ask("cm4", "open=/scb/pcie@7d500000/pci@0,0", f"dma={PROBE}")
    assert window(step) == Window(0x01000000, 0x79800000, 0x4_01000000)


@pytest.mark.parametrize("tree, bridge, inside, address", [
    ("cm4-guest", "/scb/pcie@7d500000", "0,0xc0000000,0x4000000", 0xFA000000),
    ("cm4-guest", "/scb", "6,0,0x4000000", 0xFA000000),
    ("pi5-guest", "/axi/pcie@1000110000", "0,0xc0000000,0x30000000", 0x80000000),
    ("pi5-guest", "/axi", "0x1b,0,0x30000000", 0x80000000),
    # An old Emu68: the record leads above 4 GiB, and that is how the PCIe module knows (8.1)
    ("cm4", "/scb/pcie@7d500000", "0,0xc0000000,0x4000000", None),
    ("cm4", "/scb", "6,0,0x4000000", None),
    ("pi5", "/axi", "0x1b,0x80000000,0x30000000", None),
])
def test_the_68k_address_of_a_bridges_window(ask, tree, bridge, inside, address):
    """From the PCI address through the bridge, and from the address the bridge is programmed with."""
    _, step = ask(tree, f"open={bridge}", f"bus={inside}")
    assert number(step["address"]) == address


def test_a_window_larger_than_its_record_has_no_address(ask):
    _, whole, over, none, nowhere, no_bus = ask("cm4-guest", "open=/scb", "bus=6,0x3fff000,0x1000", "bus=6,0x3fff000,0x1001",
                                                "bus=6,0,0", "open=/nothing", "bus=0,0,1")
    assert [number(step["address"]) for step in (whole, over, none, no_bus)] == [0xFDFFF000, None, None, None]


@pytest.mark.parametrize("tree", ["pi3-regions", "pi3-guest"])
def test_emu68s_regions_above_memory_are_within_reach(ask, tree):
    """A board with 1 GiB: vchiq's pool in the cma zone and the RTG memory lie above the end of /memory, and the
    VideoCore reaches them. Chip RAM and what lies above the regions stay out."""
    _, pool, rtg, chip, above = ask(tree, "symbol=vchiq", "dma=0x39200000,0x54000", "dma=0x39600000,0x1000000",
                                    "dma=0x00200000,0x1000", "dma=0x3a600000,0x1000")
    assert window(pool) == Window(0x01000000, 0x3A600000, 0xF9200000)
    assert window(rtg) == Window(0x01000000, 0x3A600000, 0xF9600000)
    assert (window(chip), window(above)) == (None, None)


@pytest.mark.parametrize("tree, end", [("cm4", 0x40000000), ("cm4-guest", 0x40000000), ("pi3", 0x3F000000)])
def test_the_one_level_call_answers_vchiq_as_before(ask, tree, end):
    """DT_GetDmaWindow() until step 2d: the record as it stands, not cut to the RAM."""
    start = 0x01000000 if tree.endswith("-guest") else 0
    _, step, over = ask(tree, "symbol=vchiq", f"dma32={PROBE}", "dma32=0x3ffff000,0x1001")
    assert window(step) == Window(start, end, 0xC1000000)
    assert window(over) is None


def test_the_one_level_call_has_no_answer_past_32_bits(ask):
    _, step = ask("cm4", "open=/scb/pcie@7d500000/pci@0,0", f"dma32={PROBE}")
    assert window(step) is None


def _found(ask, tree: str, name: str, any_status: bool = False, most: int = 4) -> set[str]:
    """The nodes the lookup steps through, which has to end before @most."""
    suffix = "-any" if any_status else ""
    nodes = [step["node"] for step in ask(tree, f"find{suffix}={name}", *[f"next{suffix}={name}"] * most)]
    count = nodes.index("(null)")
    assert len(set(nodes[:count])) == count, "a node came twice"
    return set(nodes[:count])


@pytest.mark.parametrize("tree, name, okay, others", [
    ("cm4", "brcm,bcm2711-vchiq", {"mailbox@7e00b840"}, set()),                     # no status
    ("cm4", "generic-xhci", {"xhci@7e9c0000"}, set()),                              # "okay"
    ("cm4", "raspberrypi,hevc-dec", {"codec@7eb10000"}, set()),                     # not its first name
    ("cm4", "brcm,bcm2835-system-timer", set(), {"timer@7e003000"}),                # Linux does not use it (9.7)
    ("pi3", "brcm,bcm2835-system-timer", set(), {"timer@7e003000"}),
    ("cm4-guest", "brcm,bcm2835-system-timer", {"timer@7e003000"}, set()),          # "okay", as Emu68 will set it (R8)
    ("pi3-guest", "brcm,bcm2835-system-timer", {"timer@7e003000"}, set()),
    ("pi5", "brcm,bcm2835-system-timer", {"timer@7c003000"}, set()),
    ("pi5", "brcm,bcm2712-pcie", {"pcie@1000110000", "pcie@1000120000"}, {"pcie@1000100000"}),
    ("pi5-guest", "brcm,bcm2712-pcie", {"pcie@1000110000"}, {"pcie@1000100000", "pcie@1000120000"}),    # Emu68's own
    ("pi5-guest", "snps,dwc3", {"usb@200000", "usb@300000"}, set()),                # below the reserved bridge (R8)
    ("cm4", "brcm,bcm2711", {""}, set()),                                           # the root
    ("cm4", "brcm,bcm2711-vch", set(), set()),                                      # a part of a name
    ("shapes", "test,common", {"device@0", "device@100001000"}, {"device@100002000"}),      # none, "ok"; "fail"
])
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
    _, step, over = ask("shapes", "find=test,shape", f"dma={PROBE}", "dma=0x0ffff000,0x1001")
    assert window(step) == Window(0x01000000, 0x10000000, 0x81000000)
    assert window(over) is None


def test_one_unmapped_level_leaves_no_register_address(ask):
    _, inside, outside = ask("shapes", "find=test,shape", "reg=0", "reg=1")
    assert (number(inside["reg"]), number(outside["reg"])) == (0xE0080000, None)


def test_an_empty_property_keeps_the_address(ask):
    _, reg, dma = ask("shapes", "open=/outer/same/device@100001000", "reg=0", f"dma={PROBE}")
    assert number(reg["reg"]) == 0xE0001000
    assert window(dma) == Window(0x01000000, 0x21000000, 0x01000000)


def test_a_bus_without_the_properties_maps_no_registers_but_lets_dma_through(ask):
    _, reg, dma = ask("shapes", "open=/outer/silent/device@100002000", "reg=0", f"dma={PROBE}")
    assert reg["reg"] == "none"
    assert window(dma) == Window(0x01000000, 0x21000000, 0x01000000)


def test_dma_that_stops_on_the_way_up_reaches_nothing(ask):
    _, step = ask("shapes", "open=/dead-end/bus/device", f"dma={PROBE}")
    assert window(step) is None


def test_the_spaces_of_a_pci_bus_are_kept_apart(ask):
    """The same number in configuration space, I/O and memory; the two kinds of memory are one space."""
    _, *steps, _, bus = ask("shapes", "open=/outer/pci/device@0", *(f"reg={index}" for index in range(4)),
                            "open=/outer/pci", "bus=0,0x100,0x100")
    assert [number(step["reg"]) for step in steps] == [None, 0xE0010100, 0xE0020100, 0xE0020100]
    assert number(bus["address"]) == 0xE0020100


def test_a_pci_device_can_have_a_64_bit_bus_address(ask):
    _, step = ask("shapes", "open=/outer/pci/device@0", f"dma={PROBE}")
    assert window(step) == Window(0x01000000, 0x21000000, 0x8_01000000)


def test_the_end_of_the_32_bit_space(ask):
    """Registers up to its last byte, none past it; a window that reaches 4 GiB ends at 0xffffffff."""
    _, last, past, dma = ask("shapes", "open=/top/device@fffc", "reg=0", "reg=1", "dma=0x80000000,0x1000")
    assert (number(last["reg"]), number(past["reg"])) == (0xFFFFFFFC, None)
    assert window(dma) == Window(0x80000000, 0xFFFFFFFF, 0)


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


@pytest.mark.parametrize("node", ["bus@4000", "controller@1000", "device@0", "nothing"])
def test_only_a_pci_host_bridge_has_pins(ask, node):
    assert _wired(ask, node, "pin=0,1") == [NOTHING]


def test_memory_outside_every_record_is_out_of_reach(ask):
    """Chip RAM on the new form, which needs a bounce (R5); memory above 1 GiB behind /soc; a span over the end."""
    _, chip, _, above, over = ask("cm4-guest", "alias=ethernet0", "dma=0x1000,0x100", "symbol=vchiq",
                                  "dma=0x40000000,0x100", "dma=0x3ffff000,0x1001")
    assert [window(step) for step in (chip, above, over)] == [None, None, None]


def test_a_reg_record_or_interrupt_that_is_not_there_has_no_answer(ask):
    _, reg, irq = ask("cm4", "alias=ethernet0", "reg=1", "irq=2")
    assert (reg["reg"], irq["irq"]) == ("none", "none")


def test_lookups_that_find_nothing_answer_nothing(ask):
    missed = ask("cm4", "alias=nothing", "symbol=nothing", "phandle=0xfffffff0", "open=/soc/nothing", "open=soc")
    assert [step["node"] for step in missed] == ["(null)"] * len(missed)


def test_questions_about_no_node_answer_nothing(ask):
    _, compatible, cell, reg, irq, interrupt, dma, dma32 = ask(
        "cm4", "open=/nothing", "compatible=simple-bus", "cell=phandle", "reg=0", "irq=0", "interrupt=0",
        f"dma={PROBE}", f"dma32={PROBE}")
    assert (compatible["compatible"], cell["cell"]) == ("no", "0xffffffff")
    assert (reg["reg"], irq["irq"], line(interrupt)) == ("none", "none", None)
    assert (window(dma), window(dma32)) == (None, None)


def test_any_whole_entry_of_compatible_matches_and_no_part_of_one(ask):
    _, *steps = ask("cm4", "alias=pcie0", "compatible=brcm,bcm2711-pcie", "compatible=brcm,bcm7445-pcie",
                    "compatible=brcm,bcm7445", "compatible=pcie")
    assert [step["compatible"] for step in steps] == ["yes", "yes", "no", "no"]


@pytest.mark.parametrize("tree, base, size", [("cm4", "0x32000000", "0x02000000"), ("pi5", "0x3c000000", "0x02000000"),
                                              ("pi3", "none", "none")])
def test_the_rtg_memory_is_found_where_emu68_sets_it(ask, tree, base, size):
    (step,) = ask(tree, "region=vc4-mem")
    assert (step["base"], step["size"]) == (base, size)


# The RAM Emu68 keeps back (5.6): base, size and how it is mapped. Today's form does not say the last; for the
# camera buffer Emu68 builds differ, and the answer is the mapping that asks more of a driver.
CMA, RTG, UNICAM = "emu68,cma", "emu68,rtg-memory", "emu68,unicam-memory"
CM4_REGIONS = {CMA: (0x31C00000, 0x00200000, "uncached"), RTG: (0x32000000, 0x02000000, "write-through"), UNICAM: None}
PI5_REGIONS = {CMA: (0x3BA00000, 0x00400000, "uncached"), RTG: (0x3C000000, 0x02000000, "write-through"), UNICAM: None}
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


# What Emu68 and the firmware keep of a controller (5.7).

def _free(ask, tree: str, find: str, question: str, *numbers: int) -> list[int]:
    """Those of the pins or channels a driver may take."""
    steps = ask(tree, find, *(f"{question}={number}" for number in numbers))[1:]
    return [number for number, step in zip(numbers, steps) if step["free"] == "yes"]


@pytest.mark.parametrize("tree, find, pins, free", [
    ("cm4-guest", "alias=gpio", (0, 5, 27, 28, 29, 30, 46, 57), [30, 46, 57]),      # genet's start at 46
    ("pi3-guest", "alias=gpio", (0, 5, 27, 28, 29, 30, 53), [30, 53]),
    ("pi5-guest", "symbol=rp1_gpio", (0, 14, 27, 28, 32, 53), [28, 32, 53]),        # 28: the slot's power
    # An Emu68 that does not say what it holds
    ("cm4", "alias=gpio", (0, 29, 30), [0, 29, 30]),
    ("pi3", "alias=gpio", (0, 29, 30), [0, 29, 30]),
    ("pi5", "symbol=rp1_gpio", (0, 27, 28), [0, 27, 28]),
    ("shapes", "open=/markings/pins-two", (0, 3, 4, 11, 12, 13, 14), [4, 11, 14]),
    ("shapes", "open=/markings/pins-end", (0, 15, 0xFFFFFFEF, 0xFFFFFFF0, 0xFFFFFFFF), [0, 15, 0xFFFFFFEF]),
    ("shapes", "open=/markings/pins-odd", (4, 5, 6, 9), [4, 6, 9]),
    ("shapes", "open=/markings/pins-none", (0,), [0]),
])
def test_a_pin_is_free_unless_the_controller_lists_it(ask, tree, find, pins, free):
    assert _free(ask, tree, find, "pin-free", *pins) == free


CM4_FIRMWARE = [0, 2, 4, 5, 6, 7, 8, 9, 10]     # brcm,dma-channel-mask = <0x7f5>: 1 and 3 are the firmware's


@pytest.mark.parametrize("tree, find, channels, free", [
    ("pi5-guest", "symbol=rp1_dma", range(8), [0, 2, 3, 4, 5, 6]),      # the RP1's channels 2 and 8
    ("pi5", "symbol=rp1_dma", range(8), list(range(8))),                # no marking
    ("cm4", "phandle=0x0c", range(12), CM4_FIRMWARE),
    ("cm4-guest", "phandle=0x0c", range(12), CM4_FIRMWARE),
    ("cm4-guest", "symbol=dma40", range(11, 15), [12, 13]),             # it counts as the SoC does
    ("shapes", "open=/markings/channels-two", (0, 1, 31, 32, 62, 63, 64), [0, 63]),
    ("shapes", "open=/markings/channels-both", (0, 1), [0]),
    ("shapes", "open=/markings/channels-none", (0, 32), []),
])
def test_a_channel_is_free_if_the_mask_has_it_or_there_is_none(ask, tree, find, channels, free):
    assert _free(ask, tree, find, "channel-free", *channels) == free


def test_a_controller_that_is_not_there_has_nothing_free(ask):
    _, pin, channel = ask("cm4", "open=/nothing", "pin-free=30", "channel-free=0")
    assert (pin["free"], channel["free"]) == ("no", "no")


@pytest.mark.parametrize("find", ["symbol=pio", "symbol=mip0", "symbol=pcie2", "symbol=uart10"])
def test_what_emu68_keeps_whole_on_a_pi5_is_not_available(ask, find):
    """The block that runs the PiStorm bus, the RP1's interrupt controller and root port, and the log's UART."""
    today, new = (ask(tree, find, "available") for tree in ("pi5", "pi5-guest"))
    assert today[0]["node"] == new[0]["node"] != "(null)"
    assert (today[1]["available"], new[1]["available"]) == ("yes", "no")


def test_only_the_new_form_carries_the_flag(ask):
    flags = {tree: ask(tree, "guest")[0]["guest"] for tree in TREES}
    assert flags == {tree: "yes" if tree.endswith("-guest") else "no" for tree in TREES}


# What every print and every wait reads, whatever the driver: the clock and the debug port (9.7).

@pytest.mark.parametrize("tree, address", [
    ("cm4", 0xF2003000), ("cm4-guest", 0xF2003000), ("pi3", 0xF2003000), ("pi3-guest", 0xF2003000),
    ("pi5", 0xF2003000),            # its ranges lead nowhere: where every older Emu68 has the timer
    ("pi5-guest", 0xF4003000),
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
