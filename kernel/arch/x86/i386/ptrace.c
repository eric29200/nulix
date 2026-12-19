#include <asm/ptrace.h>
#include <proc/sched.h>
#include <stdio.h>

/* registers order in struct user_regs_struct */
#define EBX				0
#define ECX				1
#define EDX				2
#define ESI				3
#define EDI				4
#define EBP				5
#define EAX				6
#define DS				7
#define ES				8
#define FS				9
#define GS				10
#define ORIG_EAX			11
#define EIP				12
#define CS 				13
#define EFL				14
#define UESP				15
#define SS				16

/*
 * Get a register value.
 */
unsigned long getreg(struct task *child, unsigned long offset)
{
	switch (offset / sizeof(unsigned long)) {
		case FS:
			return child->thread.regs.fs & 0xFFFF;
		case GS:
			return child->thread.regs.gs & 0xFFFF;
		case DS:
			return child->thread.regs.ds & 0xFFFF;
		case ES:
			return child->thread.regs.es & 0xFFFF;
		case SS:
			return child->thread.regs.ss & 0xFFFF;
		case CS:
			return child->thread.regs.cs & 0xFFFF;
		case EIP:
			return child->thread.regs.ip;
		case UESP:
			return child->thread.regs.sp;
		case EAX:
			return child->thread.regs.ax;
		case EBX:
			return child->thread.regs.bx;
		case ECX:
			return child->thread.regs.cx;
		case EDX:
			return child->thread.regs.dx;
		case ESI:
			return child->thread.regs.si;
		case EDI:
			return child->thread.regs.di;
		case EBP:
			return child->thread.regs.bp;
		case EFL:
			return child->thread.regs.flags;
		case ORIG_EAX:
			return child->thread.regs.orig_ax;
		default:
			printk("getreg: bad register in getreg() : %d\n", offset / sizeof(unsigned long));
			break;
	}

	return 0;
}
