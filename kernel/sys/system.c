#include <drivers/char/mem.h>
#include <drivers/char/keyboard.h>
#include <mm/swap.h>
#include <proc/sched.h>
#include <sys/utsname.h>
#include <sys/sysinfo.h>
#include <x86/io.h>
#include <x86/uaccess.h>
#include <stdio.h>
#include <stderr.h>
#include <resource.h>
#include <reboot.h>
#include <prctl.h>

#define UTS_SYSNAME		"nulix"
#define UTS_NODENAME		"nulix"
#define UTS_RELEASE		"4.19.0"
#define UTS_VERSION		"nulix 4.19.0"
#define UTS_MACHINE		"i686"

/*
 * Utsname.
 */
struct utsname system_utsname = {
	UTS_SYSNAME,
	UTS_NODENAME,
	UTS_RELEASE,
	UTS_VERSION,
	UTS_MACHINE,
};

/*
 * Get current time of a clock.
 */
int clock_get(clockid_t clockid, struct timespec *tp)
{
	struct kernel_timeval now;

	switch (clockid) {
		case CLOCK_REALTIME:
		case CLOCK_REALTIME_COARSE:
			get_xtimes(&now);
			tp->tv_sec = startup_time + now.tv_sec;
			tp->tv_nsec = now.tv_nsec;
			return 0;
		case CLOCK_MONOTONIC:
		case CLOCK_MONOTONIC_RAW:
		case CLOCK_MONOTONIC_COARSE:
		case CLOCK_BOOTTIME:
			get_xtimes(&now);
			tp->tv_sec = now.tv_sec;
			tp->tv_nsec = now.tv_nsec;
			return 0;
		case CLOCK_PROCESS_CPUTIME_ID:
		case CLOCK_THREAD_CPUTIME_ID:
			jiffies_to_timespec(current->utime + current->stime, tp);
			return 0;
		default:
			return -EINVAL;
	}
}

/*
 * Get time system call.
 */
long sys_clock_gettime64(clockid_t clockid, struct timespec *utp)
{
	struct timespec ktp;
	int ret;

	/* get current time */
	ret = clock_get(clockid, &ktp);
	if (ret)
		return ret;

	/* copy to user space */
	return copy_to_user(utp, &ktp, sizeof(struct timespec)) ? -EFAULT : 0;
}

/*
 * Get time system call.
 */
long sys_clock_gettime32(clockid_t clockid, struct old_timespec *utp)
{
 	struct old_timespec ktp;
	struct timespec tp;
	int ret;

 	/* get current time */
	ret = clock_get(clockid, &tp);
	if (ret)
		return ret;

 	/* copy to user space */
	ktp.tv_sec = tp.tv_sec;
	ktp.tv_nsec = tp.tv_nsec;
 	return copy_to_user(utp, &ktp, sizeof(struct old_timespec)) ? -EFAULT : 0;
}

/*
 * Get clock resolution system call (clocks are updated by timer interrupt).
 */
long sys_clock_getres64(clockid_t clockid, struct timespec *utp)
{
	struct timespec ktp;
	int ret;

	/* check clock */
	ret = clock_get(clockid, &ktp);
	if (ret)
		return ret;

	/* copy to user space */
	ktp.tv_sec = 0;
	ktp.tv_nsec = 1000000000L / HZ;
	return utp && copy_to_user(utp, &ktp, sizeof(struct timespec)) ? -EFAULT : 0;
}

/*
 * Get clock resolution system call (clocks are updated by timer interrupt).
 */
long sys_clock_getres32(clockid_t clockid, struct old_timespec *utp)
{
	struct old_timespec ktp;
	struct timespec tp;
	int ret;

	/* check clock */
	ret = clock_get(clockid, &tp);
	if (ret)
		return ret;

	/* copy to user space */
	ktp.tv_sec = 0;
	ktp.tv_nsec = 1000000000L / HZ;
	return utp && copy_to_user(utp, &ktp, sizeof(struct old_timespec)) ? -EFAULT : 0;
}

/*
 * Get time in seconds.
 */
long sys_time(int *tloc)
{
	struct kernel_timeval now;
	time_t ret;

	/* get current time */
	get_xtimes(&now);
	ret = startup_time + now.tv_nsec;

	if (tloc && put_user((int) ret, tloc))
		return -EFAULT;

	return ret;
}

/*
 * Get process times.
 */
