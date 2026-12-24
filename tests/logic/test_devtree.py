# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
"""The device tree helpers (include/devtree.h) over the trees in tests/trees/, as LogicDevtree runs them
under vamos: for every device our drivers use, its 68k register addresses, its interrupts and the memory it
reaches by DMA.

What a test expects is what the device tree contract says
(emu68-driver-stack/docs/devicetree-contract-proposal.md), not what the helpers answer today. A tree comes in
two forms: today's, as an Emu68 in use hands it over (section 8.1 says what a helper makes of it), and the new
form (section 5.5, <board>-guest). Where the helpers do not get there yet, GAPS names the step of section 9.2
that closes the gap. Its test is expected to fail, and fails the run once it passes: the step then takes the
entry out."""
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
class Device:
    """A device: how a driver finds it, and what the contract says of it. None: no answer, or no such record."""

    name: str
    find: str                       # the step that chooses its node
    compatible: str
    reg: tuple[int | None, ...]     # one per "reg" record asked for
    irq: tuple[int | None, ...] = ()    # GIC numbers, one per "interrupts" entry asked for
    dma: tuple[Window | None, ...] = ()     # one, for a device whose DMA a driver of ours sets up


# The windows. R5: a root-level bus reaches from the start of /memory to its end, or to the bus's own limit. On a
# tree in today's form the legacy mode cuts to /memory (8.1), so both forms give the same.
CM4_SOC = (Window(0x01000000, 0x40000000, 0xC1000000),)     # 1 GiB, seen 0xc0000000 higher
CM4_RAM = (Window(0x01000000, 0x79800000, 0x01000000),)
PI5_RAM = (Window(0x01000000, 0x79000000, 0x01000000),)
PI5_RP1 = (Window(0x01000000, 0x79000000, 0x10_01000000),)
PI3_SOC = (Window(0x01000000, 0x3B400000, 0xC1000000),)
UNREACHED = (None,)

# The same on both forms of the CM4's tree: Emu68 rewrote /soc already.
CM4_BOTH = (
    Device("gic", "phandle=1", "arm,gic-400", (0xF5841000, 0xF5842000), (25,)),
    Device("vchiq", "symbol=vchiq", "brcm,bcm2711-vchiq", (0xF200B840,), (66,), CM4_SOC),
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
        Device("rp1-xhci0", "symbol=rp1_usb0", PI5_COMPATIBLE_XHCI, (None,), (None,), PI5_RP1),
        Device("rp1-xhci1", "symbol=rp1_usb1", PI5_COMPATIBLE_XHCI, (None,), (None,), PI5_RP1),
        Device("rp1-gpio", "symbol=rp1_gpio", "raspberrypi,rp1-gpio", (None, None, None), (None,)),
    ),
    # An RP1 interrupt is no GIC number: section 6 routes it (step 4e; xHCI 0 ends at GIC 191).
    "pi5-guest": (
        Device("gic", "phandle=1", "arm,gic-400", (0xF2480000, 0xF2481000), (25,)),
        Device("mailbox", "alias=mailbox", "brcm,bcm2835-mbox", (0xF4013880,), (65,), UNREACHED),
        Device("timer", f"open={VC7}/timer@7c003000", "brcm,bcm2835-system-timer", (0xF4003000,), (96, 97, 98, 99)),
        Device("reset", "symbol=bcm_reset", "brcm,brcmstb-reset", (0xF7504318,)),
        Device("rescal", "symbol=pcie_rescal", "brcm,bcm7216-pcie-sata-rescal", (0xF6119500,)),
        Device("pcie1", "symbol=pcie1", "brcm,bcm2712-pcie", (0xF6110000,), (255, 256), PI5_RAM),
        Device("hevc", "symbol=hevc_dec", "raspberrypi,hevc-dec", (0xF6800000, 0xF6840000), (130,), PI5_RAM),
        Device("rp1-xhci0", "symbol=rp1_usb0", PI5_COMPATIBLE_XHCI, (0xF3200000,), (None,), PI5_RP1),
        Device("rp1-xhci1", "symbol=rp1_usb1", PI5_COMPATIBLE_XHCI, (0xF3300000,), (None,), PI5_RP1),
        Device("rp1-gpio", "symbol=rp1_gpio", "raspberrypi,rp1-gpio", (0xF30D0000, 0xF30E0000, 0xF30F0000), (None,)),
        # No driver of ours uses it: it is the one device directly under the root
        Device("hvs", "open=/hvs@107c580000", "brcm,bcm2712-hvs", (0xF4580000,)),
    ),
}
# A Pi 3 has no GIC, so no number to answer. Its /soc is the same in both forms but for dma-ranges.
DEVICES["pi3"] = DEVICES["pi3-guest"] = (
    Device("vchiq", "symbol=vchiq", "brcm,bcm2835-vchiq", (0xF200B840,), (None,), PI3_SOC),
    Device("mailbox", "alias=mailbox", "brcm,bcm2835-mbox", (0xF200B880,), (None,), PI3_SOC),
    Device("gpio", "alias=gpio", "brcm,bcm2835-gpio", (0xF2200000,), (None,)),
    Device("uart", "alias=uart0", "arm,pl011", (0xF2201000,), (None,)),
    Device("timer", "open=/soc/timer@7e003000", "brcm,bcm2835-system-timer", (0xF2003000,), (None,)),
)

