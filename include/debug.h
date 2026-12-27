// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
#ifndef __DEBUG_H
#define __DEBUG_H

/*
 * Debug output: one sink, one tier.  cmake/Emu68CommonDebug.cmake owns both.
 *
 *   DEBUG_SINK  a sink exists (backend pistorm or serial) -> PrintPistorm.
 *               Not a tier: it gates the formatter, the tier macros gate the
 *               printers, which is how KprintfP can print where Kprintf cannot.
 *   PROFILE     timing probes + perf_report        -> KprintfP
 *   DEBUG       asserts and ordinary logging       -> Kprintf, KASSERT
 *   TRACE       verbose logging                    -> KprintfT
 *
 * The tiers are cumulative (trace implies debug implies profile), and backend
 * "off" defines none of them, so nothing at all is emitted.
 */
#ifdef DEBUG_SINK
#include <stdarg.h>

/*
 * Both backends format with fmt_vformat (format.h: C argument rules, so %d/%u/%x
 * read the whole 32-bit value; no Exec call) and differ only in where the text
 * goes:
 *   pistorm - Emu68's log on the Pi console: whole strings on an Emu68 with a port
 *             for them, single bytes on an older one (debugline.h).  The port is
 *             looked up in the device tree for every call, as neither a module in
 *             ROM nor a print has a place to keep it.
 *   serial  - Exec's RawPutChar (private LVO -516, the kprintf path), so
 *             anything that redirects it (Sashimi and the like) sees the output;
 *             otherwise it goes to the serial port at the system's baud rate.
 *
 * Both take SysBase from address 4, as a print has no context to carry it.  Release
 * builds have no sink.
 *
 * PrintPistorm is the shared printer; some drivers (e.g. xhci) #define their own
 * tagged Kprintf on top of it, so it exists for whichever backend is set.
 * debug_vprintf is for a printer that has its arguments in a va_list.
 */
void PrintPistorm(const char *fmt, ...);
void debug_vprintf(const char *fmt, va_list args);

#endif /* DEBUG_SINK */

/*
 * One printer per tier. A disabled printer expands to a statement (not empty) so
 * `if (x) Kprintf(...);` keeps a body and doesn't trip -Wempty-body.
 */
#ifdef PROFILE
#define KprintfP PrintPistorm
#else
#define KprintfP(...) ((void)0)
#endif

#ifdef DEBUG
#define Kprintf PrintPistorm
#else
#define Kprintf(...) ((void)0)
#endif

#ifdef TRACE
#define KprintfT PrintPistorm
#else
#define KprintfT(...) ((void)0)
#endif

/* Asserts are debug-tier: a failed invariant is not verbose chatter. */
#ifdef DEBUG
#define KASSERT(cond, msg) do { if (!(cond)) Kprintf("[kassert] " msg "\n"); } while (0)
#else
#define KASSERT(cond, msg) ((void)0)
#endif

#endif
