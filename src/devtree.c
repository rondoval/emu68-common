// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
#ifdef __INTELLISENSE__
#include <clib/devicetree_protos.h>
#else
#define __NOLIBBASE__ /* devicetree.resource is the DeviceTreeBase parameter of every helper */
#include <proto/devicetree.h>
#endif

#include <exec/types.h>

#include <byteorder.h>
#include <debug.h>
#include <devtree.h>
#include <strutil.h>

/**
 * DT_GetNumber() - Read big-endian cells as one number.
 * @ptr: the first cell, the most significant one.
 * @cells: how many cells (32 bits each) the number has; of more than two, the last two count.
 *
 * Return: the number; 0 for no cells.
 */
u64 DT_GetNumber(const __be32 *ptr, u32 cells)
{
	u64 value = 0;

	while (cells--)
	{
		value = (value << 32) | be32(*ptr++);
	}
	return value;
}

/**
 * DT_GetPropertyValueULONG() - Read the first cell of a property.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node.
 * @propname: the property's name.
 * @def_val: the answer for a property that is missing or shorter than a cell.
 *
 * Return: the cell in CPU order, or @def_val.
 */
u32 DT_GetPropertyValueULONG(APTR DeviceTreeBase, APTR key, const char *propname, u32 def_val)
{
	APTR p = DT_FindProperty(key, (CONST_STRPTR)propname);

	return DT_GetPropLen(p) >= sizeof(__be32) ? be32(*(const __be32 *)DT_GetPropValue(p)) : def_val;
}

/**
 * DT_IsCompatible() - Test whether one entry of a node's "compatible" list is @name.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node.
 * @name: the whole entry to look for, e.g. "brcm,bcm2711-gpio".
 *
 * Return: TRUE if an entry matches; FALSE if none does or the node has no such property.
 */
BOOL DT_IsCompatible(APTR DeviceTreeBase, APTR key, CONST_STRPTR name)
{
	APTR p = DT_FindProperty(key, (CONST_STRPTR) "compatible");
	const char *list = DT_GetPropValue(p);
	const u32 len = DT_GetPropLen(p);

	for (u32 pos = 0; pos < len;)
	{
		u32 size = 0;

		while (pos + size < len && list[pos + size] != '\0')
			size++;
		/* Only an entry that ends inside the property is a string */
		if (pos + size < len && strcmp(list + pos, (const char *)name) == 0)
			return TRUE;
		pos += size + 1;
	}
	return FALSE;
}

/* Whether the value of @prop is the string @text and nothing else. */
static BOOL dt_is_string(APTR DeviceTreeBase, APTR prop, const char *text)
{
	const u32 size = strlen(text) + 1u;

	return DT_GetPropLen(prop) == size && strncmp((const char *)DT_GetPropValue(prop), text, size) == 0;
}

/**
 * DT_IsAvailable() - Test whether a driver may take a node, by the node's own "status".
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node.
 *
 * Return: TRUE if "status" is absent, "okay" or "ok"; FALSE for any other status or a NULL @key.
 */
BOOL DT_IsAvailable(APTR DeviceTreeBase, APTR key)
{
	APTR p = DT_FindProperty(key, (CONST_STRPTR) "status");

	if (p == NULL)
		return key != NULL;
	/* "ok" is not in the specification, but old trees have it and Linux takes it */
	return dt_is_string(DeviceTreeBase, p, "okay") || dt_is_string(DeviceTreeBase, p, "ok");
}

/**
 * DT_HasGuestRanges() - Test whether all addresses at the root of the tree are 68k addresses.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 *
 * Return: TRUE if /emu68 has "guest-ranges" with a value other than 0; FALSE on an older Emu68, for
 * which the address calls below run in legacy mode.
 */
BOOL DT_HasGuestRanges(APTR DeviceTreeBase)
{
	APTR key = DT_OpenKey((CONST_STRPTR) "/emu68");
	const BOOL guest = DT_GetPropertyValueULONG(DeviceTreeBase, key, "guest-ranges", 0) != 0;

	DT_CloseKey(key);
	return guest;
}

/*
 * dt_find_up - the nearest node, starting at @key and going up, that has the
 * property; NULL if none has.
 *
 * devicetree.resource has DT_FindPropertyRecursive for this walk.  It is not
 * used until the stack may depend on that call.
 */