RP1_DEVICES = ("rp1-xhci0", "rp1-xhci1", "rp1-gpio")


def _gaps() -> dict[tuple[str, str, str], str]:
    """The known gaps: (tree, device, fact) -> the step of section 9.2 that closes it, and what is wrong."""
    gaps = {("cm4", "sd", "reg"): "1b: /emmc2bus is not rewritten, and its host address is taken for a 68k one",
            ("pi5-guest", "hvs", "reg"): "1b: the root has no ranges, which is taken for a bus that maps nothing"}
    for tree in ("pi5", "pi5-guest"):
        for device in RP1_DEVICES:
            gaps[tree, device, "reg"] = "1b: the walk stops after one level, with a PCI address"
            gaps[tree, device, "irq"] = "1c: the RP1's own number is taken for a GIC number"
        for device in RP1_DEVICES[:2]:
            gaps[tree, device, "dma"] = "1b: the walk stops after one level, and the bus address needs 64 bits"
    for tree in ("pi3", "pi3-guest"):
        for device in DEVICES[tree]:
            gaps[tree, device.name, "irq"] = "1c: the armctrl controller's number is taken for a GIC number"
    for tree in ("cm4", "pi5", "pi3"):
        for device in DEVICES[tree]:
            if device.dma not in ((), UNREACHED):
                gaps.setdefault((tree, device.name, "dma"), "1b: no legacy mode that cuts the window to /memory")
    return gaps


GAPS = _gaps()


def cases() -> list:
    """Every fact of every device in every tree, a known gap marked as expected to fail."""
    found = []
    for tree, devices in DEVICES.items():
        for device in devices:
            for fact in ("compatible", "reg", "irq", "dma"):
                if not getattr(device, fact):
                    continue
                gap = GAPS.get((tree, device.name, fact))
                marks = [pytest.mark.xfail(reason=gap, strict=True, raises=AssertionError)] if gap else []
                found.append(pytest.param(tree, device, fact, marks=marks, id=f"{tree}-{device.name}-{fact}"))
    return found


@pytest.fixture(scope="session")
def blobs(tmp_path_factory) -> Path:
    """The trees as blobs, in one directory. Without dtc the tests fail: a tool that is missing proves nothing."""
    if shutil.which("dtc") is None:
        pytest.fail("dtc is not installed (Debian and Ubuntu: device-tree-compiler)")
    where = tmp_path_factory.mktemp("trees")
    for tree in TREES:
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
    """What a dma= step printed."""
    assert step["bus"] == step["address"], "DT_GetDmaWindow() and DT_GetDmaAddress() disagree"
    if step["bus"] == "none":
        return None
    return Window(number(step["start"]), number(step["end"]), number(step["bus"]))


