#include <mm/mmap.h>
#include <mm/paging.h>
#include <mm/highmem.h>
#include <mm/swap.h>
#include <drivers/block/blk_dev.h>
#include <proc/sched.h>
#include <x86/uaccess.h>
#include <fcntl.h>
#include <stderr.h>
#include <stdio.h>

#define MAX_RW_AHEAD_PAGES		32

/*
 * Get a page from cache or create it.
 */
static struct page *grab_cache_page(struct inode *inode, off_t offset)
{
	struct page *page, *new_page;

	/* try to get page from cache */
	page = find_page(inode, offset);
	if (page)
		return page;

	/* get a new page */
	new_page = __get_free_page(GFP_HIGHUSER);
	if (!new_page)
		return NULL;

	/* page may haven been added by another task while we slept */
	page = find_page(inode, offset);
	if (page) {
		__free_page(new_page);
		return page;
	}

	/* add it to cache */
	add_to_page_cache(new_page, inode, offset);

	return new_page;
}

/*
 * Make a cached page up to date.
 */
static int read_page(struct inode *inode, struct page *page)
{
	int ret;

	/* already up to date */
	if (PageUptodate(page))
		return 0;

	/* lock page */
	lock_page(page);

	/* page was read by another task while we slept */
	if (PageUptodate(page)) {
		unlock_page(page);
		return 0;
	}

	/* page was truncate while we slept : caller must search it again */
	if (page->inode != inode) {
		unlock_page(page);
		return -EAGAIN;
	}

	/* read page */
	ret = inode->i_op->readpage(inode, page);
	if (ret)
		return ret;

	/* wait for the end of i/o */
	wait_on_page(page);

	return PageUptodate(page) ? 0 : -EIO;
}

/*
 * Handle a page fault = read page from file.
 */
static struct page *filemap_nopage(struct vm_area *vma, unsigned long address)
{
	struct inode *inode = vma->vm_file->f_dentry->d_inode;
	unsigned long offset;
	struct page *page;
	int ret;

	/* page align address */
	address = PAGE_ALIGN_DOWN(address);

	/* compute offset */
	offset = address - vma->vm_start + vma->vm_offset;

	for (;;) {
		/* check offset (file can be truncated while we sleep) */
		if (offset >= inode->i_size)
			return NULL;

		/* get page */
		page = grab_cache_page(inode, offset);
		if (!page)
			return NULL;

		/* read page */
		ret = read_page(inode, page);
		if (!ret && offset < inode->i_size)
			return page;

		__free_page(page);
		if (ret && ret != -EAGAIN)
			return NULL;
	}
}

/*
 * Write a page.
 */
static int filemap_writepage(struct inode *inode, struct page *page)
{
	size_t len = PAGE_SIZE;
	int ret;

	/* lock page */
	lock_page(page);

	/* page was truncated while we slept */
	if (page->inode != inode) {
		unlock_page(page);
		return 0;
	}

	/* don't write (and don't allocate blocks) after the end of file */
	if (page->offset >= inode->i_size) {
		unlock_page(page);
		return 0;
	}
	if (page->offset + PAGE_SIZE > inode->i_size)
		len = inode->i_size - page->offset;

	/* prepare write */
	ret = inode->i_op->prepare_write(inode, page, 0, len);
	if (ret)
		return ret;

	/* commit write */
	return inode->i_op->commit_write(inode, page, 0, len);
}

/*
 * Synchronize a memory region.
 */
static int filemap_sync_pte(pte_t *pte, struct vm_area *vma, unsigned long address, uint32_t flags)
{
	struct page *page;
	int ret;

	UNUSED(flags);

	if (pte_none(*pte))
		return 0;

	if (!pte_present(*pte)) {
		swap_free(*pte);
		return 0;
	}

	if (!pte_dirty(*pte))
		return 0;

	/* make pte clean */
	*pte = pte_mkclean(*pte);
	flush_tlb_page(vma->vm_mm->pgd, address);

	/* write page */
	page = pte_page(*pte);
	get_page(page);
	ret = filemap_writepage(vma->vm_file->f_dentry->d_inode, page);
	__free_page(page);

	return ret;
}

/*
 * Synchronize a memory region.
 */
