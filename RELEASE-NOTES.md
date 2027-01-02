# Release notes - emu68-common 3.0.0

Changes since 2.10.0.

---

## Breaking changes

- **The cache calls go through exec unless a build asks for the opcodes** (`cache_ops.h`):
  `EMU68_FORCE_LVO_CACHE_OPS` is `ON` by default, it was `OFF`. The drivers are as fast, and a new
  `68040.library` in Emu68 works with drivers that are already built. A build directory from before
  keeps `OFF`: delete it.
- **The major version is 3.** A component asks for it with
  `find_package(Emu68Common 3.0 ...)`; a request for 2.x is refused.
- **Every device tree helper has a new name with the prefix `CDT_`** (`devtree.h`). A helper is
  now called like the call of `devicetree.resource` 2.0 that does the same, and `DT_` is left to
  the resource: `CDT_GetRegAddress()` here, `DT_GetRegAddress()` there. The helpers still work
  with every version of the resource. A driver has to change its calls:

  | Before | Now |
  |---|---|
  | `DT_GetAlias` | `CDT_FindKeyByAlias`, which returns the node instead of its path |
  | `DT_FindByPHandle` | `CDT_FindKeyByPHandle`, which searches the whole tree: no start node |
  | `DT_IsCompatible` | `CDT_IsCompatible` |
  | `DT_GetPropertyValueULONG` | `CDT_GetPropULONG` |
  | `DT_GetNumber` | `CDT_ReadCells` |
  | `DT_GetBaseAddressVirtual` | `CDT_GetRegAddress` |
  | `DT_GetDmaWindow` | `CDT_GetDMARange` |
  | `DT_GetEmu68Range` | `CDT_GetEmu68Range` |

- **`DT_GetDmaAddress()` is removed.** `CDT_GetDMARange()` answers the same
  question and more. No driver used the old call.
- **`CDT_GetDMARange()`, before `DT_GetDmaWindow()`, takes other arguments and answers differently** (`devtree.h`).
  It takes an index instead of a buffer: a driver asks for window 0, 1 and so on until
  it gets `FALSE`, and so learns its limits before it allocates memory. The call fills
  a `struct dt_dma_window` with the 68k memory a device reaches by DMA and what to add
  to a 68k address to get the device's. It goes through the `dma-ranges`
  of every bus on the way, where it stopped after one, and gives a 64-bit offset, so
  it also answers for a device behind a PCI bridge or in the Pi 5's RP1. The window
  ends where the RAM does, Emu68's own regions (RTG memory, the camera buffer, the
  zone of `cma.resource`) included; it used to be the bus's record as it stands. A
  driver whose device takes 32-bit addresses tests the sum itself.
- **`CDT_GetRegAddress()`, before `DT_GetBaseAddressVirtual()`, answers `NULL` where it used to answer an address
  the 68k cannot use** (`devtree.h`). It now goes through every bus up to the root,
  where it stopped after one. On a Pi 5 it gave a PCI address for a device in the
  RP1; on a Pi 4 and CM4, whose Emu68 rewrites only `/soc` and `/scb`, it gave the
  ARM's address for a device under any other bus, such as the SD controller. The
  addresses of the devices our drivers use on a Pi 3, Pi 4 and CM4 are the same
  as before. On a Pi 5 it finds the devices of the SoC and the RP1 on Emu68 26.0 too,
  which does not set `guest-ranges`.
- **`DT_GetInterrupt()` is gone** (`devtree.h`). It took any interrupt controller for
  a GIC, and gave a wrong number for the devices in the Pi 5's RP1 and for every
  device of a Pi 3. A driver takes its interrupt with `CDT_GetInterrupt()` and
  `intline.h` instead (below).
- **`dma_addr_reachable()` says no when `dma_mem_init()` found no RAM**
  (`dma_mem.h`). It used to take any address above 2 MiB for reachable, which was
  a guess. The caller now uses a bounce buffer, as it does for other memory that
  devices cannot reach.
- **The timing calls take the clock as their first argument** (`timing.h`, `iomem.h`,
  `bcm_gpio.h`): `get_time()`, `delay_us()`, `delay_ms()`, `mmio_poll_timeout()` and
  `gpioSetPullBcm2835()` take a `const struct clock *`. They used to read the Pi's
  system timer at a fixed address, which is right only as long as Emu68 maps it there.
  A driver looks its clock up once, with the new `CDT_GetClock()`, and keeps the
  structure.
- **The probes of `perf.h` read the clock from `struct perf`,** whose first member
  points to it. `PERF_T0()` and `PERF_T0_IF()` take the `struct perf` first, and
  `lock_prof_init()` takes the clock. `PERF_ADD()` and the rest are unchanged.
- **`timing.h` no longer includes `errors.h`.** A file that uses its codes includes it.
- **`debug_putch()` is gone from `debug.h`.** `debug_vprintf()` prints a format and a
  `va_list`, which is what it was used for. `debug.h` no longer includes `format.h`.
- **`DT_OpenSymbol()` is removed** (`devtree.h`). It found a node by its label in
  `/__symbols__`, which are names for overlays: a tree need not have them, and they do not
  say whether a driver may take the node. `CDT_FindKeyByCompatible()` replaces it.
- **`PIN_RGMII_MDIO` and `PIN_RGMII_MDC` are gone from `bcm_gpio.h`.** They say how the
  Ethernet PHY of a Pi 4 is wired, so they are `genet.device`'s now, their only user.

## New APIs

- **`dma_mem.h`: `dma_mem_find_window()` and `dma_mem_limit()`** keep of Emu68's RAM what one
  device reaches, before its DMA pool is made. The pool then gives only such memory, and
  `dma_addr_reachable()` says no to the rest, which the driver copies through a bounce buffer.
- **`devtree.h`: `DT_DMA_WINDOW_ALL`**, the initial value of a `struct dt_dma_window` for a
  question that an older library may leave unanswered.
- **The test library has what a driver with DMA needs** (`logic_dma_exec()`, see
  `testing/README.md`): the Exec functions under the DMA pools, a `Wait()` in which a model of
  the device works, and a check of every cache operation's address. The fake Exec also has
  semaphores.
- **`devtree.h`: `CDT_GetClock()`** finds the clock of the machine: the 1 MHz system timer
  of a Pi, on every Emu68, the Pi 5's beta included, or the HPET of a PC. The HPET has
  been tested on the build host only, and needs an Emu68 that sets `guest-ranges`.
- **`devtree.h`: `CDT_GetDebugPort()`** tells where Emu68 takes the bytes for its log.
  `debug.h` and the test library ask it, so debug output keeps working if Emu68 moves
  the port. Release builds print nothing and do not change.
- **`scripts/address-literal-check.py`** refuses a peripheral's address in the source of
  a component. The driver stack's build runs it over every component before it compiles
  them. A mask or another number of that size is listed, with the reason, in the
  component's `address-literals.txt`.
- **`devtree.h`: `CDT_FindKeyByCompatible()`** finds nodes by what they are compatible
  with, one after another, and passes over those whose `status` says that a driver
  may not take them. An argument turns that test off, for a device that works
  although the Pi's firmware marks it `disabled` because Linux does not use it.
  **`CDT_IsAvailable()`** is the test alone, for a node found by its alias.
- **`devtree.h`: `CDT_GetCompatible()`** gives the names in a node's `compatible` list one
  by one, for code that makes the name of a driver module from each.
- **`devtree.h`: `CDT_GetBusAddress()`** gives the 68k address of a block on a
  bus, for example of the window a PCI host bridge opens.
