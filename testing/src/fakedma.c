// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * fakedma.c - exec for a driver whose device does DMA (logic.h):
 * Allocate() and Deallocate(), which emu68-common's DMA pools are made of, the
 * signals a task waits for its device with, and a look at the address of each
 * cache operation.
 */

#include <proto/exec.h>
#include <exec/execbase.h>
#include <exec/memory.h>

#include <stdlib.h>
#include <string.h>

#include <emu68test/kv.h>
#include <emu68test/logic.h>

/* The LVOs modelled, from the NDK's lvo/exec_lib.i. */
enum DmaLvo : LONG
{
    LVO_ALLOCATE = -186,
    LVO_DEALLOCATE = -192,
    LVO_WAIT = -318,
    LVO_ALLOC_SIGNAL = -330,
    LVO_FREE_SIGNAL = -336,
    LVO_CACHE_PRE_DMA = -762,
    LVO_CACHE_POST_DMA = -768,
};

#define BLOCKS_MAX 8u
#define TEST_SIGNAL 20 /* the signal bit AllocSignal() gives */
#define BLOCK_ALIGNMENT 4096u

static struct LogicDevice theDevice;
static struct MemHeader *blocks[BLOCKS_MAX]; /* RAM a pool takes its arenas from */
static ULONG blockCount;
static LONG held;         /* bytes taken from the arenas and not given back */
static ULONG cacheStrays; /* cache operations on RAM the device does not reach */

/**
 * is_block() - Tell a block of RAM from a pool's arena.
 * @header: the header.
 *
 * Return: TRUE for a block.
 */
static BOOL is_block(const struct MemHeader *header)
{
    for (ULONG i = 0; i < blockCount; i++)
        if (blocks[i] == header)
            return TRUE;
    return FALSE;
}

/**
 * stub_allocate() - Allocate(), by the real exec; what comes from an arena is counted.
 * @header: the block or arena.
 * @bytes: how much.
 *
 * Return: the memory, or NULL.
 */
static APTR stub_allocate(struct MemHeader *header asm("a0"), ULONG bytes asm("d0"))
{
    APTR memory = Allocate(header, bytes);

    if (memory != NULL && !is_block(header))
        held += (LONG)bytes;
    return memory;
}

/**
 * stub_deallocate() - Deallocate(), by the real exec.
 * @header: the block or arena.
 * @memory: the memory.
 * @bytes: how much.
 */
static void stub_deallocate(struct MemHeader *header asm("a0"), APTR memory asm("a1"), ULONG bytes asm("d0"))
{
    if (!is_block(header))
        held -= (LONG)bytes;
    Deallocate(header, memory, bytes);
}

/**
 * stub_wait() - Wait(): the time in which the device works.
 * @signals: what is waited for.
 *
 * Return: @signals.
 */
static ULONG stub_wait(ULONG signals asm("d0"))
{
    theDevice.work();
    return signals;
}

/**
 * stub_alloc_signal() - AllocSignal().
 *
 * Return: the one signal bit.
 */
static BYTE stub_alloc_signal(void)
{
    return TEST_SIGNAL;
}

/**
 * stub_free_signal() - FreeSignal().
 */
static void stub_free_signal(void)
{
}

/**
 * stub_cache_dma() - CachePreDMA() and CachePostDMA(): only what the device reaches needs them.
 * @address: the buffer.
 * @length: its length, in and out: all of it is contiguous.
 *
 * Return: @address.
 */
static APTR stub_cache_dma(APTR address asm("a0"), const ULONG *length asm("a1"))
{
    if (!theDevice.reaches((ULONG)address, *length))
        cacheStrays++;
    return address;
}

static const struct FakeFunction dmaFunctions[] = {
    {LVO_ALLOCATE, (APTR)stub_allocate},
    {LVO_DEALLOCATE, (APTR)stub_deallocate},
    {LVO_WAIT, (APTR)stub_wait},
    {LVO_ALLOC_SIGNAL, (APTR)stub_alloc_signal},
    {LVO_FREE_SIGNAL, (APTR)stub_free_signal},
    {LVO_CACHE_PRE_DMA, (APTR)stub_cache_dma},
    {LVO_CACHE_POST_DMA, (APTR)stub_cache_dma},
};

/**
 * logic_dma_exec() - Add the functions a driver with DMA needs to the fake exec.
 * @device: the program's model of the device.
 */
void logic_dma_exec(const struct LogicDevice *device)
{
    theDevice = *device;
    fake_library_model((struct Library *)logic_exec(), dmaFunctions, LOGIC_COUNT_OF(dmaFunctions));
}

/**
 * logic_ram_block() - Make a block of RAM for the DMA pool, page aligned.
 * @header: its header, filled in.
 * @bytes: its size, whole pages; 0 for a block that has nothing left.
 */
void logic_ram_block(struct MemHeader *header, ULONG bytes)
{
    if (blockCount == BLOCKS_MAX)
    {
        kv_environment("more than %lu blocks of RAM", (unsigned long)BLOCKS_MAX);
        exit(kv_end(KV_RC_ENVIRONMENT));
    }
    memset(header, 0, sizeof(*header));
    header->mh_Attributes = MEMF_FAST | MEMF_PUBLIC;
    blocks[blockCount++] = header;
    if (bytes == 0)
        return;

    UBYTE *memory = AllocMem(bytes + BLOCK_ALIGNMENT, MEMF_PUBLIC | MEMF_CLEAR);
    if (memory == NULL)
    {
        kv_environment("no memory for a block of %lu bytes", (unsigned long)bytes);
        exit(kv_end(KV_RC_ENVIRONMENT));
    }
    struct MemChunk *chunk = (struct MemChunk *)(((ULONG)memory + BLOCK_ALIGNMENT - 1u) & ~(BLOCK_ALIGNMENT - 1u));
    chunk->mc_Next = NULL;
    chunk->mc_Bytes = bytes;
    header->mh_First = chunk;
    header->mh_Lower = chunk;
    header->mh_Upper = (UBYTE *)chunk + bytes;
    header->mh_Free = bytes;
}

/**
 * logic_dma_held() - What the driver holds of its DMA pool.
 *
 * Return: bytes.
 */
ULONG logic_dma_held(void)
{
    return (ULONG)held;
}

/**
 * logic_cache_strays() - How many cache operations missed the RAM the device reaches.
 *
 * Return: the number; on a real machine the buffer meant kept its dirty lines.
 */
ULONG logic_cache_strays(void)
{
    return cacheStrays;
}
