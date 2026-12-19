#include <fs/fs.h>
#include <mm/mm.h>
#include <drivers/char/tty.h>
#include <proc/sched.h>
#include <asm/uaccess.h>
#include <stdio.h>
#include <stderr.h>
#include <fcntl.h>
#include <string.h>

#define UTIME_NOW		((1L << 30) - 1L)
#define UTIME_OMIT		((1L << 30) - 2L)

/*
 * Open system call.
 */
static int do_open(int dirfd, const char *pathname, int flags, mode_t mode)
{
	struct dentry *dentry;
	struct inode *inode;
	struct file *filp;
	int flag, fd, ret;

	/* check if there is a free slot in current process */
	fd = get_unused_fd();
	if (fd < 0)
		return fd;

	/* get an empty file */
	filp = get_empty_filp();
	if (!filp)
		return -ENFILE;

	filp->f_flags = flag = flags;
	filp->f_mode = (flag + 1) & O_ACCMODE;
	if (filp->f_mode)
		flag++;
	if (flag & O_TRUNC)
		flag |= 2;

	/* open file */
	dentry = open_namei(dirfd, pathname, flag, mode);
	ret = PTR_ERR(dentry);
	if (IS_ERR(dentry))
		goto err_cleanup_file;

	/* get inode */
	inode = dentry->d_inode;

	/* check inode operations */
	ret = -EINVAL;
	if (!inode->i_op)
		goto err_cleanup_dentry;

	/* set file */
	filp->f_dentry = dentry;
	filp->f_pos = 0;
	filp->f_op = inode->i_op->fops;

	/* specific open function */
	if (filp->f_op && filp->f_op->open) {
		ret = filp->f_op->open(inode, filp);
		if (ret)
			goto err_cleanup_dentry;
	}

	/* find a free slot in current process */
	fd = get_unused_fd();
	if (fd < 0) {
		fput(filp);
		return fd;
	}

	/* close on exec flag */
	if (flags & O_CLOEXEC)
		FD_SET(fd, &current->files->close_on_exec);
	else
		FD_CLR(fd, &current->files->close_on_exec);

	/* install file */
	current->files->filp[fd] = filp;
	return fd;
err_cleanup_dentry:
	dput(dentry);
err_cleanup_file:
	memset(filp, 0, sizeof(struct file));
	return ret;
}

/*
 * Open system call.
 */
long sys_open(const char *pathname, int flags, mode_t mode)
{
	char *kpathname;
	int ret;

	/* copy path from user space */
	kpathname = getname(pathname);
	ret = PTR_ERR(kpathname);
	if (IS_ERR(kpathname))
		goto out;

	/* do open */
	ret = do_open(AT_FDCWD, kpathname, flags, mode);
	putname(kpathname);
out:
	return ret;
}

/*
 * Creat system call.
 */
long sys_creat(const char *pathname, mode_t mode)
{
	char *kpathname;
	int ret;

	/* copy path from user space */
	kpathname = getname(pathname);
	ret = PTR_ERR(kpathname);
	if (IS_ERR(kpathname))
		goto out;

	/* do open */
	ret = do_open(AT_FDCWD, kpathname, O_CREAT | O_WRONLY | O_TRUNC, mode);
	putname(kpathname);
out:
	return ret;
}

/*
 * Openat system call.
 */
long sys_openat(int dirfd, const char *pathname, int flags, mode_t mode)
{
	char *kpathname;
	int ret;

	/* copy path from user space */
	kpathname = getname(pathname);
	ret = PTR_ERR(kpathname);
	if (IS_ERR(kpathname))
		goto out;

	/* do open */
	ret = do_open(dirfd, kpathname, flags, mode);
	putname(kpathname);
out:
	return ret;
}

/*
 * Close a file.
 */
int close_fp(struct file *filp, struct files_struct *files)
{
	/* check file */
	if (filp->f_count == 0) {
		printk("VFS: Close: file count is 0\n");
		return 0;
	}

	/* remove locks of this process */
	if (files)
		remove_locks(filp, files);

	fput(filp);
	return 0;
}

/*
 * Close system call.
 */
long sys_close(int fd)
{
	struct file *filp;

	/* get file */
	if (fd < 0 || fd >= NR_OPEN || (filp = current->files->filp[fd]) == NULL)
		return -EBADF;

	/* close file */
	FD_CLR(fd, &current->files->close_on_exec);
	current->files->filp[fd] = NULL;
	return close_fp(filp, current->files);
}

/*
 * Chmod system call.
 */
