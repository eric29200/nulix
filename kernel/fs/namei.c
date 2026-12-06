#include <fs/fs.h>
#include <proc/sched.h>
#include <mm/mm.h>
#include <mm/highmem.h>
#include <x86/uaccess.h>
#include <stdio.h>
#include <stderr.h>
#include <fcntl.h>
#include <string.h>

#define ACC_MODE(x) ("\000\004\002\006"[(x)&O_ACCMODE])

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
		res = inode->i_op->follow_link(dentry, base);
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

	/* check cache first */
	res = d_lookup(parent, name);
	if (res) {
		/* revalidate dentry */
		if (res->d_op && res->d_op->d_revalidate)
			res->d_op->d_revalidate(res);
		return res;
	}

	/* allocate a new dentry */
	dentry = d_alloc(parent, name);
	if (!dentry)
		return ERR_PTR(-ENOMEM);

	/* lookup */
	res = dir->i_op->lookup(dir, dentry);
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
 * Resolve and open a path name.
 */
struct dentry *open_namei(int dirfd, const char *pathname, int flags, mode_t mode)
{
	struct inode *dir, *inode;
	struct dentry *dentry;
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
		dir = dentry->d_parent->d_inode;

		if (dentry->d_inode) {
			ret = 0;
			if (flags & O_EXCL)
				ret = -EEXIST;
		} else if (IS_RDONLY(dir)) {
			ret = -EROFS;
		} else if (!dir->i_op || !dir->i_op->create) {
			ret = -EACCES;
		} else {
			ret = permission(dir, MAY_WRITE | MAY_EXEC);
			if (ret == 0) {
				ret = dir->i_op->create(dir, dentry, mode);
				acc_mode = 0;
			}
		}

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
	struct dentry *dentry;
	struct inode *dir;
	int ret;

	/* resolve path */
	dentry = lookup_dentry(dirfd, NULL, pathname, 1);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* get directory */
	dir = dentry->d_parent->d_inode;

	/* already exists */
	ret = -EEXIST;
	if (dentry->d_inode)
		goto out;

	/* read only filesystem */
	ret = -EROFS;
	if (IS_RDONLY(dir))
		goto out;

	/* check permissions */
	ret = permission(dir, MAY_WRITE | MAY_EXEC);
	if (ret)
		goto out;

	/* mkdir not implemented */
	ret = -EPERM;
	if (!dir->i_op || !dir->i_op->mkdir)
		goto out;

	/* make directory */
	ret = dir->i_op->mkdir(dir, dentry, mode);
out:
	dput(dentry);
	return ret;
}

/*
 * Mkdir system call.
 */
int sys_mkdir(const char *filename, mode_t mode)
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
int sys_mkdirat(int dirfd, const char *pathname, mode_t mode)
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
	struct dentry *old_dentry, *new_dentry;
	struct inode *dir, *inode;
	int ret;

	/* resolve old path */
	old_dentry = lookup_dentry(olddirfd, NULL, oldpath, 1);
	if (IS_ERR(old_dentry))
		return PTR_ERR(old_dentry);

	/* resolve new path */
	new_dentry = lookup_dentry(newdirfd, NULL, newpath, 1);
	ret = PTR_ERR(new_dentry);
	if (IS_ERR(new_dentry))
		goto out_release_old;

	/* get directory */
	dir = new_dentry->d_parent->d_inode;

	/* no such entry */
	ret = -ENOENT;
	inode = old_dentry->d_inode;
	if (!inode)
		goto out_release_new;

	/* newpath already exists */
	ret = -EEXIST;
	if (new_dentry->d_inode)
		goto out_release_new;

	/* read only filesystem */
	ret = -EROFS;
	if (IS_RDONLY(dir))
		goto out_release_new;

	/* check permissions */
	ret = permission(dir, MAY_WRITE | MAY_EXEC);
	if (ret)
		goto out_release_new;

	/* link not implemented */
	ret = -EPERM;
	if (!dir->i_op || !dir->i_op->link)
		goto out_release_new;

	/* make link */
	ret = dir->i_op->link(inode, dir, new_dentry);
out_release_new:
	dput(new_dentry);
out_release_old:
	dput(old_dentry);
	return ret;
}

/*
 * Link system call (make a new name for a file = hard link).
 */
int sys_link(const char *oldpath, const char *newpath)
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
int sys_linkat(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, int flags)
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
	struct dentry *dentry;
	struct inode *dir;
	int ret;

	/* resolve path */
	dentry = lookup_dentry(newdirfd, NULL, linkpath, 0);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* get directory */
	dir = dentry->d_parent->d_inode;

	/* linkpath already exists */
	ret = -EEXIST;
	if (dentry->d_inode)
		goto out;

	/* read only filesystem */
	ret = -EROFS;
	if (IS_RDONLY(dir))
		goto out;

	/* check permissions */
	ret = permission(dir, MAY_WRITE | MAY_EXEC);
	if (ret)
		goto out;

	/* symlink not implemented */
	ret = -EPERM;
	if (!dir->i_op || !dir->i_op->symlink)
		goto out;

	/* make symbolic link */
	ret = dir->i_op->symlink(dir, dentry, target);
out:
	dput(dentry);
	return ret;
}

/*
 * Create symbolic link system call.
 */
