#ifndef _FS_H_
#define _FS_H_

#include <lib/list.h>
#include <lib/semaphore.h>
#include <fs/stat.h>
#include <fs/poll.h>
#include <fs/statfs.h>
#include <fs/minix_i.h>
#include <fs/ext2_i.h>
#include <fs/pipe_i.h>
#include <fs/tmp_i.h>
#include <fs/iso_i.h>
#include <fs/proc_i.h>
#include <ipc/signal.h>
#include <x86/bitops.h>
#include <net/socket.h>
#include <mm/paging.h>
#include <uio.h>
#include <time.h>
#include <string.h>

#define NR_FILE				256
#define NR_SUPER			256
#define MAX_INODES			4096
#define PATH_MAX			4096
#define MAX_FILE_SIZE			0xFFFFF000LL

#define MS_RDONLY			1
#define MS_NOSUID			2
#define MS_NOEXEC			8
#define MS_REMOUNT			32

#define FS_REQUIRES_DEV			1

#define RENAME_NOREPLACE		(1 << 0)
#define RENAME_EXCHANGE			(1 << 1)
#define RENAME_WHITEOUT			(1 << 2)

#define BLOCK_SIZE_BITS			10
#define BLOCK_SIZE			(1 << BLOCK_SIZE_BITS)

#define READ				0
#define WRITE				1

#define I_DIRTY				1		/* inode must be written on disk */
#define I_LOCK				2		/* inode is being read or written */
#define I_FREEING			3		/* inode is being released */
#define I_BAD				4		/* inode can't be read */
#define I_PINNED			5		/* inode only exists in memory : don't reuse it while it has links */

#define MAY_EXEC			1
#define MAY_WRITE			2
#define MAY_READ			4

#define BH_Uptodate			0
#define BH_Dirty			1
#define BH_New				2
#define BH_Lock				3

#define IS_RDONLY(inode)		(((inode)->i_sb) && ((inode)->i_sb->s_flags & MS_RDONLY))
#define IS_NOSUID(inode)		(((inode)->i_sb) && ((inode)->i_sb->s_flags & MS_NOSUID))
#define IS_NOEXEC(inode)		(((inode)->i_sb) && ((inode)->i_sb->s_flags & MS_NOEXEC))

#define DNAME_INLINE_LEN		16

#define ERR_PTR(err)			((void *) ((long) (err)))
#define ERR_CAST(ptr)			((void *) (ptr))
#define PTR_ERR(ptr)			((long) (ptr))
#define IS_ERR(ptr)			((unsigned long) (ptr) > (unsigned long) (-1000))

struct super_block;
struct files_struct;
struct flock;
struct flock64;

/*
 * Buffer structure.
 */
struct buffer_head {
	uint32_t			b_block;		/* block number */
	char *				b_data;			/* data */
	size_t				b_size;			/* block size */
	int				b_count;		/* reference counter */
	uint32_t			b_state;		/* buffer state */
	dev_t				b_dev;			/* device number */
	uint32_t			b_rsector;		/* real location on disk */
	struct page *			b_page;			/* page */
	struct buffer_head *		b_this_page;		/* next buffer in page */
	struct list_head		b_list;			/* next buffer in list */
	struct list_head		b_list_req;		/* next buffer in request */
	struct buffer_head *		b_next_hash;		/* next buffer in hash list */
	struct buffer_head *		b_prev_hash;		/* previous buffer in hash list */
	struct wait_queue_head		b_wait;			/* tasks waiting for this buffer */
	void *				b_private;		/* private data */
	void				(*b_end_io)(struct buffer_head *, int);
};

/*
 * File system structure.
 */
struct file_system_type {
	const char *			name;
	int				flags;
	struct super_block *		(*read_super)(struct super_block *, const char *, void *, int);
	struct file_system_type *	next;
};

/*
 * Dentry operations.
 */
struct dentry_operations {
	int (*d_delete)(struct dentry *);
	int (*d_revalidate)(struct dentry *);
};

/*
 * Generic super block.
 */
struct super_block {
	dev_t				s_dev;
	size_t				s_blocksize;
	uint8_t				s_blocksize_bits;
	void *				s_fs_info;
	uint32_t			s_magic;
	uint32_t			s_flags;
	struct file_system_type *	s_type;
	struct dentry *			s_root;
	struct super_operations *	s_op;
	struct list_head		s_list;
};

/*
 * Generic inode.
 */
