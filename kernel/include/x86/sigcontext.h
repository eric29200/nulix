#ifndef _X86_SIGCONTEXT_H_
#define _X86_SIGCONTEXT_H_

/*
 * Registers saved on user stack at signal delivery.
 */
#ifdef __x86_64__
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
#else
struct sigcontext {
	unsigned long		gs, fs, es, ds;
	unsigned long		edi, esi, ebp, esp, ebx, edx, ecx, eax;
	unsigned long		trapno;
	unsigned long		err;
	unsigned long		eip;
	unsigned long		cs;
	unsigned long		eflags;
	unsigned long		esp_at_signal;
	unsigned long		ss;
	unsigned long		fpstate;
	unsigned long		oldmask;
	unsigned long		cr2;
};
#endif

#endif