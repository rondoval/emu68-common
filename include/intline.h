// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
#ifndef _INTLINE_H
#define _INTLINE_H

/*
 * intline.h - an interrupt line for a driver, on whichever library this Emu68 serves it with.
 *
 * Two libraries hang an Exec interrupt server on a hardware interrupt under Emu68:
 *
 *     interrupt.library 2   every interrupt controller of the board: the GIC, the RP1 of a
 *                           Pi 5, whatever gets a module. Several servers can share a line.
 *                           Only an Emu68 that embeds the library has it.
 *     gic400.library        the GIC alone, one server on a line. Every Emu68 for a Pi 4, CM4
 *                           or Pi 5 has it; where interrupt.library is embedded it is a name
 *                           that forwards there.
 *
 * A driver uses the first where there is one and the second otherwise. The two differ in three
 * calls (resolve, add, remove), and the functions here make each of them on the right library:
 *
 *     struct int_service service;
 *     struct dt_interrupt interrupt;
 *     struct int_line line;
 *
 *     if (int_service_open(SysBase, &service) &&
 *         DT_ResolveInterrupt(DeviceTreeBase, node, 0, &interrupt) &&
 *         int_line_resolve(&service, DeviceTreeBase, &interrupt, &line) == INTERR_OK &&
 *         int_line_add_server(&service, &line, &server) == INTERR_OK)
 *     {
 *         ...
 *         int_line_rem_server(&service, &line, &server);
 *     }
 *     int_service_close(SysBase, &service);
 *
 * Every result is one of interrupt.library's INTERR_ codes: gic400.library's own codes have the
 * same values and meanings.
 *
 * This is a header and no part of the common library, because emu68-common is built before the
 * two libraries. A program that includes it links their header targets itself
 * (InterruptLibrary::interrupt_headers and GIC400::gic400_headers).
 */

#include <exec/execbase.h>
#include <exec/interrupts.h>
#include <exec/libraries.h>
#include <libraries/interrupt.h>

#include <byteorder.h>
#include <devtree.h>
#include <types.h>

#ifdef __INTELLISENSE__
#include <clib/exec_protos.h>
#include <clib/gic400_protos.h>
#include <clib/interrupt_protos.h>
#else
#include <proto/exec.h>
#include <proto/gic400.h>
#include <proto/interrupt.h>
#endif

/*
 * The library calls below must reach SysBase and the bases of their own struct int_service,
 * whatever names the including file has chosen for its own calls. A file that chooses names
 * (EXEC_BASE_NAME and the like) does so before it includes this header, as before any proto
 * header.
 */
#pragma push_macro("EXEC_BASE_NAME")
#pragma push_macro("INTERRUPT_BASE_NAME")
#pragma push_macro("GIC400_BASE_NAME")
#undef EXEC_BASE_NAME
#undef INTERRUPT_BASE_NAME
#undef GIC400_BASE_NAME
#define EXEC_BASE_NAME SysBase
#define INTERRUPT_BASE_NAME service->interruptBase
#define GIC400_BASE_NAME service->gic400Base

#define INT_GIC400_NAME "gic400.library"
#define INT_GIC400_PRIORITY 0u /* the GIC priority of a line added through gic400.library: the highest, which every driver of this stack asked for */

/* int_line.number of a line that could not be resolved. No library has a line with this number */
#define INT_LINE_NONE 0xFFFFFFFFUL

/*
 * The third cell of a GIC's interrupt specifier says how the line rings ("trigger"). The
 * values are those of the device tree bindings; a GIC takes only the two below for a
 * peripheral's interrupt.
 */
#define INT_GIC_CELL_TRIGGER 2u
#define INT_GIC_TRIGGER_MASK 0xFu
#define INT_GIC_TRIGGER_EDGE_RISING 1u
#define INT_GIC_TRIGGER_LEVEL_HIGH 4u

/**
 * struct int_service - the library that serves this machine's interrupts.
 * @interruptBase: interrupt.library, version 2 or later; NULL on an Emu68 without it.
 * @gic400Base: gic400.library; opened only when there is no interrupt.library.
 *
 * At most one of the two is set. Both are NULL before int_service_open() and after it failed.
 */
struct int_service
{
	struct Library *interruptBase;
	struct Library *gic400Base;
};

/**
 * struct int_line - an interrupt line, as the library of a struct int_service names it.
 * @number: the line's number there, or INT_LINE_NONE. A line of the GIC has the same number in
 *          both libraries; any other number is decided at run time and means nothing elsewhere.
 * @flags: interrupt.library's INTF_ flags: how the line rings, as the device tree states it.
 *         A driver whose server may answer wrongly adds INTF_UNCHECKED before it adds the server.
 */
struct int_line
{
	ULONG number;
	ULONG flags;
};

/**
 * int_service_open() - Open the library that serves interrupts.
 * @SysBase: exec.library.
 * @service: receives the library's base.
 *
 * Return: TRUE; FALSE if this Emu68 has neither library. Then no line can be resolved.
 */
