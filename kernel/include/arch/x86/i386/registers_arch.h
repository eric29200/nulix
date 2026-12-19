#ifndef _X86_REGISTERS_ARCH_H_
#define _X86_REGISTERS_ARCH_H_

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

#endif
