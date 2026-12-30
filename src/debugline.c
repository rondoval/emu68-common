// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * debugline - text for Emu68's log, written as whole strings (debugline.h).
 */

#include <debugline.h>
#include <devtree.h>

/*
 * The accesses that a test replaces (tests/logic/debugport.h), because under vamos nothing answers at the
 * ports and all RAM is below the limit.
 */
#ifndef DEBUG_LINE_WRITE_BYTE
#define DEBUG_LINE_WRITE_BYTE(port, data) (*(port) = (data))
#define DEBUG_LINE_WRITE_STRING(port, text) (*(port) = (ULONG)(text))
/* The end of the 24-bit address space, which is the Amiga's bus. All RAM above it is the Raspberry Pi's. */
#define DEBUG_LINE_PI_RAM_START 0x01000000u
#endif

/**
 * debug_line_begin() - Prepare an empty line and find the port that takes it.
 * @line: the line.
 * @DeviceTreeBase: devicetree.resource, or NULL.
 */
void debug_line_begin(struct debug_line *line, APTR DeviceTreeBase)
{
	line->length = 0;
	line->byte_port = NULL;
	line->string_port = NULL;
	if ((ULONG)line >= DEBUG_LINE_PI_RAM_START)
		line->string_port = CDT_GetDebugStringPort(DeviceTreeBase);
	if (line->string_port == NULL)
		line->byte_port = CDT_GetDebugPort(DeviceTreeBase);
}

/**
 * debug_line_flush() - Write the collected text to the string port.
 * @line: the line, with at least one character. It is empty afterwards.
 */
static void debug_line_flush(struct debug_line *line)
{
	line->text[line->length] = '\0';
	/* Emu68 reads the text during the write. The compiler does not know that, so the first barrier makes it
	 * store the text before the write, and the second one keeps the next piece behind it. */
	asm volatile("" : : "r"(line->text) : "memory");
	DEBUG_LINE_WRITE_STRING(line->string_port, line->text);
	asm volatile("" : : "r"(line->text) : "memory");
	line->length = 0;
}

/**
 * debug_line_putch() - Add one character.
 * @data: the character. A NUL would end the string, so the string port does not get it.
 * @line: the struct debug_line.
 */
void debug_line_putch(UBYTE data, APTR line)
{
	struct debug_line *into = line;

	if (into->string_port == NULL)
	{
		DEBUG_LINE_WRITE_BYTE(into->byte_port, data);
		return;
	}
	if (data == '\0')
		return;
	into->text[into->length++] = (char)data;
	if (into->length == DEBUG_LINE_BYTES - 1)
		debug_line_flush(into);
}

/**
 * debug_line_puts() - Add a text.
 * @line: the line.
 * @text: the text.
 */
void debug_line_puts(struct debug_line *line, const char *text)
{
	while (*text != '\0')
		debug_line_putch((UBYTE)*text++, line);
}

/**
 * debug_line_end() - Write what is left of the line.
 * @line: the line. It is empty afterwards and can take more text.
 */
void debug_line_end(struct debug_line *line)
{
	if (line->length != 0)
		debug_line_flush(line);
}
