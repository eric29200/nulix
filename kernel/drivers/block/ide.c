#include <drivers/block/ide.h>
#include <drivers/block/blk_dev.h>
#include <drivers/pci/pci.h>
#include <mm/highmem.h>
#include <x86/interrupt.h>
#include <x86/io.h>
#include <mm/mm.h>
#include <stderr.h>
#include <stdio.h>
#include <fcntl.h>
#include <dev.h>

/* global variables */
static struct ide_hwif ide_hwifs[MAX_HWIFS] = { 0 };
static uint8_t ide_hwif_to_major[MAX_HWIFS] = { DEV_IDE0_MAJOR, DEV_IDE1_MAJOR, DEV_IDE2_MAJOR, DEV_IDE3_MAJOR };
static uint8_t default_irqs[MAX_HWIFS] = { 14, 15, 11, 10 };
static uint16_t default_io_base[MAX_HWIFS] = { 0x1F0, 0x170, 0x1E8, 0x168 };

/*
 * Read data from a drive.
 */
void ide_input_data_buf(struct ide_drive *drive, void *buf, size_t len)
{
	if (drive->io_32bit)
		insl(HWIF(drive)->io_base + ATA_REG_DATA, buf, len / 4);
	else
		insw(HWIF(drive)->io_base + ATA_REG_DATA, buf, len / 2);
}

/*
 * Read data from a drive.
 */
void ide_input_data(struct ide_drive *drive, struct request *req)
{
	void *buf;

	buf = bh_kmap(req->bh) + req->bh_offset;
	if (drive->io_32bit)
		insl(HWIF(drive)->io_base + ATA_REG_DATA, buf, 128);
	else
		insw(HWIF(drive)->io_base + ATA_REG_DATA, buf, 256);
	bh_kunmap(req->bh);
}

/*
 * Write data to a drive.
 */
void ide_output_data(struct ide_drive *drive, struct request *req)
{
	void *buf;

	buf = bh_kmap(req->bh) + req->bh_offset;
	if (drive->io_32bit)
		outsl(HWIF(drive)->io_base + ATA_REG_DATA, buf, 128);
	else
		outsw(HWIF(drive)->io_base + ATA_REG_DATA, buf, 256);
	bh_kunmap(req->bh);
}

/*
 * Go to next sector of a request.
 */
void ide_next_sector(struct request *req)
{
	/* update request */
	req->sector++;
	req->nr_sectors--;
	req->current_nr_sectors--;
	req->bh_offset += 512;

	/* go to next buffer */
	if (req->bh_offset >= req->bh->b_size) {
		req->bh_offset = 0;
		req->bh = list_next_entry_or_null(req->bh, &req->bhs_list, b_list_req);
	}
}

/*
 * Wait for 400ns.
 */
static void ide_400ns_delay(struct ide_drive *drive)
{
	inb(HWIF(drive)->io_base + ATA_REG_ALTSTATUS);
	inb(HWIF(drive)->io_base + ATA_REG_ALTSTATUS);
	inb(HWIF(drive)->io_base + ATA_REG_ALTSTATUS);
	inb(HWIF(drive)->io_base + ATA_REG_ALTSTATUS);
}

/*
 * Wait for a drive status. This is only used to issue a command : end of i/o is notified by an interrupt.
 */
int ide_wait_stat(struct ide_drive *drive, uint8_t good, uint8_t bad)
{
	uint8_t stat;
	int i;

	/* wait 400 ns*/
	ide_400ns_delay(drive);

	/* wait for busy drive (interrupts are disabled : don't use jiffies) */
	for (i = 0; ; i++) {
		stat = inb(HWIF(drive)->io_base + ATA_REG_STATUS);
		if (!(stat & ATA_SR_BSY))
			break;

		/* timeout */
		if (i >= IDE_WAIT_READY) {
			printk("ide_wait_stat: timeout on drive %s, status = 0x%x\n", drive->name, stat);
			return 1;
		}
	}

	/* wait 400 ns*/
	ide_400ns_delay(drive);

	/* check status */
	stat = inb(HWIF(drive)->io_base + ATA_REG_STATUS);
	if (ATA_OK_STAT(stat, good, bad))
		return 0;

	printk("ide_wait_stat: bad status on drive %s, status = 0x%x\n", drive->name, stat);
	return 1;
}

