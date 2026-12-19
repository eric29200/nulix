#ifndef _BITOPS_H_
#define _BITOPS_H_

/*
 * Test a bit.
 */
static inline int test_bit(uint32_t *addr, uint32_t bit)
{
	int mask;

	addr += bit >> 5;
	mask = 1 << (bit & 0x1F);
	return ((mask & *((volatile uint32_t *) addr)) != 0);
}

/*
 * Set a bit.
 */
static inline int set_bit(uint32_t *addr, uint32_t bit)
{
	int old;

	__asm__ __volatile__("btsl %2, %1\n\tsbbl %0, %0"
		: "=r" (old), "+m" (*((volatile uint32_t *) addr))
		: "Ir" (bit)
		: "memory", "cc");

	return old != 0;
}

/*
 * Clear a bit.
 */
static inline int clear_bit(uint32_t *addr, uint32_t bit)
{
	int old;

	__asm__ __volatile__("btrl %2, %1\n\tsbbl %0, %0"
		: "=r" (old), "+m" (*((volatile uint32_t *) addr))
		: "Ir" (bit)
		: "memory", "cc");

	return old != 0;
}

/*
 * Test and clear a bit.
 */
static inline int test_and_clear_bit(uint32_t *addr, uint32_t bit)
{
	return clear_bit(addr, bit);
}

/*
 * Test and set a bit.
 */
static inline int test_and_set_bit(uint32_t *addr, uint32_t bit)
{
	return set_bit(addr, bit);
}

/*
 * Find first zero bit.
 */
static inline uint32_t find_first_zero_bit(uint32_t *addr, size_t limit)
{
	uint32_t bit;

	for (bit = 0; bit < limit; bit++)
		if (!test_bit(addr, bit))
			return bit;

	return -1;
}

/*
 * Find first zero bit in a word.
 */
static inline unsigned long ffz(unsigned long word)
{
	__asm__("bsf %1,%0"
		: "=r" (word)
		: "r" (~word));
	return word;
}

#endif
