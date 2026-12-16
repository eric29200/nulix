#include <x86/system.h>
#include <x86/interrupt.h>
#include <x86/gdt.h>
#include <x86/ldt.h>
#include <x86/time.h>
#include <kernel_stat.h>
#include <proc/sched.h>
#include <proc/task.h>
#include <proc/timer.h>
#include <proc/softirq.h>
#include <sys/syscall.h>
#include <lib/list.h>
#include <proc/tqueue.h>
#include <kernel_stat.h>
#include <stdio.h>
#include <stderr.h>

LIST_HEAD(tasks_list);					/* active processes list */
static struct task *kinit_task;				/* kernel init task (pid = 0) */
struct task *init_task;					/* user init task (pid = 1) */
static pid_t next_pid = 0;				/* next pid */
pid_t last_pid = 0;					/* last pid */
int nr_tasks = 0;

struct kernel_stat kstat;				/* kernel statistics */

/* switch tasks (defined in x86/setup.S) */
extern void scheduler_do_switch(unsigned long *current_esp, unsigned long next_esp);

/* average run */
unsigned long avenrun[3] = { 0, 0, 0 };

/*
 * Get next pid.
 */
pid_t get_next_pid()
{
	last_pid = next_pid++;
	return last_pid;
}

/*
 * Find a task matching pid.
 */
struct task *find_task(pid_t pid)
{
	struct list_head *pos;
	struct task *task;

	list_for_each(pos, &tasks_list) {
		task = list_entry(pos, struct task, list);
		if (task->pid == pid)
			return task;
	}

	return NULL;
}

/*
 * Switch to next task.
 */
static void switch_to(struct task *prev, struct task *next)
{
	static unsigned long boot_esp;
	unsigned long *prev_esp;

	/* get previous stack pointer */
	prev_esp = prev ? &prev->thread.esp : &boot_esp;

	/* switch fpu/sse registers */
	if (prev)
		fpu_save(&prev->thread.fpu);
	fpu_restore(&next->thread.fpu);

	/* load current task */
	switch_ldt(prev, next);
	load_tss(next->thread.kernel_stack);
	load_tls(next);
	switch_pgd(next->mm->pgd);

	/* switch to next task */
	scheduler_do_switch(prev_esp, next->thread.esp);
}

/*
 * Init scheduler.
 */
int init_scheduler(void (*kinit_func)())
{
	/* reset kernel stats */
	memset(&kstat, 0, sizeof(struct kernel_stat));

	/* create init task */
	kinit_task = create_kinit_task(kinit_func);
	if (!kinit_task)
		return -ENOMEM;

	/* switch to kinit */
	switch_to(NULL, kinit_task);

	return 0;
}

/*
 * Spawn init process.
 */
int spawn_init()
{
	/* create init */
	init_task = create_init_task(kinit_task);
	if (!init_task)
		return -ENOMEM;

	/* reschedule */
	schedule();

	return 0;
}

/*
 * Count running tasks (idle task excluded).
 */
size_t count_running_tasks()
{
	struct list_head *pos;
	struct task *task;
	size_t ret = 0;

	list_for_each(pos, &tasks_list) {
		task = list_entry(pos, struct task, list);
		if (task->pid && task->state == TASK_RUNNING)
			ret++;
	}

	return ret;
}

/*
 * Update load averages (every LOAD_FREQ jiffies).
 */
static void calc_load()
{
	static int count = LOAD_FREQ;
	unsigned long nrun;

	if (--count > 0)
		return;

	count = LOAD_FREQ;
	nrun = count_running_tasks() * FIXED_1;
	CALC_LOAD(avenrun[0], EXP_1, nrun);
	CALC_LOAD(avenrun[1], EXP_5, nrun);
	CALC_LOAD(avenrun[2], EXP_15, nrun);
}

/*
 * Update current process times.
 */
static void update_process_times(int user_mode)
{
	/* idle task : idle time is computed from jiffies */
	if (!current || !current->pid)
		return;

	/* update user/system time */
	if (user_mode) {
		current->utime++;
		if (task_nice(current) > 0)
			kstat.cpu_nice++;
		else
			kstat.cpu_user++;
	} else {
		current->stime++;
		kstat.cpu_system++;
	}

	/* update counter */
	current->counter--;
	if (current->counter <= 0) {
		current->counter = 0;
		current->need_resched = 1;
	}
}

