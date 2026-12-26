// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * Finding the interrupt controller of a device.
 *
 * An interrupt is identified by its "interrupt parent" and an "interrupt specifier". The specifier
 * is an array of cells whose length and format are defined by the interrupt parent. The parent is
 * one of:
 *
 * - An interrupt controller.
 * - An interrupt nexus. This is a node, usually a bus, with an "interrupt-map" property. The
 *   property maps each interrupt of the nexus to an interrupt of another interrupt parent. A PCI
 *   host bridge is a nexus. Its interrupts are the pins INTA to INTD.
 *
 * The functions below follow the maps until they reach an interrupt controller.
 */
#include "cells.h"

/* Give up after this many maps, in case the tree contains a loop. The Pi's trees need only one map. */
#define DT_INTERRUPT_MAPS_MAX 8u

#define DT_PCI_PIN_FIRST 1u		  /* INTA */
#define DT_PCI_PIN_LAST 4u		  /* INTD */
#define DT_PCI_INTERRUPT_CELLS 1u /* the specifier is just the pin number */
#define DT_PCI_DEVFN_MAX 255u	  /* device 31, function 7 */
#define DT_PCI_DEVFN_SHIFT 8u	  /* position of the device and function number in the first cell of a PCI address */
#define DT_PCI_BUS_SHIFT 16u	  /* position of the bus number there */

/**
 * dt_take_node() - Remove a phandle from the start of a list of cells and find its node.
 * @DeviceTreeBase: the resource.
 * @list: the list. Afterwards it begins with the cell after the phandle.
 *
 * Return: the node; NULL if the list is empty or no node has this phandle.
 */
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

/**
 * dt_take_interrupt() - Remove an interrupt specifier from the start of a list of cells.
 * @DeviceTreeBase: the resource.
 * @parent: the interrupt parent. Its #interrupt-cells gives the length of the specifier.
 * @list: the list. Afterwards it begins with the cell after the specifier.
 * @interrupt: receives @parent and the specifier.
 *
 * Return: TRUE; FALSE if @parent has no #interrupt-cells or the list is too short. Then @interrupt is not
 * changed.
 */
static BOOL dt_take_interrupt(APTR DeviceTreeBase, APTR parent, struct dt_cells *list, struct dt_interrupt *interrupt)
{
	const u32 cells = dt_property_value(DeviceTreeBase, parent, "#interrupt-cells", 0);
	struct dt_cells specifier;

	if (cells == 0 || !dt_take_cells(list, cells, &specifier))
		return FALSE;
	*interrupt = (struct dt_interrupt){.controller = parent, .specifier = specifier.at, .cells = cells};
	return TRUE;
}

/**
 * dt_interrupt_parent() - Find the interrupt parent of a node.
 * @DeviceTreeBase: the resource.
 * @key: the node.
 *
 * If the node has "interrupt-parent", that property refers to it. If not, it is the closest node above
 * that has #interrupt-cells. An "interrupt-parent" found on the way up counts too.
 *
 * Return: the interrupt parent; NULL if there is none.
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

/**
 * dt_get_interrupt() - Read an interrupt from a node's properties.
 * @DeviceTreeBase: the resource.
 * @key: the node.
 * @index: the number of the interrupt, from 0.
 * @interrupt: receives the interrupt parent and the specifier. The parent can be a nexus.
 *
 * The interrupts are in one of two properties:
 *
 *     interrupts             a list of specifiers. All have the same interrupt parent
 *     interrupts-extended    a list of phandles, each followed by a specifier for that parent
 *
 * If a node has both, "interrupts-extended" is used.
 *
 * Return: TRUE; FALSE if there is no such interrupt. Then the content of @interrupt is undefined.
 */
static BOOL dt_get_interrupt(APTR DeviceTreeBase, APTR key, u32 index, struct dt_interrupt *interrupt)
{
	const BOOL extended = DT_FindProperty(key, (CONST_STRPTR) "interrupts-extended") != NULL;
	struct dt_cells list = dt_property_cells(DeviceTreeBase, key, extended ? "interrupts-extended" : "interrupts");
	APTR parent = extended ? NULL : dt_interrupt_parent(DeviceTreeBase, key);

	/* The entries can have different lengths, so read them one by one up to the requested one */
	do
	{
		if (extended)
			parent = dt_take_node(DeviceTreeBase, &list);
		if (!dt_take_interrupt(DeviceTreeBase, parent, &list, interrupt))
			return FALSE;
	} while (index-- != 0);
	return TRUE;
}

