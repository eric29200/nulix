#ifndef _X86_PROCESS_H_
#define _X86_PROCESS_H_

#include <asm/process_arch.h>
#include <asm/system.h>

#define THREAD_SIZE		(4096 << THREAD_ORDER)

struct task;

void init_thread_stack(struct task *task, void (*entry)(struct task *));
void start_thread(struct registers *regs, unsigned long ip, unsigned long sp);
void copy_thread_tls(struct task *task, struct task *parent);
void switch_to(struct task *prev, struct task *next);

/* defined in arch/x86/$(ARCH)/setup.S */
void return_user_mode(struct registers *regs);

#endif