struct inode {
	uint16_t			i_mode;
	uint16_t			i_nlinks;
	uid_t				i_uid;
	gid_t				i_gid;
	uint32_t			i_size;
	uint32_t			i_blocks;
	time_t				i_atime;
	time_t				i_mtime;
	time_t				i_ctime;
	ino_t				i_ino;
	struct super_block *		i_sb;
	int				i_count;
	uint32_t			i_state;
	struct wait_queue_head		i_wait;
	struct semaphore		i_sem;
	struct inode_operations *	i_op;
	dev_t				i_dev;
	dev_t				i_rdev;
	char				i_pipe;
	char				i_shm;
	char				i_sock;
	struct list_head		i_pages;
	struct list_head		i_dentry;
	struct list_head		i_list;
	struct vm_area *		i_mmap;
	struct file_lock *		i_flock;
	struct inode *			i_next_hash;
	struct inode *			i_prev_hash;
	union {
		struct minix_inode_info		minix_i;
		struct ext2_inode_info		ext2_i;
		struct pipe_inode_info		pipe_i;
		struct tmpfs_inode_info		tmp_i;
		struct isofs_inode_info		iso_i;
		struct proc_inode_info		proc_i;
		struct socket			socket_i;
		void *				generic_i;
	} u;
};

/*
 * String.
 */
struct qstr {
	char *				name;
	size_t				len;
	uint32_t			hash;
};

/*
 * Dentry.
 */
struct dentry {
	int				d_count;
	struct inode *			d_inode;
	struct dentry *			d_parent;
	struct dentry *			d_mounts;
	struct dentry *			d_covers;
	struct list_head		d_hash;
	struct list_head		d_alias;
	struct list_head		d_lru;
	struct list_head		d_child;
	struct list_head		d_subdirs;
	struct super_block *		d_sb;
	struct dentry_operations *	d_op;
	struct qstr			d_name;
	char				d_iname[DNAME_INLINE_LEN];
	void *				d_private;
};

/*
 * File owner.
 */
struct fown {
	pid_t				pid;
	uid_t				uid;
	uid_t				euid;
	int				signum;
};

/*
 * Opened file.
 */
struct file {
	uint16_t			f_mode;
	int				f_flags;
	off_t				f_pos;
	int				f_count;
	struct dentry *			f_dentry;
	struct fown			f_owner;
	void *				f_private;
	struct file_operations *	f_op;
};

/*
 * Directory entry (used by libc and getdents system call).
 */
struct dirent {
	ino_t				d_inode;
	off_t				d_off;
	unsigned short			d_reclen;
	unsigned char			d_type;
	char				d_name[];
};

/*
 * Directory entry (used by libc and getdents system call).
 */
struct dirent64 {
	uint64_t			d_inode;
	int64_t				d_off;
	unsigned short			d_reclen;
	unsigned char			d_type;
	char				d_name[];
};

/*
 * Super operations.
 */
struct super_operations {
	void (*put_super)(struct super_block *);
	int (*read_inode)(struct inode *);
	int (*write_inode)(struct inode *);
	int (*put_inode)(struct inode *);
	int (*statfs)(struct super_block *, struct statfs64 *);
};

/*
 * Inode operations.
 */
struct inode_operations {
	struct file_operations *fops;
	struct dentry *(*lookup)(struct inode *, struct dentry *);
	int (*create)(struct inode *, struct dentry *, mode_t);
	struct dentry *(*follow_link)(struct dentry *, struct dentry *);
	ssize_t (*readlink)(struct dentry *, char *, size_t);
	int (*link)(struct inode *, struct inode *, struct dentry *dentry);
	int (*unlink)(struct inode *, struct dentry *);
	int (*symlink)(struct inode *, struct dentry *, const char *);
	int (*mkdir)(struct inode *, struct dentry *, mode_t);
	int (*rmdir)(struct inode *, struct dentry *);
	int (*rename)(struct inode *, struct dentry *, struct inode *, struct dentry *);
	int (*mknod)(struct inode *, struct dentry *, mode_t, dev_t);
	void (*truncate)(struct inode *);
	int (*bmap)(struct inode *, uint32_t);
	int (*get_block)(struct inode *, uint32_t, struct buffer_head *, int create);
	int (*readpage)(struct inode *, struct page *);
	int (*prepare_write)(struct inode *, struct page *, uint32_t, uint32_t);
	int (*commit_write)(struct inode *, struct page *, uint32_t, uint32_t);
};

/*
 * Fill in a directory prototype.
 */
typedef int (*filldir_t)(void *, const char *, size_t, off_t, ino_t);