static APTR dt_find_up(APTR DeviceTreeBase, APTR key, CONST_STRPTR propname)
{
	/* The NULL test ends the walk above the root: DT_GetParent(NULL) is the root again */
	while (key != NULL && DT_FindProperty(key, propname) == NULL)
		key = DT_GetParent(key);
	return key;
}

/* A PCI address has three cells: the first names one of the bus's address
 * spaces (configuration, I/O, memory), the other two are the address there. */
#define DT_PCI_ADDRESS_CELLS 3u
#define DT_PCI_SPACE_IO 0x01000000u
#define DT_PCI_SPACE_MEMORY 0x02000000u /* with the I/O bit: 64-bit memory, which is the same space */

/* One address on its way through the tree, and how far the records passed so
 * far reach around it. */
struct dt_span
{
	u64 addr;  /* the address in the space the walk is in now */
	u64 len;   /* the bytes asked about: each record has to cover [addr, addr + len) */
	u64 below; /* every record also covers this many bytes before addr */
	u64 above; /* and this many from addr on */
	u32 space; /* dt_space() of addr */
};

/* One record of a "reg". */
struct dt_reg
{
	u64 addr;
	u64 size;
	u32 space; /* dt_space() of addr */
};

/* The space an address of @cells cells is in: memory, I/O or configuration (0)
 * on a PCI bus; other buses have only one, 0. */
static u32 dt_space(const __be32 *address, u32 cells)
{
	if (cells != DT_PCI_ADDRESS_CELLS)
		return 0;
	const u32 attributes = be32(address[0]);
	return (attributes & DT_PCI_SPACE_MEMORY) != 0 ? DT_PCI_SPACE_MEMORY : attributes & DT_PCI_SPACE_IO;
}

/* The @index-th <address, size> record of the "reg" of @key, in the cells of
 * its parent bus; FALSE if there is none. */
static BOOL dt_get_reg(APTR DeviceTreeBase, APTR key, u32 index, struct dt_reg *reg)
{
	const APTR bus = DT_GetParent(key);
	const u32 addr_cells = DT_GetPropertyValueULONG(DeviceTreeBase, bus, "#address-cells", 2);
	const u32 size_cells = DT_GetPropertyValueULONG(DeviceTreeBase, bus, "#size-cells", 1);
	const u32 record_cells = addr_cells + size_cells;

	APTR prop = DT_FindProperty(key, (CONST_STRPTR) "reg");
	if (addr_cells == 0 || DT_GetPropLen(prop) / sizeof(__be32) < (index + 1) * record_cells)
		return FALSE;

	const __be32 *rec = (const __be32 *)DT_GetPropValue(prop) + index * record_cells;
	/* Of a PCI address's three cells the number keeps the last two, the address */
	reg->addr = DT_GetNumber(rec, addr_cells);
	reg->size = DT_GetNumber(rec + addr_cells, size_cells);
	reg->space = dt_space(rec, addr_cells);
	return TRUE;
}

/*
 * dt_narrow - whether the block [start, start + size) covers the span; if so,
 * the span's reach is cut to the block.
 *
 * Tested as offsets: start + size wraps to 0 for a block that ends at the top of
 * the address space, addr - start cannot wrap once addr >= start.
 */
static BOOL dt_narrow(struct dt_span *span, u64 start, u64 size)
{
	/* How far into the block the span starts: the block has offset bytes before
	 * addr and size - offset from addr on.  Valid only if addr >= start. */
	const u64 offset = span->addr - start;

	/* The span starts below the block, starts behind it, or runs past its end */
	if (span->addr < start || offset >= size || span->len > size - offset)
		return FALSE;

	/* The reach is what every block so far covers around addr, so the smaller value
	 * counts on each side.  It is kept as distances from addr, not as addresses:
	 * those stay right when the walk moves addr to the other side of a bus. */
	if (span->below > offset)
		span->below = offset;
	if (span->above > size - offset)
		span->above = size - offset;
	return TRUE;
}

