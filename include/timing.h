// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
#ifndef _TIMING_H
#define _TIMING_H

#include <types.h>
#include <byteorder.h>

/*
 * The clock of every delay, deadline and time stamp: a counter that some hardware runs
 * freely from power-on, and that is only read here.  On a Pi it is the system timer,
 * which counts in us; on a PC the HPET (High Precision Event Timer), whose tick is much
 * shorter and has a scale.
 *
 * CDT_GetClock() (devtree.h) finds it.  A module asks once, when it starts, keeps the
 * structure in its base, unit or controller and passes its address to every call here.
 */
struct clock
{
	const volatile __le32 *count; /* the counter's low word; the high word follows it */
	u32 scale;					  /* us per tick, times 2^32; 0 = the counter counts in us */
};

/**
 * clock_scaled_time() - Read a counter whose tick is not 1 us.
 * @clock: the clock; its scale is not 0.
 *
 * get_time() calls it.  Runs in any context, interrupts included: it keeps no state.
 * Never inlined: the link would copy it into every wait of a driver, for a PC alone.
 *
 * Return: the time in us, which wraps every 71 minutes as get_time()'s does.
 */
__attribute__((noinline)) u32 clock_scaled_time(const struct clock *clock);

/**
 * get_time() - Read the time.
 * @clock: the module's clock.
 *
 * Return: the time in us; it wraps every 71 minutes.
 */
static inline u32 get_time(const struct clock *clock)
{
	if (unlikely(clock->scale != 0))
		return clock_scaled_time(clock);
	return le32(*clock->count);
}

/**
 * delay_us() - Spin for a time.
 * @clock: the module's clock.
 * @us: how long.
 *
 * Never inlined: three reads of the clock at every call are only size.
 */
__attribute__((noinline)) void delay_us(const struct clock *clock, u32 us);

/**
 * delay_ms() - Spin for a time.
 * @clock: the module's clock.
 * @ms: how long.
 */
static inline void delay_ms(const struct clock *clock, u32 ms)
{
	delay_us(clock, ms * 1000U);
}

/**
 * time_deadline_passed() - Test whether a deadline is over.
 * @now: get_time().
 * @deadline: get_time() at the start and the time allowed, up to 35 minutes.
 *
 * Return: TRUE if so, also when the time wrapped in between.
 */
static inline BOOL time_deadline_passed(u32 now, u32 deadline)
{
	return ((s32)(deadline - now)) < 0;
}

#endif
