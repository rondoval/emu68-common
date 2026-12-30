// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
#include "legacy.h"

#include <strutil.h>

/* These versions of Emu68 give the 68k no RAM from this address on, even if /memory lists some */
#define DT_LEGACY_RAM_LIMIT 0x80000000u

/* One of Emu68's memory regions, as these versions describe it. */
struct dt_legacy_region
{
	const char *name;	  /* the "compatible" string of the region in a newer tree */
	const char *property; /* the property of /emu68 with the region; NULL for the node /emu68/cma@0 */
	enum dt_cache cache;  /* how these versions map it. The tree does not say */
};

static const struct dt_legacy_region dt_legacy_regions[] = {
	{"emu68,cma", NULL, DT_CACHE_UNCACHED},
	{"emu68,rtg-memory", "vc4-mem", DT_CACHE_WRITE_THROUGH},
	/* Uncached since October 2026, write-through before. A driver that expects write-through works
	 * with both. */
	{"emu68,unicam-memory", "unicam-mem", DT_CACHE_WRITE_THROUGH},
};

#define DT_LEGACY_REGIONS (sizeof(dt_legacy_regions) / sizeof(dt_legacy_regions[0]))

/**
 * dt_legacy_is_rewritten() - Test whether Emu68 changed the "ranges" of a bus to 68k addresses.
 * @DeviceTreeBase: the resource.
 * @bus: the node of the bus, directly below the root; can be NULL.
 *
 * These versions did it for /soc and /scb of a Pi 3, Pi 4 and CM4. The whole name is compared, as
 * soc@107c000000 of a Pi 5 was not changed.
 *
 * Return: TRUE if it did; FALSE for any other node and for NULL.
 */
BOOL dt_legacy_is_rewritten(APTR DeviceTreeBase, APTR bus)
{
	if (bus == NULL)
		return FALSE;

	const char *name = (const char *)DT_GetKeyName(bus);
	return strcmp(name, "soc") == 0 || strcmp(name, "scb") == 0;
}

/**
 * dt_legacy_read_region() - Read one of Emu68's memory regions from /emu68.
 * @DeviceTreeBase: the resource.
 * @form: the entry of dt_legacy_regions[].
 * @region: receives the region.
 *
 * Return: TRUE; FALSE if there is no such region. Emu68 sets the address 0 if it found no room for one.
 * Then @region is not changed.
 */
static BOOL dt_legacy_read_region(APTR DeviceTreeBase, const struct dt_legacy_region *form,
								  struct dt_memory_region *region)
{
	u32 base = 0;
	u32 size = 0;

	if (form->property != NULL)
	{
		CDT_GetEmu68Range(DeviceTreeBase, (CONST_STRPTR)form->property, &base, &size);
	}
	else
	{
		struct dt_reg zone = {.size = 0};
		APTR cma = DT_OpenKey((CONST_STRPTR) "/emu68/cma@0");

		dt_get_reg(DeviceTreeBase, cma, 0, &zone);
		DT_CloseKey(cma);
		base = (u32)zone.start.addr;
		size = (u32)zone.size;
	}

	if (base == 0 || size == 0)
		return FALSE;
	*region = (struct dt_memory_region){.base = base, .size = size, .cache = form->cache};
	return TRUE;
}

/**
 * dt_legacy_get_region() - Get one of Emu68's memory regions from /emu68, by the name it has in a newer tree.
 * @DeviceTreeBase: the resource.
 * @name: the "compatible" string of the region in a newer tree.
 * @region: receives the region.
 *
 * Return: TRUE; FALSE if there is no such region. Then @region is not changed.
 */
BOOL dt_legacy_get_region(APTR DeviceTreeBase, CONST_STRPTR name, struct dt_memory_region *region)
{
	for (u32 i = 0; i < DT_LEGACY_REGIONS; i++)
	{
		if (strcmp((const char *)name, dt_legacy_regions[i].name) == 0)
			return dt_legacy_read_region(DeviceTreeBase, &dt_legacy_regions[i], region);
	}
	return FALSE;
}

/**
 * dt_legacy_ram_end() - Extend the RAM to the end of another block, if that is higher.
 * @end: the end of the RAM so far.
 * @addr: the address of the block.
 * @size: the size of the block in bytes.
 *
 * Return: the new end, at most DT_LEGACY_RAM_LIMIT.
 */
static u32 dt_legacy_ram_end(u32 end, u64 addr, u64 size)
{
	if (addr >= DT_LEGACY_RAM_LIMIT)
		return end;

	const u32 block_end = size > DT_LEGACY_RAM_LIMIT - addr ? DT_LEGACY_RAM_LIMIT : (u32)(addr + size);
	return block_end > end ? block_end : end;
}

/**
 * dt_legacy_ram() - Get the RAM of the 68k as one block.
 * @DeviceTreeBase: the resource.
 *
 * The block goes from the start of /memory to the end of its last block or of Emu68's last region,
 * whichever is higher. The regions (RTG memory, the camera buffer, the zone of cma.resource) are RAM
 * that devices can access but /memory does not list. Emu68 takes them from the top of the block that
 * ends below 1 GiB. With 2 GiB or more another block follows. With 1 GiB or less they are the highest
 * RAM there is.
 *
 * Return: the block. Its DMA address is the 68k address. The size is 0 if the tree has no RAM.
 */
struct dt_dma dt_legacy_ram(APTR DeviceTreeBase)
{
	u32 start = DT_LEGACY_RAM_LIMIT;
	u32 end = 0;
	struct dt_reg block;

	APTR memory = DT_OpenKey((CONST_STRPTR) "/memory");
	for (u32 i = 0; dt_get_reg(DeviceTreeBase, memory, i, &block); i++)
	{
		if (block.start.addr < start && block.size != 0)
			start = (u32)block.start.addr;
		end = dt_legacy_ram_end(end, block.start.addr, block.size);
	}
	DT_CloseKey(memory);

	for (u32 i = 0; i < DT_LEGACY_REGIONS; i++)
	{
		struct dt_memory_region region;

		if (dt_legacy_read_region(DeviceTreeBase, &dt_legacy_regions[i], &region))
			end = dt_legacy_ram_end(end, region.base, region.size);
	}
	return (struct dt_dma){.cpu = start, .bus.addr = start, .size = end > start ? end - start : 0};
}
