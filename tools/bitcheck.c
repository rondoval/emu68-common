// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * bitcheck — proves bitops.h on m68k: every bit of a word, with the bit number
 * in a register and as an immediate, against the same change made with a C
 * mask, and the words on either side untouched.
 *
 * Not installed.  Runs on an Amiga, or on the host:
 *     vamos -C 68040 bitcheck
 * RC 0 when everything held, else RC 10 and each failure on stdout.
 */
#ifdef __INTELLISENSE__
#include <clib/dos_protos.h>
#else
#include <proto/dos.h>
#endif

#include <dos/dos.h>
#include <exec/types.h>

#include <bitops.h>

static const char verstag[] __attribute__((used)) = VERSTAG;

#define WORD_BITS 32U                /* bits in the word under test */
#define PATTERN 0xA5A5A5A5UL         /* half the bits set, alternating within each byte */
#define GUARD 0x5A5A5A5AUL           /* the words on either side; must stay as they are */

/* A word between two guards, at an address that is even but not a multiple of 4. */
struct Sample
{
	UWORD shift; /* moves word off a 4-byte boundary */
	ULONG before; /* guard below the word */
	ULONG word; /* the word under test */
	ULONG after; /* guard above the word */
};

static ULONG checks, failed;

/**
 * check() - Count one check, and say so if it did not hold.
 * @held: whether it held
 * @what: what it was
 * @bit:  the bit it was about
 */
static void check(BOOL held, const char *what, ULONG bit)
{
	checks++;
	if (!held)
	{
		failed++;
		Printf((CONST_STRPTR) "failed: %s, bit %lu\n", what, bit);
	}
}

/**
 * check_guards() - Check that the words on either side are untouched.
 * @sample: the sample
 * @bit:    the bit just changed
 */
static void check_guards(const struct Sample *sample, ULONG bit)
{
	check(sample->before == GUARD && sample->after == GUARD, "a neighbouring word changed", bit);
}

/**
 * check_bit() - Check every operation on one bit, its number in a register.
 * @sample: the sample
 * @bit:    the bit
 */
static void check_bit(struct Sample *sample, unsigned bit)
{
	const ULONG mask = 1UL << bit;

	sample->word = PATTERN;
	check(test_bit(bit, &sample->word) == ((PATTERN & mask) != 0), "test_bit", bit);
	check(test_and_set_bit(bit, &sample->word) == ((PATTERN & mask) != 0), "test_and_set_bit result", bit);
	check(sample->word == (PATTERN | mask), "test_and_set_bit word", bit);
	check(test_and_set_bit(bit, &sample->word) == 1, "test_and_set_bit on a set bit", bit);
	check(test_and_clear_bit(bit, &sample->word) == 1, "test_and_clear_bit result", bit);
	check(sample->word == (PATTERN & ~mask), "test_and_clear_bit word", bit);
	check(test_and_clear_bit(bit, &sample->word) == 0, "test_and_clear_bit on a clear bit", bit);
	set_bit(bit, &sample->word);
	check(sample->word == (PATTERN | mask) && test_bit(bit, &sample->word) == 1, "set_bit", bit);
	clear_bit(bit, &sample->word);
	check(sample->word == (PATTERN & ~mask) && test_bit(bit, &sample->word) == 0, "clear_bit", bit);
	check_guards(sample, bit);
}

/**
 * check_immediates() - Check the operations with constant bit numbers.
 * @sample: the sample
 *
 * A constant bit number becomes an immediate operand (bset #n): the other
 * encoding of the same instructions.
 */
static void check_immediates(struct Sample *sample)
{
	sample->word = 0;
	set_bit(0, &sample->word);
	set_bit(8, &sample->word);
	set_bit(31, &sample->word);
	check(sample->word == 0x80000101UL, "set_bit, immediate", 0);
	check(test_and_clear_bit(31, &sample->word) == 1 && test_and_clear_bit(30, &sample->word) == 0, "test_and_clear_bit, immediate", 31);
	check(test_and_set_bit(15, &sample->word) == 0 && test_and_set_bit(8, &sample->word) == 1, "test_and_set_bit, immediate", 15);
	clear_bit(0, &sample->word);
	check(sample->word == 0x00008100UL, "clear_bit, immediate", 0);
	check_guards(sample, 0);
}

int main(void)
{
	struct Sample sample = {0, GUARD, 0, GUARD};

	for (unsigned bit = 0; bit < WORD_BITS; bit++)
		check_bit(&sample, bit);
	check_immediates(&sample);

	Printf((CONST_STRPTR) "%lu checks, %lu failed\n", checks, failed);
	return failed ? RETURN_ERROR : RETURN_OK;
}
