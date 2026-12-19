#include <asm/process.h>
#include <asm/gdt.h>
#include <asm/fpu.h>
#include <asm/msr.h>
#include <asm/uaccess.h>
#include <mm/paging.h>
#include <proc/sched.h>
#include <string.h>
#include <stderr.h>

#define ARCH_SET_GS		0x1001
#define ARCH_SET_FS		0x1002
#define ARCH_GET_FS		0x1003
#define ARCH_GET_GS		0x1004

/* offsets used in arch/x86/x86_64/setup.S */
_Static_assert(offsetof(struct task, need_resched) == 32, "fix TASK_NEED_RESCHED in arch/x86/x86_64/setup.S");
_Static_assert(offsetof(struct registers, ip) == 136, "fix REGS_* in arch/x86/x86_64/setup.S");
_Static_assert(offsetof(struct registers, ss) == 168, "fix REGS_* in arch/x86/x86_64/setup.S");
_Static_assert(THREAD_SIZE == 16384, "fix THREAD_SIZE in arch/x86/x86_64/setup.S");

/*
 * Initial kernel stack of a task (popped by scheduler_do_switch).
 */
struct task_registers {
	unsigned long			di, r15, r14, r13, r12, bx, bp;
	unsigned long			flags;
	unsigned long			ip;
	unsigned long			return_address;
};

/* switch tasks (defined in arch/x86/x86_64/setup.S) */
extern void scheduler_do_switch(unsigned long *current_sp, unsigned long next_sp);

/*
 * Init the kernel stack of a new task : entry(task) is executed at first schedule.
 */
void init_thread_stack(struct task *task, void (*entry)(struct task *))
{
	struct task_registers *regs;

	/* keep room for orig_ax (the cpu aligns the stack on 16 bytes on interrupts) */
	task->thread.kernel_stack = (unsigned long) task + THREAD_SIZE - 16;
	task->thread.sp = task->thread.kernel_stack - sizeof(struct task_registers);

	/* set registers */
	regs = (struct task_registers *) task->thread.sp;
	memset(regs, 0, sizeof(struct task_registers));
	regs->di = (unsigned long) task;
	regs->flags = TASK_INITIAL_EFLAGS;
	regs->ip = (unsigned long) entry;
	regs->return_address = TASK_RETURN_ADDRESS;
}

/*
 * Load fs and gs base addresses (= Thread Local Storage) of current task.
 */
static void load_tls_base(struct task *task)
{
	wrmsr(MSR_FS_BASE, task->thread.arch.fs_base);
	wrmsr(MSR_GS_BASE, task->thread.arch.gs_base);
}

/*
 * Set user registers to start a new program.
 */
void start_thread(struct registers *regs, unsigned long ip, unsigned long sp)
{
	/* x86_64 ABI : rdx = function to register with atexit() */
	memset(regs, 0, sizeof(struct registers));

	/* segments */
	regs->cs = USER_CSEG;
	regs->ss = USER_DSEG;

	/* entry point and stack */
	regs->ip = ip;
	regs->sp = sp;
	regs->flags = TASK_INITIAL_EFLAGS;

	/* this is not a system call anymore */
	regs->orig_ax = -1;

	/* reset Thread Local Storage */
	current->thread.arch.fs_base = 0;
	current->thread.arch.gs_base = 0;
	load_tls_base(current);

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
	task->thread.arch.fs_base = parent ? parent->thread.arch.fs_base : 0;
	task->thread.arch.gs_base = parent ? parent->thread.arch.gs_base : 0;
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
	static unsigned long boot_sp;
	unsigned long *prev_sp;

	/* get previous stack pointer */
	prev_sp = prev ? &prev->thread.sp : &boot_sp;

	/* switch fpu/sse registers */
	if (prev)
		fpu_save(&prev->thread.arch.fpu);
	fpu_restore(&next->thread.arch.fpu);

	/* load current task */
	load_tss(next->thread.kernel_stack);
	load_tls_base(next);
	switch_pgd(next->mm->pgd);

	/* switch to next task */
	scheduler_do_switch(prev_sp, next->thread.sp);
}

/*
 * Get/set architecture specific thread state system call.
 */
long sys_arch_prctl(int code, unsigned long addr)
{
	switch (code) {
		case ARCH_SET_FS:
			if (addr >= USTACK_START)
				return -EPERM;
			current->thread.arch.fs_base = addr;
			wrmsr(MSR_FS_BASE, addr);
			return 0;
		case ARCH_SET_GS:
			if (addr >= USTACK_START)
				return -EPERM;
			current->thread.arch.gs_base = addr;
			wrmsr(MSR_GS_BASE, addr);
			return 0;
		case ARCH_GET_FS:
			return put_user(current->thread.arch.fs_base, (unsigned long *) addr);
		case ARCH_GET_GS:
			return put_user(current->thread.arch.gs_base, (unsigned long *) addr);
		default:
			return -EINVAL;
	}
}
