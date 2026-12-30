// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * devtree.c - the logic program for the device tree helpers (devtree.h): it
 * runs them over a blob that the harness's devicetree.resource serves, so
 * test_devtree.py can judge their answers for every tree in tests/trees/.
 *
 *     LogicDevtree tree=<file> <step>...
 *
 * Steps that choose the node the later ones work on ("(null)" when there is none):
 *
 *     tree=<file>             the blob to serve; the root is chosen. Always the first step.
 *     open=<path>             DT_OpenKey()
 *     alias=<name>            CDT_FindKeyByAlias()
 *     phandle=<number>        CDT_FindKeyByPHandle()
 *     find=<name>             the first CDT_FindKeyByCompatible() a driver may take
 *     next=<name>             the one after the chosen node
 *     find-any=<name>         the same two whatever the node's status
 *     next-any=<name>
 *     parent                  DT_GetParent()
 *     child                   the first DT_GetChild()
 *
 * Steps that ask about it:
 *
 *     compatible=<name>       CDT_IsCompatible()
 *     entry=<index>           CDT_GetCompatible()
 *     available               CDT_IsAvailable()
 *     cell=<property>         CDT_GetPropULONG(), CELL_MISSING without it
 *     reference=<index>/<property>[/<cells>]
 *                             CDT_GetReference(); <cells> is the property with the number of arguments
 *     value=<property>        whether the property is there, its length and whether it has a value
 *     first                   the name of the first DT_GetProperty()
 *     reg=<index>             CDT_GetRegAddress()
 *     irq=<index>             CDT_GetInterrupt(), then CDT_GetGicNumber(): the GIC's number alone
 *     interrupt=<index>       CDT_GetInterrupt(), and CDT_GetGicNumber() of its answer
 *     pin=<devfn>,<pin>       CDT_GetPCIInterrupt() of the node, a host bridge, and the same
 *     bus=<high>,<low>,<length>  CDT_GetBusAddress() of an address on the node, a bus
 *     dma=<index>             CDT_GetDMARange(); bus is the DMA address of its start
 *     find-dma=<address>,<length>,<bits>  CDT_FindDMARange(), printed as for dma=
 *     pin-free=<number>       CDT_IsPinFree() of the node, a GPIO controller
 *     channel-free=<number>   CDT_IsDMAChannelFree() of the node, a DMA controller
 *     memory-region=<name>    CDT_GetMemoryRegion(), whatever the node
 *     region=<name>           CDT_GetEmu68Range(), whatever the node
 *     guest                   CDT_HasGuestRanges(), whatever the node
 *     resource                whether the fake exec's OpenResource() finds the served tree, and nothing else
 *     clock                   CDT_GetClock(), whatever the node
 *     debug-port              CDT_GetDebugPort() and CDT_GetDebugStringPort(), whatever the node
 *
 * Steps for a clock whose registers are a block of memory:
 *
 *     hpet=<capabilities>,<period>,<configuration>
 *                             makes the block an HPET with these registers, and the
 *                             chosen node's "reg" its address
 *     time=<high>,<low>,<advance>
 *                             get_time() of the clock the step clock found: its counter
 *                             starts at <high>:<low> and runs <advance> ticks with each
 *                             read of a word
 *     delay=<high>,<low>,<advance>,<us>
 *                             delay_us() on that clock, with the counter as for time=;
 *                             answers how many ticks it ran
 *
 * An answer of "nothing" prints as none.
 */

#define __NOLIBBASE__
#include <proto/devicetree.h>
#include <proto/exec.h>
#include <exec/libraries.h>

#include <stdio.h>
#include <string.h>

#include <byteorder.h>
#include <devtree.h>
#include <timing.h>

#include <emu68test/kv.h>
#include <emu68test/logic.h>

#include "counter.h"

#define FIRST_STEP "tree=" /* no other step can run without a tree */
#define CELL_MISSING 0xFFFFFFFFu /* CDT_GetPropULONG()'s default here */
#define CELL_TEXT sizeof(" 0x01234567") /* room for one cell of a specifier */
#define CELLS_SHOWN 4u /* no controller in the trees has a longer specifier */

