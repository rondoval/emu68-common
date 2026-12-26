/* SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+ */
#ifndef DEV_TREE_H
#define DEV_TREE_H

#ifdef __INTELLISENSE__
#include <clib/devicetree_protos.h>
#else
#include <proto/devicetree.h>
#endif

#include <types.h>

/*
 * Helpers on top of devicetree.resource.
 *
 * The resource: the caller opens it once, checks it, and passes it in.  With
 * __NOLIBBASE__ that is the local its own DT_ calls already go through:
 *
 *     APTR DeviceTreeBase = OpenResource((CONST_STRPTR) "devicetree.resource");
 *
 * A NULL key is accepted by every helper and reads as "nothing there": the
 * default, NULL or -1 comes back.
 */

/* The big-endian cells at @ptr as one number, most significant cell first.  Holds two cells. */
u64 DT_GetNumber(const __be32 *ptr, u32 cells);

/* The first cell of a property of @key, in CPU order; @def_val if it is missing or shorter than a cell. */
u32 DT_GetPropertyValueULONG(APTR DeviceTreeBase, APTR key, const char *propname, u32 def_val);

/*
 * Whether a node is compatible with @name: its "compatible" property is a list
 * of strings, most specific first (the Pi 4's GPIO: "brcm,bcm2711-gpio", then
 * "brcm,bcm2835-gpio"), and any whole entry may match.  Comparing the property
 * as one string sees only the first entry.  FALSE if the node has no such
 * property; an entry cut off by the end of the property matches nothing.
 */
BOOL DT_IsCompatible(APTR DeviceTreeBase, APTR key, CONST_STRPTR name);

/*
 * Whether a driver may take the node: its "status" is absent or "okay".  The
 * node's own status alone counts: Emu68 marks a bus it keeps for itself as
 * "reserved", and the devices below it stay free.  FALSE for a NULL key.
 */
BOOL DT_IsAvailable(APTR DeviceTreeBase, APTR key);

/* Which nodes a lookup takes. */
enum dt_status_test
{
	DT_STATUS_OKAY, /* only those DT_IsAvailable() lets a driver take */
	DT_STATUS_ANY,	/* also a "disabled" one, for a device that works although Linux does not use it */
};

/*
 * The next node that is compatible with @name (DT_IsCompatible()), after the
 * node @after; NULL as @after starts at the root.  NULL if there is no further
 * one.  Every node comes once; the order is the resource's, not that of the
 * tree's source.  An alias tells equal devices apart, not the order.
 */
APTR DT_FindCompatible(APTR DeviceTreeBase, APTR after, CONST_STRPTR name, enum dt_status_test status);

/*
 * Whether Emu68 says that every address at the root of the tree is a 68k address
 * ("guest-ranges" in /emu68).  Without it the tree comes from an older Emu68, and
 * the address helpers below run in their legacy mode, which each describes.
 */
BOOL DT_HasGuestRanges(APTR DeviceTreeBase);

/* The path an entry of /aliases names; NULL if there is no such alias. */
CONST_STRPTR DT_GetAlias(APTR DeviceTreeBase, CONST_STRPTR alias);

/* The node at or below @key whose "phandle" is @phandle; NULL if none. */
APTR DT_FindByPHandle(APTR DeviceTreeBase, APTR key, u32 phandle);

/*
 * The address the 68k side reaches a node's registers at: the address of the
 * @index-th "reg" record, translated through the "ranges" of every bus from the
 * node's parent up to the root.  NULL if there is no such record, a bus on the
 * way does not map it, or the result does not fit 32 bits.
 *
 * Legacy mode: an old Emu68 put 68k addresses into the "ranges" of /soc and /scb
 * alone, so a device under any other bus has none: NULL, not its host address.
 */
APTR DT_GetBaseAddressVirtual(APTR DeviceTreeBase, APTR key, u32 index);

/*
 * As DT_GetBaseAddressVirtual(), for the @len bytes at @addr as the children of
 * the node @bus see them: one record of each bus on the way has to map them all.
 * On a PCI bus @addr is a memory address; I/O addresses cannot be translated.  For the
 * window of a PCI host bridge.
 */
APTR DT_GetBusAddressVirtual(APTR DeviceTreeBase, APTR bus, u64 addr, u64 len);

