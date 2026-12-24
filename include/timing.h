// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
#ifndef _TIMING_H
#define _TIMING_H

#include <types.h>
#include <byteorder.h>
#include <errors.h>

/*
 * The BCM2835's system timer, which every Pi has: a counter that runs at 1 MHz from
 * power-on and wraps every 71 minutes in its low word.  The calls below only read it.
 *
 * DT_GetSystemTimer() (devtree.h) finds it.  A module asks once, when it starts,
 * keeps the pointer in its base or unit and passes it to every call here.
 */
struct system_timer
{
	__le32 control;	   /* which compare channels have matched */
	__le32 count_low;  /* the counter */
	__le32 count_high; /* its upper word */
	__le32 compare[4]; /* the channels; the VideoCore uses 0 and 2 */
};

/* The time in us. */
static inline u32 get_time(const struct system_timer *timer)
{
	return le32(*(const volatile __le32 *)&timer->count_low);
}

static inline void delay_us(const struct system_timer *timer, u32 us)
{
	u32 start = get_time(timer);
	u32 end = start + us;

	if (end < start)
	{
		while (end < get_time(timer))
			asm volatile("nop");
	}
	while (end > get_time(timer))
		asm volatile("nop");
}

static inline void delay_ms(const struct system_timer *timer, u32 ms)
{
	delay_us(timer, ms * 1000U);
}

static inline BOOL time_deadline_passed(u32 now, u32 deadline)
{
	return ((s32)(deadline - now)) < 0;
}

#endif
