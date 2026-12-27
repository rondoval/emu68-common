/* SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+ */
/*
 * debugport.h - included before src/debugline.c, src/debug.c and testing/src/kv.c in LogicDebugLine: the
 * writes to the ports of Emu68's log go to the program, which also says where the Raspberry Pi's RAM
 * starts and which devicetree.resource there is.
 */

#ifndef DEBUGPORT_H
#define DEBUGPORT_H

#include <proto/exec.h>

#include <stdarg.h>

extern ULONG piRamStart; /* the first address of the Raspberry Pi's RAM */

void port_byte(const volatile UBYTE *port, UBYTE data);
void port_string(const volatile ULONG *port, const char *text);
APTR port_resource(void);

#define DEBUG_LINE_WRITE_BYTE(port, data) port_byte(port, data)
#define DEBUG_LINE_WRITE_STRING(port, text) port_string(port, text)
#define DEBUG_LINE_PI_RAM_START piRamStart

#undef FindName
#define FindName(list, name) ((void)(list), (void)(name), port_resource())
#undef OpenResource
#define OpenResource(name) ((void)(name), port_resource())

/* The harness has printers of the same names, which print nothing (testing/src/fakelib.c). */
#define debug_vprintf tested_debug_vprintf
#define PrintPistorm tested_PrintPistorm
void PrintPistorm(const char *format, ...);

#endif
