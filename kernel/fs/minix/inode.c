#include <fs/fs.h>
#include <fs/minix_fs.h>
#include <proc/sched.h>
#include <mm/mm.h>
#include <drivers/char/tty.h>
#include <stdio.h>
#include <stderr.h>
#include <fcntl.h>
#include <string.h>

/*
 * Directory operations.
 */
struct file_operations minix_dir_fops = {
	.readdir		= minix_readdir,
};

/*
 * File operations.
 */
struct file_operations minix_file_fops = {
	.read			= generic_file_read,
	.write			= generic_file_write,
	.mmap			= generic_file_mmap,
};

/*
 * Minix symbolic link inode operations.
 */
struct inode_operations minix_symlink_iops = {
	.get_block		= minix_get_block,
	.bmap			= generic_block_bmap,
	.readpage		= generic_readpage,
	.follow_link		= page_follow_link,
	.readlink		= page_readlink,
};

/*
 * Minix file inode operations.
 */
struct inode_operations minix_file_iops = {
	.fops			= &minix_file_fops,
	.truncate		= minix_truncate,
	.get_block		= minix_get_block,
	.bmap			= generic_block_bmap,
	.readpage		= generic_readpage,
	.prepare_write		= generic_prepare_write,
	.commit_write		= generic_commit_write,
};

/*
 * Minix directory inode operations.
 */
struct inode_operations minix_dir_iops = {
	.fops			= &minix_dir_fops,
	.lookup			= minix_lookup,
	.create			= minix_create,
	.link			= minix_link,
	.unlink			= minix_unlink,
	.symlink		= minix_symlink,
	.mkdir			= minix_mkdir,
	.rmdir			= minix_rmdir,
	.rename			= minix_rename,
	.mknod			= minix_mknod,
	.truncate		= minix_truncate,
};

/*
 * Read a Minix V1 inode on disk.
 */
static int V1_minix_read_inode(struct inode *inode)
{
	struct minix_sb_info *sbi = minix_sb(inode->i_sb);
	struct minix_inode *raw_inode;
	struct buffer_head *bh;
	int inodes_per_block, i;
	uint32_t block;

	/* check inode number */
	if (!inode->i_ino || inode->i_ino > sbi->s_ninodes)
		return -EINVAL;

	/* compute inode store block */
	inodes_per_block = inode->i_sb->s_blocksize / sizeof(struct minix_inode);
	block = 2 + sbi->s_imap_blocks + sbi->s_zmap_blocks + (inode->i_ino - 1) / inodes_per_block;

	/* read inode store block */
	bh = bread(inode->i_dev, block, inode->i_sb->s_blocksize);
	if (!bh) {
		iput(inode);
		return -EIO;
	}

	/* get raw inode */
	raw_inode = &((struct minix_inode *) bh->b_data)[(inode->i_ino - 1) % inodes_per_block];

	/* set inode */
	inode->i_mode = raw_inode->i_mode;
	inode->i_nlinks = raw_inode->i_nlinks;
	inode->i_uid = raw_inode->i_uid;
	inode->i_gid = raw_inode->i_gid;
	inode->i_size = raw_inode->i_size;
	inode->i_atime = raw_inode->i_time;
	inode->i_ctime = raw_inode->i_time;
	inode->i_mtime = raw_inode->i_time;
	inode->i_blocks = 0;
	for (i = 0; i < 9; i++)
		inode->u.minix_i.u.i1_data[i] = raw_inode->i_zone[i];

	/* set operations */
	if (S_ISDIR(inode->i_mode)) {
		inode->i_op = &minix_dir_iops;
	} else if (S_ISLNK(inode->i_mode)) {
		inode->i_op = &minix_symlink_iops;
	} else if (S_ISCHR(inode->i_mode)) {
		inode->i_rdev = raw_inode->i_zone[0];
		inode->i_op = &chrdev_iops;
	} else if (S_ISBLK(inode->i_mode)) {
		inode->i_rdev = raw_inode->i_zone[0];
		inode->i_op = &blkdev_iops;
	} else if (S_ISFIFO(inode->i_mode)) {
		init_fifo(inode);
	} else {
		inode->i_op = &minix_file_iops;
	}

	/* release block buffer */
	brelse(bh);

	return 0;
}

/*
 * Read a Minix V2 inode on disk.
 */
