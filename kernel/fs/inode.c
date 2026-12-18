#include <fs/fs.h>
#include <proc/sched.h>
#include <mm/mm.h>
#include <stdio.h>
#include <stderr.h>
#include <fcntl.h>
#include <string.h>

#define HASH_BITS			12
#define HASH_SIZE			(1 << HASH_BITS)

/* inodes lists */
static LIST_HEAD(inode_in_use);
static LIST_HEAD(inode_unused);
static int nr_inodes = 0;
static int nr_free_inodes = 0;

/* inode hash table */
static struct inode *inode_hash_table[HASH_SIZE];

/*
 * Mark an inode dirty.
 */
void mark_inode_dirty(struct inode *inode)
{
	set_bit(&inode->i_state, I_DIRTY);
}

/*
 * Hash an inode.
 */
static inline int __inode_hashfn(dev_t dev, ino_t ino)
{
	return (dev ^ ino) % HASH_SIZE;
}

/*
 * Get hash bucket.
 */
static inline struct inode **inode_hash(dev_t dev, ino_t ino)
{
	return inode_hash_table + __inode_hashfn(dev, ino);
}

/*
 * Insert an inode in hash table.
 */
void add_to_inode_cache(struct inode *inode)
{
	struct inode **i;

	i = inode_hash(inode->i_dev, inode->i_ino);
	inode->i_prev_hash = NULL;
	inode->i_next_hash = *i;

	if (*i)
		inode->i_next_hash->i_prev_hash = inode;

	/* update head */
	*i = inode;
}

/*
 * Remove an inode from cache.
 */
static void remove_from_inode_cache(struct inode *inode)
{
	struct inode *next_hash = inode->i_next_hash, *prev_hash = inode->i_prev_hash;
	struct inode **i;

	/* unlink this inode */
	inode->i_next_hash = NULL;
	inode->i_prev_hash = NULL;

	/* update next */
	if (next_hash)
		next_hash->i_prev_hash = prev_hash;

	/* update previous */
	if (prev_hash)
		prev_hash->i_next_hash = next_hash;

	/* update head */
	i = inode_hash(inode->i_dev, inode->i_ino);
	if (*i == inode)
		*i = next_hash;
}

/*
 * Wait for the end of an inode read/write.
 */
static void wait_on_inode(struct inode *inode)
{
	while (test_bit(&inode->i_state, I_LOCK))
		sleep_on(&inode->i_wait);
}

/*
 * Unlock an inode.
 */
static void unlock_inode(struct inode *inode)
{
	clear_bit(&inode->i_state, I_LOCK);
	wake_up(&inode->i_wait);
}

/*
 * Clear an inode.
 */
void clear_inode(struct inode *inode)
{
	/* inode can't be found anymore */
	set_bit(&inode->i_state, I_FREEING);
	remove_from_inode_cache(inode);

	/* wait for the end of current write */
	wait_on_inode(inode);

	/* truncate inode pages */
	truncate_inode_pages(inode, 0);

	/* clear inode */
	list_del(&inode->i_list);
	memset(inode, 0, sizeof(struct inode));

	/* put it in free list */
	list_add(&inode->i_list, &inode_unused);
	nr_free_inodes++;
}

/*
 * Free unused inodes.
 */
static int __free_inodes()
{
	struct list_head *pos, *n;
	struct inode *inode;
	LIST_HEAD(freeable);
	int count = 0;

	/* isolate unused inodes first, since clear_inode() can sleep */
	list_for_each_safe(pos, n, &inode_in_use) {
		inode = list_entry(pos, struct inode, i_list);

		/* inode still used */
		if (inode->i_count || inode->i_state)
			continue;

		/* inode can't be found anymore */
		set_bit(&inode->i_state, I_FREEING);
		remove_from_inode_cache(inode);
		list_del(&inode->i_list);
		list_add_tail(&inode->i_list, &freeable);
	}

	/* clear inodes */
	while (!list_empty(&freeable)) {
		clear_inode(list_first_entry(&freeable, struct inode, i_list));
		count++;
	}

	return count;
}

