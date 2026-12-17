#include <fs/fs.h>
#include <proc/sched.h>
#include <ipc/signal.h>
#include <mm/mm.h>
#include <stdio.h>
#include <stderr.h>
#include <time.h>

/*
 * Add wait queue to poll table.
 */
static void __pollwait(struct wait_queue_head *wait_address, struct poll_table *pt)
{
	struct poll_table_entry *entry;

	if (!pt || !wait_address)
		return;

	if (pt->nr >= MAX_POLL_TABLE_ENTRIES)
		return;

	/* set new select entry */
	entry = pt->entry + pt->nr;
	entry->wait_address = wait_address;
	init_waitqueue_entry(&entry->wait, current);
	pt->nr++;

	/* add wait queue */
	add_wait_queue(wait_address, &entry->wait);
}

/*
 * Init a poll table.
 */
void poll_initwait(struct poll_table *pt)
{
	init_poll_funcptr(pt, __pollwait);
}

/*
 * Free a poll table.
 */
static void free_wait(struct poll_table *pt)
{
	struct poll_table_entry *entry = pt->entry + pt->nr;

	while (pt->nr > 0) {
		pt->nr--;
		entry--;
		remove_wait_queue(&entry->wait);
	}
}

/*
 * Poll a list of file descriptors.
 */
static void do_pollfd(struct pollfd *fds, int *count, struct poll_table *wait)
{
	struct file *filp;
	uint32_t mask = 0;

	/* get file */
	filp = fget(fds->fd);
	if (!filp) {
		/* negative file descriptors are ignored */
		if (fds->fd >= 0)
			mask = POLLNVAL;
	} else {
		/* call specific poll (files without poll method are always ready) */
		mask = POLLIN | POLLOUT | POLLRDNORM | POLLWRNORM;
		if (filp->f_op && filp->f_op->poll)
			mask = filp->f_op->poll(filp, wait);

		/* update mask */
		mask &= fds->events | POLLERR | POLLHUP;

		/* release file */
		fput(filp);
	}

	/* set number of events */
	if (mask)
		*count += 1;

	/* set output events */
	fds->revents = mask;
}

/*
 * Poll system call.
 */
static int do_poll(struct pollfd *fds, size_t ndfs, time_t *timeout)
{
	struct poll_table wait_table, *wait;
	struct poll_table_entry *entry;
	int count = 0;
	size_t i;

	/* allocate table entry */
	entry = (struct poll_table_entry *) get_free_page();
	if (!entry)
		return -ENOMEM;

	/* set wait table */
	wait_table.nr = 0;
	wait_table.entry = entry;
	wait = &wait_table;
	poll_initwait(&wait_table);

	for (;;) {
		/* set task sleeping */
		current->state = TASK_SLEEPING;

		/* poll each file */
		for (i = 0; i < ndfs; i++)
			do_pollfd(&fds[i], &count, wait);
		wait = NULL;

		/* signal interruption */
		if (!count && signal_pending(current))
			count = -EINTR;

		/* events catched or timeout : break */
		if (count || !*timeout)
			break;

		/* no events sleep */
		*timeout = schedule_timeout(*timeout);
	}

	/* set task running */
	current->state = TASK_RUNNING;

	/* free wait table */
	free_wait(&wait_table);
	free_page(entry);

	return count;
}

/*
 * Poll system call.
 */
long sys_poll(struct pollfd *fds, size_t nfds, int utimeout)
{
	time_t timeout = 0;

	/* get time out */
	if (utimeout > 0)
		timeout = ms_to_jiffies(utimeout);
	else if (utimeout < 0)
		timeout = MAX_SCHEDULE_TIMEOUT;

	/* poll */
	return do_poll(fds, nfds, &timeout);
}

/*
 * Check events on a file.
 */
static int __select_check(int fd, uint16_t mask, struct poll_table *wait)
{
	struct pollfd pollfd;
	int count = 0;

	/* set poll structure */
	pollfd.fd = fd;
	pollfd.events = mask;
	pollfd.revents = 0;

	/* poll file */
	do_pollfd(&pollfd, &count, wait);

	return count;
}

/*
 * Select system call.
 */
