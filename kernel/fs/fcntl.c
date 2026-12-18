#include <fs/fs.h>
#include <proc/sched.h>
#include <sys/syscall.h>
#include <stdio.h>
#include <stderr.h>
#include <fcntl.h>

/*
 * Duplicate a file.
 */
static int dupfd(int oldfd, int newfd)
{
	/* check old file descriptor */
	if (oldfd < 0 || oldfd >= NR_OPEN || !current->files->filp[oldfd])
		return -EBADF;

	/* check new file descriptor */
	if (newfd < 0 || newfd >= NR_OPEN)
		return -EINVAL;

	/* find a free slot */
	for (;newfd < NR_OPEN; newfd++)
		if (current->files->filp[newfd] == NULL)
			break;

	/* no free slot */
	if (newfd >= NR_OPEN)
		return -EMFILE;

	/* install new file */
	FD_CLR(newfd, &current->files->close_on_exec);
	current->files->filp[newfd] = current->files->filp[oldfd];
	current->files->filp[newfd]->f_count++;

	return newfd;
}

/*
 * Dup2 system call.
 */
long sys_dup2(int oldfd, int newfd)
{
	struct file *filp;

	/* check old file descriptor */
	if (oldfd < 0 || oldfd >= NR_OPEN || !current->files->filp[oldfd])
		return -EBADF;

	/* check new file descriptor */
	if (newfd < 0 || newfd >= NR_OPEN)
		return -EBADF;

	/* same fd */
	if (oldfd == newfd)
		return oldfd;

	/* install new file */
	filp = current->files->filp[newfd];
	current->files->filp[newfd] = current->files->filp[oldfd];
	current->files->filp[newfd]->f_count++;
	FD_CLR(newfd, &current->files->close_on_exec);

	/* close previous file */
	if (filp)
		close_fp(filp, current->files);

	return newfd;
}

/*
 * Dup system call.
 */
long sys_dup(int oldfd)
{
	return dupfd(oldfd, 0);
}

/*
 * Fcntl system call.
 */
long sys_fcntl(int fd, int cmd, unsigned long arg)
{
	struct file *filp;
	int ret = 0;

	/* get file */
	filp = fget(fd);
	if (!filp)
		return -EBADF;

	switch (cmd) {
		case F_DUPFD:
			ret = dupfd(fd, arg);
			break;
		case F_DUPFD_CLOEXEC:
			ret = dupfd(fd, arg);
			if (ret >= 0)
				FD_SET(ret, &current->files->close_on_exec);
			break;
		case F_GETFD:
			ret = FD_ISSET(fd, &current->files->close_on_exec);
			break;
		case F_SETFD:
			if (arg & 1)
				FD_SET(fd, &current->files->close_on_exec);
			else
				FD_CLR(fd, &current->files->close_on_exec);
			break;
		case F_GETFL:
			ret = filp->f_flags;
			break;
		case F_SETFL:
			filp->f_flags = arg;
			break;
		case F_GETOWN:
			ret = filp->f_owner.pid;
			break;
		case F_SETOWN:
			filp->f_owner.pid = arg;
			filp->f_owner.uid = current->uid;
			filp->f_owner.euid = current->euid;
			if (S_ISSOCK(filp->f_dentry->d_inode->i_mode))
				ret = sock_fcntl(filp, F_SETOWN, arg);
			break;
		case F_GETLK:
		case F_SETLK:
		case F_SETLKW:
			ret = fcntl_lock(fd, filp, cmd, (struct flock *) arg);
			break;
		case F_GETLK64:
		case F_SETLK64:
		case F_SETLKW64:
			ret = fcntl_lock64(fd, filp, cmd, (struct flock64 *) arg);
			break;
		default:
			printk("unknown fcntl command %d\n", cmd);
			ret = -EINVAL;
			break;
	}

	/* release file */
	fput(filp);

	return ret;
}