/*
 * Handle timer (PIT) interrupt.
 */
void do_timer_interrupt(int user_mode)
{
	/* update times */
	update_times();
	update_process_times(user_mode);
	calc_load();

	/* run timers */
	mark_bh(TIMER_BH);

	/* run timer task queue */
	if (!list_empty(&tq_timer))
		mark_bh(TQUEUE_BH);
}

/*
 * Wake a process = make it runnable.
 */
void wake_up_process(struct task *task)
{
	task->state = TASK_RUNNING;
	current->need_resched = 1;
}

/*
 * Process a task timeout.
 */
static void process_timeout(void *arg)
{
	struct task *task = (struct task *) arg;

	wake_up_process(task);
}

/*
 * Decides how desirable a process is.
 */
static int goodness(struct task *task, struct task *prev)
{
	int weight = task->counter;

	/* process wants to yield : choose any other runnable process */
	if (task->yield)
		return -1;

	/* time slice exhausted : wait for counters recalculation */
	if (!weight)
		return 0;

	/* give a slight advantage to the current process */
	if (task == prev)
		weight++;

	return weight;
}

/*
 * Timeout.
 */
time_t schedule_timeout(time_t timeout)
{
	struct timer_event timer;
	time_t expire;

	/* check timeout */
	switch (timeout) {
		case MAX_SCHEDULE_TIMEOUT:
			schedule();
			goto out;
		default:
			if (timeout < 0) {
				printk("schedule_timeout: negative timeout value\n");
				goto out;
			}
			break;
	}

	/* set timer */
	expire = jiffies + timeout;
	init_timer(&timer, process_timeout, current, expire);

	/* schedule */
	add_timer(&timer);
	schedule();
	del_timer(&timer);

	/* return remaining timeout */
	timeout = expire - jiffies;
out:
	return timeout < 0 ? 0 : timeout;
}

/*
 * Schedule function.
 */
void schedule()
{
	struct task *prev, *next, *task;
	int next_counter, weight;
	struct list_head *pos;
	unsigned long flags;

	/* disable interrupts */
	irq_save(flags);

	/* interrupt handlers and bottom halves must never sleep */
	if (in_interrupt())
		printk("schedule: scheduling in interrupt (irq_count=%d, bh_running=%d) from 0x%x\n",
			local_irq_count, local_bh_running, __builtin_return_address(0));

	/* save current task */
	prev = current;
	current->need_resched = 0;

repeat:
	/* choose next task */
	next = kinit_task;
	next_counter = -1000;
	list_for_each(pos, &tasks_list) {
		task = list_entry(pos, struct task, list);

		/* skip sleeping tasks */
		if (task->state != TASK_RUNNING)
			continue;

		/* compute goodness */
		weight = goodness(task, prev);
		if (weight > next_counter) {
			next = task;
			next_counter = weight;
		}
	}

	/* if all runnable processes have "counter == 0", re-calculate counters */
	if (!next_counter) {
		list_for_each(pos, &tasks_list) {
			task = list_entry(pos, struct task, list);
			task->counter = (task->counter >> 1) + task->priority;
		}

		goto repeat;
	}

	/* yield is done */
	prev->yield = 0;

	/* switch tasks */
	if (prev != next) {
		/* update kernel stats */
		kstat.context_switch++;

		/* save interrupt context state of previous task and install next task's one */
		prev->thread.irq_count = local_irq_count;
		prev->thread.bh_count = local_bh_count;
		prev->thread.bh_running = local_bh_running;
		local_irq_count = next->thread.irq_count;
		local_bh_count = next->thread.bh_count;
		local_bh_running = next->thread.bh_running;

		/* real switch */
		switch_to(prev, next);
	}

	/* run pending bottom halves (only if the caller had interrupts enabled) */
	if ((flags & EFLAGS_IF) && bh_pending())
		do_bottom_half();

	/* restore interrupts */
	irq_restore(flags);
}

/*
 * Init a wait queue.
 */
void init_waitqueue_head(struct wait_queue_head *wq)
{
	INIT_LIST_HEAD(&wq->task_list);
}


/*
 * Wake up all tasks sleeping on a wait queue.
 */
int default_wake_function(struct wait_queue *wait)
{
	if (wait->task->state == TASK_SLEEPING)
		wake_up_process(wait->task);

	return 1;
}

/*
 * Init a wait queue entry.
 */
