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

u64 DT_GetNumber(const __be32 *ptr, u32 cells)
{
	u64 value = 0;

	while (cells--)
	{
		value = (value << 32) | be32(*ptr++);
	}
	return value;
}

u32 DT_GetPropertyValueULONG(APTR DeviceTreeBase, APTR key, const char *propname, u32 def_val)
{
	APTR p = DT_FindProperty(key, (CONST_STRPTR)propname);

	return DT_GetPropLen(p) >= sizeof(__be32) ? be32(*(const __be32 *)DT_GetPropValue(p)) : def_val;
}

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

/*
 * dt_map - map [addr, addr + len) across the bus @bus through its "ranges" or
 * "dma-ranges".
 *
 * Both list <child address, parent address, size> records: the child address
 * and the size in the bus's own #address-cells and #size-cells, the parent
 * address in the #address-cells of the bus's parent.  An empty property means
 * both sides use the same addresses.  @to_parent: @addr is a child address and
 * the result the parent's ("ranges": registers as the CPU sees them); else the
 * other way round ("dma-ranges": CPU memory as the bus's DMA masters see it).
 * One level only: on Emu68 the parent of /soc and /scb is the root.
 *
 * Returns FALSE if the bus has no such property or no record covers the whole
 * span.  The result may lie above 4 GiB (the BCM2712's peripherals do): the
 * callers decide whether that will do.  @from_range, if not NULL, gets the
 * covering record's extent on @addr's side, [start, end), at most 32 bits
 * (both 0 for an empty property, which maps everything).
 */
static BOOL dt_map(APTR DeviceTreeBase, APTR bus, CONST_STRPTR propname, BOOL to_parent, u64 addr, u64 len, u64 *out,
                   u32 *from_range)
{
	APTR prop = DT_FindProperty(bus, propname);
	if (prop == NULL)
	{
		Kprintf("[devtree] %s: %s has no %s to map 0x%lx%08lx with\n", __func__, DT_GetKeyName(bus), propname,
				(ULONG)(addr >> 32), (ULONG)addr);
		return FALSE;
	}

	const u32 child_cells = DT_GetPropertyValueULONG(DeviceTreeBase, bus, "#address-cells", 2);
	const u32 parent_cells = DT_GetPropertyValueULONG(DeviceTreeBase, DT_GetParent(bus), "#address-cells", 2);
	const u32 size_cells = DT_GetPropertyValueULONG(DeviceTreeBase, bus, "#size-cells", 1);
	const u32 record_cells = child_cells + parent_cells + size_cells;

	const __be32 *rec = DT_GetPropValue(prop);
	u32 cells_left = DT_GetPropLen(prop) / sizeof(__be32);

	u64 mapped = addr; /* an empty property: the same address on both sides */
	u64 range_start = 0, range_end = 0;
	BOOL covered = (cells_left == 0);
	for (; !covered && record_cells != 0 && cells_left >= record_cells; rec += record_cells, cells_left -= record_cells)
	{
		const u64 child = DT_GetNumber(rec, child_cells);
		const u64 parent = DT_GetNumber(rec + child_cells, parent_cells);
		const u64 size = DT_GetNumber(rec + child_cells + parent_cells, size_cells);
		KprintfT("[devtree] %s: %s child=0x%lx%08lx parent=0x%lx%08lx size=0x%lx%08lx\n", __func__, propname,
				 (ULONG)(child >> 32), (ULONG)child, (ULONG)(parent >> 32), (ULONG)parent, (ULONG)(size >> 32), (ULONG)size);

		/* Does this record cover the span, i.e. from <= addr and addr + len <= from + size?
		 * Tested as offsets: from + size wraps to 0 for a record that ends at the top
		 * of the address space, addr - from cannot wrap once addr >= from.  The same
		 * offset then applies on the other side. */
		const u64 from = to_parent ? child : parent;
		const u64 to = to_parent ? parent : child;
		if (addr >= from && addr - from < size && len <= size - (addr - from))
		{
			mapped = to + (addr - from);
			range_start = from;
			range_end = from + size;
			covered = TRUE;
		}
	}

	if (!covered)
	{
		Kprintf("[devtree] %s: %s of %s does not map 0x%lx%08lx\n", __func__, propname, DT_GetKeyName(bus),
				(ULONG)(addr >> 32), (ULONG)addr);
		return FALSE;
	}

	KprintfT("[devtree] %s: %s: 0x%lx%08lx\n", __func__, propname, (ULONG)(mapped >> 32), (ULONG)mapped);
	*out = mapped;
	if (from_range != NULL)
	{
		from_range[0] = range_start > 0xFFFFFFFFULL ? 0xFFFFFFFFu : (u32)range_start;
		from_range[1] = range_end > 0xFFFFFFFFULL || range_end == 0 ? 0xFFFFFFFFu : (u32)range_end;
	}
	return TRUE;
}

/* Whether [addr, addr + len) lies below 4 GiB, so that a 32-bit address reaches all of it; @len is not 0. */
static BOOL dt_fits32(u64 addr, u64 len)
{
	return addr <= 0xFFFFFFFFULL && len - 1u <= 0xFFFFFFFFULL - addr;
}

/*
 * dt_emu68_window - where the 68k side reaches the CPU address @cpu through one
 * of Emu68's windows; 0 if none covers it.
 *
 * On the BCM2712 the peripherals sit above 4 GiB.  Emu68 maps windows of them
 * into the 68k's space and lists them in /emu68/bcm2712-mmio, one property per
 * window, four cells <CPU address high, CPU address low, 68k address, size>.
 */
