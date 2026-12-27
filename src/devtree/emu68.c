// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * What our drivers need besides the calls that devicetree.resource 2.0 has too: Emu68's memory regions,
 * free pins and DMA channels, the clock, the ports of the log, and the interrupt numbers of gic400.library.
 */
#include "translate.h"
#include "legacy.h"

#include <iomem.h>
#include <timing.h>

/* ---- What Emu68 reserves: RAM, pins and DMA channels ---- */

/**
 * DT_GetEmu68Range() - Read a memory region from a property of /emu68.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @name: the property's name, for example "vc4-mem".
 * @base: receives the 68k address of the region.
 * @size: receives the size in bytes.
 *
 * Return: TRUE; FALSE if Emu68 does not set the property. Then @base and @size are not changed.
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
 * dt_region_cache() - Read how Emu68 maps a region of /reserved-memory.
 * @DeviceTreeBase: the resource.
 * @key: the node of the region.
 *
 * Return: the mapping; DT_CACHE_UNKNOWN if the node has no "emu68,cache" or another value.
 */
static enum dt_cache dt_region_cache(APTR DeviceTreeBase, APTR key)
{
	APTR property = DT_FindProperty(key, (CONST_STRPTR) "emu68,cache");

	if (dt_is_string(DeviceTreeBase, property, "write-through"))
		return DT_CACHE_WRITE_THROUGH;
	if (dt_is_string(DeviceTreeBase, property, "uncached"))
		return DT_CACHE_UNCACHED;
	return DT_CACHE_UNKNOWN;
}

/**
 * dt_get_reserved_region() - Read a memory region from its node in /reserved-memory.
 * @DeviceTreeBase: the resource.
 * @name: the "compatible" string of the node.
 * @region: receives the region.
 *
 * Return: TRUE; FALSE if there is no such node or the 68k cannot access all of the region. Then @region
 * is not changed.
 */
static BOOL dt_get_reserved_region(APTR DeviceTreeBase, CONST_STRPTR name, struct dt_memory_region *region)
{
	APTR reserved = DT_OpenKey((CONST_STRPTR) "/reserved-memory");
	/* @reserved needs the test, as DT_GetChild(NULL) returns a child of the root */
	APTR key = reserved != NULL ? DT_GetChild(reserved, NULL) : NULL;
	APTR base = NULL;
	struct dt_reg reg;

	while (key != NULL && !(DT_IsCompatible(DeviceTreeBase, key, name) && DT_IsAvailable(DeviceTreeBase, key)))
		key = DT_GetChild(reserved, key);
	if (dt_get_reg(DeviceTreeBase, key, 0, &reg))
		base = DT_GetBusAddressVirtual(DeviceTreeBase, reserved, reg.start.addr, reg.size);
	DT_CloseKey(reserved);

	if (base == NULL)
		return FALSE;
	*region = (struct dt_memory_region){
		.base = (u32)base, .size = (u32)reg.size, .cache = dt_region_cache(DeviceTreeBase, key)};
	return TRUE;
}

/**
 * DT_GetMemoryRegion() - Get a block of RAM that Emu68 reserves for one purpose.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @name: the "compatible" string of the region, for example "emu68,rtg-memory".
 * @region: receives its address, its size and how it is mapped.
 *
 * Return: TRUE; FALSE if Emu68 has no such region. Then @region is not changed.
 */
BOOL DT_GetMemoryRegion(APTR DeviceTreeBase, CONST_STRPTR name, struct dt_memory_region *region)
{
	return dt_get_reserved_region(DeviceTreeBase, name, region) || dt_legacy_get_region(DeviceTreeBase, name, region);
}

/**
 * DT_IsPinFree() - Test whether a driver may take a pin of a GPIO controller.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @controller: the controller's node.
 * @pin: the pin, from 0.
 *
 * Return: TRUE; FALSE if "gpio-reserved-ranges" of the controller contains the pin, or if @controller is NULL.
 */
BOOL DT_IsPinFree(APTR DeviceTreeBase, APTR controller, u32 pin)
{
	struct dt_cells records = dt_property_cells(DeviceTreeBase, controller, "gpio-reserved-ranges");
	struct dt_cells record; /* <first count> */

	while (dt_take_cells(&records, 2, &record))
	{
		const u32 first = be32(record.at[0]);
		const u32 count = be32(record.at[1]);

		/* Compare the distance from the first pin, as first + count can overflow */
		if (pin >= first && pin - first < count)
			return FALSE;
	}
	return controller != NULL;
}

/**
 * DT_IsDmaChannelFree() - Test whether a driver may take a channel of a DMA controller.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @controller: the controller's node.
 * @channel: the channel: the number of its bit in the controller's mask.
 *
 * Return: TRUE if the bit is set or the controller has no mask; FALSE if not, or if @controller is NULL.
 */
