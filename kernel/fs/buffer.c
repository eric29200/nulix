#include <fs/fs.h>
#include <proc/sched.h>
#include <proc/timer.h>
#include <drivers/block/blk_dev.h>
#include <mm/mm.h>
#include <mm/highmem.h>
#include <x86/bitops.h>
#include <x86/interrupt.h>
#include <string.h>
#include <stderr.h>
#include <stdio.h>
#include <time.h>
#include <dev.h>

#define NR_BUFFERS_MAX			65521
#define NR_SIZES			4
#define BUFSIZE_INDEX(size)		(buffersize_index[(size) >> 9])
#define MAX_BUF_PER_PAGE		(PAGE_SIZE / 512)
#define NR_RESERVED			(4 * (MAX_BUF_PER_PAGE))
#define MAX_UNUSED_BUFFERS		((NR_RESERVED) + 20)

#define HASH_BITS			12
#define HASH_SIZE			(1 << HASH_BITS)

#define BLOCK_HOLE			0xFFFFFFFF

#define BDFLUSH_INTERVAL_MS		5000

/* global buffer table */
static int nr_buffers = 0;
static int nr_buffer_heads = 0;
static int nr_unused_buffer_heads = 0;
uint32_t buffermem_pages = 0;
static struct buffer_head *buffer_hash_table[HASH_SIZE];

/* buffers lists */
static char buffersize_index[9] = { -1, 0, 1, -1, 2, -1, -1, -1, 3 };
static LIST_HEAD(unused_list);
static LIST_HEAD(used_list);
static LIST_HEAD(dirty_list);
static struct list_head free_list[NR_SIZES];

/*
 * Wait on a buffer.
 */
void wait_on_buffer(struct buffer_head *bh)
{
	unsigned long flags;

	/* keep a reference on buffer while sleeping */
	get_bh(bh);

	while (buffer_locked(bh)) {
		/* execute requests */
		execute_block_requests();

		/* wait for the end of i/o */
		irq_save(flags);
		if (buffer_locked(bh))
			sleep_on(&bh->b_wait);
		irq_restore(flags);
	}

	/* update reference */
	put_bh(bh);
}

/*
 * Wait on buffers.
 */
void wait_on_buffers(size_t bhs_count, struct buffer_head **bhs)
{
	size_t i;

	for (i = 0; i < bhs_count; i++)
		wait_on_buffer(bhs[i]);
}

/*
 * Lock a buffer.
 */
void lock_buffer(struct buffer_head *bh)
{
	while (test_and_set_bit(&bh->b_state, BH_Lock))
		wait_on_buffer(bh);
}

/*
 * Unlock a buffer.
 */
void unlock_buffer(struct buffer_head *bh)
{
	clear_bit(&bh->b_state, BH_Lock);
	wake_up(&bh->b_wait);
}

/*
 * Mark a buffer clean.
 */
void mark_buffer_clean(struct buffer_head *bh)
{
	unsigned long flags;

	irq_save(flags);
	if (buffer_dirty(bh)) {
		clear_bit(&bh->b_state, BH_Dirty);
		list_del(&bh->b_list);
		list_add(&bh->b_list, &used_list);
	}
	irq_restore(flags);
}

/*
 * Mark a buffer dirty.
 */
void mark_buffer_dirty(struct buffer_head *bh)
{
	struct buffer_head *next = NULL;
	struct list_head *pos;
	unsigned long flags;

	if (!buffer_dirty(bh)) {
		/* keep dirty list sorted */
		list_for_each(pos, &dirty_list) {
			next = list_entry(pos, struct buffer_head, b_list);

			if (next->b_dev > bh->b_dev)
				break;
			if (next->b_dev == bh->b_dev && next->b_block > bh->b_block)
				break;
		}

		irq_save(flags);
		set_bit(&bh->b_state, BH_Dirty);
		list_del(&bh->b_list);
		list_add_tail(&bh->b_list, pos);
		irq_restore(flags);
	}
}

