#include <fs/fs.h>
#include <mm/mm.h>
#include <proc/sched.h>
#include <asm/uaccess.h>
#include <stderr.h>
#include <string.h>
#include <fcntl.h>

#define LOCK_END_MAX		((off_t) (~0ULL >> 1))	/* lock until the end of file */
#define MAX_DEADLOCK_LOOPS	32

/*
 * Record lock, from start to end (included). Owner is the files table : it is shared between threads, but not with children.
 */
struct file_lock {
	struct files_struct *	owner;
	pid_t			pid;
	int			type;
	off_t			start;
	off_t			end;
	struct file_lock *	next;
};

/*
 * Process waiting for a lock.
 */
struct lock_waiter {
	struct inode *		inode;
	struct file_lock *	lock;
	struct list_head	list;
};

/* processes waiting for a lock */
static LIST_HEAD(lock_waiters);
static DECLARE_WAIT_QUEUE_HEAD(locks_wqueue);

/*
 * Find a lock of another process, conflicting with a wanted lock.
 */
static struct file_lock *find_conflict(struct inode *inode, struct file_lock *lock)
{
	struct file_lock *fl;

	for (fl = inode->i_flock; fl; fl = fl->next) {
		if (fl->owner == lock->owner || fl->end < lock->start || fl->start > lock->end)
			continue;
		if (fl->type == F_WRLCK || lock->type == F_WRLCK)
			return fl;
	}

	return NULL;
}

/*
 * Would current process wait for itself ?
 */
static int locks_deadlock(struct files_struct *owner, struct file_lock *conflict)
{
	struct lock_waiter *waiter;
	struct list_head *pos;
	int i;

	for (i = 0; conflict && i < MAX_DEADLOCK_LOOPS; i++) {
		if (conflict->owner == owner)
			return 1;

		/* is the owner of this lock also waiting ? */
		waiter = NULL;
		list_for_each(pos, &lock_waiters) {
			waiter = list_entry(pos, struct lock_waiter, list);
			if (waiter->lock->owner == conflict->owner)
				break;
			waiter = NULL;
		}
		if (!waiter)
			return 0;

		/* follow the lock it is waiting for */
		conflict = find_conflict(waiter->inode, waiter->lock);
	}

	return 0;
}

/*
 * Apply a lock (or an unlock) : owner's locks are split or merged, so that they never overlap.
 * It needs up to 2 new locks, and can't fail once they are allocated.
 */
static int apply_lock(struct inode *inode, struct file_lock *lock)
{
	struct file_lock *new_lock, *right, *fl, **prev;

	/* unlock without any lock */
	if (lock->type == F_UNLCK && !inode->i_flock)
		return 0;

	/* allocate new locks first */
	new_lock = (struct file_lock *) kmalloc(sizeof(struct file_lock));
	right = (struct file_lock *) kmalloc(sizeof(struct file_lock));
	if (!new_lock || !right) {
		kfree(new_lock);
		kfree(right);
		return -ENOLCK;
	}

	/* another process may have locked the file while we were allocating memory */
	if (lock->type != F_UNLCK && find_conflict(inode, lock)) {
		kfree(new_lock);
		kfree(right);
		return -EAGAIN;
	}
	*new_lock = *lock;

	for (prev = &inode->i_flock; (fl = *prev) != NULL;) {
		if (fl->owner != lock->owner)
			goto next;

		if (fl->type == lock->type) {
			/* same type, overlapping or adjacent : merge it in the new lock */
			if ((fl->end != LOCK_END_MAX && fl->end + 1 < new_lock->start)
			    || (new_lock->end != LOCK_END_MAX && new_lock->end + 1 < fl->start))
				goto next;
			if (fl->start < new_lock->start)
				new_lock->start = fl->start;
			if (fl->end > new_lock->end)
				new_lock->end = fl->end;
		} else {
			/* other type : remove overlapping part */
			if (fl->end < lock->start || fl->start > lock->end)
				goto next;

			/* keep both sides */
			if (fl->start < lock->start && fl->end > lock->end) {
				*right = *fl;
				right->start = lock->end + 1;
				fl->end = lock->start - 1;
				fl->next = right;
				right = NULL;
				break;
			}

			/* keep left side */
			if (fl->start < lock->start) {
				fl->end = lock->start - 1;
				goto next;
			}

			/* keep right side */
			if (fl->end > lock->end) {
				fl->start = lock->end + 1;
				goto next;
			}
		}

		/* remove this lock */
		*prev = fl->next;
		kfree(fl);
		continue;
next:
		prev = &fl->next;
	}

	/* add new lock */
	if (lock->type != F_UNLCK) {
		new_lock->next = inode->i_flock;
		inode->i_flock = new_lock;
		new_lock = NULL;
	}

	/* free unused locks */
	kfree(new_lock);
	kfree(right);

	/* waiting processes must check again */
	wake_up(&locks_wqueue);

	return 0;
}