static int V2_minix_read_inode(struct inode *inode)
{
	struct minix_sb_info *sbi = minix_sb(inode->i_sb);
	struct minix2_inode *raw_inode;
	struct buffer_head *bh;
	int inodes_per_block, i;
	uint32_t block;

	/* check inode number */
	if (!inode->i_ino || inode->i_ino > sbi->s_ninodes)
		return -EINVAL;

	/* compute inode store block */
	inodes_per_block = inode->i_sb->s_blocksize / sizeof(struct minix2_inode);
	block = 2 + sbi->s_imap_blocks + sbi->s_zmap_blocks + (inode->i_ino - 1) / inodes_per_block;

	/* read inode store block */
	bh = bread(inode->i_dev, block, inode->i_sb->s_blocksize);
	if (!bh) {
		iput(inode);
		return -EIO;
	}

	/* get raw inode */
	raw_inode = &((struct minix2_inode *) bh->b_data)[(inode->i_ino - 1) % inodes_per_block];

	/* set inode */
	inode->i_mode = raw_inode->i_mode;
	inode->i_nlinks = raw_inode->i_nlinks;
	inode->i_uid = raw_inode->i_uid;
	inode->i_gid = raw_inode->i_gid;
	inode->i_size = raw_inode->i_size;
	inode->i_atime = raw_inode->i_atime;
	inode->i_ctime = raw_inode->i_ctime;
	inode->i_mtime = raw_inode->i_mtime;
	inode->i_blocks = 0;
	for (i = 0; i < 10; i++)
		inode->u.minix_i.u.i2_data[i] = raw_inode->i_zone[i];

	/* set operations */
	if (S_ISDIR(inode->i_mode)) {
		inode->i_op = &minix_dir_iops;
	} else if (S_ISLNK(inode->i_mode)) {
		inode->i_op = &minix_symlink_iops;
	} else if (S_ISCHR(inode->i_mode)) {
		inode->i_rdev = raw_inode->i_zone[0];
		inode->i_op = &chrdev_iops;
	} else if (S_ISBLK(inode->i_mode)) {
		inode->i_rdev = raw_inode->i_zone[0];
		inode->i_op = &blkdev_iops;
	} else if (S_ISFIFO(inode->i_mode)) {
		init_fifo(inode);
	} else {
		inode->i_op = &minix_file_iops;
	}

	/* release block buffer */
	brelse(bh);

	return 0;
}

/*
 * Read a Minix inode on disk.
 */
int minix_read_inode(struct inode *inode)
{
	if (minix_sb(inode->i_sb)->s_version == MINIX_V1)
		return V1_minix_read_inode(inode);
	else
		return V2_minix_read_inode(inode);
}

/*
 * Write a Minix V1 inode on disk.
 */
static int V1_minix_write_inode(struct inode *inode)
{
	struct minix_sb_info *sbi = minix_sb(inode->i_sb);
	struct minix_inode *raw_inode;
	struct buffer_head *bh;
	int inodes_per_block, i;
	uint32_t block;

	/* compute inode store block */
	inodes_per_block = inode->i_sb->s_blocksize / sizeof(struct minix_inode);
	block = 2 + sbi->s_imap_blocks + sbi->s_zmap_blocks + (inode->i_ino - 1) / inodes_per_block;

	/* read inode store block */
	bh = bread(inode->i_dev, block, inode->i_sb->s_blocksize);
	if (!bh) {
		iput(inode);
		return -EIO;
	}

	/* get raw inode */
	raw_inode = &((struct minix_inode *) bh->b_data)[(inode->i_ino - 1) % inodes_per_block];

	/* set on disk inode */
	raw_inode->i_mode = inode->i_mode;
	raw_inode->i_uid = inode->i_uid;
	raw_inode->i_size = inode->i_size;
	raw_inode->i_time = inode->i_mtime;
	raw_inode->i_gid = inode->i_gid;
	raw_inode->i_nlinks = inode->i_nlinks;
	if (S_ISCHR(inode->i_mode) || S_ISBLK(inode->i_mode))
		raw_inode->i_zone[0] = inode->i_rdev;
	else
		for (i = 0; i < 9; i++)
			raw_inode->i_zone[i] = inode->u.minix_i.u.i1_data[i];

	/* write inode block */
	mark_buffer_dirty(bh);
	brelse(bh);

	return 0;
}

/*
 * Write a Minix V2 inode on disk.
 */
