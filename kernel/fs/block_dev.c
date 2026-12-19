#include <fs/fs.h>
#include <drivers/block/blk_dev.h>
#include <stderr.h>
#include <asm/uaccess.h>
#include <stdio.h>
#include <string.h>

/*
 * Generic block read.
 */
int generic_block_read(struct file *filp, char *buf, size_t count, off_t *ppos)
{
	size_t blocksize, pos, nr_chars, left;
	struct buffer_head *bh;
	unsigned long ret;
	off_t size;
	dev_t dev;

	/* check size */
	if (!count)
		return 0;

	/* get device */
	dev = filp->f_dentry->d_inode->i_rdev;

	/* get blocksize */
	blocksize = BLOCK_SIZE;
	if (blksize_size[major(dev)] && blksize_size[major(dev)][minor(dev)])
		blocksize = blksize_size[major(dev)][minor(dev)];

	/* get device size */
	if (blk_size[major(dev)])
		size = (off_t) blk_size[major(dev)][minor(dev)] << BLOCK_SIZE_BITS;
	else
		size = INT_MAX;

	/* limit to device */
	if (*ppos > size)
		return 0;
	if (*ppos + (off_t) count > size)
		count = size - *ppos;

	left = count;
	while (left > 0) {
		/* read block */
		bh = bread(dev, *ppos / blocksize, blocksize);
		if (!bh)
			break;

		/* find position and number of chars to read */
		pos = *ppos % blocksize;
		nr_chars = blocksize - pos <= left ? blocksize - pos : left;

		/* copy into buffer */
		ret = __copy_user(buf, bh->b_data + pos, nr_chars);

		/* release block */
		brelse(bh);

		/* bad user buffer */
		if (ret)
			return left == count ? -EFAULT : (int) (count - left);

		/* update sizes */
		*ppos += nr_chars;
		buf += nr_chars;
		left -= nr_chars;
	}

	return count - left;
}

/*
 * Generic block write.
 */
int generic_block_write(struct file *filp, const char *buf, size_t count, off_t *ppos)
{
	size_t blocksize, pos, nr_chars, left;
	struct buffer_head *bh;
	unsigned long ret;
	off_t size;
	dev_t dev;

	/* check size */
	if (!count)
		return 0;

	/* get device */
	dev = filp->f_dentry->d_inode->i_rdev;

	/* get blocksize */
	blocksize = BLOCK_SIZE;
	if (blksize_size[major(dev)] && blksize_size[major(dev)][minor(dev)])
		blocksize = blksize_size[major(dev)][minor(dev)];

	/* get device size */
	if (blk_size[major(dev)])
		size = (off_t) blk_size[major(dev)][minor(dev)] << BLOCK_SIZE_BITS;
	else
		size = INT_MAX;

	/* limit to device */
	if (*ppos > size)
		return 0;
	if (*ppos + (off_t) count > size)
		count = size - *ppos;

	left = count;
	while (left > 0) {
		/* read block */
		bh = bread(dev, *ppos / blocksize, blocksize);
		if (!bh)
			break;

		/* find position and number of chars to write */
		pos = *ppos % blocksize;
		nr_chars = blocksize - pos <= left ? blocksize - pos : left;

		/* copy into block buffer */
		ret = __copy_user(bh->b_data + pos, buf, nr_chars);

		/* release block */
		mark_buffer_dirty(bh);
		brelse(bh);

		/* bad user buffer */
		if (ret)
			return left == count ? -EFAULT : (int) (count - left);

		/* update sizes */
		*ppos += nr_chars;
		buf += nr_chars;
		left -= nr_chars;
	}

	return count - left;
}

/*
 * Generic block device ioctl.
 */
int blk_ioctl(dev_t dev, int request, unsigned long arg)
{
	int val;

	if (!dev)
		return -EINVAL;

	switch (request) {
		case BLKROGET:
		 	*((int *) arg) = is_read_only(dev) != 0;
			break;
		case BLKBSZGET:
			val = BLOCK_SIZE;
			if (blksize_size[major(dev)])
				val = blksize_size[major(dev)][minor(dev)];
			*((int *) arg) = val;
			break;
		case BLKBSZSET:
			if (!dev || !arg)
				return -EINVAL;
			if (arg > PAGE_SIZE || arg < 512 || (arg & (arg - 1)))
				return -EINVAL;
			set_blocksize(dev, arg);
			break;
		case BLKSSZGET:
		 	*((uint32_t *) arg) = get_hardsect_size(dev);
			break;
		default:
			return -EINVAL;
	}

	return 0;
}
