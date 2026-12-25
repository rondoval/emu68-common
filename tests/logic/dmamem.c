// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * dmamem.c - the logic program for what a device reaches of the RAM (dma_mem.h).
 *
 *     LogicDmaMem <step>...
 *
 *     tree=<file>                the blob to serve
 *     ram=<start>,<end>          one more block of Fast RAM in Exec's list; no memory is behind it
 *     init                       dma_mem_init()
 *     find=<path>,<bits>         dma_mem_find_window() for the node, whose device has addresses of 32 or
 *                                64 bits; prints the window found, which limit= can go on with
 *     window=<start>,<end>,<high>,<low>
 *                                a window as pcie.library would give it: its bounds and its offset
 *     limit=<bits>               dma_mem_limit() to the last window
 *     reachable=<addr>,<length>  dma_addr_reachable()
 *
 * After each step: the blocks of RAM as ram.N.start and ram.N.end.
 */

#define __NOLIBBASE__
#include <proto/devicetree.h>
#include <proto/exec.h>
#include <exec/execbase.h>
#include <exec/memory.h>

#include <stdlib.h>
#include <string.h>

#include <devtree.h>
#include <dma_mem.h>

#include <emu68test/kv.h>
#include <emu68test/logic.h>

#define PATH_TEXT 100u
#define WINDOW_NUMBERS 4u /* start, end and the halves of the offset */
#define RAM_NUMBERS 2u    /* start and end, or address and length */
#define BITS_NARROW 32u
#define BITS_WIDE 64u

/* What the steps work on. */
struct Memory
{
    struct Library *DeviceTreeBase;
    struct MemHeader blocks[DMA_MEM_MAX_REGIONS];
    ULONG blockCount;
    struct dma_mem_ctx ctx;
    struct dt_dma_window window;
};

/**
 * highest_address() - Read a device's address width.
 * @text: 32 or 64.
 * @highest: set to its highest bus address.
 *
 * Return: FALSE for another text.
 */
static BOOL highest_address(const char *text, bus_addr_t *highest)
{
    ULONG bits;

    if (!logic_numbers(text, &bits, 1) || (bits != BITS_NARROW && bits != BITS_WIDE))
        return FALSE;
    *highest = bits == BITS_NARROW ? DMA_BUS_32BIT : DMA_BUS_64BIT;
    return TRUE;
}

/**
 * step_tree() - Serve a blob.
 * @context: the program's state.
 * @prefix: unused.
 * @operands: the file.
 *
 * Return: FALSE for a file that is no tree.
 */
static BOOL step_tree(void *context, const char *prefix, const char *operands)
{
    struct Memory *memory = context;

    (void)prefix;
    if (operands != NULL)
        memory->DeviceTreeBase = logic_devicetree_file(operands);
    return memory->DeviceTreeBase != NULL;
}

/**
 * step_ram() - Add a block of Fast RAM.
 * @context: the program's state.
 * @prefix: unused.
 * @operands: its start and its end, exclusive.
 *
 * Return: FALSE for operands it does not understand.
 */
static BOOL step_ram(void *context, const char *prefix, const char *operands)
{
    struct Memory *memory = context;
    ULONG numbers[RAM_NUMBERS];

    (void)prefix;
    if (!logic_numbers(operands, numbers, RAM_NUMBERS) || memory->blockCount == DMA_MEM_MAX_REGIONS)
        return FALSE;
    struct MemHeader *block = &memory->blocks[memory->blockCount++];
    struct List *list = &logic_exec()->MemList;
    block->mh_Attributes = MEMF_FAST | MEMF_PUBLIC;
    block->mh_Lower = (APTR)numbers[0];
    block->mh_Upper = (APTR)numbers[1];
    block->mh_Node.ln_Succ = (struct Node *)&list->lh_Tail;
    block->mh_Node.ln_Pred = list->lh_TailPred;
    list->lh_TailPred->ln_Succ = &block->mh_Node;
    list->lh_TailPred = &block->mh_Node;
    return TRUE;
}

/**
 * step_init() - dma_mem_init().
 * @context: the program's state.
 * @prefix: unused.
 * @operands: none.
 *
 * Return: FALSE for operands.
 */
static BOOL step_init(void *context, const char *prefix, const char *operands)
{
    struct Memory *memory = context;

    (void)prefix;
    dma_mem_init(&memory->ctx, logic_exec());
    return operands == NULL;
}

/**
 * step_find() - dma_mem_find_window(), and the window it found.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the node's path and the device's address width.
 *
 * Return: FALSE for operands it does not understand, or without a tree.
 */
