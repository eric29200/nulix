#include <proc/sched.h>
#include <ipc/signal.h>
#include <proc/ptrace.h>
#include <sys/syscall.h>
#include <x86/uaccess.h>
#include <x86/segment.h>
#include <x86/interrupt.h>
#include <x86/fpu.h>
#include <stdio.h>
#include <stderr.h>

#define MAX_QUEUED_SIGNALS	1024

/* eflags bits a process can change through sigreturn (not interrupt flag, I/O privilege level...) */
#define FIX_EFLAGS		(0x40000 | 0x10000 | 0x800 | 0x400 | 0x100 | 0x80 | 0x40 | 0x10 | 0x04 | 0x01)

/*
 * Signal frame pushed on user stack before calling a handler :
 *
 *	esp ->	pretcode	return address of the handler = signal return trampoline
 *		sig		handler argument
 *		sc		interrupted context (registers)
 *		extramask	blocked signals to restore (33 to 64, 1 to 32 are in sc.oldmask)
 *		retcode		trampoline code, used if the C library gave no restorer
 *
 * Trampoline : "popl %eax ; movl $__NR_sigreturn, %eax ; int $0x80" -> in sigreturn, user esp = &frame->sc.
 */
struct sigframe {
	unsigned long		pretcode;
	int			sig;
	struct sigcontext	sc;
	unsigned long		extramask[_NSIG_WORDS - 1];
	char			retcode[8];
};

/*
 * Signal frame of SA_SIGINFO handlers : handler(sig, &frame->info, &frame->uc).
 *
 * Trampoline : "movl $__NR_rt_sigreturn, %eax ; int $0x80" -> in rt_sigreturn, user esp = &frame->sig.
 */
struct rt_sigframe {
	unsigned long		pretcode;
	int			sig;
	unsigned long		pinfo;
	unsigned long		puc;
	siginfo_t		info;
	struct ucontext		uc;
	char			retcode[8];
};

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
static int on_sig_stack(unsigned long sp)
{
	return sp - current->sas_ss_sp < current->sas_ss_size;
}

/*
 * Get alternate signal stack flags.
 */
static int sas_ss_flags(unsigned long sp)
{
	if (!current->sas_ss_size)
		return SS_DISABLE;

	return on_sig_stack(sp) ? SS_ONSTACK : 0;
}

/*
 * Choose where to put a signal frame on user stack. FPU state is saved above the frame.
 */
static unsigned long get_sigframe(struct registers *regs, struct sigaction *act, size_t frame_size, unsigned long *fpstate)
{
	unsigned long sp = regs->useresp;

	/* switch to alternate signal stack (unless already on it) */
	if ((act->sa_flags & SA_ONSTACK) && current->sas_ss_size && !on_sig_stack(sp))
		sp = current->sas_ss_sp + current->sas_ss_size;

	/* FPU state (fxsave needs 16 bytes alignment) */
	sp = (sp - sizeof(union fpu_state)) & ~15UL;
	*fpstate = sp;

	/* frame : i386 ABI wants (esp + 4) 16 bytes aligned at function entry */
	sp -= frame_size;
	sp = ((sp + 4) & ~15UL) - 4;

	return sp;
}

/*
 * Save registers and FPU state on user stack.
 */
static int setup_sigcontext(struct sigcontext *usc, unsigned long fpstate, struct registers *regs, unsigned long mask)
{
	DECLARE_FPU_STATE(fpu);
	struct sigcontext sc;

	/* registers */
	memset(&sc, 0, sizeof(struct sigcontext));
	sc.gs = regs->gs & 0xFFFF;
	sc.fs = regs->fs & 0xFFFF;
	sc.es = regs->es & 0xFFFF;
	sc.ds = regs->ds & 0xFFFF;
	sc.edi = regs->edi;
	sc.esi = regs->esi;
	sc.ebp = regs->ebp;
	sc.esp = regs->useresp;
	sc.ebx = regs->ebx;
	sc.edx = regs->edx;
	sc.ecx = regs->ecx;
	sc.eax = regs->eax;
	sc.trapno = regs->int_no;
	sc.err = regs->err_code;
	sc.eip = regs->eip;
	sc.cs = regs->cs & 0xFFFF;
	sc.eflags = regs->eflags;
	sc.esp_at_signal = regs->useresp;
	sc.ss = regs->ss & 0xFFFF;
	sc.fpstate = fpstate;
	sc.oldmask = mask;
	if (copy_to_user(usc, &sc, sizeof(struct sigcontext)))
		return -EFAULT;

	/* FPU registers */
	fpu_save(fpu);
	if (copy_to_user((void *) fpstate, fpu, sizeof(union fpu_state)))
		return -EFAULT;

	/* handler starts with clean FPU registers */
	fpu_reset();

	return 0;
}