/*
 * Get an IDE drive.
 */
static struct ide_drive *ide_get_drive(dev_t dev)
{
	int major = major(dev), h, unit;
	struct ide_drive *drive;
	struct ide_hwif *hwif;

	for (h = 0; h < MAX_HWIFS; h++) {
		hwif = &ide_hwifs[h];

		if (hwif->present && major == hwif->major) {
			unit = minor(dev) >> PARTITION_MINOR_SHIFT;
			if (unit < MAX_DRIVES) {
				drive = &hwif->drives[unit];
				if (drive->present)
					return drive;
			}

			return NULL;
		}
	}

	return NULL;
}

/*
 * Set handler of next interrupt.
 */
void ide_set_handler(struct ide_drive *drive, ide_handler_t *handler)
{
	struct ide_hwif *hwif = HWIF(drive);

	hwif->handler = handler;
	mod_timer(&hwif->timer, jiffies + IDE_WAIT_IRQ);
}

/*
 * Start current request of an interface.
 */
static ide_state_t ide_start_request(struct ide_hwif *hwif)
{
	struct request *req = hwif->req;
	struct ide_drive *drive;
	uint32_t block;

	/* get ide drive */
	drive = hwif->drive = ide_get_drive(req->rq_dev);
	if (!drive) {
		printk("ide_start_request: can't find device 0x%x\n", (int) req->rq_dev);
		hwif->errors = IDE_MAX_ERRORS;
		return ide_error;
	}

	/* select drive (an ATAPI drive is not "ready" before first command) */
	outb(hwif->io_base + ATA_REG_HDDEVSEL, drive->master ? 0xE0 : 0xF0);
	if (ide_wait_stat(drive, drive->media == IDE_DISK ? ATA_SR_DRDY : 0, ATA_SR_BSY | ATA_SR_DRQ)) {
		printk("ide_start_request: drive %s not ready for command\n", drive->name);
		return ide_error;
	}

	/* compute block */
	block = drive->part[minor(req->rq_dev) & PARTITION_MINOR_MASK].start_sect + req->sector;

	/* start request */
	switch (drive->media) {
		case IDE_DISK:
			return ide_do_rw_disk(drive, req, block);
		case IDE_CDROM:
			return ide_do_rw_cdrom(drive, req, block);
		default:
			hwif->errors = IDE_MAX_ERRORS;
			return ide_error;
	}
}

/*
 * Reset an interface.
 */
static void ide_reset(struct ide_hwif *hwif)
{
	int i;

	/* software reset (at least 5 us) */
	outb(hwif->io_base + ATA_REG_CONTROL, 4);
	for (i = 0; i < 100; i++)
		inb(hwif->io_base + ATA_REG_ALTSTATUS);
	outb(hwif->io_base + ATA_REG_CONTROL, 0);

	/* wait at least 2 ms before checking status */
	for (i = 0; i < 20000; i++)
		inb(hwif->io_base + ATA_REG_ALTSTATUS);
}

/*
 * Handle new state of current request, and start next requests until the interface is busy.
 */
static void ide_run(struct ide_hwif *hwif, ide_state_t state)
{
	struct request *req;

	for (;;) {
		/* end or retry current request */
		if (hwif->req) {
			if (state == ide_started)
				return;

			if (state == ide_error && ++hwif->errors < IDE_MAX_ERRORS) {
				/* last try : reset interface */
				if (hwif->errors == IDE_MAX_ERRORS - 1)
					ide_reset(hwif);

				state = ide_start_request(hwif);
				continue;
			}

			req = hwif->req;
			if (state == ide_error)
				printk("ide: error on request (dev = 0x%x, cmd = %x, sector = %ld)\n",
					(int) req->rq_dev, req->cmd, req->sector);

			hwif->req = NULL;
			end_request(req, state == ide_done);
		}

		/* start next request */
		hwif->req = blk_get_next_request(hwif->major);
		if (!hwif->req)
			return;

		hwif->errors = 0;
		state = ide_start_request(hwif);
	}
}

/*
 * Call interrupt handler of current request.
 */