void init_waitqueue_entry(struct wait_queue *wait, struct task *task)
{
	wait->task = task;
	wait->func = default_wake_function;
}

/*
 * Init wait queue function entry.
 */
void init_waitqueue_func_entry(struct wait_queue *q, wait_queue_func_t func)
{
	q->func = func;
}

/*
 * Add to a wait queue.
 */
void add_wait_queue(struct wait_queue_head *head, struct wait_queue *wait)
{
	unsigned long flags;

	irq_save(flags);
	list_add(&wait->task_list, &head->task_list);
	irq_restore(flags);
}

/*
 * Remove from a wait queue.
 */
void remove_wait_queue(struct wait_queue *wait)
{
	unsigned long flags;

	irq_save(flags);
	list_del(&wait->task_list);
	irq_restore(flags);
}

/*
 * Sleep on a wait queue.
 */
void sleep_on(struct wait_queue_head *wq)
{
	struct wait_queue wait;
	unsigned long flags;

	/* init wait queue entry */
	irq_save(flags);
	init_waitqueue_entry(&wait, current);

	/* set task's state */
	current->state = TASK_SLEEPING;

	/* add to wait queue */
	add_wait_queue(wq, &wait);

	/* reschedule */
	schedule();

	/* remove from wait queue */
	remove_wait_queue(&wait);
	irq_restore(flags);
}

/*
 * Wake up all tasks sleeping on a wait queue.
 */
void wake_up(struct wait_queue_head *wq)
{
	struct list_head *pos, *n;
	struct wait_queue *wait;
	unsigned long flags;

	/* disable interrupts */
	irq_save(flags);

	list_for_each_safe(pos, n, &wq->task_list) {
		wait = list_entry(pos, struct wait_queue, task_list);
		wait->func(wait);
	}

	/* restore interrupts */
	irq_restore(flags);
}

/*
 * Wake up all tasks sleeping on a wait queue, and detach them : wait queue can then be freed.
 */
void release_wait_queue(struct wait_queue_head *wq)
{
	struct list_head *entry;
	unsigned long flags;

	irq_save(flags);

	wake_up(wq);
	while (!list_empty(&wq->task_list)) {
		entry = wq->task_list.next;
		list_del(entry);

		/* woken up task will remove its entry */
		INIT_LIST_HEAD(entry);
	}

	irq_restore(flags);
}

/*
 * Get task with a pid.
 */
struct task *get_task(pid_t pid)
{
	struct list_head *pos;
	struct task *task;

	list_for_each(pos, &tasks_list) {
		task = list_entry(pos, struct task, list);
		if (task->pid == pid)
			return task;
	}

	return NULL;
}

/*
 * Sched yield system call.
 */
long sys_sched_yield()
{
	current->yield = 1;
	schedule();
	return 0;
}

/*
 * Get pid system call.
 */
pid_t sys_getpid()
{
	return current->pid;
}

/*
 * Get parent pid system call.
 */
pid_t sys_getppid()
{
	if (current->parent)
		return current->parent->pid;

	/* init process : no father */
	return current->pid;
}

/*
 * Get process group id system call.
 */
pid_t sys_getpgid(pid_t pid)
{
	struct task *task;

	/* get matching task or current task */
	if (pid == 0)
		task = current;
	else
		task = get_task(pid);

	/* no matching task */
	if (task == NULL)
		return -1;

	/* get process group id */
	return task->pgrp;
}

/*
 * Get thread id system call.
 */
pid_t sys_gettid()
{
	return current->pid;
}

/*
 * Get user id system call.
 */
uid_t sys_getuid()
{
	return current->uid;
}

/*
 * Get group id system call.
 */
gid_t sys_getgid()
{
	return current->gid;
}

/*
 * Get effective group id system call.
 */
gid_t sys_getegid()
{
	return current->egid;
}

/*
 * Get effective user id system call.
 */
uid_t sys_geteuid()
{
	return current->euid;
}

/*
 * Get session id system call.
 */
long sys_getsid(pid_t pid)
{
	struct task *task;

	/* return current session */
	if (!pid)
		return current->session;

	/* return matching process session */
	task = find_task(pid);
	if (task)
		return task->session;

	return -ESRCH;
}

/*
 * Set process group id system call.
 */
