#include <fs/tmp_fs.h>
#include <mm/highmem.h>
#include <asm/uaccess.h>
#include <fcntl.h>
#include <stdio.h>
#include <stderr.h>

/*
 * Read a file (inode must be locked).
 */
int tmpfs_file_read_locked(struct file *filp, char *buf, size_t count, off_t *ppos)
{
	struct inode *inode = filp->f_dentry->d_inode;
	size_t page_offset, offset, nr_chars, left;
	static const char zero[256] = { 0 };
	struct list_head *pos;
	struct page *page;
	int err = 0;
	void *kaddr;

	/* adjust size */
	if (*ppos >= inode->i_size)
		count = 0;
	if (*ppos + count > inode->i_size)
		count = inode->i_size - *ppos;

	/* walk through all pages */
	page_offset = 0;
	left = count;
	list_for_each(pos, &inode->u.tmp_i.i_pages) {
		/* end of read */
		if (!left)
			break;

		page = list_entry(pos, struct page, list);
		if ((off_t) (page_offset + PAGE_SIZE) <= *ppos) {
			page_offset += PAGE_SIZE;
			continue;
		}

		/* compute offset in page and number of characters to read */
		offset = *ppos - page_offset;
		nr_chars = PAGE_SIZE - offset;
		if (nr_chars > left)
			nr_chars = left;

		/* copy data */
		kaddr = kmap(page);
		err = __copy_user(buf, kaddr + offset, nr_chars) ? -EFAULT : 0;
		kunmap(page);
		if (err)
			break;

		/* update sizes */
		*ppos += nr_chars;
		buf += nr_chars;
		left -= nr_chars;
		page_offset += PAGE_SIZE;
	}

	/* file was extended without data : missing pages are filled with zeros */
	while (left && !err) {
		nr_chars = left > sizeof(zero) ? sizeof(zero) : left;
		err = __copy_user(buf, zero, nr_chars) ? -EFAULT : 0;
		if (err)
			break;

		/* update sizes */
		*ppos += nr_chars;
		buf += nr_chars;
		left -= nr_chars;
	}

	return count - left ? (int) (count - left) : err;
}

/*
 * Read a file.
 */
int tmpfs_file_read(struct file *filp, char *buf, size_t count, off_t *ppos)
{
	struct inode *inode;
	int ret;

	/* check inode */
	if (!filp->f_dentry || !filp->f_dentry->d_inode)
		return -ENOENT;

	/* pages must no be truncated while we copy data */
	inode = filp->f_dentry->d_inode;
	down(&inode->i_sem);
	ret = tmpfs_file_read_locked(filp, buf, count, ppos);
	up(&inode->i_sem);

	return ret;
}

/*
 * File modified : cached pages (used by mmap) must be read again.
 */
void tmpfs_update_page_cache(struct inode *inode)
{
	struct list_head *pos;

	list_for_each(pos, &inode->i_pages)
		ClearPageUptodate(list_entry(pos, struct page, list));
}

/*
 * Write to a file.
 */
int tmpfs_file_write(struct file *filp, const char *buf, size_t count, off_t *ppos)
{
	size_t page_offset, left, offset, nr_chars;
	struct list_head *pos;
	struct inode *inode;
	struct page *page;
	void *kaddr;
	int err;

	/* check inode */
	if (!filp->f_dentry || !filp->f_dentry->d_inode)
		return -ENOENT;

	/* only one writer at a time */
	inode = filp->f_dentry->d_inode;
	down(&inode->i_sem);

	/* handle append flag */
	if (filp->f_flags & O_APPEND)
		*ppos = inode->i_size;

	/* grow inode size */
	left = count;
	err = tmpfs_inode_grow_size(inode, *ppos + count);
	if (err)
		goto out;

	/* walk through all pages */
	page_offset = 0;
	list_for_each(pos, &inode->u.tmp_i.i_pages) {
		/* end of write */
		if (!left)
			break;

		page = list_entry(pos, struct page, list);
		if ((off_t) (page_offset + PAGE_SIZE) <= *ppos) {
			page_offset += PAGE_SIZE;
			continue;
		}

		/* compute offset in page and number of characters to write */
		offset = *ppos - page_offset;
		nr_chars = PAGE_SIZE - offset;
		if (nr_chars > left)
			nr_chars = left;

		/* copy data */
		kaddr = kmap(page);
		err = __copy_user(kaddr + offset, buf, nr_chars) ? -EFAULT : 0;
		kunmap(page);
		if (err)
			break;

		/* update sizes */
		*ppos += nr_chars;
		buf += nr_chars;
		left -= nr_chars;
		page_offset += PAGE_SIZE;
	}

	/* update mmap pages */
	tmpfs_update_page_cache(inode);
out:
	up(&inode->i_sem);
	return count - left ? (int) (count - left) : err;
}

/*
 * Read a page.
 */
int tmpfs_readpage(struct inode *inode, struct page *page)
{
	struct page *inode_page;
	struct list_head *pos;
	off_t offset = 0;

	list_for_each(pos, &inode->u.tmp_i.i_pages) {
		/* skip pages until offset */
		inode_page = list_entry(pos, struct page, list);
		if (offset != page->offset) {
			offset += PAGE_SIZE;
			continue;
		}

		/* copy data */
		copy_user_highpage(page, inode_page);
		break;
	}

	/* set page up to date */
	SetPageUptodate(page);
	unlock_page(page);

	return 0;
}