- **`devtree.h`: `CDT_GetInterrupt()`** finds the interrupt controller that a
  node's interrupt arrives at, and the cells that name the interrupt there. It reads
  `interrupts` and `interrupts-extended`, goes through the `interrupt-map` of every
  bus on the way, and works with any controller: a GIC, the one of a Pi 3, the Pi 5's
  RP1. **`CDT_GetPCIInterrupt()`** does the same for INTA to INTD of a PCI host
  bridge, whose devices have no node.
- **`devtree.h`: `CDT_GetGicNumber()`** converts such an interrupt to the number
  `gic400.library` takes, or -1 if the controller is no GIC. `intline.h` uses it
  where `gic400.library` serves; it goes together with that fallback.
- **`intline.h`** hangs an interrupt server on an interrupt of the device tree, through
  `interrupt.library` on an Emu68 that carries it and through `gic400.library` on every
  other: `int_service_open()`, `int_line_resolve()`, `int_line_add_server()`,
  `int_line_rem_server()`, `int_service_close()`. It is a header alone, and a program
  that includes it needs the headers of both libraries.
- **`devtree.h`: `CDT_GetMemoryRegion()`** finds a block of RAM that Emu68 keeps back:
  the zone of `cma.resource`, the RTG card's memory or the camera's buffer. It tells
  where the block is, how large, and whether the 68k sees it uncached or
  write-through. It looks for a node of `/reserved-memory` that is compatible with
  the given name, which a later Emu68 will have, and reads `/emu68` if there is none.
  `CDT_GetEmu68Range()` stays as it was.
- **`devtree.h`: `CDT_IsPinFree()` and `CDT_IsDMAChannelFree()`** tell whether a driver
  may take a pin of a GPIO controller or a channel of a DMA controller, or whether
  Emu68 or the Pi's firmware uses it. No released Emu68 marks its pins and channels
  yet, so for those the answer is always yes. The channels that the firmware keeps
  are marked today.
- **`devtree.h`: `CDT_GetReference()`** reads a property that refers to other nodes, such as
  `gpios`, `clocks` or `phy-handle`: it returns the other node and the arguments for it, entry
  by entry.
- **`devtree.h`: `CDT_FindDMARange()`** finds the window that contains a buffer and gives DMA
  addresses of at most the number of bits that the device supports.
- **`devtree.h`: `CDT_HasGuestRanges()`** tells whether Emu68 marks its tree as one
  whose root addresses are all 68k addresses. No released Emu68 does yet. The other
  calls ask it themselves and work with either kind of tree.
- **`emu68_features.h`: `emu68_probe_version()`** tells whether this Emu68 is 26.0 or newer,
  the oldest the driver stack supports. **`emu68check VERSION`** gives the
  installer the answer, and **`emu68check GIC400`** tells it whether the
  `gic400.library` in memory is Emu68's own.
- **`types.h`: `bus_addr_t`,** 64 bits wide, names an address as a device on the bus
  uses it. On a Pi 5 that is not the 68k's address of the same memory.
- **The test harness compiles device trees** (`emu68test`, the fixture `tree_blobs`). The
  trees of the CM4, the PI5 and a Pi 3, in today's form and the new one, are installed
  with it, so a driver's own tests can use them.

## Fixes

- **`delay_us()` and `delay_ms()` could wait for 71 minutes** (`timing.h`), if the task was
  held up at the moment the 32-bit time wrapped, which it does that often.

---

# Release notes - emu68-common 2.10.0

Changes since 2.9.0.

---

## New APIs

- **`reset_guard.h`: `reset_guard_ack()`** reports a deferred keyboard reset as
  done without marking the driver quiesced, so a `ColdReboot()` that follows
  still runs its `prepare()`. Ctrl-Amiga-Amiga on a USB keyboard takes that
  route: Neptune's hid.class and bootkeyboard.class run keyboard.device's reset
  handlers themselves and then call `ColdReboot()`, which restarts the 68k
  alone. A driver that answered the keyboard with `reset_guard_done()` at once,
  counting on the whole Pi to restart, skipped its quiesce there.
  `vchiq.device` did, and is rebuilt.
- **`drv_timer.h`: `drv_timer_arm_us()`** arms the timer in microseconds, for
  intervals below the millisecond `drv_timer_arm_ms()` can express.
  `nvme.device` uses it to look for completions when it runs without an
  interrupt. Each expiry still costs a CIA interrupt and a task switch, tens of
  microseconds, so very short intervals spend a lot of CPU.

---

# Release notes - emu68-common 2.9.0

Changes since 2.8.0.

---

## New APIs

- **`devtree.h`: `DT_IsCompatible()`** tells whether a device-tree node is
  compatible with a name. A node's `compatible` property is a list of strings,
  most specific first, such as `"brcm,bcm2711-gpio", "brcm,bcm2835-gpio"`, and
  the call matches any whole entry. A driver that compared the property as one
  string saw only the first entry, so it missed a node that names its chip
  second.
- **`bcm_gpio.h`: `gpioSetPullBcm2835()`** sets a pin's pull resistor on the
  BCM2835 family (Pi 3, CM3, Zero 2 W and older), which does it through
  different registers than the BCM2711. No driver uses it yet and it has not
  run on such a board.

## Fixes

- **`gpioSetPull()` changes the pull resistor.** The register block in
  `bcm_gpio.h` was 24 bytes short before the BCM2711's pull registers, so the
  call wrote reserved registers and every pin kept the pull the Pi's firmware
  had given it. `genet.device`, which sets the pulls of its management pins
  this way, is affected and is rebuilt.

---

# Release notes - emu68-common 2.8.0

Changes since 2.7.0.

---

## New APIs

- **`perf.h`: sampled probes** for a path too hot to time on every pass, where
  reading the timer, about half a microsecond on a CM4, would distort the
  result. `PERF_T0_IF()` and `PERF_ADD_IF()` time a stage only while a condition
  holds, such as a flag the driver sets on every Nth pass;
  `PERF_ADD_HIST_IF()` also bins the stage's time in a `perf_hist`. Both ends of
  a probe evaluate the condition, so it must not change between them. Like the
  other probes, they time nothing below the `PROFILE` tier. Existing probes are
  unchanged.

---

# Release notes - emu68-common 2.7.0

Changes since 2.6.0.

---

## New APIs

- **`bitops.h`: atomic bit operations** on a word that several tasks change:
  `set_bit()`, `clear_bit()`, `test_and_set_bit()`, `test_and_clear_bit()` and
  `test_bit()`, with Linux's names and arguments. Each change is one `bset` or
  `bclr`, which no task switch or interrupt splits on the one 68k, and the
  `test_and_*` forms take the old value from the same instruction. Written in C,
  a test-and-change is a read and a separate write, and a bit another task changed
  in between was lost. They come from `nvme.device`, which used them first.
  m68k only.
- **`bitcheck`** (`tools/`, not installed) proves them on every bit, under vamos
  in `tests/run.sh host` or on an Amiga.


## Fixes

- **`reset_guard_remove()` refuses while a reset is under way:** once the
  keyboard's warning has come, or `ColdReboot()` has entered the guard, it
  returns FALSE and the device stays resident. An expunge during a
  `C:Reboot` used to unhook the guard and let the driver free itself while
  the rebooting task was still running its `prepare()`. `struct reset_guard`
  grew by a byte, so drivers that embed it are rebuilt.

---

# Release notes - emu68-common 2.6.0

Changes since 2.5.0.

