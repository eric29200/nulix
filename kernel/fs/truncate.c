#include <fs/fs.h>
#include <proc/sched.h>
#include <stderr.h>
#include <mm/mm.h>
#include <mm/highmem.h>
#include <string.h>
#include <fcntl.h>

/*
 * Clear the end of the last block of a file, or old data would come back if file grows again.
 */
static void clear_last_block(struct inode *inode, off_t length)
{
	size_t blocksize, from, to;
	struct page *page;
	int ret;

	/* nothing to clear */
	if (length >= inode->i_size || !inode->i_op || !inode->i_op->bmap || !inode->i_op->prepare_write)
		return;

	/* block aligned or hole */
	blocksize = inode->i_sb->s_blocksize;
	if (!(length & (blocksize - 1)) || !inode->i_op->bmap(inode, length >> inode->i_sb->s_blocksize_bits))
		return;

	/* read last page */
	page = read_cache_page(inode, length);
	if (IS_ERR(page))
		return;

	/* clear end of block and write it */
	from = length & ~PAGE_MASK;
	to = ALIGN_UP(from, blocksize);
	lock_page(page);
	ret = inode->i_op->prepare_write(inode, page, from, to);
	if (!ret) {
		memset(kmap(page) + from, 0, to - from);
		kunmap(page);
		inode->i_op->commit_write(inode, page, from, to);
		wait_on_page(page);
	}

	__free_page(page);
}

/*
 * Truncate system call.
 */
int do_truncate(struct inode *inode, off_t length)
{
	/* can't truncate a directory */
	if (S_ISDIR(inode->i_mode))
		return -EISDIR;

	/* check length */
	if (length < 0)
		return -EINVAL;
	if (length > MAX_FILE_SIZE)
		return -EFBIG;

	/* no write during truncate */
	down(&inode->i_sem);

	/* clear end of last block */
	clear_last_block(inode, length);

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
long sys_truncate64(const char *pathname, off_t length)
{
	struct dentry *dentry;
	int ret;

	/* resolve path */
	dentry = user_namei(AT_FDCWD, pathname, 1);
	if (IS_ERR(dentry))
		return PTR_ERR(dentry);

	/* check permissions */
	ret = permission(dentry->d_inode, MAY_WRITE);
	if (ret)
		goto out;

	/* truncate */
	ret = do_truncate(dentry->d_inode, length);
out:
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
long sys_ftruncate64(int fd, off_t length)
{
	return do_ftruncate(fd, length);
}
