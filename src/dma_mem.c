// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * dma_mem.c — DMA-safe (Emu68/Pi-DRAM) memory discovery, reachability predicate,
 *             and a region-restricted pool.  See dma_mem.h for the rationale.
 *
 * The Emu68 RAM regions are taken from the device-tree /memory node, parsed the same
 * way devicetree.resource's Add_DT_Memory does.  The region pool sub-allocates from arenas grabbed via the Exec
 * low-level Allocate() on those Emu68 MemHeaders, so every block is guaranteed to be
 * Pi DRAM the DMA engines can reach — even if Emu68 RAM is under pressure.
 *
 * No file-scope mutable state: all discovered data lives in the caller's
 * struct dma_mem_ctx and in heap-allocated pool/puddle structs, so this object is
 * safe to link into ROM-resident drivers.
 */

#ifdef __INTELLISENSE__
#include <clib/exec_protos.h>
#include <clib/devicetree_protos.h>
#else
#define __NOLIBBASE__
#include <proto/exec.h>
#include <proto/devicetree.h>
#endif

#include <exec/execbase.h>
#include <exec/memory.h>

#include <dma_mem.h>
#include <devtree.h>
#include <bits.h>
#include <debug.h>

#define DMA_MEM_2GB 0x80000000UL
/* Default arena grabbed per puddle from Emu68 RAM; large single requests get their
 * own right-sized puddle. */
#define DMA_POOL_PUDDLE_SIZE (128UL * 1024UL)

struct dma_puddle
{
	struct dma_puddle *next;
	struct MemHeader *src; /* system header the arena was Allocate()'d from */
	APTR arena;
	ULONG arena_size;
	struct MemHeader mh; /* private sub-allocator over [arena, arena+arena_size) */
};

struct dma_pool
{
	struct ExecBase *sysBase; /* copied from ctx at create */
	struct dma_mem_ctx *ctx;
	struct dma_puddle *puddles;
	ULONG puddle_size;
};

void dma_mem_init(struct dma_mem_ctx *ctx, struct ExecBase *SysBase)
{
	if (ctx == NULL)
		return;
	ctx->sysBase = SysBase;
	ctx->count = 0;

	APTR DeviceTreeBase = OpenResource((CONST_STRPTR) "devicetree.resource");
	if (DeviceTreeBase == NULL)
	{
		Kprintf("[dma_mem] devicetree.resource unavailable; no DMA regions\n");
		return;
	}

	APTR memory = DT_OpenKey((CONST_STRPTR) "/memory");
	if (memory == NULL)
	{
		Kprintf("[dma_mem] no /memory node; no DMA regions\n");
		return;
	}

	/* The value stays valid after the key is closed */
	APTR mem_prop = DT_FindProperty(memory, (CONST_STRPTR) "reg");
	const __be32 *reg = DT_GetPropValue(mem_prop);
	ULONG cells = DT_GetPropLen(mem_prop) / sizeof(__be32);
	DT_CloseKey(memory);
	if (reg == NULL)
	{
		Kprintf("[dma_mem] no /memory reg property; no DMA regions\n");
		return;
	}

	/* DT spec defaults (and the convention used throughout this stack): 2 address
	 * cells, 1 size cell.  The root /memory layout is read with DT_GetNumber so
	 * multi-cell values are assembled (not truncated) before the 2GB filter. */
	APTR root = DT_OpenKey((CONST_STRPTR) "/");
	ULONG addr_cells = DT_GetPropertyValueULONG(DeviceTreeBase, root, "#address-cells", 2);
	ULONG size_cells = DT_GetPropertyValueULONG(DeviceTreeBase, root, "#size-cells", 1);
	DT_CloseKey(root);

	/* Parse the raw /memory window(s): the Pi-DRAM physical extent.  These are used
	 * only to discriminate which MEMF_FAST headers are Emu68 RAM (Zorro III /
	 * accelerator Fast RAM never falls inside them); the authoritative DMA-reachable
	 * ranges are the kept headers' bounds, recorded below. */
	struct dma_mem_region windows[DMA_MEM_MAX_REGIONS];
	u32 window_count = 0;

	ULONG pos = 0;
	while (pos + addr_cells + size_cells <= cells && window_count < DMA_MEM_MAX_REGIONS)
	{
		u64 base = DT_GetNumber(&reg[pos], addr_cells);
		pos += addr_cells;
		u64 size = DT_GetNumber(&reg[pos], size_cells);
		pos += size_cells;

		if (base >= DMA_MEM_2GB || size == 0)
			continue;
		u64 end = base + size;
		if (end < base || end > DMA_MEM_2GB)
			end = DMA_MEM_2GB;

		windows[window_count].start = (ULONG)base;
		windows[window_count].end = (ULONG)end;
		KprintfT("[dma_mem] Pi-DRAM window %lu: %08lx..%08lx\n",
				 (ULONG)window_count, (ULONG)base, (ULONG)end - 1);
		window_count++;
	}

	/* Collect the MEMF_FAST MemHeaders that fall inside a Pi-DRAM window — these are
	 * the Emu68 RAM headers the region pool allocates arenas from.  Each header's
	 * [mh_Lower, mh_Upper) bounds become a DMA-reachable region, so dma_addr_reachable()
	 * matches exactly what the pool can hand out and excludes chip RAM, ConfigDev
	 * space, removed/split sub-ranges and the 2GB straddle. */
	Forbid();
	for (struct MemHeader *mh = (struct MemHeader *)SysBase->MemList.lh_Head;
		 mh->mh_Node.ln_Succ != NULL && ctx->count < DMA_MEM_MAX_REGIONS;
		 mh = (struct MemHeader *)mh->mh_Node.ln_Succ)
	{
		if ((mh->mh_Attributes & MEMF_FAST) == 0)
			continue;

		ULONG lo = (ULONG)mh->mh_Lower;
		ULONG hi = (ULONG)mh->mh_Upper;
		for (u32 i = 0; i < window_count; i++)
		{
			if (lo >= windows[i].start && hi <= windows[i].end)
			{
				ctx->regions[ctx->count].start = lo;
				ctx->regions[ctx->count].end = hi;
				ctx->regions[ctx->count].header = mh;
				ctx->count++;
				break;
			}
		}
	}
	Permit();

	for (u32 i = 0; i < ctx->count; i++)
		KprintfT("[dma_mem] Emu68 DMA region %lu: %08lx..%08lx\n",
				 (ULONG)i, ctx->regions[i].start, ctx->regions[i].end - 1);
	KprintfT("[dma_mem] %lu Emu68 RAM header(s) usable for DMA\n", (ULONG)ctx->count);
}

