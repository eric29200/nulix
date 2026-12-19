#include <fs/fs.h>
#include <proc/sched.h>
#include <mm/mm.h>
#include <mm/highmem.h>
#include <asm/uaccess.h>
#include <stdio.h>
#include <stderr.h>
#include <fcntl.h>
#include <string.h>

#define MAX_NESTED_LINKS	8

#define ACC_MODE(x) 		("\000\004\002\006"[(x)&O_ACCMODE])

/*
 * Check permission.
 */
int permission(struct inode *inode, int mask)
{
	int mode = inode->i_mode;

	/* read only filesystem */
	if ((mask & S_IWOTH) && IS_RDONLY(inode) && (S_ISREG(mode) || S_ISDIR(mode) || S_ISLNK(mode)))
		return -EROFS;

	/* root */
	if (suser())
		return 0;

	/* user or group */
	if (current->fsuid == inode->i_uid)
		mode >>= 6;
	else if (task_in_group(current, inode->i_gid))
		mode >>= 3;

	return (mode & mask & S_IRWXO) == mask ? 0 : -EACCES;
}

/*
 * Follow a link.
 */
static struct dentry *do_follow_link(struct dentry *base, struct dentry *dentry)
{
	struct inode *inode = dentry->d_inode;
	struct dentry *res;

	if (inode && inode->i_op && inode->i_op->follow_link) {
		/* too many nested links */
		if (current->link_count >= MAX_NESTED_LINKS) {
			dput(base);
			dput(dentry);
			return ERR_PTR(-ELOOP);
		}

		current->link_count++;
		res = inode->i_op->follow_link(dentry, base);
		current->link_count--;
		dput(dentry);
		return res;
	}

	dput(base);
	return dentry;
}

/*
 * Reserved lookup.
 */
static struct dentry *reserved_lookup(struct dentry *parent, struct qstr *name)
{
	struct dentry *res = NULL;

	if (name->name[0] == '.') {
		switch (name->len) {
			case 1:
				res = parent;
				break;
			case 2:
				if (parent == current->fs->root)
					res = parent;
				else
					res = parent->d_covers->d_parent;

				break;
			default:
				break;
		}
	}

	return dget(res);
}

/*
 * Cached lookup.
 */
static struct dentry *cached_lookup(struct dentry *parent, struct qstr *name)
{
	struct dentry *res = d_lookup(parent, name);

	/* revalidate dentry */
	if (res && res->d_op && res->d_op->d_revalidate) {
		if (!res->d_op->d_revalidate(res) && !d_invalidate(res)) {
			dput(res);
			res = NULL;
		}
	}

	return res;
}

/*
 * Real lookup.
 */
static struct dentry *real_lookup(struct dentry *parent, struct qstr *name)
{
	struct inode *dir = parent->d_inode;
	struct dentry *dentry, *res;

	/* only one lookup at a time in a directory */
	down(&dir->i_sem);

	/* check cache first */
	res = d_lookup(parent, name);
	if (res) {
		up(&dir->i_sem);

		/* revalidate dentry */
		if (res->d_op && res->d_op->d_revalidate)
			res->d_op->d_revalidate(res);
		return res;
	}

	/* allocate a new dentry */
	dentry = d_alloc(parent, name);
	if (!dentry) {
		up(&dir->i_sem);
		return ERR_PTR(-ENOMEM);
	}

	/* lookup */
	res = dir->i_op->lookup(dir, dentry);
	up(&dir->i_sem);
	if (res)
		dput(dentry);
	else
		res = dentry;

	return res;
}

/*
 * Follow a mount point.
 */
static struct dentry *follow_mount(struct dentry *dentry)
{
	struct dentry *mnt = dentry->d_mounts;

	if (mnt != dentry) {
		dget(mnt);
		dput(dentry);
		dentry = mnt;
	}

	return dentry;
}

/*
 * Resolve a path.
 */
struct dentry *lookup_dentry(int dirfd, struct dentry *base, const char *pathname, int follow_link)
{
	struct dentry *dentry;
	struct inode *inode;
	struct qstr this;
	char follow, c;
	int ret;

