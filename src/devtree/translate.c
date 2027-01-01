// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * Address translation.
 *
 * Every bus in the device tree has its own address space. The "ranges" property of a bus maps its
 * addresses to those of the parent bus. The "dma-ranges" property does the same for the memory
 * addresses that devices on the bus use for DMA.
 *
 * Register addresses are translated from the bus of the device up to the root. The memory for DMA
 * is translated from the root down to the bus of the device. The addresses at the root are 68k addresses
 * if /emu68 has the "guest-ranges" property. For a tree without it, see legacy.h.
 */
#include "translate.h"
#include "legacy.h"

/* The Devicetree Specification's default for a bus without #size-cells */
#define DT_SIZE_CELLS_DEFAULT 1u

/* The address space in the first cell of a PCI address. Neither bit is set for configuration space. */
#define DT_PCI_SPACE_IO 0x01000000u
#define DT_PCI_SPACE_MEMORY 0x02000000u /* 64-bit memory also has the I/O bit set. It is the same space */

#define DT_ADDRESS_MAX 0xFFFFFFFFu /* the highest 68k address */

/* A block of addresses that is being translated. */
struct dt_span
{
	struct dt_address start; /* the first address, in the address space of the current bus */
	u64 required;			 /* the number of bytes that have to be mapped, or the translation fails */
};

/* One record of "ranges" or "dma-ranges": a block of addresses on both sides of a bus. */
struct dt_record
{
	struct dt_address child;  /* the first address on the bus */
	struct dt_address parent; /* the first address on the parent bus */
	u64 size;				  /* the size in bytes */
};

/**
 * CDT_HasGuestRanges() - Test whether the addresses at the root of the tree are 68k addresses.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 *
 * Return: TRUE if "guest-ranges" in /emu68 is not 0; FALSE if it is 0 or missing, as on an older Emu68.
 */
BOOL CDT_HasGuestRanges(APTR DeviceTreeBase)
{
	APTR key = DT_OpenKey((CONST_STRPTR) "/emu68");
	const BOOL guest = dt_property_value(DeviceTreeBase, key, "guest-ranges", 0) != 0;

	DT_CloseKey(key);
	return guest;
}

/**
 * dt_address_cells() - Get the number of cells in an address on a bus.
 * @DeviceTreeBase: the resource.
 * @bus: the node of the bus.
 *
 * Return: the number of cells.
 */
static u32 dt_address_cells(APTR DeviceTreeBase, APTR bus)
{
	return dt_property_value(DeviceTreeBase, bus, "#address-cells", DT_ADDRESS_CELLS_DEFAULT);
}

/**
 * dt_size_cells() - Get the number of cells in a size on a bus.
 * @DeviceTreeBase: the resource.
 * @bus: the node of the bus.
 *
 * Return: the number of cells.
 */
static u32 dt_size_cells(APTR DeviceTreeBase, APTR bus)
{
	return dt_property_value(DeviceTreeBase, bus, "#size-cells", DT_SIZE_CELLS_DEFAULT);
}

/**
 * dt_space() - Get the address space of an address.
 * @address: the cells of the address.
 *
 * Only PCI has several address spaces. A PCI address is recognised by its three cells.
 *
 * Return: DT_PCI_SPACE_MEMORY, DT_PCI_SPACE_IO, or 0 for PCI configuration space and all other buses.
 */
static u32 dt_space(const struct dt_cells *address)
{
	if (address->count != DT_PCI_ADDRESS_CELLS)
		return 0;

	const u32 attributes = be32(address->at[0]);
	return (attributes & DT_PCI_SPACE_MEMORY) != 0 ? DT_PCI_SPACE_MEMORY : attributes & DT_PCI_SPACE_IO;
}

/**
 * dt_take_address() - Remove an address from the start of a list of cells.
 * @list: the list. Afterwards it begins with the cell after the address.
 * @cells: the number of cells in the address.
 *
 * Return: the address; address 0 in space 0 if the list is too short.
 */
static struct dt_address dt_take_address(struct dt_cells *list, u32 cells)
{
	struct dt_cells address = {.at = NULL, .count = 0};

	dt_take_cells(list, cells, &address);
	return (struct dt_address){.addr = dt_number(&address), .space = dt_space(&address)};
}

