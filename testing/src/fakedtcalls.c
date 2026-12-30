// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * fakedtcalls.c - the calls that devicetree.resource has from version 2 on
 * (resources/devicetree.h), for the fake one of fakedt.c.
 *
 * They answer with emu68-common's own helpers (devtree.h). Those have the same functions as the
 * resource, and both are tested against the same list of devices (emu68test/devices.py). What the
 * resource does differently is done here: its error codes, and that it gives no address on a tree
 * without "guest-ranges", where the helpers have their legacy mode.
 */

#define __NOLIBBASE__
#include <proto/devicetree.h>
#include <proto/exec.h>
#include <exec/libraries.h>

#include <types.h>
#include <devtree.h>

#include "fakedt.h"

/* The LVOs modelled, from devicetree_lib.sfd. */
enum DeviceTreeCallLvo : LONG
{
    LVO_FIND_KEY_BY_COMPATIBLE = -72,
    LVO_FIND_KEY_BY_PHANDLE = -78,
    LVO_FIND_KEY_BY_ALIAS = -84,
    LVO_IS_COMPATIBLE = -90,
    LVO_IS_AVAILABLE = -96,
    LVO_GET_REG_ADDRESS = -102,
    LVO_GET_BUS_ADDRESS = -108,
    LVO_GET_DMA_RANGE = -114,
    LVO_GET_INTERRUPT = -120,
    LVO_GET_PCI_INTERRUPT = -126,
    LVO_GET_REFERENCE = -132,
    LVO_GET_PROP_ULONG = -138,
    LVO_FIND_DMA_RANGE = -144,
    LVO_IS_PIN_FREE = -150,
};

#define SIZE_CELLS_DEFAULT 1u /* the Devicetree Specification's, for a bus without #size-cells */
#define ADDRESS_CELLS_DEFAULT 2u
#define HIGHEST_BIT (1u << 31)

/**
 * stub_find_by_compatible() - DT_FindKeyByCompatible(): the next node a driver may use.
 * @previous: the previous result, or NULL for the first.
 * @name: the "compatible" string.
 * @DeviceTreeBase: the fake resource.
 *
 * Return: the node, or NULL.
 */
static APTR stub_find_by_compatible(APTR previous asm("a0"), CONST_STRPTR name asm("a1"),
                                    struct Library *DeviceTreeBase asm("a6"))
{
    return CDT_FindKeyByCompatible(DeviceTreeBase, previous, name, DT_STATUS_OKAY);
}

/**
 * stub_find_by_phandle() - DT_FindKeyByPHandle(): the node with a phandle.
 * @phandle: the phandle.
 * @DeviceTreeBase: the fake resource.
 *
 * Return: the node, or NULL.
 */
static APTR stub_find_by_phandle(ULONG phandle asm("d0"), struct Library *DeviceTreeBase asm("a6"))
{
    return CDT_FindKeyByPHandle(DeviceTreeBase, phandle);
}

/**
 * stub_find_by_alias() - DT_FindKeyByAlias(): the node an entry of /aliases names.
 * @alias: the name of the entry.
 * @DeviceTreeBase: the fake resource.
 *
 * Return: the node, or NULL.
 */
static APTR stub_find_by_alias(CONST_STRPTR alias asm("a0"), struct Library *DeviceTreeBase asm("a6"))
{
    return CDT_FindKeyByAlias(DeviceTreeBase, alias);
}

/**
 * stub_is_compatible() - DT_IsCompatible(): whether a node is compatible with a name.
 * @key: the node.
 * @name: the "compatible" string.
 * @DeviceTreeBase: the fake resource.
 *
 * Return: TRUE or FALSE, in all of D0.
 */
static LONG stub_is_compatible(APTR key asm("a0"), CONST_STRPTR name asm("a1"), struct Library *DeviceTreeBase asm("a6"))
{
    return CDT_IsCompatible(DeviceTreeBase, key, name);
}

/**
 * stub_is_available() - DT_IsAvailable(): whether a driver may use a node.
 * @key: the node.
 * @DeviceTreeBase: the fake resource.
 *
 * Return: TRUE or FALSE, in all of D0.
 */