static void ide_call_handler(struct ide_hwif *hwif)
{
	ide_handler_t *handler = hwif->handler;

	hwif->handler = NULL;
	del_timer(&hwif->timer);
	ide_run(hwif, handler(hwif->drive, hwif->req));
}

/*
 * Is the drive still handling current request ?
 */
static int ide_busy(struct ide_hwif *hwif)
{
	if (hwif->drive->waiting_for_dma)
		return !(inb(hwif->dma_base + 2) & 4);

	return inb(hwif->io_base + ATA_REG_ALTSTATUS) & ATA_SR_BSY;
}

/*
 * IDE interrupt handler.
 */
static void ide_irq_handler(struct registers *regs, void *dev_id)
{
	struct ide_hwif *hwif = dev_id;

	UNUSED(regs);

	/* unexpected interrupt : just ack it */
	if (!hwif->handler) {
		inb(hwif->io_base + ATA_REG_STATUS);
		return;
	}

	/* shared or late interrupt */
	if (ide_busy(hwif))
		return;

	ide_call_handler(hwif);
}

/*
 * No interrupt received in time (called by timer bottom half).
 */
static void ide_timeout(void *arg)
{
	struct ide_hwif *hwif = arg;
	unsigned long flags;

	irq_save(flags);

	/* request ended (and maybe another one started) just before */
	if (!hwif->handler || timer_pending(&hwif->timer))
		goto out;

	/* i/o is finished : interrupt was lost */
	if (!ide_busy(hwif)) {
		printk("ide: lost interrupt on drive %s\n", hwif->drive->name);
		ide_call_handler(hwif);
		goto out;
	}

	/* abort command and reset interface */
	printk("ide: timeout on drive %s\n", hwif->drive->name);
	hwif->handler = NULL;
	if (hwif->drive->waiting_for_dma) {
		hwif->drive->waiting_for_dma = 0;
		ide_dmaproc(hwif->drive, hwif->req, ide_dma_end);
	}
	ide_reset(hwif);

	/* retry request */
	ide_run(hwif, ide_error);
out:
	irq_restore(flags);
}

/*
 * Handle read/write requests : start first one if interface is idle.
 */
static void ide_request(struct ide_hwif *hwif)
{
	unsigned long flags;

	irq_save(flags);
	if (!hwif->req)
		ide_run(hwif, ide_started);
	irq_restore(flags);
}

/*
 * Handle a read/write request on interface 0.
 */
static void do_ide0_request()
{
	ide_request(&ide_hwifs[0]);
}

/*
 * Handle a read/write request on interface 1.
 */
static void do_ide1_request()
{
	ide_request(&ide_hwifs[1]);
}

/*
 * Handle a read/write request on interface 2.
 */
static void do_ide2_request()
{
	ide_request(&ide_hwifs[2]);
}

/*
 * Handle a read/write request on interface 3.
 */
static void do_ide3_request()
{
	ide_request(&ide_hwifs[3]);
}

/*
 * Identify a drive.
 *
 * Returns:	0  device was identified
 *		1  device timed-out (no response to identify request)
 *		2  device aborted the command (refused to identify itself)
 */
static int do_identify(struct ide_drive *drive, uint8_t cmd, struct hd_driveid *id, int io32bit)
{
	uint8_t status;
	int i = 0;

	/* send identify command */
	outb(HWIF(drive)->io_base + ATA_REG_COMMAND, cmd);

	/* wait until BSY is clear */
	do {
		status = inb(HWIF(drive)->io_base + ATA_REG_STATUS);
		if (!status || ++i > IDE_WAIT_READY * 20)
			return 1;
	} while (status & ATA_SR_BSY);

	/* check drive */
	if (!(inb(HWIF(drive)->io_base + ATA_REG_STATUS) & ATA_SR_DRQ))
		return 2;

	/* read identity table */
	if (io32bit)
		insl(HWIF(drive)->io_base + ATA_REG_DATA, id, 128);
	else
		insw(HWIF(drive)->io_base + ATA_REG_DATA, id, 256);

	return 0;
}

/*
 * Test if a drive support 32 bits mode.
 */