/*
 * Mark a buffer up to date.
 */
void mark_buffer_uptodate(struct buffer_head *bh, int on)
{
	if (on)
	 	set_bit(&bh->b_state, BH_Uptodate);
	else
	 	clear_bit(&bh->b_state, BH_Uptodate);
}

/*
 * Mark a buffer new.
 */
void mark_buffer_new(struct buffer_head *bh)
{
	set_bit(&bh->b_state, BH_New);
}

/*
 * Hash a buffer.
 */
static inline int __buffer_hashfn(dev_t dev, uint32_t block)
{
	return (dev ^ block) % HASH_SIZE;
}

/*
 * Get hash bucket.
 */
static inline struct buffer_head **buffer_hash(dev_t dev, uint32_t block)
{
	return buffer_hash_table + __buffer_hashfn(dev, block);
}

/*
 * Insert a buffer in hash table.
 */
static void add_to_buffer_cache(struct buffer_head *bh)
{
	struct buffer_head **b;

	b = buffer_hash(bh->b_dev, bh->b_block);
	bh->b_prev_hash = NULL;
	bh->b_next_hash = *b;

	if (*b)
		bh->b_next_hash->b_prev_hash = bh;

	/* update head */
	*b = bh;
}

/*
 * Remove a buffer from cache.
 */
static void remove_from_buffer_cache(struct buffer_head *bh)
{
	struct buffer_head *next_hash = bh->b_next_hash, *prev_hash = bh->b_prev_hash;
	struct buffer_head **b;

	/* unlink this buffer */
	bh->b_next_hash = NULL;
	bh->b_prev_hash = NULL;

	/* update next */
	if (next_hash)
		next_hash->b_prev_hash = prev_hash;

	/* update previous */
	if (prev_hash)
		prev_hash->b_next_hash = next_hash;

	/* update head */
	b = buffer_hash(bh->b_dev, bh->b_block);
	if (*b == bh)
		*b = next_hash;
}

/*
 * End of IO.
 */
static void end_buffer_io_sync(struct buffer_head *bh, int uptodate)
{
	/* mark buffer up to date */
	mark_buffer_uptodate(bh, uptodate);
	put_bh(bh);
	unlock_buffer(bh);
}

/*
 * End of IO.
 */
static void end_buffer_io_async(struct buffer_head *bh, int uptodate)
{
	struct page *page = bh->b_page;
	struct buffer_head *tmp;
	int fullup = 1;

	/* mark buffer up to date */
	mark_buffer_uptodate(bh, uptodate);
	put_bh(bh);
	unlock_buffer(bh);

	/* check buffer of this page */
	tmp = bh;
	do {
		/* buffer stil used */
		if (tmp->b_count)
			return;

		/* buffer/page not up to date */
		if (!buffer_uptodate(tmp))
			fullup = 0;

		tmp = tmp->b_this_page;
	} while (tmp != bh);

	/* mark page up to date */
	if (fullup)
		SetPageUptodate(page);

	/* free buffers */
	free_async_buffers(bh);
	unlock_page(page);
}

/*
 * Put a buffer in unused list.
 */
static void put_unused_buffer_head(struct buffer_head *bh)
{
	unsigned long flags;

	/* disable interrupts */
	irq_save(flags);

	/* free buffer */
	if (nr_unused_buffer_heads >= MAX_UNUSED_BUFFERS) {
		nr_buffer_heads--;
		list_del(&bh->b_list);
		irq_restore(flags);
		kfree(bh);
		return;
	}

	/* or add it to unused list */
	list_del(&bh->b_list);
	memset(bh, 0, sizeof(struct buffer_head));
	list_add(&bh->b_list, &unused_list);
	nr_unused_buffer_heads++;

	/* restore interrupts */
	irq_restore(flags);
}

/*
 * Get an unused buffer.
 */
