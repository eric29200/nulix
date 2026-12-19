#include <asm/uaccess.h>
#include <asm/segment.h>
#include <asm/fpu.h>
#include <proc/sched.h>
#include <ipc/signal.h>
#include <sys/syscall.h>
#include <string.h>
#include <stderr.h>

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

/*
 * Choose where to put a signal frame on user stack. FPU state is saved above the frame.
 */
static unsigned long get_sigframe(struct registers *regs, struct sigaction *act, size_t frame_size, unsigned long *fpstate)
{
	unsigned long sp = regs->sp;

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
	sc.edi = regs->di;
	sc.esi = regs->si;
	sc.ebp = regs->bp;
	sc.esp = regs->sp;
	sc.ebx = regs->bx;
	sc.edx = regs->dx;
	sc.ecx = regs->cx;
	sc.eax = regs->ax;
	sc.trapno = regs->int_no;
	sc.err = regs->err_code;
	sc.eip = regs->ip;
	sc.cs = regs->cs & 0xFFFF;
	sc.eflags = regs->flags;
	sc.esp_at_signal = regs->sp;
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
	regs->di = sc.edi;
	regs->si = sc.esi;
	regs->bp = sc.ebp;
	regs->bx = sc.ebx;
	regs->dx = sc.edx;
	regs->cx = sc.ecx;
	regs->ip = sc.eip;
	regs->cs = USER_CSEG;
	regs->flags = (regs->flags & ~FIX_EFLAGS) | (sc.eflags & FIX_EFLAGS);
	regs->sp = sc.esp;
	regs->ss = USER_DSEG;

	/* this is not a system call anymore */
	regs->orig_ax = -1;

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
	uint32_t nr;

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
	nr = __NR_sigreturn;
	memcpy(frame.retcode + 2, &nr, sizeof(uint32_t));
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
	regs->sp = (unsigned long) uframe;
	regs->ip = (unsigned long) act->sa_handler;
	regs->ax = sig;
	regs->dx = 0;
	regs->cx = 0;
	regs->ds = regs->es = regs->ss = USER_DSEG;
	regs->cs = USER_CSEG;
	regs->flags &= ~0x100;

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
	uint32_t nr;

	/* choose frame location */
	uframe = (struct rt_sigframe *) get_sigframe(regs, act, sizeof(struct rt_sigframe), &fpstate);

	/* signal informations */
	if (copy_to_user(&uframe->info, info, sizeof(siginfo_t)))
		return -EFAULT;

	/* user context */
	memset(&uc, 0, sizeof(struct ucontext));
	uc.uc_stack.ss_sp = (void *) current->sas_ss_sp;
	uc.uc_stack.ss_size = current->sas_ss_size;
	uc.uc_stack.ss_flags = sas_ss_flags(regs->sp);
	uc.uc_sigmask = *oldset;
	if (copy_to_user(&uframe->uc, &uc, offsetof(struct ucontext, uc_mcontext))
	    || copy_to_user(&uframe->uc.uc_sigmask, &uc.uc_sigmask, sizeof(sigset_t)))
		return -EFAULT;

	/* save interrupted context */
	if (setup_sigcontext(&uframe->uc.uc_mcontext, fpstate, regs, oldset->sig[0]))
		return -EFAULT;

	/* trampoline code : "movl $__NR_rt_sigreturn, %eax ; int $0x80" */
	retcode[0] = 0xB8;
	nr = __NR_rt_sigreturn;
	memcpy(retcode + 1, &nr, sizeof(uint32_t));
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
	regs->sp = (unsigned long) uframe;
	regs->ip = (unsigned long) act->sa_handler;
	regs->ax = sig;
	regs->dx = hdr[2];
	regs->cx = hdr[3];
	regs->ds = regs->es = regs->ss = USER_DSEG;
	regs->cs = USER_CSEG;
	regs->flags &= ~0x100;

	return 0;
}

/*
 * Build a signal frame on user stack and make the process run the handler.
 */
int setup_signal_frame(int sig, struct sigaction *act, siginfo_t *info, sigset_t *oldset, struct registers *regs)
{
	if (act->sa_flags & SA_SIGINFO)
		return setup_rt_frame(sig, act, info, oldset, regs);

	return setup_frame(sig, act, oldset, regs);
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
	frame = (struct sigframe *) (regs->sp - 8);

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
	frame = (struct rt_sigframe *) (regs->sp - 4);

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