#define PROPERTY_TEXT 64u /* room for the names in reference= */

#define HPET_WORDS 0x40u    /* the registers up to and with the counter, in words */
#define HPET_CAPABILITIES 0u /* the places of the registers, in words */
#define HPET_PERIOD 1u
#define HPET_CONFIGURATION 4u
#define HPET_COUNT 0x3Cu

/* What the steps work on. */
struct Tree
{
    struct Library *DeviceTreeBase; /* the served tree, NULL before tree= */
    APTR key;                       /* the chosen node */
    struct clock clock;             /* what the last step clock found */
};

/* The registers hpet= makes, and how their counter runs. */
static __le32 hpetRegisters[HPET_WORDS];
static u64 counter;         /* ticks */
static ULONG counterStep;   /* how many it runs with each read */
static ULONG counterReads;  /* since the last time= */

/**
 * counter_set() - Put a count into the counter's registers.
 * @count: the count, in ticks.
 */
static void counter_set(u64 count)
{
    counter = count;
    hpetRegisters[HPET_COUNT] = le32((u32)count);
    hpetRegisters[HPET_COUNT + 1] = le32((u32)(count >> 32));
}

/**
 * counter_read() - Read a word of the counter, which then runs on.
 * @address: the word.
 *
 * Return: the word, in the CPU's byte order.
 */
u32 counter_read(const volatile __le32 *address)
{
    const u32 word = le32(*address);

    counterReads++;
    counter_set(counter + counterStep);
    return word;
}

/**
 * print_answer() - Print a number a helper answered, or that it answered nothing.
 * @prefix: the step's prefix.
 * @name: the fact's name, from its dot.
 * @found: whether there was an answer.
 * @value: the answer.
 */
static void print_answer(const char *prefix, const char *name, BOOL found, ULONG value)
{
    char key[LOGIC_KEY_TEXT];

    logic_key(key, prefix, "%s", name);
    if (found)
        kv_hex(key, value);
    else
        kv_str(key, "none");
}

/**
 * print_wide() - Print a 64-bit number a helper answered, or that it answered nothing.
 * @prefix: the step's prefix.
 * @name: the fact's name, from its dot.
 * @found: whether there was an answer.
 * @value: the answer.
 */
static void print_wide(const char *prefix, const char *name, BOOL found, u64 value)
{
    char text[sizeof("0x0123456789abcdef")];

    snprintf(text, sizeof(text), "0x%08lx%08lx", (ULONG)(value >> 32), (ULONG)value);
    logic_print_text(prefix, name, found ? text : "none");
}

/**
 * print_specifier() - Print the cells after a phandle, or that there are none.
 * @prefix: the step's prefix.
 * @name: the fact's name, from its dot.
 * @at: the cells.
 * @count: how many.
 */
static void print_specifier(const char *prefix, const char *name, const __be32 *at, ULONG count)
{
    char text[CELLS_SHOWN * CELL_TEXT] = "none";

    for (ULONG i = 0; i < count && i < CELLS_SHOWN; i++)
        snprintf(text + i * (CELL_TEXT - 1), CELL_TEXT, " 0x%08lx", (ULONG)be32(at[i]));
    logic_print_text(prefix, name, text);
}

/**
 * print_window() - Print a DMA window, or that there is none.
 * @prefix: the step's prefix.
 * @found: whether there is one.
 * @window: the window.
 */
static void print_window(const char *prefix, BOOL found, const struct dt_dma_window *window)
{
    print_wide(prefix, ".bus", found, window->start + window->offset);
    print_answer(prefix, ".start", found, window->start);
    print_answer(prefix, ".end", found, window->end);
}

/**
 * print_interrupt() - Print a resolved interrupt, or that there is none.
 * @tree: the program's state.
 * @prefix: the step's prefix.
 * @found: whether it was resolved.
 * @interrupt: the interrupt.
 */
static void print_interrupt(struct Tree *tree, const char *prefix, BOOL found, const struct dt_interrupt *interrupt)
{
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;

    logic_print_text(prefix, ".controller", found ? (const char *)DT_GetKeyName(interrupt->controller) : "none");
    print_specifier(prefix, ".specifier", interrupt->specifier, found ? interrupt->cells : 0);

    s32 number = found ? CDT_GetGicNumber(DeviceTreeBase, interrupt) : -1;
    print_answer(prefix, ".gic", number >= 0, (ULONG)number);
}

