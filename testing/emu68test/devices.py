# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
"""
devices.py - what the device tree contract says of the boards' trees
(tests/trees/ of emu68-common, installed beside this package): for every
device our drivers use, its 68k register addresses, its interrupts and the
memory it reaches by DMA; the pins and the window of the PCIe slots; the
nodes a lookup by name finds.

One copy for every suite that asks the trees, whoever answers: emu68-common's
helpers (tests/logic/test_devtree.py) and the calls of devicetree.resource
(that repository's tests/). A tree comes in two forms, today's and the new one
(<board>-guest). The addresses given for today's form are what a helper makes
of it in its legacy mode; the resource has none.
"""
from __future__ import annotations

from dataclasses import dataclass

RP1 = "/axi/pcie@1000120000/rp1"
VC7 = "/soc@107c000000"


@dataclass(frozen=True)
class Window:
    """A range of 68k memory a device reaches, [start, end), and the address it uses for the start."""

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
    dma: tuple[Window | None, ...] = ()     # all of them, for a device whose DMA a driver of ours sets up
    lines: tuple[Line, ...] = ()        # as irq, for whatever controller: asked where that is no GIC, and of one that is


# The windows. R5: a root-level bus reaches from the start of /memory to its end, or to the bus's own limit. On a
# tree in today's form the legacy mode cuts to /memory (8.1), so both forms give the same.
CM4_SOC = (Window(0x01000000, 0x40000000, 0xC1000000),)     # 1 GiB, seen 0xc0000000 higher
CM4_RAM = (Window(0x01000000, 0x79800000, 0x01000000),)
CM4_GUEST_RAM = (Window(0x01000000, 0x78800000, 0x01000000),)     # a newer Emu68, which keeps 16 MiB more for itself
PI5_RAM = (Window(0x01000000, 0x78000000, 0x01000000),)
PI5_RP1 = (Window(0x01000000, 0x78000000, 0x10_01000000),   # the RP1's bus has the RAM at two addresses
           Window(0x01000000, 0x78000000, 0x01000000))
PI3_SOC = (Window(0x01000000, 0x3B400000, 0xC1000000),)
PI3_REGIONS_SOC = (Window(0x01000000, 0x3A600000, 0xC1000000),)   # to the end of the last region, above /memory
# On a guest tree the registers follow, at their 68k addresses: the firmware's records for them, cut to what Emu68 maps.
CM4_GUEST_SOC = (*CM4_SOC, Window(0xFC000000, 0xFE000000, 0x7C000000), Window(0xF2000000, 0xF3800000, 0x7E000000))
CM4_GUEST_SCB = (*CM4_GUEST_RAM,                                    # /scb has them at two addresses
                 Window(0xFC000000, 0xFE000000, 0x4_7C000000), Window(0xF2000000, 0xF3800000, 0x4_7E000000),
                 Window(0xFC000000, 0xFE000000, 0xFC000000), Window(0xF2000000, 0xF3800000, 0xFE000000),
                 Window(0xFE800000, 0xFF000000, 0xFF800000))
PI5_GUEST_AXI = (*PI5_RAM,
                 Window(0xF6000000, 0xF8000000, 0x10_00000000), Window(0xF2C00000, 0xF2C04000, 0x10_02000000),
                 Window(0xF2C04000, 0xF2C0A000, 0x10_02008000), Window(0xF2C0C000, 0xF2C0D000, 0x10_02030000),
                 Window(0xF4000000, 0xF6000000, 0x10_7C000000), Window(0xF2480000, 0xF2483000, 0x10_7FFF9000),
                 Window(0x80000000, 0xB0000000, 0x1B_00000000), Window(0xF3000000, 0xF3400000, 0x1F_00000000))
PI5_GUEST_RP1 = (*PI5_RP1, Window(0xF3000000, 0xF3400000, 0xC0_40000000))   # its own registers
PI3_REGISTERS = (Window(0xF2000000, 0xF3000000, 0x7E000000),)
UNREACHED = (None,)     # asked, and there is none


def lines(controller: str, *specifiers: tuple[int, ...]) -> tuple[Line, ...]:
    """A device's interrupts, all at one controller."""
    return tuple(Line(controller, specifier) for specifier in specifiers)