---

## New APIs

- **`reset_guard_set_defer()` and `reset_guard_done()`: a deferred
  Ctrl-Amiga-Amiga path for drivers that filesystems sit on.** With a defer
  callback set, the keyboard reset handler calls it instead of `prepare()`
  and reports nothing; the driver keeps serving I/O, quiesces from its own
  task once the filesystems have written their data, and then calls
  `reset_guard_done()`. A driver that shut down inside the handler cut off
  filesystems such as PFS3, which flush from their own task after their
  handler ran: their writes never completed, the keyboard waited its full
  10 s, and the data was lost. The `ColdReboot()` path is unchanged.
  `struct reset_guard` grew, so drivers that embed it are rebuilt.
  `reset_guard_can_wait()` tells a deferred driver's `prepare()`, which then
  runs on the `ColdReboot()` path only, whether it was called from a task that
  may wait (`C:Reboot`) or from an interrupt or `Disable()`.
- **`_IsMinListEmpty()`** in `minlist.h`: the empty test for a `MinList`
  without casting it to `struct List`, which breaks strict aliasing.

## Changes

- **Device-tree cells are read with `be32()` everywhere.** They are big-endian:
  `DT_GetNumber()` now takes `const __be32 *`, the same type as `const u32 *`,
  so callers build unchanged, and the other device-tree helpers, the
  `dcache-range-ops` probe in `emu68_features.h` and the DMA memory's reading
  of `/memory`'s `reg` convert their cells the same way. A caller that reads cells
  itself converts them with `be32()` too. On m68k all of it compiles to the same
  code as before; on a little-endian host the values come out right.

---

# Release notes - emu68-common 2.5.0

Changes since 2.4.0.

---

## New features (new APIs / build)

- **`byteorder.h` works on either byte order.** `le16`/`le32`/`le64` swap on a
  big-endian CPU and do nothing on a little-endian one, so code that uses them
  can also be built for a little-endian host, for example to run a component's
  logic tests natively. On m68k they compile to the same code as before.
- **`be16`/`be32`/`be64`** for big-endian data, the mirror of the above: free
  on m68k, a swap on a little-endian host.
- **`__be16`/`__be32`/`__be64`** in `types.h`, beside the `__le` types, to name
  the byte order of a field in a wire or register layout.

---

# Release notes - emu68-common 2.4.0

Changes since 2.3.0.

---

## New features (new APIs / build)

- **A common test harness for the stack's components**, in `testing/`
  (`testing/README.md`). A component's test suite builds on it instead of
  carrying its own copy:
  - **`emu68test`, a Python package** for the host side of a pytest suite: the
    Amiga through amimcp (commands, uploads with read-back, background jobs,
    reboots), the install of a build with the machine's own files kept for a
    restore, the debug log, baselines, the run's report, a build's flavour,
    kernel-doc and complexity gates (a suite may set its own limits), traceability, and a pytest plugin with the
    options and fixtures the suites share. Installed to
    `share/emu68-testing/`.
  - **`Emu68Common::kv`** (`<emu68test/kv.h>`): the `key=value` output grammar
    of a test program on the Amiga, with checks and return codes, which the
    package reads. A program that links it is no longer ended by libnix's own
    Ctrl-C check: it looks for Ctrl-C itself and ends with its verdict.
  - **`Emu68Common::logic`** (`<emu68test/logic.h>`) and
    **`emu68_logic_program()`**: a component's own sources built as an m68k
    program and run on the host under vamos. It gives the code fake exec and
    utility bases that record `Signal()`, `PutMsg()` and `ReplyMsg()`, can fail
    allocations, and end the run on a call the program does not model.
- **`tests/run.sh host`** tests the harness itself, and runs `memcheck` and
  `prefscheck` under vamos. It needs no Amiga.

Nothing changes for a driver that does not use the harness: the `common`
library and its headers are as in 2.3.0.

---

# Release notes - emu68-common 2.3.0

Changes since 2.2.1.

---

## New features (new APIs / build)

- **`prefs.h` now reads a whole prefs file.** `prefs_open()`, `prefs_next()` and
  `prefs_close()` go through an `ENV:` file a setting at a time, opening
  `dos.library` themselves, so a driver needs no base of its own. `prefs_open()`
  refuses a bare Task, which cannot use `dos.library`.
- **`prefs_bool()` and `prefs_number()` read a value.** `prefs_bool()` takes on,
  yes, true, 1 and off, no, false, 0 in any case. `prefs_number()` takes a whole
  decimal number within a range, so `12abc` and a number too big for a `LONG`
  are refused, where `StrToLong()` accepts the first and reports -1, which is
  true, for no number at all.
- **`strfit()` in `strutil.h`** copies a string whole or not at all, for values
  such as file names, where a first part cut off is a different name.
- **`drv_timer_wait()` sleeps until a signal or a timeout** on a timer held
  open, and always collects its request.
- `tools/prefscheck.c` proves all of this on m68k, as `memcheck` does for
  `memmove`. It is not installed.

## Fixes

- **`drv_timer_cancel()` clears the timer's signal.** Cancelling replies the
  request, and that signal stayed set, so the next wait on the same timer could
  take it for its own timeout. Code that clears it by hand after a cancel can
  stop doing so.

---

# Release notes - emu68-common 2.2.1

Changes since 2.2.0.

---

## Fixes

- **`memmove` no longer damages data moved down by less than 64 bytes.** A few
  bytes near the end of the move could come out wrong, depending on the length
  and the distance. Any program built against an earlier version keeps the
  fault until it is rebuilt.

## Performance

- **`memmove` is much faster moving overlapping data up in memory**, as it now
  moves longwords and `movem.l` blocks at any alignment: 1 MiB moved up by a few
  bytes takes 0.18 ms, where a distance that was not a multiple of four took
  5.9 ms, a byte at a time. Short moves cost about what `memcpy` does.

---

# Release notes - emu68-common 2.2.0

Changes since 2.1.0.

---

## New features (new APIs / build)

- `emu68_sfd_headers()` takes `FD_DIR <dir>`: it then also generates each SFD's
  FD file there, `<base>_lib.fd` as in the NDK. Without it nothing changes.

---

# Release notes - emu68-common 2.1.0

Changes since 2.0.0.

---

## New features (new APIs / build)

### `devtree.h`: DMA addresses from `dma-ranges` (`DT_GetDmaAddress`, `DT_GetDmaWindow`)

`DT_GetDmaAddress(DeviceTreeBase, node, phys, len, &dma)` gives the address a
device uses to reach CPU memory by DMA, translated through the `dma-ranges` of
the node's parent bus (on the Pi 4, `/soc` maps the lowest GiB at
`0xC0000000`). It fails if the bus has no `dma-ranges` or no record covers the
whole span. `ranges` and `dma-ranges` share one record walker, so
`DT_GetBaseAddressVirtual` is unchanged in behaviour.

`DT_GetDmaWindow(DeviceTreeBase, node, phys, len, &dma, &cpu_start, &cpu_end)`
does the same and also returns the window the translation came from: the CPU
physical bounds `[cpu_start, cpu_end)` of the `dma-ranges` record that matched.
Every CPU address in the window is reachable by the device at the same offset,
so after translating one buffer a driver tests the others against the window
and adds `dma - phys`, with no further lookups. On the Pi 4 the window is
`[0, 0x40000000)` at `+0xC0000000`; on the Pi 3 it is `[0, 0x3F000000)` at the
same offset. The end is `0xFFFFFFFF` when the record reaches past 4 GiB, and an
empty `dma-ranges` (everything mapped one to one) gives `[0, 0xFFFFFFFF)`.

