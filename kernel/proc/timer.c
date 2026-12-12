#include <proc/timer.h>
#include <proc/sched.h>
#include <proc/softirq.h>
#include <x86/interrupt.h>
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
int sys_nanosleep(const struct old_timespec *req, struct old_timespec *rem)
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
 * Timer handler = send a SIGALRM signal to caller.
 */
static void itimer_handler(void *arg)
{
	kill_proc(*((pid_t *) arg), SIGALRM, 1);
}

/*
 * Set an interval timer (send SIGALRM signal at expiration).
 */
int sys_setitimer(int which, const struct itimerval *new_value, struct itimerval *old_value)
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
int sys_alarm(uint32_t seconds)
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
