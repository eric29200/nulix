#ifndef _X86_SIGCONTEXT_H_
#define _X86_SIGCONTEXT_H_

/*
 * Registers saved on user stack at signal delivery.
 */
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
