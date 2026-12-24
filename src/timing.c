// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * timing.c - the parts of timing.h that are not worth inlining: the time from a counter
 * whose tick is not 1 us, and the delay.
 */

#include <iomem.h>
#include <timing.h>

/**
 * clock_scaled_time() - Read a counter whose tick is not 1 us.
 * @clock: the clock; its scale is not 0.
 *
 * All 64 bits count: the low word of a counter at 100 MHz wraps every 43 s, which is
 * less than some timeouts.  The 68k reads one word at a time, and the low word can wrap
 * in between.  The high word read before and after the low one tells: the two halves
 * belong together once it is the same.
 *
 * Return: the time in us, which wraps every 71 minutes as get_time()'s does.
 */
u32 clock_scaled_time(const struct clock *clock)
{
	u32 high = mmio_read32_relaxed(clock->count + 1);

	for (;;)
	{
		const u32 low = mmio_read32_relaxed(clock->count);
		const u32 high_after = mmio_read32_relaxed(clock->count + 1);

		/* (high:low * scale) >> 32, of which 32 bits are kept */
		if (high == high_after)
			return high * clock->scale + (u32)((u64)low * clock->scale >> 32);
		high = high_after;
	}
}

/**
 * delay_us() - Spin for a time.
 * @clock: the module's clock.
 * @us: how long.
 *
 * Compares the time that has passed, not the time of day with an end: a task that is held
 * up while the time wraps would miss such an end, and wait 71 minutes for the next one.
 */
void delay_us(const struct clock *clock, u32 us)
{
	const u32 start = get_time(clock);

	while (get_time(clock) - start < us)
		asm volatile("nop");
}