static int test_io32bit(struct ide_drive *drive, int cmd)
{
	struct hd_driveid *ids;
	int ret;

	/* allocate 2 identity tables */
	ids = (struct hd_driveid *) kmalloc(sizeof(struct hd_driveid) * 2);
	if (!ids)
		return 0;

	/* read first table with 16 bits */
	ret = do_identify(drive, cmd, &ids[0], 0);
	if (ret)
		goto out;

	/* read second table with 32 bits */
	ret = do_identify(drive, cmd, &ids[1], 1);
	if (ret)
		goto out;

	/* compare results */
	ret = memcmp(&ids[0], &ids[1], sizeof(struct hd_driveid));
out:
	kfree(ids);
	return ret;
}

/*
 * Try to identify a drive.
 *
 * Returns:	0  device was identified
 *		1  device timed-out (no response to identify request)
 *		2  device aborted the command (refused to identify itself)
 */
static int try_to_identify(struct ide_drive *drive, uint8_t cmd)
{
	uint8_t type;
	int ret;

	/* identify */
	ret = do_identify(drive, cmd, drive->id, 0);
	if (ret)
		return ret;

	/* identity ATAPI media type */
	if (cmd == ATA_CMD_IDENTIFY_PACKET) {
		type = (drive->id->config >> 8) & 0x1F;

		switch (type) {
			case IDE_CDROM:
				drive->media = type;
				drive->present = 1;
				break;
			default:
				printk("ide_identify: unknown type %d\n", type);
				break;
		}
	} else {
		/* non ATAPI = disk */
		drive->media = IDE_DISK;
		drive->present = 1;
	}

	/* check dma and 32 bit mode */
	drive->using_dma = (drive->id->capability & 1) && HWIF(drive)->dma_base && HWIF(drive)->dma_table ? 1 : 0;
	drive->io_32bit = test_io32bit(drive, cmd) == 0 ? 1 : 0;

	return 0;
}

/*
 * Identify an IDE drive.
 */
static int ide_identify(struct ide_drive *drive)
{
	uint16_t select = drive->master ? 0xA0 : 0xB0;
	int ret = -ENXIO;

	/* allocate identity table */
	drive->id = kmalloc(sizeof(struct hd_driveid));
	if (!drive->id)
		return -ENOMEM;

	/* select drive */
	outb(HWIF(drive)->io_base + ATA_REG_HDDEVSEL, select);
	if (inb(HWIF(drive)->io_base + ATA_REG_HDDEVSEL) != select)
		goto err;

	/* identify drive */
	outb(HWIF(drive)->io_base + ATA_REG_SECCOUNT0, 0);
	outb(HWIF(drive)->io_base + ATA_REG_LBA0, 0);
	outb(HWIF(drive)->io_base + ATA_REG_LBA1, 0);
	outb(HWIF(drive)->io_base + ATA_REG_LBA2, 0);

	/* try to identify drive (ATA or ATAPI) */
	ret = try_to_identify(drive, ATA_CMD_IDENTIFY);
	if (ret >= 2)
		ret = try_to_identify(drive, ATA_CMD_IDENTIFY_PACKET);
	if (ret)
		goto err;

	return 0;
err:
	kfree(drive->id);
	drive->id = NULL;
	return ret;
}

/*
 * Ioctl write.
 */
static int ide_ioctl(struct inode *inode, struct file *filp, int request, unsigned long arg)
{
	dev_t dev = inode->i_rdev;
	struct ide_drive *drive;

	UNUSED(filp);

	/* get ide drive */
	drive = ide_get_drive(dev);
	if (!drive)
		return -EINVAL;

	switch (request) {
		case BLKGETSIZE:
			*((uint32_t *) arg) = drive->part[minor(dev) & PARTITION_MINOR_MASK].nr_sects;
			break;
		case BLKGETSIZE64:
			*((uint64_t *) arg) = (uint64_t) drive->part[minor(dev) & PARTITION_MINOR_MASK].nr_sects * 512;
			break;
		case BLKDISCARDZEROES:
			break;
		case BLKROGET:
		case BLKBSZGET:
		case BLKBSZSET:
		case BLKSSZGET:
			return blk_ioctl(inode->i_rdev, request, arg);
		default:
			printk("Unknown ioctl request (0x%x) on device 0x%x\n", request, (int) dev);
			break;
	}

	return 0;
}