/**
 * dma_window_covers() - Tell whether a device reaches a whole block of RAM.
 * @window: the window it reaches RAM through.
 * @region: the block.
 * @highest: the highest bus address the device can use.
 *
 * The sums may wrap, as an offset may stand for a negative distance.  A block
 * whose first byte then has a higher bus address than its last is in two pieces.
 *
 * Return: TRUE if it does.
 */
static BOOL dma_window_covers(const struct dt_dma_window *window, const struct dma_mem_region *region, bus_addr_t highest)
{
	const bus_addr_t first = region->start + window->offset;
	const bus_addr_t last = region->end - 1u + window->offset;

	return region->start >= window->start && region->end <= window->end && first <= last && last <= highest;
}

BOOL dma_mem_find_window(const struct dma_mem_ctx *ctx, APTR DeviceTreeBase, APTR key, bus_addr_t highest,
						 struct dt_dma_window *window)
{
	for (u32 i = 0; i < ctx->count; i++)
	{
		const struct dma_mem_region *region = &ctx->regions[i];

		if (DT_GetDmaWindow(DeviceTreeBase, key, region->start, region->end - region->start, window) &&
			dma_window_covers(window, region, highest))
			return TRUE;
	}
	Kprintf("[dma_mem] the device reaches none of the RAM\n");
	return FALSE;
}

BOOL dma_mem_limit(struct dma_mem_ctx *ctx, const struct dt_dma_window *window, bus_addr_t highest)
{
	u32 kept = 0;

	for (u32 i = 0; i < ctx->count; i++)
	{
		if (dma_window_covers(window, &ctx->regions[i], highest))
			ctx->regions[kept++] = ctx->regions[i];
		else
			Kprintf("[dma_mem] RAM %08lx..%08lx is out of the device's reach\n", ctx->regions[i].start,
					ctx->regions[i].end - 1);
	}
	ctx->count = kept;
	return kept != 0;
}

/* dma_addr_reachable() is a static inline in dma_mem.h (per-I/O hot path). */

/* --- Region pool ------------------------------------------------------------- */

static struct dma_puddle *dma_pool_grow(struct dma_pool *pool, ULONG need)
{
	struct ExecBase *SysBase = pool->sysBase;
	ULONG arena_size = need > pool->puddle_size ? need : pool->puddle_size;
	arena_size = ALIGN_UP(arena_size, MEM_BLOCKSIZE);

	APTR arena = NULL;
	struct MemHeader *src = NULL;
	Forbid();
	for (u32 i = 0; i < pool->ctx->count; i++)
	{
		struct MemHeader *mh = (struct MemHeader *)pool->ctx->regions[i].header;
		arena = Allocate(mh, arena_size);
		if (arena)
		{
			src = mh;
			break;
		}
	}
	Permit();
	if (arena == NULL)
	{
		Kprintf("[dma_mem] out of Emu68 RAM for %lu-byte DMA arena\n", arena_size);
		return NULL;
	}

