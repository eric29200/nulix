#ifndef _TASK_H_
#define _TASK_H_

#include <proc/timer.h>
#include <mm/paging.h>
#include <mm/mmap.h>
#include <fs/fs.h>
#include <ipc/signal.h>
#include <ipc/sem.h>
#include <lib/list.h>
#include <x86/tls.h>
#include <x86/segment.h>
#include <x86/fpu.h>
#include <resource.h>
#include <stddef.h>

#define NGROUPS			32

#define TASK_RUNNING		1
#define TASK_SLEEPING		2
#define TASK_STOPPED		3
#define TASK_ZOMBIE		4

#define TASK_NAME_LEN		32
#define TASK_INITIAL_EFLAGS	0x00000202	/* interrupts enabled (bit 1 is reserved and always set) */

#define NR_OPEN			64
#define MAX_PATH_LEN		1024

/*
 * Task's memory structure.
 */
struct mm_struct {
	int				count;				/* reference counter */
	struct semaphore		mmap_sem;			/* protects memory regions and page tables */
	pgd_t *				pgd;				/* page directory */
	unsigned long			start_code;			/* user code segment start */
	unsigned long			end_code;			/* user code segment end */
	unsigned long			start_data;			/* user data segment start */
	unsigned long			end_data;			/* user data segment end */
	unsigned long			start_brk;			/* user BRK segment start */
	unsigned long			end_brk;			/* user BRK segment end */
	unsigned long			arg_start;			/* start argument */
	unsigned long			arg_end;			/* end argument */
	unsigned long			env_start;			/* start environ */
	unsigned long			env_end;			/* end environ */
	unsigned long			rss;				/* resident memory */
	struct desc_struct *		ldt;				/* Local Descriptor Table */
	size_t				ldt_size;			/* Local Descriptor Table size */
	unsigned long			swap_address;			/* swap address */
	uint32_t			swap_cnt;			/* swap counter */
	struct vm_area *		mmap;				/* virtual memory areas sorted list */
	struct vm_area *		mmap_avl;			/* virtual memory areas AVL tree */
	struct vm_area *		mmap_cache;			/* last virtual memory found */
};

/*
 * Task's thread structure.
 */
struct thread_struct {
	int				irq_count;				/* saved interrupt handler nesting count */
	int				bh_count;				/* saved bottom halves disable count */
	int				bh_running;				/* saved bottom half running flag */
	unsigned long			addr_limit;				/* highest address accessible through user pointers */
	unsigned long			kernel_stack;				/* kernel stack */
	unsigned long			sp;					/* kernel stack pointer */
#ifdef __x86_64__
	unsigned long			fs_base;				/* fs segment base address (Thread Local Storage) */
	unsigned long			gs_base;				/* gs segment base address */
#else
 	struct desc_struct		tls;					/* Thread Local Storage address */
#endif
	struct registers		regs;					/* saved registers at syscall entry */
	union fpu_state			fpu;					/* saved fpu/sse registers */
	int				(*kthread_func)(void *);		/* kernel threads : function ro run */
	void *				kthread_arg;				/* kernel threads : function argument */
};

/*
 * Task's file structure.
 */
struct files_struct {
	int				count;				/* reference counter */
	fd_set_t			close_on_exec;			/* close on exec bitmap */
	struct file *			filp[NR_OPEN];			/* opened files */
};

/*
 * Task's file system structure.
 */
struct fs_struct {
	int				count;				/* reference counter */
	uint16_t			umask;				/* umask */
	struct dentry *			pwd;				/* current working directory */
	struct dentry *			root;				/* root directory */
};

/*
 * Task's signal structure.
 */
struct signal_struct {
	int				count;				/* reference counter */
	struct sigaction		action[_NSIG];			/* signal handlers */
};

/*
 * I/O accounting.
 */
struct task_io_accounting {
	uint64_t			rchar;				/* bytes read */
	uint64_t			wchar;				/* bytes written */
	uint64_t			syscr;				/* number of read syscalls */
	uint64_t			syscw;				/* number of write syscalls */
	uint64_t			read_bytes;			/* number of bytes read from storage */
	uint64_t			write_bytes;			/* number of bytes written to storage */
	uint64_t			cancelled_write_bytes;		/* "negative" IO */
};

/*
 * Kernel task structure.
 */