CM4_GIC = "interrupt-controller@40041000"       # <type number flags>
PI3_ARMCTRL = "interrupt-controller@7e00b200"   # <bank line>

CM4_VCHIQ = "find=brcm,bcm2711-vchiq"           # as vchiq.device looks it up
PI3_VCHIQ = "find=brcm,bcm2836-vchiq"
CM4_HEVC = "find=brcm,bcm2711-hevc-dec"         # as rpivid.codec does
PI5_HEVC = "find=brcm,bcm2712-hevc-dec"
CM4_XHCI = "find=generic-xhci"


def cm4_both(reach: tuple[Window, ...]) -> tuple[Device, ...]:
    """The same on both forms of the CM4's tree but for dma-ranges: the first window of /soc never moves."""
    return (
        Device("vchiq", CM4_VCHIQ, "brcm,bcm2711-vchiq", (0xF200B840,), (66,), reach,
               lines(CM4_GIC, (0, 34, 4))),
        Device("mailbox", "alias=mailbox", "brcm,bcm2835-mbox", (0xF200B880,), (65,), reach),
        Device("gpio", "alias=gpio", "brcm,bcm2711-gpio", (0xF2200000,), (145, 146)),
        Device("uart", "alias=uart0", "arm,pl011", (0xF2201000,), (153,)),
        Device("timer", "open=/soc/timer@7e003000", "brcm,bcm2835-system-timer", (0xF2003000,), (96, 97, 98, 99)),
    )


PI5_COMPATIBLE_XHCI = "snps,dwc3"


def pi5_old(gic: tuple[int | None, ...]) -> tuple[Device, ...]:
    """A Pi 5 with an Emu68 that does not set guest-ranges: the addresses of pi5-guest, but for the GIC's in a beta."""
    return (
        Device("gic", "phandle=1", "arm,gic-400", gic, (25,)),
        # By its path: until mailbox.resource finds this node, the alias leads to /emu68/bcm2712-mbox (8.4)
        Device("mailbox", f"open={VC7}/mailbox@7c013880", "brcm,bcm2835-mbox", (0xF4013880,), (65,), UNREACHED),
        Device("timer", f"open={VC7}/timer@7c003000", "brcm,bcm2835-system-timer", (0xF4003000,), (96, 97, 98, 99)),
        Device("sd", "alias=mmc0", "brcm,bcm2712-sdhci", (0xF6FFF000, 0xF6FFF400), (305,), UNREACHED),
        Device("reset", f"open={VC7}/reset-controller@1504318", "brcm,brcmstb-reset", (0xF7504318,)),
        Device("rescal", f"open={VC7}/reset-controller@119500", "brcm,bcm7216-pcie-sata-rescal", (0xF6119500,)),
        Device("pcie1", "open=/axi/pcie@1000110000", "brcm,bcm2712-pcie", (0xF6110000,), (255, 256), PI5_RAM),
        Device("hevc", PI5_HEVC, "raspberrypi,hevc-dec", (0xF6800000, 0xF6840000), (130,), PI5_RAM),
        Device("rp1-xhci0", f"open={RP1}/usb@200000", PI5_COMPATIBLE_XHCI, (0xF3200000,), (None,), PI5_RP1,
               lines("rp1", (31, 1))),
        Device("rp1-xhci1", f"open={RP1}/usb@300000", PI5_COMPATIBLE_XHCI, (0xF3300000,), (None,), PI5_RP1,
               lines("rp1", (36, 1))),
        Device("rp1-gpio", f"open={RP1}/gpio@d0000", "raspberrypi,rp1-gpio", (0xF30D0000, 0xF30E0000, 0xF30F0000), (None,),
               lines=lines("rp1", (0, 4), (1, 4), (2, 4))),
    )