static struct buffer_head *get_unused_buffer_head(int async)
{
	struct buffer_head *bh;
	unsigned long flags;

repeat:
	/* try to reuse a buffer */
	irq_save(flags);
	if (nr_unused_buffer_heads > NR_RESERVED || (async && nr_unused_buffer_heads > 0)) {
		bh = list_first_entry(&unused_list, struct buffer_head, b_list);
		list_del(&bh->b_list);
		list_add(&bh->b_list, &used_list);
		nr_unused_buffer_heads--;
		irq_restore(flags);
		init_waitqueue_head(&bh->b_wait);
		return bh;
	}
	irq_restore(flags);

	/* allocate a new buffer */
	bh = (struct buffer_head *) kmalloc(sizeof(struct buffer_head));
	if (!bh) {
		if (!async)
			return NULL;

		/* page i/o can't fail (we may be swapping out) : wait for the end of some i/o */
		blk_wait_memory();
		goto repeat;
	}

	/* set new buffer */
	memset(bh, 0, sizeof(struct buffer_head));
	init_waitqueue_head(&bh->b_wait);
	irq_save(flags);
	list_add(&bh->b_list, &used_list);
	nr_buffer_heads++;
	irq_restore(flags);

	return bh;
}

/*
 * Set page of a buffer.
 */
void set_bh_page(struct buffer_head *bh, struct page *page, int offset)
{
	/* check offset */
	if (offset >= PAGE_SIZE)
		panic("set_bh_page: %d >= PAGE_SIZE", offset);

	/* set buffer */
	if (page >= highmem_start_page)
		bh->b_data = (char *) (unsigned long) offset;
	else
		bh->b_data = page_address(page) + offset;

	/* set page */
	bh->b_page = page;
}

/*
 * Create new buffers.
 */
static struct buffer_head *create_buffers(struct page *page, dev_t dev, size_t blocksize, int async)
{
	struct buffer_head *bh, *head, *tail;
	int offset;

	/* create buffers */
	head = NULL;
	tail = NULL;
	for (offset = PAGE_SIZE - blocksize; offset >= 0; offset -= blocksize) {
		/* get an unused buffer */
		bh = get_unused_buffer_head(async);
		if (!bh)
			goto err;

		/* set buffer */
		bh->b_dev = dev;
		bh->b_size = blocksize;
		bh->b_this_page = head;
		bh->b_end_io = end_buffer_io_sync;
		set_bh_page(bh, page, offset);

		/* set tail and head */
		if (!head)
			tail = bh;
		head = bh;
	}

	/* end circular list */
	if (tail)
		tail->b_this_page = head;

	/* set buffers */
	page->buffers = head;

	return head;
err:
	/* put buffers in unused list */
	for (bh = head; bh != NULL;) {
		head = bh;
		bh = bh->b_this_page;
		put_unused_buffer_head(head);
	}

	return NULL;
}

/*
 * Grow buffers list.
 */
static int grow_buffers(size_t size)
{
	size_t isize = BUFSIZE_INDEX(size);
	struct buffer_head *bh, *tmp;
	unsigned long flags;
	struct page *page;

	/* get a page */
	page = __get_free_page(GFP_KERNEL);
	if (!page)
		return -ENOMEM;

	/* create buffers */
	if (!page->buffers) {
		if (!create_buffers(page, 0, size, 0)) {
			__free_page(page);
			return -ENOMEM;
		}
	}
	bh = page->buffers;

	/* add new buffers to free list */
	tmp = bh;
	do {
		tmp->b_page = page;
		irq_save(flags);
		list_del(&tmp->b_list);
		list_add_tail(&tmp->b_list, &free_list[isize]);
		irq_restore(flags);
		nr_buffers++;
		tmp = tmp->b_this_page;
	} while (tmp != bh);

	/* set page buffers */
	page->buffers = bh;
	buffermem_pages++;

	return 0;
}

/*
 * Find a buffer in hash table.
 */
struct buffer_head *find_buffer(dev_t dev, uint32_t block, size_t blocksize)
{
	struct buffer_head *bh;

