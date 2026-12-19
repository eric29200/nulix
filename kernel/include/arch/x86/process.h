#ifndef _X86_PROCESS_H_
#define _X86_PROCESS_H_

#include <asm/process_arch.h>
#include <asm/system.h>

#define THREAD_SIZE		(4096 << THREAD_ORDER)

#define TASK_INITIAL_EFLAGS	0x00000202		/* interrupts enabled (bit 1 is reserved and always set) */

struct task;

void init_thread_stack(struct task *task, void (*entry)(struct task *));
void start_thread(struct registers *regs, unsigned long ip, unsigned long sp);
void copy_arch_thread(struct task *task, struct task *parent);
void enter_user_mode(struct task *task);
void switch_to(struct task *prev, struct task *next);

/* defined in arch/x86/$(ARCH)/setup.S */
void return_user_mode(struct registers *regs);

#endif