/*
 * Convert a user lock.
 */
static int flock_to_lock(struct file *filp, struct flock64 *ufl, struct file_lock *lock)
{
	off_t start, len = ufl->l_len;

	/* get start */
	switch (ufl->l_whence) {
		case SEEK_SET:
			start = 0;
			break;
		case SEEK_CUR:
			start = filp->f_pos;
			break;
		case SEEK_END:
			start = filp->f_dentry->d_inode->i_size;
			break;
		default:
			return -EINVAL;
	}

	/* check type */
	if (ufl->l_type != F_RDLCK && ufl->l_type != F_WRLCK && ufl->l_type != F_UNLCK)
		return -EINVAL;

	/* add offset */
	if (ufl->l_start > 0 && start > LOCK_END_MAX - ufl->l_start)
		return -EOVERFLOW;
	start += ufl->l_start;

	/* negative length : lock bytes before start */
	if (len < 0) {
		if (start < 0 || len < -start)
			return -EINVAL;
		start += len;
		len = -len;
	}
	if (start < 0)
		return -EINVAL;
	if (len && start > LOCK_END_MAX - (len - 1))
		return -EOVERFLOW;

	/* set lock */
	lock->owner = current->files;
	lock->pid = current->pid;
	lock->type = ufl->l_type;
	lock->start = start;
	lock->end = len ? start + len - 1 : LOCK_END_MAX;
	lock->next = NULL;

	return 0;
}

/*
 * Get a lock which would prevent this one.
 */
static int get_lock(struct file *filp, struct flock64 *ufl)
{
	struct file_lock lock, *conflict;
	int ret;

	/* unlock can't be tested */
	if (ufl->l_type == F_UNLCK)
		return -EINVAL;

	/* convert lock */
	ret = flock_to_lock(filp, ufl, &lock);
	if (ret)
		return ret;

	/* no conflict */
	conflict = find_conflict(filp->f_dentry->d_inode, &lock);
	if (!conflict) {
		ufl->l_type = F_UNLCK;
		return 0;
	}

	/* return conflicting lock */
	ufl->l_type = conflict->type;
	ufl->l_whence = SEEK_SET;
	ufl->l_start = conflict->start;
	ufl->l_len = conflict->end == LOCK_END_MAX ? 0 : conflict->end - conflict->start + 1;
	ufl->l_pid = conflict->pid;

	return 0;
}

/*
 * Set or remove a lock.
 */