/*
 * dt_cross - take the span across the bus @bus, through its "ranges" or
 * "dma-ranges".
 *
 * Both list <child address, parent address, size> records: the child address
 * and the size in the bus's own #address-cells and #size-cells, the parent
 * address in the #address-cells of the bus's parent.  An empty property means
 * both sides use the same addresses.  @to_parent: the span is on the bus and
 * goes up to its parent ("ranges": registers as the CPU sees them); else it goes
 * down ("dma-ranges": CPU memory as the bus's DMA masters see it).
 *
 * The first record that covers the whole span counts.  FALSE, the span
 * undefined, if there is none or the bus has no such property.
 */
static BOOL dt_cross(APTR DeviceTreeBase, APTR bus, CONST_STRPTR propname, BOOL to_parent, struct dt_span *span)
{
	APTR prop = DT_FindProperty(bus, propname);
	if (prop == NULL)
	{
		Kprintf("[devtree] %s: %s has no %s to map 0x%lx%08lx with\n", __func__, DT_GetKeyName(bus), propname,
				(ULONG)(span->addr >> 32), (ULONG)span->addr);
		return FALSE;
	}

	const u32 child_cells = DT_GetPropertyValueULONG(DeviceTreeBase, bus, "#address-cells", 2);
	const u32 parent_cells = DT_GetPropertyValueULONG(DeviceTreeBase, DT_GetParent(bus), "#address-cells", 2);
	const u32 size_cells = DT_GetPropertyValueULONG(DeviceTreeBase, bus, "#size-cells", 1);
	const u32 record_cells = child_cells + parent_cells + size_cells;

	const __be32 *rec = DT_GetPropValue(prop);
	u32 cells_left = DT_GetPropLen(prop) / sizeof(__be32);
	if (cells_left == 0) /* an empty property: the same address on both sides */
		return TRUE;

	for (; record_cells != 0 && cells_left >= record_cells; rec += record_cells, cells_left -= record_cells)
	{
		const u64 child = DT_GetNumber(rec, child_cells);
		const u64 parent = DT_GetNumber(rec + child_cells, parent_cells);
		const u64 size = DT_GetNumber(rec + child_cells + parent_cells, size_cells);
		const u32 child_space = dt_space(rec, child_cells);
		const u32 parent_space = dt_space(rec + child_cells, parent_cells);
		KprintfT("[devtree] %s: %s child=0x%lx%08lx parent=0x%lx%08lx size=0x%lx%08lx\n", __func__, propname,
				 (ULONG)(child >> 32), (ULONG)child, (ULONG)(parent >> 32), (ULONG)parent, (ULONG)(size >> 32), (ULONG)size);

		const u64 from = to_parent ? child : parent;
		const u64 to = to_parent ? parent : child;
		if (span->space == (to_parent ? child_space : parent_space) && dt_narrow(span, from, size))
		{
			span->addr = to + (span->addr - from);
			span->space = to_parent ? parent_space : child_space;
			return TRUE;
		}
	}

	Kprintf("[devtree] %s: %s of %s does not map 0x%lx%08lx\n", __func__, propname, DT_GetKeyName(bus),
			(ULONG)(span->addr >> 32), (ULONG)span->addr);
	return FALSE;
}

/* The span of @len bytes of 68k memory at @addr, at the root: 32 bits.  Its end
 * is at most 0xFFFFFFFF, as 4 GiB itself does not fit. */
static struct dt_span dt_memory_span(u32 addr, u32 len)
{
	return (struct dt_span){.addr = addr, .len = len, .below = addr, .above = 0xFFFFFFFFu - addr};
}

/* Whether the whole span lies below 4 GiB. */
static BOOL dt_fits_32(const struct dt_span *span)
{
	return span->addr <= 0xFFFFFFFFu && span->len - 1u <= 0xFFFFFFFFu - span->addr;
}

/* ---- Legacy mode: what a tree without "guest-ranges" leaves open ----
 *
 * Such a tree comes from an Emu68 that edited it only in part.  Two facts about
 * those builds stand in for the rest; this block and its two callers' tests go
 * when no supported Emu68 lacks the flag. */

#define DT_LEGACY_RAM_LIMIT 0x80000000u /* those builds map no RAM for the 68k from here on, whatever /memory says */

/* Whether the old Emu68 builds put 68k addresses into the "ranges" of @bus, a
 * node under the root.  They did it for these two, on a Pi 3, Pi 4 and CM4.  The
 * name is the whole one: a Pi 5's soc@107c000000 is not rewritten. */