static LONG stub_is_available(APTR key asm("a0"), struct Library *DeviceTreeBase asm("a6"))
{
    return CDT_IsAvailable(DeviceTreeBase, key);
}

/**
 * mapped_size() - How much of a register block the buses above it map.
 * @DeviceTreeBase: the fake resource.
 * @key: the node of the device.
 * @index: the "reg" entry, whose first byte is mapped.
 *
 * Return: the size in "reg", or the part of it from the start that has a 68k address.
 */
static ULONG mapped_size(struct Library *DeviceTreeBase, APTR key, ULONG index)
{
    APTR bus = DT_GetParent(key);
    const u32 addressCells = CDT_GetPropULONG(DeviceTreeBase, bus, "#address-cells", ADDRESS_CELLS_DEFAULT);
    const u32 sizeCells = CDT_GetPropULONG(DeviceTreeBase, bus, "#size-cells", SIZE_CELLS_DEFAULT);
    const __be32 *entry = (const __be32 *)DT_GetPropValue(DT_FindProperty(key, (CONST_STRPTR) "reg")) +
                          index * (addressCells + sizeCells);
    const u64 start = CDT_ReadCells(entry, addressCells);
    const u64 size = CDT_ReadCells(entry + addressCells, sizeCells);
    ULONG mapped = 0;

    /* The most that is mapped, a bit at a time from the highest */
    for (ULONG bit = HIGHEST_BIT; bit != 0; bit >>= 1)
    {
        if ((mapped | bit) <= size && CDT_GetBusAddress(DeviceTreeBase, bus, start, mapped | bit) != NULL)
            mapped |= bit;
    }
    return mapped;
}

/**
 * stub_get_reg_address() - DT_GetRegAddress(): the address and size of a device's registers.
 * @key: the node of the device.
 * @index: the "reg" entry, from 0.
 * @address: receives the 68k address.
 * @size: receives the mapped size; can be NULL.
 * @DeviceTreeBase: the fake resource.
 *
 * Return: a DTERR_ code. The helper does not tell an entry that is missing from one that is not mapped, so
 * here both are DTERR_NOT_MAPPED.
 */
static LONG stub_get_reg_address(APTR key asm("a0"), ULONG index asm("d0"), APTR *address asm("a1"),
                                 ULONG *size asm("a2"), struct Library *DeviceTreeBase asm("a6"))
{
    if (!CDT_HasGuestRanges(DeviceTreeBase))
        return DTERR_NO_GUEST_RANGES;

    APTR found = CDT_GetRegAddress(DeviceTreeBase, key, index);
    if (found == NULL)
        return DTERR_NOT_MAPPED;
    *address = found;
    if (size != NULL)
        *size = mapped_size(DeviceTreeBase, key, index);
    return DTERR_OK;
}

/**
 * stub_get_bus_address() - DT_GetBusAddress(): the 68k address of an address on a bus.
 * @bus: the node of the bus.
 * @high: the upper 32 bits of the address.
 * @low: the lower 32 bits.
 * @length: the size of the block in bytes.
 * @address: receives the 68k address.
 * @DeviceTreeBase: the fake resource.
 *
 * Return: a DTERR_ code.
 */
static LONG stub_get_bus_address(APTR bus asm("a0"), ULONG high asm("d0"), ULONG low asm("d1"), ULONG length asm("d2"),
                                 APTR *address asm("a1"), struct Library *DeviceTreeBase asm("a6"))
{
    if (!CDT_HasGuestRanges(DeviceTreeBase))
        return DTERR_NO_GUEST_RANGES;

    APTR found = CDT_GetBusAddress(DeviceTreeBase, bus, ((u64)high << 32) | low, length);
    if (found == NULL)
        return DTERR_NOT_MAPPED;
    *address = found;
    return DTERR_OK;
}

/**
 * answer_range() - Give a DMA window in the resource's form.
 * @found: whether there is one.
 * @from: the window.
 * @range: receives it.
 *
 * Return: DTERR_OK, or DTERR_NOT_FOUND.
 */