/**
 * step_tree() - Serve a blob and choose its root.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the file.
 *
 * Return: FALSE for a file that is no tree.
 */
static BOOL step_tree(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;

    (void)prefix;
    tree->DeviceTreeBase = operands != NULL ? logic_devicetree_file(operands) : NULL;
    if (tree->DeviceTreeBase == NULL)
        return FALSE;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;
    tree->key = DT_OpenKey((CONST_STRPTR) "/");
    return TRUE;
}

/**
 * step_open() - Choose a node by its path.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the path.
 *
 * Return: FALSE without one.
 */
static BOOL step_open(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;

    (void)prefix;
    if (operands == NULL)
        return FALSE;
    tree->key = DT_OpenKey((CONST_STRPTR)operands);
    return TRUE;
}

/**
 * step_alias() - Choose the node an alias names.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the alias.
 *
 * Return: FALSE without one.
 */
static BOOL step_alias(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;

    (void)prefix;
    if (operands == NULL)
        return FALSE;
    tree->key = CDT_FindKeyByAlias(tree->DeviceTreeBase, (CONST_STRPTR)operands);
    return TRUE;
}

/**
 * step_phandle() - Choose the node with a phandle.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the phandle.
 *
 * Return: FALSE for operands that are not one number.
 */
static BOOL step_phandle(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    ULONG phandle;

    (void)prefix;
    if (!logic_numbers(operands, &phandle, 1))
        return FALSE;
    tree->key = CDT_FindKeyByPHandle(tree->DeviceTreeBase, phandle);
    return TRUE;
}

/**
 * choose_compatible() - Choose a node that is compatible with a name.
 * @tree: the program's state.
 * @name: the name, or NULL.
 * @onward: whether to go on behind the chosen node, or start at the root.
 * @status: which nodes to take.
 *
 * Return: FALSE without a name.
 */
static BOOL choose_compatible(struct Tree *tree, const char *name, BOOL onward, enum dt_status_test status)
{
    if (name == NULL)
        return FALSE;
    tree->key = CDT_FindKeyByCompatible(tree->DeviceTreeBase, onward ? tree->key : NULL, (CONST_STRPTR)name, status);
    return TRUE;
}

/**
 * step_find() - Choose the first node with a name that a driver may take.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the name.
 *
 * Return: FALSE without one.
 */
static BOOL step_find(void *context, const char *prefix, const char *operands)
{
    (void)prefix;
    return choose_compatible(context, operands, FALSE, DT_STATUS_OKAY);
}

/**
 * step_next() - Choose the next node with a name that a driver may take.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the name.
 *
 * Return: FALSE without one.
 */
static BOOL step_next(void *context, const char *prefix, const char *operands)
{
    (void)prefix;
    return choose_compatible(context, operands, TRUE, DT_STATUS_OKAY);
}

/**
 * step_find_any() - Choose the first node with a name, whatever its status.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the name.
 *
 * Return: FALSE without one.
 */
static BOOL step_find_any(void *context, const char *prefix, const char *operands)
{
    (void)prefix;
    return choose_compatible(context, operands, FALSE, DT_STATUS_ANY);
}

/**
 * step_next_any() - Choose the next node with a name, whatever its status.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the name.
 *
 * Return: FALSE without one.
 */
static BOOL step_next_any(void *context, const char *prefix, const char *operands)
{
    (void)prefix;
    return choose_compatible(context, operands, TRUE, DT_STATUS_ANY);
}

/**
 * step_parent() - Choose the node above.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: none.
 *
 * Return: FALSE for operands.
 */
static BOOL step_parent(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;

    (void)prefix;
    tree->key = DT_GetParent(tree->key);
    return operands == NULL;
}

/**
 * step_child() - Choose the first child.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: none.
 *
 * Return: FALSE for operands.
 */
static BOOL step_child(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;

    (void)prefix;
    tree->key = DT_GetChild(tree->key, NULL);
    return operands == NULL;
}