### `devtree.h`: node labels (`DT_OpenSymbol`)

`DT_OpenSymbol(DeviceTreeBase, label)` opens the node `/__symbols__` gives a
label (the names overlays use, such as `vchiq` or `xhci`), for nodes that no
`/aliases` entry names. It shares its lookup with `DT_GetAlias`.

### `devtree.h`: Emu68's memory carve-outs (`DT_GetEmu68Range`)

`DT_GetEmu68Range(DeviceTreeBase, name, &base, &size)` reads one of Emu68's
memory carve-outs, the `<base size>` properties of `/emu68` (`vc4-mem`,
`unicam-mem`). It fails when Emu68 does not set that one. (The uncached CMA block
is a node of its own, `/emu68/cma`, with its allocator in `cma.resource`.)

### `dma_mem.h`: give large arenas back (`dma_pool_shrink`)

`dma_pool_shrink(pool)` returns to Exec every arena grown for one large request
that is empty again. A pool keeps its arenas otherwise, and as sizes change a
small request splits a large arena and the next large request grows a new one.
It is a call, not automatic: only a driver whose large buffers come and go wants
it, and nothing changes for the others.

### `bits.h`: `ARRAY_SIZE`, `CONTAINER_OF`, `umin`/`umax`

`ARRAY_SIZE(a)` counts an array's elements, `CONTAINER_OF(pointer, type, member)`
gives the structure that holds a member (a list node, an embedded request), and
`umin()`/`umax()` are the unsigned twins of `min()`/`max()`.

### `drv_waitq.h`: wait for a condition under a lock, with a timeout

`drv_wait_event(wq, SysBase, lock, pred, a, b, timeout_ms)` sleeps with the caller's
`SignalSemaphore` released until `pred(a, b)` holds or the timeout passes;
`drv_wake_up_all()`, called under the lock by whoever changes the state, wakes every
waiter to re-check. A condition that already holds costs nothing. A wait that sleeps
creates a message port (its signal, never `SIGF_SINGLE`) and sends a copy of the
queue's `timerequest` to it as the timeout: `timer.device` opens once, at the first
wait that sleeps, and `drv_waitq_cleanup()` closes it. Caller-owned state, ROM-safe.
Moved here from the vchiq component (vchiq.device and videocore.codec use it).

### `hw_claim.h`: one driver at a time on hardware without a PCI owner field

`hw_claim_take(SysBase, &claim, name)` reserves hardware that has no owner field
of its own (a PCI board has `PRM_BoardOwner`) by putting a public semaphore of that
name on the system list; it fails while another driver holds the name.
`hw_claim_release()` takes it off again and leaves a claim not held alone. Drivers
for the same hardware - different binaries, from ROM or disk - agree only on the
name; the devicetree node name serves. Caller-owned state, ROM-safe. Both xhci
drivers use it for the onboard controller.

## Build & tooling

### `emu68check BSDSOCKET`, `OPENPCI` and `LSPCI`: whose file is installed

The installer probe gains three queries. Each reads an installed file, without loading
it, and returns 0 when it is the stack's own, 5 when it is another one and 10 when there
is none. `BSDSOCKET` looks for lwip-amiga's `lwip-amiga x.y` release string in
`LIBS:bsdsocket.library`; the driver stack's installer uses it to skip the "replace your
stack?" question on an update and to default the TCP/IP choice to what is installed.
`OPENPCI` and `LSPCI` look for `bcmpcie` in `LIBS:openpci.library` and `C:lspci`, which
only the stack's own builds open; the installer asks before replacing another one (a
real PCI board's).

### SFD headers (`emu68_sfd_headers`)

`emu68_sfd_headers(<target> [ALL] OUTPUT_DIR <dir> SFD <file>…)` generates the
`clib/`, `inline/`, `pragmas/` and `proto/` headers of each SFD with sfdc and makes
`<target>` the custom target that builds them; it finds sfdc itself. Headers are named
after the SFD file without `.sfd` and without the NDK's `_lib` suffix
(`foo_lib.sfd` gives `proto/foo.h`). It replaces the
`GenerateSfdHeaders.cmake` copy each library carried: gic400.library, bcmpcie.library and
the vchiq component use it now.

### devicetree.resource headers from the toolchain image

`<proto/devicetree.h>` and its clib/inline headers now come with the toolchain image
(amiga-build-container, generated there from the upstream SFD at a pinned commit), on
the compiler's default include path. The library no longer finds or links a
`devicetree` CMake package, and the exported `Emu68CommonConfig.cmake` no longer
looks for one: consumers of `Emu68Common::common` need nothing extra.

## Improvements / fixes

- **`drv_task_exit()` returns in Forbid**, which ends with the task. The join
  sees the slot clear and the expunge may free the code at once; before, a
  joiner of equal or higher priority could run in between and free code the
  exiting task was still executing. Callers already return right after it
  (every in-tree one does); nothing else changes.

---

# Release notes — emu68-common 2.0.0

Changes since 1.9.1.

---

## Breaking changes

### Helpers that call Exec take the caller's `SysBase`

Nothing in emu68-common reads the Exec base from address 4 any more (on PiStorm
that read is an Amiga-bus cycle, ~1.5 µs). Every helper that calls Exec now gets
the base from its caller. Where a context struct exists the base is stored in it
once, so later calls on that context need no new argument:

| Changed signature | Stores the base in |
|---|---|
| `dma_mem_init(ctx, SysBase)` | `ctx`; `dma_pool_create()` copies it into the pool, which covers `dma_alloc`/`dma_zalloc`/`dma_free` |
| `slab_cache_init(cache, SysBase, meta_pool, dma_pool, ...)` | `cache`, for `slab_grow`/`slab_alloc`/`slab_cache_destroy` |
| `reset_guard_install(rg, SysBase, prepare, user, name)` | `rg`, for the reset handlers and `reset_guard_remove` |
| `drv_timer_open(t, SysBase)` | `t`, for the other `drv_timer_*` calls |
| `drv_task_spawn(SysBase, ...)`, `drv_task_join(SysBase, ...)`, `drv_task_exit(SysBase, ...)`, `drv_unit_msgport_init(SysBase, unit)` | — (argument) |
| `emu68_probe_dcache_range_ops(SysBase)`, `emu68_has_dcache_range_ops(SysBase)` | — (argument) |

`memory.h` and `debug.h` no longer fall back to `$4` when the includer has not
bound `EXEC_BASE_NAME`: an Exec call without a `SysBase` in scope is now a
compile error rather than a silent bus read.

### Device-tree helpers take the resource base (`devtree.h`)

The helpers no longer open `devicetree.resource` themselves. The caller opens it
once and passes it as the first argument, e.g. `DT_GetAlias(DeviceTreeBase, alias)`.

- `DT_GetBaseAddressVirtual(DeviceTreeBase, key, index)` takes the node's open key
  and the index of the `reg` record, instead of a path.
- `DT_GetPropertyValueULONG()` loses its `check_parent` argument.
- `DT_TranslateAddress()` and `DT_GetBaseAddress()` are removed.

### Debug output no longer uses debug.lib

