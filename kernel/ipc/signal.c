#include <proc/sched.h>
#include <ipc/signal.h>
#include <proc/ptrace.h>
#include <asm/uaccess.h>
#include <asm/interrupt.h>
#include <stdio.h>
#include <stderr.h>

#define MAX_QUEUED_SIGNALS	1024

/* global variables */
static size_t nr_queued_signals = 0;

/*
 * Has current task signal pending ?
 */
int sigpending()
{
	return !sigisemptyset(&current->pending.signal);
}

/*
 * Initialize pending signals.
 */
void init_sigpending(struct sigpending *pending)
{
	sigemptyset(&pending->signal);
	INIT_LIST_HEAD(&pending->list);
}

/*
 * Flush signals.
 */
void flush_signals(struct task *task)
{
	struct sigpending *queue = &task->pending;
	unsigned long flags;
	struct sigqueue *q;

	/* disable interrupts */
	irq_save(flags);

	/* reset sigset */
	sigemptyset(&queue->signal);

	/* clear queue */
	while (!list_empty(&queue->list)) {
		q = list_entry(queue->list.next, struct sigqueue, list);
		list_del(&q->list);
		kfree(q);
		nr_queued_signals--;
	}

	/* restore interrupts */
	irq_restore(flags);
}

/*
 * Send a signal.
 */
static int send_signal(struct sigpending *pending, int sig, siginfo_t *info)
{
	struct sigqueue *q = NULL;

	/* allocate a new signal */
	if (nr_queued_signals < MAX_QUEUED_SIGNALS)
		q = (struct sigqueue *) kmalloc(sizeof(struct sigqueue));

	/* queue signal */
	if (q) {
		nr_queued_signals++;
		list_add_tail(&q->list, &pending->list);

		switch ((unsigned long) info) {
			case 0:
				q->info.si_signo = sig;
				q->info.si_errno = 0;
				q->info.si_code = SI_USER;
				q->info.__si_fields.__si_common.__first.__piduid.si_pid = current->pid;
				q->info.__si_fields.__si_common.__first.__piduid.si_uid = current->uid;
				break;
			case 1:
				q->info.si_signo = sig;
				q->info.si_errno = 0;
				q->info.si_code = SI_KERNEL;
				q->info.__si_fields.__si_common.__first.__piduid.si_pid = 0;
				q->info.__si_fields.__si_common.__first.__piduid.si_uid = 0;
				break;
			default:
				memcpy(&q->info, info, sizeof(siginfo_t));
				break;
		}
	}

	/* add to pending signals */
	sigaddset(&pending->signal, sig);

	return 0;
}

/*
 * Deliver a signal.
 */
static int deliver_signal(struct task *task, int sig, siginfo_t *info)
{
	int ret;

	/* send signal */
	ret = send_signal(&task->pending, sig, info);
	if (ret)
		return ret;

	/* wake up process if sleeping */
	if (!sigismember(&task->blocked, sig))
		if (task->state == TASK_SLEEPING || task->state == TASK_STOPPED)
			wake_up_process(task);

	return 0;
}

/*
 * Send a signal to a task.
 */
int send_sig_info(struct task *task, int sig, siginfo_t *info)
{
	unsigned long flags;
	int ret = 0;

	/* check signal */
	if (sig < 0 || sig > _NSIG)
		return -EINVAL;
	if (!sig || !task->sig)
		return 0;

	/* disable interrupts */
	irq_save(flags);

	/* queue only one non RT signal */
	if (sig < SIGRTMIN && sigismember(&task->pending.signal, sig))
		goto out;

	/* deliver signal */
	ret = deliver_signal(task, sig, info);
out:
	irq_restore(flags);
	return ret;
}

/*
 * Send a signal to a task.
 */
int send_sig(struct task *task, int sig, int priv)
{
	return send_sig_info(task, sig, (void *) (unsigned long) (priv != 0));
}

/*
 * Send a signal to a task.
 */
int kill_proc_info(pid_t pid, int sig, siginfo_t *info)
{
	struct task *task;

	/* get task */
	task = get_task(pid);
	if (!task)
		return -ESRCH;

	/* send signal */
	return send_sig_info(task, sig, info);
}

/*
 * Send a signal to a task.
 */
int kill_proc(pid_t pid, int sig, int priv)
{
	return kill_proc_info(pid, sig, (void *) (unsigned long) (priv != 0));
}

/*
 * Send a signal to all tasks in a group.
 */
