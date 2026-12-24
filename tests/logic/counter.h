/* SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+ */
/*
 * counter.h - included before src/timing.c in LogicDevtree: a counter that runs while
 * the code under test reads it, one half at a time.
 */

#ifndef COUNTER_H
#define COUNTER_H

#include <iomem.h>

/**
 * counter_read() - Read a word of the counter, which then runs on (devtree.c).
 * @address: the word.
 *
 * Return: the word, in the CPU's byte order.
 */
u32 counter_read(const volatile __le32 *address);

#undef mmio_read32_relaxed
#define mmio_read32_relaxed(address) counter_read(address)

#endif
