// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
#include "cells.h"

#include <strutil.h>

/**
 * dt_next() - Get the next node in a part of the tree.
 * @DeviceTreeBase: the resource.
 * @top: the node at the top of that part.
 * @node: the current node, @top or one below it.
 *
 * Called repeatedly, it visits every node. A parent comes before its children.
 *
 * Return: the next node; NULL if @node is the last one.
 */
static APTR dt_next(APTR DeviceTreeBase, APTR top, APTR node)
{
	APTR next = DT_GetChild(node, NULL);

	/* No children: go to the next sibling. If there is none, go to the next sibling of the parent, and so on */
	while (next == NULL && node != top)
	{
		APTR parent = DT_GetParent(node);

		next = DT_GetChild(parent, node);
		node = parent;
	}
	return next;
}

/**
 * DT_FindCompatible() - Find the next device of a type.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @after: the node returned last; NULL for the first call.
 * @name: the name to look for in "compatible".
 * @status: whether to skip nodes that a driver must not use.
 *
 * Return: the node; NULL if there are no more.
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
 * DT_FindByPHandle() - Find a node by its phandle, the number by which other nodes refer to it.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node at the top of the part of the tree to search.
 * @phandle: the number.
 *
 * Return: the node; NULL if no node there has this phandle or @key is NULL.
 */
APTR DT_FindByPHandle(APTR DeviceTreeBase, APTR key, u32 phandle)
{
	/* A NULL @key needs the test, as DT_GetChild(NULL) returns a child of the root */
	for (APTR node = key; node != NULL; node = dt_next(DeviceTreeBase, key, node))
	{
		const struct dt_cells own = dt_property_cells(DeviceTreeBase, node, "phandle");

		if (own.count != 0 && be32(*own.at) == phandle)
			return node;
	}
	return NULL;
}

/**
 * DT_GetAlias() - Get the path that an entry of /aliases contains.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @alias: the name of the entry, for example "ethernet0".
 *
 * Return: the path, a string in the tree; NULL if there is no such entry.
 */
CONST_STRPTR DT_GetAlias(APTR DeviceTreeBase, CONST_STRPTR alias)
{
	APTR aliases = DT_OpenKey((CONST_STRPTR) "/aliases");
	CONST_STRPTR path = DT_GetPropValue(DT_FindProperty(aliases, alias));

	DT_CloseKey(aliases);
	if (path == NULL)
		Kprintf("[devtree] %s: /aliases has no %s\n", __func__, alias);
	return path;
}

/**
 * DT_IsCompatible() - Test whether a name is in a node's "compatible" list.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node.
 * @name: the name, for example "brcm,bcm2711-gpio". It has to match a whole entry.
 *
 * Return: TRUE if it is in the list; FALSE if not, or if the node has no "compatible".
 */
BOOL DT_IsCompatible(APTR DeviceTreeBase, APTR key, CONST_STRPTR name)
{
	APTR property = DT_FindProperty(key, (CONST_STRPTR) "compatible");
	const char *list = DT_GetPropValue(property);
	const u32 length = DT_GetPropLen(property);

	for (u32 pos = 0; pos < length;)
	{
		u32 size = 0;

		while (pos + size < length && list[pos + size] != '\0')
			size++;
		/* Ignore an entry at the end of the property that has no terminating NUL */
		if (pos + size < length && strcmp(list + pos, (const char *)name) == 0)
			return TRUE;
		pos += size + 1;
	}
	return FALSE;
}

/**
 * DT_IsAvailable() - Test whether a driver may use a node, according to its "status".
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @key: the node.
 *
 * Return: TRUE if the node has no "status", or if it is "okay" or "ok"; FALSE for any other status and
 * if @key is NULL.
 */
BOOL DT_IsAvailable(APTR DeviceTreeBase, APTR key)
{
	APTR status = DT_FindProperty(key, (CONST_STRPTR) "status");

	if (status == NULL)
		return key != NULL;
	/* The specification only allows "okay", but some old trees have "ok" */
	return dt_is_string(DeviceTreeBase, status, "okay") || dt_is_string(DeviceTreeBase, status, "ok");
}
