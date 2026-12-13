#ifndef _BLK_DEV_H_
#define _BLK_DEV_H_

#include <fs/fs.h>
#include <ioctl.h>
#include <dev.h>

#define MAX_SECTORS		254
#define MAX_RW_BUFFERS		64

#define RQ_INACTIVE		-1
#define RQ_ACTIVE		1

#define BLKGETSIZE 		_IO(0x12, 96)
#define BLKROGET		_IO(0x12, 94)
#define BLKSSZGET		_IO(0x12, 104)
#define BLKDISCARDZEROES	_IO(0x12, 124)
#define BLKBSZGET		_IOR(0x12, 112, sizeof(int))
#define BLKBSZSET		_IOW(0x12, 113, sizeof(int))
#define BLKGETSIZE64		_IOR(0x12, 114, sizeof(uint64_t))

/*
 * Block device request.
 */
struct request {
	int			rq_status;
	dev_t			rq_dev;
	int			cmd;
	uint32_t		sector;
	uint32_t		nr_sectors;
	uint32_t		current_nr_sectors;
	char *			buf;
	struct buffer_head *	bh;
	uint32_t		bh_offset;
	struct list_head	bhs_list;
	struct list_head	list;
};

/*
 * Block device.
 */
struct blk_dev {
	struct list_head	queue;			/* pending requests */
	void 			(*request)();		/* handle pending requests */
	int			irq_driven;		/* request() only starts i/o, interrupts do the rest */
};

/* Block devices */
extern struct blk_dev blk_dev[MAX_BLKDEV];
extern size_t *blk_size[MAX_BLKDEV];
extern size_t *blksize_size[MAX_BLKDEV];
extern size_t *hardsect_size[MAX_BLKDEV];

int get_hardsect_size(dev_t dev);
int is_read_only(dev_t dev);
void set_device_ro(dev_t dev, int flag);
int blk_ioctl(dev_t dev, int request, unsigned long arg);
void ll_rw_block(int rw, size_t nr_bhs, struct buffer_head *bhs[]);
void execute_block_requests();
void blk_wait_memory();
struct request *blk_get_next_request(int major);
void end_request(struct request *req, int uptodate);
void init_blk_dev();

#endif