`Kprintf` and friends format with emu68-common's own formatter (below) instead
of `RawDoFmt`, so the pistorm backend makes no Exec call at all. The serial
backend calls Exec's `RawPutChar` itself instead of linking debug.lib — output
still goes wherever `kprintf` output goes, so Sashimi and the like keep working:
`-ldebug` and the `__divsi3` glue (`cmake/emu68_debug_serial_glue.c`) are gone,
and serial builds now pass the ROM check like the others. `debug.h`'s byte sink is renamed
`putch` → `debug_putch`, for the few callers that feed it to a formatter
themselves.

### Formatting follows C's argument rules; `_SNPrintf` returns C's value

Debug output and `_SNPrintf`/`_VSNPrintf` no longer follow `RawDoFmt`'s rule
that an argument is 16-bit unless the directive says `l`: every argument is one
32-bit cell, so a bare `%d`, `%u` or `%x` now reads the same value as `%ld`/`%lu`/`%lx`.
`%p` is new (8 hex digits); `%b` (BCPL string) is gone.

`_SNPrintf`/`_VSNPrintf` now return what C's `snprintf` returns: the length of
the whole string without the terminating NUL (it used to count the NUL). No
in-tree caller uses the value.

---

## New features (new APIs / build)

### One printf engine, without Exec (`format.h`)

The stack's formatter, used by the debug printers, `_SNPrintf`/`_VSNPrintf`, and
lwip-amiga's log, diag and `vsyslog` output (which had a copy of its own):
`%[-][0][width][.prec][h|l|z]{d i u x X c s p %}` with C argument rules, no Exec
call and no writable data — interrupt-safe, ROM-safe, no `SysBase` needed.

- `fmt_vformat(putch, out, fmt, va_list)` and `fmt_aformat(putch, out, fmt,
  const ULONG *args)` stream the result to a callback, taking arguments from a
  `va_list` or from an array of 32-bit cells (the AmigaOS `vsyslog`/`VPrintf`
  convention).
- `_SNPrintfArgs(buf, size, fmt, args)` is the array counterpart of `_SNPrintf`.

### `memcpy` and `memset`: one asm routine each, callable from interrupts

`memcpy` (was a `CopyMem` wrapper) and `memset` (was C size buckets) are now
one asm routine each, shaped for the Emu68 JIT: a longword loop below 64
bytes, `movem.l` blocks from there, any alignment (68020+). Both are roughly
twice as fast on small sizes and faster than `CopyMem` at every size, e.g.
`memcpy` 8 B 142 → 67 ns, 1448 B 353 → 229 ns.

They make no Exec call and own no writable data, so `memcpy`, `memset` and
`memmove` (which forwards to `memcpy` when the regions don't overlap) are
interrupt-callable and ROM-safe. Consumers pick this up without a source change.

### `strcmp`, `atoi`, `strcpy`

Alongside `strlen`/`strncmp`/`strlcpy`, so a `-nostdlib` module needs no libc for
them.

### `iomem.h`: relaxed MMIO accessors

`mmio_read32_relaxed` / `mmio_write32_relaxed` are the plain volatile access
without the trailing `emu68_barrier()`. MMIO accesses stay in program order
among themselves but are not ordered against normal memory, so the caller
closes a batch of them with one explicit `emu68_barrier()` wherever that
ordering matters, paying one barrier instead of one per access.

### `perf.h`: value histograms beside the timing slots (`perf_hist`)

A `struct perf` slot answers "how long did this stage take" with a count, a sum
and a maximum. Some questions need the shape of the values instead — how many
frames one interrupt finds waiting, how far apart two interrupts are — and there
an average hides precisely the tail that matters.

`struct perf_hist` is a fixed-bucket distribution of a `u32` value, with the
same ownership rules as `struct perf`: the ascending bounds array, the name and
the report prefix are rodata, the buckets live in the caller's context. No
writable globals, so it stays usable from a ROM-able driver.

- `PERF_HIST_ADD(ph, value)` — one bucket increment; compiles out below the
  `PROFILE` tier, exactly like `PERF_ADD`.
- `perf_hist_report(ph)` — prints one line and rezeroes, to be called from the
  component's periodic reporting context beside `perf_report()`. Lives in
  `perf.c` under `DEBUG_SINK`, so, like `perf_report()`, a `PROFILE`-tier
  consumer can call it even when emu68-common itself is built at a lower tier.

The bucket storage is declared at every tier, so a `struct perf_hist` member
costs the same context bytes whatever the build is set to and nothing else in
the surrounding struct moves when the tier changes.

The report line deliberately does *not* follow `perf_report()`'s grammar:

```
[<prefix>] hist <name>: n=<samples> <=<bound>:<count> ... ><last bound>:<count>
```

Empty buckets are omitted, and a histogram with no samples prints nothing.
`scripts/perf-report.py` only matches the `<name>: n=… sum=…us` slot grammar,
so it ignores these lines and a capture carrying histograms reduces exactly as
one without them.

---

## Build & tooling

### Module layout is a linker-script contract

`emu68_module_layout(<target> [WRITABLE])` links a freestanding `.device`/`.library`
through a shared `ldscripts/module.lds`, which states what source order plus
`__attribute__((no_reorder))` only approximated — and stops approximating at all once LTO
re-partitions the TUs: the do-not-execute stub at offset 0 (HUNK has no entry field, so
`LoadSeg()` runs whatever is there), the romtag right after it, `_endOfCode` at the true
end of `.text`, and a link-time `ASSERT` against any writable section, which retires the
`emu68_rom_check()` POST_BUILD gate. `WRITABLE` waives that assert for a module never
placed in ROM; the entry check has no waiver at all, so a stub that wants to do more than
`moveq #-1,d0; rts` must still start with the `moveq`.

### Interrupt servers declare themselves (`intserver.h`)

A server answers with the Z condition code, not D0, and m68k GCC will happily end one
with `move.l (sp)+,dN` — which sets Z from the restored register.
`EMU68_INTSERVER(<name>)` gives a server a section of its own, so
`emu68_isr_z_check(<t> SERVERS <name>…)` can slice it out of the *linked* module and check
the bytes that ship, with LTO on or off. It also rejects a tail call out of the server, a
call as the last thing to touch the CCR, and a server that ships undeclared.

### Link-time optimization

`emu68_enable_lto(<target>)` sets CMake's `INTERPROCEDURAL_OPTIMIZATION`;
`emu68_lto_keep_real_objects(<t> <src>…)` holds a TU back. `EMU68_LTO` defaults to ON and
degrades to a warning where binutils was built without plugin support.

---

## Improvements / fixes

- **`pool_alloc` / `pool_zalloc` / `pool_free` and the LVO-flavour
  `cache_pre_dma` / `cache_post_dma` are now macros** — the Exec call expands in
  the caller, so a file that binds `EXEC_BASE_NAME` to a local `SysBase` cached
  in fast RAM uses it instead of reading `$4` (an Amiga-bus cycle on PiStorm,
  ~1.5 µs) per call. Call sites are unchanged; only taking their address stops
  working, and no in-tree consumer does.
- **Device-tree address translation is done in 64 bits.** A `ranges` record above
  4 GiB was cut to 32 bits and could match the wrong address. A missing `reg`, or
  an address no record covers, now gives NULL instead of an untranslated address.
- **`DT_GetInterrupt()` uses the node's own interrupt parent** (the nearest
  `interrupt-parent` at or above it) instead of the root's.

---

# Release notes — emu68-common 1.9.1

Changes since 1.9.0.

---

## Breaking changes

None.

---

## Build & tooling

- Hardcoded `-m68040` removed — it overrode the toolchain's `M68K_CPU`, so
  non-68040 builds produced 68040 code.

---

# Release notes — emu68-common 1.9.0

