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
	unsigned long edi;
	unsigned long esi;
	unsigned long ebp;
	unsigned long esp;
	unsigned long ebx;
	unsigned long edx;
	unsigned long ecx;
	unsigned long eax;
	unsigned long int_no;
	unsigned long err_code;
	unsigned long eip;
	unsigned long cs;
	unsigned long eflags;
	unsigned long useresp;
	unsigned long ss;
	unsigned long orig_eax;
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
