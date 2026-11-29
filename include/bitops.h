// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * bitops.h — atomic bit operations on a word that several tasks change.
 *
 * Every change is one bset or bclr: a single read-modify-write instruction,
 * which no task switch or interrupt splits on one CPU (everything in this stack
 * runs on Emu68's one 68k). The test_and_* forms return the bit's old value
 * from that same instruction (Z), so two callers can never both find a bit
 * clear and both set it. Written in C, a test-and-change is a read and a
 * separate write, and a bit another task changes in between is lost.
 *
 * Bit 0 is the word's least significant bit, as in a C mask (BIT() in
 * bits.h). The names and arguments are Linux's, so ported code uses them
 * unchanged. m68k only: the operations are inline asm.
 */
#ifndef _BITOPS_H
#define _BITOPS_H

#define BITOPS_BITS_PER_BYTE 8U /* bset/bclr on memory change bit (n % 8) of a byte */

/**
 * bitop_byte() - The byte of a big-endian word that holds a bit.
 * @bit:  the bit, 0 to 31
 * @addr: the word
 *
 * bset and bclr on a memory operand address a byte, and bit
 * (@bit % BITOPS_BITS_PER_BYTE) within it.
 *
 * Return: the byte of *@addr that holds @bit.
 */
static inline volatile unsigned char *bitop_byte(unsigned bit, const volatile unsigned long *addr)
{
	return (volatile unsigned char *)addr + sizeof(*addr) - 1 - bit / BITOPS_BITS_PER_BYTE;
}

/**
 * test_bit() - Read one bit.
 * @bit:  the bit, 0 to 31
 * @addr: the word
 *
 * Return: 1 if the bit is set, else 0.
 */
static inline int test_bit(unsigned bit, const volatile unsigned long *addr)
{
	return (int)((*addr >> bit) & 1UL);
}

/**
 * set_bit() - Set one bit, atomically.
 * @bit:  the bit, 0 to 31
 * @addr: the word
 */
static inline void set_bit(unsigned bit, volatile unsigned long *addr)
{
	__asm__ volatile("bset %1,%0"
	                 : "+m"(*bitop_byte(bit, addr))
	                 : "di"(bit % BITOPS_BITS_PER_BYTE)
	                 : "cc");
}

/**
 * clear_bit() - Clear one bit, atomically.
 * @bit:  the bit, 0 to 31
 * @addr: the word
 */
static inline void clear_bit(unsigned bit, volatile unsigned long *addr)
{
	__asm__ volatile("bclr %1,%0"
	                 : "+m"(*bitop_byte(bit, addr))
	                 : "di"(bit % BITOPS_BITS_PER_BYTE)
	                 : "cc");
}

/**
 * test_and_set_bit() - Set one bit and tell whether it was set, atomically.
 * @bit:  the bit, 0 to 31
 * @addr: the word
 *
 * Return: 1 if the bit was already set, else 0.
 */
static inline int test_and_set_bit(unsigned bit, volatile unsigned long *addr)
{
	unsigned char was_set; /* 0xFF if the bit was set: sne after bset (Z = it was clear) */

	__asm__ volatile("bset %2,%1\n\tsne %0"
	                 : "=d"(was_set), "+m"(*bitop_byte(bit, addr))
	                 : "di"(bit % BITOPS_BITS_PER_BYTE)
	                 : "cc");
	return was_set != 0;
}

/**
 * test_and_clear_bit() - Clear one bit and tell whether it was set, atomically.
 * @bit:  the bit, 0 to 31
 * @addr: the word
 *
 * Return: 1 if the bit was set, else 0.
 */
static inline int test_and_clear_bit(unsigned bit, volatile unsigned long *addr)
{
	unsigned char was_set; /* 0xFF if the bit was set: sne after bclr (Z = it was clear) */

	__asm__ volatile("bclr %2,%1\n\tsne %0"
	                 : "=d"(was_set), "+m"(*bitop_byte(bit, addr))
	                 : "di"(bit % BITOPS_BITS_PER_BYTE)
	                 : "cc");
	return was_set != 0;
}

#endif /* _BITOPS_H */