/**
 * dt_unit_address() - Get the address of a device on its bus, as cells.
 * @DeviceTreeBase: the resource.
 * @key: the node of the device.
 *
 * This is the address in the first entry of "reg".
 *
 * Return: the cells; an empty list if the node has no "reg".
 */
static struct dt_cells dt_unit_address(APTR DeviceTreeBase, APTR key)
{
	struct dt_cells reg = dt_property_cells(DeviceTreeBase, key, "reg");
	const u32 cells = dt_property_value(DeviceTreeBase, DT_GetParent(key), "#address-cells", DT_ADDRESS_CELLS_DEFAULT);

	if (reg.count > cells)
		reg.count = cells;
	return reg;
}

/**
 * dt_map_matches() - Test whether an entry of an "interrupt-map" is the one for an interrupt.
 * @child: the first part of the entry: the address of a device and an interrupt specifier.
 * @mask: the "interrupt-map-mask" of the nexus.
 * @address: the address of the device that has the interrupt.
 * @interrupt: the interrupt.
 *
 * @child is compared with @address followed by the specifier of @interrupt. Only the bits that are set in
 * @mask are compared.
 *
 * The PCIe bridges of the Pi have the mask <0 0 0 7>. The first three cells are the address, so the
 * address is ignored. The last cell is the interrupt pin, and its lowest three bits are compared.
 *
 * Return: TRUE if the entry matches.
 */
static BOOL dt_map_matches(const struct dt_cells *child, const struct dt_cells *mask, const struct dt_cells *address,
						   const struct dt_interrupt *interrupt)
{
	/* The entry consists of the address and the specifier. The length of the specifier is known */
	const u32 address_cells = child->count - interrupt->cells;

	for (u32 i = 0; i < child->count; i++)
	{
		/* If the device has no address, use 0 */
		const u32 wanted = i < address_cells ? dt_cell(address, i, 0) : be32(interrupt->specifier[i - address_cells]);
		const u32 differing = wanted ^ be32(child->at[i]);  /* the bits that differ */
		const u32 compared = dt_cell(mask, i, 0xFFFFFFFFu); /* the bits to compare: all if there is no mask */

		if ((differing & compared) != 0)
			return FALSE;
	}
	return TRUE;
}

/**
 * dt_map_interrupt() - Translate an interrupt with the "interrupt-map" of a nexus.
 * @DeviceTreeBase: the resource.
 * @interrupt: an interrupt of the nexus. Receives the next interrupt parent and the specifier there.
 * @address: the address of the device that has the interrupt. Receives the address at the next parent.
 *
 * Each entry of the map assigns an interrupt of the nexus ("here") to an interrupt of another parent
 * ("there"). For example, the PCIe bridge of a CM4 has the interrupts INTA to INTD (1 to 4), and they all go
 * to the GIC:
 *
 *     here                       there
 *     address   specifier        node    address   specifier
 *     0 0 0     1                &gic    -         0 143 4
 *     0 0 0     2                &gic    -         0 144 4
 *     0 0 0     3                &gic    -         0 145 4
 *     0 0 0     4                &gic    -         0 146 4
 *
 * If a PCI device uses INTB, @interrupt has the specifier 2. The second entry matches, so @interrupt
 * becomes the specifier <0 144 4> of the GIC.
 *
 * In the tree, the table is one long list of cells. The number of cells in each part comes from:
 *
 *     here: address, specifier     #address-cells and #interrupt-cells of the nexus (here 3 and 1)
 *     node                         always one cell, a phandle
 *     there: address, specifier    #address-cells and #interrupt-cells of that node (here none and 3)
 *
 * The entries can therefore have different lengths and have to be read from the beginning.
 *
 * The next parent can be another nexus. The caller then calls this function again.
 *
 * Return: TRUE; FALSE if no entry matches or the table is damaged. Then nothing is changed.
 */