	/* absolute or relative path */
	if (*pathname == '/') {
		if (base)
			dput(base);

		base = dget(current->fs->root);
		do {
			pathname++;
		} while (*pathname == '/');
	} else if (base) {
		base = base;
	} else if (dirfd == AT_FDCWD) {
		base = dget(current->fs->pwd);
	} else if (dirfd >= 0 && dirfd < NR_OPEN && current->files->filp[dirfd]) {
		base = dget(current->files->filp[dirfd]->f_dentry);
	} else {
		base = NULL;
	}

	/* no base */
	if (!base)
		return ERR_PTR(-ENOENT);

	/* end of resolution */
	if (!pathname || !*pathname)
		return base;

	for (;;) {
		/* no such entry */
		dentry = ERR_PTR(-ENOENT);
		inode = base->d_inode;
		if (!inode)
			break;

		/* must be a directory */
		dentry = ERR_PTR(-ENOTDIR);
		if (!inode->i_op || !inode->i_op->lookup)
			break;

		/* check permissions */
		ret = permission(inode, MAY_EXEC);
		dentry = ERR_PTR(ret);
 		if (ret)
			break;

		/* compute next path name */
		this.name = (char *) pathname;
		this.len = 0;
		c = *pathname;
		this.hash = init_name_hash();
		do {
			this.len++;
			pathname++;
			this.hash = partial_name_hash(c, this.hash);
			c = *pathname;
		} while (c && c != '/');
		this.hash = end_name_hash(this.hash);

		/* remove trailing slashes ? */
		follow = follow_link;
		if (c) {
			follow |= c;
			do {
				c = *++pathname;
			} while (c == '/');
		}

		/* lookup */
		dentry = reserved_lookup(base, &this);
		if (!dentry) {
			dentry = cached_lookup(base, &this);
			if (!dentry) {
				dentry = real_lookup(base, &this);
				if (IS_ERR(dentry))
					break;
			}
		}

		/* check mountpoints */
		dentry = follow_mount(dentry);

		/* end */
		if (!follow)
			break;

		/* follow link */
		base = do_follow_link(base, dentry);
		if (c && !IS_ERR(base))
			continue;

		return base;
	}

	dput(base);
	return dentry;
}

/*
 * Resolve a path.
 */
struct dentry *namei(int dirfd, const char *pathname, int follow_link)
{
	struct dentry *dentry;

	/* resolve path */
	dentry = lookup_dentry(dirfd, NULL, pathname, follow_link);
	if (IS_ERR(dentry))
		return dentry;

	/* no such entry */
	if (!dentry->d_inode) {
		dput(dentry);
		return ERR_PTR(-ENOENT);
	}

	return dentry;
}

/*
 * Resolve a user space path.
 */
struct dentry *user_namei(int dirfd, const char *upathname, int follow_link)
{
	struct dentry *dentry;
	char *pathname;

	/* copy path from user space */
	pathname = getname(upathname);
	if (IS_ERR(pathname))
		return (struct dentry *) pathname;

	/* resolve path */
	dentry = namei(dirfd, pathname, follow_link);
	putname(pathname);

	return dentry;
}

/*
 * Lock 2 inodes (always in the same order, to avoid deadlocks).
 */
static void double_down(struct inode *inode1, struct inode *inode2)
{
	struct inode *tmp;

	if (inode1 == inode2) {
		down(&inode1->i_sem);
		return;
	}

	if (inode1 > inode2) {
		tmp = inode1;
		inode1 = inode2;
		inode2 = tmp;
	}

	down(&inode1->i_sem);
	down(&inode2->i_sem);
}

/*
 * Unlock 2 inodes.
 */
static void double_up(struct inode *inode1, struct inode *inode2)
{
	up(&inode1->i_sem);
	if (inode1 != inode2)
		up(&inode2->i_sem);
}

/*
 * Check if a dentry is still in its directory, once the directory is locked.
 */
static int check_parent(struct dentry *dir, struct dentry *dentry, int hashed)
{
	return dentry->d_parent == dir && (!hashed || !list_empty(&dentry->d_hash));
}

/*
 * Resolve a path and lock its directory.
 */
static struct dentry *lookup_lock_parent(int dirfd, const char *pathname, int follow_link, struct dentry **dir)
{
	struct dentry *dentry;
	int hashed;

