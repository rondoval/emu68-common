// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * features.c - the logic program for the probes of emu68_features.h, over a
 * blob that the harness's devicetree.resource serves.
 *
 *     LogicFeatures [tree=<file>] <step>...
 *
 *     tree=<file>     the blob to serve; without it there is no devicetree.resource
 *     version         emu68_probe_version()
 */

#define __NOLIBBASE__
#include <proto/exec.h>

#include <emu68_features.h>

#include <emu68test/logic.h>

/**
 * step_tree() - Serve a blob.
 * @context: unused.
 * @prefix: the step's prefix.
 * @operands: the blob's file.
 *
 * Return: FALSE without a file, or for one that is no whole tree.
 */
static BOOL step_tree(void *context, const char *prefix, const char *operands)
{
    (void)context;
    (void)prefix;
    return operands != NULL && logic_devicetree_file(operands) != NULL;
}

/**
 * step_version() - Ask whether this Emu68 is new enough for the stack.
 * @context: unused.
 * @prefix: the step's prefix.
 * @operands: none.
 *
 * Return: FALSE for operands.
 */
static BOOL step_version(void *context, const char *prefix, const char *operands)
{
    const char *answer = "no devicetree";

    (void)context;
    if (operands != NULL)
        return FALSE;
    switch (emu68_probe_version(logic_exec()))
    {
    case EMU68_VERSION_SUPPORTED:
        answer = "supported";
        break;
    case EMU68_VERSION_OLD:
        answer = "old";
        break;
    case EMU68_VERSION_NO_DEVICETREE:
        break;
    }
    logic_print_text(prefix, ".emu68", answer);
    return TRUE;
}

/**
 * print_state() - The state after a step: there is none.
 * @context: unused.
 * @prefix: the step's prefix.
 */
static void print_state(const void *context, const char *prefix)
{
    (void)context;
    (void)prefix;
}

static const struct LogicStep steps[] = {
    {"tree", step_tree},
    {"version", step_version},
};

static const struct LogicProgram program = {"features", steps, LOGIC_COUNT_OF(steps), print_state};

/**
 * main() - Take the steps given.
 * @argc: the argument count.
 * @argv: the steps.
 *
 * Return: logic_main()'s.
 */
int main(int argc, char **argv)
{
    return logic_main(&program, NULL, argc, argv);
}
