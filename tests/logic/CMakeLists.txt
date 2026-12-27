# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
#
# The logic programs that test emu68-common's own code, run under vamos on the host by the
# suite in tests/; never installed.

file(GLOB devtree_sources CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/src/devtree/*.c)

# LogicDevtree: the device tree helpers over a blob. src/devtree is built into it with the debug
# printers off, as its failure paths print and nothing answers at the debug port under vamos;
# the library's copy is then not linked. So is timing.c, whose reads of the counter go to
# the program's own, which runs on with each of them (counter.h).
emu68_logic_program(LogicDevtree
    SOURCES devtree.c ${devtree_sources} ${PROJECT_SOURCE_DIR}/src/timing.c
    OPTIONS -Wconversion -Wsign-conversion -Wshadow -Wmissing-prototypes -Wstrict-prototypes
            -UDEBUG_SINK -UPROFILE -UDEBUG -UTRACE)
set_source_files_properties(${PROJECT_SOURCE_DIR}/src/timing.c PROPERTIES
    COMPILE_OPTIONS "-include;${CMAKE_CURRENT_SOURCE_DIR}/counter.h")

# LogicFeatures: the probes of emu68_features.h over a blob.
emu68_logic_program(LogicFeatures
    SOURCES features.c
    OPTIONS -Wconversion -Wsign-conversion -Wshadow -Wmissing-prototypes -Wstrict-prototypes
            -UDEBUG_SINK -UPROFILE -UDEBUG -UTRACE)

# LogicDmaMem: what a device reaches of the RAM (dma_mem.h), over a blob and a made-up memory list.
# dma_mem.c and src/devtree are built into it with the debug printers off, as for LogicDevtree.
emu68_logic_program(LogicDmaMem
    SOURCES dmamem.c ${PROJECT_SOURCE_DIR}/src/dma_mem.c ${devtree_sources}
    OPTIONS -Wconversion -Wsign-conversion -Wshadow -Wmissing-prototypes -Wstrict-prototypes
            -UDEBUG_SINK -UPROFILE -UDEBUG -UTRACE)

# LogicDtCalls: the calls of devicetree.resource 2.0 as the harness's fake resource answers them.
emu68_logic_program(LogicDtCalls
    SOURCES dtcalls.c
    OPTIONS -Wconversion -Wsign-conversion -Wshadow -Wmissing-prototypes -Wstrict-prototypes)

# LogicDebugLine: what a print writes to the ports of Emu68's log (debugline.h). debug.c, debugline.c and
# kv.c are built into it with debugport.h, which records the writes and brings the tree. debug.c is built
# with the pistorm sink, whatever the stack's backend is.
emu68_logic_program(LogicDebugLine
    SOURCES debugline.c ${PROJECT_SOURCE_DIR}/src/debugline.c ${PROJECT_SOURCE_DIR}/src/debug.c
            ${PROJECT_SOURCE_DIR}/testing/src/kv.c
    OPTIONS -Wconversion -Wsign-conversion -Wshadow -Wmissing-prototypes -Wstrict-prototypes
            -UDEBUG_SERIAL -UPROFILE -UDEBUG -UTRACE)
set_source_files_properties(${PROJECT_SOURCE_DIR}/src/debugline.c ${PROJECT_SOURCE_DIR}/src/debug.c
    ${PROJECT_SOURCE_DIR}/testing/src/kv.c PROPERTIES
    COMPILE_OPTIONS "-include;${CMAKE_CURRENT_SOURCE_DIR}/debugport.h;-DDEBUG_SINK")