static inline BOOL int_service_open(struct ExecBase *SysBase, struct int_service *service)
{
	service->gic400Base = NULL;
	service->interruptBase = OpenLibrary((CONST_STRPTR)INTERRUPTNAME, INTERRUPT_VERSION);
	if (service->interruptBase == NULL)
		service->gic400Base = OpenLibrary((CONST_STRPTR)INT_GIC400_NAME, 0);
	return service->interruptBase != NULL || service->gic400Base != NULL;
}

/**
 * int_service_close() - Close the library again.
 * @SysBase: exec.library.
 * @service: the service. It may be one that int_service_open() could not open.
 *
 * The caller removes its servers first.
 */
static inline void int_service_close(struct ExecBase *SysBase, struct int_service *service)
{
	if (service->interruptBase != NULL)
		CloseLibrary(service->interruptBase);
	if (service->gic400Base != NULL)
		CloseLibrary(service->gic400Base);
	service->interruptBase = NULL;
	service->gic400Base = NULL;
}

/**
 * int_line_resolve() - Find the line of an interrupt of the device tree.
 * @service: the service.
 * @DeviceTreeBase: devicetree.resource, opened by the caller.
 * @interrupt: the interrupt, from DT_ResolveInterrupt() or DT_ResolvePciInterrupt().
 * @line: receives the line. Its number is INT_LINE_NONE if the call fails.
 *
 * With gic400.library only an interrupt of the GIC has a line.
 *
 * Return: INTERR_OK; INTERR_NOT_READY if the service is not open; INTERR_NO_CONTROLLER if no
 * library here serves the interrupt's controller; or what ResolveInterrupt() answered.
 */
static inline LONG int_line_resolve(const struct int_service *service, APTR DeviceTreeBase,
									const struct dt_interrupt *interrupt, struct int_line *line)
{
	line->number = INT_LINE_NONE;
	line->flags = 0;

	if (service->interruptBase != NULL)
	{
		struct InterruptRoute route;
		/* The cells of a device tree are big-endian, which is what the 68k reads */
		const LONG error =
			ResolveInterrupt(interrupt->controller, (CONST ULONG *)interrupt->specifier, interrupt->cells, &route);

		if (error != INTERR_OK)
			return error;
		line->number = route.ir_Number;
		line->flags = route.ir_Flags;
		return INTERR_OK;
	}
	if (service->gic400Base == NULL)
		return INTERR_NOT_READY;

	const s32 number = DT_GetGicNumber(DeviceTreeBase, interrupt);
	if (number < 0)
		return INTERR_NO_CONTROLLER;
	line->number = (ULONG)number;
	if (interrupt->cells > INT_GIC_CELL_TRIGGER &&
		(be32(interrupt->specifier[INT_GIC_CELL_TRIGGER]) & INT_GIC_TRIGGER_MASK) == INT_GIC_TRIGGER_EDGE_RISING)
		line->flags = INTF_EDGE;
	return INTERR_OK;
}

/**
 * int_line_add_server() - Add an interrupt server to a line.
 * @service: the service.
 * @line: the line, from int_line_resolve().
 * @server: the server, an Exec interrupt server: it answers with the Z flag clear when the
 *          interrupt was its device's. It must stay valid until int_line_rem_server().
 *
 * The first server of a line enables the line. With interrupt.library a line takes several
 * servers, and each is called when the line rings; gic400.library takes one.
 *
 * Return: INTERR_OK; INTERR_BAD_NUMBER for a line that was not resolved; INTERR_REGISTERED if
 * the line has a server and the library is gic400.library; or what the library answered.
 */
static inline LONG int_line_add_server(const struct int_service *service, const struct int_line *line,
									   struct Interrupt *server)
{
	if (line->number == INT_LINE_NONE)
		return INTERR_BAD_NUMBER;
	if (service->interruptBase != NULL)
		return AddInterruptServer(line->number, line->flags, server);
	if (service->gic400Base != NULL)
		return AddIntServerEx(line->number, INT_GIC400_PRIORITY, (line->flags & INTF_EDGE) != 0, server);
	return INTERR_NOT_READY;
}

/**
 * int_line_rem_server() - Remove an interrupt server from its line.
 * @service: the service.
 * @line: the line.
 * @server: the server, as it was added.
 *
 * The last server that leaves disables the line. Nothing happens for a line that was not
 * resolved.
 */
static inline void int_line_rem_server(const struct int_service *service, const struct int_line *line,
									   struct Interrupt *server)
{
	if (line->number == INT_LINE_NONE)
		return;
	if (service->interruptBase != NULL)
		RemInterruptServer(line->number, server);
	else if (service->gic400Base != NULL)
		RemIntServerEx(line->number, server);
}

#pragma pop_macro("GIC400_BASE_NAME")
#pragma pop_macro("INTERRUPT_BASE_NAME")
#pragma pop_macro("EXEC_BASE_NAME")

#endif /* _INTLINE_H */
