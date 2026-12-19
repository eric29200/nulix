#ifndef _X86_PTRACE_H_
#define _X86_PTRACE_H_

/*
 * User registers (PTRACE_GETREGS).
 */
struct user_regs_struct {
	unsigned long			bx;
	unsigned long			cx;
	unsigned long			dx;
	unsigned long			si;
	unsigned long			di;
	unsigned long			bp;
	unsigned long			ax;
	unsigned long			ds;
	unsigned long			es;
	unsigned long			fs;
	unsigned long			gs;
	unsigned long			orig_ax;
	unsigned long			ip;
	unsigned long			cs;
	unsigned long			flags;
	unsigned long			sp;
	unsigned long			ss;
};

struct user_i387_struct {
	long				cwd;
	long				swd;
	long				twd;
	long				fip;
	long				fcs;
	long				foo;
	long				fos;
	long				st_space[20];
};

struct user {
	struct user_regs_struct		regs;
	int				u_fpvalid;
	struct user_i387_struct		i387;
	unsigned long int		u_tsize;
	unsigned long int		u_dsize;
	unsigned long int		u_ssize;
	unsigned long			start_code;
	unsigned long			start_stack;
	unsigned long			u_ar0;
	struct user_i387_struct *	u_fpstate;
	unsigned long			magic;
	char				u_comm[32];
	int				u_debugreg[8];
};

struct task;

/* defined in arch/x86/$(ARCH)/ptrace.c */
unsigned long getreg(struct task *child, unsigned long offset);

#endif