DEVICES: dict[str, tuple[Device, ...]] = {
    "cm4": (
        *cm4_both(CM4_SOC),
        Device("gic", "phandle=1", "arm,gic-400", (0xF5841000, 0xF5842000), (25,)),
        Device("genet", "alias=ethernet0", "brcm,bcm2711-genet-v5", (0xF7580000,), (189, 190), CM4_RAM),
        Device("xhci", CM4_XHCI, "generic-xhci", (0xF89C0000,), (208,), CM4_RAM),
        Device("pcie", "alias=pcie0", "brcm,bcm2711-pcie", (0xF7500000,), (179, 180), CM4_RAM),
        Device("hevc", CM4_HEVC, "raspberrypi,hevc-dec", (0xF8B00000, 0xF8B10000), (130,), CM4_RAM),
        # Its bus is not one an old Emu68 rewrote (8.1): the host address there is no answer
        Device("sd", "alias=mmc0", "brcm,bcm2711-emmc2", (None,), (158,), CM4_RAM),
    ),
    "cm4-guest": (
        *cm4_both(CM4_GUEST_SOC),
        Device("gic", "phandle=1", "arm,gic-400", (0xFE841000, 0xFE842000), (25,)),
        Device("genet", "alias=ethernet0", "brcm,bcm2711-genet-v5", (0xFD580000,), (189, 190), CM4_GUEST_SCB),
        Device("xhci", CM4_XHCI, "generic-xhci", (0xF29C0000,), (208,), CM4_GUEST_SCB),
        Device("pcie", "alias=pcie0", "brcm,bcm2711-pcie", (0xFD500000,), (179, 180), CM4_GUEST_SCB),
        Device("hevc", CM4_HEVC, "raspberrypi,hevc-dec", (0xF2B00000, 0xF2B10000), (130,), CM4_GUEST_SCB),
        Device("sd", "alias=mmc0", "brcm,bcm2711-emmc2", (0xF2340000,), (158,), CM4_GUEST_RAM),
    ),
    # No ranges of the beta's tree lead to a 68k address, but it lists the blocks Emu68 maps (8.1). The GIC lies in
    # none of them.
    "pi5": pi5_old((None, None)),
    # Emu68 26.0 has 68k addresses in the ranges of /soc@107c000000, the GIC's too
    "pi5-v26": pi5_old((0xF2480000, 0xF2481000)),
    # An RP1 interrupt is no GIC number: section 6 routes it (step 4e; xHCI 0, line 31, ends at GIC 191).
    "pi5-guest": (
        Device("gic", "phandle=1", "arm,gic-400", (0xF2480000, 0xF2481000), (25,)),
        Device("mailbox", f"open={VC7}/mailbox@7c013880", "brcm,bcm2835-mbox", (0xF4013880,), (65,), PI5_RAM),
        Device("timer", f"open={VC7}/timer@7c003000", "brcm,bcm2835-system-timer", (0xF4003000,), (96, 97, 98, 99)),
        Device("reset", f"open={VC7}/reset-controller@1504318", "brcm,brcmstb-reset", (0xF7504318,)),
        Device("rescal", f"open={VC7}/reset-controller@119500", "brcm,bcm7216-pcie-sata-rescal", (0xF6119500,)),
        Device("pcie1", "open=/axi/pcie@1000110000", "brcm,bcm2712-pcie", (0xF6110000,), (255, 256), PI5_GUEST_AXI),
        Device("hevc", PI5_HEVC, "raspberrypi,hevc-dec", (0xF6800000, 0xF6840000), (130,), PI5_GUEST_AXI),
        Device("rp1-xhci0", f"open={RP1}/usb@200000", PI5_COMPATIBLE_XHCI, (0xF3200000,), (None,), PI5_GUEST_RP1,
               lines("rp1", (31, 1))),
        Device("rp1-xhci1", f"open={RP1}/usb@300000", PI5_COMPATIBLE_XHCI, (0xF3300000,), (None,), PI5_GUEST_RP1,
               lines("rp1", (36, 1))),
        Device("rp1-gpio", f"open={RP1}/gpio@d0000", "raspberrypi,rp1-gpio", (0xF30D0000, 0xF30E0000, 0xF30F0000), (None,),
               lines=lines("rp1", (0, 4), (1, 4), (2, 4))),
        Device("sd", "alias=mmc0", "brcm,bcm2712-sdhci", (0xF6FFF000, 0xF6FFF400), (305,), PI5_RAM),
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
for pi3, reach in (("pi3", PI3_SOC), ("pi3-guest", PI3_REGIONS_SOC + PI3_REGISTERS)):
    DEVICES[pi3] = (
        *PI3_BOTH,
        Device("vchiq", PI3_VCHIQ, "brcm,bcm2835-vchiq", (0xF200B840,), (None,), reach,
               lines(PI3_ARMCTRL, (0, 2))),
        Device("mailbox", "alias=mailbox", "brcm,bcm2835-mbox", (0xF200B880,), (None,), reach,
               lines(PI3_ARMCTRL, (0, 1))),
    )

# The interrupt pins of a PCIe slot: the tree, the host bridge, the GIC number of INTA, the controller.
SLOT_PINS = [
    ("cm4", "/scb/pcie@7d500000", 175, CM4_GIC),
    ("cm4-guest", "/scb/pcie@7d500000", 175, CM4_GIC),
    ("pi5", "/axi/pcie@1000110000", 251, "interrupt-controller@7fff9000"),
    ("pi5-guest", "/axi/pcie@1000110000", 251, "interrupt-controller@7fff9000"),
]

# From an address on a bus to the 68k's: the tree, the bus, "high,low,length" there, the 68k address.
BRIDGE_WINDOWS = [
    ("cm4-guest", "/scb/pcie@7d500000", "0,0xc0000000,0x4000000", 0xF8000000),
    ("cm4-guest", "/scb", "6,0,0x4000000", 0xF8000000),
    ("pi5-guest", "/axi/pcie@1000110000", "0,0xc0000000,0x30000000", 0x80000000),
    ("pi5-guest", "/axi", "0x1b,0,0x30000000", 0x80000000),
    # An old Emu68: the record leads above 4 GiB, and that is how the PCIe module knows (8.1)
    ("cm4", "/scb/pcie@7d500000", "0,0xc0000000,0x4000000", None),
    ("cm4", "/scb", "6,0,0x4000000", None),
    ("pi5", "/axi", "0x1b,0x80000000,0x30000000", None),
]

# Lookups by name: the tree, the name, the nodes a driver may take, those whose status forbids it.
LOOKUPS = [
    ("cm4", "brcm,bcm2711-vchiq", {"mailbox@7e00b840"}, set()),                     # no status
    ("cm4", "generic-xhci", {"xhci@7e9c0000"}, set()),                              # "okay"
    ("cm4", "raspberrypi,hevc-dec", {"codec@7eb10000"}, set()),                     # not its first name
    ("cm4", "brcm,bcm2835-system-timer", set(), {"timer@7e003000"}),                # Linux does not use it (8.1)
    ("pi3", "brcm,bcm2835-system-timer", set(), {"timer@7e003000"}),
    ("cm4-guest", "brcm,bcm2835-system-timer", {"timer@7e003000"}, set()),          # "okay": Emu68 sets it (R8)
    ("pi3-guest", "brcm,bcm2835-system-timer", {"timer@7e003000"}, set()),
    ("pi5", "brcm,bcm2835-system-timer", {"timer@7c003000"}, set()),
    ("pi5", "brcm,bcm2712-pcie", {"pcie@1000110000", "pcie@1000120000"}, {"pcie@1000100000"}),
    ("pi5-guest", "brcm,bcm2712-pcie", {"pcie@1000110000"}, {"pcie@1000100000", "pcie@1000120000"}),    # Emu68's own
    ("pi5-guest", "snps,dwc3", {"usb@200000", "usb@300000"}, set()),                # below the reserved bridge (R8)
    ("pi5", "raspberrypi,rp1-pwm", {"pwm@9c000"}, {"pwm@98000"}),
    ("pi5-guest", "raspberrypi,rp1-pwm", set(), {"pwm@98000", "pwm@9c000"}),        # the fan is Emu68's (5.7)
    ("cm4", "brcm,bcm2711", {""}, set()),                                           # the root
    ("cm4", "brcm,bcm2711-vch", set(), set()),                                      # a part of a name
    ("shapes", "test,common", {"device@0", "device@100001000"}, {"device@100002000"}),      # none, "ok"; "fail"
]
