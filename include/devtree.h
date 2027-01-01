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
 *
 * Names: DT_ is a call of the resource. The helpers begin with CDT_ and use only the
 * calls of the resource's version 1, so they work on every Emu68. Version 2 has calls that do
 * the same, with the same names: DT_GetRegAddress() for CDT_GetRegAddress(). They return
 * their errors in another form, see resources/devicetree.h.
 */

/* Combines @cells cells into one number, the most significant one first. If there are more than
 * two, only the last two are used. */
u64 CDT_ReadCells(const __be32 *ptr, u32 cells);

/*
 * Reads a property that consists of one number. Returns @def_val if it is missing or empty. Not for
 * addresses and sizes: they can have two cells, and addresses have to be translated.
 */
u32 CDT_GetPropULONG(APTR DeviceTreeBase, APTR key, const char *propname, u32 def_val);

/*
 * Returns TRUE if the "compatible" list of the node contains @name. The list has the most
 * specific name first, e.g. "brcm,bcm2711-gpio", then "brcm,bcm2835-gpio" for the GPIO of a
 * Pi 4. @name has to match a whole entry.
 */
BOOL CDT_IsCompatible(APTR DeviceTreeBase, APTR key, CONST_STRPTR name);

/*
 * Returns the name at @index in the "compatible" list of the node, starting at 0, or NULL if there
 * are no more. For code that makes something of each name, e.g. the file name of a driver module.
 * To test for a name that you know, use CDT_IsCompatible().
 */
CONST_STRPTR CDT_GetCompatible(APTR DeviceTreeBase, APTR key, u32 index);

/*
 * Returns TRUE if a driver may use the node, i.e. its "status" is "okay", "ok" or missing. The
 * status of the parent nodes is not checked: Emu68 marks a bus that it uses itself as
 * "reserved", but drivers may use the devices on it. FALSE for a NULL key.
 */
BOOL CDT_IsAvailable(APTR DeviceTreeBase, APTR key);

/* Which nodes a lookup takes. */
enum dt_status_test
{
	DT_STATUS_OKAY, /* only nodes that a driver may use, see CDT_IsAvailable() */
	DT_STATUS_ANY,	/* all nodes, for a device that works although the tree has it "disabled" */
};

/*
 * Returns the next node that is compatible with @name. @after is the previous result, or NULL
 * to start a new search. NULL if there are no more. The order of the results is undefined. Use
 * aliases to identify one of several identical devices.
 */
APTR CDT_FindKeyByCompatible(APTR DeviceTreeBase, APTR after, CONST_STRPTR name, enum dt_status_test status);

/*
 * Returns TRUE if the addresses at the root of the tree are 68k addresses ("guest-ranges" in
 * /emu68). If not, the tree comes from an older Emu68, and the functions below that return
 * addresses use a legacy mode, described with each of them.
 */
BOOL CDT_HasGuestRanges(APTR DeviceTreeBase);

/* Returns the node that an entry of /aliases refers to, e.g. "ethernet0"; NULL if there is none. */
APTR CDT_FindKeyByAlias(APTR DeviceTreeBase, CONST_STRPTR alias);

/* Returns the node with the given phandle; NULL if there is none. */
APTR CDT_FindKeyByPHandle(APTR DeviceTreeBase, u32 phandle);

/*
 * A reference to another node, with arguments for it. Their meaning depends on the type of the other
 * node. For a GPIO controller of the Pi they are the number of the pin and its flags.
 */
struct dt_reference
{
	APTR key;			/* the other node */
	const __be32 *args; /* the arguments, an array in the device tree. Read-only. NULL without @cells_name */
	u32 cells;			/* the number of cells in the arguments */
};

/*
 * Gets an entry of a property that refers to other nodes, e.g. "gpios", "clocks", "resets" or
 * "phy-handle". Each entry is the phandle of a node, followed by arguments for it. The number of
 * arguments is in a property of the other node:
 *
 *     cells_name   the name of that property, e.g. "#gpio-cells"; NULL if the entries have no arguments
 *     index        the index of the entry, starting at 0
 *
 * FALSE, @reference unchanged, if there is no such entry or if it is empty (phandle 0). The entries can
 * have different lengths: if the node of an entry does not exist or does not have the property
 * @cells_name, the entries after it are not found either.
 */
BOOL CDT_GetReference(APTR DeviceTreeBase, APTR key, const char *propname, const char *cells_name, u32 index,
					  struct dt_reference *reference);

/*
 * Returns the 68k address of a register block of the device. @index is the index of the "reg"
 * entry, starting at 0. NULL if there is no such entry, if a bus between the device and the root
 * does not map its first byte, or if the address is above 4 GiB.
 *
 * Legacy mode: an old Emu68 has 68k addresses only in the "ranges" of /soc and /scb. On a Pi 5
 * it also lists the three large blocks of registers that it maps, which contain the devices of
 * the RP1 and of /axi. For any other device the result is NULL.
 */
APTR CDT_GetRegAddress(APTR DeviceTreeBase, APTR key, u32 index);

/*
 * Translates a bus address to a 68k address, e.g. for the memory window of a PCI host bridge.
 * @bus is the node of the bus, @addr the address on it and @len the size of the block in bytes.
 * NULL if not all of the block is mapped. For PCI, @addr is an address in memory space; I/O
 * addresses cannot be translated. The legacy mode is that of CDT_GetRegAddress().
 */
APTR CDT_GetBusAddress(APTR DeviceTreeBase, APTR bus, u64 addr, u64 len);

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
 * The order has no meaning, and a window can also contain registers of other devices. For the window
 * of a buffer use CDT_FindDMARange(). dma_mem_find_window() (dma_mem.h) finds one for the blocks of
 * RAM that dma_mem_init() found.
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
BOOL CDT_GetDMARange(APTR DeviceTreeBase, APTR key, u32 index, struct dt_dma_window *window);