	struct dma_puddle *pud = AllocMem(sizeof(*pud), MEMF_FAST | MEMF_PUBLIC | MEMF_CLEAR);
	if (pud == NULL)
	{
		Forbid();
		Deallocate(src, arena, arena_size);
		Permit();
		return NULL;
	}

	pud->src = src;
	pud->arena = arena;
	pud->arena_size = arena_size;

	/* Private MemHeader managing this arena via Exec Allocate/Deallocate. */
	pud->mh.mh_Attributes = MEMF_FAST;
	pud->mh.mh_First = (struct MemChunk *)arena;
	pud->mh.mh_Lower = arena;
	pud->mh.mh_Upper = (APTR)((ULONG)arena + arena_size);
	pud->mh.mh_Free = arena_size;
	((struct MemChunk *)arena)->mc_Next = NULL;
	((struct MemChunk *)arena)->mc_Bytes = arena_size;

	pud->next = pool->puddles;
	pool->puddles = pud;
	return pud;
}

/* The puddle list and every puddle's private MemHeader are shared across the
 * callers that allocate DMA memory; the netdev ABI does not promise ndo_DmaAlloc
 * is single-threaded, and a foreign opener's teardown frees on a different task.
 * Forbid() serialises the list walk and the Exec Allocate/Deallocate against
 * both. It nests, so dma_pool_grow()'s own Forbid() is harmless here. */
APTR dma_pool_region_alloc(struct dma_pool *pool, ULONG size)
{
	struct ExecBase *SysBase = pool->sysBase;
	ULONG need = ALIGN_UP(size, MEM_BLOCKSIZE);

	Forbid();
	for (struct dma_puddle *pud = pool->puddles; pud; pud = pud->next)
	{
		APTR ptr = Allocate(&pud->mh, need);
		if (ptr)
		{
			Permit();
			return ptr;
		}
	}

	struct dma_puddle *pud = dma_pool_grow(pool, need);
	APTR ptr = pud ? Allocate(&pud->mh, need) : NULL;
	Permit();
	return ptr;
}

void dma_pool_region_free(struct dma_pool *pool, APTR ptr, ULONG size)
{
	if (ptr == NULL)
		return;
	struct ExecBase *SysBase = pool->sysBase;

	ULONG need = ALIGN_UP(size, MEM_BLOCKSIZE);
	ULONG a = (ULONG)ptr;

	Forbid();
	for (struct dma_puddle *pud = pool->puddles; pud; pud = pud->next)
	{
		if (a >= (ULONG)pud->mh.mh_Lower && a < (ULONG)pud->mh.mh_Upper)
		{
			Deallocate(&pud->mh, ptr, need);
			Permit();
			return;
		}
	}
	Permit();
	Kprintf("[dma_mem] region_free: %08lx not from this pool\n", a);
}

/* First fit puts a small request in any arena with room, so arenas grown for
 * large requests would pile up as sizes change.  A pool whose large requests
 * come and go calls this once they are freed; the standard puddles stay. */
void dma_pool_shrink(struct dma_pool *pool)
{
	if (pool == NULL)
		return;
	struct ExecBase *SysBase = pool->sysBase;

	Forbid();
	struct dma_puddle **link = &pool->puddles;
	while (*link != NULL)
	{
		struct dma_puddle *pud = *link;
		if (pud->arena_size > pool->puddle_size && pud->mh.mh_Free == pud->arena_size)
		{
			*link = pud->next;
			Deallocate(pud->src, pud->arena, pud->arena_size);
			FreeMem(pud, sizeof(*pud));
		}
		else
			link = &pud->next;
	}
	Permit();
}

struct dma_pool *dma_pool_create(struct dma_mem_ctx *ctx)
{
	if (ctx == NULL || ctx->count == 0)
		return NULL;

	struct ExecBase *SysBase = ctx->sysBase;
	struct dma_pool *pool = AllocMem(sizeof(*pool), MEMF_FAST | MEMF_PUBLIC | MEMF_CLEAR);
	if (pool == NULL)
		return NULL;

	pool->sysBase = SysBase;
	pool->ctx = ctx;
	pool->puddles = NULL;
	pool->puddle_size = DMA_POOL_PUDDLE_SIZE;
	return pool;
}

void dma_pool_delete(struct dma_pool *pool)
{
	if (pool == NULL)
		return;
	struct ExecBase *SysBase = pool->sysBase;

	struct dma_puddle *pud = pool->puddles;
	while (pud)
	{
		struct dma_puddle *next = pud->next;
		Forbid();
		Deallocate(pud->src, pud->arena, pud->arena_size);
		Permit();
		FreeMem(pud, sizeof(*pud));
		pud = next;
	}
	FreeMem(pool, sizeof(*pool));
}
