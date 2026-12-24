// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * debug — the printer behind debug.h's Kprintf family.
 *
 * Gated on DEBUG_SINK, not on a tier, for the reason perf.c gives: the component that
 * prints decides its tier, and this one may sit at a lower one.
 */

#ifdef DEBUG_SINK

#ifdef __INTELLISENSE__
#include <clib/exec_protos.h>
#else
#define __NOLIBBASE__
#include <proto/exec.h>
#endif

#include <exec/execbase.h>

#include <debug.h>
#include <devtree.h>
#include <format.h>

#ifdef DEBUG_SERIAL

/**
 * debug_putch() - Print one character through Exec's RawPutChar().
 * @data: the character.
 * @port: unused.
 */
static void debug_putch(UBYTE data, APTR port)
{
	/* RawPutChar(d0) has no NDK prototype; call the LVO directly.  It may
	 * change d0/d1/a0/a1 (scratch) and needs a6 = SysBase. */
	register ULONG ch asm("d0") = data;

	(void)port;
	asm volatile("move.l 4.w,%%a6\n\t"
	             "jsr -516(%%a6)"
	             : "+d"(ch)
	             :
	             : "d1", "a0", "a1", "a6", "cc", "memory");
}

/**
 * debug_port() - Tell what debug_putch() writes to.
 *
 * Return: NULL; the serial sink needs no address.
 */
static APTR debug_port(void)
{
	return NULL;
}

#else

/**
 * debug_putch() - Print one character on the Pi's console.
 * @data: the character.
 * @port: Emu68's debug port, which takes it.
 */
static void debug_putch(UBYTE data, APTR port)
{
	*(volatile UBYTE *)port = data;
}

/**
 * debug_port() - Find Emu68's debug port, for one line.
 *
 * A module in ROM has nowhere to keep the address, and a print has no context that could
 * carry it.  The lookup only reads memory, so it may run in an interrupt.  It does not
 * Forbid(): resources are added, but none goes away.
 *
 * Return: the port's address.
 */
static APTR debug_port(void)
{
	struct ExecBase *SysBase = *(struct ExecBase **)4UL;

	return DT_GetDebugPort(FindName(&SysBase->ResourceList, (CONST_STRPTR) "devicetree.resource"));
}

#endif /* DEBUG_SERIAL */

/**
 * debug_vprintf() - Print formatted text to the debug sink.
 * @fmt: the format (format.h).
 * @args: its arguments.
 */
void debug_vprintf(const char *fmt, va_list args)
{
	fmt_vformat(debug_putch, debug_port(), (CONST_STRPTR)fmt, args);
}

/**
 * PrintPistorm() - Print formatted text to the debug sink.
 * @fmt: the format (format.h).
 * @...: its arguments.
 */
void PrintPistorm(const char *fmt, ...)
{
	va_list args;

	va_start(args, fmt);
	debug_vprintf(fmt, args);
	va_end(args);
}

#endif /* DEBUG_SINK */
