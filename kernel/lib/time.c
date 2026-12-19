#include <interrupt.h>
#include <time.h>

/* current jiffies */
volatile time_t jiffies = 0;

/* time since boot */
struct kernel_timeval xtimes = { 0, 0 };

/* date of boot, in seconds since 1970 (set by init_time()) */
time_t startup_time = 0;

/*
 * Update system times (called by the timer interrupt).
 */
void update_times()
{
	/* update xtimes */
	xtimes.tv_nsec += get_tick_duration() * 1000L;
	xtimes.tv_sec += xtimes.tv_nsec / 1000000000L;
	xtimes.tv_nsec %= 1000000000L;

	/* update jiffies */
	jiffies++;
}

/*
 * Get a consistent copy of xtimes (updated by the timer interrupt).
 */
void get_xtimes(struct kernel_timeval *tv)
{
	unsigned long flags;

	irq_save(flags);
	*tv = xtimes;
	irq_restore(flags);
}

/*
 * Convert Gregorian date to seconds since 1970-01-01 00:00.
 */
time_t mktime(uint32_t year, uint32_t month, int32_t day, uint32_t hour, uint32_t min, uint32_t sec)
{
	/* leap years */
	if (0 >= (int) (month -= 2)) {
		month += 12;
		year -= 1;
	}

	return ((((unsigned long) (year / 4 - year / 100 + year / 400 + 367 * month / 12 + day) + year * 365 - 719499
			) * 24 + hour		/* now have hours */
		) * 60 + min			/* now have minutes */
	) * 60 + sec;				/* finally seconds */
}