BOOL DT_IsDmaChannelFree(APTR DeviceTreeBase, APTR controller, u32 channel)
{
	const char *name = "dma-channel-mask";

	/* Most nodes of the Pi firmware have only the older name of the property */
	if (DT_FindProperty(controller, (CONST_STRPTR)name) == NULL)
		name = "brcm,dma-channel-mask";
	if (DT_FindProperty(controller, (CONST_STRPTR)name) == NULL)
		return controller != NULL;

	const struct dt_cells mask = dt_property_cells(DeviceTreeBase, controller, name);
	return (dt_cell(&mask, channel / 32u, 0) >> (channel % 32u) & 1u) != 0;
}

/* ---- The clock ---- */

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
 * @clock: receives the timer.
 *
 * Return: TRUE; FALSE if there is no such timer or it does not run at 1 MHz. Then @clock is not changed.
 */
static BOOL dt_get_system_timer(APTR DeviceTreeBase, struct clock *clock)
{
	APTR key = DT_FindCompatible(DeviceTreeBase, NULL, (CONST_STRPTR) "brcm,bcm2835-system-timer", DT_STATUS_ANY);
	if (key == NULL)
		return FALSE;

	const u32 rate = dt_property_value(DeviceTreeBase, key, "clock-frequency", 0);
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
 * dt_hpet_scale() - Convert the period of the HPET to the scale of a struct clock.
 * @period: the length of a tick in fs, less than 1 us.
 *
 * It divides bit by bit, because most modules do not link a 64-bit division.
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
 * @clock: receives the counter of the HPET.
 *
 * The function does not write to the HPET. It has other users, and Emu68 starts it.
 *
 * Return: TRUE; FALSE if there is no HPET, its counter has only 32 bits or does not run, or its period is
 * not valid. Then @clock is not changed.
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

	*clock = (struct clock){
		.count = (const volatile __le32 *)(registers + DT_HPET_COUNT), .scale = dt_hpet_scale(period)};
	return TRUE;
}

/**
 * DT_GetClock() - Find the clock that timing.h reads.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @clock: receives the clock.
 *
 * Return: TRUE; FALSE if there is neither a system timer at 1 MHz nor a usable HPET. Then @clock is not
 * changed.
 */
BOOL DT_GetClock(APTR DeviceTreeBase, struct clock *clock)
{
	return dt_get_system_timer(DeviceTreeBase, clock) || dt_get_hpet(DeviceTreeBase, clock);
}

/* ---- The ports of the log ---- */

/**
 * dt_diag_port() - Read the address of a port from /emu68/diag.
 * @DeviceTreeBase: devicetree.resource, or NULL.
 * @name: the property.
 * @missing: the value to return without the resource, the node or the property.
 *
 * It must not print anything, because every debug print calls it.
 *
 * Return: the address, or @missing.
 */
static APTR dt_diag_port(APTR DeviceTreeBase, const char *name, u32 missing)
{
	if (DeviceTreeBase == NULL)
		return (APTR)missing;

	APTR key = DT_OpenKey((CONST_STRPTR) "/emu68/diag");
	const u32 port = dt_property_value(DeviceTreeBase, key, name, missing);
	DT_CloseKey(key);
	return (APTR)port;
}

/**
 * DT_GetDebugPort() - Get the address of Emu68's debug port, which takes single bytes.
 * @DeviceTreeBase: devicetree.resource, or NULL.
 *
 * Return: the address.
 */
APTR DT_GetDebugPort(APTR DeviceTreeBase)
{
	return dt_diag_port(DeviceTreeBase, "debug-port", DT_LEGACY_DEBUG_PORT);
}

/**
 * DT_GetDebugStringPort() - Get the address of Emu68's string port, which takes the address of a text.
 * @DeviceTreeBase: devicetree.resource, or NULL.
 *
 * Return: the address; NULL if this Emu68 has no such port.
 */
APTR DT_GetDebugStringPort(APTR DeviceTreeBase)
{
	return dt_diag_port(DeviceTreeBase, "putmsg-addr", 0);
}

/* ---- Interrupt numbers of the GIC ---- */

/* The specifier of a GIC: <type number flags> */
#define DT_GIC_COMPATIBLE "arm,gic-400"
#define DT_GIC_CELLS_MIN 2u /* type and number */
#define DT_GIC_TYPE_SPI 0u	/* a shared peripheral interrupt */
#define DT_GIC_TYPE_PPI 1u	/* a private peripheral interrupt, one per core */
#define DT_GIC_SPI_FIRST 32u /* the GIC's number of SPI 0 */
#define DT_GIC_PPI_FIRST 16u /* the GIC's number of PPI 0 */

/**
 * DT_GetGicNumber() - Get the number of an interrupt for gic400.library.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @interrupt: the interrupt, from DT_ResolveInterrupt() or DT_ResolvePciInterrupt().
 *
 * Return: the number (SPI + 32, PPI + 16); -1 if the controller is not a GIC-400 or the interrupt is
 * neither an SPI nor a PPI.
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