int kill_pg_info(pid_t pgrp, int sig, siginfo_t *info)
{
	int ret = -ESRCH, err, found = 0;
	struct list_head *pos;
	struct task *task;

	/* check group */
	if (pgrp <= 0)
		return -EINVAL;

	list_for_each(pos, &tasks_list) {
		task = list_entry(pos, struct task, list);
		if (task->pgrp == pgrp) {
			err = send_sig_info(task, sig, info);
			if (err)
				ret = err;
			else
				found++;
		}
	}

	if (found)
		ret = 0;

	return ret;
}

/*
 * Send a signal to all tasks in a group.
 */
int kill_pg(pid_t pgrp, int sig, int priv)
{
	return kill_pg_info(pgrp, sig, (void *) (unsigned long) (priv != 0));
}

/*
 * Kill something.
 */
static int kill_something_info(pid_t pid, int sig, siginfo_t *info)
{
	int err, ret = 0, count = 0;
	struct list_head *pos;
	struct task *task;

	/* check signal number (0 is ok : means check permission but do not send signal) */
	if (sig < 0 || sig >= _NSIG)
		return -EINVAL;

	/* send signal to all processes in the group of current task */
	if (pid == 0)
		return kill_pg_info(current->pgrp, sig, info);

	/* send signal to all processes (except init) */
	if (pid == -1) {
		list_for_each(pos, &tasks_list) {
			task = list_entry(pos, struct task, list);
			if (task->pid > 1 && task != current) {
				err = send_sig_info(task, sig, info);
				count++;
				if (err != -EPERM)
					ret = err;
			}
		}

		return count ? ret : -ESRCH;
	}

	/* signal to all processes in the group -pid */
	if (pid < 0)
		return kill_pg_info(-pid, sig, info);

	/* send signal to process identified by pid */
	return kill_proc_info(pid, sig, info);
}

/*
 * Is a user stack pointer on the alternate signal stack ?
 */
int on_sig_stack(unsigned long sp)
{
	return sp - current->sas_ss_sp < current->sas_ss_size;
}

/*
 * Get alternate signal stack flags.
 */
int sas_ss_flags(unsigned long sp)
{
	if (!current->sas_ss_size)
		return SS_DISABLE;

	return on_sig_stack(sp) ? SS_ONSTACK : 0;
}

/*
 * Get/set alternate signal stack system call.
 */
long sys_sigaltstack(const stack_t *uss, stack_t *uoss)
{
	unsigned long sp = user_stack_pointer(&current->thread.regs);
	stack_t ss, oss;

	/* get current stack */
	oss.ss_sp = (void *) current->sas_ss_sp;
	oss.ss_size = current->sas_ss_size;
	oss.ss_flags = sas_ss_flags(sp);

	/* set new stack */
	if (uss) {
		if (copy_from_user(&ss, uss, sizeof(stack_t)))
			return -EFAULT;

		/* can't change stack while running on it */
		if (on_sig_stack(sp))
			return -EPERM;

		/* check flags */
		if (ss.ss_flags & ~SS_DISABLE)
			return -EINVAL;

		if (ss.ss_flags & SS_DISABLE) {
			ss.ss_sp = NULL;
			ss.ss_size = 0;
		} else if (ss.ss_size < MINSIGSTKSZ) {
			return -ENOMEM;
		}

		current->sas_ss_sp = (unsigned long) ss.ss_sp;
		current->sas_ss_size = ss.ss_size;
	}

	/* return old stack */
	if (uoss && copy_to_user(uoss, &oss, sizeof(stack_t)))
		return -EFAULT;

	return 0;
}

/*
 * Handle user signal handler.
 */
