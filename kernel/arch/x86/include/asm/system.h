#ifndef _SYSTEM_H_
#define _SYSTEM_H_

#include <asm/registers_arch.h>
#include <stddef.h>

/*
 * Halt the processor.
 */
static inline void halt()
{
	__asm__ __volatile__("hlt");
}

/*
 * Enable interrupts and halt the processor : no interrupt can be taken between sti
 * and hlt, so an interrupt can't be lost between a check and the halt.
 */
static inline void safe_halt()
{
	__asm__ __volatile__("sti; hlt": : :"memory");
}

#endif
