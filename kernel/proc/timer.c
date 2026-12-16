#include <proc/timer.h>
#include <proc/sched.h>
#include <proc/softirq.h>
#include <x86/interrupt.h>
#include <x86/uaccess.h>
#include <sys/sys.h>
#include <stderr.h>
#include <stdio.h>

/* timers list */
static LIST_HEAD(timers_list);

/*
 * Init a timer.
 */
void init_timer(struct timer_event *timer, void (*func)(void *), void *data, time_t expires)
{
	timer->list.next = timer->list.prev = NULL;
	timer->expires = expires;
	timer->func = func;
	timer->data = data;
}

/*
 * Add a timer.
 */
void add_timer(struct timer_event *timer)
{
	unsigned long flags;

	irq_save(flags);

	/* already pending : just move it */
	if (timer_pending(timer))
		list_del(&timer->list);

 	list_add(&timer->list, &timers_list);
	irq_restore(flags);
}

/*
 * Delete a timer.
 */
int del_timer(struct timer_event *timer)
{
	unsigned long flags;
	int ret = 0;

	irq_save(flags);

	if (timer_pending(timer)) {
 		list_del(&timer->list);
		ret = 1;
	}

	irq_restore(flags);

	return ret;
}

/*
 * Modify a timer.
 */
void mod_timer(struct timer_event *timer, time_t expires)
{
	unsigned long flags;

	irq_save(flags);
 	del_timer(timer);
 	timer->expires = expires;
 	add_timer(timer);
	irq_restore(flags);
}

/*
 * Run expired timers.
 */
static void run_timer_list()
{
	struct list_head *pos, *n;
	struct timer_event *timer;
	void (*func)(void *);
	unsigned long flags;
	LIST_HEAD(expired);
	void *data;

	irq_save(flags);

	/* move expired timers to a private list */
	list_for_each_safe(pos, n, &timers_list) {
		timer = list_entry(pos, struct timer_event, list);

		if (timer->expires <= jiffies) {
			list_del(&timer->list);
			list_add_tail(&timer->list, &expired);
		}
	}

	/* run expired timers one by one */
	while (!list_empty(&expired)) {
		timer = list_first_entry(&expired, struct timer_event, list);
		list_del(&timer->list);
		func = timer->func;
		data = timer->data;

		irq_restore(flags);
		func(data);
		irq_save(flags);
	}

	irq_restore(flags);
}

/*
 * Timer bottom half.
 */
static void timer_bh()
{
	run_timer_list();
}

/*
 * Init timers.
 */
void init_timers()
{
	init_bh(TIMER_BH, timer_bh);
}

/*
 * Nano sleep system call.
 */
long sys_nanosleep(const struct old_timespec *req, struct old_timespec *rem)
{
	time_t expire;

	/* check request */
	if (req->tv_nsec < 0 || req->tv_sec < 0)
		return -EINVAL;

	/* compute delay in jiffies */
	expire = old_timespec_to_jiffies(req) + (req->tv_sec || req->tv_nsec);

	/* sleep */
	current->state = TASK_SLEEPING;
	expire = schedule_timeout(expire);

	/* task interrupted before timer end */
	if (expire) {
		if (rem)
			jiffies_to_old_timespec(expire, rem);

		return -EINTR;
	}

	return 0;
}

/*
 * Check a timespec.
 */
static int timespec_valid(const struct timespec *ts)
{
	return ts->tv_sec >= 0 && ts->tv_nsec >= 0 && ts->tv_nsec < 1000000000LL;
}

/*
 * Copy a 32 bits timespec from user space.
 */
int get_old_timespec(struct timespec *kts, const struct old_timespec *uts)
{
	struct old_timespec ts;

	if (copy_from_user(&ts, uts, sizeof(struct old_timespec)))
		return -EFAULT;

	kts->tv_sec = ts.tv_sec;
	kts->tv_nsec = ts.tv_nsec;

	return timespec_valid(kts) ? 0 : -EINVAL;
}

/*
 * Convert a delay, or the absolute time of a clock, to a timeout in jiffies (0 = already expired).
 */
time_t timespec_to_timeout(const struct timespec *ts, clockid_t clockid, int absolute)
{
	struct timespec delay = *ts, now;

	/* compute remaining time */
	if (absolute) {
		if (clock_get(clockid, &now))
			return 0;

		delay.tv_sec -= now.tv_sec;
		delay.tv_nsec -= now.tv_nsec;
		if (delay.tv_nsec < 0) {
			delay.tv_sec--;
			delay.tv_nsec += 1000000000LL;
		}
	}


	/* already expired */
	if (delay.tv_sec < 0 || (!delay.tv_sec && !delay.tv_nsec))
		return 0;

	/* avoid overflows */
	if (delay.tv_sec > INT_MAX)
		delay.tv_sec = INT_MAX;

	/* current jiffy is already started : add one */
	return timespec_to_jiffies(&delay) + 1;
}

/*
 * Copy a 64 bits timespec from user space.
 */
int get_timespec64(struct timespec *kts, const struct timespec *uts)
{
	if (copy_from_user(kts, uts, sizeof(struct timespec)))
		return -EFAULT;

	/* tv_nsec is a 32 bits field followed by padding in user space : ignore padding */
	kts->tv_nsec = (int32_t) kts->tv_nsec;

	return timespec_valid(kts) ? 0 : -EINVAL;
}