/*
 * Release all inodes of a super block, which is going to be unmounted.
 */
void invalidate_inodes(struct super_block *sb)
{
	struct list_head *pos;
	struct inode *inode;

repeat:
	list_for_each(pos, &inode_in_use) {
		inode = list_entry(pos, struct inode, i_list);

		/* other super block, inode still used or already being released */
		if (inode->i_sb != sb || inode->i_count || test_bit(&inode->i_state, I_FREEING))
			continue;

		/* inode only exists in memory : remove it, with its data */
		if (test_bit(&inode->i_state, I_PINNED)) {
			inode->i_nlinks = 0;
			sb->s_op->put_inode(inode);
		} else {
			clear_inode(inode);
		}

		/* list can change while we sleep */
		goto repeat;
	}
}

/*
 * Try to free inodes.
 */
static void try_to_free_inodes(int count)
{
	/* try to get rid of unused */
	count -= __free_inodes();

	/* still wanted inodes : shrink dcache */
	if (count > 0) {
		prune_dcache(0, count);
		__free_inodes();
	}
}

/*
 * Grow inodes.
 */
static struct inode *grow_inodes()
{
	struct inode *inodes;
	int i, n;

	/* maximum number of inodes reached */
	if (nr_inodes > MAX_INODES) {
		/* try to free inodes */
		try_to_free_inodes(nr_inodes >> 2);

		/* no way to free inode */
		if (list_empty(&inode_unused))
			return NULL;

		/* return first unused inode */
		return list_first_entry(&inode_unused, struct inode, i_list);
	}

	/* get some memory */
	inodes = (struct inode *) get_free_page();
	if (!inodes)
		return NULL;
	memset(inodes, 0, PAGE_SIZE);

	/* update number of inodes */
	n = PAGE_SIZE / sizeof(struct inode);
	nr_inodes += n;
	nr_free_inodes += n;

	/* add inodes to free list */
	for (i = 0; i < n; i++)
		list_add(&inodes[i].i_list, &inode_unused);

	return &inodes[0];
}

/*
 * Get an empty inode.
 */
struct inode *get_empty_inode(struct super_block *sb)
{
	struct inode *inode;

	/* try to reuse a free inode */
	if (!list_empty(&inode_unused)) {
		inode = list_first_entry(&inode_unused, struct inode, i_list);
		goto found;
	}

	/* grow inodes */
	inode = grow_inodes();
	if (!inode)
		return NULL;

found:
	/* set inode */
	inode->i_sb = sb;
	inode->i_dev = sb ? sb->s_dev : 0;
	inode->i_count = 1;
	inode->i_mmap = NULL;
	inode->i_flock = NULL;
	init_semaphore(&inode->i_sem, 1);
	init_waitqueue_head(&inode->i_wait);
	INIT_LIST_HEAD(&inode->i_pages);
	INIT_LIST_HEAD(&inode->i_dentry);

	/* put inode at the end of LRU list */
	list_del(&inode->i_list);
	list_add_tail(&inode->i_list, &inode_in_use);
	nr_free_inodes--;

	return inode;
}

/*
 * Find an inode in hash table.
 */
struct inode *find_inode(struct super_block *sb, ino_t ino)
{
	struct inode *inode;

	for (inode = *inode_hash(sb->s_dev, ino); inode != NULL; inode = inode->i_next_hash) {
		if (inode->i_ino == ino && inode->i_sb == sb) {
			inode->i_count++;
			return inode;
		}
	}

	return NULL;
}

/*
 * Release an inode which can't be read.
 */
static void put_bad_inode(struct inode *inode)
{
	if (!--inode->i_count)
		clear_inode(inode);
}

/*
 * Get an inode.
 */
