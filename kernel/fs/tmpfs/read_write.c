#include <fs/tmp_fs.h>
#include <mm/highmem.h>
#include <fcntl.h>
#include <stdio.h>
#include <stderr.h>

/*
 * Read a file.
 */
int tmpfs_file_read(struct file *filp, char *buf, size_t count, off_t *ppos)
{
	size_t page_offset, offset, nr_chars, left;
	struct list_head *pos;
	struct page *page;
	void *kaddr;

	/* check inode */
	if (!filp->f_dentry || !filp->f_dentry->d_inode)
		return -ENOENT;

	/* end of file */
	if (*ppos >= filp->f_dentry->d_inode->i_size)
		return 0;

	/* adjust size */
	if (*ppos + count > filp->f_dentry->d_inode->i_size)
		count = filp->f_dentry->d_inode->i_size - *ppos;

	if (count <= 0)
		return 0;

	/* walk through all pages */
	page_offset = 0;
	left = count;
	list_for_each(pos, &filp->f_dentry->d_inode->u.tmp_i.i_pages) {
		page = list_entry(pos, struct page, list);
		if (page_offset + PAGE_SIZE < *ppos) {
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
		memcpy(buf, kaddr + offset, nr_chars);
		kunmap(page);

		/* update sizes */
		*ppos += nr_chars;
		buf += nr_chars;
		left -= nr_chars;
		page_offset += PAGE_SIZE;

		/* end of read */
		if (left <= 0)
			break;
	}

	return count - left;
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
	struct page *page;
	void *kaddr;

	/* check inode */
	if (!filp->f_dentry || !filp->f_dentry->d_inode)
		return -ENOENT;

	/* handle append flag */
	if (filp->f_flags & O_APPEND)
		*ppos = filp->f_dentry->d_inode->i_size;

	/* grow inode size */
	tmpfs_inode_grow_size(filp->f_dentry->d_inode, *ppos + count);

	/* walk through all pages */
	page_offset = 0;
	left = count;
	list_for_each(pos, &filp->f_dentry->d_inode->u.tmp_i.i_pages) {
		page = list_entry(pos, struct page, list);
		if (page_offset + PAGE_SIZE < *ppos) {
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
		memcpy(kaddr + offset, buf, nr_chars);
		kunmap(page);

		/* update sizes */
		*ppos += nr_chars;
		buf += nr_chars;
		left -= nr_chars;
		page_offset += PAGE_SIZE;

		/* end of write */
		if (left <= 0)
			break;
	}

	/* update mmap pages */
	tmpfs_update_page_cache(filp->f_dentry->d_inode);

	return count - left;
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