static int V2_minix_write_inode(struct inode *inode)
{
	struct minix_sb_info *sbi = minix_sb(inode->i_sb);
	struct minix2_inode *raw_inode;
	struct buffer_head *bh;
	int inodes_per_block, i;
	uint32_t block;

	/* compute inode store block */
	inodes_per_block = inode->i_sb->s_blocksize / sizeof(struct minix2_inode);
	block = 2 + sbi->s_imap_blocks + sbi->s_zmap_blocks + (inode->i_ino - 1) / inodes_per_block;

	/* read inode store block */
	bh = bread(inode->i_dev, block, inode->i_sb->s_blocksize);
	if (!bh) {
		iput(inode);
		return -EIO;
	}

	/* get raw inode */
	raw_inode = &((struct minix2_inode *) bh->b_data)[(inode->i_ino - 1) % inodes_per_block];

	/* set on disk inode */
	raw_inode->i_mode = inode->i_mode;
	raw_inode->i_uid = inode->i_uid;
	raw_inode->i_size = inode->i_size;
	raw_inode->i_atime = inode->i_atime;
	raw_inode->i_mtime = inode->i_mtime;
	raw_inode->i_ctime = inode->i_ctime;
	raw_inode->i_gid = inode->i_gid;
	raw_inode->i_nlinks = inode->i_nlinks;
	if (S_ISCHR(inode->i_mode) || S_ISBLK(inode->i_mode))
		raw_inode->i_zone[0] = inode->i_rdev;
	else
		for (i = 0; i < 10; i++)
			raw_inode->i_zone[i] = inode->u.minix_i.u.i2_data[i];

	/* write inode block */
	mark_buffer_dirty(bh);
	brelse(bh);

	return 0;
}

/*
 * Write a Minix inode on disk.
 */
int minix_write_inode(struct inode *inode)
{
	if (minix_sb(inode->i_sb)->s_version == MINIX_V1)
		return V1_minix_write_inode(inode);
	else
		return V2_minix_write_inode(inode);
}

/*
 * Put an inode.
 */
int minix_put_inode(struct inode *inode)
{
	/* check inode */
	if (!inode)
		return -EINVAL;

	/* truncate and free inode */
	if (!inode->i_count && !inode->i_nlinks) {
		inode->i_size = 0;
		minix_truncate(inode);
		minix_free_inode(inode);
	}

	return 0;
}

/*
 * Get the buffer of a new indirect block, filled with zeros.
 */
static struct buffer_head *minix_get_new_buffer(struct inode *inode, uint32_t block)
{
	struct buffer_head *bh;

	/* get buffer */
	bh = getblk(inode->i_dev, block, inode->i_sb->s_blocksize);
	if (!bh)
		return NULL;

	/* a previous write can still be running */
	wait_on_buffer(bh);

	/* clear it */
	memset(bh->b_data, 0, bh->b_size);
	mark_buffer_dirty(bh);
	mark_buffer_uptodate(bh, 1);

	return bh;
}

/*
 * Get an inode buffer.
 */
static int V1_minix_inode_getblk(struct inode *inode, int inode_block, struct buffer_head **bh_res, int create)
{
	struct minix_inode_info *minix_inode = &inode->u.minix_i;
	struct buffer_head *new_bh = NULL;
	uint32_t block;

	/* existing block */
	if (minix_inode->u.i1_data[inode_block])
		goto found;

	/* don't create a new block */
	if (!create)
		return -EIO;

	/* create a new block */
	block = minix_new_block(inode->i_sb);
	if (!block)
		return -EIO;

	/* indirect block : clear it before linking it, since other tasks can read it at once */
	if (!*bh_res) {
		new_bh = minix_get_new_buffer(inode, block);
		if (!new_bh) {
			minix_free_block(inode->i_sb, block);
			return -EIO;
		}
	}

	/* block was created by another task while we slept */
	if (minix_inode->u.i1_data[inode_block]) {
		brelse(new_bh);
		minix_free_block(inode->i_sb, block);
		goto found;
	}

	/* link block */
	minix_inode->u.i1_data[inode_block] = block;
	inode->i_blocks++;
	mark_inode_dirty(inode);

	/* new indirect block */
	if (new_bh) {
		*bh_res = new_bh;
		return 0;
	}

	/* new data block */
	mark_buffer_new(*bh_res);
	(*bh_res)->b_block = block;
	return 0;
found:
	/* existing block */
	block = minix_inode->u.i1_data[inode_block];

	/* set result */
	if (*bh_res) {
		(*bh_res)->b_block = block;
		return 0;
	}

	/* read block on disk */
	*bh_res = bread(inode->i_dev, block, inode->i_sb->s_blocksize);
	if (!*bh_res)
		return -EIO;

	return 0;
}

/*
 * Get an inode buffer.
 */