	for (;;) {
		/* resolve path */
		dentry = lookup_dentry(dirfd, NULL, pathname, follow_link);
		if (IS_ERR(dentry))
			return dentry;

		/* lock directory */
		hashed = !list_empty(&dentry->d_hash);
		*dir = dget(dentry->d_parent);
		down(&(*dir)->d_inode->i_sem);

		/* directory unchanged */
		if (check_parent(*dir, dentry, hashed))
			return dentry;

		/* file was removed or renamed while we slept : retry */
		up(&(*dir)->d_inode->i_sem);
		dput(*dir);
		dput(dentry);
	}
}

/*
 * Unlock a directory.
 */
static void unlock_dir(struct dentry *dir)
{
	up(&dir->d_inode->i_sem);
	dput(dir);
}

/*
 * Check if a file can be created in a directory.
 */
static int may_create(struct inode *dir, struct dentry *dentry)
{
	/* file already exists */
	if (dentry->d_inode)
		return -EEXIST;

	/* directory removed */
	if (!dir->i_nlinks)
		return -ENOENT;

	/* read only filesystem */
	if (IS_RDONLY(dir))
		return -EROFS;

	/* check permissions */
	return permission(dir, MAY_WRITE | MAY_EXEC);
}

/*
 * Create a regular file.
 */
static int do_create(struct inode *dir, struct dentry *dentry, mode_t mode)
{
	int ret;

	ret = may_create(dir, dentry);
	if (ret)
		return ret;

	/* create not implemented */
	if (!dir->i_op || !dir->i_op->create)
		return -EACCES;

	return dir->i_op->create(dir, dentry, mode);
}

/*
 * Resolve and open a path name.
 */
struct dentry *open_namei(int dirfd, const char *pathname, int flags, mode_t mode)
{
	struct dentry *dentry, *dir;
	struct inode *inode;
	int acc_mode, ret;

	/* set mode (needed if new file is created) */
	mode &= S_IALLUGO & ~current->fs->umask;
	mode |= S_IFREG;

	/* resolve path */
	dentry = lookup_dentry(dirfd, NULL, pathname, 1);
	if (IS_ERR(dentry))
		return dentry;

	/* create file if needed */
	acc_mode = ACC_MODE(flags);
	if (flags & O_CREAT) {
		ret = -EEXIST;

		/* file doesn't exist : lock directory and check again */
		if (!dentry->d_inode) {
			dput(dentry);
			dentry = lookup_lock_parent(dirfd, pathname, 1, &dir);
			if (IS_ERR(dentry))
				return dentry;

			/* create file */
			ret = do_create(dir->d_inode, dentry, mode);
			if (!ret)
				acc_mode = 0;

			unlock_dir(dir);
		}

		/* file aready exists */
		if (ret == -EEXIST && !(flags & O_EXCL))
			ret = 0;
		if (ret)
			goto err;
	}

	/* no such entry */
	ret = -ENOENT;
	inode = dentry->d_inode;
	if (!inode)
		goto err;

	/* can't open a directory in write mode */
	ret = -EISDIR;
	if (S_ISDIR(inode->i_mode) && (flags & FMODE_WRITE))
		goto err;

	/* check permissions */
	ret = permission(inode, acc_mode);
	if (ret)
		goto err;

	/* O_DIRECTORY : fails if inode is not a directory */
	ret = -ENOTDIR;
	if ((flags & O_DIRECTORY) && !S_ISDIR(inode->i_mode))
		goto err;

	/* truncate file */
	if (flags & O_TRUNC) {
		/* check permissions */
		ret = permission(inode, MAY_WRITE);
		if (ret)
			goto err;

		ret = do_truncate(inode, 0);
		if (ret)
			goto err;
	}

	return dentry;
err:
	dput(dentry);
	return ERR_PTR(ret);
}

/*
 * Make dir system call.
 */
static int do_mkdir(int dirfd, const char *pathname, mode_t mode)
{
	struct dentry *dentry, *dir;
	int ret;

	/* resolve path and lock directory */
	dentry = lookup_lock_parent(dirfd, pathname, 1, &dir);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* check if directory can be created */
	ret = may_create(dir->d_inode, dentry);
	if (ret)
		goto out;

	/* mkdir not implemented */
	ret = -EPERM;
	if (!dir->d_inode->i_op || !dir->d_inode->i_op->mkdir)
		goto out;

	/* make directory */
	ret = dir->d_inode->i_op->mkdir(dir->d_inode, dentry, mode);
out:
	unlock_dir(dir);
	dput(dentry);
	return ret;
}

