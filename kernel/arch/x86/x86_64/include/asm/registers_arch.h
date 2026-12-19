#ifndef _X86_REGISTERS_ARCH_H_
#define _X86_REGISTERS_ARCH_H_

/*
 * Registers.
 */
struct registers {
	unsigned long r15;
	unsigned long r14;
	unsigned long r13;
	unsigned long r12;
	unsigned long bp;
	unsigned long bx;
	unsigned long r11;
	unsigned long r10;
	unsigned long r9;
	unsigned long r8;
	unsigned long ax;
	unsigned long cx;
	unsigned long dx;
	unsigned long si;
	unsigned long di;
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
