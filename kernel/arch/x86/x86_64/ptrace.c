#include <asm/ptrace.h>
#include <proc/sched.h>
#include <stdio.h>

#define REG(name)		offsetof(struct user_regs_struct, name)

/*
 * Get a register value.
 */
unsigned long getreg(struct task *child, unsigned long offset)
{
	struct registers *regs = &child->thread.regs;

	switch (offset) {
		case REG(r15):
			return regs->r15;
		case REG(r14):
			return regs->r14;
		case REG(r13):
			return regs->r13;
		case REG(r12):
			return regs->r12;
		case REG(bp):
			return regs->bp;
		case REG(bx):
			return regs->bx;
		case REG(r11):
			return regs->r11;
		case REG(r10):
			return regs->r10;
		case REG(r9):
			return regs->r9;
		case REG(r8):
			return regs->r8;
		case REG(ax):
			return regs->ax;
		case REG(cx):
			return regs->cx;
		case REG(dx):
			return regs->dx;
		case REG(si):
			return regs->si;
		case REG(di):
			return regs->di;
		case REG(orig_ax):
			return regs->orig_ax;
		case REG(ip):
			return regs->ip;
		case REG(cs):
			return regs->cs;
		case REG(flags):
			return regs->flags;
		case REG(sp):
			return regs->sp;
		case REG(ss):
			return regs->ss;
		case REG(fs_base):
			return child->thread.arch.fs_base;
		case REG(gs_base):
			return child->thread.arch.gs_base;
		default:
			/* ds, es, fs and gs selectors are not used */
			return 0;
	}
}