/*
 * File operations.
 */
struct file_operations {
	int (*open)(struct inode *, struct file *file);
	int (*release)(struct inode *, struct file *file);
	int (*read)(struct file *, char *, size_t, off_t *);
	int (*write)(struct file *, const char *, size_t, off_t *);
	int (*llseek)(struct file *, off_t, int);
	int (*readdir)(struct file *, void *, filldir_t);
	int (*poll)(struct file *, struct poll_table *);
	int (*ioctl)(struct inode *inode, struct file *, int, unsigned long);
	int (*mmap)(struct file *, struct vm_area *);
};

/*
 * Last argument of pselect6 system call.
 */
struct pselect6_arg {
	const sigset_t *	sigmask;
	size_t			sigsetsize;
};

/* files table */
extern struct file filp_table[NR_FILE];
extern uint32_t buffermem_pages;

/* super operations */
int register_filesystem(struct file_system_type *fs);
int get_filesystem_list(char *buf, int count);
int get_vfs_mount_list(char *buf, int count);

/* buffer operations */
#define buffer_uptodate(bh)			test_bit(&(bh)->b_state, BH_Uptodate)
#define buffer_dirty(bh)			test_bit(&(bh)->b_state, BH_Dirty)
#define buffer_new(bh)				test_bit(&(bh)->b_state, BH_New)
#define buffer_locked(bh)			test_bit(&(bh)->b_state, BH_Lock)
#define bh_offset(bh)				((unsigned long) (bh)->b_data & ~PAGE_MASK)

/*
 * Get a reference on a buffer (atomic : references are also released by interrupts, at the end of i/o).
 */
static inline void get_bh(struct buffer_head *bh)
{
	__asm__ __volatile__("incl %0" : "+m" (bh->b_count) : : "cc");
}

/*
 * Release a reference on a buffer.
 */
static inline void put_bh(struct buffer_head *bh)
{
	__asm__ __volatile__("decl %0" : "+m" (bh->b_count) : : "cc");
}

void set_bh_page(struct buffer_head *bh, struct page *page, int offset);
void wait_on_buffer(struct buffer_head *bh);
void lock_buffer(struct buffer_head *bh);
void unlock_buffer(struct buffer_head *bh);
void mark_buffer_clean(struct buffer_head *bh);
void mark_buffer_dirty(struct buffer_head *bh);
void mark_buffer_uptodate(struct buffer_head *bh, int on);
void mark_buffer_new(struct buffer_head *bh);
struct buffer_head *find_buffer(dev_t dev, uint32_t block, size_t blocksize);
struct buffer_head *bread(dev_t dev, uint32_t block, size_t blocksize);
int brw_page(int rw, struct page *page, dev_t dev, uint32_t *blocks, size_t nr_blocks, size_t size);
void brelse(struct buffer_head *bh);
void bforget(dev_t dev, uint32_t block, size_t blocksize);
void sync_dev(dev_t dev);
void invalidate_buffers(dev_t dev);
void sync_buffers(dev_t dev);
int bdflush(void *arg);
void init_buffer();
struct buffer_head *getblk(dev_t dev, uint32_t block, size_t blocksize);
void free_async_buffers(struct buffer_head *bh);
int try_to_free_buffers(struct page *page);
void set_blocksize(dev_t dev, size_t blocksize);
int generic_block_bmap(struct inode *inode, uint32_t block);
int generic_block_read(struct file *filp, char *buf, size_t count, off_t *ppos);
int generic_block_write(struct file *filp, const char *buf, size_t count, off_t *ppos);
int generic_readpage(struct inode *inode, struct page *page);
int generic_file_read(struct file *filp, char *buf, size_t count, off_t *ppos);
int generic_file_write(struct file *filp, const char *buf, size_t count, off_t *ppos);
int generic_prepare_write(struct inode *inode, struct page *page, uint32_t from, uint32_t to);
int generic_commit_write(struct inode *inode, struct page *page, uint32_t from, uint32_t to);

/* inode operations */
void mark_inode_dirty(struct inode *inode);
struct inode *iget(struct super_block *sb, ino_t ino);
void iput(struct inode *inode);
struct inode *get_empty_inode(struct super_block *sb);
void clear_inode(struct inode *inode);
void invalidate_inodes(struct super_block *sb);
void add_to_inode_cache(struct inode *inode);
struct inode *find_inode(struct super_block *sb, ino_t ino);
void sync_inodes(dev_t dev);
void update_atime(struct inode *inode);
void init_inode();