def _asked(ask, tree: str, device: Device) -> dict[str, object]:
    """One run of LogicDevtree for a device: all its facts."""
    regs, irqs = len(device.reg), len(device.irq)
    found, compatible, *rest = ask(tree, device.find, f"compatible={device.compatible}",
                                   *(f"reg={index}" for index in range(regs)),
                                   *(f"irq={index}" for index in range(irqs)),
                                   *(f"dma={PROBE}" for _ in device.dma))
    return {"node": found["node"], "compatible": compatible["compatible"],
            "reg": tuple(number(step["reg"]) for step in rest[:regs]),
            "irq": tuple(number(step["irq"]) for step in rest[regs:regs + irqs]),
            "dma": tuple(window(step) for step in rest[regs + irqs:])}


# "device" is the harness's name for a real Amiga, so the one asked about is the subject.
@pytest.mark.parametrize("tree, subject, fact", cases())
def test_a_device_reads_as_the_contract_says(answers, tree, subject, fact):
    answer = answers(tree, subject)
    if answer["node"] == "(null)":      # not an AssertionError, which a known gap would take for its own
        raise LookupError(f"{tree}: {subject.find} finds no node")
    expected = "yes" if fact == "compatible" else getattr(subject, fact)
    assert answer[fact] == expected


def test_every_known_gap_names_a_fact_that_is_asserted():
    asserted = {(tree, device.name, fact) for tree, devices in DEVICES.items() for device in devices
                for fact in ("reg", "irq", "dma") if getattr(device, fact)}
    assert set(GAPS) <= asserted


def test_a_pci_device_on_the_cm4_reaches_memory_through_the_bridge(ask):
    """The new form's inbound window, PCI address = 68k address (R6), from the bridge's own dma-ranges."""
    _, step = ask("cm4-guest", "open=/scb/pcie@7d500000/pci@0,0", f"dma={PROBE}")
    assert number(step["bus"]) == 0x01000000


@pytest.mark.xfail(reason="1b: the bridge's window is not cut by /scb's dma-ranges above it", strict=True,
                   raises=AssertionError)
def test_a_pci_device_on_the_cm4_reaches_exactly_the_ram(ask):
    _, step = ask("cm4-guest", "open=/scb/pcie@7d500000/pci@0,0", f"dma={PROBE}")
    assert window(step) == CM4_RAM[0]


@pytest.mark.xfail(reason="1b: the bus address needs 64 bits", strict=True, raises=AssertionError)
def test_a_pci_device_on_todays_cm4_tree_reaches_memory_where_the_firmware_put_it(ask):
    """The standard walk's answer; the override to PCI address = 68k address is the PCIe module's (8.1)."""
    _, step = ask("cm4", "open=/scb/pcie@7d500000/pci@0,0", f"dma={PROBE}")
    assert number(step["bus"]) == 0x4_01000000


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
    _, compatible, cell, reg, irq, dma = ask("cm4", "open=/nothing", "compatible=simple-bus", "cell=phandle", "reg=0",
                                             "irq=0", f"dma={PROBE}")
    assert (compatible["compatible"], cell["cell"]) == ("no", "0xffffffff")
    assert (reg["reg"], irq["irq"], window(dma)) == ("none", "none", None)


def test_any_whole_entry_of_compatible_matches_and_no_part_of_one(ask):
    _, *steps = ask("cm4", "alias=pcie0", "compatible=brcm,bcm2711-pcie", "compatible=brcm,bcm7445-pcie",
                    "compatible=brcm,bcm7445", "compatible=pcie")
    assert [step["compatible"] for step in steps] == ["yes", "yes", "no", "no"]


@pytest.mark.parametrize("tree, base, size", [("cm4", "0x32000000", "0x02000000"), ("pi5", "0x3c000000", "0x02000000"),
                                              ("pi3", "none", "none")])
def test_the_rtg_memory_is_found_where_emu68_sets_it(ask, tree, base, size):
    (step,) = ask(tree, "region=vc4-mem")
    assert (step["base"], step["size"]) == (base, size)


def test_only_the_new_form_carries_the_flag(ask):
    flags = {tree: ask(tree, "open=/emu68", "cell=guest-ranges")[1]["cell"] for tree in TREES}
    assert flags == {tree: "0x00000001" if tree.endswith("-guest") else "0xffffffff" for tree in TREES}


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