static int do_select(int nfds, fd_set_t *readfds, fd_set_t *writefds, fd_set_t *exceptfds, time_t *timeout)
{
	fd_set_t res_readfds, res_writefds, res_exceptfds;
	struct poll_table wait_table, *wait;
	struct poll_table_entry *entry;
	int i, max = -1, count;
	uint32_t set, j;

	/* adjust number of file descriptors */
	if (nfds < 0)
		return -EINVAL;
	if (nfds > NR_OPEN)
		nfds = NR_OPEN;

	/* check file descriptors */
	for (j = 0; j < FDSET_INTS; j++) {
		i = j * NFD_BITS;
		if (i >= nfds)
			break;

		set = 0;
		if (readfds)
			set |= readfds->fds_bits[j];
		if (writefds)
			set |= writefds->fds_bits[j];
		if (exceptfds)
			set |= exceptfds->fds_bits[j];

		for (; set; i++, set >>= 1) {
			if (i >= nfds)
				goto end_check;

			if (!(set & 1))
				continue;

			if (!current->files->filp[i]
				|| !current->files->filp[i]->f_dentry
				|| !current->files->filp[i]->f_dentry->d_inode)
				return -EBADF;

			max = i;
		}
	}

end_check:
	nfds = max + 1;
	count = 0;

	/* allocate table entry */
	entry = (struct poll_table_entry *) get_free_page();
	if (!entry)
		return -ENOMEM;

	/* set wait table */
	wait_table.nr = 0;
	wait_table.entry = entry;
	wait = &wait_table;
	poll_initwait(&wait_table);

	/* zero results */
	memset(&res_readfds, 0, sizeof(fd_set_t));
	memset(&res_writefds, 0, sizeof(fd_set_t));
	memset(&res_exceptfds, 0, sizeof(fd_set_t));

	/* loop until events occured */
	for (;;) {
		/* set task sleeping */
		current->state = TASK_SLEEPING;

		for (i = 0; i < nfds; i++) {
			/* check events */
			if (readfds && FD_ISSET(i, readfds) && __select_check(i, POLLIN, wait)) {
				FD_SET(i, &res_readfds);
				count++;
			}

			if (writefds && FD_ISSET(i, writefds) && __select_check(i, POLLOUT, wait)) {
				FD_SET(i, &res_writefds);
				count++;
			}

			if (exceptfds && FD_ISSET(i, exceptfds) && __select_check(i, POLLPRI, wait)) {
				FD_SET(i, &res_exceptfds);
				count++;
			}
		}
		wait = NULL;

		/* events catched : break */
		if (count)
			break;

		/* signal catched : break */
		if (signal_pending(current))
			break;

		/* timeout : break */
		if (!*timeout)
			break;

		/* no events sleep */
		*timeout = schedule_timeout(*timeout);
	}

	/* set task running */
	current->state = TASK_RUNNING;

	/* copy results */
	if (readfds)
		memcpy(readfds, &res_readfds, sizeof(fd_set_t));
	if (writefds)
		memcpy(writefds, &res_writefds, sizeof(fd_set_t));
	if (exceptfds)
		memcpy(exceptfds, &res_exceptfds, sizeof(fd_set_t));

	/* free wait table */
	free_wait(&wait_table);
	free_page(entry);

	/* signal interruption */
	if (!count && signal_pending(current))
		return -EINTR;

	return count;
}

/*
 * Select system call.
 */
long sys_select(int nfds, fd_set_t *readfds, fd_set_t *writefds, fd_set_t *exceptfds, struct old_timeval *tvp)
{
	time_t timeout = MAX_SCHEDULE_TIMEOUT;
	int ret;

	/* get timeout */
	if (tvp)
		timeout = old_timeval_to_jiffies(tvp);

	/* select */
	ret = do_select(nfds, readfds, writefds, exceptfds, &timeout);

	/* update timeout */
	if (tvp) {
		tvp->tv_sec = timeout / HZ;
		tvp->tv_usec = timeout % HZ;
		tvp->tv_usec *= (1000000 / HZ);
	}

	return ret;
}

/*
 * Pselect6 system call.
 */
long sys_pselect6(int nfds, fd_set_t *readfds, fd_set_t *writefds, fd_set_t *exceptfds, struct old_timespec *tvp, struct pselect6_arg *arg)
{
	const sigset_t *sigmask = arg ? arg->sigmask : NULL;
	sigset_t current_sigmask = current->blocked;
	time_t timeout = MAX_SCHEDULE_TIMEOUT;
	int ret;

	/* handle sigmask */
	if (sigmask) {
		/* set new sigmask (do not mask SIGKILL and SIGSTOP) */
		current->blocked = *sigmask;
		sigdelset(&current->blocked, SIGKILL);
		sigdelset(&current->blocked, SIGSTOP);
	}

	/* get timeout */
	if (tvp)
		timeout = old_timespec_to_jiffies(tvp);

	/* select */
	ret = do_select(nfds, readfds, writefds, exceptfds, &timeout);

	/* update timeout */
	if (tvp) {
		tvp->tv_sec = timeout / HZ;
		tvp->tv_nsec = timeout % HZ;
		tvp->tv_nsec *= (1000000000 / HZ);
	}

	/* restore sigmask and delete masked pending signals */
	if (ret == -EINTR && sigmask) {
 		current->saved_sigmask = current_sigmask;
		current->restore_sigmask = 1;
	} else if (sigmask) {
 		current->blocked = current_sigmask;
	}

	return ret;
}

/*
 * Ppoll system call.
 */
long sys_ppoll(struct pollfd *fds, size_t nfds, struct old_timespec *ts, const sigset_t *sigmask)
{
	sigset_t current_sigmask;
	time_t timeout;
	int ret;

	/* handle sigmask */
	if (sigmask) {
		/* save current sigmask */
		current_sigmask = current->blocked;

		/* set new sigmask (do not mask SIGKILL and SIGSTOP) */
		current->blocked = *sigmask;
		sigdelset(&current->blocked, SIGKILL);
		sigdelset(&current->blocked, SIGSTOP);
	}

	/* get time out */
	if (ts)
		timeout = old_timespec_to_jiffies(ts);
	else
		timeout = MAX_SCHEDULE_TIMEOUT;

	/* poll */
	ret = do_poll(fds, nfds, &timeout);

	/* update timeout */
	if (ts) {
		ts->tv_sec = timeout / HZ;
		ts->tv_nsec = timeout % HZ;
		ts->tv_nsec *= (1000000000 / HZ);
	}

	/* restore sigmask and delete masked pending signals */
	if (ret == -EINTR && sigmask) {
 		current->saved_sigmask = current_sigmask;
		current->restore_sigmask = 1;
	} else if (sigmask) {
 		current->blocked = current_sigmask;
	}

	return ret;
}
