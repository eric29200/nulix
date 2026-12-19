#include <fs/fs.h>
#include <fs/proc_fs.h>
#include <proc/sched.h>
#include <sys/sys.h>
#include <sys/syscall.h>
#include <asm/cpu.h>
#include <kernel_stat.h>
#include <mm/swap.h>
#include <string.h>
#include <stderr.h>
#include <stdio.h>

#define LOAD_INT(x)		((x) >> FSHIFT)
#define LOAD_FRAC(x)		LOAD_INT(((x) & (FIXED_1 - 1)) * 100)

/*
 * Calculate metrics.
 */
static int proc_calc_metrics(char *page, char **start, off_t off, size_t count, int *eof, size_t len)
{
	/* end of file ? */
	if (off + count >= len)
		*eof = 1;

	/* set start buffer */
	*start = page + off;

	/* check offset */
	if (off >= (off_t) len)
		return 0;

	/* compute length */
	len -= off;
	if (len > count)
		len = count;

	return len;
}

/*
 * Read file systems.
 */
static int filesystems_read_proc(char *page, char **start, off_t off, size_t count, int *eof)
{
	size_t len;

	/* get filesystems list */
	len = get_filesystem_list(page, PAGE_SIZE);
	return proc_calc_metrics(page, start, off, count, eof, len);
}

/*
 * Read load average.
 */
static int loadavg_read_proc(char *page, char **start, off_t off, size_t count, int *eof)
{
	int a, b, c;
	size_t len;

	/* round load averages */
	a = avenrun[0] + (FIXED_1 / 200);
	b = avenrun[1] + (FIXED_1 / 200);
	c = avenrun[2] + (FIXED_1 / 200);

	/* print load average in buffer */
	len = sprintf(page, "%d.%02d %d.%02d %d.%02d %d/%d %d\n",
		LOAD_INT(a), LOAD_FRAC(a),
		LOAD_INT(b), LOAD_FRAC(b),
		LOAD_INT(c), LOAD_FRAC(c),
		count_running_tasks(), nr_tasks, last_pid);

	return proc_calc_metrics(page, start, off, count, eof, len);
}

/*
 * Read meminfo.
 */
static int meminfo_read_proc(char *page, char **start, off_t off, size_t count, int *eof)
{
	struct sysinfo info;
	size_t len;

	/* get informations */
	do_sysinfo(&info);

	/* print meminfo */
	len = sprintf(page,
		"MemTotal:  %d kB\n"
		"MemFree:   %d kB\n"
		"MemShared: %d kB\n"
		"Buffers:   %d kB\n"
		"Cached:    %d kB\n"
		"SwapTotal: %d kB\n"
		"SwapFree:  %d kB\n",
		info.totalram >> 10,
		info.freeram >> 10,
		info.sharedram >> 10,
		info.bufferram >> 10,
		page_cache_size << (PAGE_SHIFT - 10),
		info.totalswap >> 10,
		info.freeswap >> 10);

	return proc_calc_metrics(page, start, off, count, eof, len);
}

/*
 * Read file mounts.
 */
static int mounts_read_proc(char *page, char **start, off_t off, size_t count, int *eof)
{
	size_t len;

	/* get mounts list */
	len = get_vfs_mount_list(page, PAGE_SIZE);

	return proc_calc_metrics(page, start, off, count, eof, len);
}

/*
 * Read stat.
 */