/* dentry operations */
uint32_t init_name_hash();
uint32_t partial_name_hash(char c, uint32_t prev_hash);
uint32_t end_name_hash(uint32_t hash);
uint32_t full_name_hash(const char *name, size_t len);
struct dentry *dget(struct dentry *dentry);
void dput(struct dentry *dentry);
struct dentry *d_alloc(struct dentry *parent, const struct qstr *name);
struct dentry *d_alloc_root(struct inode *root_inode);
void d_drop(struct dentry *dentry);
int d_invalidate(struct dentry *dentry);
void d_free(struct dentry *dentry);
void d_instantiate(struct dentry *dentry, struct inode *inode);
void d_add(struct dentry *dentry, struct inode *inode);
void d_delete(struct dentry *dentry);
void d_move(struct dentry *dentry, struct dentry *target);
struct dentry *d_lookup(struct dentry *parent, struct qstr *name);
struct dentry *d_hash_and_lookup(struct dentry *dir, struct qstr *name);
ino_t find_inode_number(struct dentry *dir, struct qstr *name);
void shrink_dcache_memory(int priority);
void shrink_dcache_sb(struct super_block *sb);
void shrink_dcache_parent(struct dentry *parent);
int prune_dcache(int dentries_count, int inodes_count);
void init_dcache();
char *d_path(struct dentry *dentry, char *buf, int len, int *error);

/* file operations */
struct file *fget(int fd);
void fput(struct file *filp);
int get_unused_fd();
struct file *get_empty_filp();
int init_private_file(struct file *filp, struct dentry *dentry, mode_t mode);

/* name operations */
int permission(struct inode *inode, int mask);
struct dentry *lookup_dentry(int dirfd, struct dentry *base, const char *pathname, int follow_link);
struct dentry *namei(int dirfd, const char *pathname, int follow_link);
struct dentry *user_namei(int dirfd, const char *upathname, int follow_link);
struct dentry *open_namei(int dirfd, const char *pathname, int flags, mode_t mode);
char *page_getlink(struct dentry *dentry, struct page **ppage);
int vfs_readlink(char *buf, size_t bufsize, const char *link);
ssize_t page_readlink(struct dentry *dentry, char *buf, size_t bufsize);
struct dentry *page_follow_link(struct dentry *dentry, struct dentry *base);

/* character/block devices operations */
int register_chrdev(int major, const char *name, struct file_operations *fops);
int register_blkdev(int major, const char *name, struct file_operations *fops);
int unregister_chrdev(int major, const char *name);
int unregister_blkdev(int major, const char *name);
int blkdev_open(struct inode *inode, struct file *filp);
size_t get_device_list(char *page);

/* character/block devices inode operations */
extern struct inode_operations chrdev_iops;
extern struct inode_operations blkdev_iops;

/* fifo operations */
extern struct file_operations read_fifo_fops;
extern struct file_operations write_fifo_fops;
extern struct file_operations rdwr_fifo_fops;
extern struct file_operations connecting_fifo_fops;
void init_fifo(struct inode *inode);
void pipe_free_buffer(struct inode *inode);

/* locks operations */
int fcntl_lock(int fd, struct file *filp, int cmd, struct flock *uflock);
int fcntl_lock64(int fd, struct file *filp, int cmd, struct flock64 *uflock);
void remove_locks(struct file *filp, struct files_struct *owner);

/* filemap operations */
int generic_file_mmap(struct file *filp, struct vm_area *vma);

/* generic operations */
int do_mount_root(dev_t dev, const char *dev_name, int flags);
int close_fp(struct file *filp, struct files_struct *files);
int do_truncate(struct inode *inode, off_t length);
struct dentry *do_mknod(int dirfd, const char *pathname, mode_t mode, dev_t dev);