static int do_chmod(int dirfd, const char *pathname, mode_t mode)
{
	struct dentry *dentry;
	struct inode *inode;

	/* resolve path */
	dentry = namei(dirfd, pathname, 1);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* get inode */
	inode = dentry->d_inode;

	/* adjust mode */
	if (mode == (mode_t) - 1)
		mode = inode->i_mode;

	/* change mode */
	inode->i_mode = (mode & S_IALLUGO) | (inode->i_mode & ~S_IALLUGO);
	mark_inode_dirty(inode);

	dput(dentry);
	return 0;
}

/*
 * Chmod system call.
 */
long sys_chmod(const char *pathname, mode_t mode)
{
	char *kpathname;
	int ret;

	/* copy path from user space */
	kpathname = getname(pathname);
	ret = PTR_ERR(kpathname);
	if (IS_ERR(kpathname))
		goto out;

	/* do chmod */
	ret = do_chmod(AT_FDCWD, kpathname, mode);
	putname(kpathname);
out:
	return ret;
}

/*
 * Fchmod system call.
 */
static int do_fchmod(int fd, mode_t mode)
{
	struct dentry *dentry;
	struct inode *inode;
	struct file *filp;
	int ret;

	/* get file */
	filp = fget(fd);
	if (!filp)
		return -EINVAL;

	/* get dentry */
	ret = -ENOENT;
	dentry = filp->f_dentry;
	if (!dentry)
		goto out;

	/* get inode */
	inode = dentry->d_inode;
	if (!inode)
		goto out;

	/* adjust mode */
	if (mode == (mode_t) - 1)
		mode = inode->i_mode;

	/* change mode */
	inode->i_mode = (mode & S_IALLUGO) | (inode->i_mode & ~S_IALLUGO);
	mark_inode_dirty(inode);
	ret = 0;
out:
	fput(filp);
	return ret;
}

/*
 * Fchmod system call.
 */
long sys_fchmod(int fd, mode_t mode)
{
	return do_fchmod(fd, mode);
}

/*
 * Fchmodat system call.
 */
long sys_fchmodat(int dirfd, const char *pathname, mode_t mode, unsigned int flags)
{
	char *kpathname;
	int ret;

	UNUSED(flags);

	/* copy path from user space */
	kpathname = getname(pathname);
	ret = PTR_ERR(kpathname);
	if (IS_ERR(kpathname))
		goto out;

	/* do chmod */
	ret = do_chmod(dirfd, kpathname, mode);
	putname(kpathname);
out:
	return ret;
}

/*
 * Change owner of an inode.
 */
static int chown_common(struct dentry *dentry, uid_t owner, gid_t group)
{
	struct inode *inode = dentry->d_inode;

	/* check inode */
	if (!inode)
		return -ENOENT;

	/* read only file system */
	if (IS_RDONLY(inode))
		return -EROFS;

	/* -1 = don't change */
	if (owner == (uid_t) -1)
		owner = inode->i_uid;
	if (group == (gid_t) -1)
		group = inode->i_gid;

	/* only root can change owner, owner can only change group to one of its groups */
	if (!suser()) {
		if (owner != inode->i_uid || current->fsuid != inode->i_uid)
			return -EPERM;
		if (group != inode->i_gid && !task_in_group(current, group))
			return -EPERM;
	}

	/* clear set user/group id bits */
	if (!S_ISDIR(inode->i_mode)) {
		inode->i_mode &= ~S_ISUID;
		if (inode->i_mode & S_IXGRP)
			inode->i_mode &= ~S_ISGID;
	}

	/* update inode */
	inode->i_uid = owner;
	inode->i_gid = group;
	mark_inode_dirty(inode);

	return 0;
}

/*
 * Chown system call.
 */
static int do_chown(int dirfd, const char *pathname, uid_t owner, gid_t group, unsigned int flags)
{
	struct dentry *dentry;
	int ret;

	/* resolve path */
	dentry = namei(dirfd, pathname, flags & AT_SYMLINK_NO_FOLLOW ? 0 : 1);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* update inode */
	ret = chown_common(dentry, owner, group);
	dput(dentry);

	return ret;
}

/*
 * Chown system call.
 */
long sys_chown(const char *pathname, uid_t owner, gid_t group)
{
	char *kpathname;
	int ret;

	/* copy path from user space */
	kpathname = getname(pathname);
	ret = PTR_ERR(kpathname);
	if (IS_ERR(kpathname))
		goto out;

	/* do chown */
	ret = do_chown(AT_FDCWD, kpathname, owner, group, 0);
	putname(kpathname);
out:
	return ret;
}

/*
 * Lchown system call.
 */
long sys_lchown(const char *pathname, uid_t owner, gid_t group)
{
	char *kpathname;
	int ret;

	/* copy path from user space */
	kpathname = getname(pathname);
	ret = PTR_ERR(kpathname);
	if (IS_ERR(kpathname))
		goto out;

	/* do chown */
	ret = do_chown(AT_FDCWD, kpathname, owner, group, AT_SYMLINK_NO_FOLLOW);
	putname(kpathname);
out:
	return ret;
}