Changes since 1.8.0.

---

## Breaking changes

None.

---

## New features (new APIs / build)

### Shared timer helper (`drv_timer.h`)

A `timer.device` (MICROHZ) instance held open across a burst of waits —
`drv_timer_open`, then `drv_timer_sleep_ms` / `drv_timer_arm_ms` /
`drv_timer_consume` / `drv_timer_cancel` / `drv_timer_close` — instead of the
open/close dance per wait. `drv_task_join`'s internal pacing poll now uses it
(no behavior change), and it's available directly to drivers for their own
tick timers.

### `driver_task.h`: unit message-port init and canonical task exit

Two new helpers alongside `drv_task_spawn` / `drv_task_join`:
`drv_unit_msgport_init()` wires up a `Unit`'s embedded message port, and
`drv_task_exit()` is the canonical clear-slot-then-signal-parent exit
sequence. Both replace boilerplate previously duplicated per driver.

### `mmio_poll_timeout()` (`iomem.h`)

Polls a register until it matches a mask, reads back as gone (`0xffffffff`),
or times out. Replaces hand-rolled poll loops of the same shape across the
stack.

### `emu68_features.h`: runtime firmware-capability detection

Two layers over the `/emu68` device-tree node's `dcache-range-ops` property
(u32 capability revision; revision 1 is the contract):

- `emu68_probe_dcache_range_ops()` — the raw three-state probe (present /
  absent / no `devicetree.resource` at all), callable from anywhere;
  `emu68check` is a consumer.
- `emu68_has_dcache_range_ops()` — the driver init gate, so drivers built
  for the `cache_ops.h` inline range-opcode fast path refuse to load on
  firmware that would Line-F trap on it. Under `EMU68_FORCE_LVO_CACHE_OPS`
  it folds to `TRUE`; only the cache-ops consumer components may call the
  wrapper.

The `cache_ops.h` contract changed accordingly: the inline path is no longer
"emitted unconditionally" — rangeops builds must gate device init on the
wrapper, and both flavor settings are now shipped release configurations.

### `emu68check`: capability probe for the installer (new, `tools/`)

The component now also ships a small hosted CLI tool, installed to `C/` of
the stack archives and run by the Install script from the extracted archive
(never copied to `C:`). Query-only, RC-based (dos `RETURN_*` aligned):
`emu68check RANGEOPS` reports the dcache-extension capability — 0 present,
5 absent, 10 not running under Emu68 — and anything else prints usage and
returns 20.

---

# Release notes — emu68-common 1.8.0

Changes since 1.7.0.

---

## Breaking changes

### Debug output is now a sink + cumulative tier, not a flat `DEBUG`/`DEBUG_HIGH` pair

`cmake/Emu68CommonDebugBackend.cmake` is replaced by `cmake/Emu68CommonDebug.cmake`,
and its `emu68_debug_backend_definitions()` macro is renamed
`emu68_debug_definitions()` (`emu68_debug_backend_finalize()` is unchanged). The
per-component `EMU68_DEBUG_HIGH` option is gone; verbosity is now the cache
variable `EMU68_TIER` (`off` | `profile` | `debug` | `trace`, default `debug`), a
cumulative ladder — `profile` defines `PROFILE`, `debug` adds `DEBUG`, `trace`
adds `TRACE` — each with its own printer in `debug.h` (`KprintfP` / `Kprintf` /
`KprintfT`). `DEBUG_HIGH`/`KprintfH` are gone; callers move to `TRACE`/`KprintfT`.
A new `DEBUG_SINK` macro (defined whenever the backend isn't `off`) replaces bare
`DEBUG` as the formatter's own gate, decoupled from the tier macros that gate the
printers — this is what lets `perf.c`'s reporter stay linkable from a
higher-tier consumer even when this component itself is built at tier `off`.

Every component that logs must switch from `emu68_debug_backend_definitions()`
to `emu68_debug_definitions()`, and from `DEBUG_HIGH`/`KprintfH` to
`TRACE`/`KprintfT`. With `EMU68_TIER` left at its default (`debug`), output is
unchanged for existing `Kprintf`/`KASSERT` call sites — only the verbose tier
needs the rename.

A new `emu68_tier_at_least(<out> <rung>)` CMake predicate is exported for
components that must gate something the compile definitions alone can't reach
(e.g. wiring a third-party submodule's own log switches to our tiers).

---

## New features (new APIs / build)

### Per-stage timing framework (`perf.h`, `perf.c`, `scripts/perf-report.py`)

An instance-based profiling facility for throughput work: a component embeds a
`struct perf` (name table + counter array) in its own unit/device context — no
writable globals, so it stays usable from ROM-able drivers — and brackets a code
stage with `PERF_T0(var)` / `PERF_ADD(&inst, SLOT, var)`, sampling the BCM 1 MHz
timer. `perf_report(&inst)` prints every active slot as a delta since the last
report and rezeroes it; call it from the component's own periodic context.
Probes compile to nothing below the `PROFILE` tier. `scripts/perf-report.py`
reduces serial captures into per-slot n/s, µs/event and %-of-wall-clock tables,
with multi-instance and steady-state-window support. A lock-profiling facility
(`lock_prof_*`) samples an Exec `SignalSemaphore`'s held time, wait time, and
outermost-hold depth, reported alongside the instance timing slots — drives
lwip-amiga's core-lock instrumentation.

### Driver task + preferences helpers

Shared helpers for spawning and joining a driver's worker task (`drv_task_spawn` /
`drv_task_join`) and for reading a driver's `ENV:` preferences file, factoring out
boilerplate the individual drivers previously each carried.

### `strlen()` / `strlcpy()` freestanding primitives

`strutil.h` / `textutil.c` gain a standard `strlen()` and BSD `strlcpy()`
(bounded copy, always NUL-terminates, returns `strlen(src)` so truncation shows
as a return `>= size`), for the same reason `strncmp()` was added in 1.7.0: the
`-nostdlib` tree has no libc to supply them.

---

## Improvements / fixes

- **DMA allocation is now thread-safe** — the `dma_mem` region pool guards its allocation
  path so concurrent allocators can't corrupt its free lists.
- **`perf-report.py` handles captures with no per-line timestamps** — these no longer
  collapse the wall-time computation; it falls back to a fixed per-window interval.

---

# Release notes — emu68-common 1.7.0

Changes since 1.6.0.

---

## Breaking changes

### `_Strncmp()` removed — use standard `strncmp()`

`strutil.h` no longer declares the bespoke `_Strncmp(CONST_STRPTR, CONST_STRPTR,
LONG)`; `textutil.c` now defines a standard `strncmp(const char *, const char *,
__SIZE_TYPE__)` instead, matching `<string.h>`'s signature so third-party code
(the `nvme.device` `mounter` submodule) calling `strncmp` directly links against
it without a shim. `_Stricmp`/`_Strnicmp` are unchanged. Callers must switch from
`_Strncmp(s1, s2, len)` to `strncmp(s1, s2, len)`.

---

## New features (new APIs / build)

### DMA cache maintenance + inline fast path (`cache_ops.h`)

A new header wraps Exec's `CachePreDMA`/`CachePostDMA` — patched by
`68040.library` (embedded in the Emu68 image, the pair is atomic) to emit a
private LINE-F range opcode that Emu68 JIT-compiles to a per-64-byte-line `dc`
loop closed by one `dsb sy` — with an inline fast path that emits that opcode
directly from the caller, skipping the exec LVO round-trip (~3 JIT dispatcher
transitions + block-exit state flushes per call, the dominant cost for small
ranges):

```c
void cache_pre_dma(APTR addr, ULONG len, ULONG flags);   // DMA_ReadFromRAM / DMAF_NoSync
void cache_post_dma(APTR addr, ULONG len, ULONG flags);
```

A buffer the device writes needs both ops — clean+invalidate before it is armed
to hardware, invalidate after DMA — and never just the post op: a dirty line at
DMA time corrupts the payload by eviction or by the post-invalidate itself
(Cortex-A executes `dc ivac` on a dirty line as clean+invalidate). The private
`DMAF_NoSync` flag (bit 4) suppresses the opcode's trailing `dsb sy` so a batch
of ops pays one barrier instead of one per op — either every op but the last
carries the flag, or every op carries it and the batch is closed with one
`emu68_barrier()` (see below).

Define `EMU68_FORCE_LVO_CACHE_OPS` (or the new CMake option below) to route
through the plain exec LVO instead, for an Emu68 build that doesn't yet have the
private range opcode.

### Shared Emu68 barrier primitive (`barrier.h`, `emu68_barrier()`)

Extracted from `cache_ops.h` (previously the DMA-only `emu68_dma_sync()`) into
its own header, since the same NOP-becomes-`dsb sy` Emu68 JIT trick is also what
`iomem.h`'s MMIO accessors need for read/write ordering. `iomem.h`'s six MMIO
helpers now call `emu68_barrier()` instead of a bare `asm volatile("nop")` — see
*Bug fixes* below.

### `EMU68_FORCE_LVO_CACHE_OPS` CMake option

A new installed CMake module (`Emu68CommonCacheOps.cmake`, auto-included by
`find_package(Emu68Common)`) exports `emu68_cache_ops_definitions()`, mirroring
`EMU68_DEBUG_BACKEND`'s propagation pattern. Default `OFF` (the inline fast
path); the driver stack's CI sets it `ON` because it builds against a released
Emu68 that lacks the private range opcode, while local builds against a patched
Emu68 keep the optimization.