/**
 * dt_get_reg() - Read one entry of a node's "reg" property.
 * @DeviceTreeBase: the resource.
 * @key: the node.
 * @index: the number of the entry, from 0.
 * @reg: receives the address and the size.
 *
 * Return: TRUE; FALSE if there is no such entry. Then @reg is not changed.
 */
BOOL dt_get_reg(APTR DeviceTreeBase, APTR key, u32 index, struct dt_reg *reg)
{
	const APTR bus = DT_GetParent(key);
	const u32 addr_cells = dt_address_cells(DeviceTreeBase, bus);
	const u32 size_cells = dt_size_cells(DeviceTreeBase, bus);
	struct dt_cells records = dt_property_cells(DeviceTreeBase, key, "reg");
	struct dt_cells record;

	do
	{
		if (addr_cells == 0 || !dt_take_cells(&records, addr_cells + size_cells, &record))
			return FALSE;
	} while (index-- != 0);

	reg->start = dt_take_address(&record, addr_cells);
	reg->size = dt_number(&record);
	return TRUE;
}

/**
 * dt_take_record() - Remove a record of "ranges" or "dma-ranges" from the start of a list of cells.
 * @DeviceTreeBase: the resource.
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
	const u32 child_cells = dt_address_cells(DeviceTreeBase, bus);
	const u32 parent_cells = dt_address_cells(DeviceTreeBase, DT_GetParent(bus));
	const u32 record_cells = child_cells + parent_cells + dt_size_cells(DeviceTreeBase, bus);
	struct dt_cells cells;

	if (record_cells == 0 || !dt_take_cells(list, record_cells, &cells))
		return FALSE;
	record->child = dt_take_address(&cells, child_cells);
	record->parent = dt_take_address(&cells, parent_cells);
	record->size = dt_number(&cells);
	return TRUE;
}

/**
 * dt_cross() - Translate a span from a bus to its parent bus.
 * @DeviceTreeBase: the resource.
 * @bus: the node of the bus.
 * @span: the span. Receives the address on the parent bus.
 *
 * The first record of "ranges" that covers @span->required bytes is used. If the property is empty, the
 * addresses are the same on both sides.
 *
 * Return: TRUE; FALSE if no record covers the span or the bus has no "ranges". Then @span is not changed.
 */
static BOOL dt_cross(APTR DeviceTreeBase, APTR bus, struct dt_span *span)
{
	if (DT_FindProperty(bus, (CONST_STRPTR) "ranges") == NULL)
	{
		Kprintf("[devtree] %s: %s has no ranges to map 0x%lx%08lx with\n", __func__, DT_GetKeyName(bus),
				(ULONG)(span->start.addr >> 32), (ULONG)span->start.addr);
		return FALSE;
	}

	struct dt_cells records = dt_property_cells(DeviceTreeBase, bus, "ranges");
	struct dt_record record;

	if (records.count == 0) /* an empty property: the addresses are the same on both sides */
		return TRUE;

	while (dt_take_record(DeviceTreeBase, bus, &records, &record))
	{
		/* Compare distances from the start of the record. The end address would overflow for a record
		 * that ends at the top of the 64-bit address space. */
		const u64 offset = span->start.addr - record.child.addr;

		if (span->start.space == record.child.space && span->start.addr >= record.child.addr &&
			offset < record.size && span->required <= record.size - offset)
		{
			span->start.addr = record.parent.addr + offset;
			span->start.space = record.parent.space;
			return TRUE;
		}
	}

	Kprintf("[devtree] %s: ranges of %s does not map 0x%lx%08lx\n", __func__, DT_GetKeyName(bus),
			(ULONG)(span->start.addr >> 32), (ULONG)span->start.addr);
	return FALSE;
}

/**
 * dt_to_68k() - Translate a span from a bus address to a 68k address.
 * @DeviceTreeBase: the resource.
 * @bus: the node of the bus.
 * @span: the span, a bus address. It is modified.
 * @address: receives the 68k address.
 *
 * Return: TRUE; FALSE if a bus on the way to the root does not map the span, or if its end is above
 * 4 GiB. Then @address is not changed.
 */