/* system calls */
long sys_access(const char *filename, mode_t mode);
long sys_faccessat(int dirfd, const char *pathname, mode_t mode, int flags);
long sys_faccessat2(int dirfd, const char *pathname, mode_t mode, int flags);
long sys_fadvise64(int fd, off_t offset, off_t len, int advice);
long sys_mount(char *dev_name, char *dir_name, char *type, unsigned long flags, void *data);
long sys_umount(const char *target);
long sys_umount2(const char *target, int flags);
long sys_open(const char *pathname, int flags, mode_t mode);
long sys_openat(int dirfd, const char *pathname, int flags, mode_t mode);
long sys_creat(const char *pathname, mode_t mode);
long sys_close(int fd);
long sys_chmod(const char *pathname, mode_t mode);
long sys_fchmod(int fd, mode_t mode);
long sys_fchmodat(int dirfd, const char *pathname, mode_t mode, unsigned int flags);
long sys_chown(const char *pathname, uid_t owner, gid_t group);
long sys_lchown(const char *pathname, uid_t owner, gid_t group);
long sys_fchown(int fd, uid_t owner, gid_t group);
long sys_fchownat(int dirfd, const char *pathname, uid_t owner, gid_t group, unsigned int flags);
long sys_utimensat(int dirfd, const char *pathname, struct old_timespec *times, int flags);
long sys_chroot(const char *path);
long sys_chdir(const char *path);
long sys_fchdir(int fd);
long sys_getcwd(char *buf, size_t size);
long sys_dup(int oldfd);
long sys_dup2(int oldfd, int newfd);
long sys_fcntl(int fd, int cmd, unsigned long arg);
long sys_ioctl(int fd, unsigned long request, unsigned long arg);
long sys_mkdir(const char *filename, mode_t mode);
long sys_mkdirat(int dirfd, const char *pathname, mode_t mode);
long sys_link(const char *oldpath, const char *newpath);
long sys_linkat(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, int flags);
long sys_symlink(const char *target, const char *linkpath);
long sys_symlinkat(const char *target, int newdirfd, const char *linkpath);
long sys_unlink(const char *pathname);
long sys_unlinkat(int dirfd, const char *pathname, int flags);
long sys_rmdir(const char *pathname);
ssize_t sys_readlink(const char *pathname, char *buf, size_t bufsize);
ssize_t sys_readlinkat(int dirfd, const char *pathname, char *buf, size_t bufsize);
long sys_rename(const char *oldpath, const char *newpath);
long sys_renameat(int olddirfd, const char *oldpath, int newdirfd, const char *newpath);
long sys_renameat2(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, unsigned int flags);
long sys_mknod(const char *pathname, mode_t mode, dev_t dev);
long sys_pipe(int pipefd[2]);
long sys_pipe2(int pipefd[2], int flags);
off_t sys_lseek(int fd, off_t offset, int whence);
long sys_llseek(int fd, uint32_t offset_high, uint32_t offset_low, off_t *result, int whence);
long sys_read(int fd, char *buf, int count);
long sys_write(int fd, const char *buf, int count);
ssize_t sys_readv(int fd, const struct iovec *iov, int iovcnt);
ssize_t sys_writev(int fd, const struct iovec *iov, int iovcnt);
long sys_pread64(int fd, void *buf, size_t count, off_t offset);
long sys_pwrite64(int fd, const void *buf, size_t count, off_t offset);
long sys_getdents64(int fd, void *dirp, size_t count);
long sys_poll(struct pollfd *fds, size_t nfds, int timeout);
long sys_ppoll(struct pollfd *fds, size_t nfds, struct old_timespec *ts, const sigset_t *sigmask);
long sys_select(int nfds, fd_set_t *readfds, fd_set_t *writefds, fd_set_t *exceptfds, struct old_timeval *timeout);
long sys_pselect6(int nfds, fd_set_t *readfds, fd_set_t *writefds, fd_set_t *exceptfds, struct old_timespec *timeout, struct pselect6_arg *arg);
long sys_stat64(const char *pathname, struct stat64 *statbuf);
long sys_lstat64(const char *pathname, struct stat64 *statbuf);
long sys_fstat64(int fd, struct stat64 *statbuf);
long sys_fstatat64(int dirfd, const char *pathname, struct stat64 *statbuf, int flags);
long sys_statx(int dirfd, const char *pathname, int flags, unsigned int mask, struct statx *statbuf);
long sys_statfs64(const char *path, size_t size, struct statfs64 *buf);
long sys_stat(const char *pathname, struct old_stat *statbuf);
long sys_fstat(int fd, struct old_stat *statbuf);
long sys_fstatfs64(int fd, size_t size, struct statfs64 *buf);
long sys_truncate64(const char *pathname, off_t length);
long sys_ftruncate64(int fd, off_t length);
long sys_sync();
long sys_fsync(int fd);
long sys_fdatasync(int fd);
ssize_t sys_sendfile64(int fd_out, int fd_in, off_t *offset, size_t count);
long sys_vhangup();

/*
 * Compute block size in bits from block in size in byte.
 */
static inline uint32_t blksize_bits(uint32_t size)
{
	uint32_t bits = 8;

	do {
		bits++;
		size >>= 1;
	} while (size > 256);

	return bits;
}

#endif
