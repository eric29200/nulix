#ifndef _X86_ATOMIC_H_
#define _X86_ATOMIC_H_

/*
 * Increment/decrement a counter also used by interrupts.
 */
static inline void atomic_inc(int *v)
{
	__asm__ __volatile__("incl %0" : "+m" (*v) : : "cc");
}

static inline void atomic_dec(int *v)
{
	__asm__ __volatile__("decl %0" : "+m" (*v) : : "cc");
}

#endif