static BOOL dt_to_68k(APTR DeviceTreeBase, APTR bus, struct dt_span *span, APTR *address)
{
	APTR crossed = NULL; /* the bus translated last, in the end the one below the root */

	for (APTR parent = DT_GetParent(bus); parent != NULL; bus = parent, parent = DT_GetParent(bus))
	{
		if (!dt_cross(DeviceTreeBase, bus, span))
			return FALSE;
		crossed = bus;
	}

	if (span->start.addr > DT_ADDRESS_MAX && !CDT_HasGuestRanges(DeviceTreeBase) &&
		dt_legacy_from_host(DeviceTreeBase, &span->start.addr, span->required))
	{
		*address = (APTR)(u32)span->start.addr;
		return TRUE;
	}
	if (span->start.addr > DT_ADDRESS_MAX || span->required - 1 > DT_ADDRESS_MAX - span->start.addr)
	{
		Kprintf("[devtree] %s: 0x%lx%08lx is no 68k address\n", __func__, (ULONG)(span->start.addr >> 32),
				(ULONG)span->start.addr);
		return FALSE;
	}
	if (!CDT_HasGuestRanges(DeviceTreeBase) && !dt_legacy_is_rewritten(DeviceTreeBase, crossed))
	{
		Kprintf("[devtree] %s: 0x%08lx is a host address: this Emu68 did not rewrite the bus\n", __func__,
				(ULONG)span->start.addr);
		return FALSE;
	}
	*address = (APTR)(u32)span->start.addr;
	return TRUE;
}

/**
 * CDT_GetRegAddress() - Get the address of a device's registers.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node of the device.
 * @index: the number of the entry in "reg", from 0.
 *
 * Return: the 68k address; NULL if there is no such entry or its first byte is not mapped.
 */
APTR CDT_GetRegAddress(APTR DeviceTreeBase, APTR key, u32 index)
{
	APTR address = NULL;
	struct dt_reg reg;

	if (!dt_get_reg(DeviceTreeBase, key, index, &reg))
	{
		Kprintf("[devtree] %s: %s has no reg record %ld\n", __func__, DT_GetKeyName(key), index);
		return NULL;
	}

	/* The device can be used if the first byte is mapped. The size in "reg" can be larger than what the
	 * buses map */
	struct dt_span span = {.start = reg.start, .required = 1};
	dt_to_68k(DeviceTreeBase, DT_GetParent(key), &span, &address);
	return address;
}

/**
 * CDT_GetBusAddress() - Translate a bus address to a 68k address.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @bus: the node of the bus.
 * @addr: the bus address. For PCI, an address in memory space.
 * @len: the size of the block in bytes.
 *
 * Return: the 68k address; NULL if @bus is NULL, @len is 0 or not all of the block is mapped.
 */
APTR CDT_GetBusAddress(APTR DeviceTreeBase, APTR bus, u64 addr, u64 len)
{
	APTR address = NULL;

	if (bus == NULL || len == 0) /* @bus needs a test, as DT_GetParent(NULL) returns the root */
		return NULL;

	struct dt_span span = {
		.start.addr = addr,
		.start.space = dt_address_cells(DeviceTreeBase, bus) == DT_PCI_ADDRESS_CELLS ? DT_PCI_SPACE_MEMORY : 0,
		.required = len, /* the whole block, or nothing */
	};
	dt_to_68k(DeviceTreeBase, bus, &span, &address);
	return address;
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
	const BOOL block_is_later = block->bus.addr >= record->parent.addr;
	const u64 skip_in_record = block_is_later ? block->bus.addr - record->parent.addr : 0;
	const u64 skip_in_block = block_is_later ? 0 : record->parent.addr - block->bus.addr;

	if (block->bus.space != record->parent.space || skip_in_record >= record->size || skip_in_block >= block->size)
		return FALSE;

	const u64 left_in_record = record->size - skip_in_record;

	block->cpu += skip_in_block;
	block->size -= skip_in_block;
	if (block->size > left_in_record)
		block->size = left_in_record;
	block->bus.addr = record->child.addr + skip_in_record;
	block->bus.space = record->child.space;
	return TRUE;
}

