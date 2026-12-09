#include <drivers/char/mem.h>
#include <stdio.h>
#include <stderr.h>
#include <math.h>
#include <dev.h>

/*
 * Read null device.
 */
static int null_read(struct file *filp, char *buf, size_t n, off_t *ppos)
{
	UNUSED(filp);
	UNUSED(buf);
	UNUSED(n);
	UNUSED(ppos);
	return 0;
}

/*
 * Write to null device.
 */
static int null_write(struct file *filp, const char *buf, size_t n, off_t *ppos)
{
	UNUSED(filp);
	UNUSED(buf);
	UNUSED(n);
	UNUSED(ppos);
	return n;
}

/*
 * Read zero device.
 */
static int zero_read(struct file *filp, char *buf, size_t n, off_t *ppos)
{
	UNUSED(filp);
	UNUSED(ppos);
	memset(buf, 0, n);
	return n;
}

/*
 * Write to zero device.
 */
static int zero_write(struct file *filp, const char *buf, size_t n, off_t *ppos)
{
	UNUSED(filp);
	UNUSED(buf);
	UNUSED(n);
	UNUSED(ppos);
	return n;
}

/*
 * Read random device.
 */
int random_read(struct file *filp, char *buf, size_t n, off_t *ppos)
{
	uint32_t r = 0;
	size_t i;

 	/* unused filp */
 	UNUSED(filp);
 	UNUSED(ppos);

	/* fill exactly n bytes (no alignment assumption) */
	for (i = 0; i < n; i++) {
		if ((i & 3) == 0)
			r = rand();

		buf[i] = (uint8_t) r;
		r >>= 8;
	}

 	return n;
}

/*
 * Write to random device.
 */
static int random_write(struct file *filp, const char *buf, size_t n, off_t *ppos)
{
	UNUSED(filp);
	UNUSED(buf);
	UNUSED(n);
	UNUSED(ppos);
	return n;
}

/*
 * Null device file operations.
 */
static struct file_operations null_fops = {
	.read		= null_read,
	.write		= null_write,
};

/*
 * Zero device file operations.
 */
static struct file_operations zero_fops = {
	.read		= zero_read,
	.write		= zero_write,
};

/*
 * Random device file operations.
 */
static struct file_operations random_fops = {
	.read		= random_read,
	.write		= random_write,
};

/*
 * Open a memory device.
 */
static int memory_open(struct inode *inode, struct file *filp)
{
	/* check inode */
	if (!inode)
		return -EINVAL;

	/* get file operations */
	switch (minor(inode->i_rdev)) {
		case 3:
			filp->f_op = &null_fops;
			break;
		case 5:
			filp->f_op = &zero_fops;
			break;
		case 8:
		case 9:
			filp->f_op = &random_fops;
			break;
		default:
			return -ENXIO;
	}

	/* open specific device */
	if (filp->f_op && filp->f_op->open)
		return filp->f_op->open(inode, filp);

	return 0;
}

/*
 * Memory device file operations.
 */
static struct file_operations memory_fops = {
	.open		= memory_open,
};

/*
 * Init memory devices.
 */
int init_mem_devices()
{
	return register_chrdev(DEV_MEMORY_MAJOR, "mem", &memory_fops);
}