	for (bh = *buffer_hash(dev, block); bh != NULL; bh = bh->b_next_hash) {
		if (bh->b_block == block && bh->b_dev == dev && bh->b_size == blocksize) {
			get_bh(bh);
			return bh;
		}
	}

	return NULL;
}

/*
 * Get a buffer (from cache or create one).
 */
struct buffer_head *getblk(dev_t dev, uint32_t block, size_t blocksize)
{
	size_t isize = BUFSIZE_INDEX(blocksize);
	struct buffer_head *bh;
	unsigned long flags;

repeat:
	/* try to find buffer in cache */
	bh = find_buffer(dev, block, blocksize);
	if (bh)
		return bh;

	/* refill free list if needed */
	if (list_empty(&free_list[isize])) {
		if (grow_buffers(blocksize))
			return NULL;

		goto repeat;
	}

	/* get first free buffer */
	irq_save(flags);
	bh = list_first_entry(&free_list[isize], struct buffer_head, b_list);
	list_del(&bh->b_list);
	list_add(&bh->b_list, &used_list);
	irq_restore(flags);

	/* set buffer */
	bh->b_count = 1;
	bh->b_dev = dev;
	bh->b_block = block;
	mark_buffer_uptodate(bh, 0);

	/* cache the new buffer */
	add_to_buffer_cache(bh);

	return bh;
}

/*
 * Read a block from a device.
 */
struct buffer_head *bread(dev_t dev, uint32_t block, size_t blocksize)
{
	struct buffer_head *bh;

	/* get buffer */
	bh = getblk(dev, block, blocksize);
	if (!bh)
		return NULL;

	/* buffer up to date */
	if (buffer_uptodate(bh))
		return bh;

	/* read it from device */
	ll_rw_block(READ, 1, &bh);
	wait_on_buffer(bh);
	if (buffer_uptodate(bh))
		return bh;

	/* i/o error */
	brelse(bh);
	return NULL;
}

/*
 * Release a buffer.
 */
void brelse(struct buffer_head *bh)
{
	if (!bh)
		return;

	/* update buffer reference count */
	put_bh(bh);
}

/*
 * Forget a freed block : don't write it anymore (it can be reused for something else).
 */
void bforget(dev_t dev, uint32_t block, size_t blocksize)
{
	struct buffer_head *bh;

	/* find buffer */
	bh = find_buffer(dev, block, blocksize);
	if (!bh)
		return;

	/* wait for buffer */
	wait_on_buffer(bh);

	/* mark it clean and forget its data */
	mark_buffer_clean(bh);
	mark_buffer_uptodate(bh, 0);
	brelse(bh);
}

/*
 * Try to free a buffer.
 */
int try_to_free_buffers(struct page *page)
{
	struct buffer_head *tmp, *tmp1;

	/* check if all page buffers can be freed */
	tmp = page->buffers;
	do {
		/* used buffer */
		if (tmp->b_count || buffer_dirty(tmp) || buffer_locked(tmp))
			return 0;

		/* go to next buffer in page */
		tmp = tmp->b_this_page;
	} while (tmp != page->buffers);

	/* ok to free buffers */
	tmp = page->buffers;
	do {
		/* save next buffer */
		tmp1 = tmp->b_this_page;

		/* remove it from lists */
		remove_from_buffer_cache(tmp);
		put_unused_buffer_head(tmp);
		nr_buffers--;

		/* go to next buffer in page */
		tmp = tmp1;
	} while (tmp != page->buffers);

	/* free page */
	buffermem_pages--;
	page->buffers = NULL;
	__free_page(page);

	return 1;
}

/*
 * Write all dirty buffers on disk.
 */