static int filemap_sync_pte_range(pmd_t *pmd, unsigned long address, size_t size, struct vm_area *vma, unsigned long offset, uint32_t flags)
{
	unsigned long end;
	int ret = 0;
	pte_t *pte;

	if (pmd_none(*pmd))
		return 0;

	pte = pte_offset(pmd, address);
	offset += address & PMD_MASK;
	address &= ~PMD_MASK;
	end = address + size;
	if (end > PMD_SIZE)
		end = PMD_SIZE;

	do {
		ret |= filemap_sync_pte(pte, vma, address + offset, flags);
		address += PAGE_SIZE;
		pte++;
	} while (address < end);

	return ret;
}

/*
 * Synchronize a memory region.
 */
static int filemap_sync_pmd_range(pgd_t *pgd, unsigned long address, size_t size, struct vm_area *vma, uint32_t flags)
{
	unsigned long offset, end;
	int ret = 0;
	pmd_t *pmd;

	pmd = pmd_offset(pgd);
	offset = address & PGDIR_MASK;
	address &= ~PGDIR_MASK;
	end = address + size;
	if (end > PGDIR_SIZE)
		end = PGDIR_SIZE;

	do {
		ret |= filemap_sync_pte_range(pmd, address, end - address, vma, offset, flags);
		address = (address + PMD_SIZE) & PMD_MASK;
		pmd++;
	} while (address < end);

	return ret;
}

/*
 * Synchronize a memory region.
 */
static int filemap_sync(struct vm_area *vma, unsigned long address, size_t size, uint32_t flags)
{
	unsigned long end = address + size;
	int ret = 0;
	pgd_t *dir;

	dir = pgd_offset(vma->vm_mm->pgd, address);
	while (address < end) {
		ret |= filemap_sync_pmd_range(dir, address, end - address, vma, flags);
		address = (address + PGDIR_SIZE) & PGDIR_MASK;
		dir++;
	}

	flush_tlb(vma->vm_mm->pgd);

	return ret;
}

/*
 * Unmap a memory region.
 */
static void filemap_unmap(struct vm_area *vma, unsigned long start, size_t len)
{
	filemap_sync(vma, start, len, MS_ASYNC);
}

/*
 * Swap out a page.
 */
static int filemap_swapout(struct vm_area *vma, struct page *page)
{
	struct file *filp = vma->vm_file;
	int ret;

	/* memory region can be unmapped while we sleep : keep a reference on file */
	filp->f_count++;
	ret = filemap_writepage(filp->f_dentry->d_inode, page);
	fput(filp);

	return ret;
}

/*
 * Private file mapping operations.
 */
static struct vm_operations file_shared_mmap = {
	.unmap		= filemap_unmap,
	.nopage		= filemap_nopage,
	.swapout	= filemap_swapout,
};

/*
 * Shared file mapping operations.
 */
static struct vm_operations file_private_mmap = {
	.nopage		= filemap_nopage,
};

/*
 * Generic mmap file.
 */
int generic_file_mmap(struct file *filp, struct vm_area *vma)
{
	struct inode *inode = filp->f_dentry->d_inode;
	struct vm_operations *ops;

	/* choose operations */
	if ((vma->vm_flags & VM_SHARED) && (vma->vm_flags & VM_WRITE)) {
		ops = &file_shared_mmap;

		/* inode must implement write */
		if (!inode->i_op || !inode->i_op->prepare_write || !inode->i_op->commit_write)
			return -EINVAL;

		/* offset must be page aligned */
		if (vma->vm_offset & (PAGE_SIZE - 1))
			return -EINVAL;
	} else {
		ops = &file_private_mmap;

		/* offset must be block aligned */
		if (vma->vm_offset & (inode->i_sb->s_blocksize - 1))
			return -EINVAL;
	}

	/* inode must be a regular file */
	if (!inode->i_sb || !S_ISREG(inode->i_mode))
		return -EACCES;

	/* inode must implement readpage */
	if (!inode->i_op || !inode->i_op->readpage)
		return -ENOEXEC;

	/* update inode */
	update_atime(inode);

	/* set memory region */
	vma->vm_ops = ops;

	return 0;
}

/*
 * Read ahead some pages = start reading pages, without waiting for the end of i/o.
 */