/*
 * Mkdir system call.
 */
long sys_mkdir(const char *filename, mode_t mode)
{
	char *kfilename;
	int ret;

	/* copy path from user space */
	kfilename = getname(filename);
	ret = PTR_ERR(kfilename);
	if (IS_ERR(kfilename))
		goto out;

	/* do mkdir */
	ret = do_mkdir(AT_FDCWD, kfilename, mode);
	putname(kfilename);
out:
	return ret;
}

/*
 * Mkdirat system call.
 */
long sys_mkdirat(int dirfd, const char *pathname, mode_t mode)
{
	char *kfilename;
	int ret;

	/* copy path from user space */
	kfilename = getname(pathname);
	ret = PTR_ERR(kfilename);
	if (IS_ERR(kfilename))
		goto out;

	/* do mkdir */
	ret = do_mkdir(dirfd, kfilename, mode);
	putname(kfilename);
out:
	return ret;
}

/*
 * Link system call (make a new name for a file = hard link).
 */
static int do_link(int olddirfd, const char *oldpath, int newdirfd, const char *newpath)
{
	struct dentry *old_dentry, *new_dentry, *dir;
	int ret;

	/* resolve old path */
	old_dentry = lookup_dentry(olddirfd, NULL, oldpath, 1);
	if (IS_ERR(old_dentry))
		return PTR_ERR(old_dentry);

	/* resolve new path and lock directory */
	new_dentry = lookup_lock_parent(newdirfd, newpath, 1, &dir);
	ret = PTR_ERR(new_dentry);
	if (IS_ERR(new_dentry))
		goto out_release_old;

	/* no such entry */
	ret = -ENOENT;
	if (!old_dentry->d_inode)
		goto out_release_new;

	/* check if link can be created */
	ret = may_create(dir->d_inode, new_dentry);
	if (ret)
		goto out_release_new;

	/* disallow links to another device */
	ret = -EXDEV;
	if (dir->d_inode->i_sb != old_dentry->d_inode->i_sb)
		goto out_release_new;

	/* link not implemented */
	ret = -EPERM;
	if (!dir->d_inode->i_op || !dir->d_inode->i_op->link)
		goto out_release_new;

	/* make link */
	ret = dir->d_inode->i_op->link(old_dentry->d_inode, dir->d_inode, new_dentry);
out_release_new:
	unlock_dir(dir);
	dput(new_dentry);
out_release_old:
	dput(old_dentry);
	return ret;
}

/*
 * Link system call (make a new name for a file = hard link).
 */
long sys_link(const char *oldpath, const char *newpath)
{
	char *koldpath, *knewpath;
	int ret;

	/* copy old path from user space */
	koldpath = getname(oldpath);
	ret = PTR_ERR(koldpath);
	if (IS_ERR(koldpath))
		goto out;

	/* copy new path from user space */
	knewpath = getname(newpath);
	ret = PTR_ERR(knewpath);
	if (IS_ERR(knewpath))
		goto out_put_oldpath;

	/* do link */
	ret = do_link(AT_FDCWD, koldpath, AT_FDCWD, knewpath);
	putname(knewpath);
out_put_oldpath:
	putname(koldpath);
out:
	return ret;
}

/*
 * Linkat system call.
 */
long sys_linkat(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, int flags)
{
	char *koldpath, *knewpath;
	int ret;

	UNUSED(flags);

	/* copy old path from user space */
	koldpath = getname(oldpath);
	ret = PTR_ERR(koldpath);
	if (IS_ERR(koldpath))
		goto out;

	/* copy new path from user space */
	knewpath = getname(newpath);
	ret = PTR_ERR(knewpath);
	if (IS_ERR(knewpath))
		goto out_put_oldpath;

	/* do link */
	ret = do_link(olddirfd, koldpath, newdirfd, knewpath);
	putname(knewpath);
out_put_oldpath:
	putname(koldpath);
out:
	return ret;
}

/*
 * Symbolic link system call.
 */
