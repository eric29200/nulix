#include <x86/process.h>
#include <x86/interrupt.h>
#include <x86/gdt.h>
#include <x86/ldt.h>
#include <x86/tls.h>
#include <x86/fpu.h>
#include <mm/paging.h>
#include <proc/sched.h>
#include <string.h>

/*
 * Initial kernel stack of a task (popped by scheduler_do_switch).
 */
struct task_registers {
	unsigned long			edi, esi, ebp, esp, ebx, edx, ecx, eax;
	unsigned long			eflags;
	unsigned long			eip;
	unsigned long			return_address;
	unsigned long			parameter1;
};

/* switch tasks (defined in x86/setup_32.S) */
extern void scheduler_do_switch(unsigned long *current_esp, unsigned long next_esp);

/*
 * Init the kernel stack of a new task : entry(task) is executed at first schedule.
 */
void init_thread_stack(struct task *task, void (*entry)(struct task *))
{
	struct task_registers *regs;

	/* keep room for orig_eax */
	task->thread.kernel_stack = (unsigned long) task + THREAD_SIZE - sizeof(unsigned long);
	task->thread.esp = task->thread.kernel_stack - sizeof(struct task_registers);

	/* set registers */
	regs = (struct task_registers *) task->thread.esp;
	memset(regs, 0, sizeof(struct task_registers));
	regs->eflags = TASK_INITIAL_EFLAGS;
	regs->eip = (unsigned long) entry;
	regs->return_address = TASK_RETURN_ADDRESS;
	regs->parameter1 = (unsigned long) task;
}

/*
 * Set user registers to start a new program.
 */
void start_thread(struct registers *regs, unsigned long ip, unsigned long sp)
{
	/* i386 ABI : edx = function to register with atexit() */
	regs->eax = 0;
	regs->ebx = 0;
	regs->ecx = 0;
	regs->edx = 0;
	regs->esi = 0;
	regs->edi = 0;
	regs->ebp = 0;

	/* segments */
	regs->ds = USER_DSEG;
	regs->es = USER_DSEG;
	regs->fs = USER_DSEG;
	regs->gs = TLS_SEG;
	regs->cs = USER_CSEG;
	regs->ss = USER_DSEG;

	/* entry point and stack */
	regs->eip = ip;
	regs->useresp = sp;
	regs->eflags = TASK_INITIAL_EFLAGS;
}

/*
 * Switch to next task.
 */
void switch_to(struct task *prev, struct task *next)
{
	static unsigned long boot_esp;
	unsigned long *prev_esp;

	/* get previous stack pointer */
	prev_esp = prev ? &prev->thread.esp : &boot_esp;

	/* switch fpu/sse registers */
	if (prev)
		fpu_save(&prev->thread.fpu);
	fpu_restore(&next->thread.fpu);

	/* load current task */
	switch_ldt(prev, next);
	load_tss(next->thread.kernel_stack);
	load_tls(next);
	switch_pgd(next->mm->pgd);

	/* switch to next task */
	scheduler_do_switch(prev_esp, next->thread.esp);
}