/*
 * Restore registers and FPU state from user stack.
 */
static int restore_sigcontext(struct registers *regs, struct sigcontext *usc, unsigned long *eax)
{
	DECLARE_FPU_STATE(fpu);
	struct sigcontext sc;

	/* get saved context */
	if (copy_from_user(&sc, usc, sizeof(struct sigcontext)))
		return -EFAULT;

	/* restore registers */
	regs->gs = (sc.gs & 3) == 3 ? sc.gs : 0;
	regs->fs = (sc.fs & 3) == 3 ? sc.fs : 0;
	regs->es = (sc.es & 3) == 3 ? sc.es : USER_DSEG;
	regs->ds = (sc.ds & 3) == 3 ? sc.ds : USER_DSEG;
	regs->edi = sc.edi;
	regs->esi = sc.esi;
	regs->ebp = sc.ebp;
	regs->ebx = sc.ebx;
	regs->edx = sc.edx;
	regs->ecx = sc.ecx;
	regs->eip = sc.eip;
	regs->cs = USER_CSEG;
	regs->eflags = (regs->eflags & ~FIX_EFLAGS) | (sc.eflags & FIX_EFLAGS);
	regs->useresp = sc.esp;
	regs->ss = USER_DSEG;

	/* this is not a system call anymore */
	regs->orig_eax = -1;

	/* restore FPU registers */
	if (sc.fpstate) {
		if (copy_from_user(fpu, (void *) sc.fpstate, sizeof(union fpu_state)))
			return -EFAULT;
		fpu_restore_user(fpu);
	} else {
		fpu_reset();
	}

	*eax = sc.eax;
	return 0;
}

/*
 * Build a signal frame on user stack and make the process run the handler.
 */
static int setup_frame(int sig, struct sigaction *act, sigset_t *oldset, struct registers *regs)
{
	struct sigframe frame, *uframe;
	unsigned long fpstate;

	/* choose frame location */
	uframe = (struct sigframe *) get_sigframe(regs, act, sizeof(struct sigframe), &fpstate);

	/* save interrupted context */
	if (setup_sigcontext(&uframe->sc, fpstate, regs, oldset->sig[0]))
		return -EFAULT;

	/* build frame */
	memset(&frame, 0, sizeof(struct sigframe));
	frame.sig = sig;
	frame.extramask[0] = oldset->sig[1];

	/* trampoline code : "popl %eax ; movl $__NR_sigreturn, %eax ; int $0x80" */
	frame.retcode[0] = 0x58;
	frame.retcode[1] = 0xB8;
	*((unsigned long *) (frame.retcode + 2)) = __NR_sigreturn;
	frame.retcode[6] = 0xCD;
	frame.retcode[7] = 0x80;

	/* return address of the handler */
	if (act->sa_flags & SA_RESTORER)
		frame.pretcode = (unsigned long) act->sa_restorer;
	else
		frame.pretcode = (unsigned long) uframe->retcode;

	/* copy frame (context is already copied) */
	if (copy_to_user(uframe, &frame, offsetof(struct sigframe, sc))
	    || copy_to_user(uframe->extramask, frame.extramask, sizeof(struct sigframe) - offsetof(struct sigframe, extramask)))
		return -EFAULT;

	/* run handler(sig) */
	regs->useresp = (unsigned long) uframe;
	regs->eip = (unsigned long) act->sa_handler;
	regs->eax = sig;
	regs->edx = 0;
	regs->ecx = 0;
	regs->ds = regs->es = regs->ss = USER_DSEG;
	regs->cs = USER_CSEG;
	regs->eflags &= ~0x100;

	return 0;
}

/*
 * Build a signal frame on user stack and make the process run the handler (SA_SIGINFO handlers).
 */