/*
 * The 68k memory a device reaches by DMA: [start, end), all of it at one offset.
 *
 *     reachable   = addr >= start && addr < end && size <= end - addr;
 *     bus address = addr + offset;
 *
 * The sum is in 64 bits and may wrap; for a device whose addresses have 32 bits,
 * test the sum, not the offset.
 */
struct dt_dma_window
{
	u32 start;	/* inclusive */
	u32 end;	/* exclusive; 0xFFFFFFFF when the window reaches 4 GiB */
	u64 offset; /* what the device adds to a 68k address */
};

/* The initial value for a question nobody may answer: all of the 68k's memory, at its own addresses. */
#define DT_DMA_WINDOW_ALL { .start = 0, .end = 0xFFFFFFFFu, .offset = 0 }

/*
 * Get a window of 68k memory that the device of node @key can access by DMA. @index is the
 * number of the window, from 0; most devices have only one. FALSE, @window unchanged, after
 * the last one. Without any window the device cannot access memory by DMA. The exception is
 * a device directly below the root node: it has no windows because the tree does not describe
 * its DMA.
 *
 * The order has no meaning. Check each window until one contains the whole buffer and gives
 * DMA addresses that the device supports. dma_mem_find_window() (dma_mem.h) does this for the
 * blocks of RAM that dma_mem_init() found.
 *
 * Windows can overlap: then the device can access the same memory at more than one DMA
 * address (the USB controllers in the Pi 5's RP1 have all RAM at offset 0x10_00000000 and at
 * offset 0). Adjacent windows are not combined, even if their offsets are equal. If the device
 * has an "iommus" property, the windows are only valid while the IOMMU does not translate
 * addresses.
 *
 * The window results from the "dma-ranges" of every bus from the root down to the node,
 * starting with the lowest that has one. On a Pi 4 a device under /soc has the lowest GiB, at
 * 0xC0000000 higher: start 0x01000000 (Chip RAM and the ROM lie below), end 0x40000000,
 * offset 0xC0000000.
 *
 * Legacy mode: the records of an old Emu68 do not stop where the RAM does, so the
 * window is cut to the RAM: /memory below 2 GiB, and Emu68's own regions (RTG
 * memory, the camera buffer, the zone of cma.resource).
 */
BOOL DT_GetDmaWindow(APTR DeviceTreeBase, APTR key, u32 index, struct dt_dma_window *window);

/* How Emu68 maps a memory region for the 68k. */
enum dt_cache
{
	DT_CACHE_UNKNOWN,		/* the tree does not say: treat it like other RAM, as cached */
	DT_CACHE_WRITE_THROUGH, /* what the 68k writes is in the RAM at once */
	DT_CACHE_UNCACHED,		/* and what it reads comes from there */
};

/* A block of RAM that Emu68 keeps back for one use.  Neither /memory nor Exec has it. */
struct dt_memory_region
{
	u32 base; /* its 68k address */
	u32 size; /* in bytes */
	enum dt_cache cache;
};

/*
 * The region that is compatible with @name:
 *
 *     "emu68,cma"            the zone of cma.resource, whose blocks devices share
 *     "emu68,rtg-memory"     the graphics card's memory
 *     "emu68,unicam-memory"  the camera's buffer, with the unicam overlay
 *
 * FALSE, @region untouched, if Emu68 has none: a PC, for one, has no graphics card
 * of this kind.
 *
 * A region is a node of /reserved-memory.  An older Emu68 has these three in /emu68
 * instead, which is read if there is no such node.  How they are mapped is then
 * known from the builds, not from the tree.
 */
BOOL DT_GetMemoryRegion(APTR DeviceTreeBase, CONST_STRPTR name, struct dt_memory_region *region);

/*
 * Whether a driver may take the pin @pin of a GPIO controller, or the channel
 * @channel of a DMA controller.  Ask before the first access: Emu68 runs the
 * PiStorm's bus over some of them, and the Pi's firmware uses channels as well.
 *
 * TRUE if nothing marks it as taken.  An older Emu68 marks nothing of its own, so
 * there the driver has to know.  TRUE does not mean that the controller has such a
 * pin or channel, nor that the controller itself is free: ask DT_IsAvailable().
 * FALSE for a NULL @controller.
 *
 * Both count from 0.  For a channel that is the bit in the controller's mask, which
 * can differ from the manual's number: the RP1's manual starts at 1.
 */
