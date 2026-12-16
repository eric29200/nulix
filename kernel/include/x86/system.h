#ifndef _SYSTEM_H_
#define _SYSTEM_H_

#include <stddef.h>

/*
 * Registers.
 */
struct registers {
	unsigned long gs;
	unsigned long fs;
	unsigned long es;
	unsigned long ds;
	unsigned long di;
	unsigned long si;
	unsigned long bp;
	unsigned long kernel_sp;
	unsigned long bx;
	unsigned long dx;
	unsigned long cx;
	unsigned long ax;
	unsigned long int_no;
	unsigned long err_code;
	unsigned long ip;
	unsigned long cs;
	unsigned long flags;
	unsigned long sp;
	unsigned long ss;
	unsigned long orig_ax;
} __attribute__((packed));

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
