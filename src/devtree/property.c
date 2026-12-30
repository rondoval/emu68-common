// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * Reading properties of common formats: a number, a list of references to other nodes, and the reserved
 * pins of a GPIO controller.
 */
#include "cells.h"

#define DT_PHANDLE_NONE 0u	  /* marks an empty entry in a list of references */
#define DT_PIN_RANGE_CELLS 2u /* an entry of "gpio-reserved-ranges": the first pin and the number of pins */

/**
 * dt_take_reference() - Remove a reference to a node from the start of a list of cells.
 * @DeviceTreeBase: the resource.
 * @list: the list. Afterwards it begins with the cell after the reference.
 * @cells_name: the property of the other node that contains the number of arguments, for example
 *              "#gpio-cells"; NULL if no arguments follow the phandle.
 * @reference: receives the node and the arguments. The node is NULL if the entry is empty (phandle 0), or if
 *             @cells_name is NULL and no node has the phandle.
 *
 * An empty entry consists of the phandle alone.
 *
 * Return: TRUE; FALSE if the list is empty or too short, or if the number of arguments is unknown because
 * the node or its property @cells_name does not exist. Then the end of the entry is unknown too, and the
 * rest of the list cannot be read.
 */
BOOL dt_take_reference(APTR DeviceTreeBase, struct dt_cells *list, const char *cells_name,
					   struct dt_reference *reference)
{
	struct dt_cells phandle;
	struct dt_cells args = {.at = NULL, .count = 0};
	APTR key = NULL;

	if (!dt_take_cells(list, 1, &phandle))
		return FALSE;

	if (be32(*phandle.at) != DT_PHANDLE_NONE)
	{
		key = CDT_FindKeyByPHandle(DeviceTreeBase, be32(*phandle.at));
		if (cells_name != NULL)
		{
			const struct dt_cells count = dt_property_cells(DeviceTreeBase, key, cells_name);

			if (count.count == 0 || !dt_take_cells(list, be32(*count.at), &args))
				return FALSE;
		}
	}
	*reference = (struct dt_reference){.key = key, .args = args.at, .cells = args.count};
	return TRUE;
}

/**
 * CDT_GetReference() - Get an entry of a property that refers to other nodes.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node that has the property.
 * @propname: the property's name, for example "gpios".
 * @cells_name: the property of the other node that contains the number of arguments, for example
 *              "#gpio-cells"; NULL if the property is a list of phandles without arguments.
 * @index: the number of the entry, from 0.
 * @reference: receives the node and the arguments.
 *
 * Return: TRUE; FALSE if there is no such entry, if it is empty, or if it or one before it cannot be read.
 * Then @reference is not changed.
 */
BOOL CDT_GetReference(APTR DeviceTreeBase, APTR key, const char *propname, const char *cells_name, u32 index,
					  struct dt_reference *reference)
{
	struct dt_cells list = dt_property_cells(DeviceTreeBase, key, propname);
	struct dt_reference found;

	/* The entries can have different lengths, so read them one by one up to the requested one */
	do
	{
		if (!dt_take_reference(DeviceTreeBase, &list, cells_name, &found))
			return FALSE;
	} while (index-- != 0);

	if (found.key == NULL)
		return FALSE;
	*reference = found;
	return TRUE;
}

/**
 * CDT_GetPropULONG() - Read a property that consists of one number.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node.
 * @propname: the property's name.
 * @def_val: the value to return if the property is missing or empty.
 *
 * Return: the property's first cell, or @def_val.
 */
u32 CDT_GetPropULONG(APTR DeviceTreeBase, APTR key, const char *propname, u32 def_val)
{
	return dt_property_value(DeviceTreeBase, key, propname, def_val);
}

/**
 * CDT_IsPinFree() - Test whether a driver may take a pin of a GPIO controller.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @controller: the node of the controller.
 * @pin: the pin, from 0.
 *
 * Return: TRUE; FALSE if "gpio-reserved-ranges" of the controller contains the pin, or if @controller is
 * NULL.
 */
BOOL CDT_IsPinFree(APTR DeviceTreeBase, APTR controller, u32 pin)
{
	struct dt_cells ranges = dt_property_cells(DeviceTreeBase, controller, "gpio-reserved-ranges");
	struct dt_cells range;

	while (dt_take_cells(&ranges, DT_PIN_RANGE_CELLS, &range))
	{
		const u32 first = be32(range.at[0]);
		const u32 count = be32(range.at[1]);

		/* Compare the distance from the first pin, as first + count can overflow */
		if (pin >= first && pin - first < count)
			return FALSE;
	}
	return controller != NULL;
}
