// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * debugline.c - the logic program for text in Emu68's log (debugline.h): it prints through debug.c and
 * through kv.c's echo, and shows what arrives at the ports, so test_debugline.py can judge it.
 *
 *     LogicDebugLine <step>...
 *
 * Steps that say what the prints find. At the start there is no resource, and all RAM is the Amiga's:
 *
 *     tree=<file>        the blob that devicetree.resource serves
 *     ram=pi|amiga       whose RAM the stack is in
 *
 * Steps that print, each with the writes it made:
 *
 *     print=<length>     PrintPistorm() of a text of that many characters
 *     nul                PrintPistorm() of "ab", a NUL and "cd"
 *     twice              PrintPistorm() of "first", then of "second"
 *     log=<length>       kv_debug_log() with "word" as the command line, then kv_note() of a text of that
 *                        many characters, echoed to the log
 *
 *     strings            how many strings arrived
 *     string.N           the length of each
 *     bytes              how many single bytes arrived
 *     port               the port that took the last write
 *     text               all of it in the order it arrived, a newline as \n and a NUL as \0
 */

#include "debugport.h"

#include <stdio.h>
#include <string.h>

#include <emu68test/kv.h>
#include <emu68test/logic.h>

#define TEXT_MOST 400u     /* the longest text a step prints */
#define RECORDED_MOST 600u /* the characters recorded in one step */
#define STRINGS_MOST 16u   /* the strings recorded in one step */
#define ALPHABET 26u       /* a text repeats the letters */

ULONG piRamStart = 0xFFFFFFFF; /* no RAM is the Raspberry Pi's */

static APTR resource; /* the tree served, or NULL */

/* What arrived at the ports since the last record_clear(). */
static struct
{
    char text[RECORDED_MOST];      /* all characters, in their order */
    ULONG length;                  /* how many */
    ULONG stringLengths[STRINGS_MOST];
    ULONG strings;                 /* how many strings */
    ULONG bytes;                   /* how many single bytes */
    ULONG port;                    /* the address of the last write */
} record;

/**
 * record_clear() - Forget what arrived.
 */
static void record_clear(void)
{
    memset(&record, 0, sizeof(record));
}

/**
 * record_character() - Keep one character that arrived.
 * @character: the character.
 */
static void record_character(char character)
{
    if (record.length < sizeof(record.text))
        record.text[record.length++] = character;
}

/**
 * port_byte() - Take a write to the debug port.
 * @port: its address.
 * @data: the byte.
 */
void port_byte(const volatile UBYTE *port, UBYTE data)
{
    record.port = (ULONG)port;
    record.bytes++;
    record_character((char)data);
}

/**
 * port_string() - Take a write to the string port, and read the string as Emu68 does.
 * @port: its address.
 * @text: the string.
 */
void port_string(const volatile ULONG *port, const char *text)
{
    record.port = (ULONG)port;
    if (record.strings < STRINGS_MOST)
        record.stringLengths[record.strings] = strlen(text);
    record.strings++;
    while (*text != '\0')
        record_character(*text++);
}

/**
 * port_resource() - Find devicetree.resource.
 *
 * Return: the tree served, or NULL.
 */
APTR port_resource(void)
{
    return resource;
}

/**
 * print_record() - Print what arrived.
 * @prefix: the step's prefix.
 */
static void print_record(const char *prefix)
{
    char shown[2 * RECORDED_MOST + 1];
    ULONG used = 0;

    for (ULONG index = 0; index < record.length; index++)
    {
        const char character = record.text[index];

        if (character == '\n' || character == '\0')
            shown[used++] = '\\';
        shown[used++] = character == '\n' ? 'n' : character == '\0' ? '0' : character;
    }
    shown[used] = '\0';

    logic_print_number(prefix, ".strings", record.strings);
    for (ULONG index = 0; index < record.strings && index < STRINGS_MOST; index++)
    {
        char name[LOGIC_KEY_TEXT];

        snprintf(name, sizeof(name), ".string.%lu", (unsigned long)index);
        logic_print_number(prefix, name, record.stringLengths[index]);
    }
    logic_print_number(prefix, ".bytes", record.bytes);
    logic_print_number(prefix, ".port", record.port);

    /* a line of the grammar has less room than the longest text, so it goes out in rows */
    ULONG row = 0;
    for (ULONG start = 0; start < used; start += TEXT_MOST, row++)
    {
        char part[TEXT_MOST + 1];
        char name[LOGIC_KEY_TEXT];

        snprintf(part, sizeof(part), "%.*s", (int)TEXT_MOST, shown + start);
        snprintf(name, sizeof(name), ".text.%lu", (unsigned long)row);
        logic_print_text(prefix, name, part);
    }
}