static BOOL step_find(void *context, const char *prefix, const char *operands)
{
    struct Memory *memory = context;
    APTR DeviceTreeBase = memory->DeviceTreeBase;
    const char *comma = operands != NULL ? strchr(operands, ',') : NULL;
    char path[PATH_TEXT];
    bus_addr_t highest;

    if (DeviceTreeBase == NULL || comma == NULL || (size_t)(comma - operands) >= sizeof(path) ||
        !highest_address(comma + 1, &highest))
        return FALSE;
    memcpy(path, operands, (size_t)(comma - operands));
    path[comma - operands] = '\0';
    APTR key = DT_OpenKey((CONST_STRPTR)path);
    if (key == NULL)
        return FALSE;
    const BOOL found = dma_mem_find_window(&memory->ctx, DeviceTreeBase, key, highest, &memory->window);
    DT_CloseKey(key);

    char name[LOGIC_KEY_TEXT];
    logic_print_flag(prefix, ".found", found);
    if (!found)
        return TRUE;
    logic_key(name, prefix, ".window.start");
    kv_hex(name, memory->window.start);
    logic_key(name, prefix, ".window.end");
    kv_hex(name, memory->window.end);
    logic_key(name, prefix, ".offset.high");
    kv_hex(name, (ULONG)(memory->window.offset >> 32));
    logic_key(name, prefix, ".offset.low");
    kv_hex(name, (ULONG)memory->window.offset);
    return TRUE;
}

/**
 * step_window() - Take a window that no tree describes.
 * @context: the program's state.
 * @prefix: unused.
 * @operands: its start, its end, the high and the low half of its offset.
 *
 * Return: FALSE for operands it does not understand.
 */
static BOOL step_window(void *context, const char *prefix, const char *operands)
{
    struct Memory *memory = context;
    ULONG numbers[WINDOW_NUMBERS];

    (void)prefix;
    if (!logic_numbers(operands, numbers, WINDOW_NUMBERS))
        return FALSE;
    memory->window = (struct dt_dma_window){numbers[0], numbers[1], ((bus_addr_t)numbers[2] << 32) | numbers[3]};
    return TRUE;
}

/**
 * step_limit() - dma_mem_limit() to the last window.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the device's address width.
 *
 * Return: FALSE for operands it does not understand.
 */
static BOOL step_limit(void *context, const char *prefix, const char *operands)
{
    struct Memory *memory = context;
    bus_addr_t highest;

    if (!highest_address(operands, &highest))
        return FALSE;
    logic_print_flag(prefix, ".left", dma_mem_limit(&memory->ctx, &memory->window, highest));
    return TRUE;
}

/**
 * step_reachable() - dma_addr_reachable().
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the buffer's address and length.
 *
 * Return: FALSE for operands it does not understand.
 */
static BOOL step_reachable(void *context, const char *prefix, const char *operands)
{
    struct Memory *memory = context;
    ULONG numbers[RAM_NUMBERS];

    if (!logic_numbers(operands, numbers, RAM_NUMBERS))
        return FALSE;
    logic_print_flag(prefix, ".reachable", dma_addr_reachable(&memory->ctx, (APTR)numbers[0], numbers[1]));
    return TRUE;
}

/**
 * print_state() - After each step: the blocks of RAM.
 * @context: the program's state.
 * @prefix: the step's prefix.
 */
static void print_state(const void *context, const char *prefix)
{
    const struct Memory *memory = context;
    char key[LOGIC_KEY_TEXT];

    logic_print_number(prefix, ".blocks", memory->ctx.count);
    for (u32 i = 0; i < memory->ctx.count; i++)
    {
        logic_key(key, prefix, ".ram.%lu.start", (unsigned long)i);
        kv_hex(key, memory->ctx.regions[i].start);
        logic_key(key, prefix, ".ram.%lu.end", (unsigned long)i);
        kv_hex(key, memory->ctx.regions[i].end);
    }
}

static const struct LogicStep steps[] = {
    {"tree", step_tree},     {"ram", step_ram},     {"init", step_init},           {"find", step_find},
    {"window", step_window}, {"limit", step_limit}, {"reachable", step_reachable},
};

static const struct LogicProgram program = {"dmamem", steps, LOGIC_COUNT_OF(steps), print_state};

/**
 * main() - Make each step, from an Exec whose memory list is empty.
 * @argc: the argument count.
 * @argv: the steps.
 *
 * Return: logic_main()'s.
 */
int main(int argc, char **argv)
{
    static struct Memory memory;
    struct List *list = &logic_exec()->MemList;

    list->lh_Head = (struct Node *)&list->lh_Tail;
    list->lh_Tail = NULL;
    list->lh_TailPred = (struct Node *)&list->lh_Head;
    return logic_main(&program, &memory, argc, argv);
}
