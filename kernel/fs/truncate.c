#include <fs/fs.h>
#include <proc/sched.h>
#include <stderr.h>
#include <fcntl.h>

/*
 * Truncate system call.
 */
int do_truncate(struct inode *inode, off_t length)
{
	int ret;

	/* check permissions */
	ret = permission(inode, MAY_WRITE);
	if (ret)
		return ret;

	/* no write during truncate */
	down(&inode->i_sem);

	/* set new size */
	inode->i_size = length;

	/* truncate virtual mapping */
	vmtruncate(inode, length);

	/* truncate */
	if (inode->i_op && inode->i_op->truncate)
		inode->i_op->truncate(inode);

	/* release inode */
	mark_inode_dirty(inode);
	up(&inode->i_sem);

	return 0;
}

/*
 * Truncate system call.
 */
int sys_truncate64(const char *pathname, off_t length)
{
	struct dentry *dentry;
	int ret;

	/* resolve path */
	dentry = user_namei(AT_FDCWD, pathname, 1);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* truncate */
	ret = do_truncate(dentry->d_inode, length);

	dput(dentry);
	return ret;
}

/*
 * File truncate system call.
 */
static int do_ftruncate(int fd, off_t length)
{
	struct dentry *dentry;
	struct inode *inode;
	struct file *filp;
	int ret;

	/* get file */
	filp = fget(fd);
	if (!filp)
		return -EBADF;

	/* check open mode */
	ret = -EINVAL;
	if (!(filp->f_mode & FMODE_WRITE))
		goto out;

	/* get dentry */
	ret = -ENOENT;
	dentry = filp->f_dentry;
	if (!dentry)
		goto out;

	/* get inode */
	inode = dentry->d_inode;
	if (!inode)
		goto out;

	/* do truncate */
	ret = do_truncate(inode, length);
out:
	fput(filp);
	return ret;
}

/*
 * File truncate system call.
 */
int sys_ftruncate64(int fd, off_t length)
{
	return do_ftruncate(fd, length);
}
