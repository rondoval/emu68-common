/* SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+ */
#ifndef _DEBUGLINE_H
#define _DEBUGLINE_H

#include <types.h>

/*
 * Text for Emu68's log, collected on the stack and written as whole strings.
 *
 * Every write to a port of Emu68's log is an exception in Emu68. The debug port takes one byte per write.
 * A newer Emu68 also has a string port ("putmsg-addr" in /emu68/diag). It takes the address of a string,
 * so one write prints all of it, and no other output can get in between.
 *
 *     struct debug_line line;
 *
 *     debug_line_begin(&line, DeviceTreeBase);
 *     fmt_vformat(debug_line_putch, &line, format, arguments);
 *     debug_line_end(&line);
 *
 * Text that does not fit the buffer goes out in pieces. Without the string port, each character goes to
 * the debug port at once.
 *
 * The same happens if the structure is not in the Raspberry Pi's RAM, for example on a stack in Chip RAM.
 * Emu68 reads the string while it handles the exception. Chip RAM is behind the Amiga's bus, so each read
 * would be an exception inside the first one, and Emu68 does not support that.
 *
 * There is no writable data and no call that waits, so all of it can run in an interrupt and in a ROM
 * module. A driver prints with debug.h; this is for debug.c and for programs with an output of their own.
 */

/*
 * The buffer, with the final NUL. Emu68 prints a string with interrupts disabled, so this limits how long
 * one write can hold them off: at 115200 baud, a full buffer takes 13 ms. Nearly every line is shorter.
 */
#define DEBUG_LINE_BYTES 128u

struct debug_line
{
	volatile UBYTE *byte_port;	  /* the debug port; NULL if @string_port is in use */
	volatile ULONG *string_port;  /* the string port; NULL if @byte_port is in use */
	ULONG length;				  /* the number of characters in @text */
	char text[DEBUG_LINE_BYTES]; /* the characters not written yet; no NUL behind them */
};

void debug_line_begin(struct debug_line *line, APTR DeviceTreeBase);
void debug_line_putch(UBYTE data, APTR line); /* a fmt_putch_t (format.h) */
void debug_line_puts(struct debug_line *line, const char *text);
void debug_line_end(struct debug_line *line);

#endif /* _DEBUGLINE_H */