long sys_setpgid(pid_t pid, pid_t pgid)
{
	struct task *task;

	/* get matching task or current task */
	if (pid == 0)
		task = current;
	else
		task = get_task(pid);

	/* no matching task */
	if (task == NULL)
		return -1;

	/* set process group id (if pgid = 0, set task process group id to its pid */
	if (pgid == 0)
		task->pgrp = task->pid;
	else
		task->pgrp = pgid;

	return 0;
}

/*
 * Set user id system call.
 */
long sys_setuid(uid_t uid)
{
	uid_t old_euid = current->euid;

	if (suser())
		current->uid = current->euid = current->suid = current->fsuid = uid;
	else if (uid == current->uid || uid == current->suid)
		current->euid = current->fsuid = uid;
	else
		return -EPERM;

	if (current->euid != old_euid)
		current->dumpable = 0;

	return 0;
}

/*
 * Set group id system call.
 */
long sys_setgid(gid_t gid)
{
	gid_t old_egid = current->egid;

	if (suser())
		current->gid = current->egid = current->sgid = current->fsgid = gid;
	else if (gid == current->gid || gid == current->sgid)
		current->egid = current->fsgid = gid;
	else
		return -EPERM;

	if (current->egid != old_egid)
		current->dumpable = 0;

	return 0;
}

/*
 * Set session id system call.
 */
long sys_setsid()
{
	struct list_head *pos;
	struct task *task;

	list_for_each(pos, &tasks_list) {
		task = list_entry(pos, struct task, list);
		if (task->pgrp == current->pid)
			return -EPERM;
	}

	current->leader = 1;
	current->pgrp = current->pid;
	current->session = current->pid;
	current->tty = NULL;

	return current->session;
}

/*
 * Set gid system call.
 */
long sys_setresgid(gid_t rgid, gid_t egid, gid_t sgid)
{
	gid_t old_egid = current->egid;

	/* check permissions */
	if (!suser()) {
		if ((rgid != (gid_t) -1) && (rgid != current->gid) && (rgid != current->egid) && (rgid != current->sgid))
			return -EPERM;
		if ((egid != (gid_t) -1) && (egid != current->gid) && (egid != current->egid) && (egid != current->sgid))
			return -EPERM;
		if ((sgid != (gid_t) -1) && (sgid != current->gid) && (sgid != current->egid) && (sgid != current->sgid))
			return -EPERM;
	}

	if (rgid != (gid_t) -1)
		current->gid = rgid;
	if (egid != (gid_t) -1)
		current->egid = egid;

	current->fsgid = current->egid;
	if (sgid != (gid_t) -1)
		current->sgid = sgid;

	if (current->egid != old_egid)
		current->dumpable = 0;

	return 0;
}

/*
 * Set uid system call.
 */
long sys_setresuid(uid_t ruid, uid_t euid, uid_t suid)
{
	uid_t old_euid = current->euid;

	/* check permissions */
	if (!suser()) {
		if ((ruid != (uid_t) -1) && (ruid != current->uid) && (ruid != current->euid) && (ruid != current->suid))
			return -EPERM;
		if ((euid != (uid_t) -1) && (euid != current->uid) && (euid != current->euid) && (euid != current->suid))
			return -EPERM;
		if ((suid != (uid_t) -1) && (suid != current->uid) && (suid != current->euid) && (suid != current->suid))
			return -EPERM;
	}

	if (ruid != (uid_t) -1)
		current->uid = ruid;
	if (euid != (uid_t) -1)
		current->euid = euid;

	current->fsuid = current->euid;
	if (suid != (uid_t) -1)
		current->suid = suid;

	if (current->euid != old_euid)
		current->dumpable = 0;

	return 0;
}

/*
 * Get groups system call.
 */
long sys_getgroups(int size, gid_t *list)
{
	if (size < 0)
		return -EINVAL;

	if (size) {
		if (current->ngroups > (size_t) size)
			return -EINVAL;

		memcpy(list, current->groups, sizeof(gid_t) * current->ngroups);
	}

	return current->ngroups;
}

/*
 * Set groups system call.
 */
long sys_setgroups(size_t size, const gid_t *list)
{
	size_t i;

	/* check permissions */
	if (!suser())
		return -EPERM;

	/* check number of groups */
	if (size > NGROUPS)
		return -EPERM;

	/* set groups */
	current->ngroups = size;
	for (i = 0; i < size; i++)
		current->groups[i] = list[i];

	return 0;
}

/*
 * Get process group id.
 */
pid_t sys_getpgrp()
{
	return current->pgrp;
}
