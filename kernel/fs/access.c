#include <fs/fs.h>
#include <proc/sched.h>
#include <x86/uaccess.h>
#include <fcntl.h>
#include <stdio.h>

/*
 * Faccessat system call.
 */
static int do_faccessat(int dirfd, const char *pathname, mode_t mode, int flags)
{
	struct dentry *dentry;
	int ret;

	/* resolve path */
	dentry = namei(dirfd, pathname, flags & AT_SYMLINK_NO_FOLLOW ? 0 : 1);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* check permissions */
	ret = permission(dentry->d_inode, mode);

	dput(dentry);
	return ret;
}

/*
 * Access system call.
 */
long sys_access(const char *filename, mode_t mode)
{
	char *kfilename;
	int ret;

	/* copy path from user space */
	kfilename = getname(filename);
	ret = PTR_ERR(kfilename);
	if (IS_ERR(kfilename))
		goto out;

	/* do access */
	ret = do_faccessat(AT_FDCWD, kfilename, mode, 0);
	putname(kfilename);
out:
	return ret;
}

/*
 * Faccessat system call.
 */
long sys_faccessat(int dirfd, const char *pathname, mode_t mode, int flags)
{
	char *kfilename;
	int ret;

	/* copy path from user space */
	kfilename = getname(pathname);
	ret = PTR_ERR(kfilename);
	if (IS_ERR(kfilename))
		goto out;

	/* do access */
	ret = do_faccessat(dirfd, kfilename, mode, flags);
	putname(kfilename);
out:
	return ret;
}

/*
 * Faccessat2 system call.
 */
long sys_faccessat2(int dirfd, const char *pathname, mode_t mode, int flags)
{
	char *kfilename;
	int ret;

	/* copy path from user space */
	kfilename = getname(pathname);
	ret = PTR_ERR(kfilename);
	if (IS_ERR(kfilename))
		goto out;

	/* do access */
	ret = do_faccessat(dirfd, kfilename, mode, flags);
	putname(kfilename);
out:
	return ret;
}

/*
 * Fadvise system call (ignore this system call).
 */
long sys_fadvise64(int fd, off_t offset, off_t len, int advice)
{
	UNUSED(fd);
	UNUSED(offset);
	UNUSED(len);
	UNUSED(advice);
	return 0;
}