static int do_symlink(const char *target, int newdirfd, const char *linkpath)
{
	struct dentry *dentry, *dir;
	int ret;

	/* resolve path and lock directory */
	dentry = lookup_lock_parent(newdirfd, linkpath, 0, &dir);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* check if link can be created */
	ret = may_create(dir->d_inode, dentry);
	if (ret)
		goto out;

	/* symlink not implemented */
	ret = -EPERM;
	if (!dir->d_inode->i_op || !dir->d_inode->i_op->symlink)
		goto out;

	/* make symbolic link */
	ret = dir->d_inode->i_op->symlink(dir->d_inode, dentry, target);
out:
	unlock_dir(dir);
	dput(dentry);
	return ret;
}

/*
 * Create symbolic link system call.
 */
long sys_symlink(const char *target, const char *linkpath)
{
	char *ktarget, *klinkpath;
	int ret;

	/* copy target from user space */
	ktarget = getname(target);
	ret = PTR_ERR(ktarget);
	if (IS_ERR(ktarget))
		goto out;

	/* copy linkpath from user space */
	klinkpath = getname(linkpath);
	ret = PTR_ERR(klinkpath);
	if (IS_ERR(klinkpath))
		goto out_put_target;

	/* do symlink */
	ret = do_symlink(ktarget, AT_FDCWD, klinkpath);
	putname(klinkpath);
out_put_target:
	putname(ktarget);
out:
	return ret;
}

/*
 * Create symbolic link system call.
 */
long sys_symlinkat(const char *target, int newdirfd, const char *linkpath)
{
	char *ktarget, *klinkpath;
	int ret;

	/* copy target from user space */
	ktarget = getname(target);
	ret = PTR_ERR(ktarget);
	if (IS_ERR(ktarget))
		goto out;

	/* copy linkpath from user space */
	klinkpath = getname(linkpath);
	ret = PTR_ERR(klinkpath);
	if (IS_ERR(klinkpath))
		goto out_put_target;

	/* do symlink */
	ret = do_symlink(ktarget, newdirfd, klinkpath);
	putname(klinkpath);
out_put_target:
	putname(ktarget);
out:
	return ret;
}

/*
 * Rmdir system call (remove a directory).
 */
static int do_rmdir(int dirfd, const char *pathname)
{
	struct dentry *dentry, *parent;
	struct inode *dir, *inode;
	int hashed, ret;

	for (;;) {
		/* resolve path */
		dentry = lookup_dentry(dirfd, NULL, pathname, 0);
		if (IS_ERR(dentry))
			return PTR_ERR(dentry);

		/* no such entry */
		inode = dentry->d_inode;
		if (!inode) {
			dput(dentry);
			return -ENOENT;
		}

		/* lock parent directory, and directory to remove (nothing must be created in it) */
		hashed = !list_empty(&dentry->d_hash);
		parent = dget(dentry->d_parent);
		dir = parent->d_inode;
		inode->i_count++;
		double_down(dir, inode);

		/* directory unchanged */
		if (check_parent(parent, dentry, hashed))
			break;

		/* directory was removed or renamed while we slept : retry */
		double_up(dir, inode);
		iput(inode);
		dput(parent);
		dput(dentry);
	}

	/* read only filesystem */
	ret = -EROFS;
	if (IS_RDONLY(dir))
		goto out;

	/* check permissions */
	ret = permission(dir, MAY_WRITE | MAY_EXEC);
	if (ret)
		goto out;

	/* rmdir not implemented */
	ret = -EPERM;
	if (!dir->i_op || !dir->i_op->rmdir)
		goto out;

	/* shrink dcache */
	if (!list_empty(&dentry->d_subdirs))
		shrink_dcache_parent(dentry);

	/* remove directory */
	ret = dir->i_op->rmdir(dir, dentry);
out:
	double_up(dir, inode);
	iput(inode);
	dput(parent);
	dput(dentry);
	return ret;
}

/*
 * Rmdir system call.
 */
long sys_rmdir(const char *pathname)
{
	char *kpathname;
	int ret;

	/* copy path from user space */
	kpathname = getname(pathname);
	ret = PTR_ERR(kpathname);
	if (IS_ERR(kpathname))
		goto out;

	/* do rmdir */
	ret = do_rmdir(AT_FDCWD, kpathname);
	putname(kpathname);
out:
	return ret;
}

/*
 * Unlink system call (remove a file).
 */