/**
 * step_compatible() - Ask whether the node is compatible with a name.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the name.
 *
 * Return: FALSE without one.
 */
static BOOL step_compatible(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;

    if (operands == NULL)
        return FALSE;
    logic_print_flag(prefix, ".compatible", CDT_IsCompatible(tree->DeviceTreeBase, tree->key, (CONST_STRPTR)operands));
    return TRUE;
}

/**
 * step_entry() - Print one of the names in the node's "compatible" list.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the index.
 *
 * Return: FALSE without one.
 */
static BOOL step_entry(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    ULONG index;

    if (!logic_numbers(operands, &index, 1))
        return FALSE;

    const char *name = (const char *)CDT_GetCompatible(tree->DeviceTreeBase, tree->key, index);

    printf("%s.entry=%s\n", prefix, name != NULL ? name : "(null)");
    return TRUE;
}

/**
 * step_available() - Ask whether a driver may take the node.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: none.
 *
 * Return: FALSE for operands.
 */
static BOOL step_available(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;

    logic_print_flag(prefix, ".available", CDT_IsAvailable(tree->DeviceTreeBase, tree->key));
    return operands == NULL;
}

/**
 * step_guest() - Ask whether the tree says that it follows the contract.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: none.
 *
 * Return: FALSE for operands.
 */
static BOOL step_guest(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;

    logic_print_flag(prefix, ".guest", CDT_HasGuestRanges(tree->DeviceTreeBase));
    return operands == NULL;
}

/**
 * step_resource() - Open devicetree.resource through the fake exec, and a resource that is not there.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: none.
 *
 * Return: FALSE for operands.
 */
static BOOL step_resource(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    struct ExecBase *SysBase = logic_exec();

    logic_print_flag(prefix, ".resource", OpenResource((CONST_STRPTR) "devicetree.resource") == tree->DeviceTreeBase &&
                                              OpenResource((CONST_STRPTR) "misc.resource") == NULL);
    return operands == NULL;
}

/**
 * step_clock() - Ask for the clock, and keep it for time=.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: none.
 *
 * Return: FALSE for operands.
 */
static BOOL step_clock(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;

    tree->clock = (struct clock){0};
    BOOL found = CDT_GetClock(tree->DeviceTreeBase, &tree->clock);
    logic_print_flag(prefix, ".untouched", tree->clock.count == NULL && tree->clock.scale == 0);
    print_answer(prefix, ".count", found, (ULONG)tree->clock.count);
    print_answer(prefix, ".scale", found, tree->clock.scale);
    logic_print_flag(prefix, ".hpet", tree->clock.count == &hpetRegisters[HPET_COUNT]);
    return operands == NULL;
}

/**
 * step_hpet() - Make the block of memory an HPET and put it where the node says.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the capabilities, the period and the configuration.
 *
 * Return: FALSE for operands that are not three numbers, or a node without "reg".
 */
static BOOL step_hpet(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;
    ULONG registers[3];

    (void)prefix;
    APTR reg = DT_FindProperty(tree->key, (CONST_STRPTR) "reg");
    if (!logic_numbers(operands, registers, LOGIC_COUNT_OF(registers)) || reg == NULL)
        return FALSE;
    hpetRegisters[HPET_CAPABILITIES] = le32(registers[0]);
    hpetRegisters[HPET_PERIOD] = le32(registers[1]);
    hpetRegisters[HPET_CONFIGURATION] = le32(registers[2]);
    /* The value is in the blob, which is the program's own */
    *(__be32 *)DT_GetPropValue(reg) = be32((u32)hpetRegisters);
    return TRUE;
}

/**
 * step_time() - Read the time while the counter runs.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the count, high and low half, and how many ticks it runs with each read.
 *
 * Return: FALSE for operands that are not three numbers, or a clock that is not the block of memory.
 */
static BOOL step_time(void *context, const char *prefix, const char *operands)
{
    const struct Tree *tree = context;
    ULONG count[3];

    if (!logic_numbers(operands, count, LOGIC_COUNT_OF(count)) || tree->clock.count != &hpetRegisters[HPET_COUNT])
        return FALSE;
    counter_set((u64)count[0] << 32 | count[1]);
    counterStep = count[2];
    counterReads = 0;
    print_answer(prefix, ".us", TRUE, get_time(&tree->clock));
    logic_print_number(prefix, ".reads", counterReads);
    return TRUE;
}