static void generic_file_readahead(struct inode *inode, off_t page_offset, size_t max_pages)
{
	struct page *page;
	size_t i;
	int ret;

	/* limit max pages */
	if (max_pages > MAX_RW_AHEAD_PAGES)
		max_pages = MAX_RW_AHEAD_PAGES;

	/* read */
	for (i = 0; i < max_pages; i++, page_offset += PAGE_SIZE) {
		/* get page */
		page = grab_cache_page(inode, page_offset);
		if (!page)
			break;

		/* page up to date or i/o already in progress */
		ret = 0;
		if (PageUptodate(page) || !trylock_page(page))
			goto next;

		/* read page */
		ret = inode->i_op->readpage(inode, page);
next:
		__free_page(page);
		if (ret)
			break;
	}
}

/*
 * Generic file read.
 */
int generic_file_read(struct file *filp, char *buf, size_t count, off_t *ppos)
{
	off_t offset, page_offset, pos = *ppos;
	int read = 0, ret = 0;
	struct inode *inode;
	struct page *page;
	char *kaddr;
	size_t nr;

	/* check inode */
	if (!filp->f_dentry || !filp->f_dentry->d_inode)
		return -ENOENT;

	/* get inode */
	inode = filp->f_dentry->d_inode;

	/* read with a local position : file can be shared and we sleep */
	while (count) {
		/* fix number of characters to read (file can be truncated while we sleep) */
		if (pos >= inode->i_size)
			break;
		if (pos + count > inode->i_size)
			count = inode->i_size - pos;

		/* compute offset in page */
		page_offset = pos & PAGE_MASK;
		offset = pos & ~PAGE_MASK;
		nr = PAGE_SIZE - offset;
		if (nr > count)
			nr = count;

		/* try to find page in cache, otherwise read ahead some pages */
		page = find_page(inode, page_offset);
		if (!page) {
			generic_file_readahead(inode, page_offset, ((pos + count) >> PAGE_SHIFT) - (pos >> PAGE_SHIFT) + 1);

			/* get page */
			page = grab_cache_page(inode, page_offset);
			if (!page) {
				ret = -ENOMEM;
				break;
			}
		}

		/* wait for the page and read it if needed */
		ret = read_page(inode, page);
		if (ret) {
			__free_page(page);
			if (ret != -EAGAIN)
				break;

			/* page was truncated : retry */
			ret = 0;
			continue;
		}

		/* copy to user buffer */
		kaddr = kmap(page);
		if (__copy_user(buf, kaddr + offset, nr))
			ret  = -EFAULT;
		kunmap(page);

		/* release page */
		__free_page(page);

		/* handle error */
		if (ret)
			break;

		/* update sizes */
		buf += nr;
		pos += nr;
		read += nr;
		count -= nr;
	}

	/* update file position */
	*ppos = pos;

	/* update inode */
	update_atime(inode);

	return read ? read : ret;
}

/*
 * Generic file write.
 */
int generic_file_write(struct file *filp, const char *buf, size_t count, off_t *ppos)
{
	struct page *page, *pages_list[MAX_RW_AHEAD_PAGES];
	int written = 0, ret = 0;
	size_t pages_count = 0;
	struct inode *inode;
	char *kaddr, *kbuf;
	off_t offset, pos;
	size_t nr;

	/* check inode */
	if (!filp->f_dentry || !filp->f_dentry->d_inode)
		return -ENOENT;

	/* get inode */
	inode = filp->f_dentry->d_inode;

	/* read only device */
	if (is_read_only(inode->i_rdev))
		return -EPERM;

	/* nothing to write */
	if (!count)
		return 0;

	/* get a bounce buffer */
	kbuf = get_free_page();
	if (!kbuf)
		return -ENOMEM;

	/* only one writer at a time */
	down(&inode->i_sem);

	/* get position or handle append flag */
	pos = filp->f_flags & O_APPEND ? inode->i_size : *ppos;

	/* limit file size */
	if (pos >= MAX_FILE_SIZE) {
		ret = -EFBIG;
		count = 0;
	} else if (pos + count > MAX_FILE_SIZE) {
		count = MAX_FILE_SIZE - pos;
	}

	/* write page by page */
	while (count) {
		/* compute offset in page */
		offset = pos & ~PAGE_MASK;
		nr = PAGE_SIZE - offset;
		if (nr > count)
			nr = count;

		/* copy data before locking the page */
		if (__copy_user(kbuf, buf, nr)) {
				ret = -EFAULT;
				break;
		}

		/* get page */
		page = grab_cache_page(inode, pos & PAGE_MASK);
		if (!page) {
			ret = -ENOMEM;
			break;
		}

		/* lock page */
		lock_page(page);

		/* page was truncated while we slept : retry */
		if (page->inode != inode) {
			unlock_page(page);
			__free_page(page);
			continue;
		}

		/* prepare write */
		ret = inode->i_op->prepare_write(inode, page, offset, offset + nr);
		if (ret) {
			__free_page(page);
			break;
		}

		/* write to page */
		kaddr = kmap(page);
		memcpy(kaddr + offset, kbuf, nr);
		kunmap(page);

		/* commit write */
		ret = inode->i_op->commit_write(inode, page, offset, offset + nr);
		if (ret) {
			__free_page(page);
			break;
		}

		/* wait on pages and release them */
		pages_list[pages_count++] = page;
		if (pages_count == MAX_RW_AHEAD_PAGES) {
			wait_on_pages(pages_count, pages_list);
			pages_count = 0;
		}

		/* update sizes */
		buf += nr;
		pos += nr;
		written += nr;
		count -= nr;
		if (pos > inode->i_size)
			inode->i_size = pos;
	}

	/* wait on last pages and release them */
	if (pages_count)
		wait_on_pages(pages_count, pages_list);

	/* update file position */
	*ppos = pos;

	/* update inode */
	inode->i_mtime = inode->i_ctime = CURRENT_TIME;
	mark_inode_dirty(inode);
	up(&inode->i_sem);

	/* free bounce buffer */
	free_page(kbuf);

	return written ? written : ret;
}