static int setup_rt_frame(int sig, struct sigaction *act, siginfo_t *info, sigset_t *oldset, struct registers *regs)
{
	unsigned long fpstate, hdr[4];
	struct rt_sigframe *uframe;
	struct ucontext uc;
	char retcode[8];

	/* choose frame location */
	uframe = (struct rt_sigframe *) get_sigframe(regs, act, sizeof(struct rt_sigframe), &fpstate);

	/* signal informations */
	if (copy_to_user(&uframe->info, info, sizeof(siginfo_t)))
		return -EFAULT;

	/* user context */
	memset(&uc, 0, sizeof(struct ucontext));
	uc.uc_stack.ss_sp = (void *) current->sas_ss_sp;
	uc.uc_stack.ss_size = current->sas_ss_size;
	uc.uc_stack.ss_flags = sas_ss_flags(regs->useresp);
	uc.uc_sigmask = *oldset;
	if (copy_to_user(&uframe->uc, &uc, offsetof(struct ucontext, uc_mcontext))
	    || copy_to_user(&uframe->uc.uc_sigmask, &uc.uc_sigmask, sizeof(sigset_t)))
		return -EFAULT;

	/* save interrupted context */
	if (setup_sigcontext(&uframe->uc.uc_mcontext, fpstate, regs, oldset->sig[0]))
		return -EFAULT;

	/* trampoline code : "movl $__NR_rt_sigreturn, %eax ; int $0x80" */
	retcode[0] = 0xB8;
	*((unsigned long *) (retcode + 1)) = __NR_rt_sigreturn;
	retcode[5] = 0xCD;
	retcode[6] = 0x80;
	retcode[7] = 0;
	if (copy_to_user(uframe->retcode, retcode, sizeof(retcode)))
		return -EFAULT;

	/* return address and arguments of the handler */
	hdr[0] = (act->sa_flags & SA_RESTORER) ? (unsigned long) act->sa_restorer : (unsigned long) uframe->retcode;
	hdr[1] = sig;
	hdr[2] = (unsigned long) &uframe->info;
	hdr[3] = (unsigned long) &uframe->uc;
	if (copy_to_user(uframe, hdr, sizeof(hdr)))
		return -EFAULT;

	/* run handler(sig, &info, &uc) */
	regs->useresp = (unsigned long) uframe;
	regs->eip = (unsigned long) act->sa_handler;
	regs->eax = sig;
	regs->edx = hdr[2];
	regs->ecx = hdr[3];
	regs->ds = regs->es = regs->ss = USER_DSEG;
	regs->cs = USER_CSEG;
	regs->eflags &= ~0x100;

	return 0;
}

/*
 * Get/set alternate signal stack system call.
 */
long sys_sigaltstack(const stack_t *uss, stack_t *uoss)
{
	unsigned long sp = current->thread.regs.useresp;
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
	if ((int) regs->orig_eax >= 0) {
		switch ((int) regs->eax) {
			case -ERESTARTNOHAND:
				regs->eax = -EINTR;
				break;
			case -ERESTARTSYS:
				if (!(act->sa_flags & SA_RESTART)) {
					regs->eax = -EINTR;
					break;
				}
				/* fall through */
			case -ERESTARTNOINTR:
				regs->eax = regs->orig_eax;
				regs->eip -= 2;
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
	if (act->sa_flags & SA_SIGINFO)
		ret = setup_rt_frame(sig, act, info, &oldset, regs);
	else
		ret = setup_frame(sig, act, &oldset, regs);

	/* can't write on user stack : kill process */
	if (ret) {
		printk("Process %d (%s) : can't deliver signal %d (bad stack 0x%x)\n", current->pid, current->name, sig, regs->useresp);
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
	if ((int) regs->orig_eax >= 0 && ((int) regs->eax == -ERESTARTSYS || (int) regs->eax == -ERESTARTNOHAND || (int) regs->eax == -ERESTARTNOINTR)) {
 		regs->eax = regs->orig_eax;
 		regs->eip -= 2;
 	}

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
	regs->eax = -EINTR;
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
 * Signal return system call.
 */
long sys_sigreturn()
{
	struct registers *regs = &current->thread.regs;
	struct sigframe *frame;
	unsigned long eax;
	sigset_t set;

	/* trampoline popped pretcode and sig */
	frame = (struct sigframe *) (regs->useresp - 8);

	/* restore blocked signals */
	if (get_user(set.sig[0], &frame->sc.oldmask) || get_user(set.sig[1], &frame->extramask[0]))
		goto badframe;
	sigdelsetmask(&set, sigmask(SIGKILL) | sigmask(SIGSTOP));
	current->blocked = set;

	/* restore registers */
	if (restore_sigcontext(regs, &frame->sc, &eax))
		goto badframe;

	/* return value = eax of interrupted code */
	return eax;
badframe:
	do_exit(SIGSEGV);
	return 0;
}

/*
 * Signal return system call (end of a SA_SIGINFO signal handler, see struct rt_sigframe).
 */
long sys_rt_sigreturn()
{
	struct registers *regs = &current->thread.regs;
	struct rt_sigframe *frame;
	unsigned long eax;
	sigset_t set;

	/* trampoline popped pretcode */
	frame = (struct rt_sigframe *) (regs->useresp - 4);

	/* restore blocked signals */
	if (copy_from_user(&set, &frame->uc.uc_sigmask, sizeof(sigset_t)))
		goto badframe;
	sigdelsetmask(&set, sigmask(SIGKILL) | sigmask(SIGSTOP));
	current->blocked = set;

	/* restore registers */
	if (restore_sigcontext(regs, &frame->uc.uc_mcontext, &eax))
		goto badframe;

	/* return value = eax of interrupted code */
	return eax;
badframe:
	do_exit(SIGSEGV);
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