/**
 * step_delay() - Wait while the counter runs.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the count, high and low half, how many ticks it runs with each read, and the delay in us.
 *
 * Return: FALSE for operands that are not four numbers, or a clock that is not the block of memory.
 */
static BOOL step_delay(void *context, const char *prefix, const char *operands)
{
    const struct Tree *tree = context;
    ULONG values[4];

    if (!logic_numbers(operands, values, LOGIC_COUNT_OF(values)) || tree->clock.count != &hpetRegisters[HPET_COUNT])
        return FALSE;
    const u64 start = (u64)values[0] << 32 | values[1];
    counter_set(start);
    counterStep = values[2];
    delay_us(&tree->clock, values[3]);
    logic_print_number(prefix, ".ticks", (ULONG)(counter - start));
    return TRUE;
}

/**
 * step_debug_port() - Ask where the ports of Emu68's log are.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: none.
 *
 * Return: FALSE for operands.
 */
static BOOL step_debug_port(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;

    APTR strings = CDT_GetDebugStringPort(tree->DeviceTreeBase);

    print_answer(prefix, ".port", TRUE, (ULONG)CDT_GetDebugPort(tree->DeviceTreeBase));
    print_answer(prefix, ".strings", strings != NULL, (ULONG)strings);
    return operands == NULL;
}

/**
 * step_cell() - Ask for a property's first cell.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the property.
 *
 * Return: FALSE without one.
 */
static BOOL step_cell(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;

    if (operands == NULL)
        return FALSE;
    ULONG cell = CDT_GetPropULONG(tree->DeviceTreeBase, tree->key, operands, CELL_MISSING);
    print_answer(prefix, ".cell", TRUE, cell);
    return TRUE;
}

/**
 * step_value() - Look at a property as the resource shows it.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the property.
 *
 * Return: FALSE without one.
 */
static BOOL step_value(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;

    if (operands == NULL)
        return FALSE;
    APTR property = DT_FindProperty(tree->key, (CONST_STRPTR)operands);
    logic_print_flag(prefix, ".present", property != NULL);
    logic_print_number(prefix, ".length", DT_GetPropLen(property));
    logic_print_flag(prefix, ".valued", DT_GetPropValue(property) != NULL);
    return TRUE;
}

/**
 * step_first() - Name the node's first property.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: none.
 *
 * Return: FALSE for operands.
 */
static BOOL step_first(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;

    logic_print_text(prefix, ".first", (const char *)DT_GetPropName(DT_GetProperty(tree->key, NULL)));
    return operands == NULL;
}

/**
 * step_reg() - Ask for the 68k address of the node's registers.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: which "reg" record.
 *
 * Return: FALSE for operands that are not one number.
 */
static BOOL step_reg(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    ULONG index;

    if (!logic_numbers(operands, &index, 1))
        return FALSE;
    APTR address = CDT_GetRegAddress(tree->DeviceTreeBase, tree->key, index);
    print_answer(prefix, ".reg", address != NULL, (ULONG)address);
    return TRUE;
}

/**
 * step_irq() - Ask for the number the GIC has for the node's interrupt.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: which entry of "interrupts".
 *
 * Return: FALSE for operands that are not one number.
 */
static BOOL step_irq(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    ULONG index;

    if (!logic_numbers(operands, &index, 1))
        return FALSE;
    struct dt_interrupt interrupt;
    s32 number = -1;
    if (CDT_GetInterrupt(tree->DeviceTreeBase, tree->key, index, &interrupt))
        number = CDT_GetGicNumber(tree->DeviceTreeBase, &interrupt);
    print_answer(prefix, ".irq", number >= 0, (ULONG)number);
    return TRUE;
}

/**
 * step_interrupt() - Ask for the controller of the node's interrupt.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: which interrupt.
 *
 * Return: FALSE for operands that are not one number.
 */
