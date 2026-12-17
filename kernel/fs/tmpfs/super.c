#include <fs/tmp_fs.h>
#include <stdio.h>
#include <stderr.h>
#include <fcntl.h>

/*
 * Get statistics on file system.
 */
static int tmpfs_statfs(struct super_block *sb, struct statfs64 *buf)
{
	memset(buf, 0, sizeof(struct statfs64));
	buf->f_type = sb->s_magic;
	buf->f_bsize = sb->s_blocksize;

	return 0;
}

/*
 * Release a super block.
 */
static void tmpfs_put_super(struct super_block *sb)
{
	UNUSED(sb);
}

/*
 * Superblock operations.
 */
static struct super_operations tmpfs_sops = {
	.put_super		= tmpfs_put_super,
	.read_inode		= tmpfs_read_inode,
	.write_inode		= tmpfs_write_inode,
	.put_inode		= tmpfs_put_inode,
	.statfs			= tmpfs_statfs,
};

/*
 * Create root inode.
 */
static struct inode *tmpfs_mkroot(struct super_block *sb)
{
	struct inode *inode;
	int ret;

	/* create root inode */
	inode = tmpfs_new_inode(sb, S_IFDIR | 0755, 0);
	if (!inode)
		return NULL;

	/* create "." entry in root directory */
	ret = tmpfs_add_entry(inode, ".", 1, inode);
	if (ret)
		goto err;

	/* create ".." entry in root directory */
	ret = tmpfs_add_entry(inode, "..", 2, inode);
	if (ret)
		goto err;

	return inode;
err:
	inode->i_nlinks = 0;
	iput(inode);
	return NULL;
}

/*
 * Read super block.
 */
static struct super_block *tmpfs_read_super(struct super_block *sb, const char *dev_name, void *data, int silent)
{
	/* unused data */
	UNUSED(dev_name);
	UNUSED(data);

	/* set super block */
	sb->s_blocksize = PAGE_SIZE;
	sb->s_blocksize_bits = PAGE_SHIFT;
	sb->s_magic = TMPFS_SUPER_MAGIC;
	sb->s_op = &tmpfs_sops;

	/* get root inode */
	sb->s_root = d_alloc_root(tmpfs_mkroot(sb));
	if (!sb->s_root)
		goto err_root_inode;

	return sb;
err_root_inode:
	if (!silent)
		printk("[Tmp-fs] Can't create root inode\n");
	sb->s_dev = 0;
	return NULL;
}

/*
 * Tmp file system.
 */
static struct file_system_type tmp_fs = {
	.name		= "tmpfs",
	.flags		= 0,
	.read_super	= tmpfs_read_super,
};

/*
 * Init tmp file system.
 */
int init_tmp_fs()
{
	return register_filesystem(&tmp_fs);
}