/*
 * Finds the DMA window that contains a memory block, e.g. a buffer that the driver has allocated:
 *
 *     address, length   the 68k address of the block and its size in bytes
 *     address_bits      the width of the DMA addresses that the device supports, e.g. 32
 *
 * All DMA addresses in the window are supported by the device, so the driver can keep it and use it for
 * other buffers inside it too. FALSE, @window unchanged, if there is no such window. The legacy mode is
 * that of CDT_GetDMARange().
 */
BOOL CDT_FindDMARange(APTR DeviceTreeBase, APTR key, const void *address, u32 length, u32 address_bits,
					  struct dt_dma_window *window);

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
BOOL CDT_GetMemoryRegion(APTR DeviceTreeBase, CONST_STRPTR name, struct dt_memory_region *region);

/*
 * Whether a driver may take the pin @pin of a GPIO controller, or the channel
 * @channel of a DMA controller.  Ask before the first access: Emu68 runs the
 * PiStorm's bus over some of them, and the Pi's firmware uses channels as well.
 *
 * TRUE if nothing marks it as taken.  An older Emu68 marks nothing of its own, so
 * there the driver has to know.  TRUE does not mean that the controller has such a
 * pin or channel, nor that the controller itself is free: ask CDT_IsAvailable().
 * FALSE for a NULL @controller.
 *
 * Both count from 0.  For a channel that is the bit in the controller's mask, which
 * can differ from the manual's number: the RP1's manual starts at 1.
 */
BOOL CDT_IsPinFree(APTR DeviceTreeBase, APTR controller, u32 pin);
BOOL CDT_IsDMAChannelFree(APTR DeviceTreeBase, APTR controller, u32 channel);

/*
 * One of Emu68's memory carve-outs: /emu68/@name, two cells <base size> (e.g.
 * "unicam-mem", "vc4-mem").  FALSE if Emu68 does not set it.  New code uses
 * CDT_GetMemoryRegion().
 */
BOOL CDT_GetEmu68Range(APTR DeviceTreeBase, CONST_STRPTR name, u32 *base, u32 *size);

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
 * Legacy mode: where the tree leads to no address for the system timer, it is where every
 * older Emu68 has it.  The HPET's node is
 * directly under the root, where only an Emu68 with "guest-ranges" gives 68k addresses.
 */
struct clock;
BOOL CDT_GetClock(APTR DeviceTreeBase, struct clock *clock);

/*
 * Emu68's debug port: a byte written there goes to its log ("debug-port" in
 * /emu68/diag).  Never NULL: an Emu68 that does not say where the port is has it at
 * 0xDEADBEEF, and so has the answer for a NULL @DeviceTreeBase.  Code in a driver prints
 * with debug.h.
 */
APTR CDT_GetDebugPort(APTR DeviceTreeBase);

/*
 * Emu68's string port ("putmsg-addr" in /emu68/diag): a longword written there is the address of a string
 * that ends with a NUL, and all of it goes to the log. NULL if this Emu68 has no such port. The string must
 * not be in Chip RAM: debugline.h says why, and has the code that writes to either port.
 */
APTR CDT_GetDebugStringPort(APTR DeviceTreeBase);

/*
 * An interrupt: the interrupt controller and an "interrupt specifier". The controller defines
 * the length and the format of the specifier. For a GIC it is <type number flags>, for the
 * controller of a Pi 3 <bank line>, and for the RP1 of a Pi 5 <line type>.
 */
struct dt_interrupt
{
	APTR controller;		 /* the node of the controller */
	const __be32 *specifier; /* the interrupt specifier, an array in the device tree. Read-only */
	u32 cells;				 /* the number of cells in the specifier */
};

/*
 * Gets an interrupt of the device. @index is the index of the interrupt, starting at 0. FALSE,
 * @interrupt unchanged, if the node has no such interrupt or if the interrupt does not arrive at
 * a controller.
 *
 * A controller can itself be connected to another one, e.g. that of the RP1 to the GIC. The
 * result is the one closest to the device.
 */
BOOL CDT_GetInterrupt(APTR DeviceTreeBase, APTR key, u32 index, struct dt_interrupt *interrupt);

/*
 * Gets the interrupt of a PCI device, which has no node in the tree:
 *
 *     bridge    the node of the PCI host bridge
 *     devfn     device and function number on the root bus: device << 3 | function
 *     pin       interrupt pin, 1 (INTA) to 4 (INTD)
 *
 * For a device behind PCI-to-PCI bridges, pass the devfn of the bridge on the root bus, and the
 * pin on which the interrupt arrives there. The caller has to calculate this pin. For each
 * bridge between the device and the root bus:
 *
 *     pin = (pin - 1 + device number) % 4 + 1
 *
 * The device number is that of the device itself for the first bridge, and that of the previous
 * bridge for each further one.
 */
BOOL CDT_GetPCIInterrupt(APTR DeviceTreeBase, APTR bridge, u32 devfn, u32 pin, struct dt_interrupt *interrupt);

/*
 * A call for the time in which gic400.library, which takes a number and no
 * specifier, serves where there is no interrupt.library: intline.h uses it.  It
 * goes with that fallback.  Do not add one for another controller.
 *
 * CDT_GetGicNumber(): the absolute GIC number (SPI + 32, PPI + 16) of a resolved
 * interrupt; -1 if its controller is no GIC-400.
 */
s32 CDT_GetGicNumber(APTR DeviceTreeBase, const struct dt_interrupt *interrupt);

#endif // DEV_TREE_H
