# emu68-common — Agent Notes

## Role

- `emu68-common` is the shared support library for the stack: debug output, GPIO helpers, the DMA-memory facility, a reset guard, byteorder/MMIO accessors, atomic bitops, timing, devicetree wrappers, minlist/string/format helpers.
- Also builds the hosted `emu68check` CLI tool (`tools/`), installed to `C/` — run by the stack's Install script from the archive, not a user-facing command.
- `tools/memcheck.c` proves `memmove` on m68k, byte for byte, and is not installed. Run it after any change to the memory primitives, on an Amiga to include the JIT: a host test only exercises the host's own `memmove`.
- `tools/prefscheck.c` does the same for `prefs.h` and `strfit()`, also not installed. Run it after changing them; vamos is enough, as nothing there depends on the JIT.
- `tools/bitcheck.c` does the same for `bitops.h`, also not installed; vamos is enough.
- `testing/` is the stack's common test harness (`testing/README.md`): the `emu68test` Python package, the `Emu68Common::kv` and `Emu68Common::logic` libraries and `emu68_logic_program()`. The components' suites build on it through the install tree. Its own tests: `tests/run.sh host` (no Amiga; needs the stack built). Run them after any change under `testing/`.
- Changes here can affect multiple downstream repos, so prefer validating through `emu68-driver-stack` if public headers or shared helper semantics change.

- `src/devtree/` holds the device tree code behind `devtree.h`. `cells.c`, `find.c`, `property.c`, `translate.c` and `interrupt.c` match the files of the same name in `devicetree.resource` 2.0, function by function: fix a fault there in both, and keep names and comments the same. The one exception is `CDT_GetCompatible()`, which the resource does not have and on which `CDT_IsCompatible()` is built here. `legacy.c` is the support for an Emu68 without `guest-ranges`, `emu68.c` what only this stack's drivers need.
- `tests/logic/devtree.c` and `tests/logic/test_devtree.py` test `devtree.h` over the device trees in `tests/trees/`. Run `tests/run.sh host` after any change to it. A test states the device tree contract, never what a helper happens to answer. Never add a dump that has not been through `tests/trees/scrub.py`.
- `scripts/address-literal-check.py` refuses hexadecimal numbers from `0x80000000` on in the sources of every component; the stack's build runs it first, and `tests/run.sh host` runs it here. An address comes from the device tree (`devtree.h`). A mask or a magic number goes into the component's `address-literals.txt` with its reason; an entry that nothing needs any more has to go.

## Build

Build through the superbuild's container wrapper — never host `cmake` (build
trees are configured at `/work` inside the toolchain container), from the
`emu68-driver-stack` superbuild root:

```sh
./scripts/docker-build.sh --target emu68-common
```

The `devicetree.resource` client headers (`<proto/devicetree.h>`) come with the toolchain
image (amiga-build-container); there is no package to install first.

### Debug output backend (owned by this component)

`EMU68_DEBUG_BACKEND` (default `pistorm` | `serial` | `off`) selects the debug
sink and is exported to every consumer via the installed
`cmake/Emu68CommonDebug.cmake` module:

```sh
EMU68_CONFIGURE_ARGS="-DEMU68_DEBUG_BACKEND=serial" ./scripts/docker-build.sh
```

- `pistorm`: `fmt_vformat` fills a 128-byte buffer on the stack, and `src/debugline.c` writes it to Emu68's string port. `src/debug.c` looks the port up in the device tree for every print, as a ROM module has nowhere to keep it. Without the port, each character goes to the debug port. The same holds for a stack in Chip RAM, which an interrupt's may be: Emu68 reads the string inside its exception handler and cannot take a second exception there, so never write the address of a text below 16 MiB to that port.
- `serial`: `fmt_vformat` hands each character to Exec `RawPutChar`, the `kprintf` path
  (the serial port, or Sashimi and the like). It reads SysBase from address 4.
- `off`: logging compiled out.

All three are ROM-able: neither sink links anything beyond `libcommon.a`.

On top of the sink, `EMU68_TIER` (`off`|`profile`|`debug`|`trace`, default
`debug`) selects what is emitted — a cumulative ladder (`PROFILE` ⊂ `DEBUG` ⊂
`TRACE`), one printer each (`KprintfP`/`Kprintf`/`KprintfT`). `DEBUG_SINK`
marks "a sink exists" and is NOT a tier: it gates the formatter, the tier
macros gate the printers — which is what keeps `perf.c`'s reporter linkable
from a higher-tier consumer.

The module exports the functions every debug-emitting component calls
instead of hardcoding `-DDEBUG`: `emu68_debug_definitions()` (sets
`DEBUG_SINK`/`DEBUG_SERIAL` + tier macros) and `emu68_tier_at_least(<out>
<rung>)` (wires third-party log switches, e.g. nvme.device's mounter
submodule).  ROM-ability is not part of this module: it is an `ASSERT` in
`ldscripts/module.lds`, applied by `emu68_module_layout()`.

SFD header generation is `emu68_sfd_headers()` (`cmake/Emu68CommonSfd.cmake`,
with the sfdc runner `cmake/Emu68CommonSfdScript.cmake`); components call it
instead of carrying their own copy of the script.  `FD_DIR` adds the FD file.

Note: `debug.h` includes `<proto/exec.h>` only under `DEBUG_SINK`; sources
that call exec functions must include it themselves (the `#define
__NOLIBBASE__` / `EXEC_BASE_NAME (*(struct ExecBase**)4UL)` idiom).

## Key Headers

The headers are in `include/`; each says in its comments what it holds. What they leave out:

- `memcpy` (`memory.h`) is not overlap-safe in either direction.
- New settings readers use `prefs.h`, not their own loop.
- `scripts/perf-report.py` parses `perf.h`'s timing lines only and ignores the `hist` lines.
- `timing.h`: the clock is an argument. Look it up once (`CDT_GetClock()`), keep the `struct clock` itself in the base, unit or controller, and refuse to start without one.
  - Of the system timer only the free-running counter is ours: the VideoCore uses its compare channels 0 and 2.
  - A platform with neither clock would get Emu68's own counter (`CNTFRQ`, `CNTVALLO`, `CNTVALHI`) behind the same `get_time()`. It exists on every Emu68, but `MOVEC` is privileged, so a task would pay a `Supervisor()` for each read. `ReadEClock()` is no choice: on a PiStorm it reads the CIA over the Amiga's bus.
- `perf.h`: call `PERF_T0`/`PERF_ADD` at the measured sites themselves. A component adds no
  wrapper macros of its own around them, lwip included (no `NSPROF_*` layer). Profile a
  semaphore with an embedded `struct lock_prof`.

## Code Handling

- Prefer adding generic helpers here instead of duplicating utility code in drivers.
- When a shared helper can replace an AmigaOS library dependency, prefer the local helper if it is genuinely reused by more than one stack component.
- Preserve public header stability where possible; downstream repos include these headers directly.
- `emu68-common` presents as `MPL-2.0 OR GPL-2.0+` at the repository level; preserve SPDX headers on source files when editing.

## Validation

- After editing public headers, rebuild at least one downstream consumer, preferably through `emu68-driver-stack`.
- After editing source-only helpers, checking Problems plus a local build is usually enough unless signatures changed.