static int kstat_read_proc(char *page, char **start, off_t off, size_t count, int *eof)
{
	long user, nice, system, idle;
	uint32_t intr = 0;
	size_t len, i;

	/* compute number of interrupts */
	for (i = 0; i < NR_IRQS; i++)
		intr += kstat.irqs[i];

	/* compute cpu times */
	user = jiffies_to_clock_t(kstat.cpu_user);
	nice = jiffies_to_clock_t(kstat.cpu_nice);
	system = jiffies_to_clock_t(kstat.cpu_system);
	idle = jiffies_to_clock_t(jiffies - (kstat.cpu_user + kstat.cpu_nice + kstat.cpu_system));

	/* print stats */
	len = sprintf(page,	"cpu  %ld %ld %ld %ld 0 0 0 0 0 0\n"
				"cpu0 %ld %ld %ld %ld 0 0 0 0 0 0\n"
				"intr %u\n"
				"ctxt %u\n"
				"btime %llu\n"
				"processes %d\n"
				"procs_running %d\n"
				"procs_blocked 0\n",
			user, nice, system, idle,
			user, nice, system, idle,
			intr,
			kstat.context_switch,
			startup_time,
			last_pid,
			count_running_tasks());

	return proc_calc_metrics(page, start, off, count, eof, len);
}

/*
 * Read uptime.
 */
static int uptime_read_proc(char *page, char **start, off_t off, size_t count, int *eof)
{
	time_t idle;
	size_t len;

	/* compute idle time */
	idle = jiffies - (kstat.cpu_user + kstat.cpu_nice + kstat.cpu_system);

	/* print uptime in temporary buffer */
	len = sprintf(page, "%lld.%02lld %lld.%02lld\n",
		jiffies / HZ, (jiffies % HZ) * 100 / HZ,
		idle / HZ, (idle % HZ) * 100 / HZ);

	return proc_calc_metrics(page, start, off, count, eof, len);
}

/*
 * Read kernel command line.
 */
static int kcmdline_read_proc(char *page, char **start, off_t off, size_t count, int *eof)
{
	extern char saved_command_line[];
	size_t len;

	/* print command line in temporary buffer */
	len = sprintf(page, "%s\n", saved_command_line);

	return proc_calc_metrics(page, start, off, count, eof, len);
}

/*
 * Read devices.
 */
static int devices_read_proc(char *page, char **start, off_t off, size_t count, int *eof)
{
	size_t len;

	/* get device list */
	len = get_device_list(page);

	return proc_calc_metrics(page, start, off, count, eof, len);
}

/*
 * Read interrupts.
 */
static int interrupts_read_proc(char *page, char **start, off_t off, size_t count, int *eof)
{
	size_t len;

	/* get irq list */
	len = get_irq_list(page);

	return proc_calc_metrics(page, start, off, count, eof, len);
}

/*
 * Read cpu info.
 */
static int cpuinfo_read_proc(char *page, char **start, off_t off, size_t count, int *eof)
{
	size_t len;

	/* get cpu info */
	len = get_cpuinfo(page);

	return proc_calc_metrics(page, start, off, count, eof, len);
}

/*
 * Read swaps.
 */
static int swaps_read_proc(char *page, char **start, off_t off, size_t count, int *eof)
{
	size_t len;

	/* get swap area informations */
	len = get_swaparea_info(page);

	return proc_calc_metrics(page, start, off, count, eof, len);
}

/*
 * Init misc proc entries.
 */
void proc_misc_init()
{
	create_proc_read_entry("uptime", 0, NULL, uptime_read_proc);
	create_proc_read_entry("filesystems", 0, NULL, filesystems_read_proc);
	create_proc_read_entry("mounts", 0, NULL, mounts_read_proc);
	create_proc_read_entry("stat", 0, NULL, kstat_read_proc);
	create_proc_read_entry("meminfo", 0, NULL, meminfo_read_proc);
	create_proc_read_entry("loadavg", 0, NULL, loadavg_read_proc);
	create_proc_read_entry("cmdline", 0, NULL, kcmdline_read_proc);
	create_proc_read_entry("devices", 0, NULL, devices_read_proc);
	create_proc_read_entry("interrupts", 0, NULL, interrupts_read_proc);
	create_proc_read_entry("cpuinfo", 0, NULL, cpuinfo_read_proc);
	create_proc_read_entry("swaps", 0, NULL, swaps_read_proc);
}