static BOOL step_interrupt(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    struct dt_interrupt interrupt = {0};
    ULONG index;

    if (!logic_numbers(operands, &index, 1))
        return FALSE;
    BOOL found = CDT_GetInterrupt(tree->DeviceTreeBase, tree->key, index, &interrupt);
    print_interrupt(tree, prefix, found, &interrupt);
    return TRUE;
}

/**
 * step_pin() - Ask where an interrupt pin of the node, a PCI host bridge, goes.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the device and function on the root bus, and the pin.
 *
 * Return: FALSE for operands that are not two numbers.
 */
static BOOL step_pin(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    struct dt_interrupt interrupt = {0};
    ULONG wire[2];

    if (!logic_numbers(operands, wire, LOGIC_COUNT_OF(wire)))
        return FALSE;
    BOOL found = CDT_GetPCIInterrupt(tree->DeviceTreeBase, tree->key, wire[0], wire[1], &interrupt);
    print_interrupt(tree, prefix, found, &interrupt);
    return TRUE;
}

/**
 * step_bus() - Ask for the 68k address of a block on the node, a bus.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the block's address, high and low half, and its length.
 *
 * Return: FALSE for operands that are not three numbers.
 */
static BOOL step_bus(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    ULONG block[3];

    if (!logic_numbers(operands, block, LOGIC_COUNT_OF(block)))
        return FALSE;
    APTR address = CDT_GetBusAddress(tree->DeviceTreeBase, tree->key, (u64)block[0] << 32 | block[1], block[2]);
    print_answer(prefix, ".address", address != NULL, (ULONG)address);
    return TRUE;
}

/**
 * step_dma() - Ask for a window of memory that the node's device can access by DMA.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the number of the window.
 *
 * Return: FALSE for operands that are not one number.
 */
static BOOL step_dma(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    ULONG index;
    struct dt_dma_window window = {0};

    if (!logic_numbers(operands, &index, 1))
        return FALSE;
    BOOL found = CDT_GetDMARange(tree->DeviceTreeBase, tree->key, index, &window);
    print_window(prefix, found, &window);
    return TRUE;
}

/**
 * step_find_dma() - Ask for the DMA window with a block of memory.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the block's address and length, and the bits of the device's DMA addresses.
 *
 * Return: FALSE for operands that are not three numbers.
 */
static BOOL step_find_dma(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    ULONG block[3];
    struct dt_dma_window window = {0};

    if (!logic_numbers(operands, block, LOGIC_COUNT_OF(block)))
        return FALSE;
    BOOL found = CDT_FindDMARange(tree->DeviceTreeBase, tree->key, (const void *)block[0], block[1], block[2], &window);
    print_window(prefix, found, &window);
    return TRUE;
}

/**
 * step_reference() - Ask for an entry that refers to another node.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the entry's index, the property, and the name of the property with the number of arguments.
 *
 * Return: FALSE for other operands.
 */
static BOOL step_reference(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;
    struct dt_reference reference = {0};
    char text[PROPERTY_TEXT];
    ULONG index;

    if (operands == NULL || strlen(operands) >= sizeof(text))
        return FALSE;
    strcpy(text, operands);
    char *property = strchr(text, '/');
    if (property == NULL)
        return FALSE;
    *property++ = '\0';
    char *cells_name = strchr(property, '/');
    if (cells_name != NULL)
        *cells_name++ = '\0';
    if (!logic_numbers(text, &index, 1))
        return FALSE;

    BOOL found = CDT_GetReference(DeviceTreeBase, tree->key, property, cells_name, index, &reference);
    logic_print_text(prefix, ".key", found ? (const char *)DT_GetKeyName(reference.key) : "none");
    print_specifier(prefix, ".args", reference.args, reference.cells);
    return TRUE;
}

/**
 * step_pin_free() - Ask whether a driver may take a pin of the node, a GPIO controller.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the pin.
 *
 * Return: FALSE for operands that are not one number.
 */
static BOOL step_pin_free(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    ULONG pin;

    if (!logic_numbers(operands, &pin, 1))
        return FALSE;
    logic_print_flag(prefix, ".free", CDT_IsPinFree(tree->DeviceTreeBase, tree->key, pin));
    return TRUE;
}