static int do_unlink(int dirfd, const char *pathname)
{
	struct dentry *dentry, *dir;
	int ret;

	/* resolve path and lock directory */
	dentry = lookup_lock_parent(dirfd, pathname, 0, &dir);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* no such entry */
	ret = -ENOENT;
	if (!dentry->d_inode)
		goto out;

	/* read only filesystem */
	ret = -EROFS;
	if (IS_RDONLY(dir->d_inode))
		goto out;

	/* check permissions */
	ret = permission(dir->d_inode, MAY_WRITE | MAY_EXEC);
	if (ret)
		goto out;

	/* unlink not implemented */
	ret = -EPERM;
	if (!dir->d_inode->i_op || !dir->d_inode->i_op->unlink)
		goto out;

	/* unlink */
	ret = dir->d_inode->i_op->unlink(dir->d_inode, dentry);
out:
	unlock_dir(dir);
	dput(dentry);
	return ret;
}

/*
 * Unlink system call.
 */
long sys_unlink(const char *pathname)
{
	char *kpathname;
	int ret;

	/* copy path from user space */
	kpathname = getname(pathname);
	ret = PTR_ERR(kpathname);
	if (IS_ERR(kpathname))
		goto out;

	/* do rmdir */
	ret = do_unlink(AT_FDCWD, kpathname);
	putname(kpathname);
out:
	return ret;
}

/*
 * Unlink at system call.
 */
long sys_unlinkat(int dirfd, const char *pathname, int flags)
{
	char *kpathname;
	int ret;

	/* copy path from user space */
	kpathname = getname(pathname);
	if (IS_ERR(kpathname))
		return PTR_ERR(kpathname);

	if (flags & AT_REMOVEDIR)
		ret = do_rmdir(dirfd, kpathname);
	else
		ret = do_unlink(dirfd, kpathname);

	putname(kpathname);
	return ret;
}

/*
 * Read value of a symbolic link.
 */
static ssize_t do_readlink(int dirfd, const char *pathname, char *buf, size_t bufsize)
{
	struct dentry *dentry;
	struct inode *inode;
	int ret;

	/* resolve path */
	dentry = namei(dirfd, pathname, 0);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* get inode */
	inode = dentry->d_inode;

	/* readlink not implemented */
	ret = -EINVAL;
	if (!inode->i_op || !inode->i_op->readlink)
		goto out;

	/* check user buffer */
	ret = verify_area(VERIFY_WRITE, buf, bufsize);
	if (ret)
		goto out;

	/* read link */
	ret = inode->i_op->readlink(dentry, buf, bufsize);
out:
	dput(dentry);
	return ret;
}

/*
 * Read a symbolic link system call.
 */
ssize_t sys_readlink(const char *pathname, char *buf, size_t bufsize)
{
	char *kpathname;
	ssize_t ret;

	/* copy path from user space */
	kpathname = getname(pathname);
	ret = PTR_ERR(kpathname);
	if (IS_ERR(kpathname))
		goto out;

	/* do readlink */
	ret = do_readlink(AT_FDCWD, kpathname, buf, bufsize);
	putname(kpathname);
out:
	return ret;
}

/*
 * Read a symbolic link system call.
 */
ssize_t sys_readlinkat(int dirfd, const char *pathname, char *buf, size_t bufsize)
{
	char *kpathname;
	ssize_t ret;

	/* copy path from user space */
	kpathname = getname(pathname);
	ret = PTR_ERR(kpathname);
	if (IS_ERR(kpathname))
		goto out;

	/* do readlink */
	ret = do_readlink(dirfd, kpathname, buf, bufsize);
	putname(kpathname);
out:
	return ret;
}

/*
 * Check if a dentry is in a directory (or in one of its sub directories).
 */
static int is_subdir(struct dentry *dentry, struct dentry *dir)
{
	for (;;) {
		if (dentry == dir)
			return 1;
		if (dentry == dentry->d_parent)
			return 0;

		dentry = dentry->d_parent;
	}
}

/*
 * Rename a file.
 */