/*
 * Invalidate inode pages.
 */
void invalidate_inode_pages(struct inode *inode)
{
	struct list_head *pos, *n;
	struct page *page;

	list_for_each_safe(pos, n, &inode->i_pages) {
		page = list_entry(pos, struct page, list);

		/* page locked */
		if (PageLocked(page))
			continue;

		/* remove page from cache */
		remove_from_page_cache(page);
		__free_page(page);
	}
}

/*
 * Truncate inode pages.
 */
void truncate_inode_pages(struct inode *inode, off_t start)
{
	struct list_head *pos, *n;
	struct page *page;
	off_t offset;

repeat:
	list_for_each_safe(pos, n, &inode->i_pages) {
		page = list_entry(pos, struct page, list);
		offset = page->offset;

		/* unaffected page */
		if (offset + PAGE_SIZE <= start)
			continue;

		/* wait for the end of i/o */
		if (PageLocked(page)) {
			wait_on_page(page);
			goto repeat;
		}

		/* full page truncate */
		if (offset >= start) {
			remove_from_page_cache(page);
			__free_page(page);
			continue;
		}

		/* partial page truncate */
		offset = start - offset;
		if (offset < PAGE_SIZE)
			clear_user_highpage_partial(page, offset);
	}
}

/*
 * Shrink mmap = try to free a page.
 */
int shrink_mmap(int priority, int zone)
{
	static size_t clock = 0;
	struct page *page;
	size_t count, i;

	/* compute number of pages to swan */
	count = nr_pages / priority;

	for (i = 0; i < count; i++, clock++) {
		/* reset clock */
		if (clock >= nr_pages)
			clock = 0;

		/* user pages are useless if kernel pages are needed */
		page = &page_array[clock];
		if (zone == GFP_KERNEL && page->priority != GFP_KERNEL)
			continue;

		/* skip used pages */
		if (page->count > 1)
			continue;

		/* skip locked pages */
		if (PageLocked(page))
			continue;

		/* skip shared memory pages */
		if (page->inode && page->inode->i_shm == 1)
			continue;

		/* is it a buffer cached page ? */
		if (page->buffers) {
			if (try_to_free_buffers(page))
				return 1;

			continue;
		}

		/* free swap cached page */
		if (PageSwapCache(page)) {
			delete_from_swap_cache(page);
			return 1;
		}

		/* free cached page */
		if (page->inode) {
			remove_from_page_cache(page);
			__free_page(page);
			return 1;
		}
	}

	return 0;
}

/*
 * Read into page cache.
 */
struct page *read_cache_page(struct inode *inode, off_t offset)
{
	struct page *page;
	int ret;

	/* page allign offset */
	offset &= PAGE_MASK;

	for (;;) {
		/* try to find page in cache */
		page = grab_cache_page(inode, offset);
		if (!page)
			return ERR_PTR(-ENOMEM);

		/* read it if needed */
		ret = read_page(inode, page);
		if (!ret)
			return page;

		__free_page(page);
		if (ret != -EAGAIN)
			return ERR_PTR(ret);
	}
}