void sync_buffers(dev_t dev)
{
	struct buffer_head *bh, *bhs_list[MAX_RW_BUFFERS];
	size_t bhs_count, nr_dirty = 0, nr, i;
	struct list_head *pos;

	/* limit number of buffers to write : other tasks can dirty new buffers forever */
	list_for_each(pos, &dirty_list)
		nr_dirty++;

	for (;;) {
		/* get some dirty buffers */
		bhs_count = 0;
		list_for_each(pos, &dirty_list) {
			bh = (struct buffer_head *) list_entry(pos, struct buffer_head, b_list);
			if (dev && bh->b_dev != dev)
				continue;

			/* memory reclaim : don't wait for loop devices, they need memory */
			if (current->memalloc && major(bh->b_dev) == DEV_LOOP_MAJOR)
				continue;

			get_bh(bh);
			bhs_list[bhs_count++] = bh;
			if (bhs_count == MAX_RW_BUFFERS)
				break;
		}

		/* no more dirty buffers */
		if (!bhs_count)
			break;

		/* a buffer dirtied during a previous write can still be locked */
 		wait_on_buffers(bhs_count, bhs_list);

		/* keep only dirty buffers : a block can have been written while we were sleeping */
		for (i = 0, nr = 0; i < bhs_count; i++) {
			if (buffer_dirty(bhs_list[i]))
				bhs_list[nr++] = bhs_list[i];
			else
				brelse(bhs_list[i]);
		}

		/* write buffers */
		ll_rw_block(WRITE, nr, bhs_list);
		wait_on_buffers(nr, bhs_list);

		/* release buffers */
		for (i = 0; i < nr; i++)
			brelse(bhs_list[i]);

		/* end ? */
		if (nr_dirty <= bhs_count)
			break;
		nr_dirty -= bhs_count;
	}
}

/*
 * Synchronize device on disk.
 */
void sync_dev(dev_t dev)
{
	sync_inodes(dev);
	sync_buffers(dev);
}

/*
 * Sync system call.
 */
long sys_sync()
{
	sync_dev(0);
	return 0;
}

/*
 * Forget content of all buffers of a device : they will be read again.
 */
void invalidate_buffers(dev_t dev)
{
	struct buffer_head *bh;
	struct list_head *pos;

	/* write dirty buffers */
	sync_buffers(dev);

	list_for_each(pos, &used_list) {
		bh = list_entry(pos, struct buffer_head, b_list);
		if (bh->b_dev == dev && !bh->b_count && !buffer_locked(bh))
			mark_buffer_uptodate(bh, 0);
	}
}

/*
 * Set blocksize of a device.
 */
void set_blocksize(dev_t dev, size_t blocksize)
{
	/* check device */
	if (!blksize_size[major(dev)])
		return;

	/* check block size */
	switch (blocksize) {
		case 512:
		case 1024:
		case 2048:
		case 4096:
			break;
		default:
			panic("set_blocksize : invalid block size");
			break;
	}

	/* nothing to do */
	if (blksize_size[major(dev)][minor(dev)] == blocksize)
		return;

	/* buffers with another size won't see next writes */
	invalidate_buffers(dev);

	/* set block size */
	blksize_size[major(dev)][minor(dev)] = blocksize;
}

/*
 * Fsync system call (don't do anything because all block buffers should be clean).
 */
long sys_fsync(int fd)
{
	UNUSED(fd);
	return 0;
}

/*
 * Fdatasync system call (don't do anything because all block buffers should be clean).
 */
long sys_fdatasync(int fd)
{
	UNUSED(fd);
	return 0;
}

/*
 * Generic block map.
 */
int generic_block_bmap(struct inode *inode, uint32_t block)
{
	struct buffer_head tmp = { 0 };

	if (inode->i_op->get_block(inode, block, &tmp, 0))
		return 0;

	return tmp.b_block;
}

/*
 * Free buffers.
 */
void free_async_buffers(struct buffer_head *bh)
{
	struct buffer_head *tmp = bh, *next;
	struct page *page = bh->b_page;

	do {
		next = tmp->b_this_page;
		put_unused_buffer_head(tmp);
		tmp = next;
	} while (tmp != bh);

	if (page)
		page->buffers = NULL;
}

/*
 * Read/write a page (page must be locked).
 */