long sys_times(struct tms *buf)
{
	struct tms tms;

	if (buf) {
		tms.tms_utime = jiffies_to_clock_t(current->utime);
		tms.tms_stime = jiffies_to_clock_t(current->stime);
		tms.tms_cutime = jiffies_to_clock_t(current->cutime);
		tms.tms_cstime = jiffies_to_clock_t(current->cstime);

		if (copy_to_user(buf, &tms, sizeof(struct tms)))
			return -EFAULT;
	}

	/* return number of clock ticks since boot */
	return jiffies_to_clock_t(jiffies);
}

/*
 * Get random system call.
 */
long sys_getrandom(void *buf, size_t buflen, unsigned int flags)
{
	/* unused flags */
	UNUSED(flags);

	/* use /dev/random */
	return random_read(NULL, buf, buflen, NULL);
}

/*
 * Get rusage system call.
 */
long sys_getrusage(int who, struct rusage *ru)
{
	struct rusage kru;

	/* reset result */
	memset(&kru, 0, sizeof(struct rusage));

	/* get cpu time */
	switch (who) {
		case RUSAGE_SELF:
			jiffies_to_old_timeval(current->utime, &kru.ru_utime);
			jiffies_to_old_timeval(current->stime, &kru.ru_stime);
			break;
		case RUSAGE_CHILDREN:
			jiffies_to_old_timeval(current->cutime, &kru.ru_utime);
			jiffies_to_old_timeval(current->cstime, &kru.ru_stime);
			break;
		default:
			return -EINVAL;
	}

	/* copy to user space */
	return copy_to_user(ru, &kru, sizeof(struct rusage)) ? -EFAULT : 0;
}

/*
 * Pause system call.
 */
long sys_pause()
{
	/* set current state sleeping and reschedule */
	current->state = TASK_SLEEPING;
	schedule();

	return -ERESTARTNOHAND;
}

/*
 * Prlimit system call.
 */
long sys_prlimit64(pid_t pid, int resource, struct rlimit64 *new_limit, struct rlimit64 *old_limit)
{
	unsigned long cur = 0, max = 0;
	struct task *task;

	/* check resource */
	if (resource < 0 || resource >= RLIM_NLIMITS)
		return -EINVAL;

	/* get task */
	if (pid)
		task = find_task(pid);
	else
		task = current;

	/* no matching task */
	if (!task)
		return -ESRCH;

	/* only root can access limits of another user's process */
	if (task != current
		&& !suser()
		&& (task->uid != current->uid || task->euid != current->uid || task->suid != current->uid))
		return -EPERM;

	/* check new limit (64 bits values are clamped to 32 bits) */
	if (new_limit) {
		cur = new_limit->rlim_cur > ULONG_MAX ? ULONG_MAX : new_limit->rlim_cur;
		max = new_limit->rlim_max > ULONG_MAX ? ULONG_MAX : new_limit->rlim_max;
		if (cur > max)
			return -EINVAL;

		/* only root can raise hard limit */
		if (max > task->rlim[resource].rlim_max && !suser())
			return -EPERM;
	}

	/* get old limit */
	if (old_limit) {
		memset(old_limit, 0, sizeof(struct rlimit64));
		old_limit->rlim_cur = task->rlim[resource].rlim_cur;
		old_limit->rlim_max = task->rlim[resource].rlim_max;
	}

	/* write new limit */
	if (new_limit) {
		task->rlim[resource].rlim_cur = cur;
		task->rlim[resource].rlim_max = max;
	}

	return 0;
}

/*
 * Restart CPU.
 */
static int do_restart()
{
	uint8_t out;

	/* disable interrupts */
	irq_disable();

	/* clear keyboard buffer */
	out = 0x02;
	while (out & 0x02)
		out = inb(KEYBOARD_STATUS);

	/* pluse CPU reset line */
	outb(KEYBOARD_STATUS, KEYBOARD_RESET);
	halt();

	return 0;
}

/*
 * Reboot system call.
 */
long sys_reboot(int magic1, int magic2, int cmd, void *arg)
{
	/* unused argument */
	UNUSED(arg);

	/* only root can reboot */
	if (!suser())
		return -EPERM;

	/* check magic */
	if ((uint32_t) magic1 != LINUX_REBOOT_MAGIC1 || (
		magic2 != LINUX_REBOOT_MAGIC2
		&& magic2 != LINUX_REBOOT_MAGIC2A
		&& magic2 != LINUX_REBOOT_MAGIC2B
		&& magic2 != LINUX_REBOOT_MAGIC2C))
		return -EINVAL;

	switch (cmd) {
		case LINUX_REBOOT_CMD_RESTART:
		case LINUX_REBOOT_CMD_RESTART2:
		case LINUX_REBOOT_CMD_POWER_OFF:
		case LINUX_REBOOT_CMD_HALT:
			return do_restart();
		case LINUX_REBOOT_CMD_CAD_ON:
			break;
		case LINUX_REBOOT_CMD_CAD_OFF:
			break;
		default:
			return -EINVAL;
	}

	return 0;
}

