/* SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+ */
#ifndef DEVTREE_TRANSLATE_H
#define DEVTREE_TRANSLATE_H

/* What legacy.c and emu68.c use of translate.c. For the files of this directory only. */

#include "cells.h"

/* An address read from a property. */
struct dt_address
{
	u64 addr;  /* the address; for PCI without the first cell */
	u32 space; /* its address space, see dt_space() */
};

/* A block of memory, and where the devices on a bus see it. */
struct dt_dma
{
	u64 cpu;			   /* the 68k address of the block */
	struct dt_address bus; /* the DMA address of the block, on the current bus */
	u64 size;			   /* the size in bytes */
};

/* One entry of a "reg" property. */
struct dt_reg
{
	struct dt_address start; /* the first address, in the address space of the parent bus */
	u64 size;				 /* the size in bytes */
};

BOOL dt_get_reg(APTR DeviceTreeBase, APTR key, u32 index, struct dt_reg *reg);

#endif /* DEVTREE_TRANSLATE_H */