int brw_page(int rw, struct page *page, dev_t dev, uint32_t *blocks, size_t nr_blocks, size_t size)
{
	struct buffer_head *bh, *next, *tmp, *bhs_list[MAX_BUF_PER_PAGE];
	size_t bhs_count = 0, i;
	int uptodate = 1;
	void *kaddr;

	/* create buffers */
	if (!page->buffers) {
		if (!create_buffers(page, dev, size, 1)) {
			unlock_page(page);
			return -ENOMEM;
		}
	}
	bh = page->buffers;

	/* read/write block by block */
	kaddr = kmap(page);
	for (i = 0, next = bh; i < nr_blocks; i++, next = next->b_this_page) {
		/* set block buffer */
		next->b_block = *(blocks++);
		next->b_end_io = end_buffer_io_async;

		/* hole in a file */
		if (next->b_block == BLOCK_HOLE) {
			memset(kaddr + bh_offset(next), 0, size);
			mark_buffer_uptodate(next, 1);
			continue;
		}

		/* check if buffer is already hashed */
		tmp = find_buffer(dev, next->b_block, size);
		if (tmp) {
			/* read it from disk if needed */
			if (!buffer_uptodate(tmp)) {
				if (rw == READ)
					ll_rw_block(READ, 1, &tmp);
				wait_on_buffer(tmp);
			}

			/* copy data */
			if (rw == READ) {
				memcpy(kaddr + bh_offset(next), tmp->b_data, size);
				mark_buffer_uptodate(next, buffer_uptodate(tmp));
				uptodate &= buffer_uptodate(tmp);
			} else {
				memcpy(tmp->b_data, kaddr + bh_offset(next), size);
				mark_buffer_uptodate(tmp, 1);
				mark_buffer_dirty(tmp);
				mark_buffer_uptodate(next, 1);
			}

			/* release buffer */
			brelse(tmp);
			continue;
		}

		/* set buffer state */
		if (rw == READ)
			mark_buffer_uptodate(next, 0);

		/* add buffer to read/write */
		bhs_list[bhs_count++] = next;
	}
	kunmap(page);

	/* read/write buffers on disk or destroy buffers */
	if (bhs_count) {
		ll_rw_block(rw, bhs_count, bhs_list);
	} else {
		if (uptodate)
			SetPageUptodate(page);
		free_async_buffers(bh);
		unlock_page(page);
	}

	return 0;
}

/*
 * Read a page (page must be locked).
 */
int generic_readpage(struct inode *inode, struct page *page)
{
	uint32_t block, blocks[MAX_BUF_PER_PAGE];
	size_t nr, i;

	nr = PAGE_SIZE >> inode->i_sb->s_blocksize_bits;
	block = page->offset >> inode->i_sb->s_blocksize_bits;

	/* compute blocks */
	for (i = 0; i < nr; i++, block++) {
		blocks[i] = inode->i_op->bmap(inode, block);
		if (!blocks[i])
			blocks[i] = BLOCK_HOLE;
	}

	/* read/write page */
	return brw_page(READ, page, inode->i_dev, blocks, nr, inode->i_sb->s_blocksize);
}

/*
 * Prepare write = make up to date buffers (page must be locked).
 */