static void handle_signal(struct registers *regs, int sig, siginfo_t *info, struct sigaction *act)
{
	sigset_t oldset;
	int ret;

	/* interrupted system call : return -EINTR or restart it after the handler (SA_RESTART) */
	if (syscall_number(regs) >= 0) {
		switch (syscall_return_value(regs)) {
			case -ERESTARTNOHAND:
				set_syscall_return_value(regs, -EINTR);
				break;
			case -ERESTARTSYS:
				if (!(act->sa_flags & SA_RESTART)) {
					set_syscall_return_value(regs, -EINTR);
					break;
				}
				/* fall through */
			case -ERESTARTNOINTR:
				syscall_restart(regs);
				break;
		}
	}

	/* sigmask to restore at the end of the handler (sigsuspend : sigmask before sigsuspend) */
	oldset = current->blocked;
	if (current->restore_sigmask) {
		oldset = current->saved_sigmask;
		current->restore_sigmask = 0;
	}

	/* build signal frame on user stack */
	ret = setup_signal_frame(sig, act, info, &oldset, regs);

	/* can't write on user stack : kill process */
	if (ret) {
		printk("Process %d (%s) : can't deliver signal %d (bad stack 0x%x)\n", current->pid, current->name, sig, user_stack_pointer(regs));
		do_exit(SIGSEGV);
	}

	/* one shot handler */
	if (act->sa_flags & SA_RESETHAND)
		act->sa_handler = SIG_DFL;

	/* block signals during handler : sa_mask + this signal (unless SA_NODEFER) */
	sigorsets(&current->blocked, &act->sa_mask);
	if (!(act->sa_flags & SA_NODEFER))
		sigaddset(&current->blocked, sig);
	sigdelsetmask(&current->blocked, sigmask(SIGKILL) | sigmask(SIGSTOP));
}

/*
 * Get next signal.
 */
static int next_signal(struct task *task, sigset_t *mask)
{
	unsigned long i, x, *s, *m;
	int sig = 0;

	/* find first signal */
	s = task->pending.signal.sig;
	m = mask->sig;
	for (i = 0; i < _NSIG_WORDS; i++, s++, m++) {
		x = *s & ~*m;
		if (x != 0) {
			sig = ffz(~x) + i * _NSIG_BPW + 1;
			break;
		}
	}

	return sig;
}

/*
 * Collect a signal.
 */
static int collect_signal(int sig, struct sigpending *list, siginfo_t *info)
{
	struct sigqueue *q, *first = NULL;
	struct list_head *pos;

	/* check pending list */
	if (!sigismember(&list->signal, sig))
		return 0;

	/* find signal in list */
	list_for_each(pos, &list->list) {
		q = list_entry(pos, struct sigqueue, list);
		if (q->info.si_signo == sig) {
			if (first)
				goto still_pending;
			first = q;
		}
	}

	/* delete signal from pending list */
	sigdelset(&list->signal, sig);

	/* collect signal */
	if (first) {
still_pending:
		list_del(&first->list);
		memcpy(info, &first->info, sizeof(siginfo_t));
		kfree(first);
		nr_queued_signals--;
		return 1;
	}

	/* signal not in the list */
	info->si_signo = sig;
	info->si_errno = 0;
	info->si_code = 0;
	info->__si_fields.__si_common.__first.__piduid.si_pid = 0;
	info->__si_fields.__si_common.__first.__piduid.si_uid = 0;
	return 1;
}

/*
 * Dequeue a signal.
 */
static int dequeue_signal(sigset_t *mask, siginfo_t *info)
{
	unsigned long flags;
	int sig;

	/* disable interrupts */
	irq_save(flags);

	/* get next signal */
	sig = next_signal(current, mask);
	if (!sig)
		goto out;

	/* collect signal */
	if (!collect_signal(sig, &current->pending, info))
		sig = 0;

out:
	irq_restore(flags);
	return sig;
}

/*
 * Notify parent process.
 */
void notify_parent(struct task *task, int sig)
{
	siginfo_t info;

	/* set signal information */
	info.si_signo = sig;
	info.si_errno = 0;
	info.si_code = SI_KERNEL;
	info.__si_fields.__si_common.__first.__piduid.si_pid = task->pid;

	/* send signal */
	send_sig_info(task->parent, sig, &info);
	wake_up(&task->parent->wait_child_exit);
}

/*
 * Handle a traced signal.
 */
static int ptrace_signal(int sig, siginfo_t *info)
{
	/* process not traced */
	if (!(current->ptrace & PT_PTRACED))
		return sig;

	/* let the debugger run */
	current->exit_code = sig;
	current->state = TASK_STOPPED;
	current->last_siginfo = info;
	notify_parent(current, SIGCHLD);
	schedule();
	current->last_siginfo = NULL;

	/* did the debugger cancel the sig ? */
	sig = current->exit_code;
	if (!sig)
		return sig;
	current->exit_code = 0;

	/* ingore SIGSTOP */
	if (sig == SIGSTOP)
		return 0;

	/* update signal information */
	if (sig != info->si_signo) {
		info->si_signo = sig;
		info->si_errno = 0;
		info->si_code = SI_USER;
		info->__si_fields.__si_common.__first.__piduid.si_pid = current->parent->pid;
		info->__si_fields.__si_common.__first.__piduid.si_uid = current->parent->uid;
	}

	/* if the (new) signal is now blocked, requeue it */
	if (sigismember(&current->blocked, sig)) {
		send_sig_info(current, sig, info);
		return 0;
	}

	return sig;
}