/**
 * step_channel_free() - Ask whether a driver may take a channel of the node, a DMA controller.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the channel.
 *
 * Return: FALSE for operands that are not one number.
 */
static BOOL step_channel_free(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    ULONG channel;

    if (!logic_numbers(operands, &channel, 1))
        return FALSE;
    logic_print_flag(prefix, ".free", CDT_IsDMAChannelFree(tree->DeviceTreeBase, tree->key, channel));
    return TRUE;
}

/**
 * step_memory_region() - Ask for one of Emu68's memory regions, in either form of the tree.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: what the region is compatible with.
 *
 * Return: FALSE without it.
 */
static BOOL step_memory_region(void *context, const char *prefix, const char *operands)
{
    static const char *const caches[] = {
        [DT_CACHE_UNKNOWN] = "unknown", [DT_CACHE_WRITE_THROUGH] = "write-through", [DT_CACHE_UNCACHED] = "uncached"};
    struct Tree *tree = context;
    struct dt_memory_region region = {0};

    if (operands == NULL)
        return FALSE;
    BOOL found = CDT_GetMemoryRegion(tree->DeviceTreeBase, (CONST_STRPTR)operands, &region);
    print_answer(prefix, ".base", found, region.base);
    print_answer(prefix, ".size", found, region.size);
    logic_print_text(prefix, ".cache", found ? caches[region.cache] : "none");
    return TRUE;
}

/**
 * step_region() - Ask for one of Emu68's memory regions as a property of /emu68.
 * @context: the program's state.
 * @prefix: the step's prefix.
 * @operands: the region's name.
 *
 * Return: FALSE without one.
 */
static BOOL step_region(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    u32 base = 0;
    u32 size = 0;

    if (operands == NULL)
        return FALSE;
    BOOL found = CDT_GetEmu68Range(tree->DeviceTreeBase, (CONST_STRPTR)operands, &base, &size);
    print_answer(prefix, ".base", found, base);
    print_answer(prefix, ".size", found, size);
    return TRUE;
}

/**
 * print_state() - The state after a step: the chosen node's name.
 * @context: the program's state.
 * @prefix: the step's prefix.
 */
static void print_state(const void *context, const char *prefix)
{
    const struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;

    logic_print_text(prefix, ".node", (const char *)DT_GetKeyName(tree->key));
}

static const struct LogicStep steps[] = {
    {"tree", step_tree},
    {"open", step_open},
    {"alias", step_alias},
    {"phandle", step_phandle},
    {"find", step_find},
    {"next", step_next},
    {"find-any", step_find_any},
    {"next-any", step_next_any},
    {"parent", step_parent},
    {"child", step_child},
    {"compatible", step_compatible},
    {"entry", step_entry},
    {"available", step_available},
    {"cell", step_cell},
    {"value", step_value},
    {"first", step_first},
    {"reg", step_reg},
    {"irq", step_irq},
    {"interrupt", step_interrupt},
    {"pin", step_pin},
    {"bus", step_bus},
    {"dma", step_dma},
    {"find-dma", step_find_dma},
    {"reference", step_reference},
    {"pin-free", step_pin_free},
    {"channel-free", step_channel_free},
    {"memory-region", step_memory_region},
    {"region", step_region},
    {"guest", step_guest},
    {"resource", step_resource},
    {"clock", step_clock},
    {"debug-port", step_debug_port},
    {"hpet", step_hpet},
    {"time", step_time},
    {"delay", step_delay},
};

static const struct LogicProgram program = {"devtree", steps, LOGIC_COUNT_OF(steps), print_state};

/**
 * main() - Take the steps given.
 * @argc: the argument count.
 * @argv: the steps.
 *
 * Return: logic_main()'s; KV_RC_ENVIRONMENT when the first step does not give a tree.
 */
int main(int argc, char **argv)
{
    static struct Tree tree;

    if (argc < 2 || strncmp(argv[1], FIRST_STEP, sizeof(FIRST_STEP) - 1) != 0)
    {
        kv_begin(program.command);
        kv_environment("the first step has to be " FIRST_STEP "<file>");
        return kv_end(KV_RC_ENVIRONMENT);
    }
    return logic_main(&program, &tree, argc, argv);
}