/*
 * Fchown system call.
 */
static int do_fchown(int fd, uid_t owner, gid_t group)
{
	struct dentry *dentry;
	struct inode *inode;
	struct file *filp;
	int ret;

	/* get file */
	filp = fget(fd);
	if (!filp)
		return -EBADF;

	/* get dentry */
	ret = -ENOENT;
	dentry = filp->f_dentry;
	if (!dentry)
		goto out;

	/* get inode */
	inode = dentry->d_inode;
	if (!inode)
		goto out;

	/* update inode */
	ret = chown_common(dentry, owner, group);
out:
	fput(filp);
	return ret;
}

/*
 * Fchown system call.
 */
long sys_fchown(int fd, uid_t owner, gid_t group)
{
	return do_fchown(fd, owner, group);
}

/*
 * Fchownat system call.
 */
long sys_fchownat(int dirfd, const char *pathname, uid_t owner, gid_t group, unsigned int flags)
{
	char *kpathname;
	int ret;

	/* copy path from user space */
	kpathname = getname(pathname);
	ret = PTR_ERR(kpathname);
	if (IS_ERR(kpathname))
		goto out;

	/* do chown */
	ret = do_chown(dirfd, kpathname, owner, group, flags);
	putname(kpathname);
out:
	return ret;
}

/*
 * Utimensat system call.
 */
static int do_utimensat(int dirfd, const char *pathname, struct kernel_timeval *times, int flags)
{
	struct dentry *dentry;
	struct inode *inode;
	struct file *filp;
	int ret;

	/* no path : use file descriptor, else resolve path */
	if (!pathname) {
		filp = fget(dirfd);
		if (!filp)
			return -EBADF;

		dentry = dget(filp->f_dentry);
		fput(filp);
	} else {
		dentry = namei(dirfd, pathname, flags & AT_SYMLINK_NO_FOLLOW ? 0 : 1);
		if (IS_ERR(dentry))
			return PTR_ERR(dentry);
	}

	/* get inode */
	inode = dentry->d_inode;

	/* read only file system */
	ret = -EROFS;
	if (IS_RDONLY(inode))
		goto out;

	/* check permissions (owner can always change times) */
	ret = 0;
	if (current->fsuid != inode->i_uid)
		ret = permission(inode, MAY_WRITE);
	if (ret)
		goto out;

	/* set times */
	if (!times || times[0].tv_nsec == UTIME_NOW)
		inode->i_atime = CURRENT_TIME;
	else if (times[0].tv_nsec != UTIME_OMIT)
		inode->i_atime = times[0].tv_sec;
	if (!times || times[1].tv_nsec == UTIME_NOW)
		inode->i_mtime = CURRENT_TIME;
	else if (times[1].tv_nsec != UTIME_OMIT)
		inode->i_mtime = times[1].tv_sec;
	inode->i_ctime = CURRENT_TIME;

	/* mark inode dirty */
	mark_inode_dirty(inode);
out:
	dput(dentry);
	return ret;
}

/*
 * Utimensat system call.
 */
long sys_utimensat(int dirfd, const char *pathname, struct old_timespec *times, int flags)
{
	struct kernel_timeval ktimes[2];
	struct old_timespec utimes[2];
	char *kpathname = NULL;
	int ret, i;

	/* convert times to kernel timevals */
	if (times) {
		if (copy_from_user(utimes, times, sizeof(utimes)))
			return -EFAULT;

		for (i = 0; i < 2; i++) {
			ktimes[i].tv_sec = utimes[i].tv_sec;
			ktimes[i].tv_nsec = utimes[i].tv_nsec;
		}
	}

	/* copy path from user space */
	if (pathname) {
		kpathname = getname(pathname);
		if (IS_ERR(kpathname))
			return PTR_ERR(kpathname);
	}

	/* do utimensat */
	ret = do_utimensat(dirfd, kpathname, times ? ktimes : NULL, flags);

	if (kpathname)
		putname(kpathname);

	return ret;
}

/*
 * Chroot system call.
 */
long sys_chroot(const char *path)
{
	struct dentry *dentry;
	struct inode *inode;
	int ret;

	/* resolve path */
	dentry = user_namei(AT_FDCWD, path, 1);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* get inode */
	inode = dentry->d_inode;

	/* check if it's a directory */
	ret = -ENOTDIR;
	if (!S_ISDIR(inode->i_mode))
		goto out;

	/* release current root directory and change it */
	dput(current->fs->root);
	current->fs->root = dentry;
	return 0;
out:
	dput(dentry);
	return ret;
}

/*
 * Hangup a tty.
 */
long sys_vhangup()
{
	return 0;
}