int sys_symlink(const char *target, const char *linkpath)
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
	if (IS_ERR(linkpath))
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
int sys_symlinkat(const char *target, int newdirfd, const char *linkpath)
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
	if (IS_ERR(linkpath))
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
	struct dentry *dentry;
	struct inode *dir;
	int ret;

	/* resolve path */
	dentry = lookup_dentry(dirfd, NULL, pathname, 0);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* get directory */
	dir = dentry->d_parent->d_inode;

	/* no such entry */
	ret = -ENOENT;
	if (!dentry->d_inode)
		goto out;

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
	if (dentry->d_count != 2)
		shrink_dcache_parent(dentry);

	if (dentry->d_count == 2)
		d_drop(dentry);

	/* remove directory */
	ret = dir->i_op->rmdir(dir, dentry);
out:
	dput(dentry);
	return ret;
}

/*
 * Rmdir system call.
 */
int sys_rmdir(const char *pathname)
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
	struct dentry *dentry;
	struct inode *dir;
	int ret;

	/* resolve path */
	dentry = lookup_dentry(dirfd, NULL, pathname, 0);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* get directory */
	dir = dentry->d_parent->d_inode;

	/* no such entry */
	ret = -ENOENT;
	if (!dentry->d_inode)
		goto out;

	/* read only filesystem */
	ret = -EROFS;
	if (IS_RDONLY(dir))
		goto out;

	/* check permissions */
	ret = permission(dir, MAY_WRITE | MAY_EXEC);
	if (ret)
		goto out;

	/* unlink not implemented */
	ret = -EPERM;
	if (!dir->i_op || !dir->i_op->unlink)
		goto out;

	/* unlink */
	ret = dir->i_op->unlink(dir, dentry);
out:
	dput(dentry);
	return ret;
}

/*
 * Unlink system call.
 */
int sys_unlink(const char *pathname)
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
int sys_unlinkat(int dirfd, const char *pathname, int flags)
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
 * Rename a file.
 */
static int do_rename(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, unsigned int flags)
{
	struct dentry * old_dentry, *new_dentry;
	struct inode *old_dir, *new_dir;
	int ret;

	/* resolve old path */
	old_dentry = lookup_dentry(olddirfd, NULL, oldpath, 0);
	if (IS_ERR(old_dentry))
		return PTR_ERR(old_dentry);

	/* resolve new path */
	new_dentry = lookup_dentry(newdirfd, NULL, newpath, 0);
	ret = PTR_ERR(new_dentry);
	if (IS_ERR(new_dentry))
		goto out_release_old;

	/* get directories */
	new_dir = new_dentry->d_parent->d_inode;
	old_dir = old_dentry->d_parent->d_inode;

	/* no such entry */
	ret = -ENOENT;
	if (!old_dentry->d_inode)
		goto out_release_new;

	/* check permissions */
	ret = permission(old_dir, MAY_WRITE | MAY_EXEC);
	if (ret)
		goto out_release_new;
	ret = permission(new_dir, MAY_WRITE | MAY_EXEC);
	if (ret)
		goto out_release_new;

	/* disallow moves to another device */
	ret = -EXDEV;
	if (new_dir->i_sb != old_dir->i_sb)
		goto out_release_new;

	/* read only filesystem */
	ret = -EROFS;
	if (IS_RDONLY(new_dir) || IS_RDONLY(old_dir))
		goto out_release_new;

	/* rename not implemented */
	ret = -EPERM;
	if (!old_dir->i_op || !old_dir->i_op->rename)
		goto out_release_new;

	/* no replace */
	ret = -EEXIST;
	if ((flags & RENAME_NOREPLACE) && new_dentry->d_inode && S_ISDIR(new_dentry->d_inode->i_mode))
		goto out_release_new;

	/* rename */
	ret = old_dir->i_op->rename(old_dir, old_dentry, new_dir, new_dentry);
out_release_new:
	dput(new_dentry);
out_release_old:
	dput(old_dentry);
	return ret;
}

/*
 * Rename system call.
 */
int sys_rename(const char *oldpath, const char *newpath)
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
int sys_renameat(int olddirfd, const char *oldpath, int newdirfd, const char *newpath)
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
int sys_renameat2(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, unsigned int flags)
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
	struct dentry *dentry;
	struct inode *dir;
	int ret;

	/* resolve path */
	dentry = lookup_dentry(dirfd, NULL, pathname, 1);
	if (IS_ERR(dentry))
		return dentry;

	/* get directory */
	dir = dentry->d_parent->d_inode;

	/* already exists */
	ret = -EEXIST;
	if (dentry->d_inode)
		goto err;

	/* read only filesystem */
	ret = -EROFS;
	if (IS_RDONLY(dir))
		goto err;

	/* check permissions */
	ret = permission(dir, MAY_WRITE | MAY_EXEC);
	if (ret)
		goto err;

	/* mknod not implemented */
	ret = -EPERM;
	if (!dir->i_op || !dir->i_op->mknod)
		goto err;

	/* make node */
	ret = dir->i_op->mknod(dir, dentry, mode, dev);
	if (ret)
		goto err;

	return dget(dentry);
err:
	dput(dentry);
	return ERR_PTR(ret);
}

/*
 * Mknod system call.
 */
int sys_mknod(const char *pathname, mode_t mode, dev_t dev)
{
	struct dentry *res;
	char *kpathname;

	/* copy path from user space */
	kpathname = getname(pathname);
	if (IS_ERR(kpathname))
		return PTR_ERR(kpathname);

	/* make node */
	res = do_mknod(AT_FDCWD, pathname, mode, dev);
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

	/* wait on page */
	wait_on_page(page);
	if (!PageUptodate(page)) {
		__free_page(page);
		return ERR_PTR(-EIO);
	}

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

	/* resolve target */
	res = lookup_dentry(AT_FDCWD, base, s, 1);

	/* release page */
	if (page) {
		kunmap(page);
		__free_page(page);
	}

	return res;
}