static BOOL dt_legacy_is_rewritten(APTR DeviceTreeBase, APTR bus)
{
	const char *name = (const char *)DT_GetKeyName(bus);

	return strcmp(name, "soc") == 0 || strcmp(name, "scb") == 0;
}

/* The end of the RAM known so far, @end, or that of [addr, addr + size) if it is higher. */
static u32 dt_legacy_ram_end(u32 end, u64 addr, u64 size)
{
	if (addr >= DT_LEGACY_RAM_LIMIT)
		return end;
	const u32 block_end = size > DT_LEGACY_RAM_LIMIT - addr ? DT_LEGACY_RAM_LIMIT : (u32)(addr + size);
	return block_end > end ? block_end : end;
}

/*
 * dt_legacy_ram - cut the span, at the root, to the RAM of the 68k: from the
 * start of /memory to the end of its last block or of Emu68's last region.
 * FALSE if the span is not inside.
 *
 * The regions (RTG memory, the camera buffer, the zone of cma.resource) are RAM
 * that devices reach but /memory does not list.  Emu68 takes them from the top of
 * the block that ends below 1 GiB.  With 2 GiB or more another block follows; on a
 * board with 1 GiB or less they are the highest RAM there is.
 */
static BOOL dt_legacy_ram(APTR DeviceTreeBase, struct dt_span *span)
{
	static const char *const regions[] = {"vc4-mem", "unicam-mem"};
	u32 start = DT_LEGACY_RAM_LIMIT;
	u32 end = 0;
	struct dt_reg block;

	APTR memory = DT_OpenKey((CONST_STRPTR) "/memory");
	for (u32 i = 0; dt_get_reg(DeviceTreeBase, memory, i, &block); i++)
	{
		if (block.addr < start && block.size != 0)
			start = (u32)block.addr;
		end = dt_legacy_ram_end(end, block.addr, block.size);
	}
	DT_CloseKey(memory);

	for (u32 i = 0; i < sizeof(regions) / sizeof(regions[0]); i++)
	{
		u32 base, size;
		if (DT_GetEmu68Range(DeviceTreeBase, (CONST_STRPTR)regions[i], &base, &size))
			end = dt_legacy_ram_end(end, base, size);
	}

	APTR cma = DT_OpenKey((CONST_STRPTR) "/emu68/cma@0");
	if (dt_get_reg(DeviceTreeBase, cma, 0, &block))
		end = dt_legacy_ram_end(end, block.addr, block.size);
	DT_CloseKey(cma);

	return start < end && dt_narrow(span, start, end - start);
}

/* ---- The end of the legacy mode ---- */

/*
 * dt_to_68k - the 68k address of the span, an address on the bus @bus; NULL if
 * some bus on the way up does not map it or the result is no 68k address.
 */
static APTR dt_to_68k(APTR DeviceTreeBase, APTR bus, struct dt_span *span)
{
	APTR crossed = NULL; /* the last bus crossed: in the end the one under the root */

	for (APTR parent = DT_GetParent(bus); parent != NULL; bus = parent, parent = DT_GetParent(bus))
	{
		if (!dt_cross(DeviceTreeBase, bus, (CONST_STRPTR) "ranges", TRUE, span))
			return NULL;
		crossed = bus;
	}

	if (!dt_fits_32(span))
	{
		Kprintf("[devtree] %s: 0x%lx%08lx is no 68k address\n", __func__, (ULONG)(span->addr >> 32), (ULONG)span->addr);
		return NULL;
	}
	if (!DT_HasGuestRanges(DeviceTreeBase) && (crossed == NULL || !dt_legacy_is_rewritten(DeviceTreeBase, crossed)))
	{
		Kprintf("[devtree] %s: 0x%08lx is a host address: this Emu68 did not rewrite the bus\n", __func__,
				(ULONG)span->addr);
		return NULL;
	}
	return (APTR)(u32)span->addr;
}

/**
 * DT_GetBaseAddressVirtual() - Find the 68k address of a node's registers.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node.
 * @index: which record of the node's "reg", from 0.
 *
 * Return: the 68k address; NULL if there is no such record or a bus up to the root does not map it.
 */