/*
 * Handle signal of current task.
 */
int do_signal(struct registers *regs)
{
	struct sigaction *act;
	siginfo_t info;
	long ret;
	int sig;

	for (;;) {
		/* get first unblocked signal */
		sig = dequeue_signal(&current->blocked, &info);
		if (!sig)
			break;

		/* traced process */
		if (sig != SIGKILL) {
			sig = ptrace_signal(sig, &info);
			if (!sig)
				continue;
		}

		/* get signal action (signal can have been changed by the tracer) */
		act = &current->sig->action[sig - 1];

		/* ignore signal handler */
		if (act->sa_handler == SIG_IGN)
			continue;

		/* default signal handler */
		if (act->sa_handler == SIG_DFL) {
			/* init task gets no signals it doesn't want */
			if (current->pid == 1)
				continue;

			switch (sig) {
				/* ignore those signals */
				case SIGCONT:
				case SIGCHLD:
				case SIGWINCH:
				case SIGURG:
					continue;
				case SIGSTOP:
				case SIGTSTP:
				case SIGTTIN:
				case SIGTTOU:
					current->state = TASK_STOPPED;
					current->exit_code = sig;
					notify_parent(current, SIGCHLD);
					schedule();
					continue;
				default:
					do_exit(sig);
					break;
			}
		}

		handle_signal(regs, sig, &info, act);
		return 1;
	}

	/* restore sigmask */
	if (current->restore_sigmask) {
		current->blocked = current->saved_sigmask;
		current->restore_sigmask = 0;
	}

	/* interrupted system call, no handler : redo it */
	ret = syscall_return_value(regs);
	if (syscall_number(regs) >= 0 && (ret == -ERESTARTSYS || ret == -ERESTARTNOHAND || ret == -ERESTARTNOINTR))
		syscall_restart(regs);

	return 0;
}

/*
 * Wait for a signal system call.
 */
long sys_rt_sigsuspend(sigset_t *unewset, size_t sigsetsize)
{
	struct registers *regs = &current->thread.regs;
	sigset_t knewset, oldset;

	/* check sigset size */
	if (sigsetsize != sizeof(sigset_t))
		return -EINVAL;

	/* copy new sigmask from user space */
	if (copy_from_user(&knewset, unewset, sizeof(sigset_t)))
		return -EFAULT;

	sigdelsetmask(&knewset, sigmask(SIGKILL) | sigmask(SIGSTOP));
	oldset = current->blocked;

	/* get registers */
	memcpy(regs, &current->thread.regs, sizeof(struct registers));

	/* wait for signal */
	set_syscall_return_value(regs, -EINTR);
	for (;;) {
		/* set new sigmask (an ignored signal restores the old one) */
		current->saved_sigmask = oldset;
		current->restore_sigmask = 1;
		current->blocked = knewset;

		/* sleep, unless a signal is already there */
		current->state = TASK_SLEEPING;
		if (!next_signal(current, &current->blocked))
			schedule();
		current->state = TASK_RUNNING;

		if (do_signal(regs))
			return -EINTR;
	}
}

/*
 * Examine pending signals.
 */
long sys_rt_sigpending(sigset_t *uset, size_t sigsetsize)
{
	sigset_t kset;

	/* check sigset size */
	if (sigsetsize != sizeof(sigset_t))
		return -EINVAL;

	/* get pending signals */
	kset = current->pending.signal;
	sigandsets(&kset, &current->blocked);

	/* copy signal set to user space */
	if (copy_to_user(uset, &kset, sizeof(sigset_t)))
		return -EFAULT;

	return 0;
}

/*
 * Sigaction system call (= change action taken by a process on receipt of a specific signal).
 */