static LONG answer_range(BOOL found, const struct dt_dma_window *from, struct DTDMARange *range)
{
    if (!found)
        return DTERR_NOT_FOUND;
    range->start = from->start;
    range->end = from->end;
    range->offsetHigh = (ULONG)(from->offset >> 32);
    range->offsetLow = (ULONG)from->offset;
    return DTERR_OK;
}

/**
 * stub_get_dma_range() - DT_GetDMARange(): a range of memory a device reaches by DMA.
 * @key: the node of the device.
 * @index: the number of the range, from 0.
 * @range: receives the range.
 * @DeviceTreeBase: the fake resource.
 *
 * Return: a DTERR_ code.
 */
static LONG stub_get_dma_range(APTR key asm("a0"), ULONG index asm("d0"), struct DTDMARange *range asm("a1"),
                               struct Library *DeviceTreeBase asm("a6"))
{
    struct dt_dma_window window;

    if (!CDT_HasGuestRanges(DeviceTreeBase))
        return DTERR_NO_GUEST_RANGES;
    return answer_range(CDT_GetDMARange(DeviceTreeBase, key, index, &window), &window, range);
}

/**
 * stub_find_dma_range() - DT_FindDMARange(): the range of memory with a block.
 * @key: the node of the device.
 * @address: the 68k address of the block.
 * @length: its size in bytes.
 * @address_bits: the width of the device's DMA addresses.
 * @range: receives the range.
 * @DeviceTreeBase: the fake resource.
 *
 * Return: a DTERR_ code.
 */
static LONG stub_find_dma_range(APTR key asm("a0"), APTR address asm("a1"), ULONG length asm("d0"),
                                ULONG address_bits asm("d1"), struct DTDMARange *range asm("a2"),
                                struct Library *DeviceTreeBase asm("a6"))
{
    struct dt_dma_window window;

    if (!CDT_HasGuestRanges(DeviceTreeBase))
        return DTERR_NO_GUEST_RANGES;
    return answer_range(CDT_FindDMARange(DeviceTreeBase, key, address, length, address_bits, &window), &window, range);
}

/**
 * stub_get_reference() - DT_GetReference(): an entry of a property that refers to other nodes.
 * @key: the node that has the property.
 * @property: its name.
 * @cells_name: the property of the other node with the number of arguments, or NULL.
 * @index: the number of the entry, from 0.
 * @reference: receives the entry.
 * @DeviceTreeBase: the fake resource.
 *
 * Return: DTERR_OK, or DTERR_NOT_FOUND.
 */
static LONG stub_get_reference(APTR key asm("a0"), CONST_STRPTR property asm("a1"), CONST_STRPTR cells_name asm("a2"),
                               ULONG index asm("d0"), struct DTReference *reference asm("a3"),
                               struct Library *DeviceTreeBase asm("a6"))
{
    struct dt_reference found;

    if (!CDT_GetReference(DeviceTreeBase, key, (const char *)property, (const char *)cells_name, index, &found))
        return DTERR_NOT_FOUND;
    reference->key = found.key;
    reference->args = (const ULONG *)found.args;
    reference->cells = found.cells;
    return DTERR_OK;
}

/**
 * stub_get_prop_ulong() - DT_GetPropULONG(): a property that is one number.
 * @key: the node.
 * @property: the property's name.
 * @missing: the value without a number.
 * @DeviceTreeBase: the fake resource.
 *
 * Return: the number, or @missing.
 */
static ULONG stub_get_prop_ulong(APTR key asm("a0"), CONST_STRPTR property asm("a1"), ULONG missing asm("d0"),
                                 struct Library *DeviceTreeBase asm("a6"))
{
    return CDT_GetPropULONG(DeviceTreeBase, key, (const char *)property, missing);
}

/**
 * stub_is_pin_free() - DT_IsPinFree(): whether a driver may take a pin.
 * @controller: the node of the GPIO controller.
 * @pin: the pin.
 * @DeviceTreeBase: the fake resource.
 *
 * Return: TRUE or FALSE, in all of D0.
 */