/**
 * make_text() - Make a text of the letters a to z, over and over.
 * @text: room for TEXT_MOST characters and a NUL.
 * @operands: its length as text.
 *
 * Return: FALSE for no number or one above TEXT_MOST.
 */
static BOOL make_text(char *text, const char *operands)
{
    ULONG length;

    if (!logic_numbers(operands, &length, 1) || length > TEXT_MOST)
        return FALSE;
    for (ULONG index = 0; index < length; index++)
        text[index] = (char)('a' + index % ALPHABET);
    text[length] = '\0';
    return TRUE;
}

/**
 * step_tree() - Serve a tree.
 * @context: unused.
 * @prefix: the step's prefix.
 * @operands: the blob's file.
 *
 * Return: FALSE if it cannot be read.
 */
static BOOL step_tree(void *context, const char *prefix, const char *operands)
{
    (void)context;
    (void)prefix;
    if (operands != NULL)
        resource = logic_devicetree_file(operands);
    return resource != NULL;
}

/**
 * step_ram() - Say whose RAM the stack is in.
 * @context: unused.
 * @prefix: the step's prefix.
 * @operands: pi or amiga.
 *
 * Return: FALSE for another word.
 */
static BOOL step_ram(void *context, const char *prefix, const char *operands)
{
    (void)context;
    (void)prefix;
    if (operands == NULL)
        return FALSE;
    const BOOL pi = strcmp(operands, "pi") == 0;
    piRamStart = pi ? 0 : 0xFFFFFFFF;
    return pi || strcmp(operands, "amiga") == 0;
}

/**
 * step_print() - Print a text as a driver does.
 * @context: unused.
 * @prefix: the step's prefix.
 * @operands: its length.
 *
 * Return: FALSE for a length it does not take.
 */
static BOOL step_print(void *context, const char *prefix, const char *operands)
{
    char text[TEXT_MOST + 1];

    (void)context;
    if (!make_text(text, operands))
        return FALSE;
    record_clear();
    PrintPistorm("%s", text);
    print_record(prefix);
    return TRUE;
}

/**
 * step_nul() - Print a text with a NUL in it.
 * @context: unused.
 * @prefix: the step's prefix.
 * @operands: none.
 *
 * Return: FALSE for operands.
 */
static BOOL step_nul(void *context, const char *prefix, const char *operands)
{
    (void)context;
    record_clear();
    PrintPistorm("ab%ccd", 0);
    print_record(prefix);
    return operands == NULL;
}

/**
 * step_twice() - Print two texts.
 * @context: unused.
 * @prefix: the step's prefix.
 * @operands: none.
 *
 * Return: FALSE for operands.
 */
static BOOL step_twice(void *context, const char *prefix, const char *operands)
{
    (void)context;
    record_clear();
    PrintPistorm("first");
    PrintPistorm("second");
    print_record(prefix);
    return operands == NULL;
}

/**
 * step_log() - Echo a line to the log as a test program on an Amiga does.
 * @context: unused.
 * @prefix: the step's prefix.
 * @operands: the length of the line.
 *
 * Return: FALSE for a length it does not take.
 */
static BOOL step_log(void *context, const char *prefix, const char *operands)
{
    char text[TEXT_MOST + 1];

    (void)context;
    if (!make_text(text, operands))
        return FALSE;
    record_clear();
    kv_debug_log("Tool", "word", TRUE);
    kv_note("%s", text);

    /* The results must not be echoed too, and turning the echo off prints a line of its own */
    const ULONG strings = record.strings;
    const ULONG bytes = record.bytes;
    const ULONG length = record.length;
    kv_debug_log("Tool", "word", FALSE);
    record.strings = strings;
    record.bytes = bytes;
    record.length = length;
    print_record(prefix);
    return TRUE;
}

/**
 * print_state() - Print nothing: each step shows its own writes.
 * @context: unused.
 * @prefix: the step's prefix.
 */
static void print_state(const void *context, const char *prefix)
{
    (void)context;
    (void)prefix;
}

static const struct LogicStep steps[] = {
    {"tree", step_tree}, {"ram", step_ram},     {"print", step_print},
    {"nul", step_nul},   {"twice", step_twice}, {"log", step_log},
};

static const struct LogicProgram program = {"debugline", steps, LOGIC_COUNT_OF(steps), print_state};

/**
 * main() - Make each step given.
 * @argc: the argument count.
 * @argv: the steps.
 *
 * Return: logic_main()'s.
 */
int main(int argc, char **argv)
{
    return logic_main(&program, NULL, argc, argv);
}