---

## Bug fixes / Improvements

### `iomem.h` MMIO barriers gained a missing memory clobber

The six `mmio_read/write{8,16,32}` helpers' ordering NOPs now go through
`emu68_barrier()` (`asm volatile("nop" ::: "memory")`) instead of a bare
`asm volatile("nop")`, so the compiler can no longer reorder unrelated memory
accesses across the hardware barrier.

---

# Release notes — emu68-common 1.6.0

Changes since 1.5.0.

---

## Breaking changes

### `mem_zero()` removed — use standard `memset()`

The entire hand-rolled `mem_zero*` family is gone from `memory.h` (`mem_zero`, the
`mem_zero_asm_clr1`/`clr4`/`movem` size buckets, `mem_zero_align_long`,
`mem_zero_tail`, `mem_zero_asm_movem_impl`, and the `MEM_ZERO_*` thresholds).
Callers must switch to the standard `memset(dst, 0, n)`.  The asm helper file was
renamed `memzero_movem.S` → `memset_movem.S` and now takes a broadcast fill value.  In-tree consumers (`dma_zalloc`, `slab_zalloc`, `pool_zalloc`,
`reset_guard_install`) were updated.

### emu68-common no longer hard-codes `-DDEBUG`

The common library used to compile with `-DDEBUG` unconditionally.  Debug output is
now selected through the new stack-wide backend (see below); components opt in via
`emu68_debug_backend_definitions()` / `emu68_debug_backend_finalize()` (or the
stack top-level build) instead of defining `DEBUG` themselves.

---

## New features (new APIs / build)

### Freestanding C runtime memory primitives (`memset`/`memcpy`/`memmove`/`memcmp`)

`memory.h` now declares — and the new `src/memory.c` defines — the four memory
primitives the compiler may synthesise out of ordinary loops and aggregate
init/assignment.  These must exist as real symbols because the drivers are built
`-ffreestanding -nostdlib` with no libc:

```c
void *memset(void *dst, int c, __SIZE_TYPE__ n);
void *memcpy(void *dst, const void *src, __SIZE_TYPE__ n);
void *memmove(void *dst, const void *src, __SIZE_TYPE__ n);
int   memcmp(const void *s1, const void *s2, __SIZE_TYPE__ n);
```