APTR DT_GetBaseAddressVirtual(APTR DeviceTreeBase, APTR key, u32 index)
{
	struct dt_reg reg;
	if (!dt_get_reg(DeviceTreeBase, key, index, &reg))
	{
		Kprintf("[devtree] %s: %s has no reg record %ld\n", __func__, DT_GetKeyName(key), index);
		return NULL;
	}

	/* The first byte has to be mapped; the size of a "reg" is not always the true one */
	struct dt_span span = {.addr = reg.addr, .len = 1, .space = reg.space};
	return dt_to_68k(DeviceTreeBase, DT_GetParent(key), &span);
}

/**
 * DT_GetBusAddressVirtual() - Find the 68k address of a block of addresses on a bus.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @bus: the bus's node; the block is in the address space of its children.
 * @addr: the block's first address; on a PCI bus an address in memory space.
 * @len: the block's size in bytes; each bus has to map all of it with one record.
 *
 * Return: the 68k address; NULL if @len is 0 or a bus up to the root does not map the block.
 */
APTR DT_GetBusAddressVirtual(APTR DeviceTreeBase, APTR bus, u64 addr, u64 len)
{
	if (bus == NULL || len == 0) /* DT_GetParent(NULL) is the root */
		return NULL;

	const BOOL pci = DT_GetPropertyValueULONG(DeviceTreeBase, bus, "#address-cells", 2) == DT_PCI_ADDRESS_CELLS;
	struct dt_span span = {.addr = addr, .len = len, .space = pci ? DT_PCI_SPACE_MEMORY : 0};
	return dt_to_68k(DeviceTreeBase, bus, &span);
}

/*
 * dt_to_bus - take a span at the root down to the bus @bus, through the
 * "dma-ranges" of every bus on the way.  Recursive, as the way is known only from
 * its lower end; as deep as the node, four levels at most in the Pi's trees.
 */
static BOOL dt_to_bus(APTR DeviceTreeBase, APTR bus, struct dt_span *span)
{
	APTR parent = DT_GetParent(bus);

	if (parent == NULL) /* the root: the span is there */
		return TRUE;
	return dt_to_bus(DeviceTreeBase, parent, span) &&
		   dt_cross(DeviceTreeBase, bus, (CONST_STRPTR) "dma-ranges", FALSE, span);
}

/**
 * DT_GetDmaWindow64() - Find the 68k memory a device reaches by DMA, and at which offset.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the device's node.
 * @addr: the 68k address of a buffer the window has to contain.
 * @len: the buffer's size in bytes, not 0.
 * @window: gets the window around the buffer; unchanged on failure.
 *
 * Return: TRUE if the device reaches the whole buffer.
 */
BOOL DT_GetDmaWindow64(APTR DeviceTreeBase, APTR key, u32 addr, u32 len, struct dt_dma_window *window)
{
	/* Buses that say nothing about DMA are passed over up to the first that does (a
	 * PCI bridge below the host bridge).  From there on each has to have a record. */
	APTR bus = dt_find_up(DeviceTreeBase, DT_GetParent(key), (CONST_STRPTR) "dma-ranges");
	struct dt_span span = dt_memory_span(addr, len);

	if (bus == NULL || len == 0)
	{
		Kprintf("[devtree] %s: no dma-ranges for %s\n", __func__, DT_GetKeyName(key));
		return FALSE;
	}
	if (!DT_HasGuestRanges(DeviceTreeBase) && !dt_legacy_ram(DeviceTreeBase, &span))
	{
		Kprintf("[devtree] %s: 0x%08lx is not in Emu68's RAM\n", __func__, addr);
		return FALSE;
	}
	if (!dt_to_bus(DeviceTreeBase, bus, &span))
		return FALSE;

	window->start = addr - (u32)span.below;
	window->end = addr + (u32)span.above;
	window->offset = span.addr - addr;
	return TRUE;
}

/**
 * DT_GetDmaWindow() - Find a DMA window through the node's parent bus alone; for vchiq.device only.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the device's node.
 * @phys: the 68k address of a buffer the window has to contain.
 * @len: the buffer's size in bytes, not 0.
 * @dma: gets the address the device uses for @phys.
 * @cpu_start: gets the window's first 68k address.
 * @cpu_end: gets the window's end, exclusive; 0xFFFFFFFF when it reaches 4 GiB.
 *
 * Return: TRUE if the device reaches the whole buffer with 32-bit addresses; on FALSE the outputs are
 * unchanged.
 */
