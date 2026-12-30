// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * dtcalls.c - the logic program for the calls of devicetree.resource 2.0, as the harness's fake
 * resource answers them (testing/src/fakedtcalls.c). It calls them as a driver does, through
 * proto/devicetree.h, so test_dtcalls.py also sees that each argument is in the right register.
 *
 *     LogicDtCalls [version=1] tree=<file> <step>...
 *
 *     version=<number>        which version of the resource to serve; before tree=
 *     tree=<file>             the blob to serve; its root is the chosen node
 *
 * Steps that choose a node ("(null)" when there is none):
 *
 *     open=<path>             DT_OpenKey()
 *     find=<name>             the first DT_FindKeyByCompatible()
 *     next=<name>             the one after the chosen node
 *     phandle=<number>        DT_FindKeyByPHandle()
 *     alias=<name>            DT_FindKeyByAlias()
 *
 * Steps that ask about it. error is the call's DTERR_ code:
 *
 *     compatible=<name>       DT_IsCompatible()
 *     available               DT_IsAvailable()
 *     reg=<index>             DT_GetRegAddress()
 *     bus=<high>,<low>,<length>  DT_GetBusAddress()
 *     dma=<index>             DT_GetDMARange(); bus is the DMA address of its start
 *     interrupt=<index>       DT_GetInterrupt()
 *     pin=<devfn>,<pin>       DT_GetPCIInterrupt()
 *     find-dma=<address>,<length>,<bits>  DT_FindDMARange()
 *     gpio=<index>            DT_GetReference() of an entry of "gpios"
 *     cell=<property>         DT_GetPropULONG(), CELL_MISSING without it
 *     pin-free=<number>       DT_IsPinFree() of the node, a GPIO controller
 */

#define __NOLIBBASE__
#include <proto/devicetree.h>
#include <exec/libraries.h>

#include <stdio.h>
#include <string.h>

#include <emu68test/kv.h>
#include <emu68test/logic.h>

#define CELL_TEXT sizeof(" 0x01234567") /* room for one cell of a specifier */
#define CELL_MISSING 0xFFFFFFFFu          /* DT_GetPropULONG()'s default here */
#define CELLS_SHOWN 4u                    /* no controller in the trees has a longer specifier */

/* What the steps work on. */
struct Tree
{
    struct Library *DeviceTreeBase; /* the served tree, NULL before tree= */
    APTR key;                       /* the chosen node */
};

/**
 * print_error() - Print the code a call returned.
 * @prefix: the step's prefix.
 * @error: the DTERR_ code.
 */
static void print_error(const char *prefix, LONG error)
{
    logic_print_number(prefix, ".error", (ULONG)error);
}

/**
 * print_node() - Print the name of the chosen node.
 * @tree: the tree.
 * @prefix: the step's prefix.
 */
static void print_node(const struct Tree *tree, const char *prefix)
{
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;

    logic_print_text(prefix, ".node", (const char *)DT_GetKeyName(tree->key));
}

/**
 * step_version() - Choose the resource's version.
 * @context: the tree.
 * @prefix: the step's prefix.
 * @operands: the version.
 *
 * Return: FALSE for no number, or after tree=.
 */
static BOOL step_version(void *context, const char *prefix, const char *operands)
{
    const struct Tree *tree = context;
    ULONG version;

    (void)prefix;
    if (tree->DeviceTreeBase != NULL || !logic_numbers(operands, &version, 1))
        return FALSE;
    logic_devicetree_version((UWORD)version);
    return TRUE;
}

/**
 * step_tree() - Serve a blob, print the resource's version and choose the root.
 * @context: the tree.
 * @prefix: the step's prefix.
 * @operands: the file.
 *
 * Return: FALSE for a file that is no tree.
 */
static BOOL step_tree(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    struct Library *DeviceTreeBase = operands != NULL ? logic_devicetree_file(operands) : NULL;

    tree->DeviceTreeBase = DeviceTreeBase;
    if (DeviceTreeBase == NULL)
        return FALSE;
    tree->key = DT_OpenKey((CONST_STRPTR) "/");
    logic_print_number(prefix, ".version", DeviceTreeBase->lib_Version);
    return TRUE;
}