/**
 * dt_get_dma() - Get a memory block that the devices on a bus can access by DMA.
 * @DeviceTreeBase: the resource.
 * @bus: the node of the bus.
 * @memory: the memory at the root of the tree.
 * @index: the number of the block, from 0.
 * @block: receives the block.
 *
 * At the root there is one block, @memory. Each bus on the way down to @bus translates the blocks of
 * its parent. With several records in its "dma-ranges", one block can become several.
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
 * CDT_GetDMARange() - Get a window of 68k memory that a device can access by DMA.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node of the device.
 * @index: the number of the window, from 0.
 * @window: receives the window, and the offset between 68k and DMA addresses.
 *
 * Return: TRUE; FALSE if there is no such window. Then @window is not changed.
 */
BOOL CDT_GetDMARange(APTR DeviceTreeBase, APTR key, u32 index, struct dt_dma_window *window)
{
	/* Find the first bus above the device that has "dma-ranges". The ones below it are skipped,
	 * for example a PCI bridge behind the host bridge. All buses above it need the property. */
	APTR bus = key != NULL ? DT_GetParent(key) : NULL;
	while (bus != NULL && DT_FindProperty(bus, (CONST_STRPTR) "dma-ranges") == NULL)
		bus = DT_GetParent(bus);

	const struct dt_dma memory =
		CDT_HasGuestRanges(DeviceTreeBase) ? (struct dt_dma){.size = DT_ADDRESS_MAX} : dt_legacy_ram(DeviceTreeBase);
	struct dt_dma block;
	if (bus == NULL || !dt_get_dma(DeviceTreeBase, bus, &memory, index, &block))
	{
		if (index == 0)
			Kprintf("[devtree] %s: %s cannot access memory by DMA\n", __func__, DT_GetKeyName(key));
		return FALSE;
	}

	window->start = (u32)block.cpu;
	window->end = (u32)(block.cpu + block.size);
	window->offset = block.bus.addr - block.cpu;
	return TRUE;
}

/**
 * dt_has_bits() - Test whether a DMA address has at most a number of bits.
 * @address: the address.
 * @bits: the number of bits.
 *
 * The two halves are compared, as a 64-bit shift by a variable needs a function of libgcc, which is not
 * linked.
 *
 * Return: TRUE if all higher bits are 0.
 */
static BOOL dt_has_bits(u64 address, u32 bits)
{
	const u32 high = (u32)(address >> 32);
	const u32 low = (u32)address;

	if (bits >= 64)
		return TRUE;
	if (bits >= 32)
		return high >> (bits - 32) == 0;
	return high == 0 && low >> bits == 0;
}

/**
 * dt_dma_range_fits() - Test whether a window contains a memory block and the device can use its addresses.
 * @range: the window.
 * @address: the 68k address of the block.
 * @length: the size of the block in bytes.
 * @address_bits: the width of the DMA addresses that the device supports.
 *
 * Return: TRUE if the whole block is in the window and all DMA addresses of the window have at most
 * @address_bits bits.
 */
static BOOL dt_dma_range_fits(const struct dt_dma_window *range, u32 address, u32 length, u32 address_bits)
{
	if (address < range->start || address >= range->end || length > range->end - address)
		return FALSE;

	return dt_has_bits(range->start + range->offset, address_bits) &&
		   dt_has_bits(range->end - 1 + range->offset, address_bits);
}

/**
 * CDT_FindDMARange() - Find the DMA window that contains a memory block.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node of the device.
 * @address: the 68k address of the block.
 * @length: the size of the block in bytes.
 * @address_bits: the width of the DMA addresses that the device supports, for example 32.
 * @window: receives the window, as CDT_GetDMARange() returns it.
 *
 * Return: TRUE; FALSE if there is no such window. Then @window is not changed.
 */
BOOL CDT_FindDMARange(APTR DeviceTreeBase, APTR key, const void *address, u32 length, u32 address_bits,
					  struct dt_dma_window *window)
{
	struct dt_dma_window candidate;

	for (u32 index = 0; CDT_GetDMARange(DeviceTreeBase, key, index, &candidate); index++)
	{
		if (dt_dma_range_fits(&candidate, (u32)address, length, address_bits))
		{
			*window = candidate;
			return TRUE;
		}
	}
	return FALSE;
}
