// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
#ifndef _IOMEM_H
#define _IOMEM_H

#include <types.h>
#include <byteorder.h>
#include <barrier.h>

static inline u32 mmio_read32_impl(const volatile __le32 *addr)
{
	u32 val = le32(*addr);
	emu68_barrier();
	return val;
}

static inline void mmio_write32_impl(u32 value, volatile __le32 *addr)
{
	*addr = le32(value);
	emu68_barrier();
}

static inline u16 mmio_read16_impl(const volatile __le16 *addr)
{
	emu68_barrier();
	u16 val = le16(*addr);
	return val;
}

static inline void mmio_write16_impl(u16 value, volatile __le16 *addr)
{
	*addr = le16(value);
	emu68_barrier();
}

static inline u8 mmio_read8_impl(const volatile __le8 *addr)
{
	emu68_barrier();
	return *addr;
}

static inline void mmio_write8_impl(u8 value, volatile __le8 *addr)
{
	*addr = value;
	emu68_barrier();
}

/* Relaxed: no emu68_barrier().  MMIO accesses stay in program order among
 * themselves but are not ordered against normal memory, so the caller closes
 * a batch of them with one explicit emu68_barrier() wherever that ordering
 * matters.  Use the barriered accessors when in doubt. */
static inline u32 mmio_read32_relaxed_impl(const volatile __le32 *addr)
{
	return le32(*addr);
}

static inline void mmio_write32_relaxed_impl(u32 value, volatile __le32 *addr)
{
	*addr = le32(value);
}

#define mmio_read32(addr) mmio_read32_impl((const volatile __le32 *)(addr))
#define mmio_write32(value, addr) mmio_write32_impl((value), (volatile __le32 *)(addr))
#define mmio_read16(addr) mmio_read16_impl((const volatile __le16 *)(addr))
#define mmio_write16(value, addr) mmio_write16_impl((value), (volatile __le16 *)(addr))
#define mmio_read8(addr) mmio_read8_impl((const volatile __le8 *)(addr))
#define mmio_write8(value, addr) mmio_write8_impl((value), (volatile __le8 *)(addr))
#define mmio_read32_relaxed(addr) mmio_read32_relaxed_impl((const volatile __le32 *)(addr))
#define mmio_write32_relaxed(value, addr) mmio_write32_relaxed_impl((value), (volatile __le32 *)(addr))

static inline void mmio_update32(volatile __le32 *addr, u32 clear_mask, u32 set_mask)
{
	mmio_write32((mmio_read32(addr) & ~clear_mask) | set_mask, addr);
}

static inline void mmio_clear32(volatile __le32 *addr, u32 clear_mask)
{
	mmio_update32(addr, clear_mask, 0);
}

static inline void mmio_set32(volatile __le32 *addr, u32 set_mask)
{
	mmio_update32(addr, 0, set_mask);
}

static inline void mmio_update16(volatile __le16 *addr, u16 clear_mask, u16 set_mask)
{
	mmio_write16((u16)((mmio_read16(addr) & ~(u32)clear_mask) | (u32)set_mask), addr);
}

static inline void mmio_clear16(volatile __le16 *addr, u16 clear_mask)
{
	mmio_update16(addr, clear_mask, 0);
}

static inline void mmio_set16(volatile __le16 *addr, u16 set_mask)
{
	mmio_update16(addr, 0, set_mask);
}


/* Poll *ptr until (*ptr & mask) == want, the device reads as gone
 * (0xffffffff), or timeout_us expires (0 = wait forever).  Returns the last
 * value read; the caller judges success by re-testing the mask. */
#include <timing.h>
static inline u32 mmio_poll_timeout(const struct system_timer *timer, volatile u32 *ptr, u32 mask, u32 want,
									u32 timeout_us)
{
	u32 deadline = get_time(timer) + timeout_us;
	u32 result;

	for (;;)
	{
		result = mmio_read32(ptr);
		if ((result & mask) == want)
			break;
		if (result == 0xffffffffU)
			break;
		if (timeout_us && time_deadline_passed(get_time(timer), deadline))
			break;
	}

	return result;
}

#endif