struct task {
	unsigned long			flags;				/* process flags */
	int				memalloc;			/* > 0 : don't reclaim memory, but use reserved pages */
	pid_t				pid;				/* process id */
	pid_t				pgrp;				/* process group id */
	pid_t				session;			/* process session id */
	int				leader;				/* 1 if this process is the leader of the session */
	uint8_t				state;				/* process state */
	int				need_resched;			/* need reschedule ? */
	int				counter;			/* process counter (quantum) */
	int				priority;			/* process priority */
	int				yield;				/* give cpu to other processses at next schedule ? */
	char				name[TASK_NAME_LEN];		/* process name */
	uid_t				uid;				/* user id */
	uid_t				euid;				/* effective user id */
	uid_t				suid;				/* saved user id */
	uid_t				fsuid;				/* file system uid */
	gid_t				gid;				/* group id */
	gid_t				egid;				/* effective group id */
	gid_t				sgid;				/* saved group id */
	gid_t				fsgid;				/* file system gid */
	size_t				ngroups;			/* number of groups */
	gid_t				groups[NGROUPS];		/* groups */
	int				dumpable;			/* dumpable ? */
	uint32_t			ptrace;				/* ptrace flags */
	siginfo_t *			last_siginfo;			/* last signal informations */
	struct tty *			tty;				/* attached tty */
	time_t				utime;				/* amount of time (in jiffies) that this process has been scheduled in user mode */
	time_t				stime;				/* amount of time (in jiffies) that this process has been scheduled in kernel mode */
	time_t				cutime;				/* amount of time (in jiffies) that this process's waited-for children have been scheduled in user mode */
	time_t				cstime;				/* amount of time (int jiffies) that this process's waited-for children have been scheduled in user mode */
	time_t				start_time;			/* time process started after system boot */
	int			 	exit_code;			/* exit code */
	struct task *		 	parent;				/* parent process */
	struct sigpending		pending;			/* pending signals */
	sigset_t			blocked;			/* blocked signals */
	sigset_t			saved_sigmask;			/* saved signals mask */
	int				restore_sigmask;		/* saved signals mask must be restored */
	struct task_io_accounting	ioac;				/* i/o accounting */
	struct rlimit			rlim[RLIM_NLIMITS];		/* resource limits */
	unsigned long			sas_ss_sp;			/* alternate signal stack address */
	size_t				sas_ss_size;			/* alternate signal stack size */
	struct timer_event		real_timer;			/* timer */
	struct wait_queue_head 		wait_child_exit;		/* wait queue for child exit */
	struct thread_struct		thread;				/* thread stuff */
	int				link_count;			/* number of nested symbolic links being resolved */
	struct fs_struct *		fs;				/* file system stuff */
	struct files_struct *		files;				/* opened files */
	struct mm_struct *		mm;				/* memory regions */
	struct signal_struct *		sig;				/* signals */
	struct semaphore *		vfork_sem;			/* vfork semaphore */
	struct sem_undo *		semundo;			/* IPC semaphore undo requests */
	struct list_head		list;				/* next process */
};

/*
 * Binary program.
 */
struct binprm {
	char				buf[128];
	char				interp[128];
	const char *			filename;
	struct dentry *			dentry;
	char *				buf_args;
	char *				p;
	int				argc;
	int				argv_len;
	int				envc;
	int				envp_len;
	uid_t				e_uid;
	gid_t				e_gid;
	int				priv_change;
	int				dumpable;
	int				sh_bang;
};

struct task *create_kinit_task(void (*kinit_func)(struct task *));
struct task *create_init_task(struct task *parent);
int kernel_thread(int (*func)(void *), void *arg, unsigned long flags, const char *name);
int do_fork(unsigned long clone_flags, unsigned long user_sp);
void destroy_task(struct task *task);
struct task *get_task(pid_t pid);
struct mm_struct *task_alloc_mm();
struct mm_struct *task_dup_mm(struct mm_struct *mm);
void task_exit_signals(struct task *task);
void task_exit_fs(struct task *task);
void task_exit_files(struct task *task);
void task_exit_mm(struct task *task);
void task_exit_mmap(struct mm_struct *mm);
void mmput(struct mm_struct *mm);
void task_release_mmap(struct task *task);
int task_in_group(struct task *task, gid_t gid);

int search_binary_handler(struct binprm *bprm);
void copy_strings(struct binprm *bprm, int argc, char **argv);
int prepare_binprm(struct binprm *bprm);
int flush_old_exec(struct binprm *bprm);
void compute_creds(struct binprm *bprm);
int open_dentry(struct dentry *dentry, mode_t mode);
int read_exec(struct dentry *dentry, off_t offset, char *addr, size_t count);

pid_t sys_fork();
long sys_set_tid_address(int *tidptr);
pid_t sys_vfork();
long sys_clone(unsigned long flags, unsigned long newsp);
long sys_execve(const char *path, char *const argv[], char *const envp[]);
void do_exit(int error_code);
void sys_exit(int status);
void sys_exit_group(int status);
pid_t sys_waitpid(pid_t pid, int *wstatus, int options);
pid_t sys_wait4(pid_t pid, int *wstatus, int options, struct rusage *rusage);

#endif
