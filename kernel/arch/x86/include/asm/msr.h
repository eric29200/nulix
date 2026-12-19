#ifndef _X86_MSR_H_
#define _X86_MSR_H_

#include <stddef.h>

#define MSR_EFER		0xC0000080	/* extended features */
#define MSR_STAR		0xC0000081	/* syscall : segments */
#define MSR_LSTAR		0xC0000082	/* syscall : entry point */
#define MSR_SFMASK		0xC0000084	/* syscall : flags to clear */
#define MSR_FS_BASE		0xC0000100	/* fs segment base address */
#define MSR_GS_BASE		0xC0000101	/* gs segment base address */

#define EFER_SCE		0x00000001	/* enable syscall instruction */

/* read the Time Stamp Counter */
#define	rdtsc(low, high)		__asm__ __volatile__("rdtsc" : "=a" (low), "=d" (high))
#define	rdtscl(low)			__asm__ __volatile__("rdtsc" : "=a" (low) : : "edx")

/*
 * Read a Model Specific Register.
 */
static inline uint64_t rdmsr(uint32_t msr)
{
	uint32_t low, high;

	__asm__ __volatile__("rdmsr" : "=a" (low), "=d" (high) : "c" (msr));
	return ((uint64_t) high << 32) | low;
}

/*
 * Write a Model Specific Register.
 */
static inline void wrmsr(uint32_t msr, uint64_t value)
{
	__asm__ __volatile__("wrmsr" : : "c" (msr), "a" ((uint32_t) value), "d" ((uint32_t) (value >> 32)) : "memory");
}

#endif
