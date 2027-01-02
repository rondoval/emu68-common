# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
#
# EMU68_FORCE_LVO_CACHE_OPS: route cache_ops.h's cache_pre_dma()/cache_post_dma()
# through the exec LVO (CachePreDMA/CachePostDMA), which Emu68's embedded
# 68040.library serves.  Releases are built with ON, the default.  OFF emits the
# emu68 LINE-F opcode inline instead, for a comparison: it needs an Emu68 with the
# dcache extensions, so those drivers gate device init on emu68_has_dcache_range_ops()
# (emu68_features.h) and refuse to load on firmware without the opcode.
# See emu68-common/include/cache_ops.h.

set(EMU68_FORCE_LVO_CACHE_OPS ON CACHE BOOL
    "Route cache_pre_dma()/cache_post_dma() through the exec LVO instead of the emu68 inline fast path")

# emu68_cache_ops_definitions()
# Apply the LVO-fallback compile definition to the current directory, if
# selected.  Call before the directory's targets are defined.
macro(emu68_cache_ops_definitions)
    if(EMU68_FORCE_LVO_CACHE_OPS)
        add_compile_definitions(EMU68_FORCE_LVO_CACHE_OPS)
    endif()
endmacro()