static int V2_minix_inode_getblk(struct inode *inode, int inode_block, struct buffer_head **bh_res, int create)
{
	struct minix_inode_info *minix_inode = &inode->u.minix_i;
	struct buffer_head *new_bh = NULL;
	uint32_t block;

	/* existing block */
	if (minix_inode->u.i2_data[inode_block])
		goto found;

	/* don't create a new block */
	if (!create)
		return -EIO;

	/* create new block */
	block = minix_new_block(inode->i_sb);
	if (!block)
		return -EIO;

	/* indirect block : clear it before linking it, since other tasks can read it at once */
	if (!*bh_res) {
		new_bh = minix_get_new_buffer(inode, block);
		if (!new_bh) {
			minix_free_block(inode->i_sb, block);
			return -EIO;
		}
	}

	/* block was created by another task while we slept */
	if (minix_inode->u.i2_data[inode_block]) {
		brelse(new_bh);
		minix_free_block(inode->i_sb, block);
		goto found;
	}

	/* link block */
	minix_inode->u.i2_data[inode_block] = block;
	inode->i_blocks++;
	mark_inode_dirty(inode);

	/* new indirect block */
	if (new_bh) {
		*bh_res = new_bh;
		return 0;
	}

	/* new data block */
	mark_buffer_new(*bh_res);
	(*bh_res)->b_block = block;
	return 0;
found:
	/* existing block */
	block = minix_inode->u.i2_data[inode_block];

	/* set result */
	if (*bh_res) {
		(*bh_res)->b_block = block;
		return 0;
	}

	/* read block on disk */
	*bh_res = bread(inode->i_dev, block, inode->i_sb->s_blocksize);
	if (!*bh_res)
		return -EIO;

	return 0;
}

/*
 * Get a block buffer.
 */
static int V1_minix_block_getblk(struct inode *inode, struct buffer_head *bh, int block_block, struct buffer_head **bh_res, int create)
{
	struct buffer_head *new_bh = NULL;
	uint32_t block;

	if (!bh)
		return -EIO;

	/* existing block */
	if (((uint16_t *) bh->b_data)[block_block])
		goto found;

	/* don't create a new block */
	if (!create)
		goto err;

	/* create new block */
	block = minix_new_block(inode->i_sb);
	if (!block)
		goto err;

	/* indirect block : clear it before linking it, since other tasks can read it at once */
	if (!*bh_res) {
		new_bh = minix_get_new_buffer(inode, block);
		if (!new_bh) {
			minix_free_block(inode->i_sb, block);
			goto err;
		}
	}

	/* block was created by another task while we slept */
	if (((uint16_t *) bh->b_data)[block_block]) {
		brelse(new_bh);
		minix_free_block(inode->i_sb, block);
		goto found;
	}

	/* link block */
	((uint16_t *) bh->b_data)[block_block] = block;
	mark_buffer_dirty(bh);
	brelse(bh);

	/* new indirect block */
	if (new_bh) {
		*bh_res = new_bh;
		return 0;
	}

	/* new data block */
	mark_buffer_new(*bh_res);
	(*bh_res)->b_block = block;
	return 0;
found:
	/* existing block */
	block = ((uint16_t *) bh->b_data)[block_block];

	/* release parent block */
	brelse(bh);

	/* set result */
	if (*bh_res) {
		(*bh_res)->b_block = block;
		return 0;
	}

	/* read block on disk */
	*bh_res = bread(inode->i_dev, block, inode->i_sb->s_blocksize);
	if (!*bh_res)
		return -EIO;

	return 0;
err:
	brelse(bh);
	return -EIO;
}

/*
 * Get a block buffer.
 */
static int V2_minix_block_getblk(struct inode *inode, struct buffer_head *bh, int block_block, struct buffer_head **bh_res, int create)
{
	struct buffer_head *new_bh = NULL;
	uint32_t block;

	if (!bh)
		return -EIO;

	/* existing block */
	if (((uint32_t *) bh->b_data)[block_block])
		goto found;

	/* don't create a new block */
	if (!create)
		goto err;

	/* create new block */
	block = minix_new_block(inode->i_sb);
	if (!block)
		goto err;

	/* indirect block : clear it before linking it, since other tasks can read it at once */
	if (!*bh_res) {
		new_bh = minix_get_new_buffer(inode, block);
		if (!new_bh) {
			minix_free_block(inode->i_sb, block);
			goto err;
		}
	}

	/* block was created by another task while we slept */
	if (((uint32_t *) bh->b_data)[block_block]) {
		brelse(new_bh);
		minix_free_block(inode->i_sb, block);
		goto found;
	}

	/* link block */
	((uint32_t *) bh->b_data)[block_block] = block;
	mark_buffer_dirty(bh);
	brelse(bh);

	/* new indirect block */
	if (new_bh) {
		*bh_res = new_bh;
		return 0;
	}

	/* new data block */
	mark_buffer_new(*bh_res);
	(*bh_res)->b_block = block;
	return 0;
found:
	/* existing block */
	block = ((uint32_t *) bh->b_data)[block_block];

	/* release parent block */
	brelse(bh);

	/* set result */
	if (*bh_res) {
		(*bh_res)->b_block = block;
		return 0;
	}

	/* read block on disk */
	*bh_res = bread(inode->i_dev, block, inode->i_sb->s_blocksize);
	if (!*bh_res)
		return -EIO;

	return 0;
err:
	brelse(bh);
	return -EIO;
}

