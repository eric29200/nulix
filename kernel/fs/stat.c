#include <fs/fs.h>
#include <mm/mm.h>
#include <proc/sched.h>
#include <mm/uaccess.h>
#include <stderr.h>
#include <string.h>
#include <fcntl.h>
#include <stdio.h>

/*
 * Stat64 system call.
 */
static int do_stat64(struct inode *inode, struct stat64 *ustatbuf)
{
	struct stat64 kstatbuf = { 0 };

	/* fill in statbuf */
#ifdef STAT64_HAS_OLD_INO
	kstatbuf.__st_ino = inode->i_ino;
#endif
	kstatbuf.st_mode = inode->i_mode;
	kstatbuf.st_nlink = inode->i_nlinks;
	kstatbuf.st_uid = inode->i_uid;
	kstatbuf.st_gid = inode->i_gid;
	kstatbuf.st_dev = inode->i_dev;
	kstatbuf.st_rdev = inode->i_rdev;
	kstatbuf.st_size = inode->i_size;
	kstatbuf.st_blksize = inode->i_sb ? inode->i_sb->s_blocksize : PAGE_SIZE;
	kstatbuf.st_blocks = inode->i_blocks;
	kstatbuf.st_atime = inode->i_atime;
	kstatbuf.st_mtime = inode->i_mtime;
	kstatbuf.st_ctime = inode->i_ctime;
	kstatbuf.st_ino = inode->i_ino;

	/* copy to user space */
	return copy_to_user(ustatbuf, &kstatbuf, sizeof(struct stat64)) ? -EFAULT : 0;
}

/*
 * Stat system call.
 */
static int do_stat(struct inode *inode, struct old_stat *ustatbuf)
{
	struct old_stat kstatbuf = { 0 };

	/* fill in statbuf */
	kstatbuf.st_dev = inode->i_dev;
	kstatbuf.st_ino = inode->i_ino;
	kstatbuf.st_mode = inode->i_mode;
	kstatbuf.st_nlink = inode->i_nlinks;
	kstatbuf.st_uid = inode->i_uid;
	kstatbuf.st_gid = inode->i_gid;
	kstatbuf.st_rdev = inode->i_rdev;
	kstatbuf.st_size = inode->i_size;
	kstatbuf.st_atime = inode->i_atime;
	kstatbuf.st_mtime = inode->i_mtime;
	kstatbuf.st_ctime = inode->i_ctime;
	kstatbuf.st_ino = inode->i_ino;

	/* copy to user space */
	return copy_to_user(ustatbuf, &kstatbuf, sizeof(struct old_stat)) ? -EFAULT : 0;
}

/*
 * Stat64 system call.
 */
long sys_stat64(const char *pathname, struct stat64 *statbuf)
{
	struct dentry *dentry;
	int ret;

	/* resolve path */
	dentry = user_namei(AT_FDCWD, pathname, 1);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* do stat */
	ret = do_stat64(dentry->d_inode, statbuf);

	dput(dentry);
	return ret;
}

/*
 * Lstat64 system call.
 */
long sys_lstat64(const char *pathname, struct stat64 *statbuf)
{
	struct dentry *dentry;
	int ret;

	/* resolve path */
	dentry = user_namei(AT_FDCWD, pathname, 0);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* do stat */
	ret = do_stat64(dentry->d_inode, statbuf);

	dput(dentry);
	return ret;
}

/*
 * Fstat64 system call.
 */
long sys_fstat64(int fd, struct stat64 *statbuf)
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

	/* do stat */
	ret = do_stat64(inode, statbuf);
out:
	fput(filp);
	return ret;
}

/*
 * Fstatat64 system call.
 */
long sys_fstatat64(int dirfd, const char *pathname, struct stat64 *statbuf, int flags)
{
	struct dentry *dentry;
	int ret;

	/* get inode */
	dentry = user_namei(dirfd, pathname, flags & AT_SYMLINK_NO_FOLLOW ? 0 : 1);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* do stat */
	ret = do_stat64(dentry->d_inode, statbuf);

	dput(dentry);
	return ret;
}

/*
 * Statx system call.
 */
long sys_statx(int dirfd, const char *pathname, int flags, unsigned int mask, struct statx *ustatbuf)
{
	struct statx kstatbuf = { 0 };
	struct dentry *dentry;
	struct inode *inode;

	/* unused mask */
	UNUSED(mask);

	/* resolve path */
	dentry = user_namei(dirfd, pathname, flags & AT_SYMLINK_NO_FOLLOW ? 0 : 1);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* get inode */
	inode = dentry->d_inode;

	/* set stat buf */
	kstatbuf.stx_mask |= STATX_BASIC_STATS;
	kstatbuf.stx_blksize = inode->i_sb ? inode->i_sb->s_blocksize : PAGE_SIZE;
	kstatbuf.stx_nlink = inode->i_nlinks;
	kstatbuf.stx_uid = inode->i_uid;
	kstatbuf.stx_gid = inode->i_gid;
	kstatbuf.stx_mode = inode->i_mode;
	kstatbuf.stx_ino = inode->i_ino;
	kstatbuf.stx_size = inode->i_size;
	kstatbuf.stx_blocks = inode->i_blocks ? inode->i_blocks : (inode->i_size + 511) / 512;
	kstatbuf.stx_atime.tv_sec = inode->i_atime;
	kstatbuf.stx_btime.tv_sec = inode->i_atime;
	kstatbuf.stx_ctime.tv_sec = inode->i_ctime;
	kstatbuf.stx_mtime.tv_sec = inode->i_mtime;
	kstatbuf.stx_dev_major = major(inode->i_dev);
	kstatbuf.stx_dev_minor = minor(inode->i_dev);

	/* set minor/major */
	if (S_ISCHR(inode->i_mode) || S_ISBLK(inode->i_mode)) {
		kstatbuf.stx_rdev_major = major(inode->i_rdev);
		kstatbuf.stx_rdev_minor = minor(inode->i_rdev);
	}

	dput(dentry);

	/* copy to user space */
	return copy_to_user(ustatbuf, &kstatbuf, sizeof(struct statx)) ? -EFAULT : 0;
}

/*
 * Stat system call.
 */
long sys_stat(const char *pathname, struct old_stat *statbuf)
{
	struct dentry *dentry;
	int ret;

	/* resolve path */
	dentry = user_namei(AT_FDCWD, pathname, 1);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* do stat */
	ret = do_stat(dentry->d_inode, statbuf);

	dput(dentry);
	return ret;
}

/*
 * Fstat system call.
 */
long sys_fstat(int fd, struct old_stat *statbuf)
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

	/* do stat */
	ret = do_stat(inode, statbuf);
out:
	fput(filp);
	return ret;
}