/**
 * step_open() - Choose the node at a path.
 * @context: the tree.
 * @prefix: the step's prefix.
 * @operands: the path.
 *
 * Return: FALSE without a path.
 */
static BOOL step_open(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;

    if (operands == NULL)
        return FALSE;
    tree->key = DT_OpenKey((CONST_STRPTR)operands);
    print_node(tree, prefix);
    return TRUE;
}

/**
 * step_find() - Choose the first node compatible with a name.
 * @context: the tree.
 * @prefix: the step's prefix.
 * @operands: the name.
 *
 * Return: FALSE without a name.
 */
static BOOL step_find(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;

    if (operands == NULL)
        return FALSE;
    tree->key = DT_FindKeyByCompatible(NULL, (CONST_STRPTR)operands);
    print_node(tree, prefix);
    return TRUE;
}

/**
 * step_next() - Choose the next node compatible with a name.
 * @context: the tree.
 * @prefix: the step's prefix.
 * @operands: the name.
 *
 * Return: FALSE without a name.
 */
static BOOL step_next(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;

    if (operands == NULL)
        return FALSE;
    tree->key = DT_FindKeyByCompatible(tree->key, (CONST_STRPTR)operands);
    print_node(tree, prefix);
    return TRUE;
}

/**
 * step_phandle() - Choose the node with a phandle.
 * @context: the tree.
 * @prefix: the step's prefix.
 * @operands: the phandle.
 *
 * Return: FALSE for no number.
 */
static BOOL step_phandle(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;
    ULONG phandle;

    if (!logic_numbers(operands, &phandle, 1))
        return FALSE;
    tree->key = DT_FindKeyByPHandle(phandle);
    print_node(tree, prefix);
    return TRUE;
}

/**
 * step_alias() - Choose the node an alias names.
 * @context: the tree.
 * @prefix: the step's prefix.
 * @operands: the alias.
 *
 * Return: FALSE without one.
 */
static BOOL step_alias(void *context, const char *prefix, const char *operands)
{
    struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;

    if (operands == NULL)
        return FALSE;
    tree->key = DT_FindKeyByAlias((CONST_STRPTR)operands);
    print_node(tree, prefix);
    return TRUE;
}

/**
 * step_compatible() - Test the node's "compatible".
 * @context: the tree.
 * @prefix: the step's prefix.
 * @operands: the name.
 *
 * Return: FALSE without a name.
 */
static BOOL step_compatible(void *context, const char *prefix, const char *operands)
{
    const struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;

    if (operands == NULL)
        return FALSE;
    logic_print_flag(prefix, ".compatible", DT_IsCompatible(tree->key, (CONST_STRPTR)operands) == TRUE);
    return TRUE;
}

/**
 * step_available() - Test whether a driver may use the node.
 * @context: the tree.
 * @prefix: the step's prefix.
 * @operands: none.
 *
 * Return: FALSE with operands.
 */
static BOOL step_available(void *context, const char *prefix, const char *operands)
{
    const struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;

    if (operands != NULL)
        return FALSE;
    logic_print_flag(prefix, ".available", DT_IsAvailable(tree->key) == TRUE);
    return TRUE;
}

/**
 * step_reg() - Get a register block, with and without its size.
 * @context: the tree.
 * @prefix: the step's prefix.
 * @operands: the index.
 *
 * Return: FALSE for no number, or if the size changes the address.
 */
static BOOL step_reg(void *context, const char *prefix, const char *operands)
{
    const struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;
    APTR address = NULL;
    APTR again = NULL;
    ULONG index;
    ULONG size = 0;

    if (!logic_numbers(operands, &index, 1))
        return FALSE;
    print_error(prefix, DT_GetRegAddress(tree->key, index, &address, &size));
    logic_print_number(prefix, ".reg", (ULONG)address);
    logic_print_number(prefix, ".size", size);
    DT_GetRegAddress(tree->key, index, &again, NULL);
    return again == address;
}

/**
 * step_bus() - Translate an address on the node, a bus.
 * @context: the tree.
 * @prefix: the step's prefix.
 * @operands: the address's two halves and the length.
 *
 * Return: FALSE for other operands.
 */