`memset` is the asm-optimised byte fill (the generalised former `mem_zero`);
`memcpy`/`memmove` route through Exec `CopyMem` (with an in-house descending copy
for the rare overlapping `dst > src` case, since `CopyMem` is not overlap-safe);
`memcmp` is a long-at-a-time compare with a byte tail.  The length type is the
compiler's `__SIZE_TYPE__` (the builtin `size_t`) named directly rather than via
`<stddef.h>`, so the header stays compatible with TUs that redefine `size_t`
(e.g. `emu68-pcie-library`'s `u64 size_t`).  `memory.c` is built
`-fno-builtin -fno-tree-loop-distribute-patterns` so its own copy/fill/compare
loops are not rewritten into self-referential calls.

### Stack-wide debug output backend (`EMU68_DEBUG_BACKEND`)

A new installed CMake module (`Emu68CommonDebugBackend.cmake`, auto-included by
`find_package(Emu68Common)`) turns one cache variable into the right compile
definitions and link steps for the whole stack — a single `libcommon.a` is shared
by every component, so the backend is a stack-wide property:

```sh
cmake -S . -B build ... -DEMU68_DEBUG_BACKEND=serial   # pistorm | serial | off
```

| Value     | Output                                                     | ROM-able |
|-----------|------------------------------------------------------------|----------|
| `pistorm` | `RawDoFmt` → magic `0xdeadbeef` Emu68/PiStorm trap (default)| yes      |
| `serial`  | `debug.lib` `KPutChar` → AmigaOS serial console @ 9600 baud | no       |
| `off`     | debug output compiled out                                  | yes      |

The module exports `emu68_debug_backend_definitions()` (apply the backend's
compile definitions before a directory's targets) and
`emu68_debug_backend_finalize(<target> [ROMABLE])` (link `libdebug.a` plus a weak
`__divsi3` glue for the serial backend, or run the ROM check for `ROMABLE`
targets) so downstream components stop hardcoding `-DDEBUG` / `emu68_rom_check`.
`debug.h` gained the matching `DEBUG_SERIAL` code path; with the backend `off` the
logging macros expand to `((void)0)` (a statement, so `if (x) Kprintf(...);`
keeps a body and doesn't trip `-Wempty-body`).

### Verbose logging opt-in (`EMU68_DEBUG_HIGH`)

A per-component CMake option (`EMU68_DEBUG_HIGH`, default `OFF`) enables the
`DEBUG_HIGH` / `KprintfH` verbose tier.  It layers on top of `DEBUG`, so it only
emits when the backend is `pistorm` or `serial` and is a no-op for `off`.

### NDK 3.9 (and pre-3.2) compatibility

The stack now builds against newer and older NDKs as well as the target NDK 3.2:

- **const-correctness probe** — a `check_c_source_compiles` test detects a
  non-const-correct (pre-3.2) NDK whose `CopyMem()` takes a non-const source and,
  when found, suppresses just `-Wdiscarded-qualifiers` across the stack.  The
  result (`EMU68_NDK_NONCONST`) is baked into the exported package config so every
  `find_package(Emu68Common)` consumer inherits the same decision; on NDK 3.2 the
  probe passes and the warning stays fully enabled.
- **`minlist.h`** — fallback macros for the NDK 3.2 type-safe wrappers
  (`AddHeadMinList`, `AddTailMinList`, `RemHeadMinList`, `RemoveMinNode`) so code
  using them builds on any NDK while staying identical on 3.2.
- **`types.h`** — pulls in `<stdint.h>` for the fixed-width types older NDKs don't
  expose via `exec/types.h`.
- **`dma_mem.c`** — device-tree cells are read as `u32` (DT cells are 32-bit,
  matching `DT_GetNumber` on any NDK).

### Versioning workflow

A `.github/workflows/versioning.yml` that gates every PR on a version bump + a
`RELEASE-NOTES.md` update + a clean build inside the stack, and auto-tags
`v<version>` on merge to `main`, via the stack's reusable
`component-versioning.yml` so all components stay in lock-step.

---

# Release notes — emu68-common 1.5.0

Changes since v1.3.

---

## Breaking changes

### `dma_alloc` / `dma_zalloc` / `dma_free` moved to `dma_mem.h` and now take a `struct dma_pool *`

The DMA-buffer allocator family has moved out of `memory.h` into the new `dma_mem.h`,
and its first argument changed from a raw Exec pool header (`APTR poolHeader`) to a
region pool handle (`struct dma_pool *`).  Consumers must create a pool with
`dma_pool_create()` and pass that handle instead of an Exec pool.  Code that included
only `memory.h` for `dma_alloc`/`dma_zalloc`/`dma_free` must now include `dma_mem.h`.
The plain Exec-pool helpers (`pool_alloc`/`pool_free`/`pool_zalloc`) are unchanged and
stay in `memory.h`.

### `slab_cache_init()` signature changed

`slab_cache_init()` gained a `struct dma_pool *dma_pool` parameter, split from the
single former `pool` argument:

```c
void slab_cache_init(struct slab_cache *cache, APTR meta_pool, struct dma_pool *dma_pool,
                     ULONG obj_size, ULONG obj_align, ULONG slab_capacity);
```

`meta_pool` is an ordinary Exec pool used for slab nodes (and for the object data when
`dma_pool` is `NULL`).  Passing a non-`NULL` `dma_pool` makes the object data
DMA-reachable (Emu68 RAM); passing `NULL` yields a CPU-only slab whose data comes from
`meta_pool` and is only pointer-aligned (CPU-only objects no longer force
`DMA_ALIGN_MIN` alignment).  All callers must update to the new argument list.

---

## New features (new APIs)

### DMA memory facility (`dma_mem.h`)

A new facility for DMA-safe memory on PiStorm/Emu68.  Only Emu68 Fast RAM — the Pi's own
DRAM, advertised in the device-tree `/memory` node and added to Exec as priority-40
"expansion memory" — is reachable by the Pi's PCIe / on-SoC DMA engines; Chip RAM and
Zorro III / accelerator Fast RAM are not.  The facility discovers the Emu68 RAM regions
once into a caller-owned `struct dma_mem_ctx` (embed it in the device base / controller
struct) and exposes:

- `dma_mem_init(ctx)` — discover the Emu68 RAM regions from `/memory`; call once early in
  driver init, before the predicate or pool calls.
- `dma_addr_reachable(ctx, addr, len)` — transport-agnostic reachability predicate (PCIe
  and on-SoC genet alike) for bounce-buffer decisions.  Returns `TRUE` only when
  `[addr, addr+len)` lies entirely within Emu68 RAM; fails safe (caller bounces) when
  `ctx` is `NULL`, and degrades to the historical "above Chip RAM" heuristic if no
  device-tree regions were found.
- `dma_pool_create(ctx)` / `dma_pool_delete(pool)` — a region-restricted `struct dma_pool`
  that always allocates from Emu68 RAM, so a driver's persistent DMA structures and bounce
  buffers stay reachable even under Emu68-RAM pressure.  `ctx` must outlive the pool.
- `dma_pool_region_alloc()` / `dma_pool_region_free()` — the raw region sub-allocator;
  prefer the `dma_alloc` family, which adds cache-line alignment and size bookkeeping.

### Cache-line-aligned `dma_alloc` (`dma_mem.h`)

`dma_alloc(pool, align, size)` (and `dma_zalloc`/`dma_free`) now allocate from a region
pool.  When the requested alignment is cache-line (`DMA_ALIGN_MIN`) or coarser, the size
is rounded up so the buffer owns whole cache lines at both ends.  This prevents a partial
trailing cache line shared with the next allocation from being discarded by the post-DMA
invalidate, per the `68040.library` CachePreDMA/PostDMA contract.

### Reset guard (`reset_guard.h`)

`reset_guard_install(rg, prepare, user, name)` / `reset_guard_remove(rg)` let a
DMA-capable driver run a "prepare for reset" callback before the Amiga resets, covering
both reset flavors on PiStorm/Emu68: the Ctrl-Amiga-Amiga keyboard reset-warning protocol
and `ColdReboot()` (C:Reboot, Installer, ...).  The `prepare()` callback must be
interrupt-safe (MMIO, `timing.h` busy-waits, `Disable()`/`Enable()`, and
interrupt-callable Exec primitives only — no `Wait()`, allocation, or DOS), bounded (keep
the per-driver worst case ≤ 5 s of the shared ~10 s keyboard grace period), and runs at
most once per session.  The module is ROM-able and task-less; all mutable state lives in
the caller-provided `struct reset_guard`.  `reset_guard_remove()` is for expunge only and
fails (the device must stay resident) if the `ColdReboot` vector was re-patched by someone
else.

### `_Strncmp()` (`strutil.h`)

A case-sensitive, length-bounded string compare to complement the existing `_Stricmp` and
`_Strnicmp`:

```c
LONG _Strncmp(CONST_STRPTR s1, CONST_STRPTR s2, LONG len);
```

### `emu68_rom_check()` CMake helper

A new installed CMake helper (`Emu68CommonRomCheck.cmake`, auto-included by
`find_package(Emu68Common)`).  `emu68_rom_check(<target>)` adds a POST_BUILD step that
fails the build if the linked output contains a non-empty `.data` or `.bss` section,
catching writable statics that would silently break a ROM-resident module.

### Misc helpers

- `round_up_pow2_u32()` / `log2_floor_u32()` (`bits.h`) — 32-bit power-of-two helpers that
  avoid the 64-bit shift (`__ashldi3`) the `u64` variants require, which is unavailable in
  the freestanding m68k toolchain.
- `delay_ms()` (`timing.h`) — millisecond busy-wait wrapper over `delay_us()`.

---

## Bug fixes / Improvements

### `DT_GetPropertyValueULONG` parent-check fix

The length validation used `||` where it should have used `&&`, so the property length
was effectively never checked.  A too-short property could be read as a 4-byte ULONG.
Corrected to `&&` so the value is read only when the property is present and at least 4
bytes.

### Slab allocator: separate metadata and DMA pools

The slab cache now distinguishes its metadata (Exec) pool from an optional DMA region
pool.  CPU-only slabs allocate object data from the metadata pool with pointer alignment
instead of being forced to `DMA_ALIGN_MIN`, while DMA slabs draw object data from the
region pool so it is guaranteed Emu68-reachable.

### ROM-ability of new modules

Both `dma_mem.c` and `reset_guard.c` keep no file-scope mutable state — discovered data
lives in caller-owned structs and heap-allocated puddle/trampoline structs — so they are
safe to link into ROM-resident drivers.


# Release notes — emu68-common 1.3

**Full Changelog**: https://github.com/rondoval/emu68-common/commits/v1.3
