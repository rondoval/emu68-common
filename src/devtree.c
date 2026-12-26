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
#include <iomem.h>
#include <strutil.h>
#include <timing.h>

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

/* Cells in a row: what is left of a property, or a part of one. */
struct dt_cells
{
	const __be32 *at;
	u32 count;
};

/* The cells of a property; none if it is missing. */
static struct dt_cells dt_property_cells(APTR DeviceTreeBase, APTR key, const char *propname)
{
	APTR prop = DT_FindProperty(key, (CONST_STRPTR)propname);

	return (struct dt_cells){.at = DT_GetPropValue(prop), .count = DT_GetPropLen(prop) / sizeof(__be32)};
}

/* The cell @index in CPU order; @def_val behind the last one. */
static u32 dt_cell(const struct dt_cells *cells, u32 index, u32 def_val)
{
	return index < cells->count ? be32(cells->at[index]) : def_val;
}

/* Take the first @count cells off the list, into @taken; FALSE, nothing taken, if it is shorter. */
static BOOL dt_take_cells(struct dt_cells *list, u32 count, struct dt_cells *taken)
{
	if (count > list->count)
		return FALSE;
	*taken = (struct dt_cells){.at = list->at, .count = count};
	list->at += count;
	list->count -= count;
	return TRUE;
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
	const struct dt_cells value = dt_property_cells(DeviceTreeBase, key, propname);

	return dt_cell(&value, 0, def_val);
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

/* A block of addresses that is being translated. */
struct dt_span
{
	u64 addr;  /* the first address, in the address space of the current bus */
	u64 len;   /* the size in bytes */
	u32 space; /* dt_space() of addr */
};

/* One record of "ranges" or "dma-ranges": a block of addresses on both sides of a bus. */
struct dt_record
{
	u64 child;		  /* the first address on the bus */
	u64 parent;		  /* the first address on the parent bus */
	u64 size;		  /* the size in bytes */
	u32 child_space;  /* dt_space() of child */
	u32 parent_space; /* dt_space() of parent */
};

/* A block of memory, and where the devices on a bus see it. */
struct dt_dma
{
	u64 cpu;   /* the 68k address of the block */
	u64 bus;   /* its DMA address on the current bus */
	u64 size;  /* the size in bytes */
	u32 space; /* dt_space() of bus */
};

/* One record of a "reg". */
struct dt_reg
{
	u64 addr;
	u64 size;
	u32 space; /* dt_space() of addr */
};

/* The space an address is in: memory, I/O or configuration (0)
 * on a PCI bus; other buses have only one, 0. */
static u32 dt_space(const struct dt_cells *address)
{
	if (address->count != DT_PCI_ADDRESS_CELLS)
		return 0;
	const u32 attributes = be32(address->at[0]);
	return (attributes & DT_PCI_SPACE_MEMORY) != 0 ? DT_PCI_SPACE_MEMORY : attributes & DT_PCI_SPACE_IO;
}

/* Take an address of @cells cells off the list, and the space it is in; 0 and 0 if the list is
 * shorter.  Of a PCI address's three cells the number keeps the last two, the address. */
static u64 dt_take_address(struct dt_cells *list, u32 cells, u32 *space)
{
	struct dt_cells address = {0};

	dt_take_cells(list, cells, &address);
	*space = dt_space(&address);
	return DT_GetNumber(address.at, address.count);
}

/* The @index-th <address, size> record of the "reg" of @key, in the cells of
 * its parent bus; FALSE if there is none. */
static BOOL dt_get_reg(APTR DeviceTreeBase, APTR key, u32 index, struct dt_reg *reg)
{
	const APTR bus = DT_GetParent(key);
	const u32 addr_cells = DT_GetPropertyValueULONG(DeviceTreeBase, bus, "#address-cells", 2);
	const u32 size_cells = DT_GetPropertyValueULONG(DeviceTreeBase, bus, "#size-cells", 1);
	struct dt_cells records = dt_property_cells(DeviceTreeBase, key, "reg");
	struct dt_cells record;

	do
	{
		if (addr_cells == 0 || !dt_take_cells(&records, addr_cells + size_cells, &record))
			return FALSE;
	} while (index-- != 0);

	reg->addr = dt_take_address(&record, addr_cells, &reg->space);
	reg->size = DT_GetNumber(record.at, record.count);
	return TRUE;
}

/**
 * dt_take_record() - Remove a record of "ranges" or "dma-ranges" from the start of a list of cells.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @bus: the node that has the property.
 * @list: the list. Afterwards it begins with the next record.
 * @record: receives the record.
 *
 * A record has three parts:
 *
 *     child address     address on the bus, #address-cells of the bus
 *     parent address    address on the parent bus, #address-cells of the parent bus
 *     size              #size-cells of the bus
 *
 * Return: TRUE; FALSE if there are no more records. Then @record is not changed.
 */
static BOOL dt_take_record(APTR DeviceTreeBase, APTR bus, struct dt_cells *list, struct dt_record *record)
{
	const u32 child_cells = DT_GetPropertyValueULONG(DeviceTreeBase, bus, "#address-cells", 2);
	const u32 parent_cells = DT_GetPropertyValueULONG(DeviceTreeBase, DT_GetParent(bus), "#address-cells", 2);
	const u32 size_cells = DT_GetPropertyValueULONG(DeviceTreeBase, bus, "#size-cells", 1);
	const u32 record_cells = child_cells + parent_cells + size_cells;
	struct dt_cells cells;

	if (record_cells == 0 || !dt_take_cells(list, record_cells, &cells))
		return FALSE;
	record->child = dt_take_address(&cells, child_cells, &record->child_space);
	record->parent = dt_take_address(&cells, parent_cells, &record->parent_space);
	record->size = DT_GetNumber(cells.at, cells.count);
	return TRUE;
}

/**
 * dt_cross() - Translate a span from a bus to its parent bus.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @bus: the node of the bus.
 * @span: the span. Receives the address on the parent bus.
 *
 * The first record of "ranges" that covers the whole span is used. If the property is empty, the
 * addresses are the same on both sides.
 *
 * Return: TRUE; FALSE if no record covers the span or the bus has no "ranges". Then @span is not changed.
 */
static BOOL dt_cross(APTR DeviceTreeBase, APTR bus, struct dt_span *span)
{
	if (DT_FindProperty(bus, (CONST_STRPTR) "ranges") == NULL)
	{
		Kprintf("[devtree] %s: %s has no ranges to map 0x%lx%08lx with\n", __func__, DT_GetKeyName(bus),
				(ULONG)(span->addr >> 32), (ULONG)span->addr);
		return FALSE;
	}

	struct dt_cells records = dt_property_cells(DeviceTreeBase, bus, "ranges");
	struct dt_record record;
	if (records.count == 0) /* an empty property: the addresses are the same on both sides */
		return TRUE;

	while (dt_take_record(DeviceTreeBase, bus, &records, &record))
	{
		/* Compare distances from the start of the record. The end address would overflow for a
		 * record that ends at the top of the 64-bit address space. */
		const u64 offset = span->addr - record.child;

		if (span->space == record.child_space && span->addr >= record.child && offset < record.size &&
			span->len <= record.size - offset)
		{
			span->addr = record.parent + offset;
			span->space = record.parent_space;
			return TRUE;
		}
	}

	Kprintf("[devtree] %s: ranges of %s does not map 0x%lx%08lx\n", __func__, DT_GetKeyName(bus),
			(ULONG)(span->addr >> 32), (ULONG)span->addr);
	return FALSE;
}

/* Whether the whole span lies below 4 GiB. */
static BOOL dt_fits_32(const struct dt_span *span)
{
	return span->addr <= 0xFFFFFFFFu && span->len - 1u <= 0xFFFFFFFFu - span->addr;
}

/* ---- Legacy mode: what a tree without "guest-ranges" leaves open ----
 *
 * Such a tree comes from an Emu68 that edited it only in part.  Two facts about
 * those builds stand in for the rest, and the place where they put what is a node
 * of /reserved-memory now.  This block and the calls into it go when no supported
 * Emu68 lacks the flag. */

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

/* One of Emu68's memory regions as those builds state it. */
struct dt_legacy_region
{
	const char *name;	  /* what its node in /reserved-memory is compatible with */
	const char *property; /* its property of /emu68; NULL for the zone of cma.resource, a node there */
	enum dt_cache cache;  /* how those builds map it; the tree does not say */
};

static const struct dt_legacy_region dt_legacy_regions[] = {
	{"emu68,cma", NULL, DT_CACHE_UNCACHED},
	{"emu68,rtg-memory", "vc4-mem", DT_CACHE_WRITE_THROUGH},
	/* Uncached since October 2026, write-through before.  What a driver does for the
	 * latter is right for both. */
	{"emu68,unicam-memory", "unicam-mem", DT_CACHE_WRITE_THROUGH},
};

#define DT_LEGACY_REGIONS (sizeof(dt_legacy_regions) / sizeof(dt_legacy_regions[0]))

/**
 * dt_legacy_get_region() - Read one of Emu68's memory regions from /emu68.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @form: which one, and where it is.
 * @region: gets the region; unchanged on failure.
 *
 * Return: TRUE if Emu68 has it; FALSE also for one it found no place for, which has the address 0.
 */
static BOOL dt_legacy_get_region(APTR DeviceTreeBase, const struct dt_legacy_region *form, struct dt_memory_region *region)
{
	u32 base = 0;
	u32 size = 0;

	if (form->property != NULL)
	{
		DT_GetEmu68Range(DeviceTreeBase, (CONST_STRPTR)form->property, &base, &size);
	}
	else
	{
		struct dt_reg zone = {0};
		APTR cma = DT_OpenKey((CONST_STRPTR) "/emu68/cma@0");
		dt_get_reg(DeviceTreeBase, cma, 0, &zone);
		DT_CloseKey(cma);
		base = (u32)zone.addr;
		size = (u32)zone.size;
	}

	if (base == 0 || size == 0)
		return FALSE;
	*region = (struct dt_memory_region){.base = base, .size = size, .cache = form->cache};
	return TRUE;
}

/**
 * dt_legacy_ram() - Get the RAM of the 68k as one block.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 *
 * It goes from the start of /memory to the end of its last block or of Emu68's last region.  The
 * regions (RTG memory, the camera buffer, the zone of cma.resource) are RAM that devices can access
 * but /memory does not list.  Emu68 takes them from the top of the block that ends below 1 GiB.  With
 * 2 GiB or more another block follows; on a board with 1 GiB or less they are the highest RAM there is.
 *
 * Return: the block, its DMA address being the 68k address; size 0 if the tree has no RAM.
 */
static struct dt_dma dt_legacy_ram(APTR DeviceTreeBase)
{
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

	for (u32 i = 0; i < DT_LEGACY_REGIONS; i++)
	{
		struct dt_memory_region region;
		if (dt_legacy_get_region(DeviceTreeBase, &dt_legacy_regions[i], &region))
			end = dt_legacy_ram_end(end, region.base, region.size);
	}
	return (struct dt_dma){.cpu = start, .bus = start, .size = end > start ? end - start : 0};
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
		if (!dt_cross(DeviceTreeBase, bus, span))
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

/**
 * dt_dma_translate() - Translate the part of a memory block that a record covers.
 * @block: the block, on the parent bus. Receives the part of it that the record covers, on the bus.
 * @record: a record of the "dma-ranges" of the bus.
 *
 * Return: TRUE; FALSE if the record does not cover any part of the block. Then @block is not changed.
 */
static BOOL dt_dma_translate(struct dt_dma *block, const struct dt_record *record)
{
	/* The part that both cover starts where the later one of the two starts. The other one has bytes
	 * before that, which are skipped. */
	const BOOL block_is_later = block->bus >= record->parent;
	const u64 skip_in_record = block_is_later ? block->bus - record->parent : 0;
	const u64 skip_in_block = block_is_later ? 0 : record->parent - block->bus;

	if (block->space != record->parent_space || skip_in_record >= record->size || skip_in_block >= block->size)
		return FALSE;

	const u64 left_in_record = record->size - skip_in_record;

	block->cpu += skip_in_block;
	block->size -= skip_in_block;
	if (block->size > left_in_record)
		block->size = left_in_record;
	block->bus = record->child + skip_in_record;
	block->space = record->child_space;
	return TRUE;
}

/**
 * dt_get_dma() - Get a memory block that the devices on a bus can access by DMA.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @bus: the node of the bus.
 * @memory: the memory at the root of the tree.
 * @index: the number of the block, from 0.
 * @block: receives the block.
 *
 * At the root there is one block, @memory. Each bus on the way down to @bus translates the blocks of its
 * parent. With several records in its "dma-ranges", one block can become several.
 *
 * The function calls itself for the parent bus. The depth is that of the bus in the tree, at most four
 * in the trees of the Pi.
 *
 * Return: TRUE; FALSE if there is no such block. Then the content of @block is undefined.
 */
static BOOL dt_get_dma(APTR DeviceTreeBase, APTR bus, const struct dt_dma *memory, u32 index, struct dt_dma *block)
{
	APTR parent = DT_GetParent(bus);

	if (parent == NULL) /* this is the root */
	{
		*block = *memory;
		return index == 0 && memory->size != 0;
	}
	if (DT_FindProperty(bus, (CONST_STRPTR) "dma-ranges") == NULL)
		return FALSE;

	const struct dt_cells records = dt_property_cells(DeviceTreeBase, bus, "dma-ranges");
	if (records.count == 0) /* an empty property: the addresses are the same on both sides */
		return dt_get_dma(DeviceTreeBase, parent, memory, index, block);

	/* Each record that covers a part of one of the parent bus's blocks gives a block of this bus */
	for (u32 i = 0;; i++)
	{
		struct dt_cells list = records;
		struct dt_record record;
		struct dt_dma above;

		if (!dt_get_dma(DeviceTreeBase, parent, memory, i, &above))
			return FALSE; /* the parent bus has no more blocks */

		while (dt_take_record(DeviceTreeBase, bus, &list, &record))
		{
			*block = above;
			if (dt_dma_translate(block, &record) && index-- == 0)
				return TRUE;
		}
	}
}

/**
 * DT_GetDmaWindow() - Get a window of 68k memory that a device can access by DMA.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node of the device.
 * @index: the number of the window, from 0.
 * @window: receives the window; unchanged on failure.
 *
 * Return: TRUE; FALSE if there is no such window.
 */
BOOL DT_GetDmaWindow(APTR DeviceTreeBase, APTR key, u32 index, struct dt_dma_window *window)
{
	/* Buses without "dma-ranges" are skipped up to the first that has it (a PCI bridge below the
	 * host bridge). All buses above that one need the property. */
	APTR bus = dt_find_up(DeviceTreeBase, DT_GetParent(key), (CONST_STRPTR) "dma-ranges");
	struct dt_dma memory = {.size = 0xFFFFFFFFu}; /* the end, 4 GiB, would not fit a window */
	struct dt_dma block;

	if (!DT_HasGuestRanges(DeviceTreeBase))
		memory = dt_legacy_ram(DeviceTreeBase);
	if (bus == NULL || !dt_get_dma(DeviceTreeBase, bus, &memory, index, &block))
	{
		if (index == 0)
			Kprintf("[devtree] %s: %s cannot access memory by DMA\n", __func__, DT_GetKeyName(key));
		return FALSE;
	}

	window->start = (u32)block.cpu;
	window->end = (u32)(block.cpu + block.size);
	window->offset = block.bus - block.cpu;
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

	const struct dt_cells region = dt_property_cells(DeviceTreeBase, key, (const char *)name);
	const BOOL found = region.count >= 2;
	if (found)
	{
		*base = be32(region.at[0]);
		*size = be32(region.at[1]);
	}
	DT_CloseKey(key);
	return found;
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
	APTR key = DT_OpenKey((CONST_STRPTR) "/aliases");
	if (key == NULL)
	{
		Kprintf("[devtree] %s: Failed to open key /aliases\n", __func__);
		return NULL;
	}

	CONST_STRPTR value = DT_GetPropValue(DT_FindProperty(key, alias));
	DT_CloseKey(key);

	if (value == NULL)
		Kprintf("[devtree] %s: /aliases has no %s\n", __func__, alias);
	return value;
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
		const struct dt_cells own = dt_property_cells(DeviceTreeBase, node, "phandle");
		if (own.count != 0 && be32(*own.at) == phandle)
			return node;
	}
	return NULL;
}

/**
 * dt_find_compatible() - Find a node that is compatible with @name in a part of the tree.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @top: the node whose part of the tree is searched.
 * @node: the first node to look at, @top or one below it; NULL finds nothing.
 * @name: the entry of "compatible" to look for.
 * @status: whether a node has to pass DT_IsAvailable().
 *
 * Return: the node; NULL if there is none from @node on.
 */
static APTR dt_find_compatible(APTR DeviceTreeBase, APTR top, APTR node, CONST_STRPTR name, enum dt_status_test status)
{
	while (node != NULL && !(DT_IsCompatible(DeviceTreeBase, node, name) &&
							 (status == DT_STATUS_ANY || DT_IsAvailable(DeviceTreeBase, node))))
		node = dt_next(DeviceTreeBase, top, node);
	return node;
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
	APTR first = after != NULL ? dt_next(DeviceTreeBase, root, after) : root;
	APTR node = dt_find_compatible(DeviceTreeBase, root, first, name, status);

	DT_CloseKey(root);
	return node;
}

/* ---- What Emu68 keeps back: RAM, and parts of a controller ---- */

/**
 * dt_region_cache() - Read how Emu68 maps a region of /reserved-memory.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the region's node.
 *
 * Return: the mapping; DT_CACHE_UNKNOWN if the node has no "emu68,cache" or another value.
 */
static enum dt_cache dt_region_cache(APTR DeviceTreeBase, APTR key)
{
	APTR p = DT_FindProperty(key, (CONST_STRPTR) "emu68,cache");

	if (dt_is_string(DeviceTreeBase, p, "write-through"))
		return DT_CACHE_WRITE_THROUGH;
	if (dt_is_string(DeviceTreeBase, p, "uncached"))
		return DT_CACHE_UNCACHED;
	return DT_CACHE_UNKNOWN;
}

/**
 * dt_get_reserved_region() - Read a memory region from its node in /reserved-memory.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @name: what the node is compatible with.
 * @region: gets the region; unchanged on failure.
 *
 * Return: TRUE if there is such a node and the 68k can address all of the region.
 */
static BOOL dt_get_reserved_region(APTR DeviceTreeBase, CONST_STRPTR name, struct dt_memory_region *region)
{
	APTR reserved = DT_OpenKey((CONST_STRPTR) "/reserved-memory");
	APTR key = dt_find_compatible(DeviceTreeBase, reserved, reserved, name, DT_STATUS_OKAY);
	struct dt_reg reg;
	APTR base = NULL;

	if (dt_get_reg(DeviceTreeBase, key, 0, &reg))
	{
		struct dt_span span = {.addr = reg.addr, .len = reg.size, .space = reg.space};
		base = dt_to_68k(DeviceTreeBase, reserved, &span);
	}
	DT_CloseKey(reserved);

	if (base == NULL)
		return FALSE;
	*region = (struct dt_memory_region){
		.base = (u32)base, .size = (u32)reg.size, .cache = dt_region_cache(DeviceTreeBase, key)};
	return TRUE;
}

/**
 * DT_GetMemoryRegion() - Find a block of RAM that Emu68 keeps back for one use.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @name: what the region is compatible with, e.g. "emu68,rtg-memory".
 * @region: gets its place, its size and how it is mapped; unchanged on failure.
 *
 * Return: TRUE if Emu68 has such a region.
 */
BOOL DT_GetMemoryRegion(APTR DeviceTreeBase, CONST_STRPTR name, struct dt_memory_region *region)
{
	if (dt_get_reserved_region(DeviceTreeBase, name, region))
		return TRUE;

	for (u32 i = 0; i < DT_LEGACY_REGIONS; i++)
	{
		if (strcmp((const char *)name, dt_legacy_regions[i].name) == 0)
			return dt_legacy_get_region(DeviceTreeBase, &dt_legacy_regions[i], region);
	}
	return FALSE;
}

#define DT_LEGACY_SYSTEM_TIMER 0xF2003000u /* where every Emu68 without "guest-ranges" maps the system timer */
#define DT_LEGACY_DEBUG_PORT 0xDEADBEEFu   /* where an Emu68 without "debug-port" has the port */

/* The BCM2835's system timer. */
#define DT_SYSTEM_TIMER_HZ 1000000u  /* its only rate: a clock without a scale counts in us */
#define DT_SYSTEM_TIMER_COUNT 0x04u /* the counter's low word */

/* The HPET, by its specification 1.0a. */
#define DT_HPET_CAPABILITIES 0x00u
#define DT_HPET_COUNTER_IS_64_BIT (1u << 13)
#define DT_HPET_PERIOD 0x04u			 /* the length of a tick, in fs */
#define DT_HPET_PERIOD_MAX 100000000u	 /* the longest one allowed: 10 MHz */
#define DT_HPET_CONFIGURATION 0x10u
#define DT_HPET_COUNTER_RUNS (1u << 0)
#define DT_HPET_COUNT 0xF0u				 /* the counter's low word */
#define DT_FS_PER_US 1000000000u

/**
 * dt_get_system_timer() - Find the system timer of a Pi.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @clock: gets the timer; unchanged on failure.
 *
 * Return: FALSE if there is no such timer or it does not run at 1 MHz.
 */
static BOOL dt_get_system_timer(APTR DeviceTreeBase, struct clock *clock)
{
	APTR key = DT_FindCompatible(DeviceTreeBase, NULL, (CONST_STRPTR) "brcm,bcm2835-system-timer", DT_STATUS_ANY);
	if (key == NULL)
		return FALSE;

	const u32 rate = DT_GetPropertyValueULONG(DeviceTreeBase, key, "clock-frequency", 0);
	if (rate != DT_SYSTEM_TIMER_HZ)
	{
		Kprintf("[devtree] %s: the system timer runs at %lu Hz, not 1 MHz\n", __func__, (ULONG)rate);
		return FALSE;
	}

	u8 *registers = DT_GetBaseAddressVirtual(DeviceTreeBase, key, 0);
	if (registers == NULL && !DT_HasGuestRanges(DeviceTreeBase))
		registers = (u8 *)DT_LEGACY_SYSTEM_TIMER;
	if (registers == NULL)
		return FALSE;

	*clock = (struct clock){.count = (const volatile __le32 *)(registers + DT_SYSTEM_TIMER_COUNT), .scale = 0};
	return TRUE;
}

/**
 * dt_hpet_scale() - Turn the HPET's period into the scale of a clock.
 * @period: the length of a tick in fs, less than 1 us.
 *
 * Divides bit by bit: most modules have no 64-bit division to link.
 *
 * Return: @period / 1 us * 2^32, rounded down.
 */
static u32 dt_hpet_scale(u32 period)
{
	u32 scale = 0;

	for (u32 bit = 0; bit < 32; bit++)
	{
		period <<= 1;
		scale <<= 1;
		if (period >= DT_FS_PER_US)
		{
			period -= DT_FS_PER_US;
			scale |= 1;
		}
	}
	return scale;
}

/**
 * dt_get_hpet() - Find the HPET of a PC.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @clock: gets the HPET's counter; unchanged on failure.
 *
 * Writes no register: the HPET has other users, and Emu68 started it.
 *
 * Return: FALSE if there is no HPET, or its counter has 32 bits, no valid period or stands still.
 */
static BOOL dt_get_hpet(APTR DeviceTreeBase, struct clock *clock)
{
	APTR key = DT_FindCompatible(DeviceTreeBase, NULL, (CONST_STRPTR) "intel,ce4100-hpet", DT_STATUS_OKAY);
	if (key == NULL)
		return FALSE;

	u8 *registers = DT_GetBaseAddressVirtual(DeviceTreeBase, key, 0);
	if (registers == NULL)
		return FALSE;

	const u32 capabilities = mmio_read32(registers + DT_HPET_CAPABILITIES);
	const u32 period = mmio_read32(registers + DT_HPET_PERIOD);
	const u32 configuration = mmio_read32(registers + DT_HPET_CONFIGURATION);
	if ((capabilities & DT_HPET_COUNTER_IS_64_BIT) == 0 || (configuration & DT_HPET_COUNTER_RUNS) == 0 ||
		period == 0 || period > DT_HPET_PERIOD_MAX)
	{
		Kprintf("[devtree] %s: unusable: capabilities 0x%08lx, period %lu fs, configuration 0x%08lx\n", __func__,
				(ULONG)capabilities, (ULONG)period, (ULONG)configuration);
		return FALSE;
	}

	*clock = (struct clock){.count = (const volatile __le32 *)(registers + DT_HPET_COUNT), .scale = dt_hpet_scale(period)};
	return TRUE;
}

/**
 * DT_GetClock() - Find the clock that timing.h reads.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @clock: gets the clock; unchanged on failure.
 *
 * Return: FALSE if the machine has neither a system timer at 1 MHz nor a usable HPET.
 */
BOOL DT_GetClock(APTR DeviceTreeBase, struct clock *clock)
{
	return dt_get_system_timer(DeviceTreeBase, clock) || dt_get_hpet(DeviceTreeBase, clock);
}

/**
 * DT_GetDebugPort() - Find the address that takes the bytes for Emu68's log.
 * @DeviceTreeBase: devicetree.resource, or NULL.
 *
 * Prints nothing, as every debug print comes through here.
 *
 * Return: the address.
 */
APTR DT_GetDebugPort(APTR DeviceTreeBase)
{
	if (DeviceTreeBase == NULL)
		return (APTR)DT_LEGACY_DEBUG_PORT;

	APTR key = DT_OpenKey((CONST_STRPTR) "/emu68/diag");
	const u32 port = DT_GetPropertyValueULONG(DeviceTreeBase, key, "debug-port", DT_LEGACY_DEBUG_PORT);
	DT_CloseKey(key);
	return (APTR)port;
}

/**
 * DT_IsPinFree() - Test whether a driver may take a pin of a GPIO controller.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @controller: the controller's node.
 * @pin: the pin, from 0.
 *
 * Return: FALSE if a record of "gpio-reserved-ranges" holds the pin or @controller is NULL; else TRUE.
 */
BOOL DT_IsPinFree(APTR DeviceTreeBase, APTR controller, u32 pin)
{
	struct dt_cells records = dt_property_cells(DeviceTreeBase, controller, "gpio-reserved-ranges");
	struct dt_cells record; /* <first count> */

	while (dt_take_cells(&records, 2, &record))
	{
		const u32 first = be32(record.at[0]);
		const u32 count = be32(record.at[1]);

		/* Not pin < first + count: the sum can wrap */
		if (pin >= first && pin - first < count)
			return FALSE;
	}
	return controller != NULL;
}

/**
 * DT_IsDmaChannelFree() - Test whether a driver may take a channel of a DMA controller.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @controller: the controller's node.
 * @channel: the channel, the number of its bit in the mask.
 *
 * Return: TRUE if the controller's mask has the channel, or it has no mask; FALSE for a NULL @controller.
 */
BOOL DT_IsDmaChannelFree(APTR DeviceTreeBase, APTR controller, u32 channel)
{
	const char *name = "dma-channel-mask";

	/* The SoC's controllers had a property of their own before there was a common one, and
	 * most of the Pi firmware's nodes have that alone */
	if (DT_FindProperty(controller, (CONST_STRPTR)name) == NULL)
		name = "brcm,dma-channel-mask";
	if (DT_FindProperty(controller, (CONST_STRPTR)name) == NULL)
		return controller != NULL;

	const struct dt_cells mask = dt_property_cells(DeviceTreeBase, controller, name);
	return (dt_cell(&mask, channel / 32u, 0) >> (channel % 32u) & 1u) != 0;
}

/* ---- Interrupts ----
 *
 * An interrupt is a "specifier", a few cells that mean something to one node
 * alone: the interrupt parent, whose #interrupt-cells is their number.  That node
 * is an interrupt controller, which is the answer, or a "nexus": a bus whose
 * "interrupt-map" says which interrupt of another node each of its own is wired
 * to.  A PCI host bridge is one; its own interrupts are the four pins INTA to
 * INTD of the slots. */

#define DT_INTERRUPT_MAPS_MAX 8u /* maps in a row before the tree counts as a loop; the Pi's trees have one */

#define DT_PCI_PIN_FIRST 1u		/* INTA, as a PCI device's specifier names it */
#define DT_PCI_PIN_LAST 4u		/* INTD */
#define DT_PCI_INTERRUPT_CELLS 1u /* the specifier is the pin */
#define DT_PCI_DEVFN_MAX 255u	/* device 31, function 7 */
#define DT_PCI_DEVFN_SHIFT 8u	/* device and function in the first cell of a PCI address */
#define DT_PCI_BUS_SHIFT 16u	/* the bus number there */

/* A GIC's specifier: <type number flags>. */
#define DT_GIC_COMPATIBLE "arm,gic-400"
#define DT_GIC_CELLS_MIN 2u /* type and number */
#define DT_GIC_TYPE_SPI 0u	/* a shared peripheral interrupt */
#define DT_GIC_TYPE_PPI 1u	/* a private one of each core */
#define DT_GIC_SPI_FIRST 32u /* the GIC's number of SPI 0 */
#define DT_GIC_PPI_FIRST 16u /* and of PPI 0 */

/* Take a phandle off the list; the node it names, NULL if there is none. */
static APTR dt_take_node(APTR DeviceTreeBase, struct dt_cells *list)
{
	struct dt_cells phandle;

	if (!dt_take_cells(list, 1, &phandle))
		return NULL;
	APTR root = DT_OpenKey((CONST_STRPTR) "/");
	APTR node = DT_FindByPHandle(DeviceTreeBase, root, be32(*phandle.at));
	DT_CloseKey(root);
	return node;
}

/* Take an interrupt of the node @parent off the list, a specifier as long as that
 * node says.  FALSE if the list is shorter or the node takes no interrupts. */
static BOOL dt_take_interrupt(APTR DeviceTreeBase, APTR parent, struct dt_cells *list, struct dt_interrupt *interrupt)
{
	const u32 cells = DT_GetPropertyValueULONG(DeviceTreeBase, parent, "#interrupt-cells", 0);
	struct dt_cells specifier;

	if (cells == 0 || !dt_take_cells(list, cells, &specifier))
		return FALSE;
	*interrupt = (struct dt_interrupt){.controller = parent, .specifier = specifier.at, .cells = cells};
	return TRUE;
}

/*
 * dt_interrupt_parent - the node the "interrupts" of @key belong to: the one its
 * "interrupt-parent" names, or else the node above.  A node above that takes no
 * interrupts itself passes them on in the same way.  NULL if there is none.
 */
static APTR dt_interrupt_parent(APTR DeviceTreeBase, APTR key)
{
	while (key != NULL)
	{
		struct dt_cells named = dt_property_cells(DeviceTreeBase, key, "interrupt-parent");
		if (named.count != 0)
			return dt_take_node(DeviceTreeBase, &named);

		key = DT_GetParent(key);
		if (DT_FindProperty(key, (CONST_STRPTR) "#interrupt-cells") != NULL)
			return key;
	}
	return NULL;
}

/*
 * dt_get_interrupt - the @index-th interrupt of @key as the node itself gives it,
 * in terms of its interrupt parent, which can still be a nexus.
 *
 * "interrupts-extended" names the parent before each specifier, and counts alone
 * when a node has both properties.  All of "interrupts" have the same parent.
 */
static BOOL dt_get_interrupt(APTR DeviceTreeBase, APTR key, u32 index, struct dt_interrupt *interrupt)
{
	const BOOL extended = DT_FindProperty(key, (CONST_STRPTR) "interrupts-extended") != NULL;
	struct dt_cells list = dt_property_cells(DeviceTreeBase, key, extended ? "interrupts-extended" : "interrupts");
	APTR parent = extended ? NULL : dt_interrupt_parent(DeviceTreeBase, key);

	/* The entries before the one asked for are read too: each may have another length */
	do
	{
		if (extended)
			parent = dt_take_node(DeviceTreeBase, &list);
		if (!dt_take_interrupt(DeviceTreeBase, parent, &list, interrupt))
			return FALSE;
	} while (index-- != 0);
	return TRUE;
}

/* The unit address of @key: the address cells of its first "reg" record, none without one. */
static struct dt_cells dt_unit_address(APTR DeviceTreeBase, APTR key)
{
	struct dt_cells reg = dt_property_cells(DeviceTreeBase, key, "reg");
	const u32 cells = DT_GetPropertyValueULONG(DeviceTreeBase, DT_GetParent(key), "#address-cells", 2);

	if (reg.count > cells)
		reg.count = cells;
	return reg;
}

/*
 * dt_map_matches - whether an entry of an "interrupt-map" is for the interrupt looked for.
 *
 * An entry starts with its child side, @child: the unit address of a device on the
 * nexus, then the specifier of one of that device's interrupts.  The interrupt looked
 * for is the same two things, @address and the specifier in @interrupt.  The two are
 * compared cell by cell, under the nexus's "interrupt-map-mask", @mask:
 *
 *     @child    address cells   specifier cells
 *     wanted    @address        @interrupt->specifier
 *     @mask     one cell for each of them
 *
 * Only the bits set in the mask have to be equal.  The Pi's PCIe slots have the mask
 * <0 0 0 7>: the three address cells do not count, so an entry is for every device in
 * the slot, and the specifier, the pin, is compared in its low three bits.
 */
static BOOL dt_map_matches(const struct dt_cells *child, const struct dt_cells *mask, const struct dt_cells *address,
						   const struct dt_interrupt *interrupt)
{
	/* An interrupt of the nexus has a specifier of fixed length; the cells before it are the address */
	const u32 address_cells = child->count - interrupt->cells;

	for (u32 i = 0; i < child->count; i++)
	{
		/* A device without a unit address counts as the one at 0 */
		const u32 wanted = i < address_cells ? dt_cell(address, i, 0) : be32(interrupt->specifier[i - address_cells]);
		const u32 differing = wanted ^ be32(child->at[i]);  /* the bits that are not equal */
		const u32 compared = dt_cell(mask, i, 0xFFFFFFFFu); /* the bits that count: all, where there is no mask */

		if ((differing & compared) != 0)
			return FALSE;
	}
	return TRUE;
}

/*
 * dt_map_interrupt - follow the wire of an interrupt from a nexus to the next node.
 *
 * A nexus handles no interrupts.  It is a bus whose interrupt wires lead on to
 * another node, and its "interrupt-map" is the wiring table: one entry per wire,
 * "this interrupt here is that interrupt there".  This call looks up one wire.
 *
 * The PCIe slot of a CM4 has four wires, INTA to INTD (1 to 4), all to the GIC:
 *
 *     here (the child side)      there (the parent side)
 *     address   specifier        node    address   specifier
 *     0 0 0     1                &gic    -         0 143 4
 *     0 0 0     2                &gic    -         0 144 4
 *     0 0 0     3                &gic    -         0 145 4
 *     0 0 0     4                &gic    -         0 146 4
 *
 * A device in the slot raises INTB: @interrupt is specifier 2 of the PCIe bridge.
 * The second entry matches, and @interrupt becomes specifier <0 144 4> of the GIC.
 *
 * In the tree the table is one row of cells without separators.  How many cells
 * each part has is written elsewhere:
 *
 *     here: address, specifier     the nexus's #address-cells, #interrupt-cells (3 and 1)
 *     node                         one cell, the node's phandle
 *     there: address, specifier    the same two properties of that node (none and 3)
 *
 * So the entries can differ in length, and the table can only be read from its start.
 *
 * On success @interrupt is the one there, and @address is the address there: that
 * node can be a nexus as well, and its table is then searched for these two.  FALSE,
 * both unchanged, if no entry matches or the table is broken before one does.
 */
static BOOL dt_map_interrupt(APTR DeviceTreeBase, struct dt_interrupt *interrupt, struct dt_cells *address)
{
	const APTR nexus = interrupt->controller;
	const u32 child_cells = DT_GetPropertyValueULONG(DeviceTreeBase, nexus, "#address-cells", 0) + interrupt->cells;
	const struct dt_cells mask = dt_property_cells(DeviceTreeBase, nexus, "interrupt-map-mask");
	struct dt_cells map = dt_property_cells(DeviceTreeBase, nexus, "interrupt-map"); /* what is left to read of the table */
	struct dt_cells child; /* the "here" of an entry: address and specifier */

	/* One entry per round.  Every take below removes the cells it returns from the start of @map. */
	while (dt_take_cells(&map, child_cells, &child))
	{
		/* The "there": first the node, as its properties say how long the rest is */
		struct dt_cells parent_address;
		struct dt_interrupt wired;
		APTR parent = dt_take_node(DeviceTreeBase, &map);
		const u32 parent_cells = DT_GetPropertyValueULONG(DeviceTreeBase, parent, "#address-cells", 0);

		/* The rest is taken before the entry is compared: @map has to be at the next entry for the
		 * next round.  With an unknown node the length is unknown, and the search ends. */
		if (!dt_take_cells(&map, parent_cells, &parent_address) ||
			!dt_take_interrupt(DeviceTreeBase, parent, &map, &wired))
			break;

		/* Is "here" the interrupt looked for?  Then the answer is "there". */
		if (dt_map_matches(&child, &mask, address, interrupt))
		{
			*interrupt = wired;
			*address = parent_address;
			return TRUE;
		}
	}

	Kprintf("[devtree] %s: %s has no %s\n", __func__, DT_GetKeyName(nexus),
			DT_FindProperty(nexus, (CONST_STRPTR) "interrupt-map") != NULL ? "usable interrupt-map entry" : "interrupt-map");
	return FALSE;
}

/* Follow the maps until the interrupt is one of an interrupt controller; FALSE if
 * a node on the way is neither that nor a nexus with an entry for it. */
static BOOL dt_to_controller(APTR DeviceTreeBase, struct dt_interrupt *interrupt, struct dt_cells *address)
{
	for (u32 maps = 0; maps <= DT_INTERRUPT_MAPS_MAX; maps++)
	{
		if (DT_FindProperty(interrupt->controller, (CONST_STRPTR) "interrupt-controller") != NULL)
			return TRUE;
		if (!dt_map_interrupt(DeviceTreeBase, interrupt, address))
			return FALSE;
	}
	Kprintf("[devtree] %s: the interrupt-maps up to %s do not end\n", __func__, DT_GetKeyName(interrupt->controller));
	return FALSE;
}

/**
 * DT_ResolveInterrupt() - Find the controller a node's interrupt arrives at, and its name there.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node.
 * @index: which of the node's interrupts, from 0.
 * @interrupt: gets the controller and the specifier; unchanged on failure.
 *
 * Return: TRUE if found; FALSE if the node has no such interrupt or its way does not end at a controller.
 */
BOOL DT_ResolveInterrupt(APTR DeviceTreeBase, APTR key, u32 index, struct dt_interrupt *interrupt)
{
	struct dt_interrupt found;
	struct dt_cells address = dt_unit_address(DeviceTreeBase, key);

	if (!dt_get_interrupt(DeviceTreeBase, key, index, &found))
	{
		Kprintf("[devtree] %s: %s has no usable interrupt %lu\n", __func__, DT_GetKeyName(key), (ULONG)index);
		return FALSE;
	}
	if (!dt_to_controller(DeviceTreeBase, &found, &address))
		return FALSE;
	*interrupt = found;
	return TRUE;
}

/**
 * DT_ResolvePciInterrupt() - Find the controller an interrupt pin of a PCI host bridge is wired to.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @bridge: the host bridge's node, which has the "interrupt-map".
 * @devfn: the device on the root bus the pin arrives from, device << 3 | function.
 * @pin: 1 = INTA to 4 = INTD.
 * @interrupt: gets the controller and the specifier; unchanged on failure.
 *
 * Return: TRUE if found; FALSE if the node is no such bridge, @devfn is above 255, @pin is not 1 to 4, the
 * bridge has no entry for the pin, or the way from there does not end at a controller.
 */
BOOL DT_ResolvePciInterrupt(APTR DeviceTreeBase, APTR bridge, u32 devfn, u32 pin, struct dt_interrupt *interrupt)
{
	/* What a node of the device would say: a "reg" in configuration space, and "interrupts". The first cell of
	 * "bus-range" is the number of the root bus. Without the property it is 0 */
	const u32 root_bus = DT_GetPropertyValueULONG(DeviceTreeBase, bridge, "bus-range", 0);
	const __be32 unit_address[DT_PCI_ADDRESS_CELLS] = {
		be32((root_bus << DT_PCI_BUS_SHIFT) | (devfn << DT_PCI_DEVFN_SHIFT)), 0, 0};
	const __be32 specifier[DT_PCI_INTERRUPT_CELLS] = {be32(pin)};
	struct dt_cells address = {.at = unit_address, .count = DT_PCI_ADDRESS_CELLS};
	struct dt_interrupt found = {.controller = bridge, .specifier = specifier, .cells = DT_PCI_INTERRUPT_CELLS};

	if (devfn > DT_PCI_DEVFN_MAX || pin < DT_PCI_PIN_FIRST || pin > DT_PCI_PIN_LAST ||
		DT_GetPropertyValueULONG(DeviceTreeBase, bridge, "#address-cells", 0) != DT_PCI_ADDRESS_CELLS ||
		DT_GetPropertyValueULONG(DeviceTreeBase, bridge, "#interrupt-cells", 0) != DT_PCI_INTERRUPT_CELLS)
	{
		Kprintf("[devtree] %s: %s has no interrupt pin %lu\n", __func__, DT_GetKeyName(bridge), (ULONG)pin);
		return FALSE;
	}
	/* The first map always counts: from there on the specifier is one in the tree, not the one above */
	if (!dt_map_interrupt(DeviceTreeBase, &found, &address) || !dt_to_controller(DeviceTreeBase, &found, &address))
		return FALSE;
	*interrupt = found;
	return TRUE;
}

/**
 * DT_GetGicNumber() - Convert a resolved interrupt to the number gic400.library knows it by.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @interrupt: the interrupt, from one of the two calls above.
 *
 * Return: the absolute number (SPI + 32, PPI + 16); -1 if the controller is no GIC-400 or the
 * interrupt neither an SPI nor a PPI.
 */
s32 DT_GetGicNumber(APTR DeviceTreeBase, const struct dt_interrupt *interrupt)
{
	if (interrupt->cells < DT_GIC_CELLS_MIN ||
		!DT_IsCompatible(DeviceTreeBase, interrupt->controller, (CONST_STRPTR)DT_GIC_COMPATIBLE))
	{
		Kprintf("[devtree] %s: %s is no GIC\n", __func__, DT_GetKeyName(interrupt->controller));
		return -1;
	}

	const u32 type = be32(interrupt->specifier[0]);
	const u32 number = be32(interrupt->specifier[1]);
	KprintfT("[devtree] %s: type %lu, number %lu\n", __func__, (ULONG)type, (ULONG)number);

	switch (type)
	{
	case DT_GIC_TYPE_SPI:
		return (s32)(number + DT_GIC_SPI_FIRST);
	case DT_GIC_TYPE_PPI:
		return (s32)(number + DT_GIC_PPI_FIRST);
	default:
		return -1;
	}
}

/**
 * DT_GetInterrupt() - Find the GIC number of a node's interrupt.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node.
 * @index: which of the node's interrupts, from 0.
 *
 * Return: DT_GetGicNumber() of the interrupt; -1 also if the node has no such interrupt.
 */
s32 DT_GetInterrupt(APTR DeviceTreeBase, APTR key, u32 index)
{
	struct dt_interrupt interrupt;

	return DT_ResolveInterrupt(DeviceTreeBase, key, index, &interrupt) ? DT_GetGicNumber(DeviceTreeBase, &interrupt) : -1;
}
