/* SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+ */
#ifndef DEVTREE_CELLS_H
#define DEVTREE_CELLS_H

/*
 * Reading properties. For the files of this directory only.
 *
 * cells.c, find.c, property.c, translate.c and interrupt.c have the same functions as the files of that
 * name in devicetree.resource 2.0, which offers them as calls of its own: CDT_GetInterrupt() here is
 * DT_GetInterrupt() there. A fix in one place belongs in the
 * other too. What only emu68-common has: the prints, the calls into legacy.c, and emu68.c.
 */

#ifdef __INTELLISENSE__
#include <clib/devicetree_protos.h>
#else
#define __NOLIBBASE__ /* devicetree.resource is the DeviceTreeBase parameter of every function */
#include <proto/devicetree.h>
#endif

#include <exec/types.h>

#include <byteorder.h>
#include <debug.h>
#include <devtree.h>

/* The Devicetree Specification's default for a bus without #address-cells */
#define DT_ADDRESS_CELLS_DEFAULT 2u

/* A PCI address has three cells. The first contains the address space (configuration, I/O
 * or memory), the other two are the address in that space. */
#define DT_PCI_ADDRESS_CELLS 3u

/* The tree stores numbers as 32-bit "cells". This is a list of cells: a whole property or a
 * part of one. */
struct dt_cells
{
	const __be32 *at; /* the first cell */
	u32 count;		  /* the number of cells */
};

u64 dt_number(const struct dt_cells *cells);
struct dt_cells dt_property_cells(APTR DeviceTreeBase, APTR key, const char *propname);
u32 dt_cell(const struct dt_cells *cells, u32 index, u32 def_val);
u32 dt_property_value(APTR DeviceTreeBase, APTR key, const char *propname, u32 def_val);
BOOL dt_take_cells(struct dt_cells *list, u32 count, struct dt_cells *taken);
BOOL dt_take_reference(APTR DeviceTreeBase, struct dt_cells *list, const char *cells_name,
					   struct dt_reference *reference);
BOOL dt_is_string(APTR DeviceTreeBase, APTR property, const char *text);

#endif /* DEVTREE_CELLS_H */
