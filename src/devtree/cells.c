// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
#include "cells.h"

#include <strutil.h>

/**
 * dt_number() - Combine cells into one number.
 * @cells: the cells, the most significant one first.
 *
 * The result has 64 bits. If there are more than two cells, only the last two are used.
 *
 * Return: the number; 0 if the list is empty.
 */
u64 dt_number(const struct dt_cells *cells)
{
	u64 value = 0;

	for (u32 i = 0; i < cells->count; i++)
	{
		value = (value << 32) | be32(cells->at[i]);
	}
	return value;
}

/**
 * dt_property_cells() - Get a property as a list of cells.
 * @DeviceTreeBase: the resource.
 * @key: the node.
 * @propname: the property's name.
 *
 * Return: the cells; an empty list if the node does not have the property.
 */
struct dt_cells dt_property_cells(APTR DeviceTreeBase, APTR key, const char *propname)
{
	APTR property = DT_FindProperty(key, (CONST_STRPTR)propname);

	return (struct dt_cells){.at = DT_GetPropValue(property), .count = DT_GetPropLen(property) / sizeof(__be32)};
}

/**
 * dt_cell() - Read one cell of a list.
 * @cells: the list.
 * @index: the number of the cell, from 0.
 * @def_val: the value to return if the list has no such cell.
 *
 * Return: the cell, or @def_val.
 */
u32 dt_cell(const struct dt_cells *cells, u32 index, u32 def_val)
{
	return index < cells->count ? be32(cells->at[index]) : def_val;
}

/**
 * dt_property_value() - Read a property that consists of one number.
 * @DeviceTreeBase: the resource.
 * @key: the node.
 * @propname: the property's name.
 * @def_val: the value to return if the property is missing or empty.
 *
 * Return: the property's first cell, or @def_val.
 */
u32 dt_property_value(APTR DeviceTreeBase, APTR key, const char *propname, u32 def_val)
{
	const struct dt_cells value = dt_property_cells(DeviceTreeBase, key, propname);

	return dt_cell(&value, 0, def_val);
}

/**
 * dt_take_cells() - Remove cells from the start of a list.
 * @list: the list. Afterwards it begins with the first cell that was not removed.
 * @count: the number of cells to remove.
 * @taken: receives the removed cells.
 *
 * Return: TRUE; FALSE if the list has fewer than @count cells. Then nothing is changed.
 */
BOOL dt_take_cells(struct dt_cells *list, u32 count, struct dt_cells *taken)
{
	if (count > list->count)
		return FALSE;
	*taken = (struct dt_cells){.at = list->at, .count = count};
	list->at += count;
	list->count -= count;
	return TRUE;
}

/**
 * dt_is_string() - Test whether a property is equal to a string.
 * @DeviceTreeBase: the resource.
 * @property: the property.
 * @text: the string.
 *
 * Return: TRUE if they are equal.
 */
BOOL dt_is_string(APTR DeviceTreeBase, APTR property, const char *text)
{
	const u32 size = strlen(text) + 1u;

	return DT_GetPropLen(property) == size && strncmp((const char *)DT_GetPropValue(property), text, size) == 0;
}

/**
 * DT_GetNumber() - Combine cells into one number.
 * @ptr: the first cell, the most significant one.
 * @cells: the number of cells. If there are more than two, only the last two are used.
 *
 * Return: the number; 0 if @cells is 0.
 */
u64 DT_GetNumber(const __be32 *ptr, u32 cells)
{
	const struct dt_cells list = {.at = ptr, .count = cells};

	return dt_number(&list);
}

/**
 * DT_GetPropertyValueULONG() - Read a property that consists of one number.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node.
 * @propname: the property's name.
 * @def_val: the value to return if the property is missing or empty.
 *
 * Return: the property's first cell, or @def_val.
 */
u32 DT_GetPropertyValueULONG(APTR DeviceTreeBase, APTR key, const char *propname, u32 def_val)
{
	return dt_property_value(DeviceTreeBase, key, propname, def_val);
}
