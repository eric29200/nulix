#include <sys/syscall.h>
#include <proc/sched.h>
#include <proc/ptrace.h>
#include <stdio.h>
#include <stderr.h>

/*
 * System call dispatcher.
 */
void syscall_handler(struct registers *regs)
{
	unsigned long syscall_nr = regs->ax;
	long ret;

	/* save system call number */
	regs->orig_ax = syscall_nr;

	/* system calls are interruptible (exception_handler() disables interrupts again on return) */
	irq_enable();

	/* system call not handled */
	if (syscall_nr >= nr_syscalls || syscalls[syscall_nr] == NULL) {
		regs->ax = -ENOSYS;
		printk("Unknown system call : %d (process %d @ 0x%x)\n", syscall_nr, current->pid, regs->ip);
		return;
	}

	/* trace system call */
	if (current->ptrace & PT_TRACESYS)
		syscall_trace();

	/* save current registers */
	memcpy(&current->thread.regs, regs, sizeof(struct registers));

	/* execute system call */
	ret = call_syscall((syscall_f) syscalls[syscall_nr], regs);

	/* restore registers and set return value */
	memcpy(regs, &current->thread.regs, sizeof(struct registers));
	regs->ax = ret;
}
