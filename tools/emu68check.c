// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * emu68check — query-only capability probe for the Install script.
 *
 * All answers are return codes (aligned with dos RETURN_*); output only on
 * usage error, so `(run "C/emu68check <query>" (safe))` in the Installer
 * consumes the RC directly.
 *
 *   emu68check RANGEOPS
 *     0   firmware advertises the dcache-range-ops capability (revision 1)
 *     5   running under Emu68, but the capability is absent — the rangeops
 *         drivers would refuse to load
 *     10  no devicetree.resource: not running under Emu68 at all
 *
 *   emu68check VERSION
 *     0   this Emu68 is 1.1.0-beta.1 or newer
 *     5   it is older
 *     10  no devicetree.resource: not running under Emu68 at all
 *
 *   emu68check GIC400
 *     0   the gic400.library in memory is Emu68's own, so a copy in LIBS: is
 *         never opened
 *     5   it is another copy, or there is none in memory
 *     10  no devicetree.resource: not running under Emu68 at all
 *
 *   emu68check BSDSOCKET
 *     0   LIBS:bsdsocket.library is lwip-amiga's (the bundled stack)
 *     5   it belongs to another stack (Roadshow, AmiTCP, Miami ...)
 *     10  there is no LIBS:bsdsocket.library
 *
 *   emu68check OPENPCI
 *     0   LIBS:openpci.library is ours (the shim over pcie.library)
 *     5   it is another one, most likely a real PCI board's
 *     10  there is no LIBS:openpci.library
 *
 *   emu68check LSPCI
 *     0   C:lspci is ours (it lists the bus through pcie.library)
 *     5   it is another one, most likely a real PCI board's
 *     10  there is no C:lspci
 *
 *   anything else: usage on stdout, RC 20
 */
#ifdef __INTELLISENSE__
#include <clib/exec_protos.h>
#include <clib/dos_protos.h>
#include <clib/expansion_protos.h>
#else
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/expansion.h>
#endif

#include <exec/types.h>
#include <exec/execbase.h>
#include <exec/libraries.h>
#include <dos/dos.h>
#include <libraries/configvars.h>

#include <emu68_features.h>
#include <strutil.h>

/* Emu68's ROM board, which holds the modules Emu68 brings along (emu68rom.c there). */
#define EMU68_ROM_MANUFACTURER 0x6D73
#define EMU68_ROM_PRODUCT 2

static const char verstag[] __attribute__((used)) = VERSTAG;

static int check_rangeops(void)
{
    switch (emu68_probe_dcache_range_ops(SysBase))
    {
    case EMU68_PROBE_PRESENT:
        return RETURN_OK;
    case EMU68_PROBE_ABSENT:
        return RETURN_WARN;
    default: /* EMU68_PROBE_NO_DEVICETREE */
        return RETURN_ERROR;
    }
}

/**
 * check_version() - Tell whether this Emu68 is new enough for the stack.
 *
 * Return: RETURN_OK for 1.1.0-beta.1 and newer, RETURN_WARN for an older one,
 * RETURN_ERROR when this is not Emu68.
 */
static int check_version(void)
{
    switch (emu68_probe_version(SysBase))
    {
    case EMU68_VERSION_SUPPORTED:
        return RETURN_OK;
    case EMU68_VERSION_OLD:
        return RETURN_WARN;
    default: /* EMU68_VERSION_NO_DEVICETREE */
        return RETURN_ERROR;
    }
}

/**
 * in_emu68_rom() - Tell whether an address lies in Emu68's ROM board.
 * @address: the address.
 *
 * Return: TRUE if it does; FALSE if not, or if there is no such board.
 */
static BOOL in_emu68_rom(CONST_APTR address)
{
    const struct ConfigDev *board = FindConfigDev(NULL, EMU68_ROM_MANUFACTURER, EMU68_ROM_PRODUCT);

    return board != NULL && (ULONG)address - (ULONG)board->cd_BoardAddr < board->cd_BoardSize;
}

/**
 * check_gic400() - Tell whether the gic400.library in memory is Emu68's own.
 *
 * The library's base is in RAM whichever copy it is. Its ID string is a constant of
 * the module: in Emu68's ROM board, or in the memory that a copy from LIBS: was
 * loaded to.
 *
 * Return: RETURN_OK when it is, RETURN_WARN when it is another copy or none is in
 * memory, RETURN_ERROR when this is not Emu68.
 */