static int do_rename(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, unsigned int flags)
{
	struct dentry *old_dentry, *new_dentry, *old_parent, *new_parent;
	struct inode *old_dir, *new_dir;
	int old_hashed, new_hashed, ret;

	/* check flags */
	if (flags & ~RENAME_NOREPLACE)
		return -EINVAL;

repeat:
	/* resolve old path */
	old_dentry = lookup_dentry(olddirfd, NULL, oldpath, 0);
	if (IS_ERR(old_dentry))
		return PTR_ERR(old_dentry);

	/* resolve new path */
	old_hashed = !list_empty(&old_dentry->d_hash);
	new_dentry = lookup_dentry(newdirfd, NULL, newpath, 0);
	if (IS_ERR(new_dentry)) {
		dput(old_dentry);
		return PTR_ERR(new_dentry);
	}

	/* lock directories */
	new_hashed = !list_empty(&new_dentry->d_hash);
	old_parent = dget(old_dentry->d_parent);
	new_parent = dget(new_dentry->d_parent);
	old_dir = old_parent->d_inode;
	new_dir = new_parent->d_inode;
	double_down(old_dir, new_dir);

	/* files were removed or renamed while we slept : retry */
	if (!check_parent(old_parent, old_dentry, old_hashed) || !check_parent(new_parent, new_dentry, new_hashed)) {
		double_up(old_dir, new_dir);
		dput(new_parent);
		dput(old_parent);
		dput(new_dentry);
		dput(old_dentry);
		goto repeat;
	}

	/* no such entry */
	ret = -ENOENT;
	if (!old_dentry->d_inode || !new_dir->i_nlinks)
		goto out;

	/* check permissions */
	ret = permission(old_dir, MAY_WRITE | MAY_EXEC);
	if (ret)
		goto out;
	ret = permission(new_dir, MAY_WRITE | MAY_EXEC);
	if (ret)
		goto out;

	/* disallow moves to another device */
	ret = -EXDEV;
	if (new_dir->i_sb != old_dir->i_sb)
		goto out;

	/* read only filesystem */
	ret = -EROFS;
	if (IS_RDONLY(new_dir) || IS_RDONLY(old_dir))
		goto out;

	/* rename not implemented */
	ret = -EPERM;
	if (!old_dir->i_op || !old_dir->i_op->rename)
		goto out;

	/* no replace */
	ret = -EEXIST;
	if ((flags & RENAME_NOREPLACE) && new_dentry->d_inode)
		goto out;

	if (S_ISDIR(old_dentry->d_inode->i_mode)) {
		/* a directory can only replace a directory */
		ret = -ENOTDIR;
		if (new_dentry->d_inode && !S_ISDIR(new_dentry->d_inode->i_mode))
			goto out;

		/* a directory can't be moved into itself */
		ret = -EINVAL;
		if (old_dentry != new_dentry && is_subdir(new_dentry, old_dentry))
			goto out;
	} else {
		/* a file can't replace a directory */
		ret = -EISDIR;
		if (new_dentry->d_inode && S_ISDIR(new_dentry->d_inode->i_mode))
			goto out;
	}

	/* rename */
	ret = old_dir->i_op->rename(old_dir, old_dentry, new_dir, new_dentry);
out:
	double_up(old_dir, new_dir);
	dput(new_parent);
	dput(old_parent);
	dput(new_dentry);
	dput(old_dentry);
	return ret;
}

/*
 * Rename system call.
 */
long sys_rename(const char *oldpath, const char *newpath)
{
	char *koldpath, *knewpath;
	int ret;

	/* copy old path from user space */
	koldpath = getname(oldpath);
	ret = PTR_ERR(koldpath);
	if (IS_ERR(koldpath))
		goto out;

	/* copy new path from user space */
	knewpath = getname(newpath);
	ret = PTR_ERR(knewpath);
	if (IS_ERR(knewpath))
		goto out_put_oldpath;

	/* do rename */
	ret = do_rename(AT_FDCWD, koldpath, AT_FDCWD, knewpath, 0);
	putname(knewpath);
out_put_oldpath:
	putname(koldpath);
out:
	return ret;
}

/*
 * Rename at system call.
 */
long sys_renameat(int olddirfd, const char *oldpath, int newdirfd, const char *newpath)
{
	char *koldpath, *knewpath;
	int ret;

	/* copy old path from user space */
	koldpath = getname(oldpath);
	ret = PTR_ERR(koldpath);
	if (IS_ERR(koldpath))
		goto out;

	/* copy new path from user space */
	knewpath = getname(newpath);
	ret = PTR_ERR(knewpath);
	if (IS_ERR(knewpath))
		goto out_put_oldpath;

	/* do rename */
	ret = do_rename(olddirfd, koldpath, newdirfd, knewpath, 0);
	putname(knewpath);
out_put_oldpath:
	putname(koldpath);
out:
	return ret;
}

