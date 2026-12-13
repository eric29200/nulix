#include <drivers/block/blk_dev.h>
#include <proc/sched.h>
#include <mm/highmem.h>
#include <x86/interrupt.h>
#include <stderr.h>
#include <stdio.h>

#define NR_REQUEST		128

/* block devices */
struct blk_dev blk_dev[MAX_BLKDEV];
static long ro_bits[MAX_BLKDEV][8] = { 0 };
size_t *blk_size[MAX_BLKDEV] = { NULL, };
size_t *blksize_size[MAX_BLKDEV] = { NULL, };
size_t *hardsect_size[MAX_BLKDEV] = { NULL, };

/* requests */
static struct request all_requests[NR_REQUEST];
static DECLARE_WAIT_QUEUE_HEAD(wait_for_request);

/*
 * Get hard sector size.
 */
int get_hardsect_size(dev_t dev)
{
	int major = major(dev), minor = minor(dev);

	if (hardsect_size[major] && hardsect_size[major][minor])
		return hardsect_size[major][minor];

	return 512;
}

/*
 * Is a device read only ?
 */
int is_read_only(dev_t dev)
{
	int major, minor;

	major = major(dev);
	minor = minor(dev);

	if (major < 0 || major >= MAX_BLKDEV)
		return 0;

	return ro_bits[major][minor >> 5] & (1 << (minor & 31));
}

/*
 * Set/Unset a device read only.
 */
void set_device_ro(dev_t dev, int flag)
{

	int major, minor;

	major = major(dev);
	minor = minor(dev);

	if (major < 0 || major >= MAX_BLKDEV)
		return;

	if (flag)
		ro_bits[major][minor >> 5] |= 1 << (minor & 31);
	else
		ro_bits[major][minor >> 5] &= ~(1 << (minor & 31));
}

/*
 * Get next request of a device and remove it from queue.
 */
struct request *blk_get_next_request(int major)
{
	struct request *req = NULL;
	unsigned long flags;

	irq_save(flags);
	if (!list_empty(&blk_dev[major].queue)) {
		req = list_first_entry(&blk_dev[major].queue, struct request, list);
		list_del(&req->list);
	}
	irq_restore(flags);

	return req;
}

/*
 * End a request.
 */
void end_request(struct request *req, int uptodate)
{
	struct list_head *pos, *n;
	struct buffer_head *bh;
	unsigned long flags;

	/* disable interrupts */
	irq_save(flags);

	/* end i/o */
	list_for_each_safe(pos, n, &req->bhs_list) {
		bh = list_entry(pos, struct buffer_head, b_list_req);
		list_del(&bh->b_list_req);
		bh->b_end_io(bh, uptodate);
	}

	/* mark request inactive */
	req->rq_status = RQ_INACTIVE;
	wake_up(&wait_for_request);

	/* restore interrupts */
	irq_restore(flags);
}

/*
 * Execute requests.
 */
void execute_block_requests()
{
	size_t i;

	/* execute requests */
	for (i = 0; i < MAX_BLKDEV; i++)
		if (blk_dev[i].request && !list_empty(&blk_dev[i].queue))
			blk_dev[i].request();
}

/*
 * Wait for some memory to be released by the end of i/o.
 */
void blk_wait_memory()
{
	execute_block_requests();
	current->state = TASK_SLEEPING;
	schedule_timeout(1);
}

/*
 * Get a free request.
 */
static struct request *get_request(dev_t dev)
{
	size_t i, n = NR_REQUEST;

	/* handling a loop request needs other requests : don't let loop devices take them all */
	if (major(dev) == DEV_LOOP_MAJOR)
		n /= 2;

	for (i = 0; i < n; i++)
		if (all_requests[i].rq_status == RQ_INACTIVE)
			goto found;

	return NULL;
found:
	all_requests[i].rq_status = RQ_ACTIVE;
	all_requests[i].rq_dev = dev;
	return &all_requests[i];
}

/*
 * Get a free request.
 */
static struct request *get_request_wait(dev_t dev)
{
	struct request *req = NULL;
	unsigned long flags;

	for (;;) {
		/* get a request */
		req = get_request(dev);
		if (req)
			break;

		/* execute block requests */
		execute_block_requests();

		/* retry or wait for the end of a request */
		irq_save(flags);
		req = get_request(dev);
		if (!req)
			sleep_on(&wait_for_request);
		irq_restore(flags);

		if (req)
			break;
	}

	return req;
}

/*
 * Create a bounce buffer if needed.
 */
struct buffer_head *blk_queue_bounce(int rw, struct buffer_head *bh)
{
	struct buffer_head *bh_bounce;

	/* kernel/user page */
	if (bh->b_page < highmem_start_page)
		return bh;

	/* virtual page : create a bounce buffer. Don't reclaim memory here, since reclaim could wait for a buffer already locked by us */
	current->memalloc++;
	for (;;) {
		bh_bounce = create_bounce(rw, bh);
		if (bh_bounce)
			break;

		/* previous bounce buffers will be released at the end of i/o */
		blk_wait_memory();
	}
	current->memalloc--;