static BOOL step_bus(void *context, const char *prefix, const char *operands)
{
    const struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;
    APTR address = NULL;
    ULONG numbers[3];

    if (!logic_numbers(operands, numbers, LOGIC_COUNT_OF(numbers)))
        return FALSE;
    print_error(prefix, DT_GetBusAddress(tree->key, numbers[0], numbers[1], numbers[2], &address));
    logic_print_number(prefix, ".address", (ULONG)address);
    return TRUE;
}

/**
 * print_range() - Print a DMA range; bus is the DMA address of its start.
 * @prefix: the step's prefix.
 * @error: what the call returned.
 * @range: the range.
 */
static void print_range(const char *prefix, LONG error, const struct DTDMARange *range)
{
    const unsigned long long bus = DTDMA_OFFSET(range) + range->start;
    char text[LOGIC_VALUE_TEXT];

    print_error(prefix, error);
    logic_print_number(prefix, ".start", range->start);
    logic_print_number(prefix, ".end", range->end);
    snprintf(text, sizeof(text), "0x%lx%08lx", (unsigned long)(bus >> 32), (unsigned long)bus);
    logic_print_text(prefix, ".bus", text);
}

/**
 * step_dma() - Get a DMA range.
 * @context: the tree.
 * @prefix: the step's prefix.
 * @operands: the index.
 *
 * Return: FALSE for no number.
 */
static BOOL step_dma(void *context, const char *prefix, const char *operands)
{
    const struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;
    struct DTDMARange range = {0};
    ULONG index;

    if (!logic_numbers(operands, &index, 1))
        return FALSE;
    print_range(prefix, DT_GetDMARange(tree->key, index, &range), &range);
    return TRUE;
}

/**
 * print_cells() - Print the cells after a phandle.
 * @prefix: the step's prefix.
 * @name: the fact's name, from its dot.
 * @at: the cells.
 * @count: how many.
 */
static void print_cells(const char *prefix, const char *name, const ULONG *at, ULONG count)
{
    char text[CELLS_SHOWN * CELL_TEXT] = "";

    for (ULONG cell = 0; cell < count && cell < CELLS_SHOWN; cell++)
        snprintf(text + strlen(text), sizeof(text) - strlen(text), "%s0x%lx", cell != 0 ? " " : "",
                 (unsigned long)at[cell]);
    logic_print_text(prefix, name, text);
}

/**
 * step_find_dma() - Find the DMA range with a block of memory.
 * @context: the tree.
 * @prefix: the step's prefix.
 * @operands: the block's address and length, and the bits of the device's DMA addresses.
 *
 * Return: FALSE for other operands.
 */
static BOOL step_find_dma(void *context, const char *prefix, const char *operands)
{
    const struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;
    struct DTDMARange range = {0};
    ULONG block[3];

    if (!logic_numbers(operands, block, LOGIC_COUNT_OF(block)))
        return FALSE;
    print_range(prefix, DT_FindDMARange(tree->key, (APTR)block[0], block[1], block[2], &range), &range);
    return TRUE;
}

/**
 * step_gpio() - Get an entry of the node's "gpios".
 * @context: the tree.
 * @prefix: the step's prefix.
 * @operands: the index.
 *
 * Return: FALSE for no number.
 */
static BOOL step_gpio(void *context, const char *prefix, const char *operands)
{
    const struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;
    struct DTReference reference = {0};
    ULONG index;

    if (!logic_numbers(operands, &index, 1))
        return FALSE;
    const LONG error =
        DT_GetReference(tree->key, (CONST_STRPTR) "gpios", (CONST_STRPTR) "#gpio-cells", index, &reference);
    print_error(prefix, error);
    if (error == DTERR_OK)
        logic_print_text(prefix, ".key", (const char *)DT_GetKeyName(reference.key));
    print_cells(prefix, ".args", reference.args, reference.cells);
    return TRUE;
}

/**
 * step_cell() - Read a property that is one number.
 * @context: the tree.
 * @prefix: the step's prefix.
 * @operands: the property.
 *
 * Return: FALSE without one.
 */
