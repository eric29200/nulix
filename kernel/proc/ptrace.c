#include <proc/ptrace.h>
#include <proc/sched.h>
#include <x86/ptrace.h>
#include <stdio.h>
#include <stderr.h>

/*
 * Trace current process.
 */
static int ptrace_traceme()
{
	/* already traced */
	if (current->ptrace & PT_PTRACED)
		return -EPERM;

	/* set traced */
	current->ptrace |= PT_PTRACED;
	return 0;
}

/*
 * Attach a process.
 */
static int ptrace_attach(struct task *child, long request)
{
	/* can't attach current task */
	if (child == current)
		return -EPERM;

	/* check permissions */
	if (!child->dumpable
		|| current->uid != child->euid
		|| current->uid != child->suid
		|| current->uid != child->uid
		|| current->gid != child->egid
		|| current->gid != child->sgid
		|| current->gid != child->gid)
		return -EPERM;

	/* same process can't be attached many times */
	if (child->ptrace & PT_PTRACED)
		return -EPERM;

	/* mark process traced */
	child->ptrace |= PT_PTRACED;

	/* adopt child */
	if (child->parent != current)
		child->parent = current;

	/* stop child */
	if (request != PTRACE_SEIZE)
		send_sig(child, SIGSTOP, 1);

	return 0;
}

/*
 * Set options.
 */
static int ptrace_setoptions(struct task *child, unsigned long data)
{
	if (data & ~(unsigned long) PTRACE_O_MASK)
		return -EINVAL;

	child->ptrace &= ~(PTRACE_O_MASK << PT_OPT_FLAG_SHIFT);
	child->ptrace |= (data << PT_OPT_FLAG_SHIFT);

	return 0;
}

/*
 * Get last signal informations.
 */
static int ptrace_getsiginfo(struct task *child, siginfo_t *info)
{
	if (!child->last_siginfo)
		return -ESRCH;

	memcpy(info, child->last_siginfo, sizeof(siginfo_t));
	return 0;
}

/*
 * Ptrace system call.
 */
long sys_ptrace(long request, pid_t pid, unsigned long addr, unsigned long data)
{
	unsigned long tmp = 0, i;
	struct task *child;

	/* trace current process */
	if (request == PTRACE_TRACEME)
		return ptrace_traceme();

	/* find task */
	child = find_task(pid);
	if (!child)
		return -ESRCH;

	/* init process can't be traced */
	if (pid == 1)
		return -EPERM;

	/* attach a process */
	if (request == PTRACE_ATTACH || request == PTRACE_SEIZE)
		return ptrace_attach(child, request);

	/* check process */
	if (!(child->ptrace & PT_PTRACED))
		return -ESRCH;
	if (child->state != TASK_STOPPED && request != PTRACE_KILL)
		return -ESRCH;
	if (child->parent != current)
		return -ESRCH;

	/* handle request */
	switch (request) {
		case PTRACE_PEEKUSR:
			/* check address */
			if ((addr & (sizeof(data) - 1)) || addr >= sizeof(struct user))
				return -EIO;

			/* get a register value */
			if (addr < sizeof(struct user_regs_struct)) {
				tmp = getreg(child, addr);
			} else {
				printk("ptrace: can't peek at adress 0x%x\n", addr);
				return -EIO;
			}

			*((unsigned long *) data) = tmp;
			break;
		case PTRACE_GETREGS:
			/* get registers */
			for (i = 0; i < sizeof(struct user_regs_struct); i += sizeof(unsigned long)) {
				*((unsigned long *) data) = getreg(child, i);
				data += sizeof(unsigned long);
			}

			break;
		case PTRACE_SYSCALL:
			/* check signal */
			if (data > _NSIG)
				return -EIO;

			/* trace system calls */
			child->ptrace |= PT_TRACESYS;

			/* wake up process */
			child->exit_code = data;
			wake_up_process(child);
			break;
		case PTRACE_CONT:
			/* check signal */
			if (data > _NSIG)
				return -EIO;

			/* don't trace system calls */
			child->ptrace &= ~PT_TRACESYS;

			/* wake up process */
			child->exit_code = data;
			wake_up_process(child);
			break;
		case PTRACE_GETSIGINFO:
			return ptrace_getsiginfo(child, (siginfo_t *) data);
		case PTRACE_SETOPTIONS:
			return ptrace_setoptions(child, data);
		default:
			printk("ptrace: unknown request 0x%x\n", request);
			return -EIO;
	}

	return 0;
}

/*
 * Trace a system call.
 */
void syscall_trace()
{
	/* don't trace system calls */
	if ((current->ptrace & (PT_PTRACED | PT_TRACESYS)) != (PT_PTRACED | PT_TRACESYS))
		return;

	/* stop task and notify parent */
	current->exit_code = SIGTRAP;
	current->state = TASK_STOPPED;
	notify_parent(current, SIGCHLD);
	schedule();

	/* continue */
	if (current->exit_code) {
		send_sig(current, current->exit_code, 1);
		current->exit_code = 0;
	}
}