	return bh_bounce;
}

/*
 * Make a request (buffer must be locked).
 */
static void make_request(int rw, struct buffer_head *bh)
{
	struct request *req, *prev = NULL;
	struct blk_dev *bdev;
	unsigned long flags;
	uint32_t sector;
	size_t count;

	/* update i/o accounting */
	if (rw == READ)
		current->ioac.read_bytes += bh->b_size;
	else if (rw == WRITE)
		current->ioac.write_bytes += bh->b_size;

	/* create a bounce buffer if needed */
	bh = blk_queue_bounce(rw, bh);

	/* get first sector and number of sectors */
	sector = bh->b_rsector;
	count = bh->b_size >> 9;

	/* get block device and last request */
	bdev = &blk_dev[major(bh->b_dev)];
	irq_save(flags);
	if (!list_empty(&bdev->queue))
		prev = list_entry(bdev->queue.prev, struct request, list);

	/* merge with last request */
	if (prev
		&& prev->cmd == rw
		&& prev->rq_dev == bh->b_dev
		&& prev->sector + prev->nr_sectors == sector
		&& prev->nr_sectors + count <= MAX_SECTORS) {
		list_add_tail(&bh->b_list_req, &prev->bhs_list);
		prev->nr_sectors += count;
		prev->current_nr_sectors += count;
		irq_restore(flags);
		return;
	}
	irq_restore(flags);

	/* get a free request */
	req = get_request_wait(bh->b_dev);

	/* create new request */
	req->cmd = rw;
	req->rq_dev = bh->b_dev;
	req->sector = sector;
	req->nr_sectors = count;
	req->current_nr_sectors = count;
	req->buf = bh->b_data;
	req->bh = bh;
	req->bh_offset = 0;

	/* add buffer to request */
	INIT_LIST_HEAD(&req->bhs_list);
	list_add_tail(&bh->b_list_req, &req->bhs_list);

	/* add request at the end of the queue */
	irq_save(flags);
	list_add_tail(&req->list, &bdev->queue);
	irq_restore(flags);
}

/*
 * Check if buffers can read/written.
 */
static int check_buffers(int rw, size_t nr_bhs, struct buffer_head *bhs[])
{
	uint32_t major, correct_size, i;

	/* check device */
	major = major(bhs[0]->b_dev);
	if (major >= MAX_BLKDEV || !blk_dev[major].request) {
		printk("ll_rw_block: trying to read non existent block device 0x%x\n", bhs[0]->b_dev);
		return -ENXIO;
	}

	/* check buffers size */
	correct_size = get_hardsect_size(bhs[0]->b_dev);
	for (i = 0; i < nr_bhs; i++) {
		if (bhs[i]->b_size % correct_size) {
			printk("ll_rw_block: only %d blocks implemented\n", correct_size);
			return -EINVAL;
		}
	}

	/* read only device */
	if (rw == WRITE && is_read_only(bhs[0]->b_dev)) {
		printk("ll_rw_block: can't write to read only device 0x%x\n", bhs[0]->b_dev);
		return -EROFS;
	}

	return 0;
}

/*
 * Read/write some blocks (buffers are unlocked at the end of i/o).
 */
void ll_rw_block(int rw, size_t nr_bhs, struct buffer_head *bhs[])
{
	struct buffer_head *bh, *list[MAX_RW_BUFFERS];
	struct blk_dev *bdev;
	size_t i, nr = 0;
	int ret;

	/* check number of buffers */
	if (nr_bhs > MAX_RW_BUFFERS)
		panic("ll_rw_block: too many buffers");

	/* lock all buffers first */
	for (i = 0; i < nr_bhs; i++) {
		bh = bhs[i];

		/* i/o already in progress */
		if (test_and_set_bit(&bh->b_state, BH_Lock))
			continue;

		/* mark it clean now */
		if (rw == WRITE)
			mark_buffer_clean(bh);

		/* set real location */
		bh->b_rsector = bh->b_block * (bh->b_size >> 9);
		get_bh(bh);
		list[nr++] = bh;
	}

	/* no i/o needed */
	if (!nr)
		return;

	/* get device now : buffers can be released as soon as i/o is started */
	bdev = &blk_dev[major(list[0]->b_dev) % MAX_BLKDEV];

	/* make requests */
	ret = check_buffers(rw, nr, list);
	for (i = 0; i < nr_bhs; i++) {
		if (ret)
			list[i]->b_end_io(list[i], 0);
		else
			make_request(rw, list[i]);
	}

	/* start i/o now on irq driven devices (buffers can't be used anymore : i/o may be finished) */
	if (!ret && bdev->irq_driven)
		bdev->request();
}

/*
 * Init block devices.
 */
void init_blk_dev()
{
	size_t i;

	/* init block devices */
	for (i = 0; i < MAX_BLKDEV; i++)
		INIT_LIST_HEAD(&blk_dev[i].queue);

	/* init requests */
	for (i = 0; i < NR_REQUEST; i++)
		all_requests[i].rq_status = RQ_INACTIVE;
}