static BOOL dt_map_interrupt(APTR DeviceTreeBase, struct dt_interrupt *interrupt, struct dt_cells *address)
{
	const APTR nexus = interrupt->controller;
	const u32 child_cells = dt_property_value(DeviceTreeBase, nexus, "#address-cells", 0) + interrupt->cells;
	const struct dt_cells mask = dt_property_cells(DeviceTreeBase, nexus, "interrupt-map-mask");
	struct dt_cells map = dt_property_cells(DeviceTreeBase, nexus, "interrupt-map"); /* the part not read yet */
	struct dt_cells child; /* the "here" part of an entry */

	/* Read one entry per iteration */
	while (dt_take_cells(&map, child_cells, &child))
	{
		/* The "there" part. The node comes first, its properties give the length of the rest */
		struct dt_cells parent_address;
		struct dt_interrupt wired;
		APTR parent = dt_take_node(DeviceTreeBase, &map);
		const u32 parent_cells = dt_property_value(DeviceTreeBase, parent, "#address-cells", 0);

		/* Read the whole entry before comparing it, so that the next iteration starts at the next
		 * entry. If the node does not exist, the length is unknown and the rest of the map cannot be read. */
		if (!dt_take_cells(&map, parent_cells, &parent_address) ||
			!dt_take_interrupt(DeviceTreeBase, parent, &map, &wired))
			break;

		/* If "here" matches the interrupt, "there" is the result */
		if (dt_map_matches(&child, &mask, address, interrupt))
		{
			*interrupt = wired;
			*address = parent_address;
			return TRUE;
		}
	}

	Kprintf("[devtree] %s: %s has no interrupt-map or no usable entry in it\n", __func__, DT_GetKeyName(nexus));
	return FALSE;
}

/**
 * dt_to_controller() - Follow an interrupt until it arrives at an interrupt controller.
 * @DeviceTreeBase: the resource.
 * @interrupt: the interrupt. Receives the controller and the specifier there.
 * @address: the address of the device that has the interrupt. It is changed.
 *
 * Return: TRUE; FALSE if the interrupt does not arrive at a controller. Then the content of @interrupt is
 * undefined.
 */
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
 * DT_ResolveInterrupt() - Get an interrupt of a device.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node of the device.
 * @index: the number of the interrupt, from 0.
 * @interrupt: receives the interrupt controller and the specifier.
 *
 * An interrupt controller can itself be connected to another controller. The result is the one closest to
 * the device.
 *
 * Return: TRUE; FALSE if the node has no such interrupt or the interrupt does not arrive at a controller.
 * Then @interrupt is not changed.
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
 * DT_ResolvePciInterrupt() - Get the interrupt of a PCI device.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @bridge: the node of the PCI host bridge.
 * @devfn: the device's number on the root bus, device << 3 | function.
 * @pin: the interrupt pin, 1 = INTA to 4 = INTD.
 * @interrupt: receives the interrupt controller and the specifier.
 *
 * For a device behind PCI-to-PCI bridges, @devfn is the bridge on the root bus and @pin is the pin on which
 * the interrupt arrives there. The caller has to calculate this pin, see devtree.h.
 *
 * Return: TRUE; FALSE if @bridge is not a PCI host bridge, @devfn is above 255, @pin is not 1 to 4, the
 * bridge has no entry for the pin or the interrupt does not arrive at a controller. Then @interrupt is not
 * changed.
 */
BOOL DT_ResolvePciInterrupt(APTR DeviceTreeBase, APTR bridge, u32 devfn, u32 pin, struct dt_interrupt *interrupt)
{
	/* PCI devices have no node. These are the values its "reg" and "interrupts" would have. The first cell
	 * of "bus-range" is the number of the root bus. Without the property it is 0 */
	const u32 root_bus = dt_property_value(DeviceTreeBase, bridge, "bus-range", 0);
	const __be32 unit_address[DT_PCI_ADDRESS_CELLS] = {
		be32((root_bus << DT_PCI_BUS_SHIFT) | (devfn << DT_PCI_DEVFN_SHIFT)), 0, 0};
	const __be32 specifier[DT_PCI_INTERRUPT_CELLS] = {be32(pin)};
	struct dt_cells address = {.at = unit_address, .count = DT_PCI_ADDRESS_CELLS};
	struct dt_interrupt found = {.controller = bridge, .specifier = specifier, .cells = DT_PCI_INTERRUPT_CELLS};

	if (devfn > DT_PCI_DEVFN_MAX || pin < DT_PCI_PIN_FIRST || pin > DT_PCI_PIN_LAST ||
		dt_property_value(DeviceTreeBase, bridge, "#address-cells", 0) != DT_PCI_ADDRESS_CELLS ||
		dt_property_value(DeviceTreeBase, bridge, "#interrupt-cells", 0) != DT_PCI_INTERRUPT_CELLS)
	{
		Kprintf("[devtree] %s: %s has no interrupt pin %lu\n", __func__, DT_GetKeyName(bridge), (ULONG)pin);
		return FALSE;
	}

	/* Always apply the map of the bridge first. This replaces the specifier above, which is on the stack
	 * and must not be returned, with one in the tree. */
	if (!dt_map_interrupt(DeviceTreeBase, &found, &address) || !dt_to_controller(DeviceTreeBase, &found, &address))
		return FALSE;
	*interrupt = found;
	return TRUE;
}