BOOL DT_IsPinFree(APTR DeviceTreeBase, APTR controller, u32 pin);
BOOL DT_IsDmaChannelFree(APTR DeviceTreeBase, APTR controller, u32 channel);

/*
 * One of Emu68's memory carve-outs: /emu68/@name, two cells <base size> (e.g.
 * "unicam-mem", "vc4-mem").  FALSE if Emu68 does not set it.  New code uses
 * DT_GetMemoryRegion().
 */
BOOL DT_GetEmu68Range(APTR DeviceTreeBase, CONST_STRPTR name, u32 *base, u32 *size);

/*
 * The clock (timing.h): what every delay, deadline and time stamp of a driver reads.
 * FALSE, @clock untouched, if the tree names none that can be used.  A driver that needs
 * the time then refuses to start.
 *
 * The first of these that is there:
 *
 *     the system timer of a Pi, which has to run at 1 MHz
 *     the HPET of a PC, which has to run, with a counter of 64 bits
 *
 * The system timer's "status" does not count.  The Pi's firmware marks the node
 * "disabled" on a Pi 3, Pi 4 and CM4, as Linux has a better clock there, and an older
 * Emu68 leaves that.
 *
 * Legacy mode: where the tree leads to no address for the system timer, as on the first
 * Emu68 builds for the Pi 5, it is where every older Emu68 has it.  The HPET's node is
 * directly under the root, where only an Emu68 with "guest-ranges" gives 68k addresses.
 */
struct clock;
BOOL DT_GetClock(APTR DeviceTreeBase, struct clock *clock);

/*
 * Emu68's debug port: a byte written there goes to its log ("debug-port" in
 * /emu68/diag).  Never NULL: an Emu68 that does not say where the port is has it at
 * 0xDEADBEEF, and so has the answer for a NULL @DeviceTreeBase.  Code in a driver prints
 * with debug.h.
 */
APTR DT_GetDebugPort(APTR DeviceTreeBase);

/*
 * An interrupt as the interrupt controller it arrives at knows it: the controller's
 * node and a "specifier", cells whose meaning is that controller's own.  A GIC has
 * <type number flags>, the Pi 3's controller <bank line>, the Pi 5's RP1 <line type>.
 */
struct dt_interrupt
{
	APTR controller;		 /* the controller's node */
	const __be32 *specifier; /* the interrupt's cells, in the tree: valid as long as the tree is */
	u32 cells;				 /* how many they are, the controller's #interrupt-cells */
};

/*
 * The @index-th interrupt of a node, from its "interrupts-extended" or "interrupts",
 * through the "interrupt-map" of every bus on the way (a PCI host bridge has one).
 * FALSE, @interrupt untouched, if there is no such interrupt, a map has no entry for
 * it, or the way does not end at an interrupt controller.
 *
 * The first controller is the answer.  Where its own interrupt goes, as from the RP1
 * to the GIC, is up to the code that drives it.
 */
BOOL DT_ResolveInterrupt(APTR DeviceTreeBase, APTR key, u32 index, struct dt_interrupt *interrupt);

/*
 * The same for a PCI device, which has no node: the pin @pin (1 = INTA to 4 = INTD)
 * of the device @devfn (device << 3 | function) on the root bus of the host bridge
 * @bridge.  For a device behind further bridges the caller passes the pin and the
 * device those bridges present on the root bus.
 */
BOOL DT_ResolvePciInterrupt(APTR DeviceTreeBase, APTR bridge, u32 devfn, u32 pin, struct dt_interrupt *interrupt);

/*
 * Two calls for the time in which a driver registers with gic400.library, which
 * takes a number and no specifier.  They go when an interrupt library takes a
 * struct dt_interrupt as it is.  Do not add one for another controller.
 *
 * DT_GetGicNumber(): the absolute GIC number (SPI + 32, PPI + 16) of a resolved
 * interrupt; -1 if its controller is no GIC-400.
 * DT_GetInterrupt(): the same for the @index-th interrupt of a node; -1 also if
 * there is none.
 */
s32 DT_GetGicNumber(APTR DeviceTreeBase, const struct dt_interrupt *interrupt);
s32 DT_GetInterrupt(APTR DeviceTreeBase, APTR key, u32 index);

#endif // DEV_TREE_H