/*
 * Open an ide device.
 */
static int ide_open(struct inode *inode, struct file *filp)
{
	dev_t dev = inode->i_rdev;
	struct ide_drive *drive;

	/* unused file */
	UNUSED(filp);

	/* get ide drive */
	drive = ide_get_drive(dev);
	if (!drive)
		return -ENXIO;

	return 0;
}

/*
 * Close an ide device.
 */
static int ide_release(struct inode *inode, struct file *filp)
{
	dev_t dev = inode->i_rdev;
	struct ide_drive *drive;

	/* unused file */
	UNUSED(filp);

	/* get ide drive */
	drive = ide_get_drive(dev);
	if (!drive)
		return -ENXIO;

	return 0;
}

/*
 * IDE file operations.
 */
static struct file_operations ide_fops = {
	.open		= ide_open,
	.release	= ide_release,
	.read		= generic_block_read,
	.write		= generic_block_write,
	.ioctl		= ide_ioctl,
};

/*
 * Probe for drives of an IDE interface.
 */
static void probe_hwif(struct ide_hwif *hwif)
{
	struct ide_drive *drive;
	int unit, ret;

	for (unit = 0; unit < MAX_DRIVES; unit++) {
		drive = &hwif->drives[unit];

		/* identify device */
		ret = ide_identify(drive);
		if (ret)
			continue;

		/* interface present */
		if (!hwif->present)
			hwif->present = 1;
	}
}

/*
 * Init gendisk.
 */
static void init_gendisk(struct ide_hwif *hwif)
{
	int units, minors, unit;
	struct gendisk *gd;
	size_t *bs;

	/* figure out maximum drive number on the interface */
	for (units = MAX_DRIVES; units > 0; units--) {
		if (hwif->drives[units - 1].present)
			break;
	}

	/* compute number of minors */
	minors = units * NR_PARTITIONS;

	/* allocate gendisk structure */
	gd = kmalloc(sizeof(struct gendisk));
	if (!gd)
		goto err_kmalloc_gd;
	memset(gd, 0, sizeof(struct gendisk));

	/* allocate arrays */
	gd->sizes = kmalloc(minors * sizeof(size_t));
	if (!gd->sizes)
		goto err_kmalloc_gd_sizes;
	gd->part = kmalloc(minors * sizeof(struct partition));
	if (!gd->part)
		goto err_kmalloc_gd_part;
	bs = kmalloc(minors * sizeof(size_t));
	if (!bs)
		goto err_kmalloc_bs;

	/* clear partitions */
	memset(gd->part, 0, minors * sizeof(struct partition));

	/* set default block size */
	blksize_size[hwif->major] = bs;
	for (unit = 0; unit < minors; unit++)
		*bs++ = BLOCK_SIZE;

	/* set partitions on each drive */
	for (unit = 0; unit < units; ++unit)
		hwif->drives[unit].part = &gd->part[unit << PARTITION_MINOR_SHIFT];

	/* init gendisk */
	gd->major = hwif->major;
	gd->minor_shift	= PARTITION_MINOR_SHIFT;
	gd->max_p = NR_PARTITIONS;
	gd->nr_real = units;

	/* add gendisk */
	hwif->gd = gd;
	add_gendisk(gd);

	return;
err_kmalloc_bs:
	kfree(gd->part);
err_kmalloc_gd_part:
	kfree(gd->sizes);
err_kmalloc_gd_sizes:
	kfree(gd);
err_kmalloc_gd:
	panic("init_gendisk: Out of memory");
	return;
}


/*
 * Init an IDE interface.
 */
