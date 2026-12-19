#include <asm/process.h>
#include <asm/interrupt.h>
#include <asm/gdt.h>
#include <asm/ldt.h>
#include <asm/tls.h>
#include <asm/fpu.h>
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

/* switch tasks (defined in arch/x86/i386/setup.S) */
extern void scheduler_do_switch(unsigned long *current_esp, unsigned long next_esp);

/*
 * Init the kernel stack of a new task : entry(task) is executed at first schedule.
 */
void init_thread_stack(struct task *task, void (*entry)(struct task *))
{
	struct task_registers *regs;

	/* keep room for orig_eax */
	task->thread.kernel_stack = (unsigned long) task + THREAD_SIZE - sizeof(unsigned long);
	task->thread.sp = task->thread.kernel_stack - sizeof(struct task_registers);

	/* set registers */
	regs = (struct task_registers *) task->thread.sp;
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
	regs->ax = 0;
	regs->bx = 0;
	regs->cx = 0;
	regs->dx = 0;
	regs->si = 0;
	regs->di = 0;
	regs->bp = 0;

	/* segments */
	regs->ds = USER_DSEG;
	regs->es = USER_DSEG;
	regs->fs = USER_DSEG;
	regs->gs = TLS_SEG;
	regs->cs = USER_CSEG;
	regs->ss = USER_DSEG;

	/* entry point and stack */
	regs->ip = ip;
	regs->sp = sp;
	regs->flags = TASK_INITIAL_EFLAGS;

	/* clean FPU registers */
	fpu_reset();
}

/*
 * Copy architecture specific state of a task (parent = NULL for the first task).
 */
void copy_arch_thread(struct task *task, struct task *parent)
{
	/* fpu registers */
	if (!parent)
		fpu_init_state(&task->thread.arch.fpu);
	else if (parent == current)
		fpu_save(&task->thread.arch.fpu);
	else
		memcpy(&task->thread.arch.fpu, &parent->thread.arch.fpu, sizeof(union fpu_state));

	/* Thread Local Storage */
	if (parent)
		task->thread.arch.tls = parent->thread.arch.tls;
	else
		gdt_read_entry(GDT_ENTRY_TLS, &task->thread.arch.tls);
}

/*
 * Go to user mode, with the saved registers of current task.
 */
void enter_user_mode(struct task *task)
{
	load_tss(task->thread.kernel_stack);
	return_user_mode(&task->thread.regs);
}

/*
 * Switch to next task.
 */
void switch_to(struct task *prev, struct task *next)
{
	static unsigned long boot_esp;
	unsigned long *prev_esp;

	/* get previous stack pointer */
	prev_esp = prev ? &prev->thread.sp : &boot_esp;

	/* switch fpu/sse registers */
	if (prev)
		fpu_save(&prev->thread.arch.fpu);
	fpu_restore(&next->thread.arch.fpu);

	/* load current task */
	switch_ldt(prev, next);
	load_tss(next->thread.kernel_stack);
	load_tls(next);
	switch_pgd(next->mm->pgd);

	/* switch to next task */
	scheduler_do_switch(prev_esp, next->thread.sp);
}