BOOL DT_GetDmaWindow(APTR DeviceTreeBase, APTR key, u32 phys, u32 len, u32 *dma, u32 *cpu_start, u32 *cpu_end)
{
	struct dt_span span = dt_memory_span(phys, len);

	if (len == 0 || !dt_cross(DeviceTreeBase, DT_GetParent(key), (CONST_STRPTR) "dma-ranges", FALSE, &span) ||
		!dt_fits_32(&span))
		return FALSE;
	*dma = (u32)span.addr;
	*cpu_start = phys - (u32)span.below;
	*cpu_end = phys + (u32)span.above;
	return TRUE;
}

/**
 * DT_GetEmu68Range() - Read one of the memory regions Emu68 keeps, a property of /emu68.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @name: the property's name, e.g. "vc4-mem".
 * @base: gets the region's 68k address.
 * @size: gets its size in bytes.
 *
 * Return: TRUE if Emu68 sets the property; on FALSE the outputs are unchanged.
 */
BOOL DT_GetEmu68Range(APTR DeviceTreeBase, CONST_STRPTR name, u32 *base, u32 *size)
{
	APTR key = DT_OpenKey((CONST_STRPTR) "/emu68");
	if (key == NULL)
		return FALSE;

	APTR prop = DT_FindProperty(key, name);
	BOOL found = DT_GetPropLen(prop) >= 2u * sizeof(__be32);
	if (found)
	{
		const __be32 *v = DT_GetPropValue(prop);
		*base = be32(v[0]);
		*size = be32(v[1]);
	}
	DT_CloseKey(key);
	return found;
}

/* The path the property @name of the node @table (/aliases, /__symbols__) holds; NULL if none. */
static CONST_STRPTR dt_path_of(APTR DeviceTreeBase, CONST_STRPTR table, CONST_STRPTR name)
{
	APTR key = DT_OpenKey(table);
	if (key == NULL)
	{
		Kprintf("[devtree] %s: Failed to open key %s\n", __func__, table);
		return NULL;
	}

	CONST_STRPTR value = DT_GetPropValue(DT_FindProperty(key, name));
	DT_CloseKey(key);

	if (value == NULL)
		Kprintf("[devtree] %s: %s has no %s\n", __func__, table, name);
	return value;
}

/**
 * DT_GetAlias() - Look up the path an entry of /aliases names.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @alias: the entry's name, e.g. "ethernet0".
 *
 * Return: the path, a string in the tree; NULL if there is no such alias.
 */
CONST_STRPTR DT_GetAlias(APTR DeviceTreeBase, CONST_STRPTR alias)
{
	return dt_path_of(DeviceTreeBase, (CONST_STRPTR) "/aliases", alias);
}

/**
 * DT_OpenSymbol() - Open the node a label names in /__symbols__.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @label: the label, e.g. "vchiq".
 *
 * Return: the node from DT_OpenKey(); NULL if the tree has no symbols or no such label.
 */
APTR DT_OpenSymbol(APTR DeviceTreeBase, CONST_STRPTR label)
{
	CONST_STRPTR path = dt_path_of(DeviceTreeBase, (CONST_STRPTR) "/__symbols__", label);
	return path != NULL ? DT_OpenKey(path) : NULL;
}

/*
 * dt_next - the node after @node, a parent before its children, in the part of
 * the tree at and below @top; NULL behind the last.
 */
static APTR dt_next(APTR DeviceTreeBase, APTR top, APTR node)
{
	APTR next = DT_GetChild(node, NULL);

	while (next == NULL && node != top)
	{
		APTR parent = DT_GetParent(node);
		next = DT_GetChild(parent, node);
		node = parent;
	}
	return next;
}

/**
 * DT_FindByPHandle() - Find the node with a given "phandle", the number other nodes refer to it by.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node to search from; it and everything below it is searched.
 * @phandle: the number.
 *
 * Return: the node; NULL if none has it or @key is NULL.
 */
