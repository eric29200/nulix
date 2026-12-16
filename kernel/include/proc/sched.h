#ifndef _SCHED_H_
#define _SCHED_H_

#include <x86/process.h>
#include <proc/task.h>
#include <proc/wait.h>

#define TASK_RETURN_ADDRESS		(~0UL)
#define DEF_PRIORITY			(20 * HZ / 100)	/* 200 ms time slices */

#define FSHIFT				11		/* nr of bits of precision */
#define FIXED_1				(1 << FSHIFT)	/* 1.0 as fixed-point */
#define LOAD_FREQ			(5 * HZ)	/* 5 sec intervals */
#define EXP_1				1884		/* 1/exp(5sec/1min) as fixed-point */
#define EXP_5				2014		/* 1/exp(5sec/5min) */
#define EXP_15				2037		/* 1/exp(5sec/15min) */

#define CLONE_VM			0x00000100	/* set if VM shared between processes */
#define CLONE_FS			0x00000200	/* set if fs info shared between processes */
#define CLONE_FILES			0x00000400	/* set if open files shared between processes */
#define CLONE_SIGHAND			0x00000800	/* set if signal handlers and blocked signals shared */
#define CLONE_PTRACE			0x00002000	/* set if we want to let tracing continue on the child too */
#define CLONE_VFORK			0x00004000	/* set if the parent wants the child to wake it up on mm_release */
#define CLONE_PARENT			0x00008000	/* set if we want to have the same parent as the cloner */
#define CLONE_THREAD			0x00010000	/* Same thread group? */
#define CLONE_NEWNS			0x00020000	/* New namespace group? */

#define	MAX_SCHEDULE_TIMEOUT		LONG_MAX

#define current 			get_current()
#define suser()				((current)->euid == 0)

#define CALC_LOAD(load, exp,n ) \
	load *= exp; \
	load += n*(FIXED_1-exp); \
	load >>= FSHIFT;

/*
 * Get current task.
 */
static inline struct task *get_current()
{
	return (struct task *) (get_stack_pointer() & ~(THREAD_SIZE - 1UL));
}

/*
 * Get nice value of a task (-20..20).
 */
static inline int task_nice(struct task *task)
{
	return 20 - (task->priority * 20 + DEF_PRIORITY / 2) / DEF_PRIORITY;
}

/*
 * Check if a process has pending signals.
 */
static inline int signal_pending(struct task *task)
{
	sigset_t *pending = &task->pending.signal;
	unsigned long ready = 0;
	int i;

	switch (_NSIG_WORDS) {
		case 1:
			ready |= pending->sig[0] & ~task->blocked.sig[0];
			break;
		case 2:
			ready |= pending->sig[1] & ~task->blocked.sig[1];
			ready |= pending->sig[0] & ~task->blocked.sig[0];
			break;
		case 4:
			ready |= pending->sig[3] & ~task->blocked.sig[3];
			ready |= pending->sig[2] & ~task->blocked.sig[2];
			ready |= pending->sig[1] & ~task->blocked.sig[1];
			ready |= pending->sig[0] & ~task->blocked.sig[0];
			break;
		default:
			for (i = 0; i < _NSIG_WORDS; i++)
				ready |= pending->sig[i] & ~task->blocked.sig[i];
			break;
	}

	return ready != 0;
}

extern unsigned long avenrun[];				/* Load averages */

extern struct task *init_task;
extern struct list_head tasks_list;
extern int nr_tasks;
extern pid_t last_pid;

int init_scheduler(void (*kinit_func)(struct task *));
int spawn_init();
struct task *find_task(pid_t pid);
pid_t get_next_pid();
void schedule();
time_t schedule_timeout(time_t timeout);
void do_timer_interrupt(int user_mode);
size_t count_running_tasks();

void wake_up_process(struct task *task);

long sys_sched_yield();
pid_t sys_getpid();
pid_t sys_getppid();
pid_t sys_getpgid(pid_t pid);
pid_t sys_gettid();
uid_t sys_getuid();
gid_t sys_getgid();
gid_t sys_getegid();
uid_t sys_geteuid();
long sys_getsid(pid_t pid);
long sys_setpgid(pid_t pid, pid_t pgid);
long sys_setuid(uid_t uid);
long sys_setgid(gid_t gid);
long sys_setsid();
long sys_setresgid(gid_t rgid, gid_t egid, gid_t sgid);
long sys_setresuid(uid_t ruid, uid_t euid, uid_t suid);
long sys_setgroups(size_t size, const gid_t *list);
long sys_getgroups(int size, gid_t *list);
pid_t sys_getpgrp();

#endif