static int check_gic400(void)
{
    if (emu68_probe_version(SysBase) == EMU68_VERSION_NO_DEVICETREE)
        return RETURN_ERROR;

    Forbid();
    const struct Library *library = (const struct Library *)FindName(&SysBase->LibList, (CONST_STRPTR) "gic400.library");
    CONST_APTR idString = library != NULL ? library->lib_IdString : NULL;
    Permit();

    return idString != NULL && in_emu68_rom(idString) ? RETURN_OK : RETURN_WARN;
}

/**
 * check_ours() - Tell whether an installed file is the stack's own build.
 * @path: file to scan
 * @tag:  string only our build of that file carries; its first character must
 *        not recur in it
 *
 * The file is read with Read(), not loaded, so a library's init never runs.
 *
 * Return: RETURN_OK when @tag is in the file, RETURN_WARN when it is not (or on
 * a read error), RETURN_ERROR when the file cannot be opened.
 */
static int check_ours(CONST_STRPTR path, const char *tag)
{
    static char buf[4096];

    BPTR fh = Open(path, MODE_OLDFILE);
    if (!fh)
        return RETURN_ERROR;

    BOOL found = FALSE;
    ULONG matched = 0; /* leading bytes of tag seen so far */
    LONG got;
    while (!found && (got = Read(fh, buf, sizeof(buf))) > 0)
    {
        for (LONG i = 0; i < got && !found; i++)
        {
            if (buf[i] == tag[matched])
                matched++;
            else /* tag[0] recurs nowhere in tag, so no shorter partial match survives */
                matched = buf[i] == tag[0] ? 1 : 0;
            found = tag[matched] == '\0';
        }
    }
    Close(fh);
    return found ? RETURN_OK : RETURN_WARN;
}

int main(int argc, char **argv)
{
    if (argc == 2)
    {
        if (_Stricmp((CONST_STRPTR)argv[1], (CONST_STRPTR) "RANGEOPS") == 0)
            return check_rangeops();
        if (_Stricmp((CONST_STRPTR)argv[1], (CONST_STRPTR) "VERSION") == 0)
            return check_version();
        if (_Stricmp((CONST_STRPTR)argv[1], (CONST_STRPTR) "GIC400") == 0)
            return check_gic400();
        /* The release string every lwip-amiga build carries (SBTC_RELEASESTRPTR). */
        if (_Stricmp((CONST_STRPTR)argv[1], (CONST_STRPTR) "BSDSOCKET") == 0)
            return check_ours((CONST_STRPTR) "LIBS:bsdsocket.library", "lwip-amiga");
        /* Ours open pcie.library, or bcmpcie.library before 3.0: either name holds the
         * string.  A PCI board's openpci.library and lspci have neither. */
        if (_Stricmp((CONST_STRPTR)argv[1], (CONST_STRPTR) "OPENPCI") == 0)
            return check_ours((CONST_STRPTR) "LIBS:openpci.library", "pcie.library");
        if (_Stricmp((CONST_STRPTR)argv[1], (CONST_STRPTR) "LSPCI") == 0)
            return check_ours((CONST_STRPTR) "C:lspci", "pcie.library");
    }

    PutStr((CONST_STRPTR)
               "Usage: emu68check RANGEOPS | VERSION | GIC400 | BSDSOCKET | OPENPCI | LSPCI\n"
               "  RANGEOPS:  RC 0 firmware has the dcache-range-ops capability,\n"
               "             5 absent, 10 not running under Emu68\n"
               "  VERSION:   RC 0 Emu68 is 1.1.0-beta.1 or newer,\n"
               "             5 older, 10 not running under Emu68\n"
               "  GIC400:    RC 0 the gic400.library in memory is Emu68's own,\n"
               "             5 another copy or none, 10 not running under Emu68\n"
               "  BSDSOCKET: RC 0 LIBS:bsdsocket.library is lwip-amiga's,\n"
               "             5 another stack's, 10 none\n"
               "  OPENPCI:   RC 0 LIBS:openpci.library is the pcie.library shim,\n"
               "             5 another one, 10 none\n"
               "  LSPCI:     RC 0 C:lspci is the pcie.library one,\n"
               "             5 another one, 10 none\n");
    return RETURN_FAIL;
}