long sys_rt_sigaction(int signum, const struct sigaction *act, struct sigaction *oldact, size_t sigsetsize)
{
	struct sigaction knewact, koldact;

	/* check sigset size */
	if (sigsetsize != sizeof(sigset_t))
		return -EINVAL;

	/* check signal */
	if (signum < 1 || signum > _NSIG)
		return -EINVAL;

	/* SIGSTOP and SIGKILL actions can't be redefined */
	if (act && (signum == SIGSTOP || signum == SIGKILL))
		return -EINVAL;

	/* copy new action from user space */
	if (act && copy_from_user(&knewact, act, sizeof(struct sigaction)))
		return -EFAULT;

	/* save old action */
	koldact = current->sig->action[signum - 1];

	/* set new action */
	if (act) {
		sigdelsetmask(&knewact.sa_mask, sigmask(SIGKILL) | sigmask(SIGSTOP));
		current->sig->action[signum - 1] = knewact;
	}

	/* return old action */
	if (oldact && copy_to_user(oldact, &koldact, sizeof(struct sigaction)))
		return -EFAULT;

	return 0;
}

/*
 * Change blocked signals system call.
 */
long sys_rt_sigprocmask(int how, const sigset_t *uset, sigset_t *uoldset, size_t sigsetsize)
{
	sigset_t kset, koldset = current->blocked;

	/* check sigset size */
	if (sigsetsize != sizeof(sigset_t))
		return -EINVAL;

	if (uset) {
		/* copy new set from user space */
		if (copy_from_user(&kset, uset, sizeof(sigset_t)))
			return -EFAULT;

		/* SIGKILL and SIGSTOP can't be blocked */
		sigdelsetmask(&kset, sigmask(SIGKILL) | sigmask(SIGSTOP));

		/* update sigmask */
		if (how == SIG_BLOCK)
			sigorsets(&current->blocked, &kset);
		else if (how == SIG_UNBLOCK)
			signandsets(&current->blocked, &kset);
		else if (how == SIG_SETMASK)
			current->blocked = kset;
		else
			return -EINVAL;
	}

	/* copy old sigmask to user space */
	if (uoldset && copy_to_user(uoldset, &koldset, sizeof(sigset_t)))
		return -EFAULT;

	return 0;
}

/*
 * Kill system call (send a signal to a process).
 */
long sys_kill(pid_t pid, int sig)
{
	siginfo_t info;

	/* set signal information */
	memset(&info, 0, sizeof(siginfo_t));
	info.si_signo = sig;
	info.si_errno = 0;
	info.si_code = SI_USER;
	info.__si_fields.__si_common.__first.__piduid.si_pid = current->pid;
	info.__si_fields.__si_common.__first.__piduid.si_uid = current->uid;

	/* send signal */
	return kill_something_info(pid, sig, &info);
}

/*
 * Thread kill system call (send a signal to a process).
 */
long sys_tkill(pid_t pid, int sig)
{
	/* only valid for single tasks */
	if (pid <= 0)
		return -EINVAL;

	return sys_kill(pid, sig);
}

/*
 * Wait for a signal.
 */
long sys_rt_sigtimedwait(const sigset_t *usigset, void *uinfo, const struct old_timespec *uts, size_t sigsetsize)
{
	time_t timeout = MAX_SCHEDULE_TIMEOUT;
	sigset_t these, old_blocked;
	struct old_timespec kts;
	siginfo_t kinfo;
	int sig;

	/* check sigset size */
	if (sigsetsize != sizeof(sigset_t))
		return -EINVAL;

	/* copy timeout from user space */
	if (uts && copy_from_user(&kts, uts, sizeof(struct old_timespec)))
		return -EFAULT;

	/* get signal set */
	if (copy_from_user(&these, usigset, sizeof(sigset_t)))
		return -EFAULT;
	sigdelsetmask(&these, sigmask(SIGKILL) | sigmask(SIGSTOP));
	signotset(&these);

	/* find signal */
	sig = dequeue_signal(&these, &kinfo);
	if (!sig) {
		old_blocked = current->blocked;
		sigandsets(&current->blocked, &these);

		/* prepare timeout */
		if (uts)
			timeout = old_timespec_to_jiffies(&kts) + (kts.tv_sec || kts.tv_nsec);

		/* goto sleep, unless a signal arrived since dequeue_signal() */
		current->state = TASK_SLEEPING;
		if (next_signal(current, &these))
			current->state = TASK_RUNNING;
		else
			timeout = schedule_timeout(timeout);

		/* check signals */
		sig = dequeue_signal(&these, &kinfo);
		current->blocked = old_blocked;
	}

	/* no signal */
	if (!sig)
		return timeout ? -EINTR : -EAGAIN;

	/* copy signal informations */
	if (uinfo && copy_to_user(uinfo, &kinfo, sizeof(siginfo_t)))
		return -EFAULT;

	return sig;
}