/*
 * Rename at system call.
 */
long sys_renameat2(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, unsigned int flags)
{
	char *koldpath, *knewpath;
	int ret;

	/* copy old path from user space */
	koldpath = getname(oldpath);
	ret = PTR_ERR(koldpath);
	if (IS_ERR(koldpath))
		goto out;

	/* copy new path from user space */
	knewpath = getname(newpath);
	ret = PTR_ERR(knewpath);
	if (IS_ERR(knewpath))
		goto out_put_oldpath;

	/* do rename */
	ret = do_rename(olddirfd, koldpath, newdirfd, knewpath, flags);
	putname(knewpath);
out_put_oldpath:
	putname(koldpath);
out:
	return ret;
}

/*
 * Mknod system call.
 */
struct dentry *do_mknod(int dirfd, const char *pathname, mode_t mode, dev_t dev)
{
	struct dentry *dentry, *dir;
	int ret;

	/* resolve path and lock directory */
	dentry = lookup_lock_parent(dirfd, pathname, 1, &dir);
	if (IS_ERR(dentry))
		return dentry;

	/* check if node can be created */
	ret = may_create(dir->d_inode, dentry);
	if (ret)
		goto out;

	/* mknod not implemented */
	ret = -EPERM;
	if (!dir->d_inode->i_op || !dir->d_inode->i_op->mknod)
		goto out;

	/* make node */
	ret = dir->d_inode->i_op->mknod(dir->d_inode, dentry, mode, dev);
out:
	unlock_dir(dir);
	if (ret) {
		dput(dentry);
		return ERR_PTR(ret);
	}

	return dentry;
}

/*
 * Mknod system call.
 */
long sys_mknod(const char *pathname, mode_t mode, dev_t dev)
{
	struct dentry *res;
	char *kpathname;

	/* copy path from user space */
	kpathname = getname(pathname);
	if (IS_ERR(kpathname))
		return PTR_ERR(kpathname);

	/* make node */
	res = do_mknod(AT_FDCWD, kpathname, mode, dev);
	putname(kpathname);
	if (IS_ERR(res))
		return PTR_ERR(res);

	dput(res);
	return 0;
}

/*
 * Get link contents into page cache.
 */
char *page_getlink(struct dentry *dentry, struct page **ppage)
{
	struct page *page;

	/* get and read page if needed */
	page = read_cache_page(dentry->d_inode, 0);
	if (IS_ERR(page))
		return (char *) page;

	*ppage = page;
	return kmap(page);
}

/*
 * Read a link.
 */
int vfs_readlink(char *buf, size_t bufsize, const char *link)
{
	size_t len;

	/* check link */
	if (IS_ERR(link))
		return PTR_ERR(link);

	/* limit size */
	len = strlen(link);
	if (len > bufsize)
		len = bufsize;

	/* copy to output buffer */
	memcpy(buf, link, len);

	return len;
}

/*
 * Read a symbolic link.
 */
ssize_t page_readlink(struct dentry *dentry, char *buf, size_t bufsize)
{
	struct page *page = NULL;
	char *s;
	int ret;

	/* read into page cache */
	s = page_getlink(dentry, &page);
	if (IS_ERR(s))
		return PTR_ERR(s);

	/* parse link */
	ret = vfs_readlink(buf, bufsize, s);

	/* release page */
	if (page) {
		kunmap(page);
		__free_page(page);
	}

	return ret;
}

/*
 * Resolve a symbolic link.
 */
struct dentry *page_follow_link(struct dentry *dentry, struct dentry *base)
{
	struct page *page = NULL;
	struct dentry *res;
	char *s;

	/* read into page cache */
	s = page_getlink(dentry, &page);
	if (IS_ERR(s)) {
		dput(base);
		return (struct dentry *) s;
	}

	/* resolve target */
	res = lookup_dentry(AT_FDCWD, base, s, 1);

	/* release page */
	if (page) {
		kunmap(page);
		__free_page(page);
	}

	return res;
}