struct inode *iget(struct super_block *sb, ino_t ino)
{
	struct inode *inode, *new_inode;
	int ret;

	/* try to find inode in table */
	inode = find_inode(sb, ino);
	if (inode)
		goto found;

	/* read inode not implemented */
	if (!sb->s_op->read_inode)
		return NULL;

	/* get an empty inode */
	new_inode = get_empty_inode(sb);
	if (!new_inode)
		return NULL;

	/* inode may have been added while we slept */
	inode = find_inode(sb, ino);
	if (inode) {
		clear_inode(new_inode);
		goto found;
	}

	/* hash the new inode, locked until it is read */
	inode = new_inode;
 	inode->i_ino = ino;
	set_bit(&inode->i_state, I_LOCK);
	add_to_inode_cache(inode);

	/* read inode */
	ret = sb->s_op->read_inode(inode);
	if (ret) {
		set_bit(&inode->i_state, I_BAD);
		remove_from_inode_cache(inode);
	}

	/* wake up tasks waiting for this inode */
	unlock_inode(inode);
found:
	wait_on_inode(inode);

	/* inode can't be read */
	if (test_bit(&inode->i_state, I_BAD)) {
		put_bad_inode(inode);
		return NULL;
	}

 	return inode;
}

/*
 * Write inode on disk (caller must prevent inode from being released).
 */
static void write_inode(struct inode *inode)
{
	/* wait for the end of current write */
	wait_on_inode(inode);

	/* already written */
	if (!test_bit(&inode->i_state, I_DIRTY))
		return;

	/* clear dirty state first : inode can be modified while we write it */
	clear_bit(&inode->i_state, I_DIRTY);
	set_bit(&inode->i_state, I_LOCK);

	/* write inode */
	if (inode->i_sb && inode->i_sb->s_op && inode->i_sb->s_op->write_inode)
		inode->i_sb->s_op->write_inode(inode);

	unlock_inode(inode);
}

/*
 * Synchronize inodes on disk.
 */
void sync_inodes(dev_t dev)
{
	struct inode *inode, *prev = NULL;
	struct list_head *pos;

	list_for_each(pos, &inode_in_use) {
		inode = list_entry(pos, struct inode, i_list);

		/* clean inode */
		if (!test_bit(&inode->i_state, I_DIRTY) || (dev && inode->i_dev != dev))
			continue;

		/* inode is being released */
		if (test_bit(&inode->i_state, I_FREEING))
			continue;

		/* keep a reference on inode, so that it stays in list while we sleep */
		inode->i_count++;
		iput(prev);
		prev = inode;

		/* write inode */
		write_inode(inode);
	}

	iput(prev);
}

/*
 * Release an inode.
 */
void iput(struct inode *inode)
{
	if (!inode)
		return;

	/* write inode while we still have a reference on it */
	if (inode->i_count == 1 && inode->i_nlinks && test_bit(&inode->i_state, I_DIRTY) && !current->memalloc)
		write_inode(inode);

	/* update inode reference count */
	inode->i_count--;

	/* put inode not implemented */
	if (!inode->i_sb || !inode->i_sb->s_op->put_inode)
		return;

	/* last reference on a removed inode : put_inode() will release it */
	if (!inode->i_count && !inode->i_nlinks)
		set_bit(&inode->i_state, I_FREEING);

	/* put inode */
	inode->i_sb->s_op->put_inode(inode);
}

/*
 * Update access time.
 */
void update_atime(struct inode *inode)
{
	/* already up to date */
	if (inode->i_atime == CURRENT_TIME)
		return;

	/* read only */
	if (IS_RDONLY(inode))
		return;

	/* update access time */
	inode->i_atime = CURRENT_TIME;
	mark_inode_dirty(inode);
}

/*
 * Init inodes.
 */
void init_inode()
{
	int i;

	/* init hash table */
	for (i = 0; i < HASH_SIZE; i++)
		inode_hash_table[i] = NULL;
}
