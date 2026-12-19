#include <asm/uaccess.h>
#include <asm/segment.h>
#include <asm/fpu.h>
#include <proc/sched.h>
#include <ipc/signal.h>
#include <string.h>
#include <stderr.h>

/* rflags bits a process can change through sigreturn (not interrupt flag, I/O privilege level...) */
#define FIX_EFLAGS		(0x40000 | 0x10000 | 0x800 | 0x400 | 0x100 | 0x80 | 0x40 | 0x10 | 0x04 | 0x01)

/* x86_64 ABI : functions can use 128 bytes below the stack pointer */
#define RED_ZONE_SIZE		128

/*
 * Signal frame pushed on user stack before calling a handler : handler(sig, &frame->info, &frame->uc).
 */
struct rt_sigframe {
	unsigned long		pretcode;	/* return address of the handler = C library restorer, which calls rt_sigreturn */
	struct ucontext		uc;
	siginfo_t		info;
};

/*
 * Choose where to put a signal frame on user stack. FPU state is saved above the frame.
 */
static unsigned long get_sigframe(struct registers *regs, struct sigaction *act, unsigned long *fpstate)
{
	unsigned long sp = regs->sp - RED_ZONE_SIZE;

	/* switch to alternate signal stack (unless already on it) */
	if ((act->sa_flags & SA_ONSTACK) && current->sas_ss_size && !on_sig_stack(regs->sp))
		sp = current->sas_ss_sp + current->sas_ss_size;

	/* FPU state (fxsave needs 16 bytes alignment) */
	sp = (sp - sizeof(union fpu_state)) & ~15UL;
	*fpstate = sp;

	/* frame : x86_64 ABI wants (rsp + 8) 16 bytes aligned at function entry */
	sp -= sizeof(struct rt_sigframe);
	sp = (sp & ~15UL) - 8;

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
	sc.r8 = regs->r8;
	sc.r9 = regs->r9;
	sc.r10 = regs->r10;
	sc.r11 = regs->r11;
	sc.r12 = regs->r12;
	sc.r13 = regs->r13;
	sc.r14 = regs->r14;
	sc.r15 = regs->r15;
	sc.di = regs->di;
	sc.si = regs->si;
	sc.bp = regs->bp;
	sc.bx = regs->bx;
	sc.dx = regs->dx;
	sc.ax = regs->ax;
	sc.cx = regs->cx;
	sc.sp = regs->sp;
	sc.ip = regs->ip;
	sc.flags = regs->flags;
	sc.cs = regs->cs;
	sc.ss = regs->ss;
	sc.err = regs->err_code;
	sc.trapno = regs->int_no;
	sc.oldmask = mask;
	sc.fpstate = fpstate;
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
static int restore_sigcontext(struct registers *regs, struct sigcontext *usc, unsigned long *ax)
{
	DECLARE_FPU_STATE(fpu);
	struct sigcontext sc;

	/* get saved context */
	if (copy_from_user(&sc, usc, sizeof(struct sigcontext)))
		return -EFAULT;

	/* iretq faults in kernel mode on non canonical addresses */
	if (sc.ip >= USTACK_START)
		return -EFAULT;

	/* restore registers */
	regs->r8 = sc.r8;
	regs->r9 = sc.r9;
	regs->r10 = sc.r10;
	regs->r11 = sc.r11;
	regs->r12 = sc.r12;
	regs->r13 = sc.r13;
	regs->r14 = sc.r14;
	regs->r15 = sc.r15;
	regs->di = sc.di;
	regs->si = sc.si;
	regs->bp = sc.bp;
	regs->bx = sc.bx;
	regs->dx = sc.dx;
	regs->cx = sc.cx;
	regs->ip = sc.ip;
	regs->cs = USER_CSEG;
	regs->flags = (regs->flags & ~FIX_EFLAGS) | (sc.flags & FIX_EFLAGS);
	regs->sp = sc.sp;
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

	*ax = sc.ax;
	return 0;
}

/*
 * Build a signal frame on user stack and make the process run the handler.
 */
int setup_signal_frame(int sig, struct sigaction *act, siginfo_t *info, sigset_t *oldset, struct registers *regs)
{
	struct rt_sigframe *uframe;
	unsigned long fpstate;
	struct ucontext uc;

	/* x86_64 C libraries always give a restorer (stack could be not executable) */
	if (!(act->sa_flags & SA_RESTORER))
		return -EFAULT;

	/* choose frame location */
	uframe = (struct rt_sigframe *) get_sigframe(regs, act, &fpstate);

	/* signal informations */
	if (copy_to_user(&uframe->info, info, sizeof(siginfo_t)))
		return -EFAULT;

	/* user context */
	memset(&uc, 0, sizeof(struct ucontext));
	uc.uc_stack.ss_sp = (void *) current->sas_ss_sp;
	uc.uc_stack.ss_size = current->sas_ss_size;
	uc.uc_stack.ss_flags = sas_ss_flags(regs->sp);
	uc.uc_sigmask = *oldset;
	if (copy_to_user(&uframe->uc, &uc, sizeof(struct ucontext)))
		return -EFAULT;

	/* save interrupted context */
	if (setup_sigcontext(&uframe->uc.uc_mcontext, fpstate, regs, oldset->sig[0]))
		return -EFAULT;

	/* return address of the handler */
	if (put_user((unsigned long) act->sa_restorer, &uframe->pretcode))
		return -EFAULT;

	/* run handler(sig, &info, &uc) */
	regs->di = sig;
	regs->si = (unsigned long) &uframe->info;
	regs->dx = (unsigned long) &uframe->uc;
	regs->ax = 0;
	regs->sp = (unsigned long) uframe;
	regs->ip = (unsigned long) act->sa_handler;
	regs->cs = USER_CSEG;
	regs->ss = USER_DSEG;
	regs->flags &= ~(0x400 | 0x100);

	return 0;
}

/*
 * Signal return system call.
 */
long sys_rt_sigreturn()
{
	struct registers *regs = &current->thread.regs;
	struct rt_sigframe *frame;
	unsigned long ax;
	sigset_t set;

	/* handler popped pretcode */
	frame = (struct rt_sigframe *) (regs->sp - sizeof(unsigned long));

	/* restore blocked signals */
	if (copy_from_user(&set, &frame->uc.uc_sigmask, sizeof(sigset_t)))
		goto badframe;
	sigdelsetmask(&set, sigmask(SIGKILL) | sigmask(SIGSTOP));
	current->blocked = set;

	/* restore registers */
	if (restore_sigcontext(regs, &frame->uc.uc_mcontext, &ax))
		goto badframe;

	/* return value = rax of interrupted code */
	return ax;
badframe:
	do_exit(SIGSEGV);
	return 0;
}