APTR DT_FindByPHandle(APTR DeviceTreeBase, APTR key, u32 phandle)
{
	/* The search ends at a NULL @key at once: DT_GetChild(NULL) would start at the root's children */
	for (APTR node = key; node != NULL; node = dt_next(DeviceTreeBase, key, node))
	{
		APTR p = DT_FindProperty(node, (CONST_STRPTR) "phandle");
		if (DT_GetPropLen(p) >= sizeof(__be32) && be32(*(const __be32 *)DT_GetPropValue(p)) == phandle)
			return node;
	}
	return NULL;
}

/**
 * DT_FindCompatible() - Find the next node that is compatible with @name.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @after: the node to continue behind, e.g. the last one found; NULL to start at the root.
 * @name: the entry of "compatible" to look for.
 * @status: whether a node has to pass DT_IsAvailable().
 *
 * Return: the node; NULL if there is no further one.
 */
APTR DT_FindCompatible(APTR DeviceTreeBase, APTR after, CONST_STRPTR name, enum dt_status_test status)
{
	APTR root = DT_OpenKey((CONST_STRPTR) "/");
	APTR node = after != NULL ? dt_next(DeviceTreeBase, root, after) : root;

	while (node != NULL && !(DT_IsCompatible(DeviceTreeBase, node, name) &&
							 (status == DT_STATUS_ANY || DT_IsAvailable(DeviceTreeBase, node))))
		node = dt_next(DeviceTreeBase, root, node);
	DT_CloseKey(root);
	return node;
}

/**
 * DT_GetInterrupt() - Find the GIC number of a node's interrupt.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node.
 * @index: which entry of the node's "interrupts", from 0.
 *
 * Takes the interrupt parent for a GIC without a check.
 *
 * Return: the absolute number (SPI + 32, PPI + 16); -1 if the entry or the interrupt parent is missing.
 */
s32 DT_GetInterrupt(APTR DeviceTreeBase, APTR key, u32 index)
{
	/* The interrupt parent is the node named by the nearest "interrupt-parent" at
	 * or above this one.  Its #interrupt-cells is the length of one entry of
	 * "interrupts".  The parent is the GIC, whose entry is <type number flags>. */
	APTR named_at = dt_find_up(DeviceTreeBase, key, (CONST_STRPTR) "interrupt-parent");
	const u32 phandle = DT_GetPropertyValueULONG(DeviceTreeBase, named_at, "interrupt-parent", 0);

	APTR root = DT_OpenKey((CONST_STRPTR) "/");
	APTR interrupt_parent = DT_FindByPHandle(DeviceTreeBase, root, phandle);
	const u32 interrupt_cells = DT_GetPropertyValueULONG(DeviceTreeBase, interrupt_parent, "#interrupt-cells", 0);
	DT_CloseKey(root);

	if (interrupt_parent == NULL || interrupt_cells < 2)
	{
		Kprintf("[devtree] %s: Failed to find a usable interrupt-parent\n", __func__);
		return -1;
	}

	APTR prop = DT_FindProperty(key, (CONST_STRPTR) "interrupts");
	if (prop == NULL)
	{
		Kprintf("[devtree] %s: Failed to find interrupts property\n", __func__);
		return -1;
	}

	const __be32 *interrupts = DT_GetPropValue(prop);
	const u32 len = DT_GetPropLen(prop);

	if (len / sizeof(__be32) < (index + 1) * interrupt_cells)
	{
		Kprintf("[devtree] %s: Interrupt index out of range\n", __func__);
		return -1;
	}

	const __be32 *ptr = interrupts + index * interrupt_cells;

	const u32 interrupt_type = be32(ptr[0]);
	u32 interrupt_number = be32(ptr[1]);

	if (interrupt_type == 0)
		interrupt_number += 32u; // SPI
	else if (interrupt_type == 1)
		interrupt_number += 16u; // PPI

#ifdef TRACE
	const u32 interrupt_flags = interrupt_cells >= 3 ? be32(ptr[2]) : 0;
	char *trigger;
	switch (interrupt_flags & 0xf)
	{
	case 1:
		trigger = "edge rising";
		break;
	case 2:
		trigger = "edge falling";
		break;
	case 4:
		trigger = "level high";
		break;
	case 8:
		trigger = "level low";
		break;
	default:
		trigger = "unknown";
		break;
	}

	KprintfT("[devtree] %s: Found interrupt: irq=%lu trigger=%s\n", __func__, (ULONG)interrupt_number, trigger);
#endif

	return (s32)interrupt_number;
}