/*
 * Get or create a block.
 */
static int V1_minix_get_block(struct inode *inode, uint32_t block, struct buffer_head *bh_res, int create)
{
	struct buffer_head *bh1 = NULL, *bh2 = NULL;
	struct super_block *sb = inode->i_sb;
	int ret;

	/* check block number */
	if (block >= minix_sb(sb)->s_max_size / sb->s_blocksize)
		return -EIO;

	/* direct block */
	if (block < 7)
		return V1_minix_inode_getblk(inode, block, &bh_res, create);

	/* indirect block */
	block -= 7;
	if (block < 512) {
		ret = V1_minix_inode_getblk(inode, 7, &bh1, create);
		if (ret)
			return ret;
		return V1_minix_block_getblk(inode, bh1, block, &bh_res, create);
	}

	/* double indirect block */
	block -= 512;
	ret = V1_minix_inode_getblk(inode, 8, &bh1, create);
	if (ret)
		return ret;
	ret = V1_minix_block_getblk(inode, bh1, (block >> 9) & 511, &bh2, create);
	if (ret)
		return ret;
	return V1_minix_block_getblk(inode, bh2, block & 511, &bh_res, create);
}

/*
 * Get or create a block.
 */
static int V2_minix_get_block(struct inode *inode, uint32_t block, struct buffer_head *bh_res, int create)
{
	struct buffer_head *bh1 = NULL, *bh2 = NULL, *bh3 = NULL;
	struct super_block *sb = inode->i_sb;
	int ret;

	/* check block number */
	if (block >= minix_sb(sb)->s_max_size / sb->s_blocksize)
		return -EIO;

	/* direct block */
	if (block < 7)
		return V2_minix_inode_getblk(inode, block, &bh_res, create);

	/* indirect block */
	block -= 7;
	if (block < 256) {
		ret = V2_minix_inode_getblk(inode, 7, &bh1, create);
		if (ret)
			return ret;
		return V2_minix_block_getblk(inode, bh1, block, &bh_res, create);
	}

	/* double indirect block */
	block -= 256;
	if (block < 256 * 256) {
		ret = V2_minix_inode_getblk(inode, 8, &bh1, create);
		if (ret)
			return ret;
		ret = V2_minix_block_getblk(inode, bh1, (block >> 8) & 255, &bh2, create);
		if (ret)
			return ret;
		return V2_minix_block_getblk(inode, bh2, block & 255, &bh_res, create);
	}

	/* triple indirect block */
	block -= 256 * 256;
	ret = V2_minix_inode_getblk(inode, 9, &bh1, create);
	if (ret)
		return ret;
	ret = V2_minix_block_getblk(inode, bh1, (block >> 16) & 255, &bh2, create);
	if (ret)
		return ret;
	ret = V2_minix_block_getblk(inode, bh2, (block >> 8) & 255, &bh3, create);
	if (ret)
		return ret;
	return V2_minix_block_getblk(inode, bh3, block & 255, &bh_res, create);
}

/*
 * Get or create a block.
 */
int minix_get_block(struct inode *inode, uint32_t block, struct buffer_head *bh_res, int create)
{
	if (minix_sb(inode->i_sb)->s_version == MINIX_V1)
		return V1_minix_get_block(inode, block, bh_res, create);
	else
		return V2_minix_get_block(inode, block, bh_res, create);
}

/*
 * Read a minix inode block.
 */
struct buffer_head *minix_bread(struct inode *inode, int block, int create)
{
	struct super_block *sb = inode->i_sb;
	struct buffer_head tmp = { 0 }, *bh;

	/* get block */
	if (minix_get_block(inode, block, &tmp, create))
		return NULL;

	/* new buffer : hash and clear it */
	if (buffer_new(&tmp)) {
		bh = getblk(inode->i_dev, tmp.b_block, sb->s_blocksize);
		if (!bh)
			return NULL;

		memset(bh->b_data, 0, bh->b_size);
		mark_buffer_dirty(bh);
		mark_buffer_uptodate(bh, 1);
		return bh;
	}

	/* read block on disk */
	return bread(inode->i_dev, tmp.b_block, inode->i_sb->s_blocksize);
}