static int hwif_init(int h)
{
	struct ide_hwif *hwif = &ide_hwifs[h];
	int ret;

	/* interface not present */
	if (!hwif->present)
		return 0;

	/* register block device */
	ret = register_blkdev(hwif->major, hwif->name, &ide_fops);
	if (ret)
		return ret;

	/* request irq */
	init_timer(&hwif->timer, ide_timeout, hwif, 0);
	ret = request_irq(hwif->irq, ide_irq_handler, SA_SHIRQ, hwif->name, hwif);
	if (ret) {
		printk("ide: can't get irq %d for interface %s\n", hwif->irq, hwif->name);
		unregister_blkdev(hwif->major, hwif->name);
		hwif->present = 0;
		return ret;
	}

	/* enable drives interrupts */
	outb(hwif->io_base + ATA_REG_CONTROL, 0);

	/* register block device */
	switch (hwif->major) {
		case DEV_IDE0_MAJOR:
			blk_dev[hwif->major].request = do_ide0_request;
			break;
		case DEV_IDE1_MAJOR:
			blk_dev[hwif->major].request = do_ide1_request;
			break;
		case DEV_IDE2_MAJOR:
			blk_dev[hwif->major].request = do_ide2_request;
			break;
		case DEV_IDE3_MAJOR:
			blk_dev[hwif->major].request = do_ide3_request;
			break;
	}

	blk_dev[hwif->major].irq_driven = 1;

	/* init gendisk */
	init_gendisk(hwif);

	return 0;
}

/*
 * Probe a PCI IDE device.
 */
static int ide_pci_probe(struct pci_device *pci_dev, struct pci_device_id *id)
{
	struct ide_hwif *hwif;
	uint32_t dma_base;
	int ret, i;

	/* unused device id */
	UNUSED(id);

	/* enable pci device */
	pci_enable_device(pci_dev);
	pci_set_master(pci_dev);

	/* get dma base address */
	dma_base = pci_dev->bar[4] & PCI_BASE_ADDRESS_IO_MASK;

	/* init interfaces */
	for (i = 0; i < 2; i++) {
		hwif = &ide_hwifs[i];

		/* set pci device */
		hwif->pci_dev = pci_dev;

		/* setup dma */
		if (dma_base) {
			ret = ide_setup_dma(hwif, dma_base + i * 8);
			if (ret)
				return ret;
		}
	}

	return 0;
}

/*
 * PCI ids table.
 */
static struct pci_device_id ide_pci_tbl[] = {
	{ PCI_VENDOR_ID_ATA, PCI_DEVICE_ID_ATA },
	{ 0, }
};

/*
 * PCI driver.
 */
static struct pci_driver ata_pci_driver = {
	.id_table		= ide_pci_tbl,
	.probe			= ide_pci_probe,
};

/*
 * Probe for IDE interfaces.
 */
static int probe_for_hwifs()
{
	int ret;

	/* register pci driver */
	ret = pci_register_driver(&ata_pci_driver);
	if (ret < 0)
		return ret;

	if (ret == 0)
		printk("ide: no PCI IDE controller found, using legacy ports (PIO only)\n");

	return 0;
}

/*
 * Init an IDE interface.
 */
static void init_hwif_data(int index)
{
	struct ide_hwif *hwif = &ide_hwifs[index];
	struct ide_drive *drive;
	int unit;

	/* init interface */
	hwif->index = index;
	hwif->major = ide_hwif_to_major[index];
	hwif->io_base = default_io_base[index];
	hwif->irq = default_irqs[index];
	hwif->name[0] = 'i';
	hwif->name[1] = 'd';
	hwif->name[2] = 'e';
	hwif->name[3] = '0' + index;

	/* init drives */
	for (unit = 0; unit < MAX_DRIVES; unit++) {
		drive = &hwif->drives[unit];
		drive->master = unit == 0 ? 1 : 0;
		drive->hwif = hwif;
		drive->name[0] = 'h';
		drive->name[1] = 'd';
		drive->name[2] = 'a' + (index * MAX_DRIVES) + unit;
	}
}

/*
 * Init IDE devices.
 */
int init_ide()
{
	int ret, i;

	/* init interfaces */
	for (i = 0; i < MAX_HWIFS; i++)
		init_hwif_data(i);

	/* probe for interfaces */
	ret = probe_for_hwifs();
	if (ret)
		return ret;

	/* probe for drives */
	for (i = 0; i < MAX_HWIFS; i++)
		probe_hwif(&ide_hwifs[i]);

	/* final init interfaces */
	for (i = 0; i < MAX_HWIFS; i++)
		hwif_init(i);

	/* setup gendisk */
	setup_gendisk();

	return 0;
}
