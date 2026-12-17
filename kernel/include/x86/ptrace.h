#ifndef _X86_PTRACE_H_
#define _X86_PTRACE_H_

/*
 * User registers (PTRACE_GETREGS).
 */
#ifdef __x86_64__
struct user_regs_struct {
	unsigned long			r15;
	unsigned long			r14;
	unsigned long			r13;
	unsigned long			r12;
	unsigned long			bp;
	unsigned long			bx;
	unsigned long			r11;
	unsigned long			r10;
	unsigned long			r9;
	unsigned long			r8;
	unsigned long			ax;
	unsigned long			cx;
	unsigned long			dx;
	unsigned long			si;
	unsigned long			di;
	unsigned long			orig_ax;
	unsigned long			ip;
	unsigned long			cs;
	unsigned long			flags;
	unsigned long			sp;
	unsigned long			ss;
	unsigned long			fs_base;
	unsigned long			gs_base;
	unsigned long			ds;
	unsigned long			es;
	unsigned long			fs;
	unsigned long			gs;
};

struct user_i387_struct {
	unsigned short			cwd;
	unsigned short			swd;
	unsigned short			twd;
	unsigned short			fop;
	unsigned long			rip;
	unsigned long			rdp;
	unsigned int			mxcsr;
	unsigned int			mxcsr_mask;
	unsigned int			st_space[32];
	unsigned int			xmm_space[64];
	unsigned int			padding[24];
};

struct user {
	struct user_regs_struct		regs;
	int				u_fpvalid;
	struct user_i387_struct		i387;
	unsigned long			u_tsize;
	unsigned long			u_dsize;
	unsigned long			u_ssize;
	unsigned long			start_code;
	unsigned long			start_stack;
	long				signal;
	int				reserved;
	struct user_regs_struct *	u_ar0;
	struct user_i387_struct *	u_fpstate;
	unsigned long			magic;
	char				u_comm[32];
	unsigned long			u_debugreg[8];
};
#else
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
#endif

struct task;

/* defined in x86/ptrace_*.c */
unsigned long getreg(struct task *child, unsigned long offset);

#endif