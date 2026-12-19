#ifndef _X86_SIGCONTEXT_H_
#define _X86_SIGCONTEXT_H_

/*
 * Registers saved on user stack at signal delivery.
 */
struct sigcontext {
	unsigned long		r8, r9, r10, r11, r12, r13, r14, r15;
	unsigned long		di, si, bp, bx, dx, ax, cx, sp, ip;
	unsigned long		flags;
	unsigned short		cs, gs, fs, ss;
	unsigned long		err;
	unsigned long		trapno;
	unsigned long		oldmask;
	unsigned long		cr2;
	unsigned long		fpstate;
	unsigned long		reserved[8];
};

#endif
