# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
#
# The logic programs that test emu68-common's own code, run under vamos on the host by the
# suite in tests/; never installed.

# LogicDevtree: the device tree helpers over a blob. devtree.c is built into it with the debug
# printers off, as its failure paths print and nothing answers at the debug port under vamos;
# the library's copy is then not linked.
emu68_logic_program(LogicDevtree
    SOURCES devtree.c ${PROJECT_SOURCE_DIR}/src/devtree.c
    OPTIONS -Wconversion -Wsign-conversion -Wshadow -Wmissing-prototypes -Wstrict-prototypes
            -UDEBUG_SINK -UPROFILE -UDEBUG -UTRACE)