int generic_prepare_write(struct inode *inode, struct page *page, uint32_t from, uint32_t to)
{
	struct buffer_head *head, *bh, *bhs_list[MAX_BUF_PER_PAGE];
	uint32_t block, start_block, end_block;
	struct super_block *sb = inode->i_sb;
	size_t bhs_count = 0, i;
	void *kaddr;
	int ret;

	if (!page->buffers) {
		if (!create_buffers(page, inode->i_dev, sb->s_blocksize, 1)) {
			unlock_page(page);
			return -ENOMEM;
		}
	}
	head = page->buffers;

	/* compute first block */
	block = page->offset >> sb->s_blocksize_bits;

	/* map page in kernel space */
	kaddr = kmap(page);

	/* for each block */
	for (bh = head, start_block = 0; bh != head || !start_block; block++, start_block = end_block, bh = bh->b_this_page) {
		end_block = start_block + sb->s_blocksize;

		/* block out of scope */
		if (end_block <= from)
			continue;
		if (start_block >= to)
			break;

		/* get or create block */
		ret = inode->i_op->get_block(inode, block, bh, 1);
		if (ret)
			goto err;

		/* new block = clear it */
		if (buffer_new(bh)) {
			if (PageUptodate(page)) {
				mark_buffer_uptodate(bh, 1);
				continue;
			}

			if (end_block > to)
				memset(kaddr + to, 0, end_block - to);
			if (start_block < from)
				memset(kaddr + start_block, 0, from - start_block);

			continue;
		}

		/* page up to date = block up to date */
		if (PageUptodate(page)) {
			mark_buffer_uptodate(bh, 1);
			continue;
		}

		/* read block */
		if (!buffer_uptodate(bh) && (start_block < from || end_block > to))
			bhs_list[bhs_count++] = bh;
	}

	/* unmap page */
	kunmap(page);

	/* issue read command */
	if (bhs_count) {
		ll_rw_block(READ, bhs_count, bhs_list);
		wait_on_buffers(bhs_count, bhs_list);

		/* i/o error */
		for (i = 0; i < bhs_count; i++) {
			if (!buffer_uptodate(bhs_list[i])) {
				ret = -EIO;
				goto err_free;
			}
		}
	}

	return 0;
err:
	kunmap(page);
err_free:
	free_async_buffers(head);
	unlock_page(page);
	return ret;
}

/*
 * Commit write.
 */
int generic_commit_write(struct inode *inode, struct page *page, uint32_t from, uint32_t to)
{
	struct buffer_head *head, *bh, *bhs_list[MAX_BUF_PER_PAGE];
	struct super_block *sb = inode->i_sb;
	uint32_t start_block, end_block;
	size_t bhs_count = 0;
	int partial = 0;

	/* for each block */
	for (bh = head = page->buffers, start_block = 0; bh != head || !start_block; start_block = end_block, bh = bh->b_this_page) {
		end_block = start_block + sb->s_blocksize;

		/* block out of scope */
		if (end_block <= from || start_block >= to) {
			if (!buffer_uptodate(bh))
				partial = 1;

			continue;
		}

		/* block need to be written */
		bhs_list[bhs_count++] = bh;
		bh->b_end_io = end_buffer_io_async;
	}

	/* data is valid, event if it is not written yet */
	if (!partial)
		SetPageUptodate(page);

	/* write buffers on disk or destroy buffers */
	if (bhs_count) {
		ll_rw_block(WRITE, bhs_count, bhs_list);
	} else {
		free_async_buffers(bh);
		unlock_page(page);
	}

	return 0;
}

/*
 * Synchronize data on disk.
 */
int bdflush(void *arg)
{
	UNUSED(arg);

	for (;;) {
		/* synchronize all buffers and inodes */
		sync_dev(0);

		/* go to sleep */
		current->state = TASK_SLEEPING;
		schedule_timeout(ms_to_jiffies(BDFLUSH_INTERVAL_MS));
	}

	return 0;
}

/*
 * Init buffers.
 */
void init_buffer()
{
	struct buffer_head *bh;
	int i;

	/* init buffers list */
	for (i = 0; i < NR_SIZES; i++)
		INIT_LIST_HEAD(&free_list[i]);

	/* init hash table */
	for (i = 0; i < HASH_SIZE; i++)
		buffer_hash_table[i] = NULL;

	/* create some buffers */
	for (i = 0; i < MAX_UNUSED_BUFFERS; i++) {
		bh = (struct buffer_head *) kmalloc(sizeof(struct buffer_head));
		if (!bh)
			break;

		memset(bh, 0, sizeof(struct buffer_head));
		list_add(&bh->b_list, &used_list);
		nr_buffer_heads++;

		put_unused_buffer_head(bh);
	}
}
