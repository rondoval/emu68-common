// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
#include "cells.h"

#include <strutil.h>

/**
 * dt_next() - Get the next node of the tree.
 * @DeviceTreeBase: the resource.
 * @node: the current node.
 *
 * Called repeatedly, it visits every node. A parent comes before its children.
 *
 * Return: the next node; NULL if @node is the last one.
 */
static APTR dt_next(APTR DeviceTreeBase, APTR node)
{
	APTR next = DT_GetChild(node, NULL);
	APTR parent;

	/* No children: go to the next sibling. If there is none, go to the next sibling of the parent, and so on */
	while (next == NULL && (parent = DT_GetParent(node)) != NULL)
	{
		next = DT_GetChild(parent, node);
		node = parent;
	}
	return next;
}

/**
 * CDT_FindKeyByCompatible() - Find the next device of a type.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @after: the node returned last; NULL for the first call.
 * @name: the name to look for in "compatible".
 * @status: whether to skip nodes that a driver must not use.
 *
 * Return: the node; NULL if there are no more.
 */
APTR CDT_FindKeyByCompatible(APTR DeviceTreeBase, APTR after, CONST_STRPTR name, enum dt_status_test status)
{
	APTR node = after != NULL ? dt_next(DeviceTreeBase, after) : DT_OpenKey((CONST_STRPTR) "/");

	while (node != NULL && !(CDT_IsCompatible(DeviceTreeBase, node, name) &&
							 (status == DT_STATUS_ANY || CDT_IsAvailable(DeviceTreeBase, node))))
		node = dt_next(DeviceTreeBase, node);
	return node;
}

/**
 * CDT_FindKeyByPHandle() - Find a node by its phandle, the number by which other nodes refer to it.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @phandle: the number.
 *
 * Return: the node; NULL if no node has this phandle.
 */
APTR CDT_FindKeyByPHandle(APTR DeviceTreeBase, u32 phandle)
{
	for (APTR node = DT_OpenKey((CONST_STRPTR) "/"); node != NULL; node = dt_next(DeviceTreeBase, node))
	{
		const struct dt_cells own = dt_property_cells(DeviceTreeBase, node, "phandle");

		if (own.count != 0 && be32(*own.at) == phandle)
			return node;
	}
	return NULL;
}

/**
 * CDT_FindKeyByAlias() - Find a node by its name in /aliases.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @alias: the name, for example "ethernet0".
 *
 * Return: the node; NULL if the alias or the node it refers to does not exist.
 */
APTR CDT_FindKeyByAlias(APTR DeviceTreeBase, CONST_STRPTR alias)
{
	CONST_STRPTR path = DT_GetPropValue(DT_FindProperty(DT_OpenKey((CONST_STRPTR) "/aliases"), alias));

	if (path == NULL)
		Kprintf("[devtree] %s: /aliases has no %s\n", __func__, alias);
	return path != NULL ? DT_OpenKey(path) : NULL;
}

/**
 * CDT_GetCompatible() - Get one of the names in a node's "compatible" list.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node.
 * @index: the index of the name, starting at 0.
 *
 * Return: the name, a string inside the property; NULL if the list has no such entry.
 */
CONST_STRPTR CDT_GetCompatible(APTR DeviceTreeBase, APTR key, u32 index)
{
	APTR property = DT_FindProperty(key, (CONST_STRPTR) "compatible");
	const char *list = DT_GetPropValue(property);
	const u32 length = DT_GetPropLen(property);
	u32 start = 0;

	/* An entry ends at its NUL, so one at the end of the property without a NUL is ignored */
	for (u32 pos = 0; pos < length; pos++)
	{
		if (list[pos] != '\0')
			continue;
		if (index == 0)
			return (CONST_STRPTR)(list + start);
		index--;
		start = pos + 1;
	}
	return NULL;
}

/**
 * CDT_IsCompatible() - Test whether a name is in a node's "compatible" list.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node.
 * @name: the name, for example "brcm,bcm2711-gpio". It has to match a whole entry.
 *
 * Return: TRUE if it is in the list; FALSE if not, or if the node has no "compatible".
 */
BOOL CDT_IsCompatible(APTR DeviceTreeBase, APTR key, CONST_STRPTR name)
{
	CONST_STRPTR entry;

	for (u32 index = 0; (entry = CDT_GetCompatible(DeviceTreeBase, key, index)) != NULL; index++)
	{
		if (strcmp((const char *)entry, (const char *)name) == 0)
			return TRUE;
	}
	return FALSE;
}

/**
 * CDT_IsAvailable() - Test whether a driver may use a node, according to its "status".
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node.
 *
 * Return: TRUE if the node has no "status", or if it is "okay" or "ok"; FALSE for any other status and
 * if @key is NULL.
 */
BOOL CDT_IsAvailable(APTR DeviceTreeBase, APTR key)
{
	APTR status = DT_FindProperty(key, (CONST_STRPTR) "status");

	if (status == NULL)
		return key != NULL;
	/* The specification only allows "okay", but some old trees have "ok" */
	return dt_is_string(DeviceTreeBase, status, "okay") || dt_is_string(DeviceTreeBase, status, "ok");
}
