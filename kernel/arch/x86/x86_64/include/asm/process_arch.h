#ifndef _X86_PROCESS_ARCH_H_
#define _X86_PROCESS_ARCH_H_

/* a kernel stack uses 2^THREAD_ORDER pages */
#define THREAD_ORDER		2

/*
 * Get current stack pointer.
 */
static inline unsigned long get_stack_pointer()
{
	unsigned long sp;

	__asm__ __volatile__("mov %%rsp, %0" : "=r" (sp));

	return sp;
}

long sys_arch_prctl(int code, unsigned long addr);

#endif