/*
 * Sleep on a clock. Remaining time is stored in rem, if sleep was interrupted.
 */
static int do_clock_nanosleep(clockid_t clockid, int flags, const struct timespec *req, struct timespec *rem)
{
	int absolute = flags & TIMER_ABSTIME;
	time_t timeout;

	/* check clock */
	switch (clockid) {
		case CLOCK_REALTIME:
		case CLOCK_MONOTONIC:
		case CLOCK_BOOTTIME:
			break;
		case CLOCK_PROCESS_CPUTIME_ID:
			return -EOPNOTSUPP;
		default:
			return -EINVAL;
	}

	/* compute timeout */
	timeout = timespec_to_timeout(req, clockid, absolute);
	if (!timeout)
		return 0;

	/* sleep, unless a signal is already there */
	current->state = TASK_SLEEPING;
	if (signal_pending(current))
		current->state = TASK_RUNNING;
	else
		timeout = schedule_timeout(timeout);

	/* end of delay */
	if (!timeout)
		return 0;

	/* interrupted : an absolute sleep can just be restarted */
	if (absolute)
		return -ERESTARTNOHAND;

	jiffies_to_timespec(timeout, rem);
	return -EINTR;
}

/*
 * Clock nano sleep system call.
 */
long sys_clock_nanosleep64(clockid_t clockid, int flags, const struct timespec *ureq, struct timespec *urem)
{
	struct timespec req, rem;
	int ret;

	ret = get_timespec64(&req, ureq);
	if (ret)
		return ret;

	ret = do_clock_nanosleep(clockid, flags, &req, &rem);
	if (ret == -EINTR && urem && copy_to_user(urem, &rem, sizeof(struct timespec)))
		return -EFAULT;

	return ret;
}

/*
 * Clock nano sleep system call.
 */
long sys_clock_nanosleep32(clockid_t clockid, int flags, const struct old_timespec *ureq, struct old_timespec *urem)
{
	struct timespec req, rem;
	struct old_timespec orem;
	int ret;

	ret = get_old_timespec(&req, ureq);
	if (ret)
		return ret;

	ret = do_clock_nanosleep(clockid, flags, &req, &rem);
	if (ret == -EINTR && urem) {
		orem.tv_sec = rem.tv_sec;
		orem.tv_nsec = rem.tv_nsec;
		if (copy_to_user(urem, &orem, sizeof(struct old_timespec)))
			return -EFAULT;
	}

	return ret;
}

/*
 * Get current timer.
 */
static int do_getitimer(int which, struct itimerval *value)
{
	uint32_t val = 0;

	/* implement only real timer */
	if (which != ITIMER_REAL) {
		printk("setitimer (%d) not implemented\n", which);
		return -ENOSYS;
	}

	/* get current timer */
	if (timer_pending(&current->real_timer)) {
		val = current->real_timer.expires - jiffies;
		if ((long ) val <= 0)
			val = 1;
	}

	/* set value */
	value->it_interval_sec = 0;
	value->it_interval_usec = 0;
	value->it_value_sec = val / HZ;
	value->it_value_usec = (val % HZ) * (1000000 / HZ);

	return 0;
}

/*
 * Get an interval timer system call.
 */
long sys_getitimer(int which, struct itimerval *uvalue)
{
	struct itimerval value;
	int ret;

	ret = do_getitimer(which, &value);
	if (ret)
		return ret;

	return copy_to_user(uvalue, &value, sizeof(struct itimerval)) ? -EFAULT : 0;
}

/*
 * Timer handler = send a SIGALRM signal to caller.
 */
static void itimer_handler(void *arg)
{
	kill_proc(*((pid_t *) arg), SIGALRM, 1);
}

/*
 * Set an interval timer (send SIGALRM signal at expiration).
 */
long sys_setitimer(int which, const struct itimerval *new_value, struct itimerval *old_value)
{
	uint32_t expires_ms;
	int ret;

	/* implement only real timer */
	if (which != ITIMER_REAL) {
		printk("setitimer (%d) not implemented\n", which);
		return -ENOSYS;
	}

	/* get old timer */
	if (old_value) {
		ret = do_getitimer(which, old_value);
		if (ret < 0)
			return ret;
	}

	/* compute expiration in ms */
	expires_ms = new_value->it_value_sec * 1000;
	expires_ms += (new_value->it_value_usec / 1000);

	/* delete timer */
	del_timer(&current->real_timer);

	/* set timer */
	if (new_value->it_value_sec || new_value->it_value_usec) {
		init_timer(&current->real_timer, itimer_handler, &current->pid, jiffies + ms_to_jiffies(expires_ms));
		add_timer(&current->real_timer);
	}

	return 0;
}

/*
 * Alarm system call.
 */
long sys_alarm(uint32_t seconds)
{
	struct itimerval it_new, it_old;
	uint32_t oldalarm;

	/* set timer */
	it_new.it_interval_sec = 0;
	it_new.it_interval_usec = 0;
	it_new.it_value_sec = seconds;
	it_new.it_value_usec = 0;
	sys_setitimer(ITIMER_REAL, &it_new, &it_old);

	/* set old alarm */
	oldalarm = it_old.it_value_sec;
	if (it_old.it_value_usec)
		oldalarm++;

	return oldalarm;
}
