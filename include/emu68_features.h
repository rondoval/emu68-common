// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * emu68_features.h — runtime detection of Emu68 firmware capabilities.
 *
 * emu68_probe_dcache_range_ops(): the raw truth, always asked of the device
 * tree.  Emu68 advertises support for the private LINE-F data-cache range
 * opcodes (the ones cache_ops.h emits inline) as the /emu68 node's
 * "dcache-range-ops" property: one cell, the capability revision.  Revision 1 is
 * the contract this header understands; unknown revisions are treated as
 * unsupported.  The three-state result also distinguishes "not running under
 * Emu68 at all" (no devicetree.resource).
 *
 * emu68_has_dcache_range_ops(): the driver init gate.  Rangeops driver
 * builds MUST call this once at device init and refuse to load when it
 * returns FALSE — on any other Emu68 the opcode Line-F traps.  In LVO
 * builds (EMU68_FORCE_LVO_CACHE_OPS) it folds to TRUE without touching the
 * device tree.  Because of that fold, ONLY components that receive the
 * EMU68_FORCE_LVO_CACHE_OPS definition (the cache_ops.h consumers —
 * EMU68_CACHE_OPS_COMPONENTS in the stack CMakeLists) may call this
 * wrapper; elsewhere the gate cannot fold and would demand the firmware
 * capability from builds that never emit the opcode.  The raw probe carries
 * no such restriction.
 *
 * emu68_probe_version(): whether this Emu68 is the oldest one the stack
 * supports, 26.0, or a newer one.  For the installer; a driver asks for the
 * capability it needs instead.
 *
 * All take the caller's SysBase.  The parameter is named SysBase so the
 * probes' OpenResource() binds to it through the stack-wide EXEC_BASE_NAME
 * convention (SysBase, NDK default or explicit).
 */
#ifndef _EMU68_FEATURES_H
#define _EMU68_FEATURES_H

#ifdef __INTELLISENSE__
#include <clib/devicetree_protos.h>
#else
#include <proto/devicetree.h>
#endif

#include <exec/types.h>
#include <proto/exec.h>

#include <byteorder.h>

typedef enum emu68_probe_result
{
	EMU68_PROBE_NO_DEVICETREE = -1, /* no devicetree.resource: not running under Emu68 */
	EMU68_PROBE_ABSENT = 0,         /* DT present; property missing, wrong size, or unknown revision */
	EMU68_PROBE_PRESENT = 1,        /* /emu68 "dcache-range-ops" revision 1 */
} emu68_probe_result;

static inline emu68_probe_result emu68_probe_dcache_range_ops(struct ExecBase *SysBase)
{
	APTR DeviceTreeBase = OpenResource((CONST_STRPTR) "devicetree.resource");
	if (DeviceTreeBase == NULL)
		return EMU68_PROBE_NO_DEVICETREE;

	APTR key = DT_OpenKey((CONST_STRPTR) "/emu68");
	if (key == NULL)
		return EMU68_PROBE_ABSENT;

	emu68_probe_result res = EMU68_PROBE_ABSENT;
	APTR prop = DT_FindProperty(key, (CONST_STRPTR) "dcache-range-ops");
	if (prop != NULL && DT_GetPropLen(prop) == sizeof(__be32))
	{
		const __be32 *v = DT_GetPropValue(prop);
		if (be32(*v) == 1) /* unknown revisions = incompatible */
			res = EMU68_PROBE_PRESENT;
	}
	DT_CloseKey(key);
	return res;
}

static inline BOOL emu68_has_dcache_range_ops(struct ExecBase *SysBase)
{
#ifdef EMU68_FORCE_LVO_CACHE_OPS
	(void)SysBase;
	return TRUE; /* the LVO flavor never emits the opcode */
#else
	return emu68_probe_dcache_range_ops(SysBase) == EMU68_PROBE_PRESENT;
#endif
}

#define EMU68_MIN_MAJOR 26u

/* The cells of the /emu68 node's "version", which Emu68 1.0 does not have. */
struct emu68_version
{
	__be32 major; /* 26 of 26.0 */
	__be32 minor; /* 0 */
	__be32 patch; /* 0 */
};
_Static_assert(sizeof(struct emu68_version) == 12, "three cells");

typedef enum emu68_version_result
{
	EMU68_VERSION_NO_DEVICETREE = -1, /* no devicetree.resource: not running under Emu68 */
	EMU68_VERSION_OLD = 0,            /* older than 26.0, or it does not say */
	EMU68_VERSION_SUPPORTED = 1,      /* 26.0 or newer */
} emu68_version_result;

/**
 * emu68_probe_version() - Tell whether this Emu68 is 26.0 or newer.
 * @SysBase: exec.library.
 *
 * Return: an emu68_version_result.
 */
static inline emu68_version_result emu68_probe_version(struct ExecBase *SysBase)
{
	APTR DeviceTreeBase = OpenResource((CONST_STRPTR) "devicetree.resource");
	if (DeviceTreeBase == NULL)
		return EMU68_VERSION_NO_DEVICETREE;

	APTR key = DT_OpenKey((CONST_STRPTR) "/emu68");
	if (key == NULL)
		return EMU68_VERSION_OLD;

	emu68_version_result res = EMU68_VERSION_OLD;
	APTR prop = DT_FindProperty(key, (CONST_STRPTR) "version");
	if (prop != NULL && DT_GetPropLen(prop) == sizeof(struct emu68_version))
	{
		const struct emu68_version *version = DT_GetPropValue(prop);

		if (be32(version->major) >= EMU68_MIN_MAJOR)
			res = EMU68_VERSION_SUPPORTED;
	}
	DT_CloseKey(key);
	return res;
}

#endif /* _EMU68_FEATURES_H */
