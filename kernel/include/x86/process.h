#ifndef _X86_PROCESS_H_
#define _X86_PROCESS_H_

#include <x86/system.h>

#define THREAD_ORDER		1
#define THREAD_SIZE		(4096 << THREAD_ORDER)

/*
 * Get current stack pointer.
 */
static inline unsigned long get_stack_pointer()
{
	unsigned long sp;
	__asm__ __volatile__("mov %%esp, %0" : "=r" (sp));
	return sp;
}

struct task;

void init_thread_stack(struct task *task, void (*entry)(struct task *));
void start_thread(struct registers *regs, unsigned long ip, unsigned long sp);
void copy_thread_tls(struct task *task, struct task *parent);
void switch_to(struct task *prev, struct task *next);

/* defined in x86/setup_*.S */
void return_user_mode(struct registers *regs);

#endif