static BOOL step_cell(void *context, const char *prefix, const char *operands)
{
    const struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;

    if (operands == NULL)
        return FALSE;
    logic_print_number(prefix, ".cell", DT_GetPropULONG(tree->key, (CONST_STRPTR)operands, CELL_MISSING));
    return TRUE;
}

/**
 * step_pin_free() - Ask whether a driver may take a pin of the node, a GPIO controller.
 * @context: the tree.
 * @prefix: the step's prefix.
 * @operands: the pin.
 *
 * Return: FALSE for no number.
 */
static BOOL step_pin_free(void *context, const char *prefix, const char *operands)
{
    const struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;
    ULONG pin;

    if (!logic_numbers(operands, &pin, 1))
        return FALSE;
    logic_print_flag(prefix, ".free", DT_IsPinFree(tree->key, pin) != FALSE);
    return TRUE;
}

/**
 * print_interrupt() - Print an interrupt.
 * @tree: the tree.
 * @prefix: the step's prefix.
 * @error: what the call returned.
 * @interrupt: the interrupt, if it returned DTERR_OK.
 */
static void print_interrupt(const struct Tree *tree, const char *prefix, LONG error, const struct DTInterrupt *interrupt)
{
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;
    print_error(prefix, error);
    if (error != DTERR_OK)
        return;
    logic_print_text(prefix, ".controller", (const char *)DT_GetKeyName(interrupt->controller));
    print_cells(prefix, ".specifier", interrupt->specifier, interrupt->cells);
}

/**
 * step_interrupt() - Get an interrupt of the node.
 * @context: the tree.
 * @prefix: the step's prefix.
 * @operands: the index.
 *
 * Return: FALSE for no number.
 */
static BOOL step_interrupt(void *context, const char *prefix, const char *operands)
{
    const struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;
    struct DTInterrupt interrupt = {0};
    ULONG index;

    if (!logic_numbers(operands, &index, 1))
        return FALSE;
    const LONG error = DT_GetInterrupt(tree->key, index, &interrupt);
    print_interrupt(tree, prefix, error, &interrupt);
    return TRUE;
}

/**
 * step_pin() - Get the interrupt of a pin on the node, a PCI host bridge.
 * @context: the tree.
 * @prefix: the step's prefix.
 * @operands: the device and function, and the pin.
 *
 * Return: FALSE for other operands.
 */
static BOOL step_pin(void *context, const char *prefix, const char *operands)
{
    const struct Tree *tree = context;
    struct Library *DeviceTreeBase = tree->DeviceTreeBase;
    struct DTInterrupt interrupt = {0};
    ULONG numbers[2];

    if (!logic_numbers(operands, numbers, LOGIC_COUNT_OF(numbers)))
        return FALSE;
    const LONG error = DT_GetPCIInterrupt(tree->key, numbers[0], numbers[1], &interrupt);
    print_interrupt(tree, prefix, error, &interrupt);
    return TRUE;
}

/**
 * print_state() - After each step: nothing, the steps print what they found.
 * @context: unused.
 * @prefix: the step's prefix.
 */
static void print_state(const void *context, const char *prefix)
{
    (void)context;
    (void)prefix;
}

static const struct LogicStep steps[] = {
    {"version", step_version},
    {"tree", step_tree},
    {"open", step_open},
    {"find", step_find},
    {"next", step_next},
    {"phandle", step_phandle},
    {"alias", step_alias},
    {"compatible", step_compatible},
    {"available", step_available},
    {"reg", step_reg},
    {"bus", step_bus},
    {"dma", step_dma},
    {"interrupt", step_interrupt},
    {"pin", step_pin},
    {"find-dma", step_find_dma},
    {"gpio", step_gpio},
    {"cell", step_cell},
    {"pin-free", step_pin_free},
};

static const struct LogicProgram program = {"dtcalls", steps, LOGIC_COUNT_OF(steps), print_state};

/**
 * main() - Make each step.
 * @argc: the argument count.
 * @argv: the steps.
 *
 * Return: logic_main()'s.
 */
int main(int argc, char **argv)
{
    static struct Tree tree;

    return logic_main(&program, &tree, argc, argv);
}