static u32 dt_emu68_window(APTR DeviceTreeBase, u64 cpu)
{
	APTR windows = DT_OpenKey((CONST_STRPTR) "/emu68/bcm2712-mmio");
	u32 found = 0;

	/* Without the node there are no windows: DT_GetProperty() is not asked */
	for (APTR p = windows != NULL ? DT_GetProperty(windows, NULL) : NULL; p != NULL && found == 0;
		 p = DT_GetProperty(windows, p))
	{
		const __be32 *v = DT_GetPropValue(p);
		if (DT_GetPropLen(p) != 4u * sizeof(__be32))
			continue;

		const u64 base = DT_GetNumber(v, 2);
		const u32 size = be32(v[3]);
		if (cpu >= base && cpu - base < size)
			found = be32(v[2]) + (u32)(cpu - base);
	}
	if (windows != NULL)
		DT_CloseKey(windows);

	if (found == 0)
		Kprintf("[devtree] %s: no Emu68 window reaches 0x%lx%08lx\n", __func__, (ULONG)(cpu >> 32), (ULONG)cpu);
	return found;
}

APTR DT_GetBaseAddressVirtual(APTR DeviceTreeBase, APTR key, u32 index)
{
	/* "reg" lists <address, size> records in the cells of the node's parent bus */
	const APTR bus = DT_GetParent(key);
	const u32 addr_cells = DT_GetPropertyValueULONG(DeviceTreeBase, bus, "#address-cells", 2);
	const u32 size_cells = DT_GetPropertyValueULONG(DeviceTreeBase, bus, "#size-cells", 1);
	const u32 record_cells = addr_cells + size_cells;

	APTR reg = DT_FindProperty(key, (CONST_STRPTR) "reg");
	if (addr_cells == 0 || DT_GetPropLen(reg) / sizeof(__be32) < (index + 1) * record_cells)
	{
		Kprintf("[devtree] %s: %s has no reg record %ld\n", __func__, DT_GetKeyName(key), index);
		return NULL;
	}

	const __be32 *rec = (const __be32 *)DT_GetPropValue(reg) + index * record_cells;
	u64 cpu;
	if (!dt_map(DeviceTreeBase, bus, (CONST_STRPTR) "ranges", TRUE, DT_GetNumber(rec, addr_cells), 1, &cpu, NULL))
		return NULL;
	if (dt_fits32(cpu, 1))
		return (APTR)(u32)cpu;
	return (APTR)dt_emu68_window(DeviceTreeBase, cpu);
}

/* dma-ranges for @len octets at @phys, as a 32-bit bus address; FALSE also when the bus address lies above 4 GiB. */
static BOOL dt_map_dma(APTR DeviceTreeBase, APTR key, u32 phys, u32 len, u32 *dma, u32 *from_range)
{
	u64 bus;
	if (len == 0 ||
		!dt_map(DeviceTreeBase, DT_GetParent(key), (CONST_STRPTR) "dma-ranges", FALSE, phys, len, &bus, from_range))
		return FALSE;
	if (!dt_fits32(bus, len))
	{
		Kprintf("[devtree] %s: 0x%08lx maps to 0x%lx%08lx, above 4 GiB\n", __func__, (ULONG)phys, (ULONG)(bus >> 32),
				(ULONG)bus);
		return FALSE;
	}
	*dma = (u32)bus;
	return TRUE;
}

BOOL DT_GetDmaAddress(APTR DeviceTreeBase, APTR key, u32 phys, u32 len, u32 *dma)
{
	return dt_map_dma(DeviceTreeBase, key, phys, len, dma, NULL);
}

BOOL DT_GetDmaWindow(APTR DeviceTreeBase, APTR key, u32 phys, u32 len, u32 *dma, u32 *cpu_start, u32 *cpu_end)
{
	u32 range[2];
	if (!dt_map_dma(DeviceTreeBase, key, phys, len, dma, range))
		return FALSE;
	*cpu_start = range[0];
	*cpu_end = range[1];
	return TRUE;
}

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

CONST_STRPTR DT_GetAlias(APTR DeviceTreeBase, CONST_STRPTR alias)
{
	return dt_path_of(DeviceTreeBase, (CONST_STRPTR) "/aliases", alias);
}

APTR DT_OpenSymbol(APTR DeviceTreeBase, CONST_STRPTR label)
{
	CONST_STRPTR path = dt_path_of(DeviceTreeBase, (CONST_STRPTR) "/__symbols__", label);
	return path != NULL ? DT_OpenKey(path) : NULL;
}

APTR DT_FindByPHandle(APTR DeviceTreeBase, APTR key, u32 phandle)
{
	if (key == NULL) /* DT_GetChild(NULL) would start at the root's children */
		return NULL;

	APTR p = DT_FindProperty(key, (CONST_STRPTR) "phandle");
	if (DT_GetPropLen(p) >= sizeof(__be32) && be32(*(const __be32 *)DT_GetPropValue(p)) == phandle)
		return key;

	for (APTR c = DT_GetChild(key, NULL); c; c = DT_GetChild(key, c))
	{
		APTR found = DT_FindByPHandle(DeviceTreeBase, c, phandle);
		if (found)
			return found;
	}
	return NULL;
}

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