static LONG stub_is_pin_free(APTR controller asm("a0"), ULONG pin asm("d0"), struct Library *DeviceTreeBase asm("a6"))
{
    return CDT_IsPinFree(DeviceTreeBase, controller, pin);
}

/**
 * answer_interrupt() - Give an interrupt in the resource's form.
 * @found: whether there is one.
 * @from: the interrupt.
 * @interrupt: receives it.
 *
 * Return: DTERR_OK, or DTERR_NOT_FOUND.
 */
static LONG answer_interrupt(BOOL found, const struct dt_interrupt *from, struct DTInterrupt *interrupt)
{
    if (!found)
        return DTERR_NOT_FOUND;
    interrupt->controller = from->controller;
    interrupt->specifier = (const ULONG *)from->specifier;
    interrupt->cells = from->cells;
    return DTERR_OK;
}

/**
 * stub_get_interrupt() - DT_GetInterrupt(): an interrupt of a device.
 * @key: the node of the device.
 * @index: the number of the interrupt, from 0.
 * @interrupt: receives the interrupt.
 * @DeviceTreeBase: the fake resource.
 *
 * Return: DTERR_OK, or DTERR_NOT_FOUND.
 */
static LONG stub_get_interrupt(APTR key asm("a0"), ULONG index asm("d0"), struct DTInterrupt *interrupt asm("a1"),
                               struct Library *DeviceTreeBase asm("a6"))
{
    struct dt_interrupt found = {0};

    return answer_interrupt(CDT_GetInterrupt(DeviceTreeBase, key, index, &found), &found, interrupt);
}

/**
 * stub_get_pci_interrupt() - DT_GetPCIInterrupt(): the interrupt of a PCI device.
 * @bridge: the node of the host bridge.
 * @devfn: the device and function on the root bus.
 * @pin: the pin, 1 to 4.
 * @interrupt: receives the interrupt.
 * @DeviceTreeBase: the fake resource.
 *
 * Return: DTERR_OK, or DTERR_NOT_FOUND.
 */
static LONG stub_get_pci_interrupt(APTR bridge asm("a0"), ULONG devfn asm("d0"), ULONG pin asm("d1"),
                                   struct DTInterrupt *interrupt asm("a1"), struct Library *DeviceTreeBase asm("a6"))
{
    struct dt_interrupt found = {0};

    return answer_interrupt(CDT_GetPCIInterrupt(DeviceTreeBase, bridge, devfn, pin, &found), &found, interrupt);
}

static const struct FakeFunction callFunctions[] = {
    {LVO_FIND_KEY_BY_COMPATIBLE, (APTR)stub_find_by_compatible},
    {LVO_FIND_KEY_BY_PHANDLE, (APTR)stub_find_by_phandle},
    {LVO_FIND_KEY_BY_ALIAS, (APTR)stub_find_by_alias},
    {LVO_IS_COMPATIBLE, (APTR)stub_is_compatible},
    {LVO_IS_AVAILABLE, (APTR)stub_is_available},
    {LVO_GET_REG_ADDRESS, (APTR)stub_get_reg_address},
    {LVO_GET_BUS_ADDRESS, (APTR)stub_get_bus_address},
    {LVO_GET_DMA_RANGE, (APTR)stub_get_dma_range},
    {LVO_GET_INTERRUPT, (APTR)stub_get_interrupt},
    {LVO_GET_PCI_INTERRUPT, (APTR)stub_get_pci_interrupt},
    {LVO_GET_REFERENCE, (APTR)stub_get_reference},
    {LVO_GET_PROP_ULONG, (APTR)stub_get_prop_ulong},
    {LVO_FIND_DMA_RANGE, (APTR)stub_find_dma_range},
    {LVO_IS_PIN_FREE, (APTR)stub_is_pin_free},
};

/**
 * fake_devicetree_calls() - Give the fake resource the calls of version 2.
 * @base: the fake resource, with room for them in its jump table.
 */
void fake_devicetree_calls(struct Library *base)
{
    fake_library_model(base, callFunctions, LOGIC_COUNT_OF(callFunctions));
}
