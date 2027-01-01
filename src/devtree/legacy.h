/* SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+ */
#ifndef DEVTREE_LEGACY_H
#define DEVTREE_LEGACY_H

/*
 * The legacy mode: support for a tree without "guest-ranges". For the files of this directory only.
 *
 * Such a tree comes from an older Emu68, which changed only a part of the firmware's addresses to 68k
 * addresses. The rest is known from those versions of Emu68, not from the tree. This file and legacy.c
 * can be removed when every supported Emu68 sets the property.
 */

#include "translate.h"

#define DT_LEGACY_SYSTEM_TIMER 0xF2003000u /* the address of the system timer in all these versions */
#define DT_LEGACY_DEBUG_PORT 0xDEADBEEFu   /* the debug port, if the tree has no "debug-port" */

BOOL dt_legacy_is_rewritten(APTR DeviceTreeBase, APTR bus);
BOOL dt_legacy_from_host(APTR DeviceTreeBase, u64 *host, u64 required);
BOOL dt_legacy_get_region(APTR DeviceTreeBase, CONST_STRPTR name, struct dt_memory_region *region);
struct dt_dma dt_legacy_ram(APTR DeviceTreeBase);

#endif /* DEVTREE_LEGACY_H */
