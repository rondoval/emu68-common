# emu68-common

> **Releases:** this component ships as part of the
> [emu68-driver-stack](https://github.com/rondoval/emu68-driver-stack) — the downloadable
> `.lha` and bundled documentation are published there. This repository is source-only
> and versioned via git tags.

Common support library used by Emu68 AmigaOS drivers.

This package provides shared helper code such as debug output, formatted printing, GPIO helpers, device-tree wrapper utilities, a DMA memory facility (`dma_mem.h`), DMA cache maintenance (`cache_ops.h`), and a reset guard (`reset_guard.h`) that lets DMA-capable drivers quiesce their hardware before the Amiga resets.

Nothing here reads the Exec base from address 4 (an Amiga-bus cycle on PiStorm). Helpers that call Exec take the caller's `SysBase`, stored once in their context struct where they have one, and the `pool_*`/`cache_*` macros expand against the caller's `EXEC_BASE_NAME`.

## DMA memory (`dma_mem.h`)

On PiStorm/Emu68 only Emu68 Fast RAM — the Pi's own DRAM, advertised in the device-tree `/memory` node and added to Exec as high-priority "expansion memory" — is reachable by the Pi's PCIe / on-SoC DMA engines. Chip RAM and Zorro III / accelerator Fast RAM are not. `AllocMem(MEMF_FAST)` usually returns Emu68 RAM, but not once it is exhausted, so DMA-capable drivers cannot rely on it.

`dma_mem.h` discovers the Emu68 RAM regions once (from `/memory`) into a caller-owned `struct dma_mem_ctx` (embed it in the device base / controller struct) and offers:

- `dma_mem_init(ctx, SysBase)` — discover the regions; call once early in driver init. The context keeps the caller's `SysBase`, and pools created from it copy it.
- `dma_mem_find_window(ctx, DeviceTreeBase, key, highest, window)` / `dma_mem_limit(ctx, window, highest)` — which of these regions one device reaches, and what it adds to a 68k address. The first asks the device tree; for a device on PCIe `pcie.library` answers instead. The second drops the other regions, so that the pool and the predicate know only RAM the device reaches. Between `dma_mem_init()` and `dma_pool_create()`.
- `dma_addr_reachable(ctx, addr, len)` — transport-agnostic predicate (PCIe and on-SoC genet alike) for bounce-buffer decisions. Returns `TRUE` only when `[addr, addr+len)` lies entirely within Emu68 RAM; fails safe (caller bounces) when `ctx` is `NULL` or no regions were found.
- `dma_pool_create(ctx)` / `dma_pool_delete(pool)` — a region-restricted `struct dma_pool` that *always* allocates from Emu68 RAM, so persistent DMA structures and bounce buffers stay reachable even under Emu68-RAM pressure. `ctx` must outlive the pool.
- `dma_alloc(pool, align, size)` / `dma_zalloc(...)` / `dma_free(pool, ptr)` — DMA-buffer allocation from a region pool. Cache-line-aligned (or coarser) requests are rounded up so the buffer owns whole cache lines at both ends.
- `dma_pool_shrink(pool)` — give back the arenas grown for single large requests that are empty again, for a driver whose large buffers come and go. A pool otherwise keeps every arena until it is deleted.

A `struct dma_pool *` handle is valid only for the `dma_alloc`/`dma_zalloc`/`dma_free` family. CPU-only metadata should use an ordinary Exec pool (`pool_alloc`/`pool_free` from `memory.h`).

## Reset guard (`reset_guard.h`)

`reset_guard_install(rg, SysBase, prepare, user, name)` runs a driver "prepare for reset" callback before the Amiga resets, covering the Ctrl-Amiga-Amiga keyboard reset-warning protocol and `ColdReboot()` (C:Reboot, Installer, ...). The `prepare()` callback must be interrupt-safe and is invoked at most once per session. The module is ROM-able and task-less; all mutable state lives in the caller-provided `struct reset_guard`. `reset_guard_remove(rg)` is for expunge only and fails if the `ColdReboot` vector was re-patched by someone else. A driver that filesystems sit on calls `reset_guard_set_defer(rg, defer)` after installing: on Ctrl-Amiga-Amiga the handler then calls `defer(user)` instead of `prepare()`, the driver keeps serving the filesystems' last writes, quiesces from its own task and calls `reset_guard_done(rg)`, well inside the keyboard's 10 s. Its `prepare()` then runs on the `ColdReboot()` path only, and `reset_guard_can_wait(rg)` says whether it was called from a task that may wait. A driver whose quiesce matters only when the 68k restarts alone may answer the keyboard at once with `reset_guard_ack(rg)`: a USB keyboard's Ctrl-Amiga-Amiga runs the handlers and then calls `ColdReboot()`, and that still runs `prepare()`.

## DMA cache maintenance (`cache_ops.h`)

Wraps Exec's `CachePreDMA`/`CachePostDMA` — patched by `68040.library` (embedded in the Emu68 image) to emit a private LINE-F range opcode that Emu68 JIT-compiles to a per-64-byte-line cache-maintenance loop — with an inline fast path that emits that opcode directly from the caller, skipping the exec LVO round-trip (the dominant cost for small ranges):

```c
void cache_pre_dma(APTR addr, ULONG len, ULONG flags);   // DMA_ReadFromRAM / DMAF_NoSync
void cache_post_dma(APTR addr, ULONG len, ULONG flags);
```

A buffer the device writes needs both ops — clean+invalidate before it is armed to hardware, invalidate after DMA — and never just the post op: a dirty line at DMA time corrupts the payload. The private `DMAF_NoSync` flag suppresses the trailing hardware barrier so a batch of ops pays one instead of one per op, closed with a single `emu68_barrier()` (`barrier.h`).

The inline fast path needs an Emu68 with the dcache extensions, which advertises the opcode as the `/emu68` device-tree property `dcache-range-ops`; drivers built for it gate device init on `emu68_has_dcache_range_ops()` (`emu68_features.h`) and refuse to load on firmware without it. Set `EMU68_FORCE_LVO_CACHE_OPS` (see *Cache-ops LVO fallback* below) to route through the plain exec LVO calls instead, which run on any Emu68 release.

## memcheck (`tools/`)

Proves `memmove` byte for byte on m68k: every length to 300 with every gap to 140 either way, at each alignment, then long moves around the block sizes. Not installed. Copy it to an Amiga to include the JIT, or run it on the host with `vamos -C 68040 -m 4096 memcheck`. RC 0 when everything held, else RC 10 and the first failure.

## prefscheck (`tools/`)

Proves `prefs.h` and `strfit()` on m68k: what each value comes to, the ends of a number's range, a real file read a line at a time, and that a bare Task gets nothing. Not installed. Runs on an Amiga, or on the host with `vamos -C 68040 -m 4096 prefscheck`. RC 0 when everything held, else RC 10 and each failure.

## bitcheck (`tools/`)

Proves `bitops.h` on m68k: every operation on every bit of a word, with the bit number in a register and as an immediate, against the same change made with a C mask, and the words on either side untouched. Not installed. Runs on an Amiga, or on the host with `vamos -C 68040 bitcheck`. RC 0 when everything held, else RC 10 and each failure.

## Test harness (`testing/`, `tests/`)

What the stack's test suites share, so that no component carries its own copy (`testing/README.md`):

- **`emu68test`**, a Python package for the host side of a pytest suite: the Amiga through amimcp, the install of a build and the restore of the machine's own files, the debug log, baselines, the report, the code gates, traceability, and the pytest plugin with the suites' common options and fixtures. The stack installs it to `share/emu68-testing/`.
- **`Emu68Common::kv`** (`<emu68test/kv.h>`): the `key=value` output grammar of a test program on the Amiga.
- **`Emu68Common::logic`** (`<emu68test/logic.h>`) and `emu68_logic_program()`: a component's own sources built as an m68k program and run on the host under vamos, on fake exec and utility bases, with a `devicetree.resource` that serves a blob.

`tests/run.sh host` tests the harness itself and runs `memcheck`, `prefscheck` and `bitcheck` under vamos; it needs no Amiga, only the stack built once. `testing/README.md` says how a component starts a suite on it.

## emu68check (`tools/`)

A small hosted CLI probe the driver stack's Install script runs from the extracted archive (it is never copied to `C:`). Query-only — all answers are return codes aligned with dos `RETURN_*`:

- `emu68check RANGEOPS` — 0: the firmware has the dcache extensions (`/emu68` `dcache-range-ops` revision 1); 5: running under Emu68 without them; 10: no `devicetree.resource` (not under Emu68 at all).
- `emu68check VERSION` — 0: this Emu68 is 1.1.0-beta.1 or newer; 5: it is older; 10: not under Emu68. The numbers in the tree are 1.1.0 for the alphas too, so the probe also reads the version string.
- `emu68check GIC400` — 0: the `gic400.library` in memory is Emu68's own, from its ROM board, so a copy in `LIBS:` is never opened; 5: it is another copy, or there is none in memory; 10: not under Emu68.
- `emu68check BSDSOCKET` — 0: `LIBS:bsdsocket.library` is lwip-amiga's (it carries the `lwip-amiga x.y` release string); 5: another stack's; 10: there is none. The file is read, never opened as a library.
- `emu68check OPENPCI` — 0: `LIBS:openpci.library` is the stack's shim (it opens `pcie.library`, or `bcmpcie.library` before 3.0); 5: another one, most likely a real PCI board's; 10: there is none. Read the same way.
- `emu68check LSPCI` — the same for `C:lspci`.
- No/bad arguments: usage text, RC 20.

## Utility headers

The remaining headers are small, mostly inline helpers shared by the drivers. Each is independent — include only what you need.

| Header | Provides |
|---|---|
| `types.h` | Fixed-width integer types (`u8`–`u64`, `s8`–`s64`), little-endian MMIO types (`__le8`–`__le64`), `dma_addr_t` and `bus_addr_t` (an address as a device on the bus uses it), and `likely()`/`unlikely()` branch hints. |
| `bits.h` | Bit and alignment helpers: `ALIGN_UP`, `DIV_CEIL`, `BIT()`, mask extract/insert/update, `log2_floor_u32/u64`, `round_up_pow2_u32/u64`, and `u64` hi/lo splits. |
| `bitops.h` | Atomic bit operations on a word several tasks change: `set_bit`, `clear_bit`, `test_and_set_bit`, `test_and_clear_bit` (each one `bset`/`bclr`, which no task switch or interrupt splits on the one 68k) and `test_bit`. Linux's names and arguments. m68k only (inline asm). |
| `byteorder.h` | Endianness conversion macros (`le16`/`le32`/`le64`, `be16`/`be32`/`be64`) between the CPU's byte order and device data; correct on the big-endian m68k and on a little-endian host. |
| `barrier.h` | `emu68_barrier()` — the Emu68 NOP-becomes-`dsb sy` trick; a batch terminator for `cache_ops.h` and an MMIO ordering barrier for `iomem.h`. |
| `iomem.h` | MMIO accessors — `mmio_read{8,16,32}` / `mmio_write{8,16,32}` (each followed by a barrier) plus read-modify-write helpers (`mmio_update/clear/set`), `mmio_poll_timeout()` (poll a register until masked-match, device-gone, or timeout), and the `mmio_read32_relaxed` / `mmio_write32_relaxed` pair without the barrier, for batches the caller closes with one explicit `emu68_barrier()`. |
| `devtree.h` | Device-tree helpers over version 1 of `devicetree.resource`, named as the calls of its version 2.0 with `CDT_` for `DT_`: alias and phandle lookup, property/number reads, the names of a `compatible` list (`CDT_IsCompatible` tests for one, `CDT_GetCompatible` gives them one by one), node lookup by `compatible` that honours `status` (`CDT_FindKeyByCompatible`, `CDT_IsAvailable`), the 68k address of a node's registers or of a block on a bus (`CDT_GetRegAddress`, `CDT_GetBusAddress`), the windows of 68k memory a device reaches by DMA, by index, and at which address (`CDT_GetDMARange`), or the one with a given buffer (`CDT_FindDMARange`), the nodes a property such as `gpios` or `clocks` refers to, with the arguments for them (`CDT_GetReference`), the RAM Emu68 keeps back for `cma.resource`, the RTG card and the camera, and how it is mapped (`CDT_GetMemoryRegion`; `CDT_GetEmu68Range` reads the older form alone), whether a pin of a GPIO controller or a channel of a DMA controller is free for a driver to take (`CDT_IsPinFree`, `CDT_IsDMAChannelFree`), and the interrupt controller a node's interrupt or a PCI host bridge's INTA to INTD arrives at, with the cells that name it there (`CDT_GetInterrupt`, `CDT_GetPCIInterrupt`; `CDT_GetGicNumber` gives the number `gic400.library` takes, -1 for any other controller), the clock that `timing.h` reads (`CDT_GetClock`) and the ports of Emu68's log (`CDT_GetDebugPort` for bytes, `CDT_GetDebugStringPort` for whole strings, NULL on an Emu68 without one). The addresses come from walking every bus between the node and the root. On an Emu68 that does not mark its tree with `guest-ranges` (`CDT_HasGuestRanges`) the walks run in a legacy mode, which `devtree.h` describes. The caller opens the resource and passes it in. |
| `emu68_features.h` | Runtime firmware-capability detection: `emu68_probe_dcache_range_ops()` (the raw three-state probe of the `/emu68` `dcache-range-ops` device-tree property, revision 1 — also tells "not under Emu68" apart from "capability absent"; callable anywhere, used by `emu68check`) and `emu68_has_dcache_range_ops()` (the driver init gate — folds to `TRUE` under `EMU68_FORCE_LVO_CACHE_OPS`; only the cache-ops consumer components may call the wrapper). `emu68_probe_version()` tells whether this Emu68 is 1.1.0-beta.1 or newer, for the installer. |
| `bcm_gpio.h` | GPIO helpers for the BCM2711 and the BCM2835 family: alternate function, output level, and the pull resistor, which each family sets its own way (`gpioSetPull` for the BCM2711, `gpioSetPullBcm2835` for the others). |
| `timing.h` | Time in microseconds and busy-waits, from the clock the device tree names (`struct clock`: a Pi's 1 MHz system timer or a PC's HPET): `get_time()`, `delay_us()` / `delay_ms()`, and `time_deadline_passed()`. All but the last take the clock as their first argument: a module finds it once with `CDT_GetClock()` (`devtree.h`) and keeps the structure in its base. |
| `memory.h` | Exec pool helpers (`pool_alloc` / `pool_zalloc` / `pool_free`) and the freestanding `memset`/`memcpy`/`memmove`/`memcmp` the compiler may synthesise at higher optimization levels in this `-nostdlib` tree. `memcpy`/`memmove`/`memset` are asm (`memcpy_movem.S`/`memmove_movem.S`/`memset_movem.S`: longword loop for short sizes, `movem.l` blocks for long ones): any alignment, 68020+, no Exec call — interrupt-callable and ROM-safe. |
| `driver_task.h` | Task lifecycle helpers: `drv_task_spawn` / `drv_task_join` (spawn a worker task, join it via a polled liveness slot), `drv_unit_msgport_init` (wire a `Unit`'s embedded message port for the owning task), and `drv_task_exit` (the canonical clear-slot-then-signal-parent exit sequence, in Forbid until the task is gone). |
| `drv_waitq.h` | Wait for a condition guarded by a `SignalSemaphore`, with a timeout: `drv_wait_event` (sleeps with the lock released until a predicate holds), `drv_wake_up_all` (waiters re-check), `drv_waitq_init` / `drv_waitq_cleanup`. One `timer.device` open per queue; a wait that sleeps creates only a message port. Caller-owned state, ROM-safe. |
| `intline.h` | An interrupt line on whichever library this Emu68 serves it with: `interrupt.library` 2, or `gic400.library` where there is none. `int_service_open` / `int_service_close` open and close the library, `int_line_resolve` turns an interrupt of the device tree (`CDT_GetInterrupt`) into a line, `int_line_add_server` / `int_line_rem_server` hang an Exec interrupt server on it. A header with inline functions: a program that includes it links the header targets of both libraries. Caller-owned state, ROM-safe. |
| `hw_claim.h` | One driver at a time on hardware without a PCI owner field: `hw_claim_take` puts a public semaphore named after the hardware (a devicetree node name) on the system list and fails while another driver holds the name; `hw_claim_release` takes it off. Caller-owned state, ROM-safe. |
| `drv_timer.h` | A `timer.device` (MICROHZ) instance held open across a burst of waits — one `drv_timer_open()` serves many synchronous sleeps (`drv_timer_sleep_ms`) or periodic arms (`drv_timer_arm_ms`, or `drv_timer_arm_us` below a millisecond, / `drv_timer_consume` / `drv_timer_sigmask`), or waits for a signal with a timeout (`drv_timer_wait`), instead of the open/close dance per wait. Caller-owned state, ROM-safe. |
| `slab.h` | Fixed-size object slab allocator (`slab_cache_init` / alloc / free), optionally backed by a `dma_mem` pool for DMA-reachable objects. |
| `perf.h` | Per-stage timing samples (`PERF_T0` / `PERF_ADD` probes over `get_time()`, `perf_report()` delta lines) plus value histograms (`struct perf_hist`, `PERF_HIST_ADD` / `perf_hist_report`) for distributions an average would hide. Instance-based — embed the counters in the unit/device context (ROM-able, no globals), with a pointer to the module's clock in `struct perf`; probes compile out below the `PROFILE` tier. Reduce captures with `scripts/perf-report.py`, which reads the timing lines and skips the histogram ones. |
| `strutil.h` | Case-bounded string compares (`_Stricmp`, `_Strnicmp`), standard `strncmp()`/`strlen()`/`strlcpy()` for third-party code, and `strfit()`, which copies a string whole or not at all. |
| `prefs.h` | `ENV:*.prefs` files of `KEY = VALUE` lines: `prefs_open` / `prefs_next` / `prefs_close` read one a setting at a time from any Process, opening `dos.library` themselves; `prefs_split` cuts a line; `prefs_bool` and `prefs_number` read a value. Everything but the file calls is ROM-safe. |
| `format.h` | The stack's printf engine: C argument rules (every argument 32-bit, `%d`/`%u`/`%x`/`%p`/`%s`/`%c`, width, precision), no Exec call — interrupt-safe, ROM-safe, no `SysBase`. Streaming front ends `fmt_vformat` (va_list) and `fmt_aformat` (array of 32-bit cells), and the bounded `_SNPrintf` / `_VSNPrintf` / `_SNPrintfArgs` with C `snprintf` semantics. |
| `debug.h` | Debug logging, one printer per tier (`KprintfP`/`Kprintf`/`KprintfT`, plus `KASSERT` and the shared `PrintPistorm` formatter, or `debug_vprintf` for a `va_list`). Formats with `fmt_vformat` (C argument rules, no Exec). Output sink set by `EMU68_DEBUG_BACKEND` (`pistorm` → Emu68's log through `debugline.h`, its port looked up in the device tree for each print; `serial` → Exec `RawPutChar`, the `kprintf` path); compiled out for `off`. See *Debug output backend and tiers*. |
| `debugline.h` | The writer behind the `pistorm` sink, for programs with an output of their own too: collects text in a 128-byte buffer on the stack and writes it to Emu68's string port, in pieces if it is longer. Without that port, or with the stack in Chip RAM, which Emu68 cannot read while it prints, each character goes to the debug port. No writable data; usable in interrupts and ROM modules. |
| `errors.h` | `errno`-style codes (`EINVAL`, `EIO`, `ETIMEDOUT`, `ENOMEM`, …) used by the ported hardware code. |
| `minlist.h` | `_NewMinList()` — initialise a `struct MinList` without the Kickstart V45 `NewMinList()` dependency. |

## Dependencies

- the `devicetree.resource` client headers (`<proto/devicetree.h>`), shipped by the toolchain
  image (amiga-build-container) on the compiler's default include path

## Building

Use Bebbo's GCC cross compiler and CMake.

Recommended workflow: install this package into the stack's shared prefix.

```sh
cmake -S . -B build \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain.cmake \
  -DCMAKE_INSTALL_PREFIX=/path/to/emu68-driver-stack
cmake --build build
cmake --install build
```

### Debug output backend and tiers

This package owns the stack-wide debug backend, selected with the
`EMU68_DEBUG_BACKEND` cache variable (default `pistorm`) and exported to all
consumers via the installed `cmake/Emu68CommonDebug.cmake` module:

```sh
cmake -S . -B build ... -DEMU68_DEBUG_BACKEND=serial   # pistorm | serial | off
```

| Value     | Output                                                       | ROM-able |
|-----------|--------------------------------------------------------------|----------|
| `pistorm` | `fmt_vformat` → Emu68's log, as whole strings (`putmsg-addr` in `/emu68/diag`) or byte by byte (`debug-port`) | yes  |
| `serial`  | `fmt_vformat` → Exec `RawPutChar` (serial port, or Sashimi & co.) | yes |
| `off`     | debug output compiled out                                    | yes      |

The backend sets `DEBUG_SINK` (a sink exists) and, for `serial`, `DEBUG_SERIAL`.
On top of it `EMU68_TIER` (`off` | `profile` | `debug` | `trace`, default `debug`)
picks what is emitted, as a cumulative ladder — `profile` defines `PROFILE`,
`debug` adds `DEBUG`, `trace` adds `TRACE`. Backend `off` defines none of them.
`DEBUG_SINK` is deliberately not a tier macro: it gates the formatter while the
tier macros gate the printers, so `perf.c`'s reporter stays available to a
`PROFILE`-tier consumer even when *this* component is built at tier `off`.

The module exports `emu68_debug_definitions()` and the
`emu68_tier_at_least(<out> <rung>)` predicate, which downstream components call
instead of hardcoding `-DDEBUG`.  (ROM-ability is no longer part of this module:
it is an `ASSERT` in `ldscripts/module.lds`, applied by `emu68_module_layout()`.)

### SFD headers

Libraries generate their `clib/`, `inline/`, `pragmas/` and `proto/` headers
from an SFD with sfdc through the installed `cmake/Emu68CommonSfd.cmake`
module, loaded by `find_package(Emu68Common)`:

```cmake
emu68_sfd_headers(foo_sfd_headers ALL
    OUTPUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated/include
    SFD ${CMAKE_CURRENT_SOURCE_DIR}/sfd/foo.sfd)
add_dependencies(foo_library foo_sfd_headers)
```

`SFD` takes several files; each one's headers are named after the file
without `.sfd` and without the NDK's `_lib` suffix (`exec_lib.sfd`
gives `proto/exec.h`). `ALL` builds them with the default target;
without it, only for whatever depends on the target. `FD_DIR <dir>` also
generates each SFD's FD file there, `<base>_lib.fd` as in the NDK, for a
library that ships one. The module finds sfdc itself
(`/opt/m68k-amigaos/bin` in the build container).

### Cache-ops LVO fallback

`cache_ops.h`'s inline fast path (see *DMA cache maintenance* above) needs a
private range opcode that only an Emu68 with the dcache extensions understands. Set
`EMU68_FORCE_LVO_CACHE_OPS` to route `cache_pre_dma()`/`cache_post_dma()`
through the plain exec LVO instead — exported the same way as the debug
backend, via the installed `cmake/Emu68CommonCacheOps.cmake` module
(`emu68_cache_ops_definitions()`):

```sh
cmake -S . -B build ... -DEMU68_FORCE_LVO_CACHE_OPS=ON   # default: OFF
```

Both settings are shipped release flavors: `ON` builds the standard archives
that run on any Emu68 release; `OFF` (the default) builds the `-rangeops`
archives, whose drivers gate device init on `emu68_has_dcache_range_ops()`
(`emu68_features.h`) and refuse to load on firmware without the opcode.

`ON` is a compatibility fallback, not a free one. Exec's
`CachePreDMA`/`CachePostDMA` are patched by the `68040.library` embedded in
the Emu68 image; without the dcache extensions that library walks the buffer
one `cpushl dc,(An)` per 32-byte line in emulated 68k code, so callers that
maintain cache per DMA buffer pay heavily. Measured end to end, an LVO build
of the netdev `genet.device` moves 104/79 Mb/s TCP on such firmware versus
698/477 Mb/s on an Emu68 with the extensions — see the stack README's
*Cache-op routing* section.