static int set_lock(int fd, struct file *filp, struct flock64 *ufl, int wait)
{
	struct inode *inode = filp->f_dentry->d_inode;
	struct file_lock lock, *conflict;
	struct lock_waiter waiter;
	int ret;

	/* convert lock */
	ret = flock_to_lock(filp, ufl, &lock);
	if (ret)
		return ret;

	/* file must be opened in the same mode */
	if ((lock.type == F_RDLCK && !(filp->f_mode & FMODE_READ)) || (lock.type == F_WRLCK && !(filp->f_mode & FMODE_WRITE)))
		return -EBADF;

	for (;;) {
		/* try to set lock */
		conflict = lock.type == F_UNLCK ? NULL : find_conflict(inode, &lock);
		if (!conflict) {
			ret = apply_lock(inode, &lock);
			if (ret != -EAGAIN)
				break;
			continue;
		}

		/* do not wait */
		if (!wait)
			return -EAGAIN;
		if (locks_deadlock(lock.owner, conflict))
			return -EDEADLK;
		if (signal_pending(current))
			return -ERESTARTSYS;

		/* wait for an unlock */
		waiter.inode = inode;
		waiter.lock = &lock;
		list_add_tail(&waiter.list, &lock_waiters);
		sleep_on(&locks_wqueue);
		list_del(&waiter.list);
	}

	/* file has been closed by another thread while we were waiting : nobody would remove this lock */
	if (!ret && lock.type != F_UNLCK && current->files->filp[fd] != filp) {
		remove_locks(filp, lock.owner);
		return -EBADF;
	}

	return ret;
}

/*
 * Remove all locks of a process on a file (called when the process closes any file descriptor of this file).
 */
void remove_locks(struct file *filp, struct files_struct *owner)
{
	struct file_lock *fl, **prev;
	struct inode *inode;
	int removed = 0;

	/* no locks */
	if (!filp->f_dentry)
		return;
	inode = filp->f_dentry->d_inode;
	if (!inode || !inode->i_flock)
		return;

	/* remove locks */
	for (prev = &inode->i_flock; (fl = *prev) != NULL;) {
		if (fl->owner != owner) {
			prev = &fl->next;
			continue;
		}

		*prev = fl->next;
		kfree(fl);
		removed = 1;
	}

	/* wake up waiting processes */
	if (removed)
		wake_up(&locks_wqueue);
}

/*
 * Handle a lock command (offsets are longs).
 */
int fcntl_lock(int fd, struct file *filp, int cmd, struct flock *uflock)
{
	struct flock64 kfl64;
	struct flock kfl;
	int ret;

	/* copy lock from user space */
	if (copy_from_user(&kfl, uflock, sizeof(struct flock)))
		return -EFAULT;
	kfl64.l_type = kfl.l_type;
	kfl64.l_whence = kfl.l_whence;
	kfl64.l_start = kfl.l_start;
	kfl64.l_len = kfl.l_len;
	kfl64.l_pid = kfl.l_pid;

	/* set lock */
	if (cmd != F_GETLK)
		return set_lock(fd, filp, &kfl64, cmd == F_SETLKW);

	/* get lock */
	ret = get_lock(filp, &kfl64);
	if (ret)
		return ret;
	kfl.l_type = kfl64.l_type;
	kfl.l_whence = kfl64.l_whence;
	kfl.l_start = kfl64.l_start;
	kfl.l_len = kfl64.l_len;
	kfl.l_pid = kfl64.l_pid;
	if (kfl.l_start != kfl64.l_start || kfl.l_len != kfl64.l_len)
		return -EOVERFLOW;

	return copy_to_user(uflock, &kfl, sizeof(struct flock)) ? -EFAULT : 0;
}

/*
 * Handle a lock command (offsets are on 64 bits).
 */
int fcntl_lock64(int fd, struct file *filp, int cmd, struct flock64 *uflock)
{
	struct flock64 kfl;
	int ret;

	/* copy lock from user space */
	if (copy_from_user(&kfl, uflock, sizeof(struct flock64)))
		return -EFAULT;

	/* set lock */
	if (cmd != F_GETLK64)
		return set_lock(fd, filp, &kfl, cmd == F_SETLKW64);

	/* get lock */
	ret = get_lock(filp, &kfl);
	if (ret)
		return ret;

	return copy_to_user(uflock, &kfl, sizeof(struct flock64)) ? -EFAULT : 0;
}