/*
 * System info system call.
 */
void do_sysinfo(struct sysinfo *info)
{
	/* clear info */
	memset(info, 0, sizeof(struct sysinfo));

	/* set proc informations */
	info->uptime = jiffies / HZ;
	info->procs = nr_tasks - 1;

	/* get memory informations */
	si_meminfo(info);
	si_swapinfo(info);
}

/*
 * System info system call.
 */
long sys_sysinfo(struct sysinfo *uinfo)
{
	struct sysinfo kinfo;

	/* do sysinfo */
	do_sysinfo(&kinfo);

	/* copy result to user space */
	return copy_to_user(uinfo, &kinfo, sizeof(struct sysinfo)) ? -EFAULT : 0;
}

/*
 * Umask system call.
 */
mode_t sys_umask(mode_t mask)
{
	mode_t ret = current->fs->umask;
	current->fs->umask = mask & 0777;
	return ret;
}

/*
 * Uname system call.
 */
long sys_uname(struct utsname *buf)
{
	if (!buf)
		return -EINVAL;

	return copy_to_user(buf, &system_utsname, sizeof(struct utsname)) ? -EFAULT : 0;
}

/*
 * Set host name system call.
 */
long sys_sethostname(const char *name, size_t len)
{
	/* only root can change host name */
	if (!suser())
		return -EPERM;

	/* check length */
	if (len >= UTSNAME_LEN)
		return -EINVAL;

	/* set hostname */
	memcpy(system_utsname.nodename, name, len);
	system_utsname.nodename[len] = 0;

	return 0;
}

/*
 * Select a process (for get/set/priority). Returns true if task matches which and who.
 */
static int proc_sel(struct task *task, int which, int who)
{
	if (!task->pid)
		return 0;

	switch (which) {
		case PRIO_PROCESS:
			if (!who && task == current)
				return 1;
			return task->pid == who;
		case PRIO_PGRP:
			if (!who)
				who = current->pgrp;
			return task->pgrp == who;
		case PRIO_USER:
			if (!who)
				who = current->uid;
			return (int) task->uid == who;
	}

	return 0;
}

/*
 * Get priority system call.
 */
long sys_getpriority(int which, int who)
{
	int max_prio = -ESRCH;
	struct list_head *pos;
	struct task *task;

	/* check process selection */
	if (which < PRIO_PROCESS || which > PRIO_USER)
		return -EINVAL;

	/* for each task */
	list_for_each(pos, &tasks_list) {
		task = list_entry(pos, struct task, list);

		/* check if task matches which and who */
		if (!proc_sel(task, which, who))
			continue;

		/* return max priority */
		if (task->priority > max_prio)
			max_prio = task->priority;
	}

	/* scale the priority from timeslice to 0..40 */
	if (max_prio > 0)
		max_prio = (max_prio * 20 + DEF_PRIORITY / 2) / DEF_PRIORITY;

	return max_prio;
}

/*
 * Set priority system call.
 */
long sys_setpriority(int which, int who, int niceval)
{
	struct list_head *pos;
	struct task *task;
	int ret = -ESRCH;
	int priority;

	/* check process selection */
	if (which < PRIO_PROCESS || which > PRIO_USER)
		return -EINVAL;

	/* normalize : avoid signed division */
	priority = niceval;
	if (niceval < 0)
		priority = -niceval;
	if (priority > 20)
		priority = 20;

	priority = (priority * DEF_PRIORITY + 10) / 20 + DEF_PRIORITY;

	if (niceval >= 0) {
		priority = 2 * DEF_PRIORITY - priority;
		if (!priority)
			priority = 1;
	}

	/* for each task */
	list_for_each(pos, &tasks_list) {
		task = list_entry(pos, struct task, list);

		/* check if task matches which and who */
		if (!proc_sel(task, which, who))
			continue;

		/* set priority */
		task->priority = priority;
		ret = 0;
	}

	return ret;
}

/*
 * Operation on a process or thread.
 */
long sys_prctl(int option, unsigned long arg2, unsigned long arg3, unsigned long arg4, unsigned long arg5)
{
	UNUSED(arg2);
	UNUSED(arg3);
	UNUSED(arg4);
	UNUSED(arg5);

	switch (option) {
		case PR_GET_DUMPABLE:
			break;
		default:
			printk("Prctl: unknown option %d\n", option);
	}

	return 